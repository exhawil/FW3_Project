// Compare planning choices on the same in-memory bytes. No archive or filesystem timings.
#include "../../AST/Gen2/src/ast/core.hpp"
#include "similarity.hpp"
#include "content_order.hpp"
#include "body_plan.hpp"
#include <fstream>
#include <filesystem>
#include <numeric>
#include <atomic>
#include <future>
#include <random>
#ifdef AST_MATCH_LAB
#include "../ast-engine/finder.hpp"
#endif
#ifdef AST_ENGINE_DIAGNOSTICS
#include "worker_probe.hpp"
#endif
using Id=std::size_t;
using Order=std::vector<Id>;
using Inputs=std::vector<Vec>;
#ifdef AST_REPEAT_AUDIT
#include "repeat_audit.hpp"
#include "cross_audit.hpp"
#include "repeat_coverage.hpp"
#endif
namespace {
// Adversarial control. Every revision has an unrelated header and footer.
// Shift a common body by a few bytes, then interleave unrelated families.
Inputs revisions(Id families) {
    std::mt19937 rng(317);
    Inputs data(384,Vec(65536));
    for(Id i=0;i<96;++i) {
        Vec body(64000);
        for(auto& b:body)b=Byte(rng());
        for(Id j=0;j<4;++j) {
            auto& file=data[i+96*j];
            for(auto& b:file)b=Byte(rng());
            if(i<families)std::copy(body.begin(),body.end(),file.begin()+512+3*j);
        }
    }
    return data;
}
double ms(Clock::time_point start) {
    return std::chrono::duration<double,std::milli>(Clock::now()-start).count();
}
Order orderFor(const Inputs& input,int mode,const Order& disk) {
    auto ids=disk;
    if(mode>=10) {
        auto view=[&](Id i)->io::View{return input[disk[i]];};
        auto rank=mode==10?ast::contentOrder<256,8>(ids.size(),view):
                  mode==11?ast::contentOrder<>(ids.size(),view):
                  mode==12?ast::contentOrder<4096,8>(ids.size(),view):
                  mode==13?ast::contentOrder<1024,4>(ids.size(),view):
                           ast::contentOrder<1048576,8>(ids.size(),view);
        for(Id i=0;i<ids.size();++i)ids[i]=disk[rank[i]];
        return ids;
    }
    if(!mode)std::iota(ids.begin(),ids.end(),0);
    else if(mode==1)std::stable_sort(ids.begin(),ids.end(),[&](Id a,Id b){return input[a].size()>input[b].size();});
    else {
        std::vector<U> keys(input.size());
        for(auto id:ids) {
            io::View v=input[id];
            if(mode>=5) {
                Id len=Id(4)<<(mode-5);
                keys[id]=Engine::digest(v.first(std::min(len,v.size())));
            } else if(mode==2)keys[id]=ast::similarityKey(v);
            else {
                auto p=ast::analyze(v.first(std::min(v.size(),eng::limit)));
                keys[id]=(U(p.format)<<56)|(U(p.kind)<<48)|(U(p.filter)<<40);
                if(mode==4 && v.size()>=8)keys[id]|=Engine::digest(v.first(8))&0xffffffffffULL;
            }
        }
        std::stable_sort(ids.begin(),ids.end(),[&](Id a,Id b){
            return keys[a]!=keys[b]?keys[a]<keys[b]:input[a].size()>input[b].size();
        });
    }
    return ids;
}
struct Scratch {
    TreeEncoder enc;
    TreeDecoder dec;
    Vec buf=Vec(limits.packed);
};
using Pool=std::vector<std::unique_ptr<Scratch>>;
struct Capture {
    Order ids,ends;
    Inputs frames;
    std::vector<U> hashes;
    bool operator==(const Capture&) const =default;
};
void run(const Inputs& input,const Order& disk,int mode,bool adaptive,int trial,Pool& pool,Capture* capture=nullptr,
         [[maybe_unused]] bool auditFinder=false) {
    for(auto& worker:pool) {
        auto& s=worker->enc.enc.repeatSession;
        s.found=s.used=s.blocks=s.runs=0;
    }
    auto t=Clock::now();
    Order ids,ends;
    ast::BodyPlan plan;
    if(mode>=21) {
        // Each history policy is tested with the old layout and then
        // with two extra landmarks. Keep the codec fixed within a pair.
        const int stage=mode>=100?17:mode>=94?mode-77:mode>=90?(mode==91?16:15):mode>=66?12+(mode-66)%4:mode>=45?12:mode>=41?11:mode-20;
        plan=ast::planBodies(disk.size(),[&](Id i)->io::View{return input[disk[i]];},
                             limits.raw,limits.group,stage,
                             mode>=28?pool.size():1,eng::limit);
        ends=std::move(plan.ends);
        ids.reserve(plan.order.size());
        for(auto id:plan.order)ids.push_back(disk.at(id));
    } else ids=orderFor(input,mode,disk);
    if(adaptive && mode<21) {
        std::vector<U> sizes;
        auto first=std::stable_partition(ids.begin(),ids.end(),[&](Id i){
            return ast::independentRecord(input[i].size(),limits.raw);
        });
        Id large=first-ids.begin();
        for(Id i=1;i<=large;++i)ends.push_back(i);
        for(auto it=first;it!=ids.end();++it)sizes.push_back(input[*it].size());
        for(auto end:ast::historyEnds(sizes,limits.raw,limits.group))ends.push_back(large+end);
    }
    if(!adaptive) {
        Id used=0;
        for(Id i=0;i<ids.size();++i) {
            if(i && (i%limits.group==0 || used+input[ids[i]].size()>limits.raw)) {
                ends.push_back(i);
                used=0;
            }
            used+=input[ids[i]].size();
        }
        ends.push_back(ids.size());
    }
    Order offsets{0},jobs(ends.size());
    for(auto id:ids)offsets.push_back(offsets.back()+input[id].size());
    std::iota(jobs.begin(),jobs.end(),0);
    auto start=[&](Id j){return j?ends[j-1]:0;};
    auto length=[&](Id j){return offsets[ends[j]]-offsets[start(j)];};
    if(mode==47 && !plan.restoreCost.empty())
        std::stable_sort(jobs.begin(),jobs.end(),[&](Id a,Id b){return plan.restoreCost[a]>plan.restoreCost[b];});
    else std::stable_sort(jobs.begin(),jobs.end(),[&](Id a,Id b){return length(a)>length(b);});
    double planning=ms(t);
    auto check=ids;
    std::sort(check.begin(),check.end());
    require(check.size()==input.size() && !ends.empty() && ends.back()==ids.size());
    for(Id i=0;i<check.size();++i)require(check[i]==i);
    for(auto j:jobs)require(length(j)<=limits.raw && ends[j]>start(j) && ends[j]-start(j)<=limits.group);
    Vec window(offsets.back()),restored(offsets.back());
    std::vector<Vec> frames(ids.size());
    std::vector<U> hashes(ids.size());
    auto phase=[&](bool pack) {
        std::atomic<Id> next{};
        std::vector<std::future<void>> tasks;
#ifdef AST_ENGINE_DIAGNOSTICS
        std::vector<astprobe::Data> metrics(pool.size());
        auto origin=astprobe::now();
#endif
        auto begin=Clock::now();
        for(auto& worker:pool)tasks.push_back(std::async(std::launch::async,[&,w=worker.get(),slot=&worker-pool.data()] {
#ifdef AST_ENGINE_DIAGNOSTICS
            astprobe::Worker watch(origin,metrics[slot]);
#endif
#ifdef AST_MATCH_LAB
            if(pack && auditFinder)finder::beginAudit();
#endif
            for(Id k;(k=next.fetch_add(1))<jobs.size();) {
                Id j=jobs[k],base=offsets[start(j)];
#ifdef AST_ENGINE_DIAGNOSTICS
                astprobe::Job job(j,length(j),origin);
#endif
                for(Id i=start(j);i<ends[j];++i) {
                    Id used=offsets[i]-base,stop=offsets[i+1]-base;
                    if(pack) {
                        const auto& src=input[ids[i]];
#ifdef AST_ENGINE_DIAGNOSTICS
                        auto copy=astprobe::now();
#endif
                        std::copy(src.begin(),src.end(),window.begin()+offsets[i]);
#ifdef AST_ENGINE_DIAGNOSTICS
                        astprobe::add(astprobe::inputCopy,copy,src.size());
#endif
                        auto view=io::View(window).subspan(base,stop);
                        auto first=plan.first.empty()?nullptr:&plan.first[plan.order[i]];
                        auto [size,hash]=mode==34?w->enc.operator()<64,true>(view,used,w->buf,first):
                            mode==41?w->enc.operator()<0,true,1>(view,used,w->buf,first):
                            mode==42?w->enc.operator()<0,true,2>(view,used,w->buf,first):
                            mode==43?w->enc.operator()<256,true,3>(view,used,w->buf,first):
                            (mode==44 || mode==45)?w->enc.operator()<256,true,4>(view,used,w->buf,first):
                            (mode==92 || mode>=94)?w->enc.operator()<256,true,14>(view,used,w->buf,first):
                            (mode==90 || mode==91)?w->enc.operator()<256,true,15>(view,used,w->buf,first):
                            mode>=86?w->enc.operator()<256,true,16>(view,used,w->buf,first):
                            mode>=82?w->enc.operator()<256,true,15>(view,used,w->buf,first):
                            mode>=78?w->enc.operator()<256,true,14>(view,used,w->buf,first):
                            mode>=74?w->enc.operator()<256,true,13>(view,used,w->buf,first):
                            mode>=70?w->enc.operator()<256,true,12>(view,used,w->buf,first):
                            mode>=66?w->enc.operator()<256,true,11>(view,used,w->buf,first):
                            mode==46?w->enc.operator()<256,true,6>(view,used,w->buf,first):
                            mode==47?w->enc.operator()<512,true,6>(view,used,w->buf,first):
                            mode==48?w->enc.operator()<256,true,7>(view,used,w->buf,first):
                            mode==49?w->enc.operator()<256,true,8>(view,used,w->buf,first):
                            mode==35?w->enc.operator()<0,true>(view,used,w->buf,first):
                            mode==37?w->enc.operator()<256,true>(view,used,w->buf,first):
                            w->enc(view,used,w->buf,first);
                        hashes[i]=hash;
#ifdef AST_ENGINE_DIAGNOSTICS
                        copy=astprobe::now();
#endif
                        frames[i].assign(w->buf.begin(),w->buf.begin()+size);
#ifdef AST_ENGINE_DIAGNOSTICS
                        astprobe::add(astprobe::outputCopy,copy,size);
#endif
                    } else w->dec(io::Data(restored).subspan(base,stop),used,frames[i],hashes[i]);
                }
            }
#ifdef AST_MATCH_LAB
            if(pack && auditFinder)finder::endAudit();
#endif
        }));
        for(auto& task:tasks)task.get();
        auto elapsed=ms(begin);
#ifdef AST_ENGINE_DIAGNOSTICS
        astprobe::dump(trial,pack,metrics);
#endif
        return elapsed;
    };
    double encode=phase(true);
    auto sortStart=Clock::now();
    if(!plan.restoreCost.empty()) {
        std::stable_sort(jobs.begin(),jobs.end(),[&](auto a,auto b){
            return plan.restoreCost[a]>plan.restoreCost[b];
        });
    }
    auto sortTime=ms(sortStart);
    double decode=phase(false);
    decode+=sortTime;
    require(window==restored);
    Id out=0,refs=0;
    for(auto& frame:frames) {
        out+=frame.size();
        if(frame.front()==128 || frame.front()==129)++refs;
    }
    Id found=0,used=0,blocks=0,runs=0;
    for(auto& w:pool) {
        const auto& stats=w->enc.enc.repeatSession;
        found+=stats.found;used+=stats.used;
        blocks+=stats.blocks;runs+=stats.runs;
    }
    std::printf("%d,%d,%d,%zu,%zu,%zu,%.3f,%.3f,%.3f,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu\n",trial,mode,int(adaptive),jobs.size(),refs,out,planning,encode,decode,pool.size(),plan.probes,plan.links,plan.skipped,plan.detailed,plan.screened,found,used,blocks,runs);
    std::fflush(stdout);
    if(!trial && !plan.first.empty() && mode<=30) {
        Id reused=0,seeds=0;
        for(Id i=0;i<frames.size();++i)if(frames[i][0]<129) {
            ++reused;
            seeds+=plan.first[plan.order[i]].recipe==ast::Recipe::match;
        }
        std::fprintf(stderr,"cached=%zu match_seeds=%zu decision_bytes=%zu\n",
                     reused,seeds,plan.first.size()*sizeof(ast::PreparedBlock));
    }
    if(capture)*capture={std::move(ids),std::move(ends),std::move(frames),std::move(hashes)};
}
}
#ifndef AST_REPEAT_AUDIT
#include "gain_audit.hpp"
#include "engine_controls.hpp"
#endif
int main(int argc,char** argv) try {
#ifdef AST_ENGINE_DIAGNOSTICS
    astprobe::header();
#endif
    if(argc<3 || argc>6)return 2;
    Pool pool;
    auto workers=argc>=4?std::stoul(argv[3]):1;
    require(workers && workers<=64);
    while(pool.size()<workers)pool.push_back(std::make_unique<Scratch>());
    Inputs input;
    std::string_view source=argv[1];
    Id families=source=="--revisions"?96:source=="--unrelated"?0:source=="--mixed"?24:97;
    // Load logical files into memory before any benchmark clock starts.
    // The matcher takes bounded records, including each large file's tail.
    if(source=="--memory-set") {
        const std::filesystem::path root(argv[2]);
        std::vector<std::filesystem::path> paths;
        for(const auto& e:std::filesystem::directory_iterator(root))
            if(e.is_regular_file() && e.path().extension()==".bin")paths.push_back(e.path());
        require(!paths.empty() && paths.size()<=1500);
        std::sort(paths.begin(),paths.end());
        for(const auto& path:paths) {
            auto remaining=std::filesystem::file_size(path);
            require(remaining>0);
            std::ifstream file(path,std::ios::binary);
            while(remaining) {
                const auto n=std::min<std::uintmax_t>(remaining,limits.raw);
                input.emplace_back(Id(n));
                require(bool(file.read(reinterpret_cast<char*>(input.back().data()),std::streamsize(n))));
                remaining-=n;
            }
            require(file.peek()==EOF && !file.bad());
        }
#ifdef AST_MATCH_LAB
    } else if(source=="--repeat-mix") {
        // Independent mixed records. Vary the local copy length and the
        // distance to an older dictionary entry, leaving unique tails.
        std::mt19937 rng(96271);
        input.resize(128);
        for(Id i=0;i<input.size();++i) {
            auto mixed=[&] {return rng()%3 ? Byte(32+rng()%95) : Byte(rng());};
            Vec words(512*384);
            for(auto& b:words)b=mixed();
            auto& data=input[i];
            data.resize(eng::limit);
            for(Id at=0;at<data.size();at+=512) {
                const Id length=128+64*(i%5)+rng()%96;
                if(at && rng()%4<i%4)
                    std::copy_n(data.data()+at-512,length,data.data()+at);
                else
                    std::copy_n(words.data()+512*(rng()%384),length,data.data()+at);
                for(Id j=length;j<512;++j)data[at+j]=mixed();
            }
        }
    } else if(source=="--store-tail") {
        std::mt19937 rng(231953);
        for(unsigned i=0;i<448;++i) {
            // Vary both the final chunk size and the start alignment of
            // subsequent records. Keep the frame and grouping rules intact.
            Vec data(768*1024+rng()%(256*1024+1));
            for(auto& b:data)b=Byte(rng());
            input.push_back(std::move(data));
        }
    } else if(source=="--store-mix") {
        std::mt19937 rng(42371);
        input.resize(384);
        for(auto& v:input) {
            v.resize(1024*1024);
            for(auto& b:v)b=Byte(rng());
        }
    } else if(source=="--symbol-mix" || source=="--symbol-wide" || source=="--store-blend") {
        // A separate holdout. Combine variable-size records, mostly unique
        // short fields, repeated strings and high-entropy tails. No disk data.
        const bool blend=source=="--store-blend";
        const bool wide=source=="--symbol-wide" || blend;
        std::mt19937 rng(blend?531143:wide?491527:829031);
        for(Id i=0;i<(wide?960u:256u);++i) {
            Vec data(512*1024);
            if(blend && ((i/4)%2)) {
                for(auto& b:data)b=Byte(rng());
                input.push_back(std::move(data));
                continue;
            }
            Vec words(256*64);
            for(auto& b:words)b=i%2?Byte(rng()):Byte('a'+rng()%26);
            Id pos=0;
            while(pos<data.size()) {
                const auto key=rng()%256;
                const Id length=4+key%(i%4<2?60:16);
                const Id unique=i%4==3?rng()%47:rng()%9;
                for(Id j=0;j<length && pos<data.size();++j)data[pos++]=words[64*key+j];
                for(Id j=0;j<unique && pos<data.size();++j)data[pos++]=Byte(rng());
            }
            input.push_back(std::move(data));
        }
#endif
    } else if(source=="--periodic") {
        std::mt19937 rng(314159);
        for(Id i=0;i<128;++i) {
            Vec data(262144);
            Id period=192+rng()%764;
            for(Id j=0;j<data.size();++j)data[j]=j<period?Byte(rng()):data[j-period];
            input.push_back(std::move(data));
        }
    } else if(source=="--tiny") {
        std::mt19937 rng(429);
        for(Id i=0;i<12000;++i) {
            Vec data(17+rng()%111);
            for(Id j=0;j<data.size();++j)data[j]=j<13?Byte(rng()):data[j-13];
            input.push_back(std::move(data));
        }
    } else if(families<=96)input=revisions(families);
    else {
        std::ifstream f(argv[1],std::ios::binary);
        while(f.peek()!=EOF) {
            std::uint32_t size=0;
            require(bool(f.read(reinterpret_cast<char*>(&size),4)) && size && size<=limits.raw);
            input.emplace_back(size);
            require(bool(f.read(reinterpret_cast<char*>(input.back().data()),size)));
        }
        require(f.eof() && !f.bad());
    }
    Order disk;
    if(source=="--memory-set" || std::string_view(argv[2])=="-") {
        disk.resize(input.size());
        std::iota(disk.begin(),disk.end(),0);
    } else for(auto& e:io::enumerateTree(argv[2]))if(!e.directory) {
        auto id=std::stoul(e.relative.filename().string());
        require(input.at(id).size()==e.size);
        disk.push_back(id);
    }
    require(disk.size()==input.size() && !input.empty());
    auto check=disk;
    std::sort(check.begin(),check.end());
    for(Id i=0;i<check.size();++i)require(check[i]==i);
#ifdef AST_REPEAT_AUDIT
    if(argc==5 && std::string_view(argv[4])=="cross")cross_audit::scan(input,disk,unsigned(workers));
    else if(argc==5 && std::string_view(argv[4])=="edges")cross_audit::scan(input,disk,unsigned(workers),false,true);
    else if(argc==5 && std::string_view(argv[4])=="history")cross_audit::scan(input,disk,unsigned(workers),true);
    else if(argc==5 && std::string_view(argv[4])=="coverage")coverage::scan(input,disk,unsigned(workers));
    else audit::runAudit(input,disk,unsigned(workers));
    return 0;
#endif
#ifndef AST_REPEAT_AUDIT
    if(argc==5 && std::string_view(argv[4])=="layout") {
        controls::layout(input,disk);
        return 0;
    }
    if(argc==5 && std::string_view(argv[4])=="memory") {
        controls::memory(input);
        return 0;
    }
    if(argc==5 && std::string_view(argv[4])=="gain") {
        gain_audit::scan(input,disk,pool);
        return 0;
    }
#endif
    std::puts("trial,order,adaptive,groups,reference_files,payload,plan_ms,encode_ms,decode_ms,workers,probes,links,skipped,detailed,screened,found,used,blocks,runs");
#if !defined(AST_MATCH_LAB) && !defined(AST_REPEAT_AUDIT)
    // Size-ordered memory records, using the CLI's unprepared TreeEncoder.
    // Timing excludes I/O, directory metadata and disk stripe deduplication.
    if(argc==5 && source=="--memory-set" && std::string_view(argv[4])=="records") {
        run(input,disk,1,true,0,pool);
        return 0;
    }
#endif
    int trials=argc==6?std::stoi(argv[5]):6;
    int last=argc>=5?std::stoi(argv[4]):0;
#ifdef AST_MATCH_LAB
    if(last==1006 || last==1007) {
        require(source=="--repeat-mix" && trials>0);
        constexpr unsigned paths[]={finder::largeRestore,finder::repeatTiered,
                                    finder::localHalf,finder::localQuarter};
        constexpr unsigned widths[]={finder::localQuarter,finder::local15,
                                     finder::local16,finder::local17};
        const auto& modes=last==1006 ? paths : widths;
        for(int trial=0;trial<=trials;++trial)for(unsigned j=0;j<std::size(modes);++j) {
            const auto v=modes[(trial+j)%std::size(modes)];
            finder::select(v);
            run(input,disk,100+v,true,trial,pool);
        }
        return 0;
    }
    if(last==1003 || last==1005) {
        require(source==(last==1003?"--store-mix":"--store-tail") && trials>0);
        constexpr unsigned tiles[]={finder::extraBits,finder::tile16,finder::tile64,finder::tile256};
        constexpr unsigned tails[]={finder::extraBits,finder::largeRestore};
        const std::span<const unsigned> modes=last==1003 ? std::span<const unsigned>(tiles) : std::span<const unsigned>(tails);
        for(int trial=0;trial<=trials;++trial)for(unsigned j=0;j<std::size(modes);++j) {
            const auto v=modes[(trial+j)%std::size(modes)];
            finder::select(v);
            run(input,disk,100+v,true,trial,pool);
        }
        return 0;
    }
    if(last==59 || last==1001 || last==1002 || last==1004) {
        require((last==1004 ? source=="--store-blend" :
               (source=="--symbol-mix" || source=="--symbol-wide")) && trials>0);
        constexpr unsigned writers[]={finder::packedSeq,finder::extraBits,finder::boundedNative};
        constexpr unsigned paths[]={finder::extraBits,finder::compactEight,finder::fastEight};
        constexpr unsigned feedback[]={finder::extraBits,finder::denseStride,finder::onceTight};
        constexpr unsigned copying[]={finder::extraBits,finder::tile64,finder::restore64};
        const auto& modes=last==59?writers:last==1001?paths:last==1004?copying:feedback;
        Capture expected;
        for(int trial=0;trial<=trials;++trial)for(unsigned j=0;j<std::size(modes);++j) {
            const auto v=modes[(trial+j)%std::size(modes)];
            finder::select(v);
            Capture current;
            run(input,disk,100+v,true,trial,pool,trial?nullptr:&current);
            if(!trial) {
                if(j==0)expected=std::move(current);
                else if(last==59 || last==1004)require(current==expected);
                else require(current.ids==expected.ids && current.ends==expected.ends && current.hashes==expected.hashes);
                if(j+1==std::size(modes))expected={};
            }
        }
        return 0;
    }
    // Variable-output matchers are checked by full restoration, not
    // compressed-frame equality. Keep their modes contiguous from 72.
    if(last>=72 && unsigned(last-72)<finder::variants-finder::earlySkip) {
        require(trials==1);
        const auto v=finder::earlySkip+unsigned(last-72);
        finder::select(v);
        run(input,disk,100+v,true,0,pool);
        return 0;
    }
    // One timed memory round trip per process, no warmup or other modes.
    // Each group has individual timing slots followed by a comparison slot.
    constexpr unsigned groups[][3]={
        {finder::shortCopy,finder::packedSeq,finder::packedShort},
        {finder::symbolLookup,finder::countTwo,finder::countFour},
        {finder::nativeCount,finder::smallTable,finder::pairCount},
        {finder::extraBits,finder::splitBits,finder::pairedBits},
        {finder::boundedBits,finder::boundedPair,finder::boundedNative},
        {finder::sharedWord,finder::sharedCheck,finder::sharedIndex},
        {finder::reverseWord,finder::reverseGuard,finder::reverseClamp},
        {finder::validBranch,finder::validPair,finder::localFallback},
    };
    // 59 is reserved for the independent mixed-input comparison.
    const auto offset=last>=60?last-40:last>=39?last-39:-1;
    const bool grouped=offset>=0 && unsigned(offset)<4*std::size(groups);
    const auto group=grouped?offset/4:0, slot=grouped?offset%4:0;
    if((last>=32 && last<=37) || (grouped && slot<3)) {
        require(trials==1);
        constexpr unsigned single[]={finder::pricedFast,finder::skipProbe,finder::lookahead,
                                     finder::parallelPair,finder::pipelinedPair,finder::delayedProbe};
        const auto v=grouped?groups[group][slot]:single[last-32];
        finder::select(v);
        run(input,disk,100+v,true,0,pool);
        return 0;
    }
    if(last==29 || last==38 || grouped) {
        auto compare=[&](unsigned a,unsigned b) {
            Capture left,right;
            finder::select(a);
            run(input,disk,100+a,true,0,pool,&left);
            finder::select(b);
            run(input,disk,100+b,true,0,pool,&right);
            require(left==right);
        };
        if(grouped) {
            const auto ref=group>=5?finder::extraBits:group?finder::packedSeq:finder::skipProbe;
            for(auto v:groups[group])compare(ref,v);
            return 0;
        }
        if(last==38) {
            for(auto v:{finder::lookahead,finder::parallelPair,finder::pipelinedPair,finder::delayedProbe})
                compare(finder::skipProbe,v);
            return 0;
        }
        compare(finder::pricedFast,finder::parallelProbe);
        compare(finder::parallelProbe,finder::vectorProbe);
        compare(finder::adaptiveProbe,finder::adaptiveVector);
        return 0;
    }
    if(last>=23 && last<=31 && trials>0) {
        bool audit=last==24 || last==26 || last==28 || last==31;
        if(audit) {
            require(workers==1);
            std::fputs("variant,dual,min_match,calls,bytes,sequences,matched,short_matches,repcodes,ns,ll_bits,ml_bits,of_bits,literal_bits,extra_bits\n",stderr);
        }
        constexpr unsigned costModes[]={finder::reference,finder::compact,finder::priced,
                                        finder::pricedFast,finder::pricedDense};
        constexpr unsigned dualModes[]={finder::pricedFast,finder::parallelProbe,finder::adaptiveProbe,
                                        finder::vectorProbe,finder::adaptiveVector};
        constexpr unsigned speedModes[]={finder::reference,finder::pricedFast,finder::splitIndex,
                                         finder::sprint,finder::skipProbe,finder::sparseProbe};
        unsigned count=last>=30?std::size(speedModes):last>=27?std::size(dualModes):
                       last>=25?std::size(costModes):unsigned(finder::priced);
        for(int trial=0;trial<trials;++trial)for(unsigned k=0;k<count;++k) {
            unsigned v=(k+trial)%count;
            if(last>=30)v=speedModes[v];
            else if(last>=27)v=dualModes[v];
            else if(last>=25)v=costModes[v];
            finder::select(v);
            run(input,disk,100+v,true,trial,pool,nullptr,audit);
        }
        return 0;
    }
#endif
    require(last>=0 && last<=22 && trials>0);
    for(int trial=0;trial<trials;++trial) {
        if(last==22)run(input,disk,94,true,trial,pool);
        else if(last==21) {
            constexpr int modes[]={92,94,95,96};
            for(int k=0;k<4;++k)run(input,disk,modes[(k+trial)%4],true,trial,pool);
        } else if(last==20) {
            constexpr int modes[]={82,84,90,91,78,92,86,93};
            for(int k=0;k<8;++k)run(input,disk,modes[(k+trial)%8],true,trial,pool);
        } else if(last>=17) {
            const int first=66+8*(last-17);
            const int modes[]={31,46,first,first+2,first+4,first+6};
            for(int k=0;k<6;++k)run(input,disk,modes[(k+trial)%6],true,trial,pool);
        } else if(last==16) {
            for(int k=0;k<2;++k)run(input,disk,(k+trial)%2?49:31,true,trial,pool);
        } else if(last==15) {
            for(int k=0;k<2;++k)run(input,disk,(k+trial)%2?48:31,true,trial,pool);
        } else if(last==14) {
            constexpr int modes[]={31,46,47};
            for(int k=0;k<3;++k)run(input,disk,modes[(k+trial)%3],true,trial,pool);
        } else if(last==13) {
            constexpr int modes[]={31,41,42,43,44,45,46};
            for(int k=0;k<std::size(modes);++k)run(input,disk,modes[(k+trial)%std::size(modes)],true,trial,pool);
        } else if(last==12) {
            constexpr int modes[]={31,34,35,37};
            for(int k=0;k<4;++k)run(input,disk,modes[(k+trial)%4],true,trial,pool);
        } else if(last==11) {
            for(int k=0;k<2;++k)run(input,disk,30+(k+trial)%2,true,trial,pool);
        } else if(last==10) {
            Capture a,b;
            run(input,disk,29+trial%2,true,trial,pool,&a);
            run(input,disk,30-trial%2,true,trial,pool,&b);
            require(a==b);
        } else if(last==9) {
            constexpr int modes[]={11,28,29};
            for(int k=0;k<3;++k)run(input,disk,modes[(k+trial)%3],true,trial,pool);
        } else if(last==8) {
            constexpr int modes[]={11,27,28};
            for(int k=0;k<3;++k)run(input,disk,modes[(k+trial)%3],true,trial,pool);
        } else if(last) {
            for(int k=0;k<=last;++k) {
                int v=(k+trial)%(last+1);
                run(input,disk,v?20+v:11,true,trial,pool);
            }
        } else if(argc==4) {
            for(int k=0;k<2;++k)run(input,disk,(k^trial)&1?11:1,true,trial,pool);
        } else for(int k=0;k<17;++k) {
            int v=trial%2?16-k:k;
            run(input,disk,v<4?v/2:v-2,v%2 || v>=4,trial,pool);
        }
    }
    if(last==9 && families<=96) {
        std::vector<ast::body::Screen> samples(disk.size());
        for(Id i=0;i<disk.size();++i)samples[i].collect(input[disk[i]],limits.raw);
        auto selected=ast::body::candidates(samples);
        Id missed=0,extra=0;
        for(Id i=0;i<disk.size();++i) {
            bool shared=disk[i]%96<families;
            missed+=shared && !selected[i];
            extra+=!shared && selected[i];
        }
        std::fprintf(stderr,"shared=%zu missed=%zu extra=%zu\n",families*4,missed,extra);
    }
    return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"%s\n",e.what());return 1;}
