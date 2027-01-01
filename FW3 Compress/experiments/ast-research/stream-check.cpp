#include "adapter.hpp"
#include <chrono>
static void peak(Adapter& api,unsigned mode,unsigned workers,const fs::path& path){
    check(workers>=1 && workers<=20);
    constexpr size_t total=610000000,frames=(total+block-1)/block;
    Bytes data(total),out(total),packed(frames*capacity);
    size_t used=0;
    for(unsigned i=0;i<1000;++i){
        char name[32];std::snprintf(name,sizeof(name),"%04u.bin",i);
        std::ifstream f(path/name,std::ios::binary|std::ios::ate);
        size_t n=size_t(f.tellg());check(n<=total-used);
        f.seekg(0);check(bool(f.read(data.data()+used,n)));used+=n;
    }
    check(used==total);
    std::atomic<size_t> bytes{};
    std::vector<std::thread> pool;
    for(unsigned i=0;i<workers;++i)pool.emplace_back([&,i]{
        Context ctx(api);
        for(size_t b=i;b<frames;b+=workers){
            const auto n=std::min(block,total-b*block);
            char* raw=data.data()+b*block;
            char* buf=packed.data()+b*capacity;
            auto size=ctx.pack(raw,n,buf);
            ctx.restore(buf,size,raw,out.data()+b*block,n);
            bytes+=size;
        }
    });
    for(auto& t:pool)t.join();
    check(out==data);
    PROCESS_MEMORY_COUNTERS info{};
    check(K32GetProcessMemoryInfo(GetCurrentProcess(),&info,sizeof(info)));
    std::printf("%u,%u,%zu,%zu,%zu\n",workers,mode,bytes.load(),info.PeakWorkingSetSize,info.PeakPagefileUsage);
}
static void cross(Adapter& a,Adapter& b,const fs::path& path){
    Context old(a),next(b);
    Bytes data(block),one(capacity),two(capacity),out(block);
    std::vector<fs::path> files;
    for(auto& entry:fs::recursive_directory_iterator(path))
        if(entry.is_regular_file() && (entry.path().extension()==".xml" || entry.path().extension()==".dll"))
            files.push_back(entry.path());
    std::sort(files.begin(),files.end());
    size_t total=0,frames=0,bytes=0,profiles[256]{};
    for(auto& file:files){
        std::ifstream f(file,std::ios::binary);check(bool(f));
        while(f.read(data.data(),block) || f.gcount()){
            size_t n=size_t(f.gcount());
            auto size=old.pack(data.data(),n,one.data());
            check(size==next.pack(data.data(),n,two.data()));
            check(!std::memcmp(one.data(),two.data(),size));
            old.restore(two.data(),size,data.data(),out.data(),n);
            next.restore(one.data(),size,data.data(),out.data(),n);
            one[1]^=1;
            check(!b.decode(one.data(),size,out.data(),n,&next.opt));
            ++frames;bytes+=size;total+=n;++profiles[(unsigned char)two[9]];
        }
        check(f.eof());
    }
    check(profiles[77] && profiles[175]);
    std::printf("files,frames,raw,packed,small,text,general,flat\n%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu\n",
        files.size(),frames,total,bytes,profiles[1],profiles[77],profiles[175],profiles[139]);
}
// Independent input. Never use directory information to make a codec
// decision. Feed each category as one contiguous sequence of 4 MiB frames.
static size_t readSample(Bytes& data,const fs::path& root,const wchar_t* ext){
    auto target=data.size();
    std::vector<fs::path> files;
    for(auto& entry:fs::recursive_directory_iterator(root))
        if(entry.is_regular_file()){
            const auto suffix=entry.path().extension();
            if(suffix==ext || (std::wstring_view(ext)==L".idl" && !_wcsicmp(suffix.c_str(),ext)))
                files.push_back(entry.path());
        }
    std::sort(files.begin(),files.end());
    size_t used=0,count=0;
    for(const auto& file:files){
        const auto n=std::min<size_t>(fs::file_size(file),target-used);
        std::ifstream f(file,std::ios::binary);
        check(bool(f.read(data.data()+used,n)));
        used+=n;++count;
        if(used==target)break;
    }
    check(used==target);
    return count;
}
static void foreign(Adapter& a,Adapter& b,const fs::path& root,const wchar_t* ext,
                    Adapter* equivalent=nullptr,size_t target=64u<<20){
    check(target>0 && target%block==0);
    Bytes data(target),one(capacity),two(capacity),out(block);
    const size_t count=readSample(data,root,ext),used=target;
    Context old(a),next(b);
    size_t oldBytes=0,newBytes=0;
    Bytes reference(equivalent?capacity:0);
    std::unique_ptr<Context> ref;
    if(equivalent)ref=std::make_unique<Context>(*equivalent);
    for(size_t at=0;at<used;at+=block){
        char* raw=data.data()+at;
        auto x=old.pack(raw,block,one.data()),y=next.pack(raw,block,two.data());
        if(ref){
            check(ref->pack(raw,block,reference.data())==y);
            check(!std::memcmp(reference.data(),two.data(),y));
        }
        old.restore(two.data(),y,raw,out.data(),block);
        next.restore(one.data(),x,raw,out.data(),block);
        two[1]^=1;
        check(!a.decode(two.data(),y,out.data(),block,&old.opt));
        check(!b.decode(two.data(),y,out.data(),block,&next.opt));
        oldBytes+=x;newBytes+=y;
    }
    std::printf("%ls,%zu,%zu,%zu,%zu,%zu\n",ext,count,used/block,used,oldBytes,newBytes);
}
static void textSample(Adapter& a,Adapter& b,const fs::path& root,const wchar_t* ext,size_t frames){
    Bytes raw(frames*block),packed(frames*capacity),out(raw.size());
    auto files=readSample(raw,root,ext);
    Context old(a),next(b);
    using Clock=std::chrono::steady_clock;
    std::vector<size_t> lengths(frames);
    for(int trial=-1;trial<8;++trial)for(int j=0;j<2;++j){
        const bool candidate=(trial+1+j)%2;
        auto& codec=candidate?next:old;
        auto& other=candidate?old:next;
        auto start=Clock::now();
        for(size_t i=0;i<frames;++i)
            lengths[i]=codec.pack(raw.data()+i*block,block,packed.data()+i*capacity);
        auto stop=Clock::now();
        std::fill(out.begin(),out.end(),char(0xcd));
        auto begin=Clock::now();
        for(size_t i=0;i<frames;++i)
            check(codec.a.decode(packed.data()+i*capacity,lengths[i],out.data()+i*block,block,&codec.opt)==block);
        auto end=Clock::now();
        check(out==raw);
        size_t total=0;
        for(size_t i=0;i<frames;++i){
            auto p=packed.data()+i*capacity;
            total+=lengths[i];
            if(trial<0){
                other.restore(p,lengths[i],raw.data()+i*block,out.data()+i*block,block);
                p[1]^=1;
                check(!other.a.decode(p,lengths[i],out.data()+i*block,block,&other.opt));
            }
        }
        using Ms=std::chrono::duration<double,std::milli>;
        std::printf("%ls,%zu,%zu,%d,%u,%zu,%.6f,%.6f\n",ext,files,raw.size(),trial,
            unsigned(candidate),total,Ms(stop-start).count(),Ms(end-begin).count());
    }
}
// The compact index starts at 128 KiB. Reuse the same contexts across
// the cutoff in both directions to exercise workspace resizing.
static void cutoff(Adapter& a,Adapter& b){
    Bytes raw(block),one(capacity),two(capacity),out(block);
    Context base(a),compact(b);
    unsigned tested=0;
    uint32_t state=42;
    for(unsigned kind=0;kind<4;++kind){
        for(auto& ch:raw){
            state=1664525u*state+1013904223u;
            auto v=state>>24;
            ch=char(kind==0?'a'+v%26:kind==1?v%32:kind==2?v:0);
        }
        for(size_t n:{4194304,131073,131072,131071,4095,4096,131071,131072,131073,262144,4194303}){
            auto bytes=base.pack(raw.data(),n,one.data());
            check(compact.pack(raw.data(),n,two.data())==bytes);
            check(!std::memcmp(one.data(),two.data(),bytes));
            base.restore(two.data(),bytes,raw.data(),out.data(),n);
            compact.restore(one.data(),bytes,raw.data(),out.data(),n);
            two[1]^=1;
            check(!b.decode(two.data(),bytes,out.data(),n,&compact.opt));
            ++tested;
        }
    }
    std::printf("matched,cross_decodes,bad_digest_rejected\n%u,%u,%u\n",tested,2*tested,tested);
}
// Place both ends of the frame next to inaccessible pages in turn.
// Exercise the minimum second full block, partial tails, unchanged
// inputs and abrupt transitions without using development data.
static void splitEdges(Adapter& a,Adapter& b,bool history=false){
    SYSTEM_INFO info{};GetSystemInfo(&info);
    size_t page=info.dwPageSize;
    check(page && block%page==0);
    auto region=static_cast<char*>(VirtualAlloc(nullptr,block+2*page,MEM_RESERVE,PAGE_NOACCESS));
    check(region!=nullptr);
    struct Release {char* p;~Release(){VirtualFree(p,0,MEM_RELEASE);}} freeRegion{region};
    char* data=region+page;
    check(VirtualAlloc(data,block,MEM_COMMIT,PAGE_READWRITE)==data);
    Bytes one(capacity),two(capacity),out(block);
    Context old(a),next(b);
    unsigned tested=0,changed=0;
    for(size_t n:{4095,4096,131071,131072,131073,262143,262144,262145,270335,393216,524287,1048577,4194303,4194304}){
        if(n<262143 && !history)continue;
        for(unsigned side=0;side<2;++side)for(unsigned kind=0;kind<(history?5u:4u);++kind){
            char* raw=side?data+block-n:data;
            uint32_t state=1;
            unsigned word=0;
            for(size_t i=0;i<n;++i){
                state=state*1664525u+1013904223u;
                const size_t regionNo=(i+(kind==3?8111:0))/32768;
                raw[i]=kind==0?0:kind==1?char('a'+i%23):
                       regionNo%3==2?char(state>>24):regionNo%3==1?char(i%7):char('0'+i%10);
                if(history && (kind==1 || kind==3)){
                    size_t gap=kind==1?1237:4099;
                    raw[i]=i>=gap && (i%31)<(i/143%18+7)?raw[i-gap]:char(32+(state>>24)%94);
                }
                // Repeated words with changing neighbors exercise writes
                // straddling a phrase boundary. Fixed-distance copies can
                // be satisfied by repeat codes without consulting the index.
                if(kind==4){
                    static constexpr char words[][12]={"expression ","container  ","allocation ",
                        "structures ","parameters ","processing ","operations ","sequences  "};
                    if(i%11==0)word=state>>29;
                    raw[i]=words[word][i%11];
                }
            }
            auto x=old.pack(raw,n,one.data()),y=next.pack(raw,n,two.data());
            bool different=x!=y || std::memcmp(one.data(),two.data(),x)!=0;
            changed+=different;
            if(history && (kind==0 || kind==2))check(!different);
            old.restore(two.data(),y,raw,out.data(),n);
            next.restore(one.data(),x,raw,out.data(),n);
            check(!b.decode(two.data(),y-1,out.data(),n,&next.opt));
            check(!b.decode(two.data(),y,out.data(),n-1,&next.opt));
            two[1]^=1;
            check(!b.decode(two.data(),y,out.data(),n,&next.opt));
            ++tested;
        }
    }
    check(changed>0);
    std::printf("cases,changed,cross_decodes,rejections\n%u,%u,%u,%u\n",tested,changed,2*tested,3*tested);
}
int wmain(int argc,wchar_t** argv)try{
    if(argc==5 && std::wstring_view(argv[1])==L"--idl"){
        Adapter a(argv[2]),b(argv[3]);
        std::puts("extension,files,raw,trial,candidate,bytes,enc,dec");
        textSample(a,b,argv[4],L".idl",7);
        return 0;
    }
    if(argc==7 && std::wstring_view(argv[1])==L"--text"){
        Adapter a(argv[2]),b(argv[3]);
        std::puts("extension,files,raw,trial,candidate,bytes,enc,dec");
        textSample(a,b,argv[4],L".h",3);
        textSample(a,b,argv[5],L".js",1);
        textSample(a,b,argv[6],L".idl",7);
        return 0;
    }
    if(argc==4 && (std::wstring_view(argv[1])==L"--split-edges" ||
                   std::wstring_view(argv[1])==L"--history-edges")){
        Adapter a(argv[2]),b(argv[3]);
        splitEdges(a,b,std::wstring_view(argv[1])==L"--history-edges");
        return 0;
    }
    if(argc==8 && std::wstring_view(argv[1])==L"--segments"){
        Adapter a(argv[2]),b(argv[3]);
        std::puts("extension,files,frames,raw,control,candidate");
        foreign(a,b,argv[4],L".lib");
        foreign(a,b,argv[5],L".dll");
        foreign(a,b,argv[6],L".exe",nullptr,32u<<20);
        foreign(a,b,argv[7],L".h",nullptr,4u<<20);
        return 0;
    }
    if(argc==4 && std::wstring_view(argv[1])==L"--cutoff"){
        Adapter a(argv[2]),b(argv[3]);
        cutoff(a,b);
        return 0;
    }
    if(argc==7 && std::wstring_view(argv[1])==L"--libraries"){
        Adapter a(argv[2]),b(argv[3]);
        std::puts("extension,files,frames,raw,control,candidate");
        foreign(a,b,argv[4],L".lib");
        foreign(a,b,argv[5],L".dll");
        foreign(a,b,argv[6],L".html",nullptr,8u<<20);
        return 0;
    }
    if((argc==6 || argc==7) && std::wstring_view(argv[1])==L"--foreign"){
        Adapter a(argv[2]),b(argv[3]);
        std::unique_ptr<Adapter> ref;
        if(argc==7)ref=std::make_unique<Adapter>(argv[6]);
        std::puts("extension,files,frames,raw,control,candidate");
        foreign(a,b,argv[4],L".h",ref.get());
        foreign(a,b,argv[5],L".dll",ref.get());
        return 0;
    }
    check(argc==4 || argc==5);
    Adapter a(argv[1]);
    if(argc==4){Adapter b(argv[2]);cross(a,b,argv[3]);}
    else peak(a,std::stoul(argv[2]),std::stoul(argv[3]),argv[4]);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
