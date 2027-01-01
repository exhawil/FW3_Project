// Deterministic boundary probes, including changes to a single byte
// at a match boundary, paired aliases and periodic distance changes.
static int scoutEdges(Context& x,Context& y,Context& z){
    Guard input,control,trial,decoded;
    puts("family,step,size,side,packed,tag");
    for(unsigned family=0;family<4;++family){
        for(unsigned step:{1u,2u,3u,4u,6u,7u,8u,13u,127u,257u,65537u}){
            std::mt19937 gen(1829+step*37+family*113);
            Bytes sample(block);
            for(unsigned i=0;i<block;++i){
                auto v=gen();
                unsigned run=1+((i/8192)%11);
                unsigned gap=family==0?step:family==1?step+(i/128)%3:
                             family==2?step*run:step+(i/131072)%2;
                unsigned b=family==0?v:family==1?32+(v%95):family==2?v%8:v%2?0:v;
                if(i>=gap && i%37>family && ((i%131072)>11 || family<2))
                    sample[i]=sample[i-gap];
                else sample[i]=char(b);
            }
            for(size_t n:{4095u,4096u,4097u,16383u,16384u,65537u,
                          131070u,131071u,131072u,131073u,131074u,262143u,262145u,4194304u}){
                for(unsigned side=0;side<2;++side){
                    auto src=side?input.end-n:input.base+4096;
                    std::memcpy(src,sample.data(),n);
                    DWORD flags=0;
                    check(VirtualProtect(input.base+4096,capacity,PAGE_READONLY,&flags));
                    auto gold=control.end-capacity;
                    auto buf=trial.end-capacity;
                    auto size=x.pack(src,n,gold);
                    check(size>=10 && size<=capacity);
                    for(auto reader:{&y,&z}){
                        std::memset(buf,0x7d,size);
                        auto used=reader->pack(src,n,buf);
                        check(size==used && !memcmp(gold,buf,size));
                        auto dst=side?decoded.end-n:decoded.base+4096;
                        x.restore(buf,used,src,dst,n);
                        std::memset(dst,0xf2,n);
                        reader->restore(gold,size,src,dst,n);
                    }
                    check(VirtualProtect(input.base+4096,capacity,PAGE_READWRITE,&flags));
                    size_t at=9+(uint8_t(gold[0])==243?(n+131071)/131072:0);
                    check(at<size);
                    printf("%u,%u,%zu,%u,%zu,%u\n",family,step,n,side,size,unsigned(uint8_t(gold[at])));
                }
            }
        }
    }
    return 0;
}
