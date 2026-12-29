#include "remote_playout.hpp"
#include <cstdio>
#include <stdexcept>
#include <array>

using fw3::transfer::remote::RemotePlayout;
using Us = std::int64_t;

void check(bool ok) {
    if(!ok) throw std::runtime_error("Unexpected playout timing");
}

// Replay arrival timestamps, not a fixed-rate recording. Include a capture
// clock wrap, a long idle screen and a permanent path delay change.
struct Stats {
    Us start{}, restart{}, recovery{}, hold{}, jitter{};
};
Stats run(int fps, Us budget) {
    RemotePlayout p(fps);
    const Us step = fps == 30 ? 33333 : 16667;
    Us capture = 0xffffffffLL - 23 * step, ready = 12000000, last{};
    Stats stats;
    for(int i=0;i<800;++i) {
        capture += step;
        ready += step;
        if(i==200){capture+=2000000;ready+=2000000;}
        if(i==400)ready+=150000;
        const Us arrival = ready + (i>=600 && i%2 ? 9000 : 0);
        const auto due = p.deadline(static_cast<std::uint32_t>(capture),arrival,budget);
        check(due<=arrival+budget);
        if(!budget || i==0 || i==200)check(due==arrival);
        const auto shown=std::max(arrival,due);
        if(i>0 && i<200)stats.start=std::max(stats.start,shown-last);
        if(i>200 && i<400)stats.restart=std::max(stats.restart,shown-last);
        if(i>400 && i<600)stats.recovery=std::max(stats.recovery,shown-last);
        if(i==599)stats.hold=shown-ready;
        if(i>=600)stats.jitter=std::max(stats.jitter,shown-last-step);
        last=shown;
    }
    return stats;
}
int main() {
    bool ok=true;
    for(int fps:{60,30}){
        const Us step=fps==60?16667:33333;
        for(Us budget:{0,25000,50000,75000,100000}){
            auto s=run(fps,budget);
            std::printf("fps=%d buffer=%lld us peak startup=%lld restart=%lld recovery=%lld hold=%lld jitter=%lld\n",
                fps,budget,s.start,s.restart,s.recovery,s.hold,s.jitter);
            ok &= std::max({s.start,s.restart,s.recovery})<=step+750;
            ok &= s.hold==budget-std::min(budget/4,step/4);
            ok &= s.jitter==(budget?0:9000);
        }
        RemotePlayout p(fps);
        Us last{};
        for(int i=0;i<300;++i) {
            const auto ready=step*i+700000;
            auto due=p.deadline(static_cast<uint32_t>(step*i),ready,i>=150 && i<220?0:100000);
            if(i>=150 && i<220)check(due==ready);
            if(i>=220)check(due-last<=step+750);
            last=due;
        }
        // A queued burst must not be reinterpreted as a permanent path change.
        for(int i=300;i<=330;++i){
            const Us ready=step*std::max(310,i)+700000;
            auto due=p.deadline(static_cast<uint32_t>(step*i),ready,50000);
            if(i==330)check(due-ready==50000-step/4);
        }
    }
    for(int fps:{30,60}){
        RemotePlayout p(fps);
        Us last=0,step=fps==30?33333:16667;
        for(int i=0;i<300;++i){
            const Us source=step*i, arrival=source+((i%2)?(fps==30?18000:9000):0);
            const Us due=p.deadline(static_cast<uint32_t>(source),arrival,50000,2000);
            check(due<=arrival+50000);
            if(i>80)check(due-last==step && due-source==48000);
            last=due;
        }
    }
    if(!ok)return 1;
    std::puts("PASS startup, idle restart, latency shift, jitter, backlog, clock wrap and live buffer changes");
}
