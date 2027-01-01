#include "core-queue.hpp"
static void (*choose)(unsigned);
static void selectFormat(unsigned mode){choose(mode-900);}
static void measure(const Cores& cpu,Adapter& a,Adapter& b,Batch& input,const char* name,unsigned width,int rounds){
    Queue q(cpu,a,b,input,width);
    q.baselineId=659;q.selectCodec=selectFormat;
    std::vector<unsigned> all(width,width==1?cpu.p.front():64);
    // One reusable copy for each side, even with multiple encoders.
    std::vector<Bytes> other(input.count);
    constexpr unsigned modes[]={0,900,904,905,906};
    for(int t=-1;t<rounds;++t)for(unsigned j=0;j<std::size(modes);++j){
        auto slot=t<0?j:(j+2*t)%std::size(modes);
        auto id=modes[slot];
        if(id>900){
            for(auto& v:other)v.clear();
            input.reference.swap(other);
        }
        q.run(name,t,unsigned(slot),id,false,all,fifo);
        if(id<=900)continue;
        input.reference.swap(other);
        if(t!=-1)continue;
        Context reader(b);
        Bytes out(block);
        for(size_t i=0;i<input.count;++i){
            auto& x=input.reference[i];auto& y=other[i];
            auto p=input.input.data()+i*block;
            auto n=input.len(i);
            reader.restore(x.data(),x.size(),p,out.data(),n);
            if(Byte(x[0])==151 && Byte(x[9])==139 && (x[10] || x[11] || x[12])){
                check(Byte(y[9])==240+id-900 && y.size()<=x.size());
                check(!std::memcmp(x.data(),y.data(),9) && !std::memcmp(x.data()+10,y.data()+10,3));
                y[1]^=1;
                check(!b.decode(y.data(),y.size(),out.data(),n,&reader.opt));
            }else check(x==y);
        }
    }
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter a(argv[2]),b(argv[3]);
    choose=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(b.lib,"setMini"));
    check(choose!=nullptr);
    Cores cpu;check(cpu.all.size()==20);
    Queue::header();
    for(auto name:{"03-hard","01-easy","02-medium","04-random"}){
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
        if(name[1]=='3'){
            measure(cpu,a,b,data,"single",1,5);
            measure(cpu,a,b,data,"parallel",20,10);
        }else measure(cpu,a,b,data,name,20,0);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
