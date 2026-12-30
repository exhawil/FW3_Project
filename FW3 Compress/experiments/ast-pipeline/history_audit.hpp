#pragma once
// Offline replay only. Count only copy bytes sourced in an earlier file,
// never local matches, engine guesses or same-file copies across blocks.
namespace history_audit {
template<unsigned level>
void replay(const Inputs& input,const Order& disk,unsigned workers,const Inputs& missing,
            unsigned stage,unsigned mode) {
    auto plan=ast::planBodies(disk.size(),[&](Id i)->io::View{return input[disk[i]];},
                              limits.raw,limits.group,stage,workers,eng::limit);
    auto refs=std::make_unique<ast::References>();
    ast::RepeatSession session;
    Vec window(limits.raw),tmp(eng::limit),cmd(eng::limit);
    auto get=[&](Id i)->Id{return Id(cmd[i])|(Id(cmd[i+1])<<8)|(Id(cmd[i+2])<<16);};
    Id shared=0,within=0,outside=0,files=0,records=0;
    for(Id g=0;g<plan.ends.size();++g) {
        refs->reset();
        Id pos=0;
        for(Id j=g?plan.ends[g-1]:0;j<plan.ends[g];++j) {
            auto id=disk[plan.order[j]];
            const io::View src=input[id];
            auto before=shared;
            auto add=[&](Id at,Id len) {
                require(at+len<=src.size());
                shared+=len;
                for(auto f:io::View(missing[id]).subspan(at,len)) {
                    within+=f==1;
                    outside+=f==2;
                }
            };
            std::copy(src.begin(),src.end(),window.begin()+pos);
            auto record=ast::recordPlan(io::View(window).first(pos),src);
            if(record.kind==ast::RecordKind::previous) {
                ++records;
                add(0,src.size());
            } else if(record.kind==ast::RecordKind::normal) {
                auto hint=ast::Format::unknown;
                for(Id at=0;at<src.size();at+=eng::limit) {
                    auto block=src.subspan(at,std::min(eng::limit,src.size()-at));
                    auto p=ast::analyze(block,hint);
                    if(!at)hint=p.format;
                    if(block.size()<160 || (!level && p.filter!=ast::Filter::none))continue;
                    auto m=refs->split<(level?256:0),level>(io::View(window).first(pos+at),
                                                           block,tmp,cmd,session.plan);
                    if(p.filter!=ast::Filter::none && (!m.metadata || m.literals*4>block.size()*3))continue;
                    auto recipe=p.recipe();
                    session.select<level>(m.literals,recipe);
                    Id cursor=at;
                    for(Id i=0;i<m.metadata;i+=ast::References::entry) {
                        cursor+=get(i);
                        auto source=get(i+3),len=get(i+6);
                        if(source<pos) {
                            auto count=std::min(len,pos-source);
                            require(cursor+count<=src.size() &&
                                !std::memcmp(window.data()+source,src.data()+cursor,count));
                            add(cursor,count);
                        }
                        cursor+=len;
                    }
                }
            }
            files+=shared!=before;
            pos+=src.size();
        }
    }
    std::printf("%u,%zu,%zu,%zu,%zu,%zu,%zu\n",mode,files,records,shared,within,outside,Id(session.used));
}
inline void compare(const Inputs& input,const Order& disk,unsigned workers,const Inputs& missing) {
    std::puts("order,files,whole_records,shared,within_recovered,outside_recovered,sent");
    replay<0>(input,disk,workers,missing,11,31);
    replay<6>(input,disk,workers,missing,12,46);
    replay<11>(input,disk,workers,missing,12,66);
    replay<11>(input,disk,workers,missing,14,68);
    replay<12>(input,disk,workers,missing,12,70);
    replay<12>(input,disk,workers,missing,14,72);
    replay<13>(input,disk,workers,missing,12,74);
    replay<13>(input,disk,workers,missing,14,76);
    replay<14>(input,disk,workers,missing,12,78);
    replay<14>(input,disk,workers,missing,14,80);
    replay<15>(input,disk,workers,missing,12,82);
    replay<15>(input,disk,workers,missing,14,84);
    replay<16>(input,disk,workers,missing,12,86);
    replay<16>(input,disk,workers,missing,14,88);
    replay<15>(input,disk,workers,missing,15,90);
    replay<15>(input,disk,workers,missing,16,91);
    replay<14>(input,disk,workers,missing,15,92);
    replay<16>(input,disk,workers,missing,15,93);
}
}
