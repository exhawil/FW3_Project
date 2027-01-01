struct File::Sink {
    using B=std::uint8_t;
    using View=std::span<const B>;
    static constexpr size_t page=4096,chunk=4u<<20;
    HANDLE h;
    std::uint64_t pos=0;
    size_t used=0,prefix;
    bool done=false;
    std::unique_ptr<B[]> mem{new B[chunk+2*page]};
    B* head=mem.get()+((-uintptr_t(mem.get()))&(page-1));
    B* buf=head+page;
    static void check(bool ok){if(!ok)throw std::runtime_error("Invalid AST write sequence");}
    Sink(HANDLE file,size_t n):h(file),pos(n),prefix(n){check(n>0 && n<page);}
    void flush(){
        size_t n=used&~(page-1);
        if(n){
            transfer<true>(h,pos-used,View{buf,n});
            used-=n;
            if(used)std::memmove(buf,buf+n,used);
        }
    }
    void append(std::uint64_t off,View data,bool canBorrow){
        check(!done && off==pos && data.size()<=INT64_MAX-pos);
        if(pos<page){
            const auto n=std::min<size_t>(page-pos,data.size());
            if(n)std::memcpy(head+pos,data.data(),n);
            data=data.subspan(n);pos+=n;
        }
        if(canBorrow && data.size()>=page && (uintptr_t(data.data())&(page-1))==(pos&(page-1))){
            flush();
            auto aligned=const_cast<B*>(data.data())-used;
            if(used)std::memcpy(aligned,buf,used);
            auto n=(data.size()+used)&~(page-1);
            transfer<true>(h,pos-used,View{aligned,n});
            pos+=n-used;data=data.subspan(n-used);used=0;
        }
        while(!data.empty()){
            size_t n=std::min(chunk-used,data.size());
            std::memcpy(buf+used,data.data(),n);
            data=data.subspan(n);pos+=n;used+=n;
            if(used==chunk)flush();
        }
    }
    void finish(View header){
        check(!done && header.size()==prefix);
        done=true;
        flush();
        if(used){
            std::memset(buf+used,0,page-used);
            transfer<true>(h,pos-used,View{buf,page});
        }
        if(pos<page)std::memset(head+pos,0,page-pos);
        std::memcpy(head,header.data(),prefix);
        transfer<true>(h,0,View{head,page});
        if(pos%page){
            FILE_END_OF_FILE_INFO info{};
            info.EndOfFile.QuadPart=pos;
            if(!SetFileInformationByHandle(h,FileEndOfFileInfo,&info,sizeof(info)))fail("trim AST");
        }
    }
};
void File::startDirect(size_t n){sink=std::make_unique<Sink>(handle,n);}
void File::packet(std::uint64_t offset,std::span<std::uint8_t> padded){
    Sink::check(sink && padded.size()>Sink::page);
    sink->append(offset,padded.subspan(Sink::page),true);
}
