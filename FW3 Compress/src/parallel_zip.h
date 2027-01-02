#pragma once
#include <array>
#include <bcrypt.h>
#pragma comment(lib,"bcrypt.lib")

extern "C" size_t LIBDEFLATEAPI fw3_deflate_chunk(libdeflate_compressor*,const void*,size_t,size_t,int,void*,size_t);

namespace parallel_zip {
constexpr size_t chunkBytes=2u<<20, historyBytes=32768;
struct Input {fs::path path; string name; uint64_t size; uint64_t modified;};

static uint64_t buffered_bytes(size_t bytes) {
    return max<size_t>(bytes,1)+(compressionLevel && bytes?libdeflate_deflate_compress_bound(nullptr,bytes):0);
}

static void read_at(HANDLE file,uint64_t offset,void* data,DWORD size) {
    DWORD got=0;
    if(cancelled())fail("Cancelled");
    // Synchronous handle with explicit per-request offsets, including history.
    OVERLAPPED position{};
    position.Offset=static_cast<DWORD>(offset);
    position.OffsetHigh=static_cast<DWORD>(offset>>32);
    if(!ReadFile(file,data,size,&got,&position) || got!=size)fail("Input read failed");
}
static void open_input(const Input& input,Handle& f) {
    f.h=CreateFileW(input.path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
    BY_HANDLE_FILE_INFORMATION info{};
    if(f.h==INVALID_HANDLE_VALUE || GetFileType(f.h)!=FILE_TYPE_DISK || !GetFileInformationByHandle(f.h,&info)
        || (info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))
        || ((uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow)!=input.size || file_ticks(info.ftLastWriteTime)!=input.modified)
        throw PathError("Input changed",L"입력 파일을 확인할 수 없습니다.",input.path);
}
using Digest=array<unsigned char,32>;
static Digest sha256(HANDLE file,uint64_t length) {
    struct Hash {BCRYPT_HASH_HANDLE h=nullptr;~Hash(){if(h)BCryptDestroyHash(h);}} hash;
    if(BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE,&hash.h,nullptr,0,nullptr,0,0)<0)fail("Cannot initialize SHA-256");
    vector<unsigned char> buffer(1<<20);
    for(uint64_t offset=0;offset<length;) {
        DWORD n=static_cast<DWORD>(min<uint64_t>(length-offset,buffer.size()));
        read_at(file,offset,buffer.data(),n);
        if(BCryptHashData(hash.h,buffer.data(),n,0)<0)fail("SHA-256 failed");
        offset+=n;
    }
    Digest digest{};
    if(BCryptFinishHash(hash.h,digest.data(),static_cast<ULONG>(digest.size()),0)<0)fail("SHA-256 failed");
    return digest;
}

struct Payload {uint64_t offset=0,size=0;uint32_t crc=0;bool deflated=false;};
struct Sink {
    mz_zip_archive& zip;
    Payload& payload;
    void append(const void* bytes,size_t size) {
        if(cancelled())fail("Cancelled");
        if(zip.m_pWrite(zip.m_pIO_opaque,payload.offset+payload.size,bytes,size)!=size)fail("ZIP write failed");
        payload.size+=size;
    }
};
// miniz owns the local header, ZIP64 descriptor and central directory.
template<class Emit>
static Payload add(mz_zip_archive& zip,const Input& input,bool deflate,Emit emit, vector<uint32_t>* index=nullptr) {
    ZipTimestamp date(input.modified);
    vector<uint32_t> central;
    if(index) {
        central.assign(date.extra.begin(),date.extra.end());
        central.resize(central.size()+index->size());
    }
    struct Context {Emit& emit;const vector<uint32_t>* index;vector<uint32_t>& central;Payload payload;exception_ptr error;};
    Context context{emit,index,central};
    auto callback=[](void* opaque,mz_zip_archive* archive,mz_uint64 offset,mz_uint64* bytes,mz_uint32* crc)->mz_bool {
        auto& ctx=*static_cast<Context*>(opaque);
        try {
            ctx.payload.offset=offset;
            Sink sink{*archive,ctx.payload};
            ctx.emit(sink);
            if(ctx.index)copy(ctx.index->begin(),ctx.index->end(),ctx.central.end()-ctx.index->size());
            *bytes=ctx.payload.size;*crc=ctx.payload.crc;
            return MZ_TRUE;
        } catch(...) {ctx.error=current_exception();return MZ_FALSE;}
    };
    // Reserve ZIP64 sizes even if stored-block overhead takes a near-4-GiB
    // entry across the 32-bit boundary (handled by the generated writer).
    if(!fw3_zip_add_generated(&zip,input.name.c_str(),input.size,deflate,callback,&context,&date.dos,
        date.bytes(),date.size,index?reinterpret_cast<const char*>(central.data()):date.bytes(),
        index?static_cast<unsigned>(central.size()*sizeof(uint32_t)):date.size)) {
        if(context.error)rethrow_exception(context.error);
        fail("Cannot write ZIP member");
    }
    context.payload.deflated=deflate;
    return context.payload;
}
using Codec=unique_ptr<libdeflate_compressor,decltype(&libdeflate_free_compressor)>;
static Codec codec(unsigned level) {
    Codec c(libdeflate_alloc_compressor(level),libdeflate_free_compressor);
    if(!c)fail("Cannot allocate compressor");
    return c;
}
struct Chunk {
    unique_ptr<unsigned char[]> input,packed;
    Codec encoder{nullptr,libdeflate_free_compressor},probe{nullptr,libdeflate_free_compressor};
    size_t prefix=0,length=0,packedSize=0;
    uint32_t crc=0;
    bool store=false,last=false;
    const unsigned char* data() const {return input.get()+prefix;}
};
static void emit_stored_blocks(Sink& sink,const Chunk& c) {
    for(size_t pos=0;pos<c.length;) {
        uint16_t n=static_cast<uint16_t>(min<size_t>(65535,c.length-pos)),inv=static_cast<uint16_t>(~n);
        unsigned char header[]={static_cast<unsigned char>(c.last && pos+n==c.length),
            static_cast<unsigned char>(n),static_cast<unsigned char>(n>>8),
            static_cast<unsigned char>(inv),static_cast<unsigned char>(inv>>8)};
        sink.append(header,sizeof(header));sink.append(c.data()+pos,n);pos+=n;
    }
}
constexpr DWORD chunkProbeBytes=16*1024;
template<class Sample>
static bool store_chunk(size_t bytes,libdeflate_compressor* probe,Sample sample) {
    if(bytes<chunkProbeBytes)return false;
    unsigned char packed[chunkProbeBytes-chunkProbeBytes/100-1];
    for(unsigned point=0;point<3;++point) {
        if(cancelled())fail("Cancelled");
        const auto* p=sample((bytes-chunkProbeBytes)*point/2);
        if(!fw3_literal_sample(probe,p,chunkProbeBytes) && libdeflate_deflate_compress(probe,p,
                                      chunkProbeBytes,packed,sizeof(packed)))return false;
    }
    return true;
}

static Payload encode(mz_zip_archive& zip,const Input& input,HANDLE file,unsigned threads,uint64_t budget) {
    const size_t count=static_cast<size_t>((input.size-1)/chunkBytes+1);
    // A ZIP member needs its method before the header is emitted. Once it is
    // known to be DEFLATE, sample further chunks from the encoder's input buffers.
    size_t firstDeflated=count;
    if(compressionLevel) {
        const auto probe=codec(1);
        unsigned char sample[chunkProbeBytes];
        unsigned char boundary[2*chunkProbeBytes];
        uint64_t nextHead=UINT64_MAX;
        for(size_t i=0;i<count;++i) {
            const uint64_t offset=i*uint64_t(chunkBytes);
            const auto size=static_cast<size_t>(min<uint64_t>(chunkBytes,input.size-offset));
            if(!store_chunk(size,probe.get(),[&](size_t relative){
                if(!relative && nextHead==offset)return boundary+chunkProbeBytes;
                if(relative==size-chunkProbeBytes && input.size-offset-size>=chunkProbeBytes) {
                    // The end sample and the next chunk's first sample are adjacent.
                    read_at(file,offset+relative,boundary,sizeof(boundary));
                    nextHead=offset+size;
                    return boundary;
                }
                read_at(file,offset+relative,sample,chunkProbeBytes);
                return sample;
            })) {
                firstDeflated=i;
                break;
            }
        }
    }
    const bool allStored=firstDeflated==count;
    const size_t groups=(count+3)/4;
    vector<uint32_t> index;
    if(!allStored && input.size>=(32ull<<20) && groups<=16000) {
        index.resize(2+groups);
        index[0]=0xf3c1u | (static_cast<uint32_t>((index.size()-1)*4)<<16);
        index[1]=0x31495746; // FWI1: one compressed length per 8 MiB restart group.
    }
    uint64_t groupStart=0;
    return add(zip,input,!allStored,[&](Sink& sink){
        const auto inputCapacity=static_cast<size_t>(min<uint64_t>(input.size,chunkBytes));
        const auto packedCapacity=libdeflate_deflate_compress_bound(nullptr,inputCapacity)+8;
        const size_t laneBytes=inputCapacity+historyBytes+packedCapacity;
        const auto storedLanes=input.size>=(32ull<<20)?2u:1u;
        const size_t lanes=min<size_t>({count,threads,allStored?storedLanes:(compressionLevel==1?32u:8u),
            static_cast<size_t>(budget/(allStored?inputCapacity:laneBytes))});
        vector<Chunk> batch(lanes);

        ordered_blocks(count,lanes,[&](size_t i,size_t lane) {
            Chunk& c=batch[lane];
            uint64_t offset=i*uint64_t(chunkBytes);
            c.store=i<firstDeflated;c.last=i+1==count;
            c.prefix=compressionLevel==1 && offset && !c.store && (index.empty() || i%4!=0)?historyBytes:0;
            c.length=static_cast<size_t>(min<uint64_t>(chunkBytes,input.size-offset));
            if(!c.input)c.input=make_unique_for_overwrite<unsigned char[]>(inputCapacity+(allStored?0:historyBytes));
            const auto bytes=static_cast<DWORD>(c.prefix+c.length);
            read_at(file,offset-c.prefix,c.input.get(),bytes);
            c.crc=libdeflate_crc32(0,c.data(),c.length);
            if(!allStored && i>firstDeflated) {
                auto& samplingCodec=compressionLevel==1?c.encoder:c.probe;
                if(!samplingCodec)samplingCodec=codec(1);
                c.store=store_chunk(c.length,samplingCodec.get(),[&](size_t relative){return c.data()+relative;});
            }
            if(compressionLevel>1 && c.length<=55)c.store=true;
            if(c.store)return;
            if(!c.encoder)c.encoder=codec(compressionLevel);
            if(!c.packed)c.packed=make_unique_for_overwrite<unsigned char[]>(packedCapacity);
            c.packedSize=fw3_deflate_chunk(c.encoder.get(),c.data(),c.length,c.prefix,c.last,
                                         c.packed.get(),packedCapacity);
            if(!c.packedSize)fail("Chunk compression failed");
            if(c.packedSize>=c.length)c.store=true;
        },[&](size_t i,size_t lane) {
            const Chunk& c=batch[lane];
            sink.payload.crc=join_zip_crc(sink.payload.crc,c.crc,c.length);
            if(allStored)sink.append(c.data(),c.length);
            else if(c.store)emit_stored_blocks(sink,c);
            else sink.append(c.packed.get(),c.packedSize);
            if(!index.empty() && (i%4==3 || c.last)) {
                index[2+i/4]=static_cast<uint32_t>(sink.payload.size-groupStart);
                groupStart=sink.payload.size;
            }
            advance(c.length);
        });
    },index.empty()?nullptr:&index);
}
static void reuse(mz_zip_archive& zip,ZipOutput& writer,const Input& input,const Payload& source) {
    if(!writer.flush())fail("Cannot flush ZIP payload");
    add(zip,input,source.deflated,[&](Sink& sink){
        vector<unsigned char> buffer(static_cast<size_t>(min<uint64_t>(source.size,1<<20)));
        for(uint64_t pos=0;pos<source.size;) {
            DWORD n=static_cast<DWORD>(min<uint64_t>(source.size-pos,buffer.size()));
            read_at(writer.file,source.offset+pos,buffer.data(),n);
            sink.append(buffer.data(),n);pos+=n;
        }
        sink.payload.crc=source.crc;
    });
    advance(input.size);
}

static void process(vector<Input>& files,mz_zip_archive& zip,ZipOutput& writer,unsigned threads,uint64_t budget) {
    constexpr uint64_t parallelMinimum=32ull<<20,duplicateMinimum=1ull<<20;
    map<uint64_t,unsigned> sizes;
    for(auto& f:files)if(f.size>=duplicateMinimum)++sizes[f.size];
    if(sizes.empty())return;
    using SampleKey=pair<uint64_t,uint32_t>;
    vector<SampleKey> keys(files.size());
    map<SampleKey,unsigned> candidates;
    for(size_t i=0;i<files.size();i++) {
        const auto& f=files[i];
        if(f.size<duplicateMinimum || sizes[f.size]<2)continue;
        Handle handle;open_input(f,handle);
        unsigned char data[4096];uint32_t crc=0;
        for(uint64_t offset:{uint64_t(0),f.size/2,f.size-sizeof(data)}) {
            read_at(handle.h,offset,data,sizeof(data));crc=libdeflate_crc32(crc,data,sizeof(data));
        }
        keys[i]={f.size,crc};++candidates[keys[i]];
    }
    map<pair<uint64_t,Digest>,Payload> encoded;
    vector<Input> remaining;
    vector<size_t> todo;
    // Compress independent medium files concurrently when they can fill the pool.
    constexpr uint64_t mediumLimit=64ull<<20;
    auto duplicate=[&](size_t i){return keys[i].first && candidates.at(keys[i])>1;};
    size_t independent=0;
    for(size_t i=0;i<files.size();++i)
        if(files[i].size>=parallelMinimum && files[i].size<=mediumLimit && !duplicate(i))++independent;
    const bool parallelFiles=threads>1 && independent>=4;
    for(size_t i=0;i<files.size();i++) {
        const auto size=files[i].size;
        const bool chunked=size>mediumLimit || (size>=parallelMinimum && !parallelFiles) ||
            buffered_bytes(static_cast<size_t>(size))>budget;
        if(chunked || duplicate(i))todo.push_back(i);
        else remaining.push_back(move(files[i]));
    }
    // Verify candidate contents on the same read-locked handles used to
    // encode them. Bound handle count and hash scratch space independently.
    constexpr size_t batchSize=8;
    for(size_t start=0;start<todo.size();start+=batchSize) {
        const size_t n=min(batchSize,todo.size()-start);
        Handle handles[batchSize];Digest digests[batchSize];bool candidate[batchSize]{};
        vector<size_t> hashes;
        for(size_t j=0;j<n;j++) {
            size_t i=todo[start+j];
            open_input(files[i],handles[j]);
            candidate[j]=keys[i].first && candidates[keys[i]]>1;
            if(candidate[j])hashes.push_back(j);
        }
        atomic<size_t> next{0};exception_ptr error;mutex errorLock;
        auto hashWorker=[&]{
            try {
                for(size_t k;(k=next.fetch_add(1))<hashes.size();) {
                    size_t j=hashes[k];
                    digests[j]=sha256(handles[j].h,files[todo[start+j]].size);
                }
            }catch(...){lock_guard<mutex> guard(errorLock);error=current_exception();}
        };
        run_file_workers(threads,hashes.size(),hashWorker);
        if(error)rethrow_exception(error);
        for(size_t j=0;j<n;j++) {
            const auto& f=files[todo[start+j]];
            if(candidate[j]) {
                auto key=make_pair(f.size,digests[j]);
                auto found=encoded.find(key);
                if(found!=encoded.end()){reuse(zip,writer,f,found->second);continue;}
                encoded.emplace(key,encode(zip,f,handles[j].h,threads,budget));
            }else encode(zip,f,handles[j].h,threads,budget);
        }
    }
    files=move(remaining);
}
}
