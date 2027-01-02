#include "engine.hpp"
#include "samples.hpp"
using namespace g4;
namespace {
enum Direction {Fixed,Further,Nearer,Either,Strict,Full,Ordinary,Policies};
constexpr const char *label[]={"fixed","skip","repeat","one-way","forward","free","ordinary"};
struct Path32 {
    std::array<u32,64> q{};
    u32 cost=0;
};
// Replay the same 32-state dynamic program used by the GPU. Only the
// permitted motion inside each 1024-bit unit changes.
Path32 solve(const Tape &x,const Tape &y,u32 p,u32 q,Direction mode) {
    const u32 start=std::clamp(q,16u,frameBits-1024-15)-16;
    std::array<u32,32> prev{},now{};
    std::array<std::array<u8,32>,64> back;
    for(u32 j=0;j<64;++j) {
        for(u32 k=0;k<32;++k) {
            u32 cost=UINT32_MAX,who=0;
            for(u32 old=0;old<32;++old) {
                if((mode==Fixed && k!=old) || (mode==Further && k<old) ||
                   (mode==Nearer && k>old) || (mode==Strict && old>k+16)) continue;
                if(prev[old]+7<cost) {cost=prev[old]+7;who=old;}
            }
            if(prev[k]<cost) {cost=prev[k];who=k;}
            if(k && mode!=Fixed && mode!=Nearer && prev[k-1]+4<cost) {cost=prev[k-1]+4;who=k-1;}
            if(k<31 && mode!=Fixed && mode!=Further && prev[k+1]+4<cost) {cost=prev[k+1]+4;who=k+1;}
            now[k]=cost+std::popcount((x.at(p+16*j)^y.at(start+16*j+k))&65535);
            back[j][k]=u8(who);
        }
        prev=now;
    }
    u32 state=u32(std::min_element(prev.begin(),prev.end())-prev.begin());
    Path32 r;r.cost=prev[state];
    for(u32 j=64;j>0;--j) {
        r.q[j-1]=start+16*(j-1)+state;
        state=back[j-1][state];
    }
    return r;
}
struct Metrics {
    u32 tiles=0,back=0,forward=0,both=0,turn=0,rewind=0,returns=0;
    void record(const Path32 &v) {
        bool plus=false,minus=false;
        int prior=0;
        for(u32 j=1;j<64;++j) {
            const auto a=v.q[j-1],b=v.q[j];
            if(a+16==b) continue;
            const int sign=b>a+16?1:-1;
            forward+=sign==1;back+=sign==-1;
            rewind+=b<a;
            minus|=sign==-1;plus|=sign==1;
            turn+=prior && prior!=sign;
            prior=sign;
        }
        ++tiles;both+=plus && minus;
        returns+=plus && minus && v.q[0]+16*63==v.q[63];
    }
};
void run(Engine &engine,const fs::path &path) {
    const auto data=load(path,0,u32(fs::file_size(path)));
    Report st;
    const auto archive=engine.pack(data,st);
    require(restore(archive,20)==data);
    std::vector<View> parts;std::vector<Sector> groups;
    inspect(archive,parts,&groups);
    const auto n=u32(parts.size());
    std::vector<std::array<Packet,Policies>> variants(n);
    std::vector<Metrics> logs(n);
    std::vector<u32> touched(n);
    auto read=[&](u32 i){
        auto v=View(data).subspan(size_t(i)*blockBytes);
        return Tape::read(v,0,8*u32(std::min(v.size(),size_t(blockBytes))));
    };
    engine.cpu.work(n,[&](u32 i) {
        auto &results=variants[i];
        const auto x=read(i);
        auto f=parts[i];
        if(f.empty()) {results.fill(seal(x,x,Raw));return;}
        const auto env=open(f);
        Packet original{env.mode,env.body.n,Bytes(f.begin(),f.end())};
        if(env.mode!=Guided) {results.fill(original);return;}
        auto &row=st.control[i];const auto &trail=row.prior;
        require(!row.ordinary.data.empty());
        Reader r{env.body};
        const u32 level=1+r.get(1),ref=r.get(G4_WINDOW);
        const auto y=read(ref);
        u32 rule=0;
        const auto expect=walkRead(r,rule);
        require(expect.zone==16 && expect.begin==trail.first*1024 && expect.q.size()==64*trail.count);
        std::array<TiledPath,Ordinary> alt;
        for(auto &t:alt) {t.begin=expect.begin;t.zone=16;t.q.reserve(expect.q.size());}
        for(u32 j=0;j<trail.count;++j) {
            const u32 p=expect.begin+j*1024,q=trail.q[j];
            std::array<Path32,Ordinary> paths{};
            if(row.refined[j]) {
                for(auto k:{Fixed,Further,Nearer,Strict,Full}) paths[k]=solve(x,y,p,q,k);
                paths[Either]=paths[Further].cost<paths[Nearer].cost?paths[Further]:paths[Nearer];
            } else for(auto &u:paths) for(u32 k=0;k<64;++k) u.q[k]=q+16*k;
            logs[i].record(paths[Full]);
            for(u32 k=0;k<Ordinary;++k)
                alt[k].q.insert(alt[k].q.end(),paths[k].q.begin(),paths[k].q.end());
        }
        require(alt[Full].q==expect.q);
        results[Ordinary]=row.ordinary;
        for(u32 k=0;k<Ordinary;++k) {
            auto body=guidedCode(x,y,alt[k],rule,ref,level);
            require(restoreGuided(body,y,ref,level)==x);
            if(k==Full) require(body==env.body);
            if(byteCount(body.n)+16<byteCount(row.ordinary.bits)) results[k]=seal(x,body,Guided);
            else results[k]=row.ordinary;
        }
        touched[i]=1;
    });
    Metrics totals;u32 used=0;
    for(u32 i=0;i<n;++i) {
        const auto &v=logs[i];used+=touched[i];
        totals.tiles+=v.tiles;totals.back+=v.back;totals.forward+=v.forward;
        totals.both+=v.both;totals.turn+=v.turn;totals.rewind+=v.rewind;totals.returns+=v.returns;
    }
    std::printf("%s %zu touched %u\n",path.stem().string().c_str(),data.size(),used);
    std::printf(" units %u mixed %u return %u\n",totals.tiles,totals.both,totals.returns);
    std::printf(" skip %u repeat %u turns %u backward %u\n",totals.forward,totals.back,totals.turn,totals.rewind);
    for(u32 k=0;k<Policies;++k) {
        std::vector<Packet> selected;
        for(auto &row:variants) selected.push_back(std::move(row[k]));
        const auto file=join(selected,data.size());
        require(restore(file,20)==data);
        if(k==Full) require(file==archive);
        std::printf(" %s %zu crc=%08x\n",label[k],file.size(),crc32c(file));
    }
}
}
int main(int argc,char **argv) try {
    std::setvbuf(stdout,nullptr,_IONBF,0);
    Engine engine(20);
    std::printf("files %d\n",argc-1);
    for(int i=1;i<argc;++i) run(engine,argv[i]);
    std::puts("PASS");
} catch(const std::exception &e){std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
