// Production file payload, TLS and authenticated video. Only ephemeral loopback sockets.
#define FW3_TRANSFER_APP_VERSION "test"
#include "transfer.cpp"
#include "loopback.hpp"
#include <semaphore>

namespace fw3::transfer {
void priorities(){
    Socket listener(SOCK_STREAM);
    auto addr=endpoint(htonl(INADDR_LOOPBACK),0);
    int length=sizeof(addr);
    auto* local=reinterpret_cast<sockaddr*>(&addr);
    check(!bind(listener,local,length) && !listen(listener,4) && !getsockname(listener,local,&length));
    Control file;
    for(int test=0;test<3;++test){
        file.set_remote_active(test!=0);
        auto client=connect_peer(addr,{},test==2?nullptr:&file);
        SOCKET peer=accept(listener,nullptr,nullptr);
        check(peer!=INVALID_SOCKET);
        PRIORITY_STATUS status{};
        DWORD count{};
        check(!WSAIoctl(*client,SIO_PRIORITY_HINT,nullptr,0,&status,sizeof(status),&count,nullptr,nullptr));
        check(count==sizeof(status));
        std::printf("priority %s = %u\n",test==2?"control":test?"concurrent":"standalone",unsigned(status.Sender));
        check(status.Sender==(test==1?SocketPriorityHintVeryLow:SocketPriorityHintNormal));
        if(test==0){
            Stream stream(*client,{});
            stream.apply_control(&file);
            for(bool active:{false,true,false}){
                file.set_remote_active(active);
                stream.put('x');
                int capacity{},len=sizeof(capacity);
                check(!getsockopt(*client,SOL_SOCKET,SO_SNDBUF,reinterpret_cast<char*>(&capacity),&len));
                check(capacity==(active?128*1024:transferBuffer));
                std::printf("socket send buffer=%d\n",capacity);
            }
        }
        closesocket(peer);
    }
    Control cancelled;
    std::binary_semaphore armed(0);
    std::jthread sender([&]{
        armed.release();
        try{cancelled.pace(1,1);check(false);}catch(const Error&){check(cancelled.token().stop_requested());}
    });
    armed.acquire();
    std::this_thread::sleep_for(20ms);
    auto at=Clock::now();
    cancelled.cancel();
    sender.join();
    check(Clock::now()-at<500ms);
    std::puts("PASS file priority, live transition, cancel while waiting");
}
void file_records(){
    Pair pair;
    const auto path=fs::temp_directory_path()/(L"fw3-records-"+std::to_wstring(GetCurrentProcessId()));
    std::vector<char> data(blockSize+2);
    for(size_t i=0;i<data.size();++i)data[i]=char(i*17+9);
    constexpr size_t sizes[]={0,1,4096,16383,16384,16385,blockSize,blockSize+1};
    std::jthread sender([&]{
        Stream out(pair.client,{});
        out.protect(false,{},false);
        for(auto n:sizes){
            check(out.read_number()==0);
            out.write(Data(data).first(n+1)); // include a byte belonging to the next message
        }
    });
    Stream in(pair.server,{});
    in.protect(true,{},false);
    const Progress noProgress;
    for(auto n:sizes){
        const auto targetPath=path.wstring()+L"-"+std::to_wstring(n);
        File target(CreateFileW(targetPath.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_NEW,
                                FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr));
        check(target.value!=INVALID_HANDLE_VALUE);
        Meter meter{noProgress,n};
        PayloadBuffer scratch;
        check(receive_payload(in,target,n,scratch,{},meter,0)==0);
        check(file_size(target)==n && in.get()==data[n]);
        check((n<=16384)==!scratch.storage);
        check(SetFilePointerEx(target,{},nullptr,FILE_BEGIN));
        std::vector<char> result(n);
        if(n)check(read_file(target,result)==n && !memcmp(result.data(),data.data(),n));
    }
    std::puts("PASS single-record files without scratch, multi-record gather and exact message boundaries");
}
void contention(bool limited){
    constexpr size_t rate=4*1024*1024, total=4*rate;
    auto path=fs::temp_directory_path()/(L"fw3-contention-"+std::to_wstring(GetCurrentProcessId()));
    File source(CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_NEW,
                            FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr));
    check(source.value!=INVALID_HANDLE_VALUE);
    std::vector<char> content(blockSize,57);
    for(size_t i=0;i<total;i+=content.size())write_file(source,content);
    check(SetFilePointerEx(source,{},nullptr,FILE_BEGIN));

    Control control;
    control.set_remote_active(true);
    Socket listener(SOCK_STREAM);
    auto addr=endpoint(htonl(INADDR_LOOPBACK),0);
    int length=sizeof(addr);
    auto* local=reinterpret_cast<sockaddr*>(&addr);
    check(!bind(listener,local,length) && !listen(listener,1) && !getsockname(listener,local,&length));
    auto client=connect_peer(addr,{},&control);
    auto peer=take_connection(listener);
    check(bool(peer.socket));
    std::vector<std::pair<Clock::time_point,size_t>> arrivals;
    std::jthread sink([&]{
        Stream stream(*peer.socket,{});
        stream.protect(true,{},false);
        stream.write_number(0);
        std::array<char,16384> part;
        auto first=Clock::now();
        for(size_t n=0;n<total;){
            auto size=stream.read_some(part);
            arrivals.emplace_back(Clock::now(),size);
            check(size && !memcmp(part.data(),content.data(),size));
            n+=size;
            // In the unlimited case apply backpressure solely at the consumer.
            if(!limited)std::this_thread::sleep_until(first+std::chrono::microseconds(n*1000000LL/rate));
        }
    });
    Stream stream(*client,{});
    stream.protect(false,{},false);
    stream.apply_control(&control);
    remote::video_datagram::Key key{};
    check(BCryptGenRandom(nullptr,key.data(),ULONG(key.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)>=0);
    Pair input;
    auto host=remote::VideoLane::bind_to(input.server,key,true);
    auto guest=remote::VideoLane::bind_to(input.client,key,false);
    check(bool(host));
    check(bool(guest));
    check(guest->announce(input.client,host->port()));
    check(host->accept());
    check(guest->confirm());
    std::binary_semaphore ready(0),ack(0);
    std::vector<char> frame(83333,42);
    frame[0]=frame[1]=0;frame[2]=1;frame[3]=1;
    auto first=frame;first[3]=5;
    std::jthread reader([&](std::stop_token stop){
        int sequence=0;
        guest->receive(stop,[&](std::vector<char>&& bytes){
            auto& expected=++sequence==1?first:frame;
            check(bytes.size()==frame.size()+32 && !memcmp(bytes.data()+32,expected.data(),frame.size()));
            ack.release();
            return true;
        });
    });
    constexpr int events=240;
    std::jthread echo([&]{
        Stream in(input.server,{});
        in.protect(true,{},false);
        std::array<char,9> packet{};
        for(int i=0;i<events;++i){in.read(packet);in.write(packet);}
    });
    std::vector<double> rtt,video;
    std::vector<Clock::time_point> starts;
    std::jthread viewer([&]{
        Stream channel(input.client,{});
        channel.protect(false,{},false);
        std::array<char,9> request{},reply{};
        auto origin=Clock::now();
        ready.release();
        for(int i=0;i<events;++i){
            std::this_thread::sleep_until(origin+std::chrono::microseconds(i*1000000LL/60));
            auto start=Clock::now();
            starts.push_back(start);
            check(host->send(i?frame:first,{{},i+1}));
            request[0]=char(i);
            auto a=Clock::now();
            channel.write(request);channel.read(reply);
            check(reply==request);
            rtt.push_back(std::chrono::duration<double,std::micro>(Clock::now()-a).count());
            check(ack.try_acquire_for(1s));
            video.push_back(std::chrono::duration<double,std::micro>(Clock::now()-start).count());
        }
    });
    ready.acquire();
    auto start=Clock::now();
    Progress progress{};
    Meter meter{progress,total};
    PayloadBuffer buffer;
    check(!send_payload(stream,source,total,buffer.for_payload(total),control,meter,0,limited?rate:0));
    sink.join();
    double elapsed=std::chrono::duration<double>(arrivals.back().first-start).count();
    viewer.join();reader.request_stop();reader.join();
    size_t peak=0,sum=0,begin=0;
    for(auto [at,size]:arrivals){
        sum+=size;
        while(at-arrivals[begin].first>=16667us)sum-=arrivals[begin++].second;
        peak=std::max(peak,sum);
    }
    // Approximate one shared FIFO at 100 Mbps using the measured file delivery times.
    std::vector<double> queue;
    auto end=start;
    auto transmit=[&](Clock::time_point at,size_t bytes){
        end=std::max(end,at)+std::chrono::nanoseconds(bytes*80);
    };
    auto next=arrivals.begin();
    for(auto at:starts){
        while(next!=arrivals.end() && next->first<=at){
            transmit(next->first,next->second);
            ++next;
        }
        queue.push_back(std::max(0.,std::chrono::duration<double,std::micro>(end-at).count()));
        transmit(at,frame.size());
    }
    std::printf("%s file 16 MiB seconds=%.3f peak in 16.67ms=%zu bytes\n",limited?"limited":"unlimited + slow receiver",elapsed,peak);
    stats("measured input TLS echo",rtt);
    stats("measured video + echo",video);
    if(limited)stats("simulated 100Mbps queue",queue);
}
}
int main(){
    using namespace fw3::transfer;
    Network net;
    file_records();
    priorities();
    contention(true);
    contention(false);
}
