// Exercise the actual Windows file reader at the split and offset boundaries.
#define wmain ast3_cli_main
#include "main.cpp"
#undef wmain
#include <winioctl.h>

int wmain()try{
    constexpr uint64_t start=(1ull<<32)-(5u<<20)-13;
    constexpr size_t split=16u<<20;
    std::vector<B> source(split+1),target(source.size());
    U s=1;
    for(auto& b:source){s=s*1664525+1013904223;b=B(s>>24);}
    auto path=fs::absolute(L"ast3-reader-"+std::to_wstring(GetCurrentProcessId())+L".bin");
    struct Cleanup {
        const fs::path& path;
        bool owned=false;
        ~Cleanup(){if(owned)DeleteFileW(path.c_str());}
    } cleanup{path};
    {
        File file(path,true);
        cleanup.owned=true;
        DWORD n=0;
        win(DeviceIoControl(file.h,FSCTL_SET_SPARSE,nullptr,0,nullptr,0,&n,nullptr));
        LARGE_INTEGER offset{};offset.QuadPart=start;
        win(SetFilePointerEx(file.h,offset,nullptr,FILE_BEGIN));
        win(WriteFile(file.h,source.data(),DWORD(source.size()),&n,nullptr));
        need(n==source.size());
    }
    for(bool boost:{false,true}){
        Input input(path);
        need(input.left()==start+source.size());
        for(size_t size:{split-1,split,split+1}){
            std::fill(target.begin(),target.end(),0);
            input.position=start;input.remaining=source.size();
            input.read(Out(target).first(size),boost);
            need(input.position==start+size && input.left()==source.size()-size);
            if(input.left())input.read(Out(target).subspan(size));
            need(input.position==start+source.size() && !input.left() && target==source);
        }
        // Simulate a stale length with the second half of the reads at EOF.
        input.position=start+source.size()-split/2;
        input.remaining=split;
        bool rejected=false;
        try{input.read(Out(target).first(split),boost);}catch(const std::exception&){rejected=true;}
        need(rejected && input.remaining==split && input.position==start+source.size()-split/2);
        input.position=start;input.remaining=source.size();
        input.read(target,boost);need(target==source);
    }
    for(bool raw:{false,true}){
        Input input(path,raw);
        constexpr size_t lengths[]={1,127,4091,frame,frame-1,frame+13,frame-4230};
        static_assert(1+127+4091+frame+frame-1+frame+13+frame-4230==split+1);
        std::array<size_t,std::size(lengths)> sizes;
        std::copy(std::begin(lengths),std::end(lengths),sizes.begin());
        std::array<std::vector<B>,std::size(lengths)> back;
        std::array<Out,std::size(lengths)> spans;
        auto reset=[&](uint64_t at){
            for(size_t i=0;i<sizes.size();++i){
                back[i].assign(sizes[i]+3*page+1,0);
                spans[i]=Out(back[i]).subspan(1);
            }
            input.position=at;input.remaining=source.size();
        };
        auto check=[&]{
            input.packets(spans,sizes);
            size_t offset=0;
            for(size_t i=0;i<sizes.size();++i){
                need(spans[i].size()==sizes[i]);
                need(!std::memcmp(spans[i].data(),source.data()+offset,sizes[i]));
                offset+=sizes[i];
            }
            need(!input.left() && input.position==start+source.size());
        };
        reset(start);check();
        if(raw){
            reset(start);
            spans[4]=spans[4].first(sizes[4]);
            auto snapshot=spans;
            bool caught=false;
            try{input.packets(spans,sizes);}catch(const std::exception&){caught=true;}
            need(caught && input.position==start && input.remaining==source.size());
            for(size_t k=0;k<spans.size();++k)
                need(spans[k].data()==snapshot[k].data() && spans[k].size()==snapshot[k].size());
            reset(start);check();
        }
        // The final packet is one byte short, even with aligned read padding.
        reset(start+1);
        bool rejected=false;
        try{input.packets(spans,sizes);}catch(const std::exception&){rejected=true;}
        need(rejected && input.position==start+1 && input.remaining==source.size());
        reset(start);check();
        std::array<B,192> probeBytes;
        for(size_t jump:{size_t(0),size_t(9),size_t(4096),size_t(8197),source.size()-probeBytes.size()}){
            input.position=start+jump;input.remaining=source.size()-jump;
            input.read(probeBytes);need(!std::memcmp(probeBytes.data(),source.data()+jump,probeBytes.size()));
        }
    }
    puts("buffered and direct packet reads across 4 GiB, misaligned spans, 1-byte EOF, reuse and metadata ok");
    win(DeleteFileW(path.c_str()));cleanup.owned=false;
    puts("16 MiB -1/0/+1 across 4 GiB, parallel EOF, recovery and cleanup verified");
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
