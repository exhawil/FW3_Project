from pathlib import Path
import sys,subprocess
out=Path(sys.argv[1])
lab=Path(__file__).resolve().parent
subprocess.run([sys.executable,'-X','utf8',str(lab.parent/'desktop-r157/candidate.py'),str(out)],check=True)
def change(name,*edits):
    p=out/name
    s=p.read_text()
    for old,new in edits:
        assert s.count(old)==1,old
        s=s.replace(old,new)
    p.write_text(s)
change('main.cpp',('TemporaryOutput(const fs::path& dest,Handle* h):','TemporaryOutput(const fs::path& dest,Handle* h,DWORD flags=0):'),
    ('FILE_ATTRIBUTE_NORMAL,&slot);','FILE_ATTRIBUTE_NORMAL|flags,&slot);'))
change('ast_commands.h',
    ('Pending(const fs::path& path,bool compare,uint64_t size) {','''bool uncached=false;
    unique_ptr<unsigned char[]> stage;
    unsigned char* block=nullptr;
    size_t used=0;
    void write_piece(const fs::path& path,span<const unsigned char> data,bool last) {
        auto issue=[&](const unsigned char* p,size_t n){
            if(n && !write_output(file.h,p,DWORD(n),&path))fail("Cannot write AST output");
        };
        if(!uncached){issue(data.data(),data.size());return;}
        const auto finalSize=written+data.size();
        constexpr size_t page=4096,capacity=4u<<20;
        while(!data.empty()){
            if(!used && uintptr_t(data.data())%page==0 && data.size()>=page){
                size_t n=data.size()/page*page;
                issue(data.data(),n);data=data.subspan(n);
                continue;
            }
            if(!used && last && data.size()<page){
                alignas(4096) unsigned char tail[page]{};
                memcpy(tail,data.data(),data.size());
                issue(tail,page);
                data={};break;
            }
            if(!block){
                stage=make_unique_for_overwrite<unsigned char[]>(capacity+page);
                block=stage.get()+((-uintptr_t(stage.get()))&(page-1));
            }
            auto n=min(data.size(),capacity-used);
            memcpy(block+used,data.data(),n);
            used+=n;
            data=data.subspan(n);
            if(used==capacity){issue(block,used);used=0;}
        }
        if(last){
            if(used){
                const auto padded=(used+page-1)&~(page-1);
                memset(block+used,0,padded-used);
                issue(block,padded);
            }
            if(finalSize%page){
                    FILE_END_OF_FILE_INFO eof{};
                    eof.EndOfFile.QuadPart=finalSize;
                    if(!SetFileInformationByHandle(file.h,FileEndOfFileInfo,&eof,sizeof(eof))){
                        outputStorageError.capture(GetLastError(),&path,file.h);
                        fail("Cannot size AST output");
                    }
            }
            LARGE_INTEGER actual{};
            if(!GetFileSizeEx(file.h,&actual) || uint64_t(actual.QuadPart)!=finalSize)
                fail("Unexpected AST output length");
        }
    }
    Pending(const fs::path& path,bool compare,uint64_t size,DWORD flags) {'''),
    ('        temp.emplace(path,&file);\n    }\n    void closeExisting','''        uncached=flags==FILE_FLAG_NO_BUFFERING;
        temp.emplace(path,&file,flags);
    }
    void closeExisting'''),
    ('    bool lazy=false;', '''    bool lazy=false;
    bool native=false;'''),
    ('        direct=local_ntfs(output);','''        direct=local_ntfs(output);
        if(lazy && direct && includePaths.empty()){
            wchar_t volume[MAX_PATH];
            DWORD cluster,sector,free,total;
            auto attrs=GetFileAttributesW(output.c_str());
            native=attrs!=INVALID_FILE_ATTRIBUTES &&
                !(attrs&(FILE_ATTRIBUTE_COMPRESSED|FILE_ATTRIBUTE_ENCRYPTED|FILE_ATTRIBUTE_REPARSE_POINT)) &&
                GetVolumePathNameW(output.c_str(),volume,MAX_PATH) &&
                GetDiskFreeSpaceW(volume,&cluster,&sector,&free,&total) && sector && 4096%sector==0;
        }'''),
    ('        if(!t.pending)t.pending=make_unique<Pending>(t.path,changedOnly && t.overwrite,t.size);','''        if(!t.pending){
            DWORD flags=0;
            if(native && !t.overwrite && t.size>=(32ull<<20)){
                flags=FILE_FLAG_NO_BUFFERING;
            }
            t.pending=make_unique<Pending>(t.path,changedOnly && t.overwrite,t.size,flags);
        }'''),
    ('''        if(!data.empty() && !write_output(h,data.data(),DWORD(data.size()),&t.path))
            fail("Cannot write AST output");''','''        t.pending->write_piece(t.path,data,last);'''))
