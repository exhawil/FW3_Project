#pragma once
#include "bridge.hpp"
#include "parallel.hpp"
#include "factor.hpp"
namespace g4 {
constexpr u32 archiveHeader=32, blockBytes=byteCount(frameBits);
constexpr u64 streamLimit=1ull<<30;
constexpr u32 signature=0x31425747+((G4_WINDOW-7u)<<24); // research window variant
inline u32 framesFor(u64 bytes) {
    require(bytes<=streamLimit);
    return u32((bytes+blockBytes-1)/blockBytes);
}
inline u32 packetSize(View b) {
    require(b.size()>=overhead);
    return overhead+byteCount(u32(loadLE(b,0,8)>>44));
}
inline u32 frameTag(View packet) {
    return u32(loadLE(packet,u32(packet.size()-4),4));
}
inline Bytes join(const std::vector<Packet> &frames,u64 length) {
    require(framesFor(length)==frames.size());
    if(frames.size()==1) {
        require(frames[0].data.size()>=overhead && ((loadLE(frames[0].data,0,8)>>24)&0xfffff)==8*length);
        return frames.front().data;
    }
    size_t n=archiveHeader;
    for(const auto &f:frames) n+=f.data.size();
    Bytes b(n),tags(4*frames.size());
    little(b,0,signature,4);little(b,4,frameBits,4);
    little(b,8,length,8);little(b,16,n,8);
    size_t pos=archiveHeader;
    for(u32 i=0;i<frames.size();++i) {
        auto &f=frames[i].data;
        require(f.size()>=overhead && f.size()<=blockBytes+overhead);
        std::memcpy(b.data()+pos,f.data(),f.size());
        little(tags,4*i,frameTag(f),4);
        pos+=f.size();
    }
    little(b,24,crc32c(tags),4);
    little(b,28,crc32c(View(b).first(28)),4);
    return b;
}
inline u64 inspect(View b,std::vector<View> &frames) {
    if(b.size()>=overhead && loadLE(b,0,2)==0xb4d2) {
        const u32 bits=u32((loadLE(b,0,8)>>24)&0xfffff);
        require(bits && bits<=frameBits && !(bits&7) && packetSize(b)==b.size() &&
                b[2]!=External && b[2]!=Ledger);
        frames.assign(1,b);
        return bits/8;
    }
    require(b.size()>=archiveHeader && loadLE(b,0,4)==signature && loadLE(b,4,4)==frameBits);
    require(loadLE(b,28,4)==crc32c(b.first(28)) && loadLE(b,16,8)==b.size());
    const u64 length=loadLE(b,8,8);
    const u32 count=framesFor(length);
    require(b.size()>=archiveHeader+count*overhead && b.size()<=archiveHeader+length+count*overhead);
    const u32 tag=u32(loadLE(b,24,4));
    b=b.subspan(archiveHeader);
    Bytes tags(4*count);
    frames.resize(count);
    for(u32 i=0;i<count;++i) {
        const u32 size=packetSize(b);
        const u32 used=u32(std::min<u64>(blockBytes,length-u64(i)*blockBytes));
        require(size<=b.size() && size<=used+overhead && ((loadLE(b,0,8)>>24)&0xfffff)==used*8);
        frames[i]=b.first(size);
        little(tags,i*4,frameTag(frames[i]),4);
        b=b.subspan(size);
    }
    require(b.empty() && tag==crc32c(tags));
    return length;
}
inline Bytes restore(View b,u32 threads) {
    std::vector<View> frames;
    const auto length=inspect(b,frames);
    Bytes out(size_t(length),0);
    if(std::any_of(frames.begin(),frames.end(),[](View p){return p[2]==External || p[2]==Ledger;})) {
        const u32 n=u32(frames.size());
        std::vector<u32> levels(n);
        std::vector<Borrowed> decoded(n);
        std::array<std::vector<u32>,maxLevel+1> waves;
        for(u32 i=0;i<n;++i) {
            const u32 level=frames[i][2]==External || frames[i][2]==Ledger?1+(frames[i][12]&1):0;
            levels[i]=level;waves[level].push_back(i);
            decoded[i]=Borrowed(View(out).subspan(size_t(i)*blockBytes,std::min<size_t>(blockBytes,length-size_t(i)*blockBytes)));
        }
        for(auto &wave:waves) parallel(u32(wave.size()),threads,[&](u32 k) {
            const u32 i=wave[k],base=(i/groupCap)*groupCap;
            Tape x;
            if(!levels[i]) x=decode(frames[i]);
            else {
                auto e=open(frames[i]);
                x=uncut(e,i-base,std::span(decoded).subspan(base,i-base),std::span(levels).subspan(base,i-base+1));
            }
            if constexpr(std::endian::native==std::endian::little)
                std::memcpy(out.data()+size_t(i)*blockBytes,x.w.data(),x.n/8);
            else {
                auto t=x.bytes();
                std::copy(t.begin(),t.end(),out.begin()+size_t(i)*blockBytes);
            }
        });
        return out;
    }
    parallel(u32(frames.size()),threads,[&](u32 i) {
        const Tape x=decode(frames[i]);
        if constexpr(std::endian::native==std::endian::little)
            std::memcpy(out.data()+size_t(i)*blockBytes,x.w.data(),x.n/8);
        else {
            auto t=x.bytes();
            std::copy(t.begin(),t.end(),out.begin()+size_t(i)*blockBytes);
        }
    });
    return out;
}
} // namespace g4
