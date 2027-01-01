#define wmain previous
#include "resident.cpp"
#include "encode.hpp"
#undef wmain
struct Extra{Borrow span;U gap;};
int wmain(int argc,wchar_t** argv)try{
    need(argc==2);
    std::vector<fs::path> paths;
    for(auto& e:fs::recursive_directory_iterator(argv[1]))if(e.is_regular_file())paths.push_back(e.path());
    std::sort(paths.begin(),paths.end());
    Vec x;x.reserve(610000000);
    for(auto& f:paths){
        auto n=fs::file_size(f),pos=x.size();
        x.resize(pos+n);
        need(bool(std::ifstream(f,std::ios::binary).read((char*)x.data()+pos,n)));
    }
    need(x.size()==610000000 && paths.size()==1000);
    auto dll=fs::absolute("FW3Ast.dll");
    RouteApi api(dll.c_str(),true,false),reader(dll.c_str(),false,false);
    Engine<RouteBase> enc(api),dec(reader);
    Scout scout;
    Vec packet(room+header),output(frame);
    unsigned slot=0;
    auto panel=fs::path(argv[1]).filename().string();
    for(size_t pos=0;pos<x.size();pos+=groupBytes){
        Batch batch;Counts stats;
        batch.plan(View(x).subspan(pos,std::min(groupBytes,x.size()-pos)),stats);
        auto jobs=std::span<Job>(batch.jobs);
        for(;!jobs.empty();jobs=jobs.subspan(std::min(jobs.size(),cohort))){
            auto group=jobs.first(std::min(jobs.size(),cohort));
            if(!scanGroup(group,Full4)){slot+=U(group.size());continue;}
            scout.scan<509,true,true,true,true,16,4096>(group,[](U){});
            for(U i=0;i<group.size();++i,++slot){
                auto& job=group[i];
                auto raw=job.raw;
                auto plan=probe(raw);
                auto original=job.borrow;
                if(!original.count || plan.inspect || plan.kind!=Duo)continue;
                std::vector<Extra> extra;
                for(U k=0;k<original.count;++k){
                    auto b=original.spans[k];
                    auto ref=group[i-b.back].raw;
                    for(int side:{0,1}){
                        U from=side?b.dst+b.length:(k?original.spans[k-1].dst+original.spans[k-1].length:0);
                        U to=side?(k+1<original.count?original.spans[k+1].dst:U(raw.size())):b.dst;
                        from=std::max(from,b.dst-std::min(b.src,b.dst));
                        to=std::min(to,U(ref.size())-b.src+b.dst);
                        U run=0;
                        for(U at=from;at<to;){
                            U j=b.src+at-b.dst;
                            if(at+8<=to){
                                auto diff=key(raw.data()+at)^key(ref.data()+j);
                                if(!diff){run+=8;at+=8;continue;}
                                if(!run && !std::has_single_bit(diff) && ((diff-0x0101010101010101ull)&~diff&0x8080808080808080ull)==0){at+=8;continue;}
                            }
                            if(raw[at]==ref[j]){++run;++at;continue;}
                            if(run>=4096)extra.push_back({{b.back,j-run,at-run,run},side?at-run-from:to-at});
                            run=0;++at;
                        }
                        if(run>=4096)extra.push_back({{b.back,b.src+to-b.dst-run,to-run,run},side?to-run-from:0});
                    }
                }
                auto encode=[&](const Links& links){
                    size_t size=enc.link(raw,packet,links);
                    auto wire=View(packet).first(size);
                    auto restored=Out(output).first(raw.size());
                    auto read=parseLinks(wire,raw.size());
                    dec.residual(wire,restored,read);
                    for(U t=0;t<read.count;++t){
                        auto q=read.spans[t];need(q.back<=i && q.src+q.length<=group[i-q.back].raw.size());
                        std::memcpy(restored.data()+q.dst,group[i-q.back].raw.data()+q.src,q.length);
                    }
                    need(hash(restored)==read.check && !std::memcmp(restored.data(),raw.data(),raw.size()));
                    return size;
                };
                auto baseline=encode(original);
                std::sort(extra.begin(),extra.end(),[](Extra a,Extra b){return a.span.length>b.span.length;});
                for(U range:{4096u,65536u,262144u,U(frame)}){
                    auto next=original;
                    for(auto [v,gap]:extra){
                        if(gap>range || next.count==Links::limit || next.length+v.length>raw.size()-131072)continue;
                        bool hit=false;
                        for(U t=0;t<next.count;++t){
                            auto q=next.spans[t];
                            if(q.dst<v.dst+v.length && v.dst<q.dst+q.length)hit=true;
                        }
                        if(hit)continue;
                        next.spans[next.count++]=v;
                        next.length+=v.length;
                    }
                    std::sort(next.spans.begin(),next.spans.begin()+next.count,[](Borrow a,Borrow b){return a.dst<b.dst;});
                    auto bytes=next.count==original.count?baseline:encode(next);
                    printf("%s,%u,%u,%u,%u,%u,%u,%zu,%zu\n",panel.c_str(),slot,range,original.count,original.length,next.count,next.length,baseline,bytes);
                }
            }
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
