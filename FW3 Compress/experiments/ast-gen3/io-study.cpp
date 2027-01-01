// Lab-only pack front end. Every direct arm uses the same codec and file writer.
#define wmain buffered_cli
#include "main.cpp"
#undef wmain
struct StudyInput:Input {
    wchar_t mode;
    StudyInput(const fs::path& path,wchar_t variant):Input(path,true),mode(variant){}
    Out readGroup(std::unique_ptr<B[]>& raw,size_t n,bool boost){
        need(n && n<=groupBytes && n==std::min<uint64_t>(remaining,groupBytes) && !(position%page));
        static_assert(groupBytes%page==0);
        // Subsequent groups cannot grow. Allow space for both alignment and EOF.
        if(!raw)raw=std::make_unique_for_overwrite<B[]>(n+2*page);
        auto head=(-uintptr_t(raw.get()))&(page-1);
        Out area{raw.get()+head,(n+page-1)&~(page-1)};
        if(mode!=L'C' && mode!=L'D'){
            bool wide=mode==L'E'||mode==L'G'||(mode==L'B' && boost && std::thread::hardware_concurrency()>=16);
            unsigned lanes=n<(16u<<20)?1u:wide?8u:4u;
            size_t stride=((n+lanes-1)/lanes+page-1)&~(page-1);
            size_t cap=mode!=L'B'?stride:lanes==4?1u<<20:frame;
            auto lane=[=,this](size_t i){
                auto limit=std::min(area.size(),(i+1)*stride);
                Request r;
                for(size_t off=i*stride;off<limit;off+=cap){
                    auto bytes=std::min(limit-off,cap);
                    r.issue(h,area.subspan(off,bytes),position+off,std::min(bytes,n-off));
                    r.finish(h);
                }
            };
            std::array<std::future<void>,7> tasks;
            for(unsigned i=0;i+1<lanes;++i)tasks[i]=std::async(std::launch::async,lane,i);
            lane(lanes-1);
            for(auto& t:tasks)if(t.valid())t.get();
        }else{
            size_t cap=mode==L'C'?1u<<20:256u<<10;
            size_t k=0;
            try{
                for(size_t off=0;off<n;off+=cap){
                    auto& r=pending[k++%pending.size()];
                    if(r.busy)r.finish(h);
                    auto bytes=std::min(area.size()-off,cap);
                    r.issue(h,area.subspan(off,bytes),position+off,std::min(bytes,n-off));
                }
                for(auto& r:pending)if(r.busy)r.finish(h);
            }catch(...){
                for(auto& r:pending)r.drain(h);
                throw;
            }
        }
        position+=n;remaining-=n;
        return area.first(n);
    }
};
struct StudyOutput:Output {
    bool aligned;
    StudyOutput(const fs::path& path,wchar_t mode):Output(path,true),aligned(mode==L'F'||mode==L'G'){}
    bool alignDirect()const{return aligned;}
};
#ifndef AST3_INPUT_TEST
int wmain(int argc,wchar_t** argv)try{
    if(argc!=4 || std::wstring_view(argv[1]).size()!=1)return buffered_cli(argc,argv);
    wchar_t mode=argv[1][0];
    need(mode>=L'A' && mode<=L'G');
    auto srcPath=fs::absolute(argv[2]),dstPath=fs::absolute(argv[3]);
    need(Output::local(srcPath) && Output::local(dstPath) && !fs::exists(dstPath));
    StudyInput src(srcPath,mode);
    wchar_t folder[32768];
    auto n=GetEnvironmentVariableW(L"ProgramW6432",folder,32768);
    need(n && n<32768);
    Api api((fs::path(folder)/L"FW3 Compress"/L"FW3Ast.dll").c_str());
    auto tmp=dstPath;
    tmp+=L".part-"+std::to_wstring(GetCurrentProcessId());
    StudyOutput dst(tmp,mode);
    auto width=std::clamp(std::thread::hardware_concurrency(),1u,32u);
    Pool<DuoBase> pool(unsigned(std::min<uint64_t>(width,1+src.left()/frame)),api);
    pack(src,dst,pool);
    need(!src.left());
    dst.commit(dstPath);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
#endif
