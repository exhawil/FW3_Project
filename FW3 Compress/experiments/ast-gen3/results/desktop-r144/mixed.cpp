#define wmain old_main
#include "resident.cpp"
#include "encode.hpp"
#undef wmain
#include <random>
int wmain()try{
    auto dll=fs::absolute(L"FW3Ast.dll");
    size_t correct=0,rejected=0,shifted=0,cleared=0;
    for(unsigned threads:{1,4,20}){
        RouteApi packer(dll.c_str(),true,threads>1),reader(dll.c_str(),false,threads>1);
        Pool<RouteBase> enc(threads,packer),dec(threads,reader);
        std::mt19937_64 gen(987);
        for(size_t round=0;round<8;++round){
            size_t n=(round==7?groupBytes:3*frame)+131072+round*7;
            Vec src(n),ref(n+n/8+65536),buf(ref.size()+128),out(n);
            for(size_t i=0;i<n;i+=8){
                auto v=gen();std::memcpy(src.data()+i,&v,std::min<size_t>(n-i,8));
            }
            // Incompressible-looking prefix followed by a sparse island.
            // This shortens an earlier packet after later offsets were guessed.
            if(round!=0){
                size_t begin=frame*(round%2)+12345;
                std::memset(src.data()+begin,0,32768+round*407);
            }
            if(round==6)std::memcpy(src.data()+2*frame,src.data(),frame);
            auto sig=hash(src);
            In input{src};
            Output dst(ref);
            pack(input,dst,enc);
            auto size=ref.size()-dst.data.size();
            ref.resize(size);
            for(size_t pad:{0u,1u,63u}){
                std::fill(buf.begin(),buf.end(),0x9d);
                size_t cap=pad==0?size:buf.size()-128;
                auto target=Out(buf).subspan(pad,cap);
                auto used=resident::compress(src,target,enc);
                need(used==size && !std::memcmp(ref.data(),target.data(),size));
                need(std::all_of(buf.begin(),buf.begin()+pad,[](B x){return x==0x9d;}));
                need(std::all_of(buf.begin()+pad+cap,buf.end(),[](B x){return x==0x9d;}));
                auto spare=target.subspan(size);
                need(std::all_of(spare.begin(),spare.end(),[](B x){return x==0x9d || x==0;}));
                if(std::count(spare.begin(),spare.end(),0)>1024)++cleared;
                if(round && round!=6 && size+16384<n)++shifted;
                resident::restore(target.first(size),out,dec);
                need(src==out && hash(src)==sig);++correct;
            }
            for(auto cap:{size-1,size-9,size/2,size_t(16)}){
                std::fill(buf.begin(),buf.end(),0x9d);
                try{resident::compress(src,Out(buf).first(cap),enc);throw std::logic_error("accepted short buffer");}
                catch(const std::runtime_error&){++rejected;}
                need(std::all_of(buf.begin()+cap,buf.end(),[](B x){return x==0x9d;}));
            }
        }
    }
    printf("equivalent=%zu shorter=%zu wiped=%zu rejected=%zu\n",correct,shifted,cleared,rejected);
    need(shifted && correct==72 && rejected==96);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
