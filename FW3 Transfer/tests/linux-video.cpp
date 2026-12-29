// Build on Linux with g++ -O3 -std=c++20 tests/linux-video.cpp -Wl,--wrap=send -lcrypto
// Include the real lane to use its internal cipher with a disposable loopback key.
#include "../Linux/video_lane.cpp"
#include <cstdio>
#include <cstdlib>
#include <openssl/rand.h>

namespace fw3::transfer::linux_host {
volatile std::sig_atomic_t stopping{};
}
using namespace fw3::transfer::linux_host;
static unsigned calls, batches;
static bool reject, rejectLarge;
static int pressure;
static std::vector<char> failed;
extern "C" ssize_t __real_send(int,const void*,size_t,int);
extern "C" ssize_t __wrap_send(int fd,const void* data,size_t n,int flags) {
    ++calls;
    if (n > wire::datagramSize) {
        ++batches;
        if (pressure) { errno=std::exchange(pressure,0); return -1; }
        if (reject || (rejectLarge && n > wire::datagramSize*wire::recoveryGroupSize)) {
            const auto* p = static_cast<const char*>(data);
            failed.assign(p,p+n);
            errno=EINVAL;
            return -1;
        }
    }
    return __real_send(fd,data,n,flags);
}
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"failed line %d errno %d\n",__LINE__,errno); std::exit(1); } } while(0)

int main(int argc,char**) {
    reject = argc==2;
    rejectLarge = argc==3;
    wire::Key key{};
    CHECK(RAND_bytes(key.data(),key.size())==1);
    wire::PacketCodec<Cipher> codec(key);
    sockaddr_in local{.sin_family=AF_INET,.sin_port=0,.sin_addr={htonl(INADDR_LOOPBACK)},.sin_zero={}};
    auto addr=reinterpret_cast<sockaddr*>(&local);
    Fd control(socket(AF_INET,SOCK_STREAM,0)), peer(socket(AF_INET,SOCK_DGRAM,0));
    CHECK(bind(control.get(),addr,sizeof(local))==0);
    auto lane=VideoLane::bind_to(control.get(),key);
    CHECK(lane);
    auto second=VideoLane::bind_to(control.get(),key);
    CHECK(second && second->port() && second->port()!=lane->port());
    local.sin_port=htons(lane->port());
    CHECK(connect(peer.get(),addr,sizeof(local))==0);
    const int size=2<<20;
    timeval timeout{1,0};
    CHECK(!setsockopt(peer.get(),SOL_SOCKET,SO_RCVBUF,&size,sizeof(size)));
    CHECK(!setsockopt(peer.get(),SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout)));
    std::array<char,wire::datagramSize> packet;
    std::array<char,wire::fragmentSize> plain;
    auto receive=[&](wire::Kind kind) {
        auto n=recv(peer.get(),packet.data(),packet.size(),MSG_TRUNC);
        CHECK(n>0 && size_t(n)<=packet.size());
        if(!failed.empty()) {
            CHECK(size_t(n)<=failed.size() && !memcmp(packet.data(),failed.data(),n));
            failed.erase(failed.begin(),failed.begin()+n);
        }
        auto h=codec.unprotect(std::span(packet).first(n),plain);
        CHECK(h && h->kind==kind);
        return *h;
    };
    CHECK(codec.protect(packet,{1,0,0,wire::Kind::open},wire::pathProbe)==packet.size());
    CHECK(send(peer.get(),packet.data(),packet.size(),0)==ssize_t(packet.size()) && lane->accept());
    receive(wire::Kind::opened);
    const auto probe=packet;
    receive(wire::Kind::opened);
    CHECK(probe==packet);
    std::vector<char> data(166667,42);
    data[0]=data[1]=0;data[2]=1;
    std::vector<double> times;
    calls=batches=0;
    constexpr unsigned frames=320;
    for(unsigned id=1;id<=frames;++id) {
        data[3]=id==1?5:1;
        const remote::TimedFrameHeader timing{{},id};
        const auto start=Clock::now();
        lane->send(data,timing);
        const auto end=Clock::now();
        CHECK(!lane->needs_key_frame());
        if(id>20)times.push_back(std::chrono::duration<double,std::micro>(end-start).count());
        CHECK(wire::emit_frame(id,timing,data,id==1,false,[&](auto h,auto bytes){
            auto got=receive(h.kind);
            CHECK(got.index==h.index && got.frame==id && got.size==h.size && got.flags==h.flags);
            CHECK(!memcmp(plain.data(),bytes.data(),bytes.size()));
            return true;
        }));
        CHECK(failed.empty());
    }
    const auto fragments=wire::fragment_count(sizeof(remote::TimedFrameHeader)+data.size());
    const auto groups=(fragments+wire::recoveryGroupSize-1)/wire::recoveryGroupSize;
    const auto dataCalls=(fragments+wire::dataBatchSize-1)/wire::dataBatchSize;
    if(reject) CHECK(batches==1 && calls==frames*fragments+groups+1);
    else if(rejectLarge) {
        const auto multi = groups - (fragments % wire::recoveryGroupSize == 1);
        CHECK(batches==frames*multi+1 && calls==frames*groups+groups+1);
    }
    else CHECK(calls==(batches?2*groups+(frames-1)*dataCalls:frames*fragments+groups));
    std::sort(times.begin(),times.end());
    std::printf("verified frames=%u calls=%u batches=%u send us p50=%.1f p95=%.1f p99=%.1f\n",
        frames,calls,batches,times[149],times[284],times[296]);
    const auto count=codec.protect(packet,{frames,0,wire::wholeFrameReplayIndex,wire::Kind::repair},{});
    CHECK(count==wire::headerSize+wire::authenticationSize);
    CHECK(send(peer.get(),packet.data(),count,0)==ssize_t(count));
    CHECK(lane->needs_key_frame());
    CHECK(send(peer.get(),packet.data(),count,0)==ssize_t(count));
    CHECK(!lane->needs_key_frame());
    std::puts("PASS oversized final frame requests one refresh only");
    for(unsigned id=frames+1;id<=frames+2;++id){
        data.resize(501);
        data.back()=char(id);
        lane->send(data,{{},id});
        CHECK(receive(wire::Kind::data).frame==id);
        CHECK(receive(wire::Kind::parity).frame==id);
    }
    const auto len=codec.protect(packet,{frames+1,0,wire::wholeFrameReplayIndex,wire::Kind::repair},{});
    CHECK(send(peer.get(),packet.data(),len,0)==ssize_t(len));
    CHECK(!lane->needs_key_frame());
    CHECK(receive(wire::Kind::data).frame==frames+1);
    CHECK(plain[sizeof(remote::TimedFrameHeader)+500]==char(frames+1));
    std::puts("PASS cached predecessor replay");
    if (!reject && !rejectLarge && batches) {
        data.resize(24000,42);
        for (int transient : {EAGAIN, ENOBUFS}) {
            pressure=transient;
            calls=batches=0;
            lane->send(data,{});
            CHECK(calls==1 && batches==1 && lane->needs_key_frame());
            lane->send(data,{});
            CHECK(calls>1 && batches>1 && !lane->needs_key_frame());
        }
        std::puts("PASS temporary queue pressure preserves segmentation");
    }
}
