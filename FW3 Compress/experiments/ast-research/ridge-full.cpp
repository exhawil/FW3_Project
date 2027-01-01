#include "core-queue.hpp"
static void compare(const Cores& cpu,Adapter& a,Adapter& b,Adapter& c,Batch& data,
                    const char* label,unsigned width,int rounds,unsigned id,bool same){
    Queue q(cpu,a,b,data,width,&c,id);
    q.baselineId=659;
    std::vector<unsigned> placement(width,width==1?cpu.p.front():64);
    std::vector<Bytes> ref[3];
    for(auto& v:ref)v.resize(data.count);
#if defined(RIDGE_DUEL) || defined(RIDGE_COMPARE)
    unsigned which[]={0,757,id};
#else
    unsigned which[]={0,1414,id};
#endif
    for(int t=-1;t<rounds;++t)for(int j=0;j<3;++j){
        unsigned m=(j+std::max(0,t))%3;
        ref[m].swap(data.reference);
        q.run(label,t,m,which[m],false,placement,fifo);
        ref[m].swap(data.reference);
    }
    Context old(a),study(c);
    Bytes restored(block);
    for(size_t i=0;i<data.count;++i){
        auto p=data.input.data()+i*block;
        const auto n=data.len(i);
        auto& u=ref[0][i];auto& v=ref[1][i];auto& w=ref[2][i];
        check(u.front()==v.front() && v.front()==w.front());
        if(Byte(u[0])!=151)check(u==v && u==w);
        if(same)check(v==w);
        old.restore(w.data(),w.size(),p,restored.data(),n);
        study.restore(u.data(),u.size(),p,restored.data(),n);
        study.restore(v.data(),v.size(),p,restored.data(),n);
        w[1]^=1;
        check(!a.decode(w.data(),w.size(),restored.data(),n,&old.opt));
    }
}
int wmain(int argc,wchar_t** argv)try{
    check(argc>=7);
    Adapter a(argv[2]),b(argv[3]),c(argv[4]);
    unsigned id=std::stoul(argv[5]);bool same=std::stoul(argv[6])!=0;
    Cores cpu;check(cpu.all.size()==20);Queue::header();
    if(argc>7){
        std::vector<fs::path> paths;size_t bytes=0;
        for(int i=7;i<argc;++i){paths.emplace_back(argv[i]);bytes+=fs::file_size(paths.back());}
        Batch data(bytes);
        size_t offset=0;
        for(auto& path:paths){
            std::ifstream f(path,std::ios::binary);auto n=fs::file_size(path);
            check(n<=bytes-offset && bool(f.read(data.input.data()+offset,n)));offset+=n;
        }
        check(offset==bytes);
        compare(cpu,a,b,c,data,"extra1",1,6,id,same);
        compare(cpu,a,b,c,data,"extra20",20,9,id,same);
        return 0;
    }
    for(auto s:{"03-hard","01-easy","02-medium","04-random"}){
#ifdef RIDGE_DUEL
        if(s[1]!='3')continue;
#endif
        Batch data(610000000);size_t offset=0;
        for(unsigned i=0;i<1000;++i){
            char part[32];std::snprintf(part,sizeof(part),"%04u.bin",i);
            std::ifstream f(fs::path(argv[1])/s/part,std::ios::binary|std::ios::ate);
            check(bool(f));size_t n=size_t(f.tellg());f.seekg(0);
            check(n<=data.input.size()-offset && bool(f.read(data.input.data()+offset,n)));offset+=n;
        }
        check(offset==data.input.size());
#ifdef RIDGE_DUEL
        compare(cpu,a,b,c,data,"hard1",1,9,id,same);
        compare(cpu,a,b,c,data,s,20,18,id,same);
#else
        if(s[1]=='3')compare(cpu,a,b,c,data,"hard1",1,6,id,same);
        compare(cpu,a,b,c,data,s,20,s[1]=='3'?12:3,id,same);
#endif
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
