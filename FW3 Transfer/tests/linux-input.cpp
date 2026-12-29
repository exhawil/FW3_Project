// Local socket pairs only. No desktop, account or installed host is used.
#include "../Linux/session_worker.hpp"
#include "../Linux/speaker_queue.hpp"
#include <source_location>
#include <thread>
#include <openssl/ec.h>
#include <cstdio>
#include <fcntl.h>
#include <sys/socket.h>
#include <poll.h>
namespace fw3::transfer::linux_host { volatile std::sig_atomic_t stopping{}; }
using namespace fw3::transfer::linux_host;
static void check(bool ok,std::source_location loc=std::source_location::current()){ if (!ok) throw std::runtime_error("Linux input test failed at "+std::to_string(loc.line())); }
static int batches;
extern "C" ssize_t __real_sendmsg(int,const msghdr*,int);
extern "C" ssize_t __wrap_sendmsg(int fd,const msghdr* msg,int flags){
    ++batches;
    return __real_sendmsg(fd,msg,flags);
}
static void ipc(){
    batches=0;
    int fds[2];
    check(socketpair(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK,0,fds)==0);
    SessionPipe host{Fd(fds[0])},worker{Fd(fds[1])};
    ControlStream controls(true);
    std::vector<char> body;
    auto take=[&]{return worker.read_control(controls,body);};
    // A short prefix must not block video, and a partial body must survive.
    const char key[]{char(Message::key),3,0,0,0,30,0,1};
    for(char c:key){
        check(send(host.fd(),&c,1,0)==1);
        auto result=take();
        if(c==1)check(result==Message::key && body.size()==3 && body.back()==1);
        else check(!result);
    }
    // Keep the entire opposite direction full during control processing.
    std::array<char,16384> data{};
    while(send(worker.fd(),data.data(),data.size(),MSG_DONTWAIT)>0){}
    check(errno==EAGAIN);
    for(int i=0;i<4000;++i){
        const char point[]{char(i),char(i>>8),0,0};
        host.queue_control(Message::pointer,point);
    }
    host.queue_control(Message::button,std::array<char,2>{0,1});
    host.queue_control(Message::pointer,std::array<char,4>{10,0,20,0});
    host.queue_control(Message::button,std::array<char,2>{0,0});
    for(int i=0;i<11;++i) host.queue_control(Message::key,std::array<char,3>{char(i),0,1});
    host.queue_control(Message::release,{});
    const auto start=Clock::now();
    host.flush_controls();
    check(batches==1 && !host.has_controls());
    check(take()==Message::pointer && read16(body)==3999);
    check(take()==Message::button && body[1]==1);
    check(take()==Message::pointer && body[0]==10);
    check(take()==Message::button && body[1]==0);
    for(int i=0;i<11;++i)check(take()==Message::key && body[0]==i);
    check(take()==Message::release && body.empty());
    std::printf("PASS 4000 moves, click/key/release barriers, 16 controls in one sendmsg, saturated reverse lane %.2f us\n",
        std::chrono::duration<double,std::micro>(Clock::now()-start).count());
    std::array<double,500> samples{};
    for(auto& sample:samples){
        auto now=Clock::now();
        for(int i=0;i<16;++i)host.queue_control(Message::key,std::array<char,3>{char(i),0,1});
        host.flush_controls();
        for(int i=0;i<16;++i)check(take()==Message::key && body[0]==i);
        sample=std::chrono::duration<double,std::micro>(Clock::now()-now).count();
    }
    check(batches==501);
    std::ranges::sort(samples);
    std::printf("PASS 500 batches, 8000 controls p50=%.2f p95=%.2f p99=%.2f us/batch\n",
        samples[250],samples[475],samples[495]);
    int size=4096;
    check(setsockopt(host.fd(),SOL_SOCKET,SO_SNDBUF,&size,sizeof size)==0);
    std::array<char,1024> text{};
    for(int i=0;i<128;++i){
        text[1]=char(i);
        host.queue_control(Message::linuxText,text);
    }
    host.flush_controls();
    check(host.has_controls());
    for(int i=0;i<128;++i){
        std::optional<Message> type;
        for(int tries=0;tries<20&&!type;++tries){
            host.flush_controls();
            type=take();
        }
        check(type==Message::linuxText && body.size()==1024 && body[1]==i);
    }
    check(!host.has_controls() && !take());
    host.queue_control(Message::videoRecovery,{});
    host.flush_controls();
    check(take()==Message::videoRecovery);
    std::puts("PASS partial writes, 128 long text frames, recovery and drained queues");
}
static void tls(){
    int fds[2];
    check(socketpair(AF_UNIX,SOCK_STREAM,0,fds)==0);
    Fd peer(fds[1]);
    check(fcntl(fds[0],F_SETFL,O_NONBLOCK)==0);
    Key key(EVP_EC_gen("prime256v1"));
    auto server=make_tls_context(key.get());
    TlsContext viewer(SSL_CTX_new(TLS_client_method()));
    Handle<SSL,SSL_free> client(SSL_new(viewer.get()));
    check(SSL_set_fd(client.get(),peer.get())==1);
    std::jthread handshake([&]{check(SSL_connect(client.get())==1);});
    Connection host(server.get(),Fd(fds[0]));
    handshake.join();
    std::vector<char> body;
    const char init[]{char(Message::videoRate),1,0,0,0,40};
    check(SSL_write(client.get(),init,sizeof init)==sizeof init);
    check(host.receive(body)==Message::videoRate && body.front()==40);
    const char messages[]{char(Message::key),3,0,0,0,30,0,1,char(Message::release),0,0,0,0};
    for(int split=1;split<8;++split){
        check(SSL_write(client.get(),messages,split)==split);
        check(!host.try_receive(body) && !host.pending());
        check(SSL_write(client.get(),messages+split,sizeof messages-split)==int(sizeof messages)-split);
        check(host.try_receive(body)==Message::key && body.front()==30 && host.pending());
        check(host.try_receive(body)==Message::release && !host.pending());
    }
    const char invalid[]{char(Message::videoRecovery),0,0,0,0};
    check(SSL_write(client.get(),invalid,sizeof invalid)==sizeof invalid);
    bool refused=false;
    try{host.try_receive(body);}catch(const std::runtime_error&){refused=true;}
    check(refused);
    std::puts("PASS TLS negotiation, 7 fragment boundaries, buffered release and local-only control rejection");
}
static void partial_video(){
    int fds[2];
    check(socketpair(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK,0,fds)==0);
    SessionPipe host{Fd(fds[0])},worker{Fd(fds[1])};
    std::span<const char> packet;
    const char prefix[]{char(Message::timedFrame),0,0,16,0};
    check(!host.receive(packet) && host.receive_deadline()==Clock::time_point::max());
    for(char c:prefix){
        check(send(worker.fd(),&c,1,0)==1 && !host.receive(packet));
        check(host.receive_deadline()!=Clock::time_point::max());
    }
    auto deadline=host.receive_deadline();
    std::vector<char> frame(1<<20);
    for(std::size_t i=0;i<frame.size();++i)frame[i]=char(i%251);
    check(send(worker.fd(),frame.data(),17,0)==17);
    ControlStream controls(true);
    std::vector<char> key;
    auto start=Clock::now();
    check(!host.receive(packet) && packet.empty() && deadline==host.receive_deadline());
    host.queue_control(Message::key,std::array<char,3>{30,0,1});
    host.flush_controls();
    check(worker.read_control(controls,key)==Message::key && key[0]==30);
    auto us=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
    std::size_t sent=17;
    std::optional<Message> type;
    for(int i=0;!type && i<1024;++i){
        if(sent<frame.size()){
            auto n=send(worker.fd(),frame.data()+sent,frame.size()-sent,0);
            check(n>0 || (n<0 && errno==EAGAIN));
            if(n>0)sent+=n;
        }
        type=host.receive(packet);
    }
    check(type==Message::timedFrame && std::ranges::equal(frame,packet));
    check(host.receive_deadline()==Clock::time_point::max());
    worker.send(Message::sourceFps,std::array<char,1>{60});
    check(host.receive(packet)==Message::sourceFps && packet.size()==1 && packet.front()==60);
    const char invalid[]{char(Message::timedFrame),0,0,0,char(128)};
    check(send(worker.fd(),invalid,sizeof invalid,0)==sizeof invalid);
    bool refused=false;
    try{host.receive(packet);}catch(const std::runtime_error&){refused=true;}
    check(refused && packet.empty());
    std::printf("PASS key delivered during stalled 1 MiB frame in %.2f us, exact reassembly, next record, oversized rejection\n",us);
}
static void audio(){
    SpeakerQueue q;
    SpeakerQueue::Packet out;
    auto wake=[&]{
        eventfd_t n{};
        check(eventfd_read(q.ready.get(),&n)==0 && n==1);
    };
    auto idle=[&]{
        pollfd fd{q.ready.get(),POLLIN,0};
        check(poll(&fd,1,0)==0);
    };
    int pair[2];
    check(socketpair(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK,0,pair)==0);
    SessionPipe host{Fd(pair[0])},worker{Fd(pair[1])};
    std::span<const char> body;
    for(int ms=1;ms<=20;++ms){
        std::vector<char> pulse(ms*192,char(ms));
        q.append(pulse,0,pulse.size());
        wake();
        worker.send(Message::audioSamples,q.take(out));
        check(host.receive(body)==Message::audioSamples && std::ranges::equal(body,pulse));
        check(q.take(out).empty());
        idle();
    }
    const std::array<char,8> src{4,5,6,7,0,1,2,3};
    q.append(src,12,8);
    q.append(src,0,4);
    wake();
    check(std::ranges::equal(q.take(out),std::array<char,12>{0,1,2,3,4,5,6,7,4,5,6,7}));
    q.append(src,0,7);
    q.append(src,0,12);
    idle();
    std::vector<char> big(10*out.size()+12);
    for(std::size_t i=0;i<big.size();++i) big[i]=char(i%251);
    q.append(big,13,big.size());
    std::rotate(big.begin(),big.begin()+13,big.end());
    for(int i=0;i<8;++i){
        if(!(i%2)) wake();
        check(std::ranges::equal(q.take(out),std::span(big).last(8*out.size()).subspan(i*out.size(),out.size())));
        if(i%2) q.rearm_if_pending();
    }
    idle();
    for(unsigned size:{0u,3u,3844u}){
        int fds[2];
        check(socketpair(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK,0,fds)==0);
        SessionPipe reader{Fd(fds[0])},writer{Fd(fds[1])};
        writer.send(Message::audioSamples,std::span(big).first(size));
        bool rejected=false;
        try{reader.receive(body);}catch(const std::runtime_error&){rejected=true;}
        check(rejected);
    }
    std::puts("PASS 1..20ms PCM eventfd + IPC, wrap, newest 160ms, rearm, malformed sizes");
}
int main(){audio();ipc();partial_video();tls();}
