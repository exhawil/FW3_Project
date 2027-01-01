// Three-way comparator. The private command and literal layouts are
// selected only by the research driver. Each decoder reads its own tag.
#include "core-queue.hpp"
#ifdef WIDE_POLICY
#include "wide-policy.hpp"
#endif
using Setup=void(*)(unsigned);
static Setup packOld,packNew,readOld,readNew;
#ifdef WIDE_COMPARE
static constexpr unsigned control=WIDE_COMPARE;
#else
static constexpr unsigned control=1448;
#endif
static unsigned choice=4,writer=4,variant=1452;
static void configure(unsigned id){
    if(id==control){packOld(control==1448?2:4);readOld(4);}
    else{packNew(writer);readNew(choice);}
}
static void measure(const Cores& cpu,Adapter& base,Adapter& old,Adapter& trial,Batch& batch,
                    unsigned width,unsigned rounds){
    Queue q(cpu,base,old,batch,width,&trial,variant);
    q.baselineId=659;q.selectCodec=configure;
    unsigned ids[]={0,control,variant};
    std::vector<Bytes> ref[3];for(auto& v:ref)v.resize(batch.count);
    std::vector<unsigned> place(width,width==1?cpu.p.front():64);
    for(int t=-1;t<int(rounds);++t)for(unsigned j=0;j<3;++j){
        auto m=(j+std::max(t,0))%3;
        ref[m].swap(batch.reference);
        q.run(width==1?"single":"parallel",t,m,ids[m],false,place,fifo);
        ref[m].swap(batch.reference);
    }
    configure(variant);Context ctx(trial);
    Bytes out(block);
    for(size_t i=0;i<batch.count;++i){
        auto& a=ref[0][i];auto& b=ref[1][i];auto& c=ref[2][i];
        size_t n=batch.len(i);
        auto p=batch.input.data()+i*block;
        ctx.restore(a.data(),a.size(),p,out.data(),n);
        auto offset=9+(Byte(a[0])==243?(n+131071)/131072:0);
        check(b.size()>offset && c.size()>offset && a.size()>offset);
        if(Byte(a[offset])==139){check(a==b && b==c);continue;}
#ifdef CMD_DIRECT
        check(Byte(a[offset])==175);
        check(Byte(b[offset])==175 || Byte(b[offset])==218);
        check(Byte(c[offset])==224 || Byte(c[offset])==225 || Byte(c[offset])==175);
        check(!memcmp(a.data(),c.data(),offset));
        if(Byte(c[offset])==175)check(a==c);
        c[1]^=1;check(!trial.decode(c.data(),c.size(),out.data(),n,&ctx.opt));c[1]^=1;
        check(!trial.decode(c.data(),c.size()-1,out.data(),n,&ctx.opt));continue;
#elif defined(WIDE_HYBRID)
        check(Byte(a[offset])==175);
#ifdef WIDE_SAME
        check(b==c);
#else
        if(Byte(b[offset])==175)check(a==b);
        else check(Byte(b[offset])==217);
#endif
        if(Byte(c[offset])==175){
            check(a==c);
            c[1]^=1;check(!trial.decode(c.data(),c.size(),out.data(),n,&ctx.opt));c[1]^=1;
            check(!trial.decode(c.data(),c.size()-1,out.data(),n,&ctx.opt));continue;
        }
        check(Byte(c[offset])==218 && c.size()>offset+128);
#elif defined(WIDE_POLICY)
        auto votes=wide::votes(reinterpret_cast<const uint8_t*>(p),n);
        check(Byte(a[offset])==175 && Byte(b[offset])==217);
        check(c==(votes>8?b:a));
        if(width==1)printf("vote,%zu,%u\n",i,votes);
        if(votes<=8){
            c[1]^=1;check(!trial.decode(c.data(),c.size(),out.data(),n,&ctx.opt));c[1]^=1;
            check(!trial.decode(c.data(),c.size()-1,out.data(),n,&ctx.opt));continue;
        }
#elif defined(WIDE_LAZY)
        check(Byte(a[offset])==175 && Byte(b[offset])==217 && b==c);
#elif defined(WIDE_TABLES)
        check(Byte(a[offset])==175 && Byte(b[offset])==216 && Byte(c[offset])==217);
#else
        check(Byte(a[offset])==175 && Byte(b[offset])==(control==1448?214:216) && Byte(c[offset])==(writer==3?215:216));
        if(control!=1448)check(b==c);
#endif
        check(!memcmp(a.data(),c.data(),offset));
        c[1]^=1;
        check(!trial.decode(c.data(),c.size(),out.data(),n,&ctx.opt));c[1]^=1;
        check(!trial.decode(c.data(),c.size()-(writer==3?193:128),out.data(),n,&ctx.opt));
    }
}
int wmain(int argc,wchar_t** argv)try{
    check(argc>=8);
    Adapter a(argv[2]),b(argv[3]),c(argv[4]);
    writer=std::stoul(argv[5]);choice=std::stoul(argv[6]);variant=std::stoul(argv[7]);
    packOld=Setup(GetProcAddress(b.lib,"setDuo"));readOld=Setup(GetProcAddress(b.lib,"setDuoKernel"));
    packNew=Setup(GetProcAddress(c.lib,"setDuo"));readNew=Setup(GetProcAddress(c.lib,writer==3?"setMerged":"setDuoKernel"));
    check(packOld && readOld && packNew && readNew);
    Cores cpu;check(cpu.all.size()==20);
#ifdef WIDE_LAZY
    check(argc==8);
    for(auto group:{"01-easy","02-medium","03-hard","04-random"}){
        printf("group,%s\n",group);
#else
    const char* group="02-medium";
#endif
    Queue::header();
    std::vector<fs::path> files;
    if(argc==8){
        for(unsigned i=0;i<1000;++i){
            char part[32];std::snprintf(part,sizeof(part),"%04u.bin",i);
            files.emplace_back(fs::path(argv[1])/group/part);
        }
    }else for(int i=8;i<argc;++i)files.emplace_back(argv[i]);
    size_t size=0;for(auto& path:files)size+=fs::file_size(path);
    check(argc>8 || size==610000000);
    Batch batch(size);size_t off=0;
    for(auto& path:files){
        std::ifstream f(path,std::ios::binary);size_t len=fs::file_size(path);
        check(len<=size-off && bool(f.read(batch.input.data()+off,len)));off+=len;
    }
    check(off==size);measure(cpu,a,b,c,batch,1,3);measure(cpu,a,b,c,batch,20,6);
#ifdef WIDE_LAZY
        std::fflush(stdout);
    }
#endif
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
