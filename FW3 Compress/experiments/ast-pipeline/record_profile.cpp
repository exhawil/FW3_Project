// Attribute work to independently encoded records, including the final short record.
// This diagnostic includes timers inside the codecs. It is not a throughput test.
#include "../../AST/Gen2/src/ast/codec.hpp"
#include "../ast-engine/probe.hpp"
#include <atomic>
#include <barrier>
#include <fstream>
#include <string_view>
#include <thread>
#include <vector>

using Buffer=std::vector<Byte>;
using namespace astprobe;
struct Record {
    Buffer frame;
    U expected{},start{},end{};
    size_t worker{};
    Data data{};
};
int main(int argc,char** argv) {
    const bool encode=argc==3 && std::string_view(argv[2])=="--encode";
    if(argc!=2 && !encode)return 1;
    std::ifstream file(argv[1],std::ios::binary|std::ios::ate);
    if(!file || file.tellg()<=0)return 2;
    Buffer input(static_cast<size_t>(file.tellg())),out(input.size());
    if(!file.seekg(0).read(reinterpret_cast<char*>(input.data()),input.size()))return 3;
    constexpr size_t unit=4*eng::limit;
    std::vector<Record> records(1+(input.size()-1)/unit);
    auto size=[&](size_t i){return std::min(unit,input.size()-i*unit);};
    Encoder encoder;
    if(encode)std::puts("record,raw,packed,wall_us,engine_us,search_us,entropy_us,literals_us,external_us,tag_us,digest_us,store,match,fast_entropy,entropy,lz4,compact,balanced,fast_code,sparse");
    for(size_t i=0;i<records.size();++i) {
        auto& r=records[i];
        r.frame.resize(unit+65536);
        if(encode)current=&r.data;
        const auto begin=now();
        auto [bytes,hash]=encoder(io::View(input).subspan(i*unit,size(i)),0,r.frame);
        const auto elapsed=now()-begin;
        current=nullptr;
        r.frame.resize(bytes);
        r.expected=hash;
        if(encode) {
            std::printf("%zu,%zu,%zu,%.2f",i,size(i),bytes+8,elapsed/1e3);
            for(auto k:{engine,sequences,entropy,literals,external,tag,digest})
                std::printf(",%.2f",r.data.rows[k].ns/1e3);
            for(unsigned k=0;k<9;++k)
                std::printf(",%llu",static_cast<unsigned long long>(r.data.rows[recipe0+k].bytes));
            std::puts("");
        }
    }
    if(encode) {
        Decoder decoder;
        for(size_t i=0;i<records.size();++i)
            decoder(io::Data(out).subspan(i*unit,size(i)),0,records[i].frame,records[i].expected);
        return out==input?0:4;
    }
    std::puts("workers,worker,record,raw,packed,start_us,end_us,wall_us,engine_us,sequence_us,literals_us,tables_us,tag_us,digest_us,outer_us,store,match,zstd,lz4");
    for(unsigned workers:{1,20}) {
        std::atomic<size_t> next{};
        std::barrier ready(workers+1);
        std::fill(out.begin(),out.end(),0);
        std::vector<std::jthread> pool;
        for(unsigned w=0;w<workers;++w)pool.emplace_back([&,w] {
            Decoder decoder;
            ready.arrive_and_wait();
            for(size_t i;(i=next.fetch_add(1,std::memory_order_relaxed))<records.size();) {
                auto& r=records[i];
                r.worker=w;
                r.data={};
                current=&r.data;
                r.start=now();
                decoder(io::Data(out).subspan(i*unit,size(i)),0,r.frame,r.expected);
                r.end=now();
                current=nullptr;
            }
        });
        auto origin=now();
        ready.arrive_and_wait();
        pool.clear();
        if(out!=input)return 4;
        for(size_t i=0;i<records.size();++i) {
            const auto& r=records[i];
            std::printf("%u,%zu,%zu,%zu,%zu,%.2f,%.2f,%.2f",workers,r.worker,i,size(i),r.frame.size()+8,
                        (r.start-origin)/1e3,(r.end-origin)/1e3,(r.end-r.start)/1e3);
            for(auto k:{engine,execute,decodeLiterals,tables,tag,digest,outerDigest})
                std::printf(",%.2f",r.data.rows[k].ns/1e3);
            for(unsigned k=0;k<4;++k)std::printf(",%llu",static_cast<unsigned long long>(r.data.rows[method0+k].bytes));
            std::puts("");
        }
    }
}
