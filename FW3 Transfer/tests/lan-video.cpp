// Short, synthetic video-only LAN test. Pipe the Linux sender's stdout through
// SSH directly to the Windows receiver. It carries a disposable session key.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>
#ifdef _WIN32
#include "../remote_video_lane_win.hpp"
#include <ws2tcpip.h>
#include <semaphore>
#else
#include "../Linux/video_lane.cpp"
#include <arpa/inet.h>
#include <openssl/rand.h>
namespace fw3::transfer::linux_host { volatile std::sig_atomic_t stopping{}; }
#endif

using namespace std::chrono_literals;
using namespace fw3::transfer;
namespace wire = remote::video_datagram;
using Timer = std::chrono::steady_clock;
constexpr unsigned frames = 240;
size_t frame_bytes(unsigned rate) { return (rate * 1000000u + 479) / 480; }
char pattern(unsigned id, size_t i) { return char((id * 71 + i * 233) & 255); }

#ifdef _WIN32
int main(int argc, char** argv) {
    if (argc != 3) return 2;
    WSADATA w{};
    if (WSAStartup(MAKEWORD(2,2), &w)) return 1;
    sockaddr_in local{}, peer{};
    local.sin_family = peer.sin_family = AF_INET;
    if (inet_pton(AF_INET, argv[1], &local.sin_addr)!=1 || inet_pton(AF_INET, argv[2], &peer.sin_addr)!=1) return 2;
    wire::Key key{};
    unsigned rate{}, port{};
    if (std::scanf("%u%u", &rate, &port)!=2 || !rate || rate>80 || !port || port>65535) return 2;
    for (auto& byte : key) {
        unsigned value{};
        if (std::scanf("%2x",&value)!=1) return 2;
        byte=static_cast<unsigned char>(value);
    }
    peer.sin_port=htons(static_cast<unsigned short>(port));
    SOCKET route=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    if (bind(route,reinterpret_cast<sockaddr*>(&local),sizeof local) ||
        connect(route,reinterpret_cast<sockaddr*>(&peer),sizeof peer)) return 3;
    auto lane=remote::VideoLane::bind_to(route,key,false);
    if (!lane || !lane->announce(route,static_cast<uint16_t>(port)) || !lane->confirm()) {
        std::fprintf(stderr,"UDP confirmation failed\n");
        return 4;
    }
    closesocket(route);
    std::binary_semaphore done(0);
    unsigned last{}, received{}, bad{};
    std::vector<double> gaps;
    Timer::time_point previous{};
    std::jthread reader([&](std::stop_token stop) {
        lane->receive(stop,[&](std::vector<char>&& bytes){
            const auto now=Timer::now();
            if (bytes.size()!=sizeof(remote::TimedFrameHeader)+frame_bytes(rate)) { ++bad;return false; }
            const auto id=remote::read_timed_frame_header(bytes.data()).measurements[0];
            const auto* prefix=bytes.data()+sizeof(remote::TimedFrameHeader);
            if (prefix[0] || prefix[1] || prefix[2]!=1 || (prefix[3]!=1 && prefix[3]!=5) ||
                id<=last || id>frames) { ++bad;return false; }
            for (size_t i=4;i<frame_bytes(rate);++i)
                if(bytes[sizeof(remote::TimedFrameHeader)+i]!=pattern(id,i)){++bad;return false;}
            if(last)gaps.push_back(std::chrono::duration<double,std::milli>(now-previous).count());
            previous=now;
            ++received;
            last=id;
            if(id==frames)done.release();
            return id!=frames;
        });
    });
    (void)done.try_acquire_for(5500ms);
    reader.request_stop();
    reader.join();
    if (gaps.empty()) return 5;
    std::sort(gaps.begin(),gaps.end());
    std::printf("rx rate=%u received=%u/%u bad=%u p50=%.2f p95=%.2f p99=%.2f max=%.2f above33=%zu\n",
        rate,received,frames,bad,gaps[gaps.size()/2],gaps[gaps.size()*95/100],
        gaps[gaps.size()*99/100],gaps.back(),size_t(std::ranges::count_if(gaps,[](double ms){return ms>33.34;})));
    lane.reset();
    WSACleanup();
    return bad?6:received==frames?0:7;
}
#else
static unsigned calls, large, errors, parity;
static bool dropOne, dropped;
extern "C" ssize_t __real_send(int,const void*,size_t,int);
extern "C" ssize_t __wrap_send(int fd,const void* data,size_t size,int flags) {
    ++calls;
    large += size>wire::datagramSize*wire::recoveryGroupSize;
    const auto* bytes=static_cast<const char*>(data);
    const auto h=wire::read_header(std::span<const char,wire::headerSize>(bytes,wire::headerSize));
    if(h.kind==wire::Kind::parity)++parity;
    if(dropOne && !dropped && h.kind==wire::Kind::data && h.frame==5 && h.index==0){
        dropped=true;
        if(size<=wire::datagramSize)return static_cast<ssize_t>(size);
        const auto left=size-wire::datagramSize;
        if(__real_send(fd,bytes+wire::datagramSize,left,flags)==static_cast<ssize_t>(left))
            return static_cast<ssize_t>(size);
        ++errors;
        return -1;
    }
    const auto result=__real_send(fd,data,size,flags);
    if(result<0)++errors;
    return result;
}
int main(int argc,char** argv){
    dropOne=argc==4 && !std::strcmp(argv[3],"drop-one");
    if(argc!=3 && !dropOne)return 2;
    const auto rate=unsigned(std::atoi(argv[2]));
    sockaddr_in local{};
    local.sin_family=AF_INET;
    if(!rate || rate>80 || inet_pton(AF_INET,argv[1],&local.sin_addr)!=1)return 2;
    linux_host::Fd route(socket(AF_INET,SOCK_STREAM,0));
    if(bind(route.get(),reinterpret_cast<sockaddr*>(&local),sizeof local))return 3;
    wire::Key key{};
    if(RAND_bytes(key.data(),key.size())!=1)return 3;
    auto lane=linux_host::VideoLane::bind_to(route.get(),key);
    if(!lane || !lane->port())return 3;
    std::printf("%u %u ",rate,unsigned(lane->port()));
    for(auto byte:key)std::printf("%02x",unsigned(byte));
    std::puts("");
    std::fflush(stdout);
    pollfd feedback{lane->fd(),POLLIN,0};
    if(poll(&feedback,1,4000)!=1 || !lane->accept())return 4;
    std::vector<char> frame(frame_bytes(rate));
    const auto origin=Timer::now()+20ms;
    unsigned resets{}, late{};
    bool recover=false;
    auto until=[&](auto due) {
        while(Timer::now()<due) {
            const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(due-Timer::now()).count();
            if(ns<=0)break;
            const timespec delay{0,long(ns)};
            if(ppoll(&feedback,1,&delay,nullptr)<=0)break;
            if(lane->needs_key_frame()){recover=true;++resets;}
        }
    };
    for(unsigned id=1;id<=frames;++id){
        for(size_t i=4;i<frame.size();++i)frame[i]=pattern(id,i);
        const auto due=origin+std::chrono::microseconds((id-1)*1000000/60);
        until(due);
        if(Timer::now()>due+2ms)++late;
        frame[2]=1;
        frame[3]=recover||id%60==1?5:1;
        recover=false;
        lane->send(frame,{{id},id});
    }
    until(Timer::now()+50ms);
    lane->checkpoint();
    until(Timer::now()+180ms);
    std::fprintf(stderr,"tx batch=%zu rate=%u calls=%u large=%u errors=%u resets=%u late=%u parity=%u dropped=%d\n",
                 wire::dataBatchSize,rate,calls,large,errors,resets,late,parity,int(dropped));
}
#endif
