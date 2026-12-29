// Production VideoLane and Schannel, loopback only, no installed service or peers.
#include "../remote_video_lane_win.hpp"
#include "../remote_tls.hpp"
#include "../remote_incoming_frames.hpp"
#include <ws2tcpip.h>
#include <algorithm>
#include <cstdio>
#include "repair_timeline.hpp"
#include <thread>
#include <semaphore>
using namespace fw3::transfer::remote;
using namespace std::chrono_literals;
using Clock=std::chrono::steady_clock;
#include "loopback.hpp"
void display_backlog(){
    const auto stale=Clock::now()-500ms;
    auto picture=[&](unsigned tag,std::initializer_list<int> units){
        TimedFrameHeader header{};
        header.measurements[capturedCount]=tag;
        std::vector<char> data(sizeof(header));
        std::memcpy(data.data(),&header,sizeof(header));
        for(auto type:units)data.insert(data.end(),{0,0,1,char(type),char(123)});
        return IncomingFrame{Message::timedFrame,stale,std::move(data)};
    };
    auto number=[](const IncomingFrame& f){
        check(f.type==Message::timedFrame);
        return read_timed_frame_header(f.data.data()).measurements[capturedCount];
    };
    std::vector<char> previous;
    for(int scenario=0;scenario<8;++scenario){
        IncomingFrames q;
        auto initial=picture(0,{1});
        auto second=picture(1,{7,8,5});
        switch(scenario){
        case 0:second=picture(1,{5});break;
        case 1:second=picture(1,{7,5});break;
        case 2:second=picture(1,{7,8,1,5});break;
        case 3:second.received=Clock::now()+1s;break;
        case 4:second.data.insert(second.data.begin()+sizeof(TimedFrameHeader),1024,42);break;
        case 5:initial.data[sizeof(TimedFrameHeader)-1]=char(255);break;
        case 6:second=picture(1,{8,7,5});break;
        case 7:break; // lossless CLI read
        }
        check(q.push(std::move(initial),{})&&q.push(std::move(second),{}));
        auto buffer=scenario==7?std::nullopt:std::optional{100ms};
        for(unsigned i=0;i<2;++i){
            auto f=q.take(previous,Message::ready,{},buffer);
            check(f && !f->discontinuity && number(*f)==i);
        }
    }
    IncomingFrames q;
    // Wrap the ring, then interleave ordered messages and two usable IDRs.
    for(int i=0;i<29;++i){
        check(q.push(picture(0,{1}),{}));
        check(q.take(previous,Message::ready,{}).has_value());
    }
    check(q.push(picture(1,{1}),{}));
    check(q.push({Message::sourceFps,stale,{30}},{}));
    check(q.push(picture(2,{7,8,5}),{}));
    check(q.push({Message::videoRate,stale,{40}},{}));
    check(q.push(picture(3,{7,8,5}),{}));
    check(q.push(picture(4,{1}),{}));
    auto pop=[&](){return *q.take(previous,Message::ready,{},100ms);};
    check(pop().type==Message::sourceFps);
    check(pop().type==Message::videoRate);
    auto key=pop();
    check(key.discontinuity && number(key)==3);
    auto last=pop();
    check(!last.discontinuity && number(last)==4);
    check(!q.has_newer_video());
    std::puts("PASS overdue IDR jump, parameter sets, P frames, timing, FIFO controls, wrap, final picture and CLI");
}
// Optional local check on a port excluded by Windows for UDP but available to TCP.
void excluded_udp_port(unsigned port) {
    check(port>0 && port<=65535);
    sockaddr_in local{};
    local.sin_family=AF_INET;
    local.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    local.sin_port=htons(static_cast<unsigned short>(port));
    auto address=reinterpret_cast<sockaddr*>(&local);
    SOCKET control=socket(AF_INET,SOCK_STREAM,0), probe=socket(AF_INET,SOCK_DGRAM,0);
    check(!bind(control,address,sizeof(local)));
    check(bind(probe,address,sizeof(local))==SOCKET_ERROR && WSAGetLastError()==WSAEACCES);
    closesocket(probe);
    auto host=VideoLane::bind_to(control,{},true);
    check(host && host->port() && host->port()!=port);
    Pair pair;
    auto viewer=VideoLane::bind_to(pair.client,{},false);
    check(viewer && viewer->announce(pair.client,host->port()) && host->accept() && viewer->confirm());
    closesocket(control);
    std::puts("PASS excluded UDP port, assigned port and encrypted video handshake");
}
void concurrent_video(){
    Pair pair;
    std::array<std::unique_ptr<VideoLane>,2> host,viewer;
    for(unsigned i=0;i<2;++i){
        video_datagram::Key key{};
        key[0]=char(i+1);
        host[i]=VideoLane::bind_to(pair.server,key,true);
        viewer[i]=VideoLane::bind_to(pair.client,key,false);
        check(host[i] && viewer[i] && host[i]->port());
        check(viewer[i]->announce(pair.client,host[i]->port()) && host[i]->accept() && viewer[i]->confirm());
    }
    check(host[0]->port()!=host[1]->port());
    std::array<std::binary_semaphore,2> delivered{std::binary_semaphore(0),std::binary_semaphore(0)};
    std::array<std::jthread,2> readers;
    for(unsigned i=0;i<2;++i){
        readers[i]=std::jthread([&,i](std::stop_token stop){
            viewer[i]->receive(stop,[&,i](std::vector<char>&& bytes){
                check(bytes.size()==sizeof(TimedFrameHeader)+5 && bytes.back()==char(i+1));
                delivered[i].release();
                return true;
            });
        });
    }
    for(unsigned i=0;i<2;++i){
        std::array<char,5> image{0,0,1,5,char(i+1)};
        check(host[i]->send(image,{{},1}));
    }
    for(auto& signal:delivered)check(signal.try_acquire_for(1s));
    std::puts("PASS concurrent viewer sockets, separate keys and payloads");
}
double wire_repair(bool dropWhole, bool loseFirst=false, bool oversized=false, unsigned fps=0){
    const bool middle=fps!=0;
    namespace wire=video_datagram;
    Pair pair;
    auto sender=VideoLane::bind_to(pair.server,{},true);
    auto viewer=VideoLane::bind_to(pair.client,{},false);
    check(sender && viewer);
    // A single loopback-only hop drops encrypted datagrams without touching the codec.
    SOCKET hop=socket(AF_INET,SOCK_DGRAM,0);
    sockaddr_in local{};
    local.sin_family=AF_INET;
    local.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    auto addr=reinterpret_cast<sockaddr*>(&local);
    int size=sizeof(local);
    DWORD wait=1000;
    int receiveBytes=1<<20;
    check(!setsockopt(hop,SOL_SOCKET,SO_RCVBUF,(char*)&receiveBytes,sizeof receiveBytes));
    check(!bind(hop,addr,size) && !getsockname(hop,addr,&size) &&
          !setsockopt(hop,SOL_SOCKET,SO_RCVTIMEO,(char*)&wait,sizeof wait));
    auto pass=[&](wire::Kind kind, bool drop=false){
        std::array<char,wire::datagramSize> bytes;
        sockaddr_in from{};
        int n=sizeof(from);
        int count=recvfrom(hop,bytes.data(),int(bytes.size()),0,reinterpret_cast<sockaddr*>(&from),&n);
        check(count>=int(wire::headerSize+wire::authenticationSize));
        auto h=wire::read_header(std::span(bytes).first<wire::headerSize>());
        if(h.kind!=kind)std::fprintf(stderr,"UDP kind expected=%u received=%u\n",unsigned(kind),unsigned(h.kind));
        check(h.kind==kind);
        const bool upstream=kind==wire::Kind::open || kind==wire::Kind::repair;
        check(ntohs(from.sin_port)==(upstream?viewer:sender)->port());
        local.sin_port=htons((upstream?sender:viewer)->port());
        if(!drop)check(sendto(hop,bytes.data(),count,0,addr,size)==count);
        return h;
    };
    check(viewer->announce(pair.client,ntohs(local.sin_port)));
    pass(wire::Kind::open,true); // Lose the first path probe.
    pass(wire::Kind::open);
    check(sender->accept());
    pass(wire::Kind::opened,true); // Lose the first path probe.
    pass(wire::Kind::opened);
    check(viewer->confirm());
    std::vector<char> key{0,0,1,5}, delta(oversized?wire::maximumWholeFrameReplay:12200,42);
    delta[0]=delta[1]=0;delta[2]=delta[3]=1;
    std::vector<char> successor{0,0,1,1,99};
    std::counting_semaphore<3> ack(0);
    unsigned delivered=0;
    std::jthread reader([&](std::stop_token stop){
        viewer->receive(stop,[&](std::vector<char>&& bytes){
            const auto& expected=(++delivered==1 || oversized)?key:delivered==3?successor:delta;
            check(bytes.size()==sizeof(TimedFrameHeader)+expected.size() &&
                  !memcmp(bytes.data()+sizeof(TimedFrameHeader),expected.data(),expected.size()));
            ack.release();
            return true;
        });
    });
    check(sender->send(key,{{},1}));
    pass(wire::Kind::data);pass(wire::Kind::parity);
    check(ack.try_acquire_for(1s));
    const auto start=Clock::now();
    check(sender->send(delta,{{},2}));
    for(size_t i=0;i<wire::fragment_count(delta.size()+sizeof(TimedFrameHeader));++i)
        check(pass(wire::Kind::data,dropWhole || i==2).index==i);
    auto observed=start;
    if(middle){
        std::this_thread::sleep_until(start+1000000us/fps);
        observed=Clock::now();
        check(sender->send(successor,{{},3}));
        check(pass(wire::Kind::data).frame==3);
    } else if(dropWhole){
        IdleFrameCheckpoints idle;
        const auto at=Clock::now();
        idle.sent(at);
        for(int n=0;n<=(loseFirst?1:0);++n){
            const auto due=idle.deadline(Clock::time_point::max());
            check(due!=Clock::time_point::max());
            std::this_thread::sleep_until(due);
            check(idle.take(Clock::now()));
            sender->checkpoint();
            check(pass(wire::Kind::checkpoint,loseFirst && n==0).frame==2);
        }
    }
    auto request=pass(wire::Kind::repair);
    check(request.frame==2 && request.index==(dropWhole?wire::wholeFrameReplayIndex:2));
    check(WaitForSingleObject(sender->feedback_event(),1000)==WAIT_OBJECT_0 && sender->needs_key_frame()==oversized);
    if(oversized){
        check(!sender->needs_key_frame() && sender->send(key,{{},3}));
        check(pass(wire::Kind::data).frame==3);
        pass(wire::Kind::parity);
    } else if(dropWhole){
        for(size_t i=0;i<wire::fragment_count(delta.size()+sizeof(TimedFrameHeader));++i)
            check(pass(wire::Kind::data).index==i);
    } else check(pass(wire::Kind::data).index==2);
    check(ack.try_acquire_for(1s));
    if(middle) check(ack.try_acquire_for(1s));
    const auto delay=std::chrono::duration<double,std::micro>(Clock::now()-observed).count();
    if(oversized) std::puts("PASS large final frame loss, next keyframe delivered on first request");
    else if(!middle) std::printf("PASS UDP loss %s, no keyframe reset, %.2f ms\n",
                loseFirst?"frame+checkpoint":dropWhole?"frame":"fragment",
                std::chrono::duration<double,std::milli>(Clock::now()-start).count());
    reader.request_stop();
    reader.join();
    closesocket(hop);
    check(delivered==(middle?3:2));
    return delay;
}
void missing_predecessor(){
    std::vector<double> fast,slow;
    for(int i=0;i<50;++i){
        fast.push_back(wire_repair(true,false,false,60));
        slow.push_back(wire_repair(true,false,false,30));
    }
    stats("missing predecessor after successor send, 60 fps",fast);
    stats("missing predecessor after successor send, 30 fps",slow);
}
void in_flight_repair(){
    using namespace video_datagram;
    PacketCache cache;
    cache.begin(1, fragmentSize*3+31);
    std::ranges::fill(cache.write(0),42);
    check(cache.read(1,0).empty());
    cache.sent(0);
    auto first=cache.read(1,0);
    check(first.size()==datagramSize && first[0]==42 && cache.read(1,0).empty());
    check(cache.read(1,1).empty());
    bool recovery = false;
    check(!cache.handle_replay(1,recovery,[](auto){return true;}));
    for(unsigned i=1;i<=3;++i){
        std::ranges::fill(cache.write(i),char(i));
        cache.sent(i);
    }
    check(cache.read(1,3).size()==headerSize+31+authenticationSize);
    unsigned replayed=0;
    check(cache.handle_replay(1,recovery,[&](auto){++replayed;return true;}) && replayed==4);
    check(!recovery && !cache.handle_replay(1,recovery,[](auto){return false;}));
    cache.begin(2, maximumWholeFrameReplay+1);
    cache.sent(fragment_count(maximumWholeFrameReplay+1)-1);
    auto forbidden=[](auto){check(false);return false;};
    check(!cache.handle_replay(1,recovery,forbidden) && !recovery);
    check(cache.handle_replay(2,recovery,forbidden) && recovery);
    recovery=false;
    check(!cache.handle_replay(2,recovery,forbidden) && !recovery);
    cache.begin(3, fragmentSize);
    cache.sent(0);
    check(cache.handle_replay(3,recovery,[](auto){return false;}) && recovery);
    std::puts("PASS in-flight repair, one-shot recovery for oversize and failed replay");
}
void adaptive_frame_pool() {
    using namespace video_datagram;
    constexpr size_t limit = 2 * 1024 * 1024;
    EncodedFramePool<4, limit> pool;
    std::vector<char> huge(limit + 1);
    pool.recycle(huge);
    check(huge.size() == limit + 1);
    // Start with every slot and every byte occupied by large frames.
    for (int i = 0; i < 4; ++i) {
        std::vector<char> old(limit / 4, 0x55);
        pool.recycle(old);
        check(old.empty());
    }
    unsigned hits = 0;
    Receiver receiver([&](size_t length) {
        auto bytes = pool.acquire(length);
        if (bytes.capacity() >= length) ++hits;
        return bytes;
    });
    const auto start = Clock::now();
    for (int i = 1; i <= 520; ++i) {
        const auto now = start + i * 17ms;
        const TimedFrameHeader timing{{}, i};
        std::vector<char> input(i <= 260 ? 166667 : 24001, char(i));
        // Lose a different fragment on each frame, including the short tail.
        const auto missing = (i-1) % fragment_count(input.size()+sizeof(timing));
        check(emit_frame(i,timing,input,i==1,true,[&](Header h,std::span<const char> bytes) {
            if (h.kind != Kind::data || h.index != missing) receiver.accept(h,bytes,now);
            return true;
        }));
        auto frame = receiver.take(now);
        check(frame && frame->size() == input.size()+sizeof(timing) &&
              read_timed_frame_header(frame->data()).sendStartUs == i &&
              !memcmp(frame->data()+sizeof(timing),input.data(),input.size()));
        pool.recycle(*frame);
    }
    check(hits == 518);
    std::printf("PASS adaptive pool %u/520 hits after two size drops with loss on every frame\n",hits);
}
void loss(){
    using namespace video_datagram;
    std::vector<char> frame((recoveryGroupSize+2)*fragmentSize+17);
    for(size_t i=0;i<frame.size();++i)frame[i]=char(i*131+i/73);
    struct Packet {Header header;std::vector<char> bytes;};
    std::vector<Packet> packets;
    TimedFrameHeader timing{{},17};
    check(emit_frame(1,timing,frame,true,true,[&](Header h,std::span<const char> bytes){
        packets.push_back({h,{bytes.begin(),bytes.end()}});
        return true;
    }));
    auto now=Clock::now();
    for(int pass=0;pass<2;++pass){
        for(size_t missing=0;missing<fragment_count(frame.size()+sizeof(timing));++missing){
            FrameAssembly assembly(packets.front().header,now,std::vector<char>(frame.size()+4096,0x55));
            for(auto& p:packets){
                if(p.header.kind==Kind::data && p.header.index==missing)continue;
                assembly.accept(p.header,p.bytes,now);
                assembly.accept(p.header,p.bytes,now);
            }
            check(assembly.complete() && !memcmp(assembly.bytes.data(),&timing,sizeof timing)
                && !memcmp(assembly.bytes.data()+sizeof timing,frame.data(),frame.size()));
        }
        std::ranges::reverse(packets);
    }
    FrameAssembly broken(packets.front().header,now,std::vector<char>(frame.size()+4096,0x55));
    for(auto& p:packets)if(p.header.kind!=Kind::data || p.header.index>1)
        broken.accept(p.header,p.bytes,now);
    check(!broken.complete());
    unsigned requests=0;
    broken.request_missing(now+repairDelay,[&](Header h){check(h.kind==Kind::repair && h.index==requests++);});
    check(requests==2);
    broken.accept(packets[0].header,packets[0].bytes,now);
    check(broken.complete() && !memcmp(broken.bytes.data()+sizeof timing,frame.data(),frame.size()));
    // Fragment 1 is missing while newer fragments keep arriving every 2ms.
    Receiver receiver;
    auto feed=[&](size_t index,int ms){
        auto& p=packets[index];
        receiver.accept(p.header,p.bytes,now+std::chrono::milliseconds(ms));
    };
    feed(0,0);feed(2,2);feed(3,4);feed(4,6);feed(5,8);
    check(receiver.next_expiration()==now+9ms);
    std::vector<unsigned> repairs;
    auto record=[&](Header h){repairs.push_back(h.index);};
    receiver.repair(now+8ms,record);
    check(repairs.empty());
    receiver.repair(now+9ms,record);
    check(repairs==std::vector<unsigned>{1});
    feed(1,10);feed(7,12);feed(6,13);
    receiver.repair(now+19ms,record);
    check(repairs.size()==1);
    receiver.repair(now+20ms,record);
    check(repairs==std::vector<unsigned>({1,8,9,10}));
    check(receiver.next_expiration()>now+20ms);
    for(size_t i=9;i<packets.size();++i)feed(i,21);
    auto restored=receiver.take(now+21ms);
    check(restored && !memcmp(restored->data()+sizeof timing,frame.data(),frame.size()));
    check(receiver.next_expiration()==Clock::time_point::max());
    std::puts("PASS early gap repair, reorder grace, tail loss and idle deadline");
    std::puts("PASS video recovery, duplicates, reversed packets and repair");
}
uint64_t cpu_ticks(HANDLE thread){
    FILETIME created{},exited{},kernel{},user{};
    check(GetThreadTimes(thread,&created,&exited,&kernel,&user));
    auto ticks=[](FILETIME time){return (uint64_t(time.dwHighDateTime)<<32)|time.dwLowDateTime;};
    return ticks(kernel)+ticks(user);
}
void video(){
    Pair pair;
    video_datagram::Key key{};
    for(unsigned i=0;i<key.size();i++) key[i]=char(i+1);
    auto sender=VideoLane::bind_to(pair.server,key,true),receiver=VideoLane::bind_to(pair.client,key,false);
    check(sender && receiver && receiver->announce(pair.client,sender->port()) && sender->accept() && receiver->confirm());
    std::binary_semaphore ack(0);
    std::vector<char> frame(166667,42); // ~80 Mbps at 60 fps
    frame[0]=frame[1]=0;frame[2]=1;frame[3]=5;
    auto delta=frame;
    delta[3]=1;
    auto source=[&](unsigned index) -> const auto& {return index%60==1?frame:delta;};
    IncomingFrames incoming;
    unsigned reused{};
    std::vector<char> decoded;
    std::jthread read([&](std::stop_token stop){
        receiver->receive(stop,[&](std::vector<char>&& bytes){
            if(!incoming.push({Message::timedFrame,Clock::now(),std::move(bytes)},stop))return false;
            ack.release();
            return true;
        },[&](std::size_t length){
            auto storage=incoming.video_buffer(length);
            if(storage.capacity()>=length)++reused;
            return storage;
        });
    });
    std::vector<double> sent,received;
    uint64_t start{},startCycles{},endCycles{};
    for(int i=1;i<=520;i++){
        if(i==21){
            start=cpu_ticks(read.native_handle());
            check(QueryThreadCycleTime(read.native_handle(),&startCycles));
        }
        auto t=Clock::now();
        check(sender->send(source(i),{{},i}));
        auto out=Clock::now();
        check(ack.try_acquire_for(2s));
        auto next=incoming.take(decoded,Message::timedFrame,{});
        check(next.has_value());
        decoded=std::move(next->data);
        check(decoded.size()==frame.size()+32 && read_timed_frame_header(decoded.data()).sendStartUs==i);
        check(!memcmp(source(i).data(),decoded.data()+32,frame.size()));
        if(i>20){
            sent.push_back(std::chrono::duration<double,std::micro>(out-t).count());
            received.push_back(std::chrono::duration<double,std::micro>(Clock::now()-t).count());
        }
    }
    check(QueryThreadCycleTime(read.native_handle(),&endCycles));
    std::printf("video receive cycles/frame %llu\n",(endCycles-startCycles)/500);
    std::printf("video receive CPU %.2f us/frame\n",(cpu_ticks(read.native_handle())-start)/5000.);
    read.request_stop(); read.join();
    check(reused==518);
    std::printf("PASS video payload buffers reused %u/520\n",reused);
    stats("video send",sent);stats("video verified",received);
}
void tls(){
    Pair p;
    unsigned sends=0,reads=0;
    auto make=[&](SOCKET socket,bool server){
        return TlsStream([&,socket,server](std::span<char> out){
            if(server)++reads;
            int n=recv(socket,out.data(),int(out.size()),0);check(n>0);return size_t(n);
        },[&,socket,server](std::span<const char> data){
            if(!server)++sends;
            while(data.size()){
                int n=send(socket,data.data(),int(data.size()),0);check(n>0);data=data.subspan(n);
            }
        },server);
    };
    std::vector<char> chunk(1024*1024);
    for(size_t i=0;i<chunk.size();++i)chunk[i]=char(i*131+1);
    constexpr unsigned runs=128;
    constexpr size_t edges[]={1,16383,16384,16385,65536,65537,98303,98304,98305,131072,166667,1024*1024};
    std::jthread reader([&]{
        auto stream=make(p.server,true);
        std::vector<char> out(chunk.size());
        for(auto n:edges){
            stream.read(std::span(out).first(n));
            check(!memcmp(out.data(),chunk.data(),n));
        }
        for(unsigned i=0;i<3;++i){stream.read(out);check(out==chunk);}
        for(unsigned i=0;i<runs;i++){
            stream.read(out);check(out==chunk);stream.write(std::span(out).first(1));
        }
    });
    auto stream=make(p.client,false);
    for(auto n:edges){
        auto part=std::span(chunk).first(n);
        const auto before=sends;
        stream.write(part.first(1),part.subspan(1));
        check(sends-before==(n+98303)/98304);
    }
    std::vector<double> us;
    char ack{};
    using Batch=TlsStream::Batch;
    for(auto policy:{Batch::normal,Batch::background,Batch::normal}) {
        sends=0;
        stream.write(chunk,{},policy);
        check(sends==(policy==Batch::background?32u:11u));
    }
    sends=0;
    for(unsigned i=0;i<runs;i++){
        auto t=Clock::now();
        stream.write(chunk);stream.read({&ack,1});check(ack==chunk[0]);
        us.push_back(std::chrono::duration<double,std::micro>(Clock::now()-t).count());
    }
    reader.join();
    check(sends==runs*11);
    stats("TLS 1MiB verified + ACK",us);
    std::printf("TLS data write callbacks=%u server reads incl setup=%u\n",sends,reads);
}
int main(int argc,char** argv){
    WSADATA w{};
    check(!WSAStartup(MAKEWORD(2,2),&w));
    if(argc==3 && std::string_view(argv[1])=="--excluded-udp"){
        excluded_udp_port(std::stoul(argv[2]));WSACleanup();return 0;
    }
    if(argc==2 && std::string_view(argv[1])=="--udp-only"){video();WSACleanup();return 0;}
    display_backlog();check(repair_timeline()==144);in_flight_repair();adaptive_frame_pool();loss();concurrent_video();missing_predecessor();wire_repair(false);wire_repair(true);wire_repair(true,true);wire_repair(true,false,true);video();tls();WSACleanup();}
