    U splitCount=0,bitCount=0,overflow=0,bad=0;
    for(U n:{262144u,266240u,270336u,274432u,4190208u,4194304u}){
        auto x=src.data.last(n),y=dst.data.last(n);
        Edge stage(n/4096*3468+16);
        for(int k=0;k<24;++k){
            for(size_t i=0;i<n;i+=4){
                unsigned v=k<16?U(i/4+1)*0x010203u:gen();
                if(k<8 && i>=n-4*k)v=(v&0xff00ff)|(load(x.data()+i-4)&0xff00);
                if(k==16)v=0;
                put(x.data()+i,(v&0xffffff)|(k%2?0xff000000:0));
            }
            for(bool lifted:{false,true}){
                auto st=stage.data.data();
                auto r=lifted?strata::compact<true>(x,st):strata::compact<false>(x,st);
                need(r.data.size() && r.data.size()<=n/4096*3468);
                Edge input(r.data.size());
                std::memcpy(input.data.data(),r.data.data(),r.data.size());
                auto decode=[&](View z,U m,U count){
                    if(lifted)strata::restore<true>(z,y,x[3],m,count);
                    else strata::restore<false>(z,y,x[3],m,count);
                };
                decode(input.data,r.masks,r.first);
                need(!std::memcmp(x.data(),y.data(),n));++splitCount;
                auto fail=[&](View z,U m,U count){
                    try{decode(z,m,count);}catch(const std::runtime_error&){++bad;return;}
                    need(false);
                };
                fail(input.data,r.masks-1,r.first);
                fail(input.data,r.masks,r.first+1);
                fail(input.data.first(input.data.size()-1),r.masks,r.first);
            }
        }
        for(U bits:{2u,3u}){
            U prefix=n*3*bits/32;
            Edge exact(prefix+n/64);
            for(int k=0;k<3;++k){
                U exceptions=k==0?0:n/256+(k==2);
                // Exactly one large delta at each of the requested positions.
                B a=0;
                for(size_t i=0;i<n;i+=4){
                    if(i%diffmap::tile==0)a=0;
                    if(i/4<exceptions)a+=9;
                    put(x.data()+i,U(a)|0xff000000u);
                }
                auto z=bits==2?tiny::pack<2>(x,exact.data.data()):tiny::pack<3>(x,exact.data.data());
                if(k==2){need(!z);++overflow;continue;}
                need(z==prefix+4*exceptions);
                Edge wire(z);
                std::memcpy(wire.data.data(),exact.data.data(),z);
                if(bits==2)tiny::restore<2>(wire.data,y,255);else tiny::restore<3>(wire.data,y,255);
                need(!std::memcmp(x.data(),y.data(),n));++bitCount;
            }
        }
    }
    puts("split,bits,overflow,rejected");
    std::printf("%u,%u,%u,%u\n",splitCount,bitCount,overflow,bad);
