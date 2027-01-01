// Exercise the archive path with bounded RAM buffers, including the index
// and metadata. File reads, comparison and decoding are outside the timer.
#include "../../AST/Gen2/src/ast/core.hpp"
#include <random>

namespace {
using Files=std::vector<Vec>;
struct SerialOutput {
    io::MemoryOutput output;
    void write(U pos,io::View src) {output.write(pos,src);}
};
void verify(io::View bytes,const Files& files,unsigned workers,std::vector<U>& reference) {
    io::MemoryInput input{bytes};
    Tree tree;
    tree.read(input,workers);
    require(tree.entries.size()==files.size());
    std::vector<U> hashes;
    for(auto& r:tree.index) {
        require(r.offset<=bytes.size() && r.stored<=bytes.size()-r.offset);
        hashes.push_back(Engine::digest(bytes.subspan(r.offset,r.stored)));
    }
    if(reference.empty())reference=hashes;
    require(hashes==reference);
    std::vector<std::size_t> cursor(files.size());
    std::vector<Byte> ended(files.size());
    io::restore(input,tree.payload,tree.index,limits,workers,nullptr,
        []{return std::make_unique<TreeDecoder>();},nullptr,tree.large,nullptr,tree.ends,
        [&](std::size_t i,U pos,io::View data,bool last) {
            auto id=tree.files.at(i);
            const auto& src=files.at(id);
            require(!ended[id] && cursor[id]==pos && pos<=src.size() && data.size()<=src.size()-pos);
            require(last==(pos+data.size()==src.size()));
            require(data.empty() || !std::memcmp(src.data()+pos,data.data(),data.size()));
            cursor[id]+=data.size();
            ended[id]=last;
        },true);
    for(auto done:ended)require(done!=0);
}

void storedGroups() {
    Engine engine;
    Vec packed;
    std::vector<io::Record> records;
    for(unsigned i=0;i<ast::historyRecords;++i) {
        Vec bytes(i?4096+i:eng::limit,Byte(i+1));
        const auto begin=packed.size();
        const auto stored=5+eng::header+bytes.size();
        packed.resize(begin+stored);
        auto frame=io::Data(packed).subspan(begin);
        auto r=engine.encode(ast::Recipe::store,bytes,frame.subspan(5));
        require(r && r.bytes+5==stored);
        for(unsigned j=0;j<4;++j)frame[j+1]=Byte(r.bytes>>(8*j));
        records.push_back({begin,std::uint32_t(stored),std::uint32_t(bytes.size()),r.digest});
    }
    const io::MemoryInput input{packed};
    const std::array<std::size_t,1> ends{records.size()};
    std::vector<Byte> selection(records.size(),1);
    unsigned calls=0;
    auto restore=[&] {
        calls=0;
        io::restore(input,0,records,limits,8,nullptr,[]{return std::make_unique<TreeDecoder>();},
            nullptr,{},nullptr,ends,[&](auto id,U pos,io::View data,bool last) {
                ++calls;
                const auto& r=records.at(id);
                require(selection[id] && !pos && last && data.size()==r.original);
                require(data.data()==packed.data()+r.offset+5+eng::header);
                require(std::all_of(data.begin(),data.end(),[&](Byte b){return b==id+1;}));
            },true,selection);
    };
    restore();
    require(calls==records.size());
    std::fill(selection.begin()+1,selection.end(),0);
    restore();
    require(calls==1);
    // The last unselected member must still validate before publishing the first.
    auto reject=[&] {
        try {restore();}catch(const std::runtime_error&) {require(!calls);return;}
        throw std::runtime_error("damaged group accepted");
    };
    const auto last=records.back().offset;
    for(auto at:{last+1,last+5,last+21,U(packed.size()-1)}) {
        packed[at]^=1;
        reject();
        packed[at]^=1;
    }
    records.back().digest^=1;
    reject();
}

void splitOutputViews() {
    // A match in the middle of page two leaves two independent literals.
    constexpr auto page=eng::limit;
    Vec raw(2*page),control(raw.size()+4096),staged(control.size(),0xcd);
    std::mt19937 rng(1022);
    for(auto& b:raw)b=Byte(rng());
    std::copy_n(raw.begin()+page/4,65536,raw.begin()+page+page/4);
    Encoder enc;
    auto ref=enc(raw,0,control);
    io::PayloadViews views;
    auto encode=[&]{return enc.encode(raw,0,staged,{},nullptr,nullptr,&views);};
    require(encode()==ref && views.used==2 && views.taken==3);
    require(views.parts[0].prefix==eng::header && !views.parts[1].prefix);
    Vec dst(ref.first+1,0xae);
    std::size_t cursor=0;
    for(unsigned i=0;i<views.used;++i) {
        auto [p,n,prefix,first,count,publish]=views.parts[i];
        require(cursor<=p && p<=ref.first && n<=ref.first-p);
        std::copy_n(staged.begin()+cursor,p+prefix-cursor,dst.begin()+cursor);
        auto runs=std::span(views.runs).subspan(first,count);
        auto frame=io::Data(dst).subspan(p,n);
        require(!publish(frame.first(n-1),runs));
        require(publish(frame,runs));
        cursor=p+n;
    }
    require(cursor==ref.first && dst.back()==0xae && !std::memcmp(dst.data(),control.data(),cursor));
    // No space for the two gaps. The first view remains valid and the
    // split frame must already be completely assembled in scratch.
    views.used=0;
    views.taken=unsigned(views.runs.size()-1);
    std::fill(staged.begin(),staged.end(),0xcd);
    require(encode()==ref && views.used==1);
    auto start=views.parts[0].offset+views.parts[0].bytes;
    require(!std::memcmp(staged.data()+start,control.data()+start,ref.first-start));
    io::Ramp ramp;
    require(ramp.borrowStored());
    ramp.expandSparse();
    ramp.finish();
    require(ramp.wait() && ramp.borrowStored() && !ramp.pending());
    io::Ramp ordinary;
    ordinary.expand();
    ordinary.expandSparse();
    require(ordinary.wait() && !ordinary.borrowStored());
}

void mixedRecordViews() {
    // The second page starts with a reference into the borrowed first page.
    // A damaged suffix must prevent even that first page from reaching a sink.
    Engine engine;
    constexpr auto page=eng::limit;
    constexpr auto match=4096u;
    Vec raw(2*page,0x56);
    std::fill_n(raw.begin(),page+match,Byte(0x39));
    Vec packed;
    auto store=[&](io::View input,bool reference) {
        auto pos=packed.size();
        auto prefix=reference?7+ast::References::entry:5;
        packed.resize(pos+prefix+eng::header+input.size());
        auto dst=io::Data(packed).subspan(pos);
        auto r=engine.encode(ast::Recipe::store,input,dst.subspan(prefix));
        require(r && r.bytes+prefix==dst.size());
        if(reference) {
            dst[0]=128;
            dst[5]=1;
            ast::References::command(dst.subspan(7),0,page-match,match);
        }
        for(unsigned i=0;i<4;++i)dst[1+i]=Byte(r.bytes>>(8*i));
    };
    store(io::View(raw).first(page),false);
    store(io::View(raw).subspan(page+match),true);
    const std::array<U,1> large{raw.size()};
    std::array<io::Record,1> records{{{0,std::uint32_t(packed.size()),std::uint32_t(raw.size()),Engine::digest(raw)}}};
    const io::MemoryInput input{packed};
    unsigned calls=0;
    auto restore=[&] {
        calls=0;
        io::restore(input,0,records,limits,1,nullptr,[]{return std::make_unique<TreeDecoder>();},
            nullptr,large,nullptr,{},[&](auto id,U pos,io::View data,bool last) {
                require(!id && pos==calls*page && data.size()<=raw.size()-pos);
                require(last==(pos+data.size()==raw.size()));
                require(!std::memcmp(data.data(),raw.data()+pos,data.size()));
                if(!calls && eng::RecordDigest(raw).supportsViews())
                    require(data.data()==packed.data()+5+eng::header && data.size()==page);
                ++calls;
            });
    };
    restore();
    require(calls==(eng::RecordDigest(raw).supportsViews()?2u:1u));
    auto reject=[&] {
        try {restore();}catch(const std::runtime_error&) {require(!calls);return;}
        throw std::runtime_error("damaged mixed record accepted");
    };
    packed.back()^=1;
    reject();
    packed.back()^=1;
    records[0].digest^=1;
    reject();
}

void sparseReplicaReads() {
    // Reuse small immutable fixtures to cover both byte and position
    // limits without allocating an entire tree for each permutation.
    Vec shared(2<<20,55),other(2<<20,99);
    for(auto size:{512u,65536u,131072u,1398101u,2097152u}) {
        for(auto columns:{12u,13u,24u,96u,255u,257u,513u}) {
            for(auto copies:{2u,3u,8u}) {
                const std::size_t row=7,n=columns*copies;
                std::vector<std::size_t> files(row+n);
                std::iota(files.begin(),files.end(),0);
                std::vector<bool> read(n),seen(n);
                auto source=[&](std::size_t pos) {
                    auto col=pos%columns;
                    return io::View((col%2 && pos/columns%2)?other:shared).first(size);
                };
                auto input=[&](std::size_t id) {
                    require(id>=row && !read.at(id-row));
                    read[id-row]=true;
                    return source(id-row);
                };
                io::ReplicaSamples cache;
                auto plan=cache.plan(files,row,columns,copies,size,input,ast::similarReplica,8);
                auto saved=cache.views();
                require(saved.size()<=512 && saved.size()*size<=(8u<<20));
                for(std::size_t i=1;i<saved.size();++i)require(saved[i-1].position<saved[i].position);
                for(std::size_t i=0;i<n;++i) {
                    auto j=plan.destination(i,columns,copies);
                    require(j<n && !seen[j]);
                    seen[j]=true;
                    if(!read[i])continue;
                    auto p=std::lower_bound(saved.begin(),saved.end(),row+j,
                        [](auto a,auto b){return a.position<b;});
                    require(p!=saved.end() && p->position==row+j && p->data.data()==source(i).data());
                }
            }
        }
    }
}

void partialReplicaReads(unsigned threads) {
    // Four folders share 64 names. A further 32 occur in three folders
    // each. Test both decisions in each bucket, including cached reads
    // that move when a different bucket is accepted.
    for(unsigned mask=0;mask<4;++mask) {
        Tree tree;
        Files files;
        for(unsigned folder=0;folder<4;++folder) {
            fs::path parent("rev"+std::to_string(folder));
            tree.entries.push_back({parent,0,{},true});
            files.emplace_back();
            for(unsigned i=0;i<96;++i) {
                if(i>=64 && i%4==folder)continue;
                const bool shared=mask&(i<64?1:2);
                std::mt19937 rng(47+i+256*(shared?0:folder));
                auto& bytes=files.emplace_back(2048);
                for(auto& b:bytes)b=Byte(rng());
                bytes[67]=Byte(folder);
                tree.entries.push_back({parent/std::to_string(i),bytes.size(),{},false});
            }
        }
        const auto entries=tree.entries;
        std::vector<std::atomic<unsigned>> reads(files.size());
        Vec packed(1<<20);
        io::MemoryOutput out{packed};
        const auto size=tree.encode(out,threads,[&](auto id) {
            require(++reads.at(id)==1);
            return io::View(files.at(id));
        },nullptr);
        for(std::size_t i=0;i<files.size();++i)require(reads[i]==unsigned(!files[i].empty()));
        if(mask==0)require(tree.files[0]==1 && tree.files[1]==2);
        else if(mask&1)require(tree.files[0]==1 && tree.files[1]==90);
        else require(entries[tree.files[0]].relative.filename()==entries[tree.files[1]].relative.filename());
        io::MemoryInput input{io::View(packed).first(size)};
        Tree decoded;
        decoded.read(input,threads);
        require(decoded.files.size()==tree.files.size());
        io::restore(input,decoded.payload,decoded.index,limits,threads,nullptr,
            []{return std::make_unique<TreeDecoder>();},nullptr,decoded.large,nullptr,decoded.ends,
            [&](auto i,U pos,io::View data,bool last) {
                auto id=tree.files.at(i);
                require(decoded.entries.at(decoded.files.at(i)).relative==entries.at(id).relative);
                require(!pos && last && std::ranges::equal(data,files.at(id)));
            },true);
    }
}

void replicaReads(unsigned threads) {
    Tree tree;
    Files files;
    std::mt19937 rng(834);
    // Two equal-sized runs, one similar across folders and one unrelated.
    // The third run has identical samples but changes between them.
    // The fourth alternates shared and folder-specific files.
    for(unsigned folder=0;folder<4;++folder) {
        fs::path parent(std::to_string(folder));
        tree.entries.push_back({parent,0,{},true});
        files.emplace_back();
        for(unsigned i=0;i<96;++i) {
            auto n=2048u-(i%4)*512;
            auto& data=files.emplace_back(n);
            for(auto& b:data)b=Byte(rng());
            if(i%4!=1 && i%8!=7 && folder) {
                data=files[1+i];
                data[77]=Byte(folder);
                if(i%4==2)for(unsigned j=0;j<8;++j)data[64+j*128]=Byte(folder);
            }
            tree.entries.push_back({parent/std::to_string(i),n,{},false});
        }
    }
    std::vector<std::atomic<unsigned>> calls(files.size());
    Vec buffer(1<<20);
    io::MemoryOutput out{buffer};
    auto bytes=tree.encode(out,threads,[&](auto id) {
        require(++calls.at(id)==1);
        return io::View(files.at(id));
    },nullptr);
    for(std::size_t i=0;i<files.size();++i)require(calls[i]==unsigned(!files[i].empty()));
    Tree decoded;
    io::MemoryInput input{io::View(buffer).first(bytes)};
    decoded.read(input,threads);
    require(decoded.files.size()==384 && decoded.files.size()==tree.files.size());
    require(tree.files[1]==98 && tree.files[97]==6 && tree.files[193]==100);
    require(tree.files[288]==4 && tree.files[289]==101);
    require(tree.files[336]==8 && tree.files[337]==16);
    io::restore(input,decoded.payload,decoded.index,limits,threads,nullptr,
        []{return std::make_unique<TreeDecoder>();},nullptr,decoded.large,nullptr,decoded.ends,
        [&](std::size_t i,U pos,io::View data,bool last) {
            auto id=tree.files.at(i);
            require(decoded.entries.at(decoded.files.at(i)).relative==tree.entries.at(id).relative);
            require(!pos && last && data.size()==files[id].size() &&
                    !std::memcmp(data.data(),files[id].data(),data.size()));
        },true);
}

void run(const Files& files,unsigned threads,unsigned pairs,bool regression) {
    std::size_t capacity=1u<<20;
    std::vector<io::Entry> entries;
    for(auto& file:files) {
        const auto extra=(1+file.size()/eng::limit)*64+128;
        require(extra<=Vec().max_size()-capacity && file.size()<=Vec().max_size()-capacity-extra);
        capacity+=file.size()+extra;
        entries.push_back({std::to_string(entries.size()),file.size(),io::Modified(std::chrono::seconds(1)),false});
    }
    Vec buffer(capacity);
    std::vector<U> reference;
    U length=0;
    auto encode=[&](bool direct,io::Data dst) {
        Tree t;
        t.entries=entries;
        io::MemoryOutput memory{dst};
        SerialOutput serial{memory};
        auto get=[&](std::size_t i){return io::View(files.at(i));};
        if(direct)return t.encode(memory,threads,get,nullptr);
        return t.encode(serial,threads,[&](std::size_t i){return io::MemoryInput{get(i)};},nullptr);
    };
    for(unsigned trial=0;trial<=pairs;++trial)for(unsigned j=0;j<2;++j) {
        bool direct=(trial+j)%2!=0;
        if(regression)std::fill(buffer.begin(),buffer.end(),direct?0x69:0x96);
        auto start=Clock::now();
        auto size=encode(direct,buffer);
        auto ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        if(!length)length=size;
        require(size==length && size<=capacity);
        verify(io::View(buffer).first(size),files,threads,reference);
        std::cout<<threads<<','<<trial<<','<<direct<<','<<ms<<','<<size<<std::endl;
    }
    if(regression) {
        auto exact=io::Data(buffer).first(length);
        std::fill(buffer.begin()+length,buffer.end(),Byte(0xd7));
        require(encode(true,exact)==length);
        verify(exact,files,threads,reference);
        require(std::all_of(buffer.begin()+length,buffer.end(),[](auto b){return b==0xd7;}));
        try {(void)encode(true,io::Data(buffer).first(length-1));}
        catch(const std::length_error&) {return;}
        throw std::runtime_error("short output accepted");
    }
}
}

int main(int argc,char** argv) {
    std::cout<<"threads,trial,direct,ms,bytes\n";
    Files files;
    if(argc==1) {
        storedGroups();
        splitOutputViews();
        mixedRecordViews();
        sparseReplicaReads();
        for(auto threads:{1u,16u}) {
            replicaReads(threads);
            partialReplicaReads(threads);
        }
        std::mt19937 rng(806);
        {
            Files periodic(1);
            auto& raw=periodic.front();
            raw.resize(2*limits.raw-1);
            for(auto& b:raw)b=Byte(rng());
            for(std::size_t i=4096;i<limits.raw;++i)raw[i]=raw[i-4096];
            std::copy_n(raw.begin()+limits.raw,eng::limit,raw.begin()+limits.raw+3*eng::limit);
            for(auto threads:{1u,16u})run(periodic,threads,0,true);
        }
        for(unsigned i=0;i<15;++i) {
            auto& f=files.emplace_back(limits.raw/2+2048+i);
            for(auto& b:f)b=Byte(rng());
        }
        files.push_back(files.back());
        files.push_back(files.back());
        files.emplace_back();
        files.emplace_back(2048,37);
        for(auto threads:{1u,16u})run(files,threads,0,true);
        return 0;
    }
    if(argc!=4)return 2;
    for(std::size_t i=0;i<1000;++i) {
        auto name=std::to_string(10000+i).substr(1)+".bin";
        io::File f(fs::path(argv[1])/name,io::File::Mode::read);
        auto n=f.size();
        require(n<=Vec().max_size());
        f.read(0,files.emplace_back(std::size_t(n)));
    }
    auto threads=std::stoul(argv[2]),pairs=std::stoul(argv[3]);
    require(threads && threads<=64 && pairs && pairs<=1000);
    run(files,unsigned(threads),unsigned(pairs),false);
}
