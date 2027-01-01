#include "core-queue.hpp"
int wmain(int argc,wchar_t** argv)try{
    check(argc==6);
    Adapter a(argv[2]),b(argv[3]);
    Cores cpu;check(cpu.all.size()==20 && cpu.p.size()+cpu.e.size()==14);
    std::ifstream ids(argv[4]);
    std::string group;
    std::vector<unsigned> indices;
    unsigned i;
    while(ids>>group>>i)if(group=="03-hard")indices.push_back(i);
    check(ids.eof() && indices.size()==22 && std::is_sorted(indices.begin(),indices.end()));
    unsigned start=unsigned(std::stoul(argv[5]));
    Batch data(indices.size()*block);
    {
        Bytes src(610000000);
        size_t pos=0;
        for(unsigned j=0;j<1000;++j){
            char name[32];std::snprintf(name,sizeof(name),"%04u.bin",j);
            auto file=fs::path(argv[1])/"03-hard"/name;
            std::ifstream f(file,std::ios::binary);
            auto n=fs::file_size(file);
            check(n<=src.size()-pos && bool(f.read(src.data()+pos,n)));pos+=n;
        }
        check(pos==src.size());
        for(size_t j=0;j<indices.size();++j){
            check((indices[j]+1)*block<=pos);
            std::memcpy(data.input.data()+j*block,src.data()+block*indices[j],block);
        }
    }
    constexpr unsigned count=15;
    std::vector<std::vector<Bytes>> refs(count,std::vector<Bytes>(data.count));
    Queue::header();
    for(unsigned width:{20u,14u}){
        Queue q(cpu,a,b,data,width);
        q.baselineId=659;
        q.selectCodec=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(b.lib,"setWalk"));
        check(q.selectCodec!=nullptr);
        std::vector<unsigned> affinity(width,64);
        if(width==14)affinity.assign(cpu.all.begin(),cpu.all.begin()+14);
        for(int t=-1;t<7;++t)for(unsigned j=0;j<count;++j){
            unsigned m=(j+4*(t+1))%count;
            auto id=m==0?0:m==1?654:m==2?715:start+m-3;
            data.reference.swap(refs[m]);
            q.run(width==14?"physical":"auto",t,m,id,false,affinity,fifo);
            data.reference.swap(refs[m]);
        }
    }
    check(refs[0]==refs[1]);
    Context old(a);
    Bytes out(block);
    for(auto& ref:refs)for(size_t j=0;j<data.count;++j)
        old.restore(ref[j].data(),ref[j].size(),data.input.data()+block*j,out.data(),block);
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
