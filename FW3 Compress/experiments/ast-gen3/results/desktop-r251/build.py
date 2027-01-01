from pathlib import Path
import sys,subprocess
out=Path(sys.argv[1]);lab=Path(__file__).resolve().parent
subprocess.run([sys.executable,'-X','utf8',str(lab.parent/'desktop-r212/candidate.py'),str(out)],check=True)
p=out/'stream/stream.hpp'
s=p.read_text()
def edit(a,b):
    global s
    assert s.count(a)==1,a
    s=s.replace(a,b)
def modify(name,*pairs):
    global s
    path=out/name
    s=path.read_text(encoding='utf8')
    for a,b in pairs:edit(a,b)
    path.write_text(s,encoding='utf8')
modify('main.cpp',('TemporaryOutput(const fs::path& dest,Handle* h):','TemporaryOutput(const fs::path& dest,Handle* h,DWORD flags=0):'),('FILE_ATTRIBUTE_NORMAL,&slot);','FILE_ATTRIBUTE_NORMAL|flags,&slot);'))
modify('ast_commands.h',('    TemporaryOutput tmp(dest,&file);','''    bool bypass=total(rows)>=(128ull<<20) && threads>=4 && [&]{
        wchar_t volume[MAX_PATH]{},name[32]{};
        DWORD cluster=0,sector=0,freeClusters=0,all=0;
        return GetVolumePathNameW(dest.parent_path().c_str(),volume,MAX_PATH) &&
            GetDriveTypeW(volume)==DRIVE_FIXED &&
            GetVolumeInformationW(volume,nullptr,0,nullptr,nullptr,nullptr,name,32) &&
            !wcscmp(name,L"NTFS") &&
            GetDiskFreeSpaceW(volume,&cluster,&sector,&freeClusters,&all) && sector && !(4096%sector);
    }();
    TemporaryOutput tmp(dest,&file,bypass?FILE_FLAG_NO_BUFFERING:0);'''),
('        advance(n);\n    });','        advance(n);\n    },bypass);'))
modify('archive.hpp',('& progress);','& progress,bool direct);'))
modify('archive.cpp',('& progress){','& progress,bool direct){'),('    io::File out(handle);','    io::File out(handle);\n    if(direct)out.startDirect(sizeof(h));'))
modify('file.hpp',('    bool concurrent=false;','''    bool concurrent=false;
    struct Sink;
    std::unique_ptr<Sink> sink;'''),('    explicit File(void* outputHandle);','''    explicit File(void* outputHandle);
    void startDirect(size_t n);
    void packet(std::uint64_t offset,std::span<std::uint8_t> padded);
    bool aligned()const{return bool(sink);}'''))
modify('file.cpp',('void File::write(std::uint64_t pos,std::span<const std::uint8_t> buf) const {transfer<true>(handle,pos,buf);}',(lab/'sink.inc').read_text()+'''
void File::write(std::uint64_t pos,std::span<const std::uint8_t> buf) const {
    if(!sink)transfer<true>(handle,pos,buf);
    else if(!pos)sink->finish(buf);
    else sink->append(pos,buf,false);
}'''))
if aligned:
    modify('stream.cpp',('    const Charge& charge;\n    void write(View data){','''    const Charge& charge;
    bool alignDirect()const{return file.aligned();}
    void sendPacket(Buffer padded){
        ast3::need(padded.size()>ast3::page && padded.size()-ast3::page<=INT64_MAX-pos);
        file.packet(pos,padded);
        pos+=padded.size()-ast3::page;
    }
    void write(View data){'''))
    modify('stream/stream.hpp',('if(dst.alignDirect())phase=16;', 'if(dst.alignDirect())phase=dst.pos&4095;'))
