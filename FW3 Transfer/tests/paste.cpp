// Never read or change the user's clipboard. Exercise the production packetizer,
// viewer scheduling and Schannel record boundaries with a synthetic clipboard.
#include <winsock2.h>
#include "loopback.hpp"
#include "../remote_clipboard.cpp"
#include "../remote_paste.hpp"
#include "../remote_tls.hpp"

namespace fw3::transfer::remote {
using namespace std::chrono_literals;
struct PasteTest {
    Outbound source;
    std::mutex lock;
    std::condition_variable_any changed;
    std::deque<Outgoing> queue;
    std::atomic_uint64_t generation{};
    std::optional<bool> result;
    size_t position{}, records{}, hoverAt{};
    bool pasted{}, ended{}, cancel{}, fail{};
    std::atomic_bool prepared{};
    TlsStream* tls{};
    void request_paste() { prepared = true; prepared.notify_one(); }
    std::optional<bool> paste_result() { return result; }
    Bytes next(bool first) {
        check(first == !source.started);
        if (fail) return {"x",1};
        return source.packet();
    }
    void send(Message kind, Bytes payload) {
        if (kind == Message::pointer) {
            check(!pasted && payload.size()==4);
            hoverAt=position;
            if (!result) result=true;
            return;
        }
        if (kind == Message::key) { check(ended && !pasted); pasted=true; return; }
        check(kind==Message::clipboard && payload.size()+5<=16384);
        if (payload[0]=='e') ended=true;
        if (payload[0]!='+') return;
        check(tls);
        std::array<char,5> header{char(kind),char(payload.size()),char(payload.size()>>8)};
        tls->write(header,payload);
        ++records;
        position+=payload.size()-1;
        if (records==1) {
            check(enqueue_viewer_message(queue,{Message::pointer,pointer_event(11,22),4}));
            check(enqueue_viewer_message(queue,{Message::button,{0,1},2}));
        }
        if (cancel) ++generation;
    }
    void run() {
        send_viewer_paste(*this,*this,{Message::key,{0x2f,0,1},3,true},lock,changed,queue,{},generation);
        check(prepared);
    }
};
void stress(bool cancel) {
    Pair pair;
    size_t writes{};
    auto make=[&](SOCKET sock,bool server){
        return TlsStream([sock](std::span<char> dest){
            int n=recv(sock,dest.data(),int(dest.size()),0);check(n>0);return size_t(n);
        },[&,sock,server](Bytes data){
            if(!server)++writes;
            while(!data.empty()){
                int n=::send(sock,data.data(),int(data.size()),0);check(n>0);data=data.subspan(n);
            }
        },server);
    };
    PasteTest test;
    constexpr size_t size=16*1024*1024+17;
    Entry e{'m',{}, {}, CF_DIB, size};
    e.bytes.resize(size);
    for(size_t i=0;i<size;++i)e.bytes[i]=char(i*31);
    test.source.entries.push_back(std::move(e));
    test.queue.push_back({Message::key,{0x2f,0,0},3});
    test.queue.push_back({Message::key,{0x1d,0,0},3});
    test.queue.push_back({Message::pointer,pointer_event(1,2),4});
    std::jthread sink([&]{
        auto tls=make(pair.server,true);
        std::array<char,16384> data{};
        for(size_t offset=0;offset<size;){
            tls.read(std::span(data).first(5));
            size_t count=static_cast<unsigned char>(data[1])+256u*static_cast<unsigned char>(data[2]);
            check(data[0]==char(Message::clipboard) && count>=2 && count<=16379 && count-1<=size-offset);
            tls.read(std::span(data).first(count));
            check(data[0]=='+' && !memcmp(data.data()+1,test.source.entries[0].bytes.data()+offset,count-1));
            offset+=count-1;
            if(cancel)break;
        }
    });
    auto tls=make(pair.client,false);
    writes=0;
    test.tls=&tls;
    test.cancel=cancel;
    test.run();
    sink.join();
    check(writes==test.records && test.pasted==!cancel && test.ended==!cancel);
    check(test.queue[0].payload[0]==0x2f && test.queue[1].payload[0]==0x1d && test.queue.back().type==Message::button);
    check(test.position==(cancel?16378:size) && test.hoverAt==(cancel?0:16378));
    std::printf("PASS bytes=%zu TLS writes=%zu pointer after=%zu bytes paste=%d\n",test.position,writes,test.hoverAt,test.pasted);
}
void ordering() {
    PasteTest interrupted;
    std::jthread release([&]{
        interrupted.prepared.wait(false);
        std::this_thread::sleep_for(15ms);
        std::lock_guard hold(interrupted.lock);
        ++interrupted.generation;
        interrupted.changed.notify_one();
    });
    auto start=std::chrono::steady_clock::now();
    interrupted.run();
    auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start);
    check(!interrupted.pasted && elapsed<500ms);
    std::printf("PASS focus lost while awaiting clipboard after %lld ms\n",elapsed.count());
    PasteTest failed;
    failed.result=false;
    failed.run();
    check(!failed.pasted);
    PasteTest aborted;
    aborted.result=true;
    aborted.fail=true;
    aborted.run();
    check(!aborted.pasted);
    PasteTest click;
    click.result=true;
    click.queue.push_back({Message::button,{0,1},2});
    click.queue.push_back({Message::pointer,pointer_event(2,3),4});
    click.run();
    check(click.pasted && click.queue.size()==2);
    std::puts("PASS preparation failure, transfer abort and click barrier");
}
}
int main(){
    using namespace fw3::transfer::remote;
    WSADATA data{};check(!WSAStartup(MAKEWORD(2,2),&data));
    ordering();stress(false);stress(true);
}
