#include "../../AST/Gen2/src/ast/core.hpp"
#include <random>

// Exercise reservations with and without metadata, plus an intervening
// synchronous frame. Require an actual handoff, even on a busy test host.
static void handoffs(ast::FrameHelpers& team,TreeEncoder& owner) {
    auto& scratch=owner.enc.scratch;
    Vec output(4*eng::limit),expected(output.size()),raw(eng::limit);
    Engine reference;
    for(unsigned trial=0;trial<24;++trial) {
        ast::FrameJobs jobs(team);
        std::size_t used=0,written=0;
        for(unsigned j=0;j<3;++j) {
            const Byte tag=j==0?0:j==1?128:1;
            const unsigned metadata=tag==128?11:0;
            const auto n=eng::limit-37*j;
            auto input=tag?scratch.get():raw.data();
            if(tag)std::memset(input,trial+j,n);
            io::View src(input,n);
            auto dst=io::Data(expected).subspan(written+5+metadata);
            auto ref=reference.encode(ast::Recipe::fast_code,src,dst);
            require(bool(ref));
            expected[written]=tag;
            for(unsigned k=0;k<4;++k)expected[written+1+k]=Byte(ref.bytes>>(8*k));
            std::memset(expected.data()+written+5,0x51,metadata);
            std::memset(output.data()+used+5,0x51,metadata);
            auto deadline=Clock::now()+std::chrono::seconds(5);
            while(!jobs.offer(ast::Recipe::fast_code,src,output,used+metadata,used,tag,scratch)) {
                require(Clock::now()<deadline);
                std::this_thread::yield();
            }
            if(tag) {
                require(scratch.get()!=input);
                std::memset(scratch.get(),0xbd,n);
            }
            used+=5+metadata+n+eng::header;
            written+=5+metadata+ref.bytes;
            std::memset(output.data()+used,0x37,123);
            std::memset(expected.data()+written,0x37,123);
            used+=123;
            written+=123;
        }
        if(trial%4==0)continue; // Drop the record with work in flight.
        require(jobs.finish(output,used)==written);
        require(!std::memcmp(output.data(),expected.data(),written));
    }
    ast::FrameJobs failed(team);
    auto deadline=Clock::now()+std::chrono::seconds(5);
    while(!failed.offer(ast::Recipe(255),raw,output,0,0,0,scratch)) {
        require(Clock::now()<deadline);
        std::this_thread::yield();
    }
    try {failed.finish(output,5+raw.size()+eng::header);}
    catch(const std::runtime_error&){return;}
    throw std::runtime_error("helper failure not propagated");
}

static void storedViews() {
    TreeDecoder decoder;
    Engine engine;
    Vec raw(limits.raw),packed(limits.packed);
    std::mt19937 rng(745);
    for(auto& b:raw)b=Byte(rng());
    for(auto size:{std::size_t(1),eng::limit,eng::limit+1,eng::limit+1023,eng::limit+1024,
                   eng::limit+1025,limits.raw-1,limits.raw}) {
        auto input=io::View(raw).first(size);
        const auto digest=Engine::digest(input);
        std::size_t end=0;
        for(auto rest=input;!rest.empty();) {
            auto block=rest.first(std::min(eng::limit,rest.size()));
            auto result=engine.encode(ast::Recipe::store,block,io::Data(packed).subspan(end+5));
            require(bool(result) && result.method==eng::Method::store);
            packed[end]=0;
            for(unsigned i=0;i<4;++i)packed[end+1+i]=Byte(result.bytes>>(8*i));
            end+=5+result.bytes;
            rest=rest.subspan(block.size());
        }
        auto record=io::View(packed).first(end);
        auto views=decoder.borrow(record,size,digest);
        std::size_t offset=0;
        for(auto block:views) {
            require(!std::memcmp(block.data(),raw.data()+offset,block.size()));
            require(block.data()>=packed.data() && block.data()+block.size()<=packed.data()+end);
            offset+=block.size();
        }
        require(offset==size);
        auto rejected=[&](U hash) {
            try { (void)decoder.borrow(record,size,hash); }
            catch(const std::runtime_error&) {return;}
            throw std::runtime_error("stored record corruption missed");
        };
        rejected(digest^1);
        for(auto at:{std::size_t(5),std::size_t(9),std::size_t(13),std::size_t(21),end-1}) {
            packed[at]^=1;
            rejected(digest);
            packed[at]^=1;
        }
        packed[0]=Byte(ast::Filter::delta1);
        require(decoder.borrow(record,size,digest).empty());
        require(decoder.borrow(record.first(end-1),size,digest).empty());
    }
}

static void literalViews() {
    Engine engine;
    Vec plain(4096,42),scratch(4096,0xcd),packed(plain.size()+eng::header);
    for(auto recipe:{ast::Recipe::store,ast::Recipe::lz4}) {
        auto encoded=engine.encode(recipe,plain,packed);
        require(bool(encoded));
        auto frame=io::View(packed).first(encoded.bytes);
        io::View view;
        auto decoded=engine.decodeView(frame,scratch,view);
        require(bool(decoded) && view.size()==plain.size() &&
                !std::memcmp(view.data(),plain.data(),plain.size()));
        if(recipe==ast::Recipe::store) {
            require(view.data()==frame.data()+eng::header);
            for(auto c:scratch)require(c==0xcd);
        } else require(view.data()==scratch.data());
        packed[encoded.bytes-1]^=1;
        require(!engine.decodeView(frame,scratch,view) && view.empty());
    }
    // Two stored literal runs separated by a reference to the first 1 KiB.
    std::mt19937 rng(746);
    for(auto& b:plain)b=Byte(rng());
    auto result=engine.encode(ast::Recipe::store,plain,packed);
    require(bool(result));
    Vec record{128};
    put(record,std::uint32_t(result.bytes));
    record.insert(record.end(),{1,0,0,4,0,0,0,0,0,4,0});
    record.insert(record.end(),packed.begin(),packed.end());
    Vec expected=plain;
    expected.insert(expected.begin()+1024,plain.begin(),plain.begin()+1024);
    Vec out(expected.size());
    TreeDecoder decoder;
    decoder(out,0,record,Engine::digest(expected));
    require(out==expected);
    Vec filtered(plain.size());
    require(ast::forward(ast::Filter::delta1,plain,filtered));
    result=engine.encode(ast::Recipe::store,filtered,packed);
    require(bool(result));
    record.assign(1,Byte(ast::Filter::delta1));
    put(record,std::uint32_t(result.bytes));
    record.insert(record.end(),packed.begin(),packed.end());
    out.resize(plain.size());
    decoder(out,0,record,Engine::digest(plain));
    require(out==plain);
}

static void mixedHistory() {
    constexpr auto unit=eng::limit;
    Vec plain(4*unit),frame(unit+eng::header),packed;
    std::mt19937 rng(783);
    for(auto& b:plain)b=Byte(rng());
    Engine engine;
    TreeDecoder decoder;
    auto append=[&](io::View literals,std::size_t from=0,std::size_t len=0) {
        auto result=engine.encode(ast::Recipe::store,literals,frame);
        require(bool(result));
        packed.push_back(len?128:0);
        put(packed,std::uint32_t(result.bytes));
        if(len) {
            put(packed,std::uint16_t(1));
            for(std::size_t v:{std::size_t(0),from,len})
                for(unsigned j=0;j<3;++j)packed.push_back(Byte(v>>(8*j)));
        }
        packed.insert(packed.end(),frame.begin(),frame.begin()+result.bytes);
    };
    auto src=io::View(plain);
    append(src.first(unit));
    append(src.subspan(unit,unit));
    auto command=packed.size()+7;
    // Cross two stored frames, then cross a stored and a reconstructed frame.
    for(unsigned i:{2u,3u}) {
        const auto from=(i-1)*unit-512;
        std::memcpy(plain.data()+i*unit,plain.data()+from,1024);
        append(src.subspan(i*unit+1024,unit-1024),from,1024);
    }
    Vec raw(plain.size(),0xad);
    auto digest=Engine::digest(plain);
    require(decoder.borrow(packed,io::Data(raw),digest,false).empty());
    auto parts=decoder.borrow(packed,io::Data(raw),digest,true);
    if(!eng::RecordDigest(raw).supportsViews()) {
        require(parts.empty());
        decoder(raw,0,packed,digest);
        require(raw==plain);
        return;
    }
    require(parts.size()==3 && parts[2].data()==raw.data()+2*unit);
    for(auto b:io::View(raw).first(2*unit))require(b==0xad);
    std::size_t offset=0;
    for(auto part:parts) {
        require(!std::memcmp(plain.data()+offset,part.data(),part.size()));
        offset+=part.size();
    }
    require(offset==plain.size());
    auto reject=[&](U hash) {
        try {(void)decoder.borrow(packed,io::Data(raw),hash,true);}
        catch(const std::runtime_error&) {return;}
        throw std::runtime_error("mixed history corruption missed");
    };
    reject(digest^1);
    packed[command+3]^=1;
    reject(digest);
    packed[command+3]^=1;
    packed.back()^=1;
    reject(digest);
    packed.back()^=1;
    for(unsigned n:{1u,63u,64u,1023u,1024u})
        require(eng::RecordDigest(src.first(unit+n)).supportsViews()==(n>=1024));
}

static void assembledFrames() {
    Engine engine;
    Vec block(eng::limit),staged(block.size()),commands(block.size());
    Vec direct(block.size()+eng::header+1),expected(direct.size());
    std::mt19937 rng(748);
    for(auto& b:block)b=Byte(rng());
    require(!Engine::sealStored(io::Data(direct).first(eng::header-1)));
    require(!Engine::sealStored(direct));
    for(unsigned n:{0u,1u,12345u,unsigned(eng::limit)}) {
        std::memcpy(direct.data()+eng::header,block.data(),n);
        auto ref=engine.encode(ast::Recipe::store,io::View(block).first(n),expected);
        auto got=Engine::sealStored(io::Data(direct).first(eng::header+n));
        require(ref && got && got.digest==ref.digest && got.bytes==ref.bytes &&
                !std::memcmp(direct.data(),expected.data(),ref.bytes));
    }
    ast::References a,b;
    // Vary destination alignment and boundaries around partial cache lines,
    // the streaming threshold and the final full tile.
    Vec guarded(eng::limit+eng::header+128);
    for(unsigned shift=0;shift<64;++shift) {
        const auto n=shift==0?eng::limit:256*1024+shift-32;
        auto src=io::View(block).first(n);
        auto frame=io::Data(guarded).subspan(shift+1,eng::header+n);
        auto ref=engine.encode(ast::Recipe::store,src,expected);
        std::array<io::View,8> spans{};
        size_t pos=0,j=0;
        for(auto len:{shift,1u,64u,8191u,8192u,8193u}) {
            spans[j++]=src.subspan(pos,len);
            pos+=len;
        }
        spans.back()=src.subspan(pos);
        guarded[shift]=guarded[shift+1+frame.size()]=0xbd;
        auto got=Engine::sealStored(frame,spans);
        require(ref && got && ref.digest==got.digest && got.bytes==ref.bytes &&
                !std::memcmp(frame.data(),expected.data(),ref.bytes));
        require(guarded[shift]==0xbd && guarded[shift+1+frame.size()]==0xbd);
        require(!Engine::sealStored(frame.first(frame.size()-1),spans));
        spans.back()=spans.back().subspan(1);
        require(!Engine::sealStored(frame,spans));
        spans.back()=frame.first(n-pos);
        require(Engine::sealStored(frame,spans).error==eng::Error::overlap);
    }
    for(unsigned i=0;i<4;++i) {
        if(i)std::memcpy(block.data()+i*210000,block.data()+2300*i,120000);
        auto ref=a.split({},block,staged,commands);
        auto got=b.splitStored({},block,io::Data(direct).first(block.size()+eng::header-2),eng::header);
        require(got.metadata==ref.metadata && got.literals==ref.literals);
        if(i)require(got.metadata>=i*ast::References::entry);
        if(got.metadata) {
            require(!std::memcmp(commands.data(),direct.data(),got.metadata));
            require(!std::memcmp(staged.data(),direct.data()+got.metadata+eng::header,got.literals));
            for(size_t capacity:{1u,16u}) {
                std::array<io::View,16> views;
                auto parts=std::span(views).first(capacity);
                b.reset();
                std::fill(direct.begin(),direct.end(),0xbd);
                auto plan=b.splitStored({},block,direct,eng::header,&parts);
                require(plan.metadata==ref.metadata && plan.literals==ref.literals);
                require(parts.empty()==(capacity==1));
                auto frame=io::Data(direct).subspan(plan.metadata,eng::header+plan.literals);
                auto sealed=Engine::sealStored(frame,parts);
                auto gold=engine.encode(ast::Recipe::store,io::View(staged).first(plan.literals),expected);
                require(sealed && gold && !std::memcmp(frame.data(),expected.data(),gold.bytes));
            }
        }
        a.reset();b.reset();
    }
}

// Concurrent owners wait on different sets of frames. Exercise reuse
// after finish, early destruction, and one failing batch among valid ones.
static void concurrentBatches() {
    constexpr std::size_t n=128*1024, slot=5+eng::header+n;
    Vec input(n),expected(n+eng::header);
    std::mt19937 rng(899);
    for(auto& b:input)b=Byte(rng()%32);
    Engine reference;
    const auto result=reference.encode(ast::Recipe::fast_code,input,expected);
    require(bool(result));
    ast::FrameHelpers team(8);
    io::dispatch(4,4,1,4,[&] {
        return [&,owner=std::make_unique<TreeEncoder>(1,&team),output=Vec(3*slot)](std::size_t i) mutable {
            for(unsigned trial=0;trial<16;++trial) {
                ast::FrameJobs jobs(team);
                const bool fail=i==1 && trial==5;
                for(unsigned round=0;round<2;++round) {
                    for(unsigned k=0;k<3;++k) {
                        const auto recipe=fail && k==1?ast::Recipe(255):ast::Recipe::fast_code;
                        auto deadline=Clock::now()+std::chrono::seconds(5);
                        while(!jobs.offer(recipe,input,output,k*slot,k*slot,0,owner->enc.scratch)) {
                            require(Clock::now()<deadline);
                            std::this_thread::yield();
                        }
                    }
                    if(trial%4==0)break;
                    if(fail) {
                        bool caught=false;
                        try {jobs.finish(output,output.size());}
                        catch(const std::runtime_error&){caught=true;}
                        require(caught);
                        break;
                    }
                    const auto frame=5+result.bytes;
                    require(jobs.finish(output,output.size())==3*frame);
                    for(unsigned k=0;k<3;++k)
                        require(!std::memcmp(output.data()+k*frame+5,expected.data(),result.bytes));
                }
            }
        };
    });
}

int main() {
    concurrentBatches();
    assembledFrames();
    mixedHistory();
    literalViews();
    storedViews();
    {
        ast::FrameHelpers team(2);
        TreeEncoder owner(1,&team);
        handoffs(team,owner);
    }
    {
        // No spare threads. Only a worker that finishes its own queue
        // and lends its engine on retirement can accept these frames.
        ast::FrameHelpers team;
        io::dispatch(2,2,limits.lane(),limits.budget,[&] {
            return [&,owner=std::make_unique<TreeEncoder>(2,&team)](std::size_t ticket) {
                if(!ticket)handoffs(team,*owner);
            };
        });
    }
    std::mt19937 rng(702);
    Vec raw(limits.raw),gold(limits.packed);
    for(auto& b:raw)b=Byte(rng()%87+32);
    // Partial cross-block references and a fully repeated block.
    for(unsigned i=1;i<8;i+=2)
        std::memcpy(raw.data()+i*eng::limit,raw.data(),i==3?eng::limit:eng::limit/4);
    TreeEncoder serial;
    // A dense prefix alone must not keep workers parked once the planner
    // selects search and the engine starts shrinking the record.
    {
        Vec mixed(limits.raw),packed(limits.packed);
        for(auto& b:mixed)b=Byte(rng());
        io::Ramp feedback;
        TreeEncoder linked;
        linked.enc.startup=&feedback;
        linked(mixed,0,packed);
        require(feedback.pending());
        for(std::size_t j=eng::limit;j<mixed.size();++j)mixed[j]=Byte('a'+rng()%5);
        const auto ref=serial(mixed,0,gold);
        const auto actual=linked(mixed,0,packed);
        require(!feedback.pending() && feedback.wait());
        require(actual==ref && !std::memcmp(packed.data(),gold.data(),ref.first));
    }
    for(auto n:{eng::limit+1,3*eng::limit-19,limits.raw-1,limits.raw}) {
        auto input=io::View(raw).first(n);
        const auto ref=serial(input,0,gold);
        // Serial and worker paths can share the same digest bookkeeping.
        // Compare against the original bytes independently of the decoder.
        require(ref.second==Engine::digest(input));
        for(unsigned threads:{2u,8u}) {
            ast::FrameHelpers helpers(ast::spareWorkers(3,threads));
            io::dispatch(3,threads,limits.lane(),limits.budget,[&] {
                return [&,enc=std::make_unique<TreeEncoder>(1,&helpers),packed=Vec(limits.packed)](std::size_t i) mutable {
                    if(i==0)return;
                    auto result=(*enc)(input,0,packed);
                    require(result==ref && !std::memcmp(packed.data(),gold.data(),ref.first));
                    TreeDecoder decoder;
                    Vec restored(n);
                    decoder(restored,0,io::View(packed).first(ref.first),ref.second);
                    require(!std::memcmp(restored.data(),input.data(),n));
                };
            });
        }
    }
    std::puts("frame handoffs, cancellation, errors and record equivalence passed");
}
