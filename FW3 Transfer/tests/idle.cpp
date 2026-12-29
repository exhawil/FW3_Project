#include "../remote_video_datagram.hpp"
#include <cstdio>
#include <stdexcept>

using namespace std::chrono_literals;
using namespace fw3::transfer::remote;
using namespace fw3::transfer::remote::video_datagram;
using Time = std::chrono::steady_clock::time_point;

static void require(bool ok) {
    if (!ok) throw std::runtime_error("unexpected video deadline or recovery");
}

// Serialize real emitted packet sizes through a fixed-rate FIFO. No socket,
// loss simulation or decoder. Count queueing at the start of each frame.
static void protection_budget() {
    const Time start{};
    RepairProtection policy;
    require(!policy.active(start));
    policy.requested(start);
    policy.requested(start+99ms);
    require(policy.active(start+99ms) && !policy.active(start+100ms));
    policy.requested(start+101ms);
    require(!policy.active(start+499ms));
    policy.requested(start+500ms);
    require(policy.active(start+500ms) && !policy.active(start+600ms));
    const std::vector<char> payload(166667,42);
    struct Stats { unsigned parity{}; double peak{}; };
    auto run=[&](bool fixed, bool repeated) {
        RepairProtection gate;
        Stats stats;
        double available{};
        Time until=start;
        for (unsigned i=0;i<240;++i) {
            const auto now=start+std::chrono::microseconds(i*1000000/60);
            if (i==1 || (repeated && i%3==1)) {
                until=now+3s;
                gate.requested(now);
            }
            const bool protect=fixed ? now<until : gate.active(now);
            const bool key=i%60==0;
            const double due=i*1000.0/60;
            stats.peak=std::max(stats.peak,available-due);
            available=std::max(available,due);
            const auto before=stats.parity;
            require(emit_frame(i+1,{},payload,key,protect,[&](Header h,auto bytes) {
                if(h.kind==Kind::parity)++stats.parity;
                // 90 Mbps service, IPv4 UDP plus Ethernet framing and IFG.
                available+=(bytes.size()+headerSize+authenticationSize+66)*8.0/90000;
                return true;
            }));
            require(stats.parity-before==((key||protect)?19u:0u));
        }
        return stats;
    };
    for(bool repeated : {false,true}) {
        const auto old=run(true,repeated), current=run(false,repeated);
        std::printf("FIFO 90 Mbps repeated=%d parity %u -> %u peak queue ms %.2f -> %.2f\n",
            int(repeated),old.parity,current.parity,old.peak,current.peak);
        require(current.parity<old.parity && current.peak<old.peak);
        require(current.peak<16.67);
        if(!repeated)require(current.parity==190);
    }
}

int main() {
    protection_budget();
    const Time t{};
    const auto infinity = Time::max();
    IdleFrameCheckpoints idle;
    require(idle.deadline(infinity)==infinity && !idle.take(t));
    for(int i=0;i<240;++i){
        const auto now=t+(i-240)*16ms;
        // A normal frame interval never emits an idle announcement.
        require(!idle.take(now));
        idle.sent(now);
    }
    idle = {};
    for (int i=0; i<240; ++i) {
        auto now=t+(i-240)*34ms;
        require(!idle.take(now));
        idle.sent(now);
    }
    idle.sent(t);
    require(idle.deadline(t+30ms)==t+30ms && !idle.take(t+49ms));
    require(idle.take(t+50ms) && !idle.take(t+51ms));
    require(idle.deadline(infinity)==t+120ms && idle.take(t+120ms));
    require(idle.deadline(infinity)==infinity && !idle.take(t+24h));
    idle.sent(t);
    require(idle.take(t+50ms));
    idle.sent(t+90ms);
    require(!idle.take(t+120ms) && idle.take(t+140ms));
    idle.sent(t);
    require(idle.take(t+300ms) && !idle.take(t+300ms) && idle.deadline(infinity)==infinity);
    std::puts("PASS finite idle notifications, replacement and late wake");

    Receiver viewer;
    std::array<char,fragmentSize> data{};
    const auto seed=[&](Receiver& rx){
        rx.accept({1,fragmentSize,0,Kind::data,keyFrameFlag},data,t);
        require(rx.take(t).has_value());
    };
    seed(viewer);
    auto missing=Header{2,2*fragmentSize,1,Kind::data};
    viewer.accept(missing,data,t);
    const auto expires=t+frame_window(missing.size);
    require(viewer.next_expiration()==t+repairDelay);
    const auto late=expires-1ms;
    auto forbidden=[](const Header&){throw std::runtime_error("unexpected repair");};
    Receiver reordered;
    seed(reordered);
    const Header third{3,fragmentSize,0,Kind::data};
    const Header second{2,fragmentSize,0,Kind::data};
    require(reordered.accept(third,data,t));
    require(reordered.next_expiration()==t+repairDelay);
    reordered.repair(t+6ms,forbidden);
    require(reordered.accept(second,data,t+6ms));
    require(reordered.take(t+6ms) && reordered.take(t+6ms));
    reordered.repair(t+7ms,forbidden);
    require(reordered.next_expiration()==infinity);

    Receiver dropped;
    seed(dropped);
    require(dropped.accept(third,data,t));
    int requests=0;
    dropped.repair(t+7ms,[&](Header h){
        require(h.frame==2 && h.kind==Kind::repair && h.index==wholeFrameReplayIndex);
        ++requests;
    });
    require(requests==1 && dropped.next_expiration()==t+frame_window(fragmentSize));
    dropped.repair(t+10ms,forbidden);
    require(!dropped.take(t+30ms) && dropped.needs_key_frame_request());
    Receiver partial;
    seed(partial);
    partial.accept(missing,data,t);
    partial.accept(third,data,t);
    requests=0;
    partial.repair(t+7ms,[&](Header h){
        require(h.frame==2 && h.kind==Kind::repair && h.index==0);
        ++requests;
    });
    require(requests==1);
    std::puts("PASS reordering, predecessor replay timeout, partial loss priority");
    viewer.repair(late,forbidden);
    require(viewer.next_expiration()==expires);
    require(!viewer.take(expires) && viewer.needs_key_frame_request());
    viewer.accept({3,fragmentSize,0,Kind::data,keyFrameFlag},data,expires+1ms);
    require(viewer.take(expires+1ms).has_value() && !viewer.needs_recovery());
    require(viewer.next_expiration()==infinity);
    std::puts("PASS no expired repair wake loop, keyframe recovery");

    Receiver final;
    seed(final);
    const Header checkpoint{2,0,0,Kind::checkpoint};
    final.accept(checkpoint,{},t+90ms);
    require(final.next_expiration()==t+97ms);
    unsigned replays{};
    final.repair(t+97ms,[&](Header h){
        require(h.kind==Kind::repair && h.index==wholeFrameReplayIndex && h.frame==2);
        ++replays;
    });
    require(replays==1 && !final.needs_key_frame_request());
    final.accept(checkpoint,{},t+105ms);
    final.repair(t+105ms,forbidden);
    require(!final.take(t+157ms) && final.needs_key_frame_request());
    final.accept({3,fragmentSize,0,Kind::data,keyFrameFlag},data,t+160ms);
    require(final.take(t+160ms).has_value());
    final.accept(checkpoint,{},t+220ms);
    require(final.next_expiration()==infinity && !final.needs_recovery());
    std::puts("PASS single replay, lost replay fallback and stale checkpoint");
}
