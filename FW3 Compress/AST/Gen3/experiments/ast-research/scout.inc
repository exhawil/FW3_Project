// Fixed search policies that issue a direct command tape.
// Keep pair priority and backfills. Only MISS_PHASE experiments
// move the first continuation probe away from its original position.
if constexpr(route>=64 && ((mode==285 && experiment==573) ||
#ifdef SCOUT_TEXT
#ifdef MISS_VARIANTS
                            (route>=131 && mode==290 && experiment==420) ||
#else
                            (mode==290 && experiment==420) ||
#endif
#endif
                            (mode==290 && experiment==650))){
    constexpr U32 step=experiment==650?3:2;
#ifdef MISS_VARIANTS
#ifdef MISS_PHASE
    constexpr U32 trial=2,variant=1,phase=experiment==650?((route&255)-139)/8:0;
    static_assert(phase<8);
    U32 firstStep=phase==1?2:phase==2?4:step;
    auto adjust=[&](U32 gap,U32 length,U32 offset){
#ifndef MISS_ALIGN
        if constexpr(phase==3)firstStep=gap?4:2;
        if constexpr(phase==4)firstStep=gap?2:4;
        if constexpr(phase==5)firstStep=length>=12?2:4;
        if constexpr(phase==6)firstStep=offset<32768?2:4;
        if constexpr(phase==7)firstStep=2+U32(gap>=4)+U32(gap>=24);
#endif
    };
#else
    constexpr U32 trial=2,variant=route>=131?(route-131)/8:0;
#endif
#else
    constexpr U32 trial=(route-67)/8;
#endif
    constexpr U32 prefix=experiment==420?7:6;
    static_assert(probeBits==prefix*8 && !tracing && !store && !strideTest);
    static_assert(trial>=1 && trial<=7);
    const BYTE* cursor=anchor;
    const BYTE* start;
    const BYTE* stop;
    U32 distance;
    auto extend=[&](const BYTE* p,U32 d){
#ifdef EXTEND_SLOT
        // The seven-byte text lookup has longer matches. Issue both
        // halves there, one AVX2 comparison on the shorter-key routes.
        constexpr unsigned kind=(route>>8)?(route>>8):
            EXTEND_SLOT==10?(experiment==420?8:6):
            EXTEND_SLOT==9?(experiment==420?7:0):
            EXTEND_SLOT==8?(experiment==420?7:6):EXTEND_SLOT;
        if constexpr(kind){
            auto stopAt=matchend::find<kind>(p,p-d,end);
#ifdef MATCH_LINES
            matchlines::observe(experiment==420?2:experiment==650?1:0,p,d,end,stopAt);
#endif
            return stopAt;
        }
        else
#endif
        return p+ZSTD_count(p,p-d,end);
    };
#ifdef MISS_AUDIT
    static_assert(trial==2);
    bool previousPlain=false;
#endif
    auto attempt=[&]<bool initial,bool select>(const BYTE* p){
        U64 x=MEM_readLE64(p),y=x>>8;
        U64 h=index(x),g=index(y);
        U32 pos=U32(p-frame)+1;
        U32& a=table[bucket(h)];
        U32& b=table[bucket(g)];
        const U32 left=a,right=b,l=encode(x,h,pos),r=encode(y,g,pos+1);
        a=l;b=r;
#ifdef MISS_AUDIT
        misses::Pair trace(experiment==420?2:mode==290,pos-1,U32(p-anchor),&a==&b,
            ((left^l)>>22)!=0 && ((right^r)>>22)!=0,previousPlain);
        previousPlain=false;
#endif
        // Twelve bytes are readable. Track offsets +1 and +2 in one XOR.
        // A nonzero low byte disables +1 if only +2 is in range.
        U64 window=~U64(0);
        U64 diff=1;
        bool recent;
        if constexpr(initial && experiment!=420){
            if(r0<=pos+1-lower){
                window=MEM_readLE64(p+1)^MEM_readLE64(p+1-r0);
            }else if(r0==pos+2-lower){
                window=((MEM_readLE64(p+2)^MEM_readLE64(p+2-r0))<<8)|1;
            }
            diff=window>>8;
            recent=U32(diff)==0;
        }else recent=r0<=pos+2-lower && U32(x>>16)==MEM_read32(p+2-r0);
#ifdef MISS_VARIANTS
        // A negative fingerprint excludes the key, but a positive
        // fingerprint still needs a range check and byte comparison.
        const bool neither=(((left^l)>>22)!=0) & (((right^r)>>22)!=0);
        if constexpr((variant==3 && !initial) || variant==4 ||
                     (variant==5 && !initial && experiment!=420)){
            if(neither & !recent)return false;
        }
#endif
        if(recent){
            if constexpr(initial && experiment==650){
                if(((left^l)>>22)==0 && (diff!=0 || p[9]!=(p+9-r0)[0])){
                    // Route 650 includes an occupancy bit in its tag. Both
                    // previous slots precede p, so src0 has twelve bytes too.
                    const BYTE* src0=frame+(position(left)-1);
                    if(((MEM_readLE64(src0)^x) | (MEM_read32(src0+8)^MEM_read32(p+8)))==0){
                        start=p;distance=U32(p-src0);
                        stop=extend(p+12,distance);
                        r2=r1;r1=r0;r0=distance;
                        return true;
                    }
                }
            }
            distance=r0;
            const BYTE* q=p+2;
            if constexpr(initial && experiment!=420){
                stop=diff?q+(std::countr_zero(diff)>>3):extend(q+7,r0);
            }else stop=extend(q+4,r0);
            if constexpr(initial && experiment!=420){
                q-=BYTE(window)==0;
            }else if constexpr(initial || experiment!=650){
                if(q-r0>first && q[-1]==(q-r0)[-1])--q;
            }else if(r0<=pos-lower){
                // Keep the largest matching suffix of the two skipped bytes.
                const U32 v=U32((x^MEM_readLE16(p-r0))&65535);
                q=p+U32(v!=0)+U32(v>255);
            }else if(q-r0>first && q[-1]==(q-r0)[-1])--q;
            start=q;
#ifdef MISS_AUDIT
            trace.win(0,0,U32(stop-q),false);
#endif
            return true;
        }

        const BYTE* q;
#ifdef MISS_VARIANTS
        if constexpr(variant==2 && !initial){
            if(neither)return false;
        }
        // The input word already contains both keys. Reuse its low
        // bytes on this path. Occupancy for 650 is part of its tag.
        if constexpr((variant==6 || variant==7) && !initial){
            auto checkSlot=[&](U32 old,U32 now,U64 word){
                if((old^now)>>22)return false;
                U32 at=position(old);
                if constexpr(experiment==650)return U32(word)==MEM_read32(frame+(at-1));
                else return at>=lower && at<position(now) &&
                     !((word^MEM_readLE64(frame+(at-1)))&((U64(1)<<probeBits)-1));
            };
            if constexpr(variant==7)if(neither)return false;
            if(checkSlot(left,l,x)){q=p;distance=pos-position(left);}
            else if(checkSlot(right,r,y)){q=p+1;distance=pos+1-position(right);}
            else return false;
        }else
#endif
        if constexpr(select){
            // Choose the first matching fingerprint. A collision on the
            // left must still give the right candidate its full chance.
            const bool one=((left^l)>>22)==0,two=((right^r)>>22)==0;
            if(!(one|two))return false;
            U32 old=one?left:right;
            q=p+!one;
            if(!hit(old,one?l:r,q)){
                if(!one || !two || !hit(right,r,p+1))return false;
                q=p+1;old=right;
            }
            distance=U32(q-frame)+1-position(old);
        }else if(hit(left,l,p)){
            q=p;distance=pos-position(left);
        }else if(hit(right,r,p+1)){
            q=p+1;distance=pos+1-position(right);
        }else{
            // Both table slots missed. A +2 miss limits this +1 hit to four bytes.
            if constexpr(initial && experiment!=420){
                if(U32(window)==0){
                    start=p+1;stop=p+5;distance=r0;
                    return true;
                }
            }
#ifdef MISS_AUDIT
            trace.fail();previousPlain=trace.clear;
#endif
            return false;
        }
#ifdef MISS_AUDIT
        const U32 side=U32(q-p),source=U32(q-distance-frame);
#endif
        stop=extend(q+prefix,distance);
        if constexpr(initial){
            if(q!=p && q-distance>first && q[-1]==(q-distance)[-1])--q;
        }else{
            while(q>anchor && q-distance>first && q[-1]==(q-distance)[-1])--q;
        }
        start=q;
#ifdef MISS_AUDIT
        trace.win(1+side,source,U32(stop-q),q<p);
#endif
        r2=r1;r1=r0;r0=distance;
        return true;
    };
    while(end-cursor>=12){
        if constexpr(trial==2 || trial==3 || trial==5 || trial==6 || trial==7){
            if(attempt.template operator()<true,trial==5 || trial==7>(cursor))goto found;
#ifdef MISS_SYNC
            // Bias toward a likely near match, then absorb the
            // displacement on a later miss to preserve probe density.
            if constexpr(phase==0)cursor+=step;
            if constexpr(phase==1 || phase==2 || phase==3)cursor+=2;
            if constexpr(phase==4 || phase==5)cursor+=3-(cursor[7]==0);
            if constexpr(phase==6 || phase==7)cursor+=2+(((cursor-frame)&3)==0);
#elif defined(MISS_ALIGN)
            // Anchor the first continuation to the stream, never to
            // the virtual address. A pair reads keys at +0 and +1.
            // The six-byte key at cursor+2 ends at cursor+7.
            if constexpr(phase==0)cursor+=step;
            if constexpr(phase==1)cursor+=2+((cursor-frame)&1);
            if constexpr(phase==2)cursor+=2+(((cursor-frame)&1)^1);
            if constexpr(phase==3)cursor+=3-(((cursor-frame)&3)==2);
            if constexpr(phase==4)cursor+=2+(((cursor-frame)&3)==0);
            if constexpr(phase==5)cursor+=3-(cursor[7]==0);
            if constexpr(phase==6)cursor+=3-(cursor[7]<=3);
            if constexpr(phase==7)cursor+=3-(cursor[7]==cursor[6]);
#elif defined(MISS_PHASE)
            cursor+=firstStep;
#else
            cursor+=step;
#endif
        }
        for(;;){
            if(end-cursor<12)goto done;
            if(attempt.template operator()<false,trial==4 || trial==6 || trial==7>(cursor))break;
            auto delta=step+size_t(cursor-anchor)/128;
#ifdef MISS_SYNC
            // For 2,5,8,... the first or second extra byte lands
            // at 6 or 9 respectively. A first step of 3 does not
            // need the correction. Mode 3 advances to 7 instead.
            if constexpr(phase==1 || phase==4 || phase==6)delta+=(cursor-anchor==2);
            if constexpr(phase==2 || phase==5 || phase==7)delta+=(cursor-anchor==5);
            if constexpr(phase==3)delta+=2*(cursor-anchor==2);
#endif
            if(delta>size_t(end-cursor))goto done;
            cursor+=delta;
            if constexpr(trial==3){
                if(end-cursor<12)goto done;
                if(attempt.template operator()<false,false>(cursor))break;
                delta=step+size_t(cursor-anchor)/128;
                if(delta>size_t(end-cursor))goto done;
                cursor+=delta;
            }
        }
found:
#ifdef MISS_PHASE
        adjust(U32(start-anchor),U32(stop-start),distance);
#endif
        localRoute.emit(tape,seq,anchor,end,U32(start-anchor),distance,U32(stop-start));
        anchor=stop;
        if(end-stop<8)break;
        if constexpr(experiment==420)fillMatch<381>(put,cursor,stop);
        else{put(cursor+2);put(stop-2);}
#ifdef MISS_AUDIT
        misses::Pair::fill(U32(cursor+2-frame));
        misses::Pair::fill(U32(stop-2-frame));
        if constexpr(experiment==420){
            misses::Pair::fill(U32(cursor+3-frame));
            misses::Pair::fill(U32(stop-1-frame));
        }
#endif
        cursor=stop;
        while(end-cursor>=8 && r1<=U32(cursor-first) &&
              MEM_read32(cursor)==MEM_read32(cursor-r1)){
            U32 k=U32(extend(cursor+4,r1)-cursor);
            localRoute.chain(tape,r1,k);
#ifdef MISS_PHASE
            adjust(0,k,r1);
#endif
            std::swap(r1,r0);
            cursor+=k;anchor=cursor;
        }
    }
done:
    localRoute.finish(tape,seq);
    rep[0]=r0;rep[1]=r1;rep[2]=r2;
    return size_t(end-anchor);
}
