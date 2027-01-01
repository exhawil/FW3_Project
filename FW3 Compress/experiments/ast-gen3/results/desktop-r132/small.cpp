// Independent packet experiment. Only paths under Windows are sampled.
// The caller receives aggregate measurements, never file names or bytes.
#include "duo_win.hpp"
#include "engine.hpp"
#include "route-run.hpp"
#include <filesystem>
#include <fstream>
#include <chrono>
#include <cstdio>
#include <memory>
#include <libdeflate.h>
#include <lz4.h>
namespace fs=std::filesystem;
using namespace ast3;
using Vec=std::vector<B>;
using Clock=std::chrono::steady_clock;
struct Sample{Vec data,wire;size_t z=0;};
using Set=std::vector<Sample>;
void collect(Set& set,fs::path root,size_t cap,bool hold){
    std::error_code ec;
    std::vector<fs::path> paths;
    for(auto& e:fs::recursive_directory_iterator(root,fs::directory_options::skip_permission_denied,ec)){
        if(!e.is_regular_file(ec))continue;
        auto f=e.path();
        auto ext=f.extension().wstring();
        for(auto& c:ext)c=towlower(c);
        if(ext!=L".xml" && ext!=L".manifest" && ext!=L".mui" && ext!=L".dll" &&
           ext!=L".txt" && ext!=L".js" && ext!=L".ps1" && ext!=L".ttf" && ext!=L".png" &&
           ext!=L".ini" && ext!=L".admx" && ext!=L".adml" && ext!=L".html" && ext!=L".exe")continue;
        auto n=e.file_size(ec);
        if(n>=96 && n<131072)paths.push_back(f);
        if(paths.size()>=20000)break;
    }
    auto rank=[](const fs::path& p){return hash({(B*)p.c_str(),2*p.native().size()});};
    std::sort(paths.begin(),paths.end(),[&](auto& a,auto& b){return rank(a)<rank(b);});
    size_t limit=set.size()+cap;
    for(auto& f:paths){
        auto n=fs::file_size(f,ec);
        if(n<96 || n>=131072)continue;
        Vec x(n);
        if(!std::ifstream(f,std::ios::binary).read((char*)x.data(),n))continue;
        set.push_back({std::move(x),Vec(n+64)});
        if(set.size()==limit)break;
    }
}
struct Study{
    RouteApi api{fs::absolute(L"FW3Ast.dll").c_str(),true,false};
    Engine<RouteBase> engine{api};
    RouteApi back{fs::absolute(L"FW3Ast.dll").c_str(),false,false};
    Engine<RouteBase> decoder{back};
    Vec packet=Vec(header+room);
    Vec scratch=Vec(frame);
    libdeflate_compressor *fast=libdeflate_alloc_compressor(1),*dense=libdeflate_alloc_compressor(4);
    libdeflate_decompressor *reader=libdeflate_alloc_decompressor();
    ~Study(){libdeflate_free_compressor(fast);libdeflate_free_compressor(dense);libdeflate_free_decompressor(reader);}
    size_t pack(View x,int arm){
        if(arm==0 || x.size()<96)return engine.encode(x,packet,probe(x),true);
        auto out=packet.data()+header;
        size_t n=x.size(),z=0;
        if(arm==1 || arm==4)
            z=libdeflate_deflate_compress(arm==1?fast:dense,x.data(),n,out+8,n-1);
        if(arm==2)z=LZ4_compress_default((const char*)x.data(),(char*)out+8,int(n),int(n-1));
        if(arm==3 && n>=4096){
            z=engine.base.pack(x,{out,room});
            if(z<n+8)return seal(packet,Duo,U(n),z);
            z=0;
        }
        if(!z){std::memcpy(out+8,x.data(),n);z=n;}
        put(out,hash(x));
        return seal(packet,Raw,U(n),8+z);
    }
    void restore(View p,Out y,int arm){
        if(!arm){decoder.decode(p,y);return;}
        auto check=key(p.data()+12);
        auto body=p.subspan(header);
        need(load(p.data())==magic && load(p.data()+4)==y.size() &&
             check==hash(body,(uint64_t(load(p.data()+8))<<32)|y.size()));
        if(p[11]==Duo){decoder.base.unpack(body,y);return;}
        auto src=body.subspan(8);
        if(src.size()==y.size())std::memcpy(y.data(),src.data(),y.size());
        else if(arm==2)need(LZ4_decompress_safe((char*)src.data(),(char*)y.data(),int(src.size()),int(y.size()))==int(y.size()));
        else{
            size_t used=0;
            need(libdeflate_deflate_decompress_ex(reader,src.data(),src.size(),y.data(),y.size(),&used,nullptr)==LIBDEFLATE_SUCCESS && used==src.size());
        }
        need(hash(y)==key(body.data()));
    }
    void run(const char* label,Set& set,int arm,int rep){
        size_t bytes=0,total=0,stored=0;
        auto t=Clock::now();
        for(auto& i:set){
            i.z=pack(i.data,arm);
            need(i.z<=i.wire.size());
            std::memcpy(i.wire.data(),packet.data(),i.z);
            bytes+=i.z;total+=i.data.size();stored+=i.z>=i.data.size()+28;
        }
        auto a=Clock::now();
        for(auto& i:set)restore({i.wire.data(),i.z},{scratch.data(),i.data.size()},arm);
        auto b=Clock::now();
        for(auto& i:set){
            restore({i.wire.data(),i.z},{scratch.data(),i.data.size()},arm);
            need(!std::memcmp(i.data.data(),scratch.data(),i.data.size()));
        }
        printf("%s,%d,%d,%zu,%zu,%zu,%zu,%.2f,%.2f\n",label,arm,rep,set.size(),total,bytes,stored,
            std::chrono::duration<double,std::micro>(a-t).count(),std::chrono::duration<double,std::micro>(b-a).count());
        fflush(stdout);
    }
};
int wmain(int argc,wchar_t** argv)try{
    need(argc==3);
    fs::path windows=argv[1];
    Set set;
    if(argv[2][0]==L'0'){
        collect(set,windows/L"PolicyDefinitions",600,false);
        collect(set,windows/L"System32",1200,false);
    }else{
        collect(set,windows/L"SysWOW64",1200,true);
        collect(set,windows/L"Microsoft.NET",600,true);
    }
    need(set.size()>=300);
    Set sizes[4];
    for(auto& i:set)sizes[i.data.size()<1024?0:i.data.size()<4096?1:i.data.size()<32768?2:3].push_back(std::move(i));
    auto study=std::make_unique<Study>();
    puts("panel,arm,rep,count,raw,bytes,stored,pack_us,unpack_us");
    for(int j=0;j<4;++j){
        auto& panel=sizes[j];
        if(panel.empty())continue;
        for(int rep=0;rep<5;++rep)for(int k=0;k<5;++k)
            study->run(j==0?"xs":j==1?"sm":j==2?"md":"lg",panel,(k+rep)%5,rep);
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
