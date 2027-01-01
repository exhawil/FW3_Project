from pathlib import Path
import sys,subprocess,shutil
out=Path(sys.argv[1])
lab=Path(__file__).resolve().parent
src=lab.parents[3]/'AST/Gen3/io'
subprocess.run([sys.executable,'-X','utf8',str(lab.parent/'desktop-r184/candidate.py'),str(out)],check=True)
for name in ('tree.hpp','tree.cpp'):
    shutil.copyfile(src/name,out/name)
s=(src/'file.hpp').read_text()
s=s.replace('    std::uint64_t size() const;', '''    struct Version {
        std::uint64_t volume,index,size,modified,changed;
        bool operator==(const Version&) const=default;
    };
    Version version() const;
    std::uint64_t size() const;''')
(out/'file.hpp').write_text(s)
s=(src/'file.cpp').read_text()
s=s.replace('std::uint64_t File::size() const {','''File::Version File::version() const {
#ifdef _WIN32
    BY_HANDLE_FILE_INFORMATION id{};
    FILE_BASIC_INFO basic{};
    if(!GetFileInformationByHandle(handle,&id) ||
       !GetFileInformationByHandleEx(handle,FileBasicInfo,&basic,sizeof(basic)))fail("query source version");
    if(id.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))
        throw std::runtime_error("Unsupported source type");
    auto join=[](DWORD a,DWORD b){return (std::uint64_t(a)<<32)|b;};
    return {id.dwVolumeSerialNumber,join(id.nFileIndexHigh,id.nFileIndexLow),
            join(id.nFileSizeHigh,id.nFileSizeLow),std::uint64_t(basic.LastWriteTime.QuadPart),
            std::uint64_t(basic.ChangeTime.QuadPart)};
#else
    struct stat st{};
    if(fstat(handle,&st))fail("query source version");
    if(!S_ISREG(st.st_mode))throw std::runtime_error("Unsupported source type");
    auto ns=[](const auto& t){return std::uint64_t(t.tv_sec)*1000000000u+std::uint64_t(t.tv_nsec);};
#ifdef __APPLE__
    return {std::uint64_t(st.st_dev),std::uint64_t(st.st_ino),std::uint64_t(st.st_size),ns(st.st_mtimespec),ns(st.st_ctimespec)};
#else
    return {std::uint64_t(st.st_dev),std::uint64_t(st.st_ino),std::uint64_t(st.st_size),ns(st.st_mtim),ns(st.st_ctim)};
#endif
#endif
}
std::uint64_t File::size() const {''')
(out/'file.cpp').write_text(s)
p=out/'archive.cpp'
s=p.read_text()
def edit(old,new):
    global s
    assert s.count(old)==1,old
    s=s.replace(old,new)
edit('#include <future>','#include <future>\n#include <chrono>')
edit('    struct Slot {','''    struct Slot {
        std::atomic<bool> requested{false};
        bool keep=false;
        io::File::Version version{};''')
edit('        w.slots=std::move(slots);','''        w.slots=std::move(slots);
        w.stop.store(false,std::memory_order_relaxed);
        // Only pay the reopen cost if the window would tie up more than
        // eight handles per lane. Count files, not directory markers.
        const auto quota=8u*std::min(workers,24u);
        unsigned files=0;
        for(size_t j=0;j<count && files<=quota;++j)
            files+=!tree.entries[base+j].directory;
        const bool compact=files>quota;
        unsigned held=0;
        if(compact)for(size_t j=0;j<count && held<32;++j){
            const auto& item=tree.entries[base+j];
            if(!item.directory && (j<8 || item.size>131072)){w.slots[j].keep=true;++held;}
        }''')
edit('std::launch::async,[&,base,count]','std::launch::async,[&,base,count,compact]')
edit('                io::dispatch(count,workers,1,24,[&]{','''                std::atomic<unsigned> fast{};
                std::atomic<bool> slow{};
                io::dispatch(count,workers,1,24,[&]{''')
edit('                        try{slot.file=acquire(id);}', '''                        try{
                            if(!compact)slot.file=acquire(id);
                            else{
                            auto start=std::chrono::steady_clock::now();
                            auto file=acquire(id);
                            // Cut off speculative opens when the first sampled requests are fast.
                            if(std::chrono::steady_clock::now()-start>std::chrono::microseconds(250))slow.store(true);
                            else if(fast.fetch_add(1)==15 && !slow.load())w.stop.store(true);
                            if(slot.keep || slot.requested.load(std::memory_order_relaxed))slot.file=std::move(file);
                            else{
                                slot.version=file->version();
                                require(slot.version.size==tree.entries[id].size);
                                file->close();
                            }
                            }
                        }''')
edit('                require(bool(slot.file));\n                return std::move(slot.file);','''                if(slot.file)return std::move(slot.file);
                auto file=acquire(id);
                if(file->version()!=slot.version)throw std::runtime_error("AST input changed after opening");
                return file;''')
edit('                slot.state.wait(1,std::memory_order_acquire);','''                if(idle==1)slot.requested.store(true,std::memory_order_relaxed);
                slot.state.wait(1,std::memory_order_acquire);''')
edit('    // One open per path, never one per chunk. An unclaimed slot always',
     '    // The group cursor owns all reads. An unclaimed slot always')
p.write_text(s)
