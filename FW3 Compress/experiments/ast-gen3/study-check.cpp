#define AST3_INPUT_TEST
#include "io-study.cpp"
#include <winioctl.h>

// Exercise carry, aligned bulk, mismatched offsets, the buffered remainder
// and the final EOF correction below the codec layer.
static void checkOutput(){
    constexpr size_t step=page*2+1;
    auto path=fs::absolute(L"ast3-sector-"+std::to_wstring(GetCurrentProcessId())+L".bin");
    auto tmp=path;tmp+=L".part";
    struct Cleanup{fs::path name;bool mine=false;~Cleanup(){if(mine)DeleteFileW(name.c_str());}} cleanup{path};
    std::vector<B> expected,buf(3*page+step);
    expected.reserve(step*(page+3));
    {
        Output out(tmp,true);
        for(size_t i=0;i<page+3;++i){
            size_t phase=i<page?i:7;
            size_t off=page+((phase-uintptr_t(buf.data()))&(page-1));
            auto x=Out(buf).subspan(off,step);
            for(size_t j=0;j<step;++j)x[j]=B(i*31+j*19+(i>>8));
            x[11]=i==page+1?Duo:Direct;
            expected.insert(expected.end(),x.begin(),x.end());
            if(i<page)need(out.used==i);
            out.sendPacket(Out(buf).subspan(off-page,page+step));
            if(i<page)need(out.used==(i+1)%page);
            need(out.bytes==expected.size() && !std::memcmp(expected.data()+i*step,x.data(),step));
        }
        out.commit(path);
        cleanup.mine=true;
    }
    {
        Input f(path);
        need(f.left()==expected.size());
        for(size_t off=0;off<expected.size();off+=step){
            f.read(Out(buf).first(step));
            need(!std::memcmp(buf.data(),expected.data()+off,step));
        }
        need(!f.left());
    }
    win(DeleteFileW(path.c_str()));cleanup.mine=false;
    puts("4096 packet phases, fallbacks, final length and complete output verified");
}
int wmain()try{
    auto path=fs::absolute(L"ast3-direct-"+std::to_wstring(GetCurrentProcessId())+L".bin");
    constexpr uint64_t pos=(1ull<<32)-(8u<<20);
    constexpr size_t split=16u<<20;
    struct Cleanup{fs::path name;bool mine=false;~Cleanup(){if(mine)DeleteFileW(name.c_str());}} cleanup{path};
    std::vector<B> source(split+1);
    U v=6427;
    for(auto& b:source){v=1664525*v+1013904223;b=B(v>>24);}
    {
        File f(path,true);
        cleanup.mine=true;
        DWORD size=0;
        win(DeviceIoControl(f.h,FSCTL_SET_SPARSE,nullptr,0,nullptr,0,&size,nullptr));
        LARGE_INTEGER start{};start.QuadPart=pos;
        win(SetFilePointerEx(f.h,start,nullptr,FILE_BEGIN));
        win(WriteFile(f.h,source.data(),DWORD(source.size()),&size,nullptr));
        need(size==source.size());
    }
    for(auto mode:std::wstring(L"ABCDEFG"))for(bool boost:{false,true}){
        StudyInput in(path,mode);
        need(in.left()==pos+source.size());
        auto read=[&](size_t n,bool bad){
            in.position=pos;in.remaining=n;
            std::unique_ptr<B[]> raw;
            Out result;
            bool failed=false;
            try{result=in.readGroup(raw,n,boost);}
            catch(const std::exception&){failed=true;}
            need(failed==bad);
            for(auto& req:in.pending)need(!req.busy);
            if(bad)need(in.position==pos && in.left()==n);
            else need(!in.left() && in.position==pos+n && result.size()==n &&
                      !std::memcmp(result.data(),source.data(),n));
        };
        for(auto k:{page,256u*page,frame,split})
            for(size_t n=k-1;n<=k+1;++n)read(n,false);
        read(1,false);
        read(source.size()+1,true);
        read(2*split,true);
        read(source.size(),false);
    }
    win(DeleteFileW(path.c_str()));cleanup.mine=false;
    puts("Direct input alignment, 4 GiB, split points, stale length, completion drain and recovery passed");
    checkOutput();
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
