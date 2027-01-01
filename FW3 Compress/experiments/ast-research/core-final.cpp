#define CORE_ORDER_LIBRARY
#include "core-order.cpp"

static void test(const Cores& cpu,Adapter& a,Batch& data,const char* name){
    const auto logical=unsigned(cpu.all.size()),physical=unsigned(cpu.p.size()+cpu.e.size());
    std::vector<unsigned> full(logical,64);
    Queue q(cpu,a,a,data,logical);
    Planner reference(logical);
    scheduling::Dispatch policy;
    bool pinned=false;
    auto schedule=[&](Batch& b,bool encode,unsigned mode,std::vector<unsigned>& placement){
        if(mode!=2 || !encode){
            reference(b,encode,mode==2?3:mode);
            return;
        }
        pinned=policy.prepare(b.order,logical,physical,[&](size_t i){
            return Input((Byte*)b.input.data()+i*block,b.len(i));
        },selectProfile);
        if(pinned)placement.assign(cpu.all.begin(),cpu.all.begin()+physical);
        if(std::count(policy.kind.begin(),policy.kind.end(),0u)){
            check(!pinned && placement==full && std::is_sorted(b.order.begin(),b.order.end()));
        }
    };
    // Every mode occurs twice per position in six trials, following
    // both alternatives equally often inside a trial. Mirror the cycle.
#ifdef BALANCED_QUEUE
    constexpr unsigned cycle[6][3]={{0,1,2},{1,2,0},{2,0,1},{0,2,1},{2,1,0},{1,0,2}};
    for(int t=-1;t<12;++t)for(unsigned j=0;j<3;++j){
        unsigned mode=t<0?j:cycle[t<6?t:11-t][j];
#else
    for(int t=-1;t<6;++t)for(unsigned j=0;j<3;++j){
        unsigned mode=(j+t+1)%3;
#endif
        q.run(name,t,mode,0,false,full,schedule);
        if(mode==2 && t<0)std::fprintf(stderr,"%s physical=%d classified=%zu general=%zu\n",name,int(pinned),
            size_t(std::count_if(policy.kind.begin(),policy.kind.end(),[](unsigned n){return n!=0;})),
            size_t(std::count(policy.kind.begin(),policy.kind.end(),74u)));
    }
}
static void concat(Batch& b,const std::vector<fs::path>& files){
    size_t offset=0;
    for(auto& path:files){
        size_t n=fs::file_size(path);
        check(n<=b.input.size()-offset);
        std::ifstream f(path,std::ios::binary);
        check(bool(f.read(b.input.data()+offset,n)));
        offset+=n;
    }
    check(offset==b.input.size());
}
int wmain(int argc,wchar_t** argv)try{
    Cores cpu;check(argc>=3 && cpu.all.size()==20 && cpu.p.size()==6);
    Adapter a(argv[2]);
    Queue::header();
    if(argc>3){
        std::vector<fs::path> files;
        size_t total=0;
        for(int i=3;i<argc;++i){
            files.push_back(fs::path(argv[1])/argv[i]);
            total+=fs::file_size(files.back());
        }
        Batch data(total);
        concat(data,files);
        test(cpu,a,data,"dll");
        return 0;
    }
    for(auto name:{"01-easy","02-medium","03-hard","04-random"}){
        std::vector<fs::path> files;
        for(unsigned i=0;i<1000;++i){
            char file[32];std::snprintf(file,sizeof(file),"%04u.bin",i);
            files.push_back(fs::path(argv[1])/name/file);
        }
        Batch data(610000000);
        concat(data,files);
        test(cpu,a,data,name);
    }
    Batch mixed(argv[1],51*block,true);
    test(cpu,a,mixed,"mixed");
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
