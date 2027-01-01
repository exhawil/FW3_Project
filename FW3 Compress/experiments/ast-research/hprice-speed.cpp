#include "core-queue.hpp"
static Adapter* first;
static void measure(const Cores& cpu,Adapter& a,Adapter& b,Batch& input,const char* name,unsigned width,int rounds){
    Queue q(cpu,a,b,input,width,first,1323);
    q.baselineId=659;
    std::vector<unsigned> all(width,width==1?cpu.p.front():64);
    // One reusable copy for each side, even with multiple encoders.
    std::vector<Bytes> other(input.count);
    constexpr unsigned modes[]={0,1322,1323};
    for(int t=-1;t<rounds;++t)for(unsigned j=0;j<std::size(modes);++j){
        auto slot=t<0?j:(j+t)%std::size(modes);
        auto id=modes[slot];
        if(id)input.reference.swap(other);
        q.run(name,t,unsigned(slot),id,false,all,fifo);
        if(id)input.reference.swap(other);
    }
}
int wmain(int argc,wchar_t** argv)try{
    check(argc>=5);
    Adapter a(argv[2]),b(argv[3]);
    Adapter prior(argv[4]);first=&prior;
    Cores cpu;check(cpu.all.size()==20);
    Queue::header();
    if(argc>5){
        for(int i=5;i<argc;++i){
            std::ifstream f(argv[i],std::ios::binary|std::ios::ate);
            check(bool(f) && f.tellg()>0);
            Batch data(size_t(f.tellg()));
            f.seekg(0);check(bool(f.read(data.input.data(),data.input.size())));
            auto label=std::string("file")+std::to_string(i-5);
            measure(cpu,a,b,data,label.c_str(),1,6);
        }
        return 0;
    }
    for(auto name:{"02-medium","01-easy"}){
        Batch data(610000000);
        size_t offset=0;
        for(unsigned i=0;i<1000;++i){
            char part[32];std::snprintf(part,sizeof(part),"%04u.bin",i);
            std::ifstream file(fs::path(argv[1])/name/part,std::ios::binary|std::ios::ate);
            check(bool(file));size_t len=size_t(file.tellg());
            check(len<=data.input.size()-offset);
            file.seekg(0);check(bool(file.read(data.input.data()+offset,len)));offset+=len;
        }
        check(offset==data.input.size());
        measure(cpu,a,b,data,(std::string(name)+"-1").c_str(),1,6);
        measure(cpu,a,b,data,(std::string(name)+"-20").c_str(),20,9);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
