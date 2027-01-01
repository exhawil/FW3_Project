// Accounting for trusted, locally generated frames. Run after full decode verification.
// Classify every saved byte into matches, literal coding, opaque savings or overhead.
namespace coverage {
using N=uint64_t;
struct Stats{
    N literal=0,encoded=0,commands=0,sequences=0,metadata=0,opaque=0,opaqueSize=0,stored=0,refs=0;
};
static N read(Input s,size_t n){
    expect(n<=s.size() && n<=5);
    N x=0;
    for(size_t i=0;i<n;++i)x|=N(s[i])<<(8*i);
    return x;
}
static Input take(Input& s,size_t n){
    expect(s.size()>=n);
    auto part=s.first(n);s=s.subspan(n);return part;
}
static void zstd(Stats& stats,Input src){
    ZSTD_frameHeader info{};
    expect(checked(ZSTD_getFrameHeader(&info,src.data(),src.size()))==0);
    take(src,info.headerSize);
    stats.metadata+=info.headerSize;
    bool last=false;
    while(!last){
        N h=read(take(src,3),3),type=(h>>1)&3,n=h>>3;
        last=h&1;stats.metadata+=3;
        expect(type<3);
        auto block=take(src,type==1?1:n);
        if(type<=1){
            stats.literal+=n;stats.encoded+=block.size();
            if(!type)stats.stored+=n;
            continue;
        }
        N first=read(block,1),fmt=(first>>2)&3,kind=first&3;
        N header,len,bytes;
        if(kind<=1){
            header=fmt==1?2:fmt==3?3:1;
            len=read(block,header)>>(header==1?3:4);
            bytes=kind==1?1:len;
        }else{
            header=fmt<2?3:fmt+2;
            N width=header*4-2;
            N bits=read(block,header)>>4;
            len=bits&((N(1)<<width)-1);
            bytes=bits>>width;
        }
        stats.metadata+=header;stats.literal+=len;stats.encoded+=bytes;
        take(block,header+bytes);
        auto count=read(block,1);
        if(count==255)count=0x7f00+read(block.subspan(1),2);
        else if(count>=128)count=(count-128)*256+read(block.subspan(1),1);
        stats.sequences+=count;stats.commands+=block.size();
    }
    expect(src.size()==4*info.checksumFlag);
    stats.metadata+=src.size();
}
static void lz4(Stats& a,Input src){
    auto length=[&](size_t n){
        if(n==15){
            N add;
            do{add=read(take(src,1),1);n+=add;++a.commands;}while(add==255);
        }
        return n;
    };
    while(!src.empty()){
        N token=read(take(src,1),1);++a.commands;
        auto n=length(token>>4);
        a.literal+=n;a.encoded+=n;take(src,n);
        if(src.empty())break;
        take(src,2);a.commands+=2;++a.sequences;
        length(token&15);
    }
}
static void ast(Stats& a,Input src){
    take(src,8);a.metadata+=8;
    while(!src.empty()){
        auto header=take(src,5);
        N size=read(header.subspan(1),4);
        if(header[0]==128){
            auto n=read(take(src,2),2);
            take(src,n*9);a.commands+=n*9;a.sequences+=n;a.refs+=n;a.metadata+=2;
        }
        auto frame=take(src,size);
        auto fixed=take(frame,24);
        a.metadata+=29;
        N raw=read(fixed.subspan(5),3);
        switch(fixed[4]){
        case 0:expect(frame.size()==raw);a.stored+=raw;a.literal+=raw;a.encoded+=raw;break;
        case 1:a.opaque+=raw;a.opaqueSize+=frame.size();break;
        case 2:zstd(a,frame);break;
        case 3:lz4(a,frame);break;
        default:expect(false);
        }
    }
}
static int run(const fs::path& root){
    Codec codec;
    std::vector<Byte> raw(610000000),out(limit),packed(limit+limit/8);
    puts("set,block,mode,raw,bytes,literals,coded_literals,commands,sequences,metadata,opaque,opaque_size,stored,refs");
    for(auto name:{"03-hard","02-medium","01-easy","04-random"}){
        size_t offset=0;
        for(unsigned i=0;i<1000;++i){
            char filename[32];std::snprintf(filename,sizeof(filename),"%04u.bin",i);
            std::ifstream f(root/name/filename,std::ios::binary|std::ios::ate);
            expect(bool(f));
            size_t n=size_t(f.tellg());expect(n<=raw.size()-offset);
            f.seekg(0);expect(bool(f.read((char*)raw.data()+offset,n)));offset+=n;
        }
        expect(offset==raw.size());
        for(size_t pos=0;pos<raw.size();pos+=limit){
            auto s=Input(raw).subspan(pos,std::min(limit,raw.size()-pos));
            for(unsigned mode:{0,79,80,4}){
                Stats stats{};
                N bytes=0;
                for(size_t off=0;off<s.size();){
                    auto part=s.subspan(off,std::min(mode==80?limit/4:limit,s.size()-off));
                    auto n=codec.pack(mode==80?selectProfile(s):mode,part,packed);
                    auto frame=Input(packed).first(n);
                    codec.unpack(frame,Output(out).first(part.size()));
                    expect(std::memcmp(out.data(),part.data(),part.size())==0);
                    bytes+=n;off+=part.size();++stats.metadata;
                    if(mode==0)ast(stats,frame.subspan(1));
                    else zstd(stats,frame.subspan(1));
                }
                auto& a=stats;
                expect(bytes==a.metadata+a.commands+a.encoded+a.opaqueSize);
                expect(a.literal+a.opaque<=s.size());
                printf("%s,%zu,%u,%zu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu\n",
                    name,pos/limit,mode,s.size(),bytes,a.literal,a.encoded,a.commands,a.sequences,
                    a.metadata,a.opaque,a.opaqueSize,a.stored,a.refs);
            }
        }
        fflush(stdout);
    }
    return 0;
}
}
