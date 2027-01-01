from pathlib import Path
import runpy,sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
prev=lab.parent/'desktop-r688'
runpy.run_path(str(prev/'final.py'))
main=(dst/'final.cpp').read_text()
def patch(file,a,b):
    p=dst/file
    s=p.read_text()
    assert s.count(a)==1,(file,a)
    p.write_text(s.replace(a,b))
def driver(s):
    return s.replace('        auto c=Clock::now();','        decoder.option=arm;\n        auto c=Clock::now();')
def sub(a,b):patch('schedule.hpp',a,b)
at='    if(dir==L"nci" ||'
assert main.count(at)==1
main=main.replace(at,'''    if(dir==L"framework" || dir==L"packages"){
        wchar_t w[MAX_PATH];auto n=GetWindowsDirectoryW(w,MAX_PATH);need(n && n<MAX_PATH);
        auto base=fs::path(w)/(dir==L"framework"?L"Microsoft.NET/Framework64":L"System32/DriverStore/FileRepository");
        auto ext=dir==L"framework"?L".dll":L".sys";
        std::vector<fs::path> all;
        for(fs::recursive_directory_iterator it(base,fs::directory_options::skip_permission_denied),end;it!=end;++it){
            auto f=it->path();
            if(GetFileAttributesW(f.c_str())&FILE_ATTRIBUTE_REPARSE_POINT){it.disable_recursion_pending();continue;}
            if(it->is_regular_file() && !_wcsicmp(f.extension().c_str(),ext) && it->file_size()<=134217728)all.push_back(f);
        }
        std::sort(all.begin(),all.end());
        std::unordered_set<uint64_t> seen;
        for(auto& f:all){
            if(!std::ifstream(f,std::ios::binary))continue;
            auto old=pos;add(f);
            if(!seen.insert(hash(View(b).subspan(old))).second){b.resize(old);pos=old;}
            if(pos>=256u<<20)break;
        }
        need(pos>0);
        return b;
    }
'''+at)
main=main.replace('dir==L"framework" || dir==L"packages"','dir==L"winexe" || dir==L"sysapps" || dir==L"wowexe"')
main=main.replace('dir==L"framework"?L"Microsoft.NET/Framework64":L"System32/DriverStore/FileRepository"','dir==L"winexe"?L"WinSxS":dir==L"wowexe"?L"SysWOW64":L"SystemApps"')
main=main.replace('dir==L"framework"?L".dll":L".sys"','dir==L"sysapps"?L".dll":L".exe"')
