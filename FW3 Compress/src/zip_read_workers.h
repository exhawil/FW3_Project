#pragma once

extern "C" libdeflate_result LIBDEFLATEAPI fw3_decompress_restart_fragment(
    libdeflate_decompressor*,const void*,size_t,void*,size_t);

// A central-only private extra field. Ordinary ZIP readers decode the same stream serially.
template<class StartCopy>
static bool extract_indexed(const Mapping& m,const mz_zip_archive& zip,const Entry& e,
                            const fs::path& dest,unsigned threads,StartCopy& startCopy) {
    constexpr size_t span=8u<<20;
    const uint64_t groups=1+(e.st.m_uncomp_size-1)/span;
    if(groups>16000)return false;
    const uint64_t base=zip.m_central_directory_file_ofs;
    if(base>m.size || e.st.m_central_dir_ofs>m.size-base)return false;
    const size_t pos=static_cast<size_t>(base+e.st.m_central_dir_ofs);
    if(m.size-pos<46)return false;
    const auto* h=m.data+pos;
    size_t start=46u+u16(h+28),length=u16(h+30);
    if(start>m.size-pos || length>m.size-pos-start)return false;
    const auto* field=h+start;
    vector<uint64_t> offsets;
    while(length>=4) {
        const size_t bytes=u16(field+2);
        if(bytes+4>length)return false;
        if(u16(field)==0xf3c1 && bytes==4+4*groups && u32(field+4)==0x31495746) {
            offsets.push_back(0);
            for(size_t i=0;i<groups;i++) {
                const auto packed=u32(field+8+4*i);
                if(!packed || packed>span+65536 || packed>e.st.m_comp_size-offsets.back())return false;
                offsets.push_back(offsets.back()+packed);
            }
            break;
        }
        field+=bytes+4;length-=bytes+4;
    }
    if(offsets.empty() || offsets.back()!=e.st.m_comp_size)return false;
    Handle file;TemporaryOutput tmp(dest,&file);
    uint32_t crc=0;
    const size_t lanes=min<size_t>({4,threads,static_cast<size_t>(groups)});
    vector<vector<unsigned char>> blocks(lanes);
    using Decoder=unique_ptr<libdeflate_decompressor,decltype(&libdeflate_free_decompressor)>;
    vector<Decoder> decoders;
    for(size_t j=0;j<lanes;++j) {
        decoders.emplace_back(libdeflate_alloc_decompressor(),libdeflate_free_decompressor);
        if(!decoders.back())fail("Cannot allocate decoder");
    }
    startCopy();
    ordered_blocks(groups,lanes,[&](size_t i,size_t j) {
        if(cancelled())fail("Cancelled");
        size_t size=static_cast<size_t>(offsets[i+1]-offsets[i]);
        const unsigned char* data=m.data+e.offset+offsets[i];
        auto& out=blocks[j];
        out.resize(static_cast<size_t>(min<uint64_t>(span,e.st.m_uncomp_size-i*span)));
        vector<unsigned char> terminated;
        if(i+1<groups) {
            if(fw3_decompress_restart_fragment(decoders[j].get(),data,size,out.data(),out.size())==LIBDEFLATE_SUCCESS)
                return;
            // Preserve compatibility with other byte-aligned restart boundaries.
            terminated.resize(size+2);
            memcpy(terminated.data(),data,size);
            terminated[size]=3;terminated[size+1]=0;
            data=terminated.data();size+=2;
        }
        size_t actual=0,consumed=0;
        if(libdeflate_deflate_decompress_ex(decoders[j].get(),data,size,out.data(),out.size(),&consumed,&actual)!=LIBDEFLATE_SUCCESS ||
           actual!=out.size() || consumed!=size)fail("Invalid ZIP restart group");
    },[&](size_t,size_t j) {
        auto& out=blocks[j];
        DWORD written=0;
        if(!WriteFile(file.h,out.data(),static_cast<DWORD>(out.size()),&written,nullptr) || written!=out.size())fail("Cannot write indexed output");
        crc=libdeflate_crc32(crc,out.data(),out.size());
        advance(out.size());
    });
    if(crc!=e.st.m_crc32)fail("ZIP CRC mismatch");
    commit_zip_file(tmp,dest,e);return true;
}
