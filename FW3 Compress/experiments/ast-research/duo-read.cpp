// Whole-class decode only. Identical packed frames for all candidates.
#include "core-queue.hpp"
using Select=void(*)(unsigned);
static Select method;
static void choose(unsigned id){method(id-920);}
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter first(argv[2]),test(argv[3]);
    auto train=Select(GetProcAddress(first.lib,"setDuo"));
#ifdef WIDE_READ
    method=Select(GetProcAddress(test.lib,"setDuoKernel"));
    check(train && method);train(4);
#elif defined(DUO_INTERLEAVE)
    method=Select(GetProcAddress(test.lib,"setMerged"));
    check(train && method && first.lib==test.lib);train(3);method(0);
#else
    method=Select(GetProcAddress(test.lib,"setDuoKernel"));
    check(train && method);train(2);
#endif
    Cores cpu;check(cpu.all.size()==20);
    Batch data(610000000);
    size_t offset=0;
    for(unsigned i=0;i<1000;++i){
        char part[32];std::snprintf(part,sizeof(part),"%04u.bin",i);
        std::ifstream f(fs::path(argv[1])/"02-medium"/part,std::ios::binary|std::ios::ate);
        check(bool(f));size_t len=size_t(f.tellg());f.seekg(0);
        check(len<=data.input.size()-offset && bool(f.read(data.input.data()+offset,len)));offset+=len;
    }
    check(offset==data.input.size());
    Context writer(first),study(test);
    Bytes out(block);
    for(size_t i=0;i<data.count;++i){
        auto p=data.input.data()+i*block;auto n=data.len(i);
        auto buf=data.packed.data()+i*capacity;
        auto bytes=writer.pack(p,n,buf);
        data.ticks[i].bytes=bytes;
        data.reference[i].assign(buf,buf+bytes);
#ifdef DUO_INTERLEAVE
        method(0);
#endif
        writer.restore(buf,bytes,p,out.data(),n);
        auto at=9+(Byte(buf[0])==243?(n+131071)/131072:0);
#ifdef WIDE_QUARTER
        check(Byte(buf[at])==219);
#elif defined(WIDE_LAYOUT)
        check(Byte(buf[at])==218);
#elif defined(WIDE_READ)
        check(Byte(buf[at])==216);
#elif defined(DUO_INTERLEAVE)
        check(Byte(buf[at])==215);
#else
        check(Byte(buf[at])==214);
#endif
        for(unsigned k=0;k<8;++k){
            method(k);
#ifdef DUO_INTERLEAVE
            if(i<2)study.restore(buf,bytes,p,out.data(),n);
#endif
            buf[1]^=1;
            check(!test.decode(buf,bytes,out.data(),n,&study.opt));
            buf[1]^=1;
        }
    }
    Queue::header();
    for(unsigned width:{1,20}){
        Queue q(cpu,first,test,data,width);
        q.restoreOnly=true;q.selectCodec=choose;
        std::vector<unsigned> place(width,width==1?cpu.p.front():64);
        for(int t=-1;t<(width==1?4:6);++t)for(unsigned j=0;j<8;++j){
            unsigned k=(j+3*std::max(t,0))%8;
            q.run(width==1?"single":"parallel",t,k,920+k,false,place,fifo);
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
