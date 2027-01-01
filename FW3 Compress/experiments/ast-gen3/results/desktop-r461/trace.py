from pathlib import Path
exec(Path(__file__).with_name('driver.py').read_text())
exec((base/'profile.py').read_text().split("with_name('driver.py').read_text())")[1])
patch('schedule.hpp','    U estimate=0;', '''    U estimate=0,cpu=0,finishCpu=0;
    ULONG64 cyc=0;''')
patch('schedule.hpp','j.begin=tick();','j.cpu=GetCurrentProcessorNumber();need(QueryThreadCycleTime(GetCurrentThread(),&j.cyc)!=0);j.begin=tick();')
patch('schedule.hpp','j.done=tick();','j.done=tick();ULONG64 z;need(QueryThreadCycleTime(GetCurrentThread(),&z)!=0);j.cyc=z-j.cyc;j.finishCpu=GetCurrentProcessorNumber();')
patch('window.hpp','            need(n>0 && n<sizeof(s));logRows+=s;', '''            need(n>0 && n<sizeof(s));logRows+=s;logRows.pop_back();
            auto add=[&](uint64_t v){logRows+=',';logRows+=std::to_string(v);};
            add(j.cpu);add(j.finishCpu);add(j.cyc);add(j.prefix!=nullptr);
            auto x=j.raw;
            U bins[16]{},d1=0,d2=0,d4=0,d8=0,zero=0,txt=0,equal=0,high=0;
            U occ=0,nonZero=0,uniq=0,repeat=0,tiny=0,words=0,adj=0;
            uint64_t seen[64]{};
            if(x.size()>=128)for(U t=0;t<8;++t){
                auto p=x.data()+t*(x.size()-128)/7;
                uint64_t b=0,c=0,f=0,h=0;
                for(U k=0;k<128;k+=4){
                    auto v=load(p+k);b|=uint64_t(1)<<((v*2654435761u)>>26);
                    auto ix=(v*2654435761u)>>20;
                    auto& cell=seen[ix/64];auto bit=uint64_t(1)<<(ix%64);
                    repeat+=bool(cell&bit);cell|=bit;
                    nonZero+=v!=0;words+=!(v&0x80808080u)||!(v&0xff00);
                    if(k+4<128)adj+=load(p+k+4)==v;
                }
                d4+=32-std::popcount(b);
                for(U k=0;k<128;++k){
                    U v=p[k];++bins[v>>4];zero+=!v;txt+=v>=32 && v<127;high+=v>=128;
                    if(k)equal+=v==p[k-1];
                    if(k%2==0)c|=1ull<<(((U(v)+(p[k+1]<<8))*2654435761u)>>26);
                    if(k%8==0)f|=1ull<<((key(p+k)*0x9e3779b185ebca87ULL)>>58);
                    h|=1ull<<(v>>2);
                }
                d2+=64-std::popcount(c);d8+=16-std::popcount(f);d1+=128-std::popcount(h);
            }
            for(auto z:bins)occ+=z*z;
            add(d1);add(d2);add(d4);add(d8);add(zero);add(txt);add(equal);add(high);add(occ);add(nonZero);add(repeat);add(words);add(adj);
            add(chooseProfile(j.raw,4));add(j.plan.inspect);
            logRows+='\\n';''')
main=main.replace('prep,publish,freq','prep,publish,freq,cpu,lastcpu,cycles,prior,d1,d2,d4,d8,zero,txt,equal,high,occ,nz,repeat,words,adj,profile,inspect')
(dst/'trace.cpp').write_text(main)
