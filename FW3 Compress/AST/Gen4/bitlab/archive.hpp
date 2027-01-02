#pragma once
#include "bridge.hpp"
#include "parallel.hpp"
#include "factor.hpp"
#include "guided.hpp"
namespace g4 {
inline bool adaptiveRef(u32 mode) {
    return mode==Foreign || mode==Guided || mode==Spanning || mode==SpanningGuide;
}
inline bool dependent(u32 mode) {return mode==External || mode==Ledger || adaptiveRef(mode);}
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
// Consecutive incompressible frames can share the envelope. A sector is
// bounded to 1 MiB and commits to the ordered CRCs of all its source frames.
// Its position, length and tag are covered by the outer directory checksum.
constexpr u32 sectorSignature=signature^0x00800000u, sectorFrames=16;
struct Sector {u32 start,count,tag; View raw;};
inline u32 groupTag(const Bytes &tags,u32 start,u32 count) {
    return crc32c(View(tags).subspan(4*start,4*count));
}
inline void directory(Bytes &tags,u32 count,u32 tag) {
    const u32 at=u32(tags.size());
    tags.resize(at+6);
    little(tags,at,count,2);
    little(tags,at+2,tag,4);
}
#if defined(G4_SECTORS)
inline Bytes sectorFile(const std::vector<Packet> &frames,u64 length,size_t n) {
    const u32 size=u32(frames.size());
    std::vector<u8> runs(size,1);
    Bytes tags,checks(4*size);
    for(u32 i=0;i<size;i+=runs[i]) {
        if(frames[i].mode!=Raw) continue;
        u32 count=1;
        while(count<sectorFrames && i+count<size && frames[i+count].mode==Raw) ++count;
        if(count<3) continue;
        for(u32 j=i;j<i+count;++j) {
            const auto &p=frames[j].data;
            const auto m=std::min<u64>(blockBytes,length-u64(j)*blockBytes);
            require(p.size()==m+overhead && p[2]==Raw && frames[j].bits==8*m);
            little(checks,4*j,loadLE(p,8,4),4);
        }
        runs[i]=u8(count);
        n-=count*overhead-6;
    }
    Bytes b(n);
    little(b,0,sectorSignature,4);little(b,4,frameBits,4);
    little(b,8,length,8);little(b,16,n,8);
    u32 pos=archiveHeader;
    for(u32 i=0;i<size;i+=runs[i]) {
        const auto k=runs[i];
        if(k>1) {
            const u32 check=groupTag(checks,i,k);
            directory(tags,k,check);
            little(b,pos,k,2);little(b,pos+2,check,4);pos+=6;
            for(u32 j=i;j<i+k;++j) {
                const auto &p=frames[j].data;
                const u32 bytes=u32(p.size())-overhead;
                std::memcpy(b.data()+pos,p.data()+12,bytes);
                pos+=bytes;
            }
        } else {
            const auto &p=frames[i].data;
            require(p.size()>=overhead && p.size()<=blockBytes+overhead);
            std::memcpy(b.data()+pos,p.data(),p.size());
            directory(tags,1,frameTag(p));
            pos+=u32(p.size());
        }
    }
    require(pos==n);
    little(b,24,crc32c(tags),4);
    little(b,28,crc32c(View(b).first(28)),4);
    return b;
}
#endif
inline Bytes join(const std::vector<Packet> &frames,u64 length) {
    require(framesFor(length)==frames.size());
    if(frames.size()==1) {
        require(frames[0].data.size()>=overhead && ((loadLE(frames[0].data,0,8)>>24)&0xfffff)==8*length);
        return frames.front().data;
    }
    size_t n=archiveHeader;
    for(const auto &f:frames) n+=f.data.size();
#if defined(G4_SECTORS)
    u32 run=0;
    for(const auto &f:frames) {
        run=f.mode==Raw?run+1:0;
        if(run>=3) return sectorFile(frames,length,n);
    }
#endif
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
inline u64 inspect(View b,std::vector<View> &frames,std::vector<Sector> *sectors=nullptr) {
    if(sectors) sectors->clear();
    if(b.size()>=overhead && loadLE(b,0,2)==0xb4d2) {
        const u32 bits=u32((loadLE(b,0,8)>>24)&0xfffff);
        require(bits && bits<=frameBits && !(bits&7) && packetSize(b)==b.size() &&
                !dependent(b[2]));
        frames.assign(1,b);
        return bits/8;
    }
    require(b.size()>=archiveHeader && loadLE(b,4,4)==frameBits);
    const bool grouped=loadLE(b,0,4)==sectorSignature;
    require((grouped && sectors) || loadLE(b,0,4)==signature);
    require(loadLE(b,28,4)==crc32c(b.first(28)) && loadLE(b,16,8)==b.size());
    const u64 length=loadLE(b,8,8);
    const u32 count=framesFor(length);
    require(b.size()>=archiveHeader+count*overhead && b.size()<=archiveHeader+length+count*overhead);
    const u32 tag=u32(loadLE(b,24,4));
    b=b.subspan(archiveHeader);
    Bytes tags(grouped?0:4*count);
    frames.assign(count,View{});
    for(u32 i=0;i<count;) {
        if(grouped) {
            require(b.size()>=6);
            const u32 k=u32(loadLE(b,0,2));
            if(k!=0xb4d2u) {
                require(k>=3 && k<=sectorFrames && k<=count-i);
                const auto bytes=std::min<u64>(k*blockBytes,length-u64(i)*blockBytes);
                require(bytes<=b.size()-6);
                const u32 check=u32(loadLE(b,2,4));
                sectors->push_back({i,k,check,b.subspan(6,size_t(bytes))});
                directory(tags,k,check);
                i+=k;b=b.subspan(size_t(6+bytes));
                continue;
            }
        }
        const u32 size=packetSize(b);
        const u32 used=u32(std::min<u64>(blockBytes,length-u64(i)*blockBytes));
        require(size<=b.size() && size<=used+overhead && ((loadLE(b,0,8)>>24)&0xfffff)==used*8);
        frames[i]=b.first(size);
        if(grouped) directory(tags,1,frameTag(frames[i]));
        else little(tags,i*4,frameTag(frames[i]),4);
        ++i;b=b.subspan(size);
    }
    require(b.empty() && tag==crc32c(tags) && (!grouped || !sectors->empty()));
    return length;
}
inline Bytes restore(View b,u32 threads) {
    std::vector<View> frames;
    require(threads>0);
    std::vector<Sector> sectors;
    const auto length=inspect(b,frames,&sectors);
    Bytes out(size_t(length),0);
    if(!sectors.empty()) {
        parallel(u32(sectors.size()),threads,[&](u32 k) {
            const auto &s=sectors[k];
            auto dest=out.data()+size_t(s.start)*blockBytes;
            Bytes tags(4*s.count);
            for(u32 j=0;j<s.count;++j) {
                const u32 pos=j*blockBytes;
                const auto part=s.raw.subspan(pos,std::min<size_t>(blockBytes,s.raw.size()-pos));
                std::memcpy(dest+pos,part.data(),part.size());
                little(tags,4*j,crc32c({dest+pos,part.size()}),4);
            }
            require(s.tag==crc32c(tags));
        });
        if(std::all_of(frames.begin(),frames.end(),[](View p){return p.empty();})) return out;
    }
    if(std::any_of(frames.begin(),frames.end(),[](View p){return !p.empty() && dependent(p[2]);})){
        const u32 n=u32(frames.size());
        std::vector<u32> levels(n);
        std::vector<Borrowed> decoded(n);
        std::array<std::vector<u32>,maxLevel+1> waves;
        for(u32 i=0;i<n;++i) {
            const u32 level=!frames[i].empty() && dependent(frames[i][2])?1+(frames[i][12]&1):0;
            levels[i]=level;waves[level].push_back(i);
            decoded[i]=Borrowed(View(out).subspan(size_t(i)*blockBytes,std::min<size_t>(blockBytes,length-size_t(i)*blockBytes)));
        }
        auto one=[&](u32 i,const std::atomic<u32> *ready) {
            if(frames[i].empty()) return;
            const u32 base=(i/groupCap)*groupCap;
            Tape x;
            if(!levels[i]) x=decode(frames[i]);
            else {
                auto e=open(frames[i]);
                const auto refs=std::span(decoded).subspan(base,i-base);
                const auto order=std::span(levels).subspan(base,i-base+1);
                if(e.mode==Foreign || e.mode==Spanning) x=undoForeign(e,i-base,refs,order,ready?ready+base:nullptr);
                else if(e.mode==Guided || e.mode==SpanningGuide) x=undoGuided(e,i-base,refs,order,ready?ready+base:nullptr);
                else x=uncut(e,i-base,refs,order,ready?ready+base:nullptr);
            }
            if constexpr(std::endian::native==std::endian::little)
                std::memcpy(out.data()+size_t(i)*blockBytes,x.w.data(),x.n/8);
            else {
                auto t=x.bytes();
                std::copy(t.begin(),t.end(),out.begin()+size_t(i)*blockBytes);
            }
        };
#if defined(G4_READY)
        // Every earlier tier is already assigned before the next one starts.
        // The independent inner stream can run immediately. Only wait when
        // its first actual reference to unfinished output must be copied.
        std::vector<u32> order;order.reserve(n);
        for(auto &wave:waves) order.insert(order.end(),wave.begin(),wave.end());
        std::vector<std::atomic<u32>> ready(n);
        parallel(n,threads,[&](u32 k) {
            const u32 i=order[k];
            try {
                one(i,ready.data());
                ready[i].store(1,std::memory_order_release);
            } catch(...) {
                ready[i].store(2,std::memory_order_release);
                ready[i].notify_all();
                throw;
            }
            ready[i].notify_all();
        });
#else
        for(auto &wave:waves) parallel(u32(wave.size()),threads,[&](u32 k){one(wave[k],nullptr);});
#endif
        return out;
    }
    parallel(u32(frames.size()),threads,[&](u32 i) {
        if(frames[i].empty()) return;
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
