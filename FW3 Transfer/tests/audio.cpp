#include "../remote_audio.hpp"
#include <thread>
#include <cstdio>
#include <stdexcept>
#include <algorithm>
using namespace std::chrono_literals;
namespace r=fw3::transfer::remote;
using Clock=std::chrono::steady_clock;
using Packet=std::array<char,r::audioPacketBytes>;
static void require(bool ok){if(!ok)throw std::runtime_error("audio buffer check failed");}
static std::atomic<size_t> consumed{}, target{}, gaps{};
static void observe(std::span<const char> data){
    const auto before=consumed.load();
    if(data.empty() && before && before<target.load())++gaps;
    if(!data.empty())consumed+=data.size();
}
#include "audio-test-source.cpp"

static bool device_test() {
    r::AudioBuffer buffer(5);
    r::AudioRequest playback;
    std::atomic state{r::AudioState::starting};
    std::jthread device([&](std::stop_token stop){
        r::play_remote_audio(stop,buffer,playback,state,[]{});
    });
    auto waitState=[&](r::AudioState expected){
        auto end=Clock::now()+3s;
        while(state.load()!=expected && Clock::now()<end)std::this_thread::sleep_for(2ms);
        require(state.load()==expected);
    };
    bool ok=true;
    for(unsigned packets:{1u,4u,100u}){
        consumed=0;
        gaps=0;
        target=packets*r::audioPacketBytes;
        playback.set(true);
        waitState(r::AudioState::ready);
        const auto start=Clock::now();
        for(unsigned i=0;i<packets;++i){
            std::this_thread::sleep_until(start+20ms*i+1ms*((i*7)%17));
            buffer.write(Packet{});
        }
        const auto deadline=Clock::now()+300ms;
        while(consumed<target.load() && Clock::now()<deadline)std::this_thread::sleep_for(1ms);
        const auto elapsed=Clock::now()-start;
        playback.set(false);
        waitState(r::AudioState::starting);
        std::printf("Silent WASAPI %u ms clip: delivered %zu/%zu bytes after %.2f ms, empty callbacks inside clip=%zu\n",
            packets*20,consumed.load(),target.load(),std::chrono::duration<double,std::milli>(elapsed).count(),gaps.load());
        ok &= consumed==target.load() && !gaps;
    }
    device.request_stop();
    device.join();
    return ok;
}
int main(int argc,char** argv)try{
    bool ok=argc!=2 || std::string_view(argv[1])!="--device" || device_test();
    Packet p{},out{};
    r::AudioBuffer live,buffer(5);
    p.fill(42);
    live.write(p);
    require(live.read(out)==p.size() && out==p);
    for(int i=0;i<5;++i)buffer.write(p);
    for(int i=0;i<5;++i)require(buffer.read(out)==out.size() && out==p);
    require(!buffer.read(out));
    for(unsigned packets=1;packets<5;++packets){
        buffer.clear();
        for(unsigned i=0;i<packets;++i){p.fill(char(i+1));buffer.write(p);}
        require(!buffer.read(out));
        std::this_thread::sleep_for(110ms);
        size_t total{};
        for(unsigned i=0;i<packets;++i){
            for(int half=0;half<2;++half){
                auto data=std::span(out).first(out.size()/2);
                auto got=buffer.read(data);
                if(got)require(got==data.size() && std::ranges::all_of(data,[&](char c){return c==char(i+1);}));
                total+=got;
            }
        }
        std::printf("clip %u ms: %zu/%zu bytes\n",20*packets,total,p.size()*packets);
        ok &= total==p.size()*packets;
        require(!buffer.read(out));
    }
    buffer.write(p);
    buffer.clear();
    std::this_thread::sleep_for(110ms);
    require(!buffer.read(out));
    buffer.write(p);
    std::this_thread::sleep_for(215ms);
    require(!buffer.read(out));
    for(int i=1;i<=12;++i){p.fill(char(i));buffer.write(p);}
    for(int i=4;i<=12;++i){
        p.fill(char(i));
        require(buffer.read(out)==out.size() && out==p);
    }
    std::puts("PASS unbuffered capture, steady playback, stale expiry, clear and ring wrap");
    return ok?0:1;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 2;}
