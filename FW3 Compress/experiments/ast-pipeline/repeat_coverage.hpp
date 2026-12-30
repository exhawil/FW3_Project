#pragma once
// Offline only. Match target coordinates, not necessarily the same source.
// Filtered baseline bytes have no common coordinate system with raw matches.
namespace coverage {
using Masks=std::vector<Vec>;
struct Counts { Id m32{},m64{},old{},hits32{},hits64{},lost{},sent{}; };
template<unsigned level,unsigned stride=(level>=3?256:0)>
void measure(const Inputs& input,const Order& disk,unsigned workers,Masks& masks,unsigned stage) {
    auto plan=ast::planBodies(disk.size(),[&](Id i)->io::View{return input[disk[i]];},
                               limits.raw,limits.group,stage,workers,eng::limit);
    std::vector<Counts> counts(workers);
    std::atomic<Id> next{};
    std::vector<std::future<void>> tasks;
    for(unsigned w=0;w<workers;++w)tasks.push_back(std::async(std::launch::async,[&,w] {
        auto& c=counts[w];
        Vec window(limits.raw),tmp(eng::limit),commands(eng::limit),flags(eng::limit);
        auto refs=std::make_unique<ast::References>();
        ast::RepeatSession session;
        for(Id g;(g=next.fetch_add(1))<plan.ends.size();) {
            refs->reset();
            Id pos=0;
            for(Id j=g?plan.ends[g-1]:0;j<plan.ends[g];++j) {
                auto id=disk[plan.order[j]];
                const io::View src=input[id];
                auto& mask=masks[id];
                if constexpr(!level)mask.resize(src.size());
                std::copy(src.begin(),src.end(),window.begin()+pos);
                auto record=ast::recordPlan(io::View(window).first(pos),src);
                auto hint=ast::Format::unknown;
                for(Id at=0;at<src.size();at+=eng::limit) {
                    auto raw=io::View(src).subspan(at,std::min(eng::limit,src.size()-at));
                    auto n=raw.size();
                    std::fill_n(flags.begin(),n,record.kind==ast::RecordKind::previous?4:0);
                    if(record.kind==ast::RecordKind::normal && n>=32) {
                        auto p=ast::analyze(raw,hint);
                        if(!at)hint=p.format;
                        if(p.filter!=ast::Filter::none && (!level || !ast::RepeatSession::probeRaw<level>(p.filter)))continue;
                        auto recipe=p.recipe();
                        ast::References::Match m{n,0};
                        session.plan.reset();
                        if(n>=160)m=refs->split<stride,level>(
                            io::View(window).first(pos+at),raw,tmp,commands,session.plan);
                        if(p.filter!=ast::Filter::none && (!m.metadata || m.literals*4>n*3))continue;
                        auto runs=session.select<level>(m.literals,recipe);
                        auto block=m.metadata?io::View(tmp).first(m.literals):raw;
                        auto get=[&](Id i){return Id(commands[i])+(Id(commands[i+1])<<8)+(Id(commands[i+2])<<16);};
                        Id cursor=0;
                        for(Id i=0;i<m.metadata;i+=ast::References::entry) {
                            cursor+=get(i);
                            auto len=get(i+6);
                            require(cursor+len<=n);
                            std::fill_n(flags.begin()+cursor,len,4);
                            cursor+=len;
                        }
                        std::vector<audit::Hit> matches;
                        if constexpr(!level)matches=audit::longest(block);
                        Id k=0,r=0,end32=0,end64=0;
                        for(Id i=0;i<n;++i) {
                            if(flags[i])continue;
                            if constexpr(!level) {
                                auto len=Id(matches[k].len);
                                if(len>=32)end32=std::max(end32,k+len);
                                if(len>=64)end64=std::max(end64,k+len);
                                flags[i]=(end32>k?1:0)+(end64>k?2:0);
                            }
                            while(r<runs.size() && runs[r].destination+runs[r].length<=k)++r;
                            if(r<runs.size() && runs[r].destination<=k)flags[i]=4;
                            ++k;
                        }
                        require(k==block.size());
                    }
                    if constexpr(!level)std::copy_n(flags.begin(),n,mask.begin()+at);
                    else for(Id i=0;i<n;++i)if(flags[i])mask[at+i]|=8;
                }
                for(auto& b:mask) {
                    c.m32+=b&1; c.m64+=(b>>1)&1; c.old+=(b>>2)&1;
                    c.hits32+=(b&9)==9; c.hits64+=(b&10)==10;
                    if constexpr(level)c.lost+=(b&12)==4;
                    b&=7;
                }
                pos+=src.size();
            }
        }
        c.sent=session.used;
    }));
    for(auto& t:tasks)t.get();
    Counts sum;
    for(auto c:counts) {
        sum.m32+=c.m32;sum.m64+=c.m64;sum.old+=c.old;sum.hits32+=c.hits32;
        sum.hits64+=c.hits64;sum.lost+=c.lost;sum.sent+=c.sent;
    }
    std::printf("%u,%zu,%zu,%zu,%zu,%zu,%zu,%zu\n",stride==512?7:level==4 && stage==12?5:level,
        sum.m32,sum.m64,sum.old,sum.hits32,sum.hits64,sum.lost,sum.sent);
}
void scan(const Inputs& in,const Order& disk,unsigned workers) {
    Masks masks(in.size());
    std::puts("step,m32,m64,previous,hits32,hits64,lost,sent");
    measure<0>(in,disk,workers,masks,11);
    measure<1>(in,disk,workers,masks,11);
    measure<2>(in,disk,workers,masks,11);
    measure<3>(in,disk,workers,masks,11);
    measure<4>(in,disk,workers,masks,11);
    measure<4>(in,disk,workers,masks,12);
    measure<6>(in,disk,workers,masks,12);
    measure<6,512>(in,disk,workers,masks,12);
    measure<8>(in,disk,workers,masks,12);
}
}
