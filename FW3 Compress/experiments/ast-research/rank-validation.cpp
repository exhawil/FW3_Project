// Compare the standalone 573 DLL with the two rank prototypes on
// separately selected inputs. Each compressed frame carries its own model.
#define RANK_CHECK
#define RANK_STREAM
#include "rank-trial.cpp"
int wmain(int argc,wchar_t** argv)try{
    check(argc>=4 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[1]),b(argv[2]);
    Context ref(a),trial(b);
    auto hook=reinterpret_cast<Setter>(GetProcAddress(b.lib,"setSequenceHook"));
    auto map=reinterpret_cast<SetterRank>(GetProcAddress(b.lib,"setRankTable"));
    check(hook && map);
    Bytes out(block),original(capacity),encoded(capacity+65537),source(block);
    puts("file,frame,trial,method,route,raw,packed,encode_us,decode_us");
    for(int file=3;file<argc;++file){
        std::ifstream f(argv[file],std::ios::binary);check(bool(f));
        for(unsigned id=0;;++id){
            f.read(source.data(),block);
            auto n=size_t(f.gcount());
            if(!n){check(f.eof());break;}
            auto src=source.data();
            auto base=ref.pack(src,n,original.data());
            unsigned route=Byte(original[0])==243?243:selectProfile({reinterpret_cast<Byte*>(src),n});
            for(int t=-1;t<6;++t)for(unsigned j=0;j<3;++j){
                auto method=(j+t+1+id)%3;
                auto& ctx=method?trial:ref;
                auto mark=Clock::now();
                auto h=reinterpret_cast<Byte*>(encoded.data());
                size_t offset=0;
                if(method){
                    unsigned mode=selectProfile({reinterpret_cast<Byte*>(src),n})==42?0:3;
                    h[0]=Byte(mode);
                    offset=prefix(tests[mode]);
                    if(mode && method==1){
                        std::fill_n(histogram,256,Count{});global={};
                        hook(visit<true>);
                        auto used=ctx.pack(src,n,encoded.data());
                        hook(nullptr);check(used==base && !failed);
                        writeModel(h,mode);readModel<false>(h,offset);
                        hook(visit<false>);
                    }else if(mode){
                        sample(h,mode,reinterpret_cast<const Byte*>(src),n);
                        hook(stream);
                    }
                }
                size_t size=ctx.pack(src,n,encoded.data()+offset)+offset;
                if(method){hook(nullptr);if(pending)prepare();}
                auto encTime=us(Clock::now()-mark);
                check(!failed);
                if(!method)check(size==base && !std::memcmp(original.data(),encoded.data(),size));
                std::fill_n(out.data(),n,char(0xcd));
                mark=Clock::now();
                size_t start=0;
                if(method){
                    check(h[0]==0 || h[0]==3);
                    auto m=tests[h[0]];
                    start=prefix(m);
                    check(start<size);
                    if(h[0]){readModel<true>(h,size);map(dec,m.shift);}
                }
                auto len=ctx.a.decode(encoded.data()+start,size-start,out.data(),n,&ctx.opt);
                if(method)map(nullptr,0);
                auto decTime=us(Clock::now()-mark);
                check(len==int64_t(n) && !std::memcmp(out.data(),src,n));
                std::printf("%d,%u,%d,%u,%u,%zu,%zu,%.2f,%.2f\n",
                    file-3,id,t,method,route,n,size,encTime,decTime);
            }
        }
        std::fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
