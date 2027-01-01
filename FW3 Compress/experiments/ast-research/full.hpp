// Same batch and resident memory layout for all codecs. Keep the worker
// pool alive across trials and time both barriers with each operation.
#include <thread>
#include <barrier>
#include <atomic>
#include <numeric>
#include "batch-plan.hpp"
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#endif
static int inventory(const fs::path& root){
    Codec codec;
    std::vector<Byte> data(610000000),packed(limit+limit/8),out(limit);
    puts("set,block,raw,mode,packed,records,first_gap,literal_bytes,max_gap");
    for(auto name:{"03-hard","04-random"}){
        size_t next=0;
        for(unsigned j=0;j<1000;++j){
            char file[32];std::snprintf(file,sizeof(file),"%04u.bin",j);
            std::ifstream f(root/name/file,std::ios::binary|std::ios::ate);
            expect(bool(f));auto n=size_t(f.tellg());expect(n<=data.size()-next);
            f.seekg(0);expect(bool(f.read((char*)data.data()+next,n)));next+=n;
        }
        expect(next==data.size());
        for(size_t i=0;i<data.size();i+=limit){
            auto s=Input(data).subspan(i,std::min(data.size()-i,limit));
            auto n=codec.pack(195,s,packed);
            codec.unpack(Input(packed).first(n),Output(out).first(s.size()));
            expect(!std::memcmp(s.data(),out.data(),s.size()));
            size_t count=0,first=0,total=0,largest=0;
            if(packed[9]==139){
                size_t at=13;
                count=islands::get(packed.data()+10);
                for(size_t k=0;k<count;++k){
                    expect(at+9<=n);
                    size_t gap=islands::get(packed.data()+at);
                    if(!k)first=gap;
                    largest=std::max(largest,gap);
                    total+=gap;at+=9+gap;
                }
                expect(at<=n);
                total+=n-at;
                largest=std::max(largest,n-at);
                if(!count)first=n-at;
            }
            printf("%s,%zu,%zu,%u,%zu,%zu,%zu,%zu,%zu\n",name,i/limit,s.size(),unsigned(packed[9]),n,count,first,total,largest);
        }
    }
    return 0;
}
static int fullBenchmark(const fs::path& root,unsigned workers,std::string_view test,unsigned single=0){
    bool phase=false;
#ifdef LAB_PHASE
    phase=test=="--phase";
    std::array<Times,20> totals{};
#endif
    const bool stores=test=="--stores";
    const bool streams=test=="--streams";
    const bool tags=test=="--tags";
    const bool shortKeys=test=="--short-full";
    const bool planned=test=="--planned";
    const bool writeTest=test=="--history-full";
    const bool stripeTest=test=="--stripes-full";
    const bool finalTiles=test=="--tiles-compare";
    if(finalTiles)expect(Codec::last>=490);
    const bool scanTest=test=="--scan-full";
    if(scanTest)expect(Codec::last>=534);
    const bool densityTest=test=="--density-full";
    if(densityTest)expect(Codec::last>=550);
    const bool extentTest=test=="--extent-full";
    if(extentTest)expect(Codec::last>=573);
    const bool overlapTest=test=="--overlap-full";
    if(overlapTest)expect(Codec::last>=596);
    const bool tileTest=overlapTest || extentTest || densityTest || scanTest || finalTiles || stripeTest || test=="--tiles-full";
    if(stripeTest)expect(Codec::last>=489);
    if(tileTest)expect(Codec::last>=486);
    const bool segments=tileTest || writeTest || test=="--segment-full";
    if(writeTest)expect(Codec::last>=421);
    if(segments)expect(Codec::last>=346);
    const bool fractional=test=="--fraction-full" || tags || shortKeys || planned || segments;
    const bool gaps=test=="--gaps";
    const bool flat=test=="--flat" || stores || gaps;
    const bool fused=test=="--fused",hardPeak=test=="--peak-hard";
    const bool easyPeak=test=="--peak-easy";
    const bool reuse=test=="--reuse",index=test=="--index" || reuse || flat || fused,memory=test=="--peak" || hardPeak || easyPeak;
    expect(phase || streams || fractional || test=="--full" || test=="--mix" || test=="--sealed" || test=="--pace" || test=="--probes" || index || memory);
    constexpr unsigned indices[]={0,179,192,195};
    constexpr unsigned reuseModes[]={179,195,203,205};
    if(memory)expect(single==203 || single==205 || single==213 || single==214 ||
        single==232 || single==267 || single==269 || single==271 ||
        (single>=277 && single<=279) ||
        single==285 || single==313 || single==314 ||
        (single>=315 && single<=317) ||
        (single>=343 && single<=346 && single<=Codec::last) ||
        (single>=419 && single<=421 && single<=Codec::last) ||
        ((single==466 || (single>=485 && single<=490)) && single<=Codec::last) ||
        ((single==507 || single==534) && single<=Codec::last) ||
        ((single==548 || single==550 || single==567 || single==572 || single==573) && single<=Codec::last) ||
        ((single==584 || single==588 || single==596) && single<=Codec::last) ||
        std::find(std::begin(indices),std::end(indices),single)!=std::end(indices));
    expect(workers==1 || workers==20);
    constexpr size_t rawSize=610000000,blocks=(rawSize+limit-1)/limit,cap=limit+limit/8;
    std::vector<Byte> raw(rawSize),out(rawSize),packed(blocks*cap);
    std::array<size_t,blocks> sizes{};
    std::atomic<size_t> cursor{};
    batch::Plan plan;
    bool reordered=false;
    std::barrier gate(workers+1);
    unsigned mode=0;
    enum Job {encode,decode,stop} job=encode;
    auto worker=[&](unsigned id){
        Codec codec;
        for(;;){
            gate.arrive_and_wait();
            if(job==stop)return;
#ifdef LAB_PHASE
            if(job==encode)spans={};
#endif
            for(;;){
                size_t i=cursor.fetch_add(1,std::memory_order_relaxed);
                if(i>=blocks)break;
                if(reordered)i=plan.order[i];
                size_t off=i*limit,n=std::min(limit,rawSize-off);
                auto buf=Output(packed).subspan(i*cap,cap);
                if(job==encode)MEASURE_STEP(7,sizes[i]=codec.pack(mode,Input(raw).subspan(off,n),buf,workers>1));
                else MEASURE_STEP(8,codec.unpack(buf.first(sizes[i]),Output(out).subspan(off,n),mode));
            }
#ifdef LAB_PHASE
            totals[id]=spans;
#endif
            gate.arrive_and_wait();
        }
    };
    auto measure=[&](Job which){
        job=which;cursor.store(0);
        auto start=Clock::now();
        reordered=(mode==315 || mode==317) && workers>1;
        if(reordered){
            static_assert(batch::extent==limit);
            if(which==encode){
                plan.prepare(rawSize,workers,batch::Policy::weighted,[&](size_t offset,size_t n){
                    return selectProfile(Input(raw).subspan(offset,n));
                });
            }else plan.restore(workers,batch::Policy::weighted,[&](size_t i,batch::Frame f){
                return packed[i*cap+9]==139?f.length/16:std::min(sizes[i],f.length/2);
            });
            expect(plan.order.size()==blocks);
        }
        gate.arrive_and_wait();gate.arrive_and_wait();
        return std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    };
    if(phase)puts("workers,set,trial,mode,bytes,enc_ms,dec_ms,parse,entropy,literals,seq_bits,init,hash_in,hash_out,enc_sum,dec_sum");
    else if(!memory && tileTest)puts("workers,set,trial,mode,bytes,enc_ms,dec_ms,flat,filtered,other");
    else if(!memory)puts("workers,set,trial,mode,bytes,enc_ms,dec_ms,flat,text,other");
    for(auto name:{"01-easy","02-medium","03-hard","04-random"}){
        if(phase && std::string_view(name)>"02-medium")continue;
        if(memory && std::string_view(name)!=(easyPeak?"01-easy":hardPeak?"03-hard":"02-medium"))continue;
        if((test=="--pace" || flat) && std::string_view(name)<"03-hard")continue;
        size_t offset=0;
        for(unsigned i=0;i<1000;++i){
            char filename[32];
            std::snprintf(filename,sizeof(filename),"%04u.bin",i);
            std::ifstream f(root/name/filename,std::ios::binary|std::ios::ate);
            expect(bool(f));
            size_t n=size_t(f.tellg());
            expect(n<=raw.size()-offset);
            f.seekg(0);expect(bool(f.read((char*)raw.data()+offset,n)));
            offset+=n;
        }
        expect(offset==raw.size());
        std::vector<std::thread> pool;
        for(unsigned i=0;i<workers;++i)pool.emplace_back(worker,i);
        constexpr unsigned original[]={0,1,4,79},candidates[]={0,79,148,149};
        constexpr unsigned sealed[]={0,79,149,151};
        constexpr unsigned pacing[]={0,151,152,153};
        constexpr unsigned probes[]={0,151,178,179};
        constexpr unsigned flatModes[]={195,206,207,208};
        constexpr unsigned storeModes[]={195,209,210,211};
        constexpr unsigned gapModes[]={195,212,213,214};
        constexpr unsigned fusedModes[]={0,195,213,214};
        constexpr unsigned streamModes[]={214,231,232,233};
        constexpr unsigned fractionModes[]={232,267,269,271};
        constexpr unsigned tagModes[]={232,277,278,279};
        constexpr unsigned shortModes[]={232,285,313,314};
        constexpr unsigned planModes[]={285,315,316,317};
        constexpr unsigned segmentModes[]={316,343,345,346};
        constexpr unsigned writeModes[]={345,419,420,421};
        const auto* ids=original;
        constexpr unsigned tileModes[]={420,466,485,486};
        constexpr unsigned stripeModes[]={486,487,488,489};
        constexpr unsigned finalModes[]={420,486,488,490};
        constexpr unsigned scanModes[]={420,488,507,534};
        constexpr unsigned densityModes[]={420,534,548,550};
        constexpr unsigned extentModes[]={548,567,572,573};
        constexpr unsigned overlapModes[]={573,584,588,596};
        if(overlapTest)ids=overlapModes;
        else if(extentTest)ids=extentModes;
        else if(densityTest)ids=densityModes;
        else if(scanTest)ids=scanModes;
        else if(finalTiles)ids=finalModes;
        else if(stripeTest)ids=stripeModes;
        else if(tileTest)ids=tileModes;
        else if(writeTest)ids=writeModes;
        else if(segments)ids=segmentModes;
        else if(planned)ids=planModes;
        else if(shortKeys)ids=shortModes;
        else if(tags)ids=tagModes;
        else if(fractional)ids=fractionModes;
        else if(streams)ids=streamModes;
        else if(fused)ids=fusedModes;
        else if(gaps)ids=gapModes;
        else if(stores)ids=storeModes;
        else if(flat)ids=flatModes;
        else if(reuse)ids=reuseModes;
        else if(index)ids=indices;
        else if(test=="--probes")ids=probes;
        else if(test=="--pace")ids=pacing;
        else if(test=="--mix")ids=candidates;
        else if(test=="--sealed")ids=sealed;
        std::vector<Byte> reference;
        std::array<size_t,blocks> refSizes{};
        bool valid=true;
        if(memory){
            mode=single;
            measure(encode);
            std::fill(out.begin(),out.end(),Byte(0xcd));
            measure(decode);
            valid=raw==out;
#ifdef _WIN32
            PROCESS_MEMORY_COUNTERS info{};
            valid=valid && K32GetProcessMemoryInfo(GetCurrentProcess(),&info,sizeof(info));
            if(valid)printf("%u,%u,%zu,%zu,%zu\n",workers,mode,
                std::accumulate(sizes.begin(),sizes.end(),size_t{}),info.PeakWorkingSetSize,info.PeakPagefileUsage);
#else
            valid=false;
#endif
        }
        for(int trial=-1;trial<4 && valid && !memory;++trial)for(unsigned j=0;j<(phase?1:4);++j){
            mode=phase?214:ids[(j+trial+1)%4];
            double enc=measure(encode);
            std::fill(out.begin(),out.end(),Byte(0xcd));
            double dec=measure(decode);
            if(raw!=out){valid=false;break;}
            if(tags && mode>=277 && trial==-1){
                Codec ref;
                std::vector<Byte> tmp(cap);
                for(size_t i=0;i<blocks;++i){
                    const size_t off=i*limit,n=std::min(limit,rawSize-off);
                    auto bytes=ref.pack(267+2*(mode-277),Input(raw).subspan(off,n),tmp,workers>1);
                    if(bytes!=sizes[i] || std::memcmp(tmp.data(),packed.data()+i*cap,bytes)){
                        valid=false;break;
                    }
                }
                if(!valid)break;
            }
#ifdef LAB_PHASE
            if(phase){
                printf("%u,%s,%d,%u,%zu,%.4f,%.4f",workers,name,trial,mode,
                       std::accumulate(sizes.begin(),sizes.end(),size_t{}),enc,dec);
                Times sums{};
                for(auto& t:totals)for(size_t k=0;k<t.size();++k)sums[k]+=t[k];
                for(auto t:sums)printf(",%.5f",t/1e6);
                puts("");
                continue;
            }
#endif
            if(scanTest){
                // 420 and 488 differ. Assert identical 488 streams for
                // every repeat and for each accelerated scanner.
                if(trial==-1 && mode==488){reference=packed;refSizes=sizes;}
                if(mode!=420){
                    valid=!reference.empty() && sizes==refSizes;
                    for(size_t i=0;i<blocks && valid;++i)
                        valid=!std::memcmp(packed.data()+i*cap,reference.data()+i*cap,sizes[i]);
                    if(!valid)break;
                }
            }else if(overlapTest){
                if(trial==-1 && mode==584){reference=packed;refSizes=sizes;}
                if(mode==596)for(size_t i=0;i<blocks && valid;++i)
                    valid=sizes[i]==refSizes[i] && !std::memcmp(packed.data()+i*cap,reference.data()+i*cap,sizes[i]);
                if(!valid)break;
            }else if(tileTest){
                if(trial==-1 && mode==(extentTest?548:stripeTest?486:420)){reference=packed;refSizes=sizes;}
                for(size_t i=0;i<blocks && valid;++i){
                    auto pos=i*limit;
                    if(extentTest || stripeTest || packed[i*cap]==151)
                        valid=sizes[i]==refSizes[i] && !std::memcmp(packed.data()+i*cap,reference.data()+i*cap,sizes[i]);
                    else valid=packed[i*cap]==243 && selectProfile(Input(raw).subspan(pos,std::min(limit,rawSize-pos)))==74;
                }
                if(!valid)break;
            }
            if(writeTest){
                if(trial==-1 && mode==345){reference=packed;refSizes=sizes;}
                for(size_t i=0;i<blocks && valid;++i){
                    auto pos=i*limit;
                    if(selectProfile(Input(raw).subspan(pos,std::min(limit,rawSize-pos)))!=77)
                        valid=sizes[i]==refSizes[i] && !std::memcmp(packed.data()+i*cap,reference.data()+i*cap,sizes[i]);
                }
                if(!valid)break;
            }
            if((index || streams || planned) && mode!=0){
                if(trial==-1 && mode==(planned?285:streams?214:(flat || fused)?195:179)){
                    reference=packed;refSizes=sizes;
                }
                valid=!reference.empty() && sizes==refSizes;
                for(size_t i=0;i<blocks && valid;++i)
                    valid=std::memcmp(packed.data()+i*cap,reference.data()+i*cap,sizes[i])==0;
                if(!valid)break;
            }
            unsigned flat=0,text=0,other=0;
            for(size_t i=0;i<blocks;++i){
                if(tileTest && packed[i*cap]==243){++text;continue;}
                auto m=packed[i*cap+(mode>=151?9:0)];flat+=(m==42 || m==139);text+=m==77;
                other+=(m==74 || m==88 || m==98 || m==169 || m==175);
                if(writeTest && m==175 && selectProfile(Input(raw).subspan(i*limit,std::min(limit,rawSize-i*limit)))==77){
                    ++text;--other;
                }
            }
            printf("%u,%s,%d,%u,%zu,%.4f,%.4f,%u,%u,%u\n",workers,name,trial,mode,
                   std::accumulate(sizes.begin(),sizes.end(),size_t{}),enc,dec,flat,text,other);
        }
        job=stop;gate.arrive_and_wait();
        for(auto& t:pool)t.join();
        expect(valid);fflush(stdout);
    }
    return 0;
}
