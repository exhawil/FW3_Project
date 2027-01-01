#include "../../AST/Gen2/src/ast/core.hpp"
#include <charconv>

// Private benchmark. Use the real queue, including frame borrowing and
// per-file write ordering. Only replace the archive and output storage.
namespace {
using NS=std::chrono::nanoseconds;
using Counter=std::atomic<long long>;
struct Counters {
    Counter decode{},gap{},copy{},borrowed{};
};
long long elapsed(Clock::time_point start,Clock::time_point end=Clock::now()) {
    return std::chrono::duration_cast<NS>(end-start).count();
}
// For multiple large files decoding and the first sink call for a piece
// happen on the same lane. A single file can use a separate consumer.
thread_local Clock::time_point decoded;
struct Probe {
    TreeDecoder decoder;
    Counters& stats;
    explicit Probe(Counters& s):stats(s) {}
    auto storedGroup(io::View data,std::span<const io::Record> records,std::size_t raw) {
        auto start=Clock::now();
        auto result=decoder.storedGroup(data,records,raw);
        stats.decode.fetch_add(elapsed(start),std::memory_order_relaxed);
        if(result)stats.borrowed.fetch_add(raw,std::memory_order_relaxed);
        return result;
    }
    auto borrow(io::View bytes,io::Data raw,U digest,bool mixed) {
        auto start=Clock::now();
        auto result=decoder.borrow(bytes,raw,digest,mixed);
        decoded=Clock::now();
        stats.decode.fetch_add(elapsed(start,decoded),std::memory_order_relaxed);
        std::less<const Byte*> less;
        for(auto view:result)if(!less(view.data(),bytes.data()) &&
                                less(view.data(),bytes.data()+bytes.size()))
            stats.borrowed.fetch_add(view.size(),std::memory_order_relaxed);
        return result;
    }
    void operator()(io::Data window,std::size_t offset,io::View bytes,U digest) {
        auto start=Clock::now();
        decoder(window,offset,bytes,digest);
        decoded=Clock::now();
        stats.decode.fetch_add(elapsed(start,decoded),std::memory_order_relaxed);
    }
};
unsigned number(const fs::path& arg) {
    auto text=arg.string();
    unsigned value=0;
    auto end=text.data()+text.size();
    auto result=std::from_chars(text.data(),end,value);
    if(result.ec!=std::errc{} || result.ptr!=end || !value)throw std::invalid_argument("expected a positive integer");
    return value;
}
void profile(const fs::path& path,unsigned threads,unsigned iterations) {
    io::File file(path,io::File::Mode::read);
    Tree tree;
    tree.read(file);
    io::DirectoryPlan dirs(tree.entries);
    require(file.size()<=Vec().max_size());
    Vec packed(file.size());
    file.read(0,packed);
    file.close();
    std::vector<std::size_t> offsets{0};
    for(auto id:tree.files) {
        auto n=tree.entries[id].size;
        require(n<=Vec().max_size()-offsets.back());
        offsets.push_back(offsets.back()+std::size_t(n));
    }
    Vec output(offsets.back());
    std::vector<std::size_t> cursor(tree.files.size());
    std::vector<unsigned char> finished(tree.files.size());
    U reference=0;
    std::cout<<"threads,trial,wall_ms,read_sum_ms,decode_sum_ms,first_sink_gap_sum_ms,copy_sum_ms,borrowed_bytes,bytes,digest\n";
    for(unsigned t=0;;++t) {
        std::fill(cursor.begin(),cursor.end(),0);
        std::fill(finished.begin(),finished.end(),0);
        Counters stats;
        io::MemoryInput input{packed};
        const auto begin=Clock::now();
        io::restore(input,tree.payload,tree.index,limits,threads,nullptr,
            [&]{return std::make_unique<Probe>(stats);},nullptr,tree.large,
            [&](std::size_t i){return dirs.parentId(tree.files.at(i));},tree.ends,
            [&](std::size_t i,U pos,io::View data,bool last) {
                auto now=Clock::now();
                if(tree.large.size()>1 && i<tree.large.size() && decoded!=Clock::time_point{}) {
                    stats.gap.fetch_add(elapsed(decoded,now),std::memory_order_relaxed);
                    decoded={};
                }
                auto& at=cursor.at(i);
                auto n=offsets[i+1]-offsets[i];
                require(!finished[i] && pos==at && data.size()<=n-at && last==(at+data.size()==n));
                auto copy=Clock::now();
                if(!data.empty())std::memcpy(output.data()+offsets[i]+at,data.data(),data.size());
                stats.copy.fetch_add(elapsed(copy),std::memory_order_relaxed);
                at+=data.size();
                finished[i]=last;
            },true);
        auto wall=elapsed(begin);
        for(auto flag:finished)require(flag!=0);
        auto digest=Engine::digest(output);
        if(!t)reference=digest;
        require(reference==digest);
        // Preserve the input-copy column for comparisons with buffered runs.
        std::cout<<threads<<','<<t<<','<<wall/1e6<<",0,"
                 <<stats.decode.load()/1e6<<',';
        if(tree.large.size()>1)std::cout<<stats.gap.load()/1e6;
        std::cout<<','<<stats.copy.load()/1e6<<','<<stats.borrowed.load()<<','
                 <<output.size()<<','<<digest<<std::endl;
        if(t==iterations)break;
    }
}
}
#ifdef _WIN32
int wmain(int argc,wchar_t** argv) try {
#else
int main(int argc,char** argv) try {
#endif
    if(argc!=4) {
        std::puts("ast_restore_profile <archive.ast> <threads> <iterations>\n"
                  "Trusted test archives only. Holds packed and raw data in memory. Trial 0 warms up.");
        return argc==2 && fs::path(argv[1])=="--help"?0:2;
    }
    profile(argv[1],number(argv[2]),number(argv[3]));
    return 0;
} catch(const std::exception& e) {std::cerr<<e.what()<<std::endl;return 1;}
