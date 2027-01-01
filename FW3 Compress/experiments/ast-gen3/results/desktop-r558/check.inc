int wmain()try{
    U seed=51379817;
    auto draw=[&](){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;};
    unsigned cases=0,transformed=0;
    for(unsigned mode=1;mode<=6;mode++){
        triples::active=mode;
        for(size_t n:{1,47,511,1023,2047,2048,2049,4095,4096,4097,8191,8192,8193,16383,16384,16385,32768}){
            Edge buffer(n);
            auto x=buffer.data;
            for(unsigned j=0;j<3;j++)for(unsigned t=0;t<12;t++){
                bool mapped=t%2==0;
                for(auto& b:x)b=B(draw());
                if(t<10){
                    U base=draw();
                    for(size_t k=j*4;k+12<=n;k+=12){
                        U a=base,b=a+1+draw()%350;
                        put(x.data()+k,a);put(x.data()+k+4,b);put(x.data()+k+8,draw());
                        base=b+draw()%5;
                    }
                    if(t>=6)for(size_t k=0;k<n;k+=4096)
                        if(k+200<n)std::memset(x.data()+k+(t==6?0:81),0,96);
                }
                Bytes orig(x.begin(),x.end());
                triples::changed=false;
                triples::process<false>(x,mapped);
                if(triples::changed)++transformed;
                else need(!std::memcmp(x.data(),orig.data(),n));
                triples::process<true>(x,mapped);
                need(!std::memcmp(x.data(),orig.data(),n));++cases;
            }
        }
    }
    need(transformed);
    puts("cases,transformed");
    std::printf("%u,%u\n",cases,transformed);return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
