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
