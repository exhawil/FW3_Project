// Fixed-data decoder controls, not alternative shipping modes.
#define RANK_CHECK
#define RANK_STREAM
#include "rank-trial.cpp"
int wmain(int argc,wchar_t** argv)try{
    check(argc==4 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]),b(argv[3]);
    Context ref(a),trial(b);
    auto hook=reinterpret_cast<Setter>(GetProcAddress(b.lib,"setSequenceHook"));
    auto map=reinterpret_cast<SetterRank>(GetProcAddress(b.lib,"setRankTable"));
    check(hook && map);
    Bytes out(block),plain(capacity),coded(capacity),source(block);
    std::array<Byte,65536> identity{},trained{};
    for(unsigned i=0;i<identity.size();++i)identity[i]=Byte(i);
    auto header=std::vector<Byte>(prefix(tests[3]));
    puts("set,frame,route,trial,mode,packed,setup_us,decode_us,total_us");
    for(const auto* group:{"01-easy","02-medium","03-hard"}){
        for(unsigned i=0;i<16;++i){
            char name[32];std::snprintf(name,sizeof(name),"%04u.bin",i%4);
            std::ifstream f(fs::path(argv[1])/group/name,std::ios::binary|std::ios::ate);
            check(bool(f) && size_t(f.tellg())>=block);
            f.seekg((size_t(f.tellg())-block)*(i/4)/3);
            check(bool(f.read(source.data(),block)));
            auto src=source.data();
            auto base=ref.pack(src,block,plain.data());
            unsigned route=Byte(plain[0])==243?243:selectProfile({reinterpret_cast<Byte*>(src),block});
            if(route==42)continue;
            sample(header.data(),3,reinterpret_cast<const Byte*>(src),block);
            hook(stream);
            auto size=trial.pack(src,block,coded.data());
            hook(nullptr);
            check(!pending && !failed);
            readModel<true>(header.data(),header.size());
            std::copy_n(dec,65536,trained.data());
            for(int t=-1;t<7;++t)for(unsigned j=0;j<7;++j){
                const unsigned m=(i+j+t+1)%7;
                auto& ctx=m?trial:ref;
                auto data=m>=5?coded.data():plain.data();
                auto bytes=m>=5?size:base;
                std::fill(out.begin(),out.end(),char(0xcd));
                auto mark=Clock::now();
                if(m==2 || m==6)readModel<true>(header.data(),header.size());
                if(m==3 || m==4)map(identity.data(),m==3?4:0);
                if(m==5 || m==6)map(m==5?trained.data():dec,0);
                auto start=Clock::now();
                auto n=ctx.a.decode(data,bytes,out.data(),block,&ctx.opt);
                if(m)map(nullptr,0);
                auto finish=Clock::now();
                check(n==block && !std::memcmp(src,out.data(),block));
                if(m==2 || m==6)check(!std::memcmp(dec,trained.data(),65536));
                printf("%s,%u,%u,%d,%u,%zu,%.3f,%.3f,%.3f\n",group,i,route,t,m,bytes,us(start-mark),us(finish-start),us(finish-mark));
            }
        }
        std::fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
