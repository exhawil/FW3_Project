#include "core-queue.hpp"
#ifndef GAP_CANDIDATE
constexpr unsigned baseId=573,trialId=654;
#else
constexpr unsigned baseId=659,trialId=GAP_CANDIDATE;
#endif
constexpr bool regularExperiment=(trialId>=694 && trialId<=717) || (trialId>=738 && trialId<=761) || trialId==1414;
static void measure(const Cores& cpu,Adapter& a,Adapter& b,Batch& input,const char* name,unsigned width,int rounds,bool fixed=false){
    Queue q(cpu,a,b,input,width);
    q.baselineId=baseId;
    std::vector<unsigned> all(width,width==1?cpu.p.front():64);
    if(fixed)all.assign(cpu.all.begin(),cpu.all.begin()+width);
    std::vector<Bytes> alt(input.count);
    for(int t=-1;t<rounds;++t)for(unsigned j=0;j<2;++j){
        unsigned m=(j+t+1)%2;
        if(m)input.reference.swap(alt);
        q.run(name,t,m,m?trialId:0,false,all,fifo);
        if(m)input.reference.swap(alt);
    }
    Context old(a),next(b);
    Bytes out(block);
    for(size_t i=0;i<input.count;++i){
        auto& u=input.reference[i];
        auto& v=alt[i];
        const auto n=input.len(i);
        auto p=input.input.data()+block*i;
        check(u.front()==v.front());
        if(Byte(u.front())!=(regularExperiment?151:243))check(u==v);
        old.restore(v.data(),v.size(),p,out.data(),n);
        next.restore(u.data(),u.size(),p,out.data(),n);
        v[1]^=1;
        check(!a.decode(v.data(),v.size(),out.data(),n,&old.opt));
    }
}
int wmain(int argc,wchar_t** argv)try{
    check(argc>=4);
    Adapter a(argv[2]),b(argv[3]);
    Cores cpu;
    check(cpu.all.size()==20);
    Queue::header();
    if(argc>5 && std::wstring_view(argv[4])==L"--batch"){
        std::vector<fs::path> files;
        size_t total=0;
        for(int i=5;i<argc;++i){
            files.push_back(fs::path(argv[1])/argv[i]);
            total+=fs::file_size(files.back());
        }
        Batch data(total);
        size_t at=0;
        for(auto& path:files){
            std::ifstream f(path,std::ios::binary);
            auto n=fs::file_size(path);
            check(n<=total-at && bool(f.read(data.input.data()+at,n)));at+=n;
        }
        check(at==total);
        measure(cpu,a,b,data,"auto20",20,10);
        measure(cpu,a,b,data,"cores14",14,8,true);
        measure(cpu,a,b,data,"fixed20",20,8,true);
        measure(cpu,a,b,data,"cpu0",1,4);
        return 0;
    }
    const bool placementStudy=argc==5 && std::wstring_view(argv[4])==L"--hard";
    if(argc>4 && !placementStudy){
        for(int i=4;i<argc;++i){
            std::ifstream f(argv[i],std::ios::binary|std::ios::ate);
            check(bool(f) && f.tellg()>0);
            Batch data(size_t(f.tellg()));
            f.seekg(0);check(bool(f.read(data.input.data(),data.input.size())));
            std::string label="file"+std::to_string(i-4);
            measure(cpu,a,b,data,label.c_str(),1,8);
        }
        return 0;
    }
    for(auto name:{"01-easy","02-medium","03-hard","04-random"}){
        if(placementStudy && std::string_view(name)!="03-hard")continue;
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
        if(placementStudy){
            measure(cpu,a,b,data,"auto20",20,10);
            measure(cpu,a,b,data,"cores14",14,8,true);
            measure(cpu,a,b,data,"fixed20",20,8,true);
            measure(cpu,a,b,data,"cpu0",1,4);
        }else if(std::string_view(name)=="02-medium"){
            measure(cpu,a,b,data,"single",1,4);
            measure(cpu,a,b,data,"parallel",20,10);
        }else measure(cpu,a,b,data,name,20,regularExperiment?6:0);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
