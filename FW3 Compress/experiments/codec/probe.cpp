#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <thread>
#include <vector>
#include <libdeflate.h>
#include <zstd.h>
#include <lz4.h>
#include <brotli/encode.h>
#include <brotli/decode.h>
#include <snappy.h>
#include <lzma.h>
#include <zlib-ng.h>
#include <openzl/openzl.h>
#include <openzl/codecs/zl_lz.h>
#include <lizard_compress.h>
#include <lizard_decompress.h>

using Byte = unsigned char;
using Buffer = std::vector<Byte>;
constexpr size_t block = 1 << 20;

// Predict each aligned word from the preceding word. The decoder reconstructs
// the same table using only earlier output. Tail bytes pass through unchanged.
template<bool decode>
void predict(const Byte* src, Byte* dst, size_t n) {
    uint64_t table[8192]{}, prev = 0;
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        auto& slot = table[(prev * 0x9e3779b97f4a7c15ULL) >> 51];
        uint64_t x;
        memcpy(&x, src + i, 8);
        uint64_t y = x ^ slot;
        memcpy(dst + i, &y, 8);
        prev = slot = decode ? y : x;
    }
    if (i < n) memcpy(dst + i, src + i, n - i);
}

enum Codec { Deflate, Zng, Lz4, Lizard, Snappy, Zstd, OpenZL, Brotli, Xz, Predict };
struct Test { Codec codec; int level; const char* name; };
constexpr Test tests[]{
    {Deflate,1,"deflate1"}, {Deflate,6,"deflate6"}, {Zng,1,"zlib-ng1"},
    {Lz4,1,"lz4"}, {Lizard,10,"lizard10"}, {Snappy,0,"snappy"},
    {Zstd,1,"zstd1"}, {Zstd,3,"zstd3"}, {Predict,1,"fw3-predict-zstd1"},
    {OpenZL,1,"openzl-lz1"}, {Brotli,4,"brotli4"}, {Xz,1,"xz1"}
};

// Returns zero on failure. The benchmark accepts nonempty blocks only.
size_t run(Test t, bool enc, const Byte* in, size_t n, Byte* out, size_t cap) {
    auto s = reinterpret_cast<const char*>(in);
    auto d = reinterpret_cast<char*>(out);
    size_t len = cap;
    switch(t.codec) {
    case Deflate:
        if (enc) {
            auto c = libdeflate_alloc_compressor(t.level);
            if (!c) return 0;
            len = libdeflate_deflate_compress(c,in,n,out,cap);
            libdeflate_free_compressor(c);
            return len;
        } else {
            auto c = libdeflate_alloc_decompressor();
            if (!c) return 0;
            size_t used = 0;
            auto e = libdeflate_deflate_decompress_ex(c,in,n,out,cap,&used,&len);
            libdeflate_free_decompressor(c);
            return !e && used == n ? len : 0;
        }
    case Zng:
        return (enc ? zng_compress2(out,&len,in,n,t.level) : zng_uncompress(out,&len,in,n)) == Z_OK ? len : 0;
    case Lz4: case Lizard: {
        int k = t.codec == Lz4 ?
            (enc ? LZ4_compress_default(s,d,int(n),int(cap)) : LZ4_decompress_safe(s,d,int(n),int(cap))) :
            (enc ? Lizard_compress(s,d,int(n),int(cap),t.level) : Lizard_decompress_safe(s,d,int(n),int(cap)));
        return k > 0 ? k : 0;
    }
    case Snappy:
        if (enc) {
            if (snappy::MaxCompressedLength(n) > cap) return 0;
            snappy::RawCompress(s,n,d,&len);
            return len;
        }
        return snappy::GetUncompressedLength(s,n,&len) && len == cap && snappy::RawUncompress(s,n,d) ? len : 0;
    case Zstd: case Predict: {
        Buffer tmp;
        if (t.codec == Predict) {
            tmp.resize(enc ? n : cap);
            if (enc) { predict<false>(in,tmp.data(),n); in = tmp.data(); }
        }
        len = enc ? ZSTD_compress(out,cap,in,n,t.level) :
                    ZSTD_decompress(tmp.empty() ? out : tmp.data(),cap,in,n);
        if (ZSTD_isError(len)) return 0;
        if (!enc && !tmp.empty() && len == cap) predict<true>(tmp.data(),out,len);
        return len;
    }
    case OpenZL: {
        auto value = [](ZL_Report r) { return ZL_isError(r) ? size_t(0) : ZL_validResult(r); };
        if (!enc) return value(ZL_decompress(out,cap,in,n));
        auto c = ZL_CCtx_create();
        if (!c) return 0;
        auto graph = ZL_Compressor_create();
        bool ok = graph && !ZL_isError(ZL_CCtx_setParameter(c,ZL_CParam_formatVersion,ZL_MAX_FORMAT_VERSION))
               && !ZL_isError(ZL_CCtx_setParameter(c,ZL_CParam_compressionLevel,t.level))
               && !ZL_isError(ZL_Compressor_selectStartingGraphID(graph,ZL_GRAPH_LZ))
               && !ZL_isError(ZL_CCtx_refCompressor(c,graph));
        len = 0;
        if (ok) {
            auto report = ZL_CCtx_compress(c,out,cap,in,n);
            if (ZL_isError(report)) fprintf(stderr,"%s\n",ZL_CCtx_getErrorContextString(c,report));
            len = value(report);
        }
        ZL_CCtx_free(c);
        if (graph) ZL_Compressor_free(graph);
        return len;
    }
    case Brotli:
        if (enc) return BrotliEncoderCompress(t.level,20,BROTLI_MODE_GENERIC,n,in,&len,out) ? len : 0;
        return BrotliDecoderDecompress(n,in,&len,out) == BROTLI_DECODER_RESULT_SUCCESS ? len : 0;
    case Xz: {
        len = 0;
        uint64_t limit = 64 << 20;
        size_t pos = 0;
        if (enc) return lzma_easy_buffer_encode(t.level,LZMA_CHECK_CRC32,nullptr,in,n,out,&len,cap) == LZMA_OK ? len : 0;
        return lzma_stream_buffer_decode(&limit,0,nullptr,in,&pos,n,out,&len,cap) == LZMA_OK && pos == n ? len : 0;
    }
    }
    return 0;
}

struct Frame {
    Buffer data = Buffer(2 * block);
    size_t size = 0;
    uint32_t crc = 0;
    bool unpack(Test t, Byte* dst, size_t n) const {
        return size && size <= data.size() && n && n <= block &&
            run(t,false,data.data(),size,dst,n) == n && libdeflate_crc32(0,dst,n) == crc;
    }
};

int main(int argc,char** argv) {
    if (argc < 2) return 2;
    puts("input,codec,trial,bytes,packed,encode_ms,decode_ms");
    for (int arg = 1; arg < argc; ++arg) {
        std::ifstream file(argv[arg],std::ios::binary | std::ios::ate);
        if (!file || file.tellg() <= 0 || file.tellg() > 256*1024*1024) return 2;
        Buffer src(size_t(file.tellg())), dst(src.size());
        if (!file.seekg(0).read(reinterpret_cast<char*>(src.data()),src.size())) return 2;
        std::vector<Frame> frames((src.size()+block-1)/block);
        for (int trial = 0; trial <= 3; ++trial) for (size_t j = 0; j < std::size(tests); ++j) {
            auto t = tests[(j + trial * 5) % std::size(tests)];
            auto time = [&](bool enc) {
                std::atomic_size_t next{};
                auto start = std::chrono::steady_clock::now();
                std::vector<std::jthread> workers;
                for (size_t k = 0; k < std::min<size_t>(8,frames.size()); ++k)
                    workers.emplace_back([&] {
                        for (;;) {
                            size_t i = next++;
                            if (i >= frames.size()) break;
                            auto& f = frames[i];
                            size_t p = i * block, n = std::min(block,src.size()-p);
                            if (enc) {
                                f.crc = libdeflate_crc32(0,src.data()+p,n);
                                f.size = run(t,true,src.data()+p,n,f.data.data(),f.data.size());
                                if (!f.size || f.size > f.data.size()) { fprintf(stderr,"encode %s\n",t.name); std::abort(); }
                            } else if (!f.unpack(t,dst.data()+p,n)) { fprintf(stderr,"decode %s\n",t.name); std::abort(); }
                        }
                    });
                workers.clear();
                return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            };
            double a = time(true);
            std::fill(dst.begin(),dst.end(),0);
            double b = time(false);
            if (src != dst) return 3;
            size_t packed = 0;
            for (auto& f : frames) packed += f.size;
            if (!trial) {
                auto& f = frames.front();
                auto n = std::min(block,src.size());
                f.crc ^= 1;
                if (f.unpack(t,dst.data(),n)) return 4;
                f.crc ^= 1;
                f.data[f.size/2] ^= 1;
                if (f.unpack(t,dst.data(),n) && memcmp(src.data(),dst.data(),n)) return 5;
                f.data[f.size/2] ^= 1;
                --f.size;
                if (f.unpack(t,dst.data(),n)) return 6;
            } else {
                printf("%s,%s,%d,%zu,%zu,%.3f,%.3f\n",argv[arg],t.name,trial,src.size(),packed,a,b);
                fflush(stdout);
            }
        }
    }
}


