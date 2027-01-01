#include "core-queue.hpp"
static void paired(const Cores& cpu,Adapter& a,Adapter& b,Batch& data,const char* label,
                   unsigned width,int trials,int extra,unsigned id){
    Queue q(cpu,a,b,data,width);
    q.baselineId=id>=660?659:654;
    std::vector<unsigned> assignment(width,width==1?cpu.p.front():64);
    for(int t=-1;t<trials+extra;++t){
        q.restoreOnly=t>=trials;
        for(unsigned j=0;j<2;++j){
            unsigned m=(j+t+1)%2;
            q.run(label,t,m,m?id:0,false,assignment,fifo);
        }
    }
    // Check the same packed bytes with the new reader and the legacy one.
    Context old(a),next(b);
    Bytes out(block);
    for(size_t i=0;i<data.count;++i){
        auto& buf=data.reference[i];
        size_t n=data.len(i);
        auto src=data.input.data()+i*block;
        old.restore(buf.data(),buf.size(),src,out.data(),n);
        next.restore(buf.data(),buf.size(),src,out.data(),n);
        buf[1]^=1;
        check(!b.decode(buf.data(),buf.size(),out.data(),n,&next.opt));
        buf[1]^=1;
    }
}
int wmain(int argc,wchar_t** argv)try{
    check(argc>=5);
    Cores cpu;check(cpu.all.size()==20);
    Adapter a(argv[2]),b(argv[3]);
    unsigned id=unsigned(std::stoul(argv[4]));
    Queue::header();
    if(argc>5){
        size_t total=0;
        for(int i=5;i<argc;++i)total+=fs::file_size(argv[i]);
        Batch data(total);
        size_t pos=0;
        for(int i=5;i<argc;++i){
            std::ifstream f(argv[i],std::ios::binary);
            size_t n=fs::file_size(argv[i]);
            check(n<=total-pos && bool(f.read(data.input.data()+pos,n)));pos+=n;
        }
        check(pos==total);
        paired(cpu,a,b,data,"held20",20,6,8,id);
        paired(cpu,a,b,data,"held1",1,2,6,id);
        return 0;
    }
    for(auto name:{"01-easy","02-medium","03-hard","04-random"}){
        Batch data(610000000);
        size_t pos=0;
        for(unsigned i=0;i<1000;++i){
            char part[32];std::snprintf(part,sizeof(part),"%04u.bin",i);
            auto file=fs::path(argv[1])/name/part;
            std::ifstream f(file,std::ios::binary);
            size_t n=fs::file_size(file);
            check(n<=data.input.size()-pos && bool(f.read(data.input.data()+pos,n)));pos+=n;
        }
        check(pos==data.input.size());
        if(std::string_view(name)=="02-medium"){
            paired(cpu,a,b,data,"parallel",20,8,8,id);
            paired(cpu,a,b,data,"single",1,4,6,id);
        }else{
            paired(cpu,a,b,data,name,20,0,6,id);
        }
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
