#include "core-queue.hpp"
static void bench(const Cores& cpu,Adapter& old,Adapter& one,Adapter& many,Adapter& cross,Batch& data,const char* name,unsigned w,int rounds){
#ifdef AST_BAND
    const unsigned ids[]={0,97,116};
#else
    const unsigned ids[]={0,9,74};
#endif
    Queue q(cpu,old,one,data,w,&many,ids[2]);
    q.baselineId=659;
    std::vector<unsigned> all(w,w==1?cpu.p.front():64);
    std::array<std::vector<Bytes>,3> refs;
    for(auto& v:refs)v.resize(data.count);
    for(int t=-1;t<rounds;++t)for(unsigned j=0;j<3;++j){
        const auto m=(t<0?j:((t/3)%2?2-j:j)+t%3)%3;
        data.reference.swap(refs[m]);
        q.run(name,t,m,ids[m],false,all,fifo);
        data.reference.swap(refs[m]);
    }
    if(w==1)return;
    auto set=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(cross.lib,"setDistance"));
    check(set!=nullptr);
    Context alt(cross);
    Bytes out(block),test(capacity);
    for(size_t i=0;i<data.count;++i)for(unsigned m=1;m<3;++m){
        auto& target=refs[m][i];
        check(Byte(target[0])==ids[m] && target[1]==refs[0][i][0]);
        auto p=data.input.data()+block*i;
        auto n=data.len(i);
        set(ids[m]);
        auto bytes=alt.pack(p,n,test.data());
        set(0);
        if(bytes!=target.size() || std::memcmp(target.data(),test.data(),bytes)){
            std::fprintf(stderr,"%s %zu %u: %zu vs %zu\n",name,i,ids[m],bytes,target.size());
            check(false);
        }
        alt.restore(target.data(),bytes,p,out.data(),n);
    }
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==6);
    Adapter old(argv[2]),one(argv[3]),many(argv[4]),cross(argv[5]);
    Cores cpu;check(cpu.all.size()==20);
    Queue::header();
    for(auto name:{"01-easy","02-medium","03-hard","04-random"}){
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
        if(name[1]<='2')bench(cpu,old,one,many,cross,data,name[1]=='1'?"easy1":"medium1",1,3);
        bench(cpu,old,one,many,cross,data,name,20,name[1]<='2'?6:0);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
