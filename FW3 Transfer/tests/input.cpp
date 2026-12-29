#include <winsock2.h>
#include "loopback.hpp"
#include "../remote_input_queue.hpp"
#include "../remote_input_focus.hpp"
#include "../remote_viewer_feedback.hpp"
#include "../remote_viewer_route.hpp"
#include <semaphore>
#include "../remote_tls.hpp"
#include "../remote_gamepad_queue.hpp"
#include "../remote_gamepad_win.hpp"
#include <atomic>
#include <cstdio>
#include <thread>
#include <stdexcept>
using namespace fw3::transfer::remote;
using namespace std::chrono_literals;
void require(bool ok){if(!ok)throw std::runtime_error("input check failed");}

void switch_under_pressure(){
    std::stop_source viewer, stale(std::nostopstate);
    {
        ViewerRoute old(viewer.get_token(),true);
        stale=old.switch_request();
    }
    ViewerRoute direct(viewer.get_token(),true);
    require(stale.request_stop() && !direct.token().stop_requested());
    Pair pair;
    int small=4096;
    check(!setsockopt(pair.client,SOL_SOCKET,SO_SNDBUF,(char*)&small,sizeof small));
    u_long nonblocking=1;
    check(!ioctlsocket(pair.client,FIONBIO,&nonblocking));
    std::array<char,16384> bytes{};
    // Peer never reads. Keep the writer unavailable until cancellation completes.
    std::binary_semaphore full(0),release(0),waiting(0),done(0);
    std::jthread writer([&]{
        while(send(pair.client,bytes.data(),int(bytes.size()),0)>0){}
        check(WSAGetLastError()==WSAEWOULDBLOCK);
        full.release();
        release.acquire();
    });
    IncomingFrames frames;
    std::jthread display([&]{
        std::vector<char> previous;
        waiting.release();
        check(!frames.take(previous,Message::ready,direct.token()));
        done.release();
    });
    check(full.try_acquire_for(2s) && waiting.try_acquire_for(2s));
    std::stop_callback disconnect(direct.token(),[&]{check(!shutdown(pair.client,SD_BOTH));});
    auto request=direct.switch_request();
    auto start=std::chrono::steady_clock::now();
    check(request.request_stop() && done.try_acquire_for(2s));
    const auto elapsed=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count();
    release.release();
    require(direct.cancelled() && !viewer.stop_requested());
    ViewerRoute lan(viewer.get_token(),false),retry(viewer.get_token(),true);
    require(!lan.switch_request().stop_possible() && !request.request_stop());
    require(!lan.token().stop_requested() && !retry.token().stop_requested());
    viewer.request_stop();
    require(lan.token().stop_requested() && retry.token().stop_requested());
    std::printf("PASS full TCP send buffer, writer paused, display stop %.1f us, stale dialog and viewer cancellation\n",elapsed);
}

void stalled_display(){
    auto target=CreateWindowExW(0,L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
    require(target!=nullptr);
    struct Script {
        int index{};
        std::stop_source end;
        Message receive(std::vector<char>&,std::chrono::microseconds*,const Channel::ReceiveBuffer& buffer) {
            auto emit=[&](Message type,char value,size_t size=1){
                buffer(type,size).assign(size,value);
                ++index;
                return type;
            };
            // The display thread consumes nothing. Fill all 32 queue slots.
            if(index<32) return index==15 ? emit(Message::sourceFps,30) :
                emit(Message::timedFrame,char(index),4096);
            switch(index){
            case 32: case 33: return emit(Message::cursorShape,char(CursorShape::hand));
            case 34: case 35: return emit(Message::inputStatus,char(InputStatus::hostNeedsElevation));
            case 36: return emit(Message::gamepadStatus,1);
            case 37: return emit(Message::audioStatus,char(AudioState::ready));
            default: end.request_stop();return emit(Message::audioSamples,42,audioPacketBytes);
            }
        }
    } script;
    IncomingFrames frames;
    ViewerFeedback feedback(target,true,true,true);
    std::atomic<AudioState> audio{AudioState::starting};
    bool gamepad=false;
    std::binary_semaphore samples(0);
    std::jthread reader([&]{
        feedback.read(script,frames,script.end.get_token(),[&](std::span<const char> data){
            check(data.size()==audioPacketBytes && data.front()==42);
            samples.release();
        },audio,[&](bool on){gamepad=on;});
    });
    const bool arrived=samples.try_acquire_for(2s);
    script.end.request_stop();
    reader.join();
    require(arrived && gamepad && audio==AudioState::ready && script.index==39);
    MSG event{};
    auto pop=[&]{return PeekMessageW(&event,target,WM_APP,WM_APP+99,PM_REMOVE)!=0;};
    require(pop() && event.message==ViewerFeedback::cursorChanged && event.wParam==WPARAM(CursorShape::hand));
    require(pop() && event.message==ViewerFeedback::inputStatusChanged && event.wParam==WPARAM(InputStatus::hostNeedsElevation));
    require(!pop());
    std::vector<char> previous;
    auto type=Message::ready;
    for(int i=0;i<32;++i){
        auto packet=frames.take(previous,type,{});
        require(packet.has_value());
        type=packet->type;
        previous=std::move(packet->data);
        require(i==15 ? type==Message::sourceFps && previous.front()==30 :
            type==Message::timedFrame && previous.size()==4096 && previous.front()==char(i));
    }
    auto pad=[](bool){check(false);};
    ViewerFeedback restricted(target,false,false,false);
    for(auto id:{Message::inputStatus,Message::cursorShape,Message::audioStatus,Message::gamepadStatus}){
        for(int value:{-1,0,255}){
            if(value==0 && id==Message::inputStatus)continue;
            const char byte=char(value);
            bool refused=false;
            try{restricted.dispatch(id,std::span(&byte,value<0?0:1),audio,pad);}
            catch(const fw3::transfer::Error&){refused=true;}
            require(refused);
        }
    }
    require(!pop() && DestroyWindow(target));
    std::puts("PASS stalled display: cursor, input warning, gamepad and audio bypass 32 queued items, ordered FPS, malformed feedback");
}

void focus_transitions(){
    ViewerInputFocus focus;
    using Change = ViewerInputFocus::Change;
    std::deque<Outgoing> q;
    auto dispatch = [&](UINT message, Change expected){
        const auto action = focus.message(message);
        require(action == expected);
        if(action == Change::suspend || action == Change::reset)
            require(enqueue_viewer_message(q,{Message::release}));
    };
    require(!focus.active());
    dispatch(WM_SETFOCUS,Change::resume);
    require(enqueue_viewer_message(q,{Message::sourceFps,{30},1}));
    require(enqueue_viewer_message(q,{Message::key,{0x2f,0,1},3,true}));
    require(enqueue_viewer_message(q,{Message::button,{0,1},2}));
    dispatch(WM_ENTERMENULOOP,Change::suspend);
    dispatch(WM_ENTERMENULOOP,Change::none);
    dispatch(WM_KILLFOCUS,Change::none);
    dispatch(WM_EXITMENULOOP,Change::none);
    dispatch(WM_SETFOCUS,Change::none);
    require(!focus.active());
    dispatch(WM_EXITMENULOOP,Change::resume);
    std::array<Outgoing,inputBatchLimit> batch;
    require(take_viewer_messages(q,batch)==1 && batch[0].type==Message::release);
    require(take_viewer_messages(q,batch)==1 && batch[0].type==Message::sourceFps && q.empty());
    require(focus.popup(true)==Change::suspend);
    dispatch(WM_ENTERMENULOOP,Change::none);
    dispatch(WM_CANCELMODE,Change::none);
    dispatch(WM_EXITMENULOOP,Change::none);
    require(!focus.active() && focus.popup(false)==Change::resume);
    require(focus.popup(true)==Change::suspend);
    dispatch(WM_KILLFOCUS,Change::none);
    require(focus.popup(false)==Change::none && !focus.active());
    dispatch(WM_SETFOCUS,Change::resume);
    dispatch(WM_ENTERSIZEMOVE,Change::suspend);
    dispatch(WM_ENTERMENULOOP,Change::none);
    dispatch(WM_EXITSIZEMOVE,Change::none);
    dispatch(WM_EXITMENULOOP,Change::resume);
    dispatch(WM_CANCELMODE,Change::reset);
    require(focus.active());
    dispatch(WM_KILLFOCUS,Change::suspend);
    dispatch(WM_CANCELMODE,Change::none);
    require(!focus.active());
    std::puts("PASS nested menus, focus loss, popup, move/size, cancellation, release barrier");
}

void ordered_input(){
    std::deque<Outgoing> q;
    for(unsigned i=0;i<8000;++i)
        require(enqueue_viewer_message(q,{Message::pointer,pointer_event(i,8000-i),4}));
    require(q.size()==1 && q.front().payload==pointer_event(7999,1));
    require(enqueue_viewer_message(q,{Message::button,{0,1},2}));
    for(unsigned i=0;i<4000;++i)
        require(enqueue_viewer_message(q,{Message::relativePointer,pointer_event(1,0xffff),4}));
    require(q.size()==3 && q.back().payload==pointer_event(4000,0x10000-4000));
    require(enqueue_viewer_message(q,{Message::relativePointer,pointer_event(32000,0),4}));
    require(q.size()==4); // avoid signed overflow when merging
    require(enqueue_viewer_message(q,{Message::button,{0,0},2}));
    require(enqueue_viewer_message(q,{Message::key,{0x2f,0,1},3,true}));
    require(enqueue_viewer_message(q,{Message::key,{0x2f,0,0},3}));
    require(enqueue_viewer_message(q,{Message::sourceFps,{30},1}));
    std::array<Outgoing,inputBatchLimit> batch;
    require(take_viewer_messages(q,batch)==5 && batch[1].type==Message::button && batch[4].payload[1]==0);
    require(take_viewer_messages(q,batch)==1 && batch[0].paste);
    require(take_viewer_messages(q,batch)==1 && batch[0].type==Message::key && !batch[0].paste);
    for(unsigned i=0;i<255;++i)require(enqueue_viewer_message(q,{Message::key,{1,0,1},3}));
    require(enqueue_viewer_message(q,{Message::release}));
    require(q.size()==2 && q.front().type==Message::release && q.back().type==Message::sourceFps);
    require(take_viewer_messages(q,batch)==1 && batch[0].type==Message::release);
    require(take_viewer_messages(q,batch)==1 && batch[0].type==Message::sourceFps);
    require(enqueue_viewer_message(q,{Message::key,{1,0,1},3,false,1}));
    require(enqueue_viewer_message(q,{Message::key,{1,0,0},3,false,2}));
    require(take_viewer_messages(q,batch)==1 && batch[0].inputGeneration==1);
    require(take_viewer_messages(q,batch)==1 && batch[0].inputGeneration==2);
    std::puts("PASS pointer flood, click order, relative sum, paste, release and generation boundaries");
}

void wire(bool combined){
    Pair pair;
    unsigned writes=0;
    auto make=[&](SOCKET socket,bool server){
        return TlsStream([socket](std::span<char> out){
            int n=recv(socket,out.data(),int(out.size()),0);check(n>0);return size_t(n);
        },[&,socket,server](std::span<const char> data){
            if(!server)++writes;
            while(!data.empty()){
                int n=send(socket,data.data(),int(data.size()),0);check(n>0);data=data.subspan(n);
            }
        },server);
    };
    const std::array<Outgoing,4> group{{
        {Message::pointer,pointer_event(123,456),4},{Message::button,{0,1},2},
        {Message::button,{0,0},2},{Message::key,{0x2f,0,1},3}}};
    constexpr unsigned runs=500;
    std::jthread read([&]{
        auto stream=make(pair.server,true);
        for(unsigned i=0;i<runs;++i){
            for(const auto& wanted:group){
                std::array<char,5> header{};
                stream.read(header);
                check(header[0]==char(wanted.type) && header[1]==char(wanted.size) &&
                      !header[2] && !header[3] && !header[4]);
                std::array<char,4> received{};
                stream.read(std::span(received).first(wanted.size));
                check(received==wanted.payload);
            }
            stream.write({"y",1});
        }
    });
    auto stream=make(pair.client,false);
    std::vector<double> times;
    writes=0;
    for(unsigned i=0;i<runs;++i){
        auto start=std::chrono::steady_clock::now();
        InputPacket packet;
        for(const auto& entry:group){
            check(packet.append(entry));
            if(!combined){stream.write(std::span(packet.bytes).first(packet.used));packet.used=0;}
        }
        if(combined)stream.write(std::span(packet.bytes).first(packet.used));
        char reply{};
        stream.read({&reply,1});check(reply=='y');
        times.push_back(std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count());
    }
    read.join();
    require(writes==runs*(combined?1:4));
    std::printf("TLS writes=%u ",writes);
    stats(combined?"batch":"single",times);
}

int main() try {
    stalled_display();
    focus_transitions();
    ordered_input();
    WSADATA data{};
    require(!WSAStartup(MAKEWORD(2,2),&data));
    switch_under_pressure();
    wire(false); wire(true);
    WSACleanup();
    GamepadQueue q;
    using Time=GamepadQueue::Time;
    const Time start{};
    GamepadReport a{},b{},axis{};
    set_gamepad_field(a,0,0x1000);
    set_gamepad_field(b,0,0x2000);
    require(!q.push({}) && !q.take(start) && q.deadline()==Time::max());
    require(q.push(a) && !q.push(a) && q.push({}));
    require(q.take(start)==a && q.take(start)==GamepadReport{} && !q.take(start));
    require(q.deadline()==Time::max());
    GamepadReport trigger{};
    trigger[2]=1;
    require(q.push(trigger) && q.push({}));
    require(q.take(start)==trigger && q.take(start)==GamepadReport{});
    for(unsigned i=1;i<=4000;++i){
        set_gamepad_field(axis,4,static_cast<std::uint16_t>(i));
        require(q.push(axis));
    }
    require(!q.take(start+7ms) && q.take(start+8ms)==axis && !q.take(start+9ms));
    require(q.held() && q.deadline()==start+258ms && q.take(start+258ms)==axis);
    require(q.push({}) && q.take(start+258ms)==GamepadReport{} && !q.held());
    require(q.deadline()==Time::max());
    require(q.push(a) && q.take(start+300ms)==a);
    for(unsigned i=0;i<1024;++i) q.push(i%2?a:b);
    q.push({});
    for(unsigned i=0;i<33;++i)q.take(start+400ms+10ms*i);
    require(!q.held() && q.deadline()==Time::max());
    std::puts("PASS fast tap, 4000 axes, held refresh, idle, bounded overload, neutral release");
    std::atomic_uint notifications{};
    for(int i=0;i<5;++i){
        GamepadSource source([&](const GamepadReport& r){if(valid_gamepad_report(r))++notifications;});
        require(source.listening());
        if(!i)std::this_thread::sleep_for(1200ms);
    }
    std::printf("PASS GameInput subscribe/unsubscribe x5, reports=%u\n",notifications.load());
} catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
