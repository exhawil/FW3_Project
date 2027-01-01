#pragma once
// Scoped to one linked Slot parse. Commands retain the original order.
// Draining a pending match must precede any immediately chained match.
#ifdef DUET_SLOT
#include "duet.hpp"
#elif defined(RELAY_SLOT)
#include "relay.hpp"
#endif
namespace linked {
#ifdef SCOUT_DUAL
// The scheduler owns affinity. An unset lane always selects the
// general loop. Changing lanes does not alter packet semantics.
static thread_local bool compactCore;
extern "C" __declspec(dllexport) unsigned selectLane(unsigned efficient){
    compactCore=efficient!=0;
    return compactCore?187:139;
}
#endif
#ifdef ROUTE_SCREEN
static thread_local U routeId;
extern "C" __declspec(dllexport) void setRoute(U id){routeId=id;}
#endif
struct State {
    U a,b,c,extra,size;
    U* freq;
    Tape::Symbol* tokens;
    U* high;
};
template<U mode>struct Local {
    State state;
    BYTE* lit;
    U pendingGap,pendingDistance,pendingLength;
    void start(Tape* t,SeqStore_t* seq){
        if constexpr(mode&1)state={t->a,t->b,t->c,0,0,t->freq,t->tokens,t->high};
        if constexpr(mode&2)lit=seq->lit;
        if constexpr(mode&4)pendingLength=0;
    }
    void send(Tape* t,U gap,U d,U n){
#ifdef DUET_SLOT
        static_assert((mode&7)==3);
        if constexpr(mode>=8)duet::issue<(mode>>3)>(&state,gap,d,n);
        else
#elif defined(RELAY_SLOT)
        if constexpr(mode>=8)relay::send<((mode>>3)&1)|((mode>>1)&8)>(&state,gap,d,n);
        else
#endif
        if constexpr(mode&1)ticket::put<LINK_TICKET>(&state,gap,d,n);
        else put(t,gap,d,n);
    }
    void drain(Tape* t){
        if constexpr(mode&4){
            if(pendingLength){
                send(t,pendingGap,pendingDistance,pendingLength);
                pendingLength=0;
            }
        }
    }
    void emit(Tape* t,SeqStore_t* seq,const BYTE* src,const BYTE* end,U gap,U distance,U n){
        if constexpr(mode&2){
#ifdef RELAY_SLOT
            if constexpr(mode&32){
                if(gap<=16 && end-src>=16){
                    ZSTD_copy16(lit,src);lit+=gap;
                    send(t,gap,distance,n);return;
                }
            }
#endif
            if(size_t(end-src)-gap>=WILDCOPY_OVERLENGTH){
                ZSTD_copy16(lit,src);
                if(gap>16)ZSTD_wildcopy(lit+16,src+16,gap-16,ZSTD_no_overlap);
            }else if(gap)std::memcpy(lit,src,gap);
            lit+=gap;
        }else literals(seq,src,end,gap);
        if constexpr(mode&4){
            pendingGap=gap;pendingDistance=distance;pendingLength=n;
        }else send(t,gap,distance,n);
    }
    void chain(Tape* t,U d,U n){
        drain(t);
        send(t,0,d,n);
    }
    void finish(Tape* t,SeqStore_t* seq){
        drain(t);
#ifdef RELAY_SLOT
        if constexpr(mode&16)relay::count(&state);
#endif
        if constexpr(mode&1){
            t->a=state.a;t->b=state.b;t->c=state.c;
            t->extra=state.extra;t->size=state.size;
        }
        if constexpr(mode&2)seq->lit=lit;
    }
};
}
