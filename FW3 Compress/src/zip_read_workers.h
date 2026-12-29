#pragma once
#include <bit>

extern "C" libdeflate_result LIBDEFLATEAPI fw3_decompress_restart_fragment(
    libdeflate_decompressor*,const void*,size_t,void*,size_t);

static constexpr size_t zipRestartSpan=8u<<20;

// A central-only extra field. Ordinary ZIP readers decode the stream serially.
static vector<uint64_t> zip_restart_offsets(const Mapping& m,const mz_zip_archive& zip,
                                            uint64_t centralOffset,uint64_t size,uint64_t packedSize) {
    if(size<=zipRestartSpan)return {};
    const uint64_t groups=1+(size-1)/zipRestartSpan;
    if(groups>16000)return {};
    const uint64_t base=zip.m_central_directory_file_ofs;
    if(base>m.size || centralOffset>m.size-base)return {};
    const size_t pos=static_cast<size_t>(base+centralOffset);
    if(m.size-pos<46)return {};
    const auto* h=m.data+pos;
    size_t start=46u+u16(h+28),length=u16(h+30);
    if(start>m.size-pos || length>m.size-pos-start)return {};
    const auto* field=h+start;
    vector<uint64_t> offsets;
    while(length>=4) {
        const size_t bytes=u16(field+2);
        if(bytes+4>length)return {};
        if(u16(field)==0xf3c1 && bytes==4+4*groups && u32(field+4)==0x31495746) {
            offsets.reserve(static_cast<size_t>(groups)+1);
            offsets.push_back(0);
            for(size_t i=0;i<groups;i++) {
                const auto packed=u32(field+8+4*i);
                if(!packed || packed>zipRestartSpan+65536 || packed>packedSize-offsets.back())return {};
                offsets.push_back(offsets.back()+packed);
            }
            break;
        }
        field+=bytes+4;length-=bytes+4;
    }
    if(offsets.empty() || offsets.back()!=packedSize)return {};
    return offsets;
}

static bool decode_zip_restart_group(libdeflate_decompressor* decoder,const unsigned char* data,size_t size,
                                     span<unsigned char> output,bool last) {
    if(!last)return fw3_decompress_restart_fragment(decoder,data,size,output.data(),output.size())==LIBDEFLATE_SUCCESS;
    size_t actual=0,consumed=0;
    return libdeflate_deflate_decompress_ex(decoder,data,size,output.data(),output.size(),&consumed,&actual)==LIBDEFLATE_SUCCESS &&
        actual==output.size() && consumed==size;
}

using RestartDecoder=unique_ptr<libdeflate_decompressor,decltype(&libdeflate_free_decompressor)>;

// The difference between two CRC seeds is independent of the bytes processed.
// Shift the preceding CRC by the next fragment's length, then XOR in its CRC.
using ZipCrcOperator=array<uint32_t,32>;
static constexpr uint32_t apply_zip_crc_operator(const ZipCrcOperator& op,uint32_t crc) {
    uint32_t result=0;
    for(unsigned bit=0;crc;crc>>=1,++bit)if(crc&1)result^=op[bit];
    return result;
}

static uint32_t join_zip_crc(uint32_t left,uint32_t right,size_t bytes) {
    static constexpr auto powers=[] {
        array<ZipCrcOperator,std::bit_width(zipRestartSpan)> result{};
        for(unsigned bit=0;bit<32;++bit) {
            uint32_t basis=uint32_t(1)<<bit;
            for(unsigned i=0;i<8;++i)basis=(basis>>1)^((basis&1)?0xedb88320u:0);
            result[0][bit]=basis;
        }
        for(unsigned n=1;n<result.size();++n)
            for(unsigned bit=0;bit<32;++bit)
                result[n][bit]=apply_zip_crc_operator(result[n-1],result[n-1][bit]);
        return result;
    }();
    for(unsigned bit=0;bytes;bytes>>=1,++bit)
        if(bytes&1)left=apply_zip_crc_operator(powers[bit],left);
    return left^right;
}

static void extract_windowed_store(const Mapping& m,const Entry& entry,const fs::path& dest,bool pipeline=false) {
    if(entry.packedSize!=entry.size)fail("Invalid stored entry");
    const auto granularity=mapping_granularity();
    const auto window=max(storeWindow,granularity);
    const auto first=static_cast<size_t>(min<uint64_t>(entry.size,window-entry.offset%granularity));
    const auto count=static_cast<size_t>(1+(entry.size-first+window-1)/window);
    Handle file;
    TemporaryOutput tmp(dest,&file);
    struct Block {
        ZipMappedView view;
        span<const unsigned char> bytes;
        uint32_t crc=0;
    };
    array<Block,2> blocks{Block{{m.map.h},{}},Block{{m.map.h},{}}};
    uint64_t reported=0,written=0;
    uint32_t crc=0;
    ordered_blocks(count,pipeline?2:1,[&](size_t i,size_t lane) {
        if(cancelled())fail("Cancelled");
        auto& block=blocks[lane];
        const uint64_t start=i?first+(i-1)*uint64_t(window):0;
        const auto size=i?static_cast<size_t>(min<uint64_t>(entry.size-start,window)):first;
        const auto* data=static_cast<const unsigned char*>(ZipMappedView::map(&block.view,entry.offset+start,size));
        if(!data)fail("Cannot map stored ZIP data");
        block.bytes={data,size};
        if(pipeline)block.crc=libdeflate_crc32(0,data,size);
    },[&](size_t,size_t lane) {
        const auto& block=blocks[lane];
        // The serial path checks each piece before writing it. In the pipelined
        // path its checksum is already available from the mapping worker.
        write_zip_bytes(file.h,dest,block.bytes,written,reported,pipeline?nullptr:&crc,2u<<20);
        if(pipeline)crc=join_zip_crc(crc,block.crc,block.bytes.size());
        written+=block.bytes.size();
    });
    if(crc!=entry.crc)fail("ZIP CRC mismatch");
    commit_zip_file(tmp,dest,entry);
}

static bool verify_indexed_zip(const unsigned char* packed,const mz_zip_archive_file_stat& item,
                               const vector<uint64_t>& offsets,unsigned workers,
                               const atomic<bool>& stopped,uint64_t& reported) {
    const size_t groups=offsets.size()-1;
    vector<uint32_t> checksums(groups);
    atomic<size_t> next{0};
    atomic<uint64_t> verified{0};
    atomic<bool> invalid{false};
    exception_ptr failure;
    mutex failureLock;
    auto worker=[&] {
        try {
            RestartDecoder decoder(libdeflate_alloc_decompressor(),libdeflate_free_decompressor);
            if(!decoder)fail("Cannot allocate decoder");
            auto buffer=make_unique_for_overwrite<unsigned char[]>(zipRestartSpan);
            for(size_t i;!invalid && !stopped && !cancelled() && (i=next.fetch_add(1,memory_order_relaxed))<groups;) {
                const auto size=static_cast<size_t>(min<uint64_t>(zipRestartSpan,item.m_uncomp_size-i*zipRestartSpan));
                if(!decode_zip_restart_group(decoder.get(),packed+offsets[i],static_cast<size_t>(offsets[i+1]-offsets[i]),
                                             {buffer.get(),size},i+1==groups)) {
                    invalid=true;
                    return;
                }
                checksums[i]=libdeflate_crc32(0,buffer.get(),size);
                verified.fetch_add(size,memory_order_relaxed);
                advance(size);
            }
        }catch(...) {
            lock_guard guard(failureLock);
            if(!failure)failure=current_exception();
            invalid=true;
        }
    };
    run_file_workers(workers,groups,worker);
    if(failure)rethrow_exception(failure);
    if(cancelled())fail("Cancelled");
    reported=verified.load(memory_order_relaxed);
    if(invalid || stopped || reported!=item.m_uncomp_size)return false;
    uint32_t crc=0;
    for(size_t i=0;i<groups;++i) {
        const auto size=static_cast<size_t>(min<uint64_t>(zipRestartSpan,item.m_uncomp_size-i*zipRestartSpan));
        crc=join_zip_crc(crc,checksums[i],size);
    }
    return crc==item.m_crc32;
}

template<class StartCopy>
static bool extract_indexed(const Mapping& m,const mz_zip_archive& zip,Entry& e,
                            const fs::path& dest,unsigned threads,StartCopy& startCopy) {
    if(!threads)return false;
    const auto offsets=zip_restart_offsets(m,zip,e.centralOffset,e.size,e.packedSize);
    if(offsets.empty())return false;
    Handle file;TemporaryOutput tmp(dest,&file);
    struct InvalidZipRestart {};
    struct Block {
        RestartDecoder decoder{nullptr,libdeflate_free_decompressor};
        unique_ptr<unsigned char[]> bytes;
        DWORD size=0;
        uint32_t crc=0;
    };
    const auto groups=offsets.size()-1;
    const auto lanes=min<size_t>(groups,min(4u,threads));
    vector<Block> blocks(lanes);
    const auto* packed=m.data+e.offset;
    uint32_t crc=0;
    startCopy();
    try {
        ordered_blocks(groups,lanes,[&](size_t i,size_t lane) {
            if(cancelled())fail("Cancelled");
            auto& block=blocks[lane];
            block.size=static_cast<DWORD>(min<uint64_t>(zipRestartSpan,e.size-i*zipRestartSpan));
            if(!block.bytes) {
                block.decoder.reset(libdeflate_alloc_decompressor());
                if(!block.decoder)fail("Cannot allocate decoder");
                block.bytes=make_unique_for_overwrite<unsigned char[]>(block.size);
            }
            if(!decode_zip_restart_group(block.decoder.get(),packed+offsets[i],static_cast<size_t>(offsets[i+1]-offsets[i]),
                                         {block.bytes.get(),block.size},i+1==groups))throw InvalidZipRestart{};
            block.crc=libdeflate_crc32(0,block.bytes.get(),block.size);
        },[&](size_t,size_t lane) {
            if(cancelled())fail("Cancelled");
            const auto& block=blocks[lane];
            if(!write_output(file.h,block.bytes.get(),block.size,&dest))fail("Cannot write indexed output");
            crc=join_zip_crc(crc,block.crc,block.size);
            e.indexedReported+=block.size;
            advance(block.size);
        });
    }catch(const InvalidZipRestart&) {return false;}
    if(crc!=e.crc)return false;
    commit_zip_file(tmp,dest,e);return true;
}
