#include "../Android/audio_pump.hpp"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <semaphore>
#include <vector>

using namespace std::chrono_literals;
using namespace fw3::android;
using Packet = std::array<std::uint8_t, AudioFormat::packetBytes>;
using Clock = std::chrono::steady_clock;
#define check(x) do { if (!(x)) { std::fprintf(stderr, "Failed at %d\n", __LINE__); std::abort(); } } while (0)

struct Speaker {
    static inline std::atomic<int> opens{}, closes{}, writes{};
    static inline std::binary_semaphore entered{0}, resume{0}, stopped{0};
    static inline std::counting_semaphore<32> completed{0};
    static inline std::vector<std::uint8_t> played;
    static inline bool hold{}, partial{}, fail{};
    bool open() {
        ++opens;
        if (hold) {
            entered.release();
            check(resume.try_acquire_for(2s));
        }
        return !fail;
    }
    void stop() { ++closes; stopped.release(); }
    int write(std::span<const std::uint8_t> bytes, std::int64_t timeout) {
        check(timeout>0 && timeout<=20000000);
        int n=++writes;
        if (partial && n==1) return 0;
        if (partial && n==2) bytes=bytes.first(12);
        played.insert(played.end(),bytes.begin(),bytes.end());
        completed.release();
        return static_cast<int>(bytes.size()/4);
    }
};

int main(){
    using Pump=AudioPump<Speaker>;
    Packet packet{};
    for(std::size_t i=0;i<packet.size();++i)packet[i]=std::uint8_t(i%251);
    {
        Pump audio;
        audio.submit({});
        audio.submit(std::span(packet).first(3));
        check(!Speaker::opens);
        Speaker::partial=true;
        auto t=Clock::now();
        audio.submit(std::span(packet).first(192));
        check(Speaker::completed.try_acquire_for(1s));
        check(Speaker::completed.try_acquire_for(1s));
        check(Speaker::writes==3 && std::ranges::equal(Speaker::played,std::span(packet).first(192)));
        std::printf("PASS lone 1ms after zero and partial write %.2f ms\n",std::chrono::duration<double,std::milli>(Clock::now()-t).count());
        check(Speaker::stopped.try_acquire_for(2s));
        check(Speaker::closes==1 && Speaker::opens==1);
    }
    Speaker::partial=false;
    Speaker::hold=true;
    Speaker::played.clear();
    {
        Pump audio;
        audio.submit(packet);
        check(Speaker::entered.try_acquire_for(1s));
        auto t=Clock::now();
        for(int i=1;i<=7;++i){packet.fill(std::uint8_t(i));audio.submit(packet);}
        const auto us=std::chrono::duration<double,std::micro>(Clock::now()-t).count();
        std::this_thread::sleep_for(30ms);
        Speaker::resume.release();
        for(int i=0;i<4;++i)check(Speaker::completed.try_acquire_for(1s));
        check(Speaker::played.size()==packet.size()*4);
        for(std::size_t i=0;i<Speaker::played.size();++i)check(Speaker::played[i]==4+i/packet.size());
        std::printf("PASS 7 submits %.2f us during blocked device open, newest 80ms exact\n",us);
        audio.stop();
        check(Speaker::stopped.try_acquire_for(1s));
        audio.submit(packet);
        check(Speaker::entered.try_acquire_for(1s));
        audio.stop();
        packet.fill(8);
        audio.submit(packet);
        Speaker::resume.release();
        check(Speaker::stopped.try_acquire_for(1s));
        check(Speaker::entered.try_acquire_for(1s));
        Speaker::resume.release();
        check(Speaker::completed.try_acquire_for(1s));
        check(Speaker::played.size()==packet.size()*5 && std::ranges::equal(std::span(Speaker::played).last(packet.size()),packet));
    }
    check(Speaker::stopped.try_acquire_for(1s));
    const auto count=Speaker::writes.load();
    {
        Pump audio;
        audio.submit(packet);
        check(Speaker::entered.try_acquire_for(1s));
        std::this_thread::sleep_for(130ms);
        Speaker::resume.release();
        check(Speaker::stopped.try_acquire_for(2s));
        check(Speaker::writes==count);
    }
    Speaker::hold=false;
    {
        Pump audio;
        Speaker::played.clear();
        std::vector<std::uint8_t> expected;
        for(int i=0;i<300;++i) {
            packet.fill(std::uint8_t(i));
            const auto bytes=std::span(packet).first(4*(1+i*47%960));
            expected.insert(expected.end(),bytes.begin(),bytes.end());
            audio.submit(bytes);
            check(Speaker::completed.try_acquire_for(1s));
        }
        check(expected==Speaker::played);
        std::puts("PASS 300 variable-length PCM packets across ring boundaries");
    }
    check(Speaker::stopped.try_acquire_for(1s));
    const auto afterWrap=Speaker::writes.load();
    Speaker::fail=true;
    const auto opens=Speaker::opens.load();
    {
        Pump audio;
        audio.submit(packet);
        std::this_thread::sleep_for(1250ms);
        check(Speaker::opens==opens+1 && Speaker::writes==afterWrap);
    }
    std::puts("PASS idle release, stop during open, restart, stale audio, no idle retries");
}
