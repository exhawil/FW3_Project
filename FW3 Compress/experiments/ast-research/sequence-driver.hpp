#pragma once
#include "adapter.hpp"
#include <array>
#include <bit>
#include <cmath>
#include <span>
#include <numeric>
extern "C" {
#include "compress/zstd_compress_internal.h"
}
using Byte=unsigned char;
using Input=std::span<const Byte>;
#include "profile.hpp"
using Hook=void(*)(void*,const unsigned*,const unsigned*,const void*,size_t);
using Setter=void(*)(Hook);

template<class Run> void visitFrames(const fs::path& base,Run run){
    for(const auto* name:{"01-easy","02-medium","03-hard","04-random"}){
        Bytes raw(block);
        size_t used=0,total=0;
        unsigned id=0;
        for(unsigned file=0;file<1000;++file){
            char part[32];std::snprintf(part,sizeof(part),"%04u.bin",file);
            std::ifstream f(base/name/part,std::ios::binary|std::ios::ate);
            check(bool(f));size_t left=size_t(f.tellg());f.seekg(0);
            check(left<=610000000-total);
            while(left){
                auto count=std::min(block-used,left);
                check(bool(f.read(raw.data()+used,count)));
                total+=count;left-=count;used+=count;
                if(used==block){run(name,id++,raw.data(),used);used=0;}
            }
        }
        if(used)run(name,id++,raw.data(),used);
        check(id==146 && total==610000000);
        std::fflush(stdout);
    }
}
template<class Lab> int explore(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter reference(argv[2]),probe(argv[3]);
    auto set=reinterpret_cast<Setter>(GetProcAddress(probe.lib,"setSequenceHook"));
    check(set!=nullptr);
    Context original(reference),active(probe);
    Bytes control(capacity),packed(capacity),out(block);
    Lab::header();
    visitFrames(argv[1],[&](const char* group,unsigned frame,char* src,size_t n){
        unsigned route=selectProfile({reinterpret_cast<Byte*>(src),n});
        auto base=original.pack(src,n,control.data());
        original.restore(control.data(),base,src,out.data(),n);
        if(Byte(control[0])==243)route=243;
        for(unsigned mode=0;mode<Lab::cases;++mode){
            Lab::begin(mode);
            set(Lab::observe);
            auto bytes=active.pack(src,n,packed.data());
            set(nullptr);
            check(!Lab::failed);
            if(!mode)check(base==bytes && !std::memcmp(control.data(),packed.data(),base));
            // Use the unmodified decoder even for counterfactual outputs.
            original.restore(packed.data(),bytes,src,out.data(),n);
            Lab::report(group,frame,route,n,bytes);
        }
    });
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
