#include "sequence-driver.hpp"
using Select=void(*)(unsigned);
int wmain(int argc,wchar_t** argv)try{
    check(argc==4 || argc==5);
    Adapter a(argv[2]),b(argv[3]);
    Context base(a),lab(b);
    auto set=Select(GetProcAddress(b.lib,"setWalk"));check(set!=nullptr);
    Bytes full(block),out(block),packed(capacity),ref(capacity);
    std::ifstream f(fs::path(argv[1])/"02-medium"/"0000.bin",std::ios::binary);
    check(bool(f.read(full.data(),block)));
    if(argc==5){
        Adapter fixed(argv[4]);
        Context next(fixed);
        while(true){
            base.pack(full.data(),block,ref.data());
            if(Byte(ref[0])==243)break;
            check(bool(f.read(full.data(),block)));
        }
        auto region=(char*)VirtualAlloc(nullptr,block+4096,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
        check(region!=nullptr);
        DWORD old;
        check(VirtualProtect(region+block,4096,PAGE_NOACCESS,&old));
        puts("raw,route,packed");
        for(size_t center:{4096u,65536u,131072u,262144u,524288u,1048576u,2097152u,4194304u})
        for(int step:{-13,-12,-11,-8,-1,0,1,7,8,11,12,13}){
            auto n=center+step;if(n>block)continue;
            auto src=region+block-n;
            std::memcpy(src,full.data(),n);
            auto bytes=next.pack(src,n,packed.data());
            unsigned route=Byte(packed[0]);
            set(route==243?650:573);
            check(lab.pack(src,n,ref.data())==bytes && !std::memcmp(packed.data(),ref.data(),bytes));
            base.restore(packed.data(),bytes,src,out.data(),n);
            packed[1]^=1;
            check(!a.decode(packed.data(),bytes,out.data(),n,&base.opt));
            printf("%zu,%u,%zu\n",n,route,bytes);
        }
        check(VirtualFree(region,0,MEM_RELEASE));
        return 0;
    }
    auto region=(char*)VirtualAlloc(nullptr,block+4096,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
    check(region!=nullptr);
    DWORD old;
    check(VirtualProtect(region+block,4096,PAGE_NOACCESS,&old));
    puts("raw,pattern,route,mode,packed");
    for(size_t center:{4096u,65536u,131072u,262144u,4194304u})
    for(int step:{-13,-12,-11,-8,-1,0,1,7,8,11,12,13})
    for(unsigned pattern=0;pattern<4;++pattern){
        size_t n=center+step;if(n>block)continue;
        char* src=region+block-n;
        unsigned seed=7723;
        if(pattern==3)std::memcpy(src,full.data(),n);
        else for(size_t j=0;j<n;++j){
            seed=1664525*seed+1013904223;
            src[j]=pattern==0?char((j%313)*19%107):pattern==1?char((seed>>24)&63):char((j%11)*23);
            if(pattern==1 && j>8192 && j%17<5)src[j]=src[j-8192];
            if(pattern==2 && j%31==0 && j%62!=0)src[j]=char(0xe8);
        }
        size_t reference=0;
        for(unsigned m=630;m<=653;++m){
            set(m);
            auto size=lab.pack(src,n,packed.data());
            if(m==630){reference=size;std::memcpy(ref.data(),packed.data(),size);}
            if(m==642)check(reference==size && !std::memcmp(packed.data(),ref.data(),size));
            base.restore(packed.data(),size,src,out.data(),n);
            packed[1]^=1;
            check(!a.decode(packed.data(),size,out.data(),n,&base.opt));
            auto route=Byte(packed[0])==243?243:selectProfile({(Byte*)src,n});
            printf("%zu,%u,%u,%u,%zu\n",n,pattern,route,m,size);
        }
    }
    check(VirtualFree(region,0,MEM_RELEASE));
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
