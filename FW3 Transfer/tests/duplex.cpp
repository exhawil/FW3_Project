// Exercise the raw simultaneous read/write path used underneath remote Schannel.
#define FW3_TRANSFER_APP_VERSION "test"
#include "transfer.cpp"
#include "loopback.hpp"

namespace fw3::transfer {
using namespace std::chrono_literals;
double micros(Clock::time_point start) { return std::chrono::duration<double,std::micro>(Clock::now()-start).count(); }
void cancel_reads(bool close) {
    std::vector<double> times;
    for (int i=0;i<12;++i) {
        Pair pair;
        nonblocking(pair.client);
        std::stop_source cancel;
        Stream stream(pair.client,cancel.get_token());
        std::binary_semaphore started(0),finished(0);
        std::jthread read([&] {
            started.release();
            try { stream.get(3s); check(false); } catch (const Error&) { check(cancel.stop_requested()); }
            finished.release();
        });
        started.acquire();
        std::this_thread::sleep_for(i==0 ? 1050ms : 12ms);
        const auto start=Clock::now();
        cancel.request_stop();
        if(close)shutdown(pair.client,SD_BOTH);
        check(finished.try_acquire_for(1s));
        times.push_back(micros(start));
    }
    stats(close?"channel stop + shutdown":"stop token only",times);
    check(times[times.size()/2]<50000);
}
void deadlines() {
    Pair pair;
    nonblocking(pair.client);
    Stream stream(pair.client,{});
    // Force reuse of the receive event after a successful asynchronous completion.
    std::jthread sender([&]{
        std::this_thread::sleep_for(25ms);
        check(::send(pair.server,"a",1,0)==1);
    });
    check(stream.get(1s)=='a');
    sender.join();
    const auto start=Clock::now();
    try { stream.get(40ms); check(false); } catch (const StreamTimeout&) {}
    check(Clock::now()-start>=35ms && Clock::now()-start<500ms);
    std::printf("PASS silent peer deadline %.1f ms\n",micros(start)/1000);
}
void pressure() {
    Pair pair;
    int capacity=4096;
    check(!setsockopt(pair.client,SOL_SOCKET,SO_SNDBUF,(char*)&capacity,sizeof capacity));
    check(!setsockopt(pair.server,SOL_SOCKET,SO_RCVBUF,(char*)&capacity,sizeof capacity));
    nonblocking(pair.client);
    std::stop_source stop;
    Stream channel(pair.client,stop.get_token());
    std::binary_semaphore started(0),done(0);
    std::jthread writer([&] {
        std::vector<char> frame(1024*1024,42);
        started.release();
        try { for(;;)channel.write(frame,Clock::now()+5s); }
        catch(const Error&) { check(stop.stop_requested()); }
        done.release();
    });
    started.acquire();
    std::this_thread::sleep_for(100ms);
    std::vector<double> times;
    for(int i=0;i<50;++i) {
        const auto start=Clock::now();
        char byte=char(i);
        check(::send(pair.server,&byte,1,0)==1);
        check(channel.get(1s)==byte);
        times.push_back(micros(start));
    }
    check(!done.try_acquire());
    std::binary_semaphore waiting(0), readerDone(0);
    std::jthread reader([&] {
        waiting.release();
        try { channel.get(3s); check(false); }
        catch(const Error&) { check(stop.stop_requested()); }
        readerDone.release();
    });
    waiting.acquire();
    std::this_thread::sleep_for(10ms);
    const auto start=Clock::now();
    stop.request_stop();
    check(done.try_acquire_for(1s));
    check(readerDone.try_acquire_for(1s));
    std::printf("PASS full send buffer, both directions stopped in %.1f us\n",micros(start));
    stats("opposite direction input",times);
}
void encrypted(int count=1200) {
    Pair pair;
    nonblocking(pair.client);
    nonblocking(pair.server);
    constexpr size_t size=16384*5+3;
    std::vector<char> sample(size,17);
    std::jthread host([&] {
        Stream stream(pair.server,{});
        remote::TlsStream tls([&](Bytes b){return stream.read_some(b);},[&](Data d){stream.write(d);},true);
        std::array<char,9> request{};
        std::jthread writer([&]{
            for(int i=0;i<count;++i)tls.write(sample);
        });
        for(int i=0;i<count;++i) {
            tls.read(request);
            check(request[0]==char(i));
        }
    });
    Stream stream(pair.client,{});
    remote::TlsStream tls([&](Bytes b){return stream.read_some(b);},[&](Data d){stream.write(d);},false);
    std::vector<char> frame(size);
    const auto start=Clock::now();
    std::jthread input([&] {
        std::array<char,9> request{};
        for(int i=0;i<count;++i) {
            request[0]=char(i);
            tls.write(request);
        }
    });
    for(int i=0;i<count;++i) {
        tls.read(frame);
        check(frame==sample);
    }
    input.join();
    host.join();
    std::printf("PASS duplex TLS %d frames, %d inputs, %.1f MiB/s\n",count,count,count*size/1048576.*1e6/micros(start));
}
}
int main(int argc, char** argv) {
    using namespace fw3::transfer;
    Network network;
    if (argc==2 && std::string_view(argv[1])=="--throughput") {
        encrypted(9600);
        return 0;
    }
    cancel_reads(false);
    cancel_reads(true);
    deadlines();
    pressure();
    for(int i=0;i<3;++i)encrypted();
}
