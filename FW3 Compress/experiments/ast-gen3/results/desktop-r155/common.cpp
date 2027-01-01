#include "stream_api.hpp"
#include "duo_win.hpp"
#include "route-run.hpp"
#include <zstd.h>
#include <chrono>
#include <barrier>
#include <thread>
#include <atomic>
#include <cstdio>
struct codec_options_t{int level,additional_param;char* work_mem;int threads;};
__declspec(dllimport) char* ai(size_t,size_t,size_t);
__declspec(dllimport) void af(char*);
__declspec(dllimport) int64_t ac(char*,size_t,char*,size_t,codec_options_t*);
__declspec(dllimport) int64_t ad(char*,size_t,char*,size_t,codec_options_t*);
namespace fw3::archive {
namespace {
using namespace ast3;
namespace fs=std::filesystem;
using Clock=std::chrono::steady_clock;
constexpr size_t lanes=20,stride=room+64;
int choice(){
    char key[8]{};need(GetEnvironmentVariableA("AST_CODEC",key,8)==1);
    need(*key>='1' && *key<='5');return *key-'0';
}
struct Unit{
    codec_options_t opt{0,0,nullptr,1};
    std::unique_ptr<DuoBase> two;
    std::unique_ptr<Engine<RouteBase>> three;
    ZSTD_CCtx* c=nullptr;ZSTD_DCtx* d=nullptr;
    explicit Unit(int id,bool pack,Api& api,RouteApi& route){
        if(id==1){opt.work_mem=ai(frame,0,0);need(opt.work_mem);}
        if(id==2)two=std::make_unique<DuoBase>(api);
        if(id==3)three=std::make_unique<Engine<RouteBase>>(route);
        if(id>=4){
            if(pack){c=ZSTD_createCCtx();need(c);}else{d=ZSTD_createDCtx();need(d);}
        }
    }
    ~Unit(){if(opt.work_mem)af(opt.work_mem);ZSTD_freeCCtx(c);ZSTD_freeDCtx(d);}
    size_t compress(int id,Buffer x,Buffer y,size_t& skip){
        skip=0;
        if(id==1)return ac((char*)x.data(),x.size(),(char*)y.data(),y.size(),&opt);
        if(id==2)return two->pack(x,y);
        if(id==3)return three->encode(x,y,probe(x),true,&skip);
        auto n=ZSTD_compressCCtx(c,y.data()+8,y.size()-8,x.data(),x.size(),id==4?1:4);
        need(!ZSTD_isError(n));put(y.data(),hash(x));return n+8;
    }
    void expand(int id,Buffer x,Buffer y){
        if(id==1)need(ad((char*)x.data(),x.size(),(char*)y.data(),y.size(),&opt)==y.size());
        else if(id==2)two->unpack(x,y);
        else if(id==3)three->decode(x,y);
        else{
            need(x.size()>8 && ZSTD_decompressDCtx(d,y.data(),y.size(),x.data()+8,x.size()-8)==y.size());
            need(key(x.data())==hash(y));
        }
    }
};
struct Lane {
    Buffer plain,packed;
    size_t skip=0;
};
uint64_t run(ast::io::File& file,uint64_t start,uint64_t end,uint64_t raw,unsigned workers,const Gather* read,const Charge* charge,const Scatter* write){
    int id=choice();bool pack=bool(read);
    need(raw && workers==lanes);
    Api api(id==2?fs::absolute("Gen2.dll").c_str():nullptr);
    RouteApi route(id==3?fs::absolute("FW3Ast.dll").c_str():nullptr,pack,true);
    std::vector<B> src(lanes*frame),dst(lanes*stride);
    std::array<Lane,lanes> job;
    std::vector<std::unique_ptr<Unit>> units;
    for(unsigned i=0;i<lanes;++i)units.emplace_back(new Unit(id,pack,api,route));
    std::atomic_size_t cursor{0};
    std::barrier sync(lanes+1);bool stop=false;size_t count=0;
    std::atomic_bool bad{false};
    std::vector<std::thread> pool;
    auto finish=[&]{stop=true;sync.arrive_and_wait();for(auto& t:pool)t.join();};
    try{
        for(size_t i=0;i<lanes;++i)pool.emplace_back([&,i]{
            for(;;){
                sync.arrive_and_wait();if(stop)return;
                try{
                    for(size_t j;(j=cursor.fetch_add(1))<count;){
                        auto& s=job[j];
                        if(pack){
                            auto z=units[i]->compress(id,s.plain,s.packed,s.skip);
                            need(z && z<=stride && s.skip<=stride-z);
                            s.packed=s.packed.subspan(s.skip,z);
                        }else units[i]->expand(id,s.packed,s.plain);
                    }
                }catch(...){bad=true;}
                sync.arrive_and_wait();
            }
        });
    }catch(...){for(auto i=pool.size();i<lanes;++i)sync.arrive_and_drop();finish();throw;}
    uint64_t pos=start;
    double input=0,codec=0,output=0;
    auto elapsed=[](auto from){return std::chrono::duration<double,std::milli>(Clock::now()-from).count();};
    try{
        while(raw){
            auto amount=std::min<uint64_t>(raw,src.size());count=(amount+frame-1)/frame;
            Buffer block{src.data(),size_t(amount)};
            auto t=Clock::now();
            if(pack)(*read)(block);
            std::array<uint32_t,1+lanes> sizes{};sizes[0]=id;
            Buffer table{(B*)sizes.data(),(count+1)*4};
            if(!pack){
                need(pos<=end && table.size()<=end-pos);file.read(pos,table);pos+=table.size();
                need(sizes[0]==id);
            }
            for(size_t j=0;j<count;++j){
                auto& s=job[j];s.plain=block.subspan(j*frame,std::min(frame,block.size()-j*frame));
                s.packed=Buffer(dst).subspan(j*stride,stride);
                if(!pack){
                    size_t n=sizes[j+1];need(n && n<=stride && n<=end-pos);
                    s.packed=s.packed.first(n);file.read(pos,s.packed);pos+=n;
                }
            }
            input+=elapsed(t);cursor=0;t=Clock::now();
            sync.arrive_and_wait();sync.arrive_and_wait();
            codec+=elapsed(t);need(!bad);
            t=Clock::now();
            if(pack){
                for(size_t j=0;j<count;++j)sizes[j+1]=uint32_t(job[j].packed.size());
                file.write(pos,table);pos+=table.size();
                for(size_t j=0;j<count;++j){
                    auto& s=job[j];file.write(pos,s.packed);pos+=s.packed.size();
                    (*charge)(s.plain.size(),s.packed.size()+(j?0:table.size()));
                }
            }else (*write)(block);
            output+=elapsed(t);raw-=amount;
        }
        if(!pack)need(pos==end);
    }catch(...){finish();throw;}
    finish();
    FILE* log=nullptr;need(!fopen_s(&log,"phase.txt","w"));std::fprintf(log,"PHASE %.4f %.4f %.4f\n",input,codec,output);std::fclose(log);
    return pos;
}
}
uint64_t encode(ast::io::File& f,uint64_t start,uint64_t raw,unsigned w,const Gather& g,const Charge& c){return run(f,start,0,raw,w,&g,&c,nullptr);}
void decode(ast::io::File& f,uint64_t start,uint64_t end,uint64_t raw,unsigned w,const Scatter& s){run(f,start,end,raw,w,nullptr,nullptr,&s);}
}
