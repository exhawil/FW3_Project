from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
sys.argv.append('clean')
exec((lab/'driver.py').read_text())
s=(dst/'clean.cpp').read_text()
pos=s.index('    if(dir==L"wow"')
end=s.index('static double ms',pos)
s=s[:pos]+'''    if(dir==L"rows" || dir==L"ragged"){
        // Stress the exact short-copy path on changed bytes at either end
        // of words, with breakpoints straddling block and frame boundaries.
        U seed=929701;
        auto rnd=[&](){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;};
        bool ragged=dir==L"ragged";
        for(unsigned block=0;block<513;++block){
            size_t offset=b.size(),n=(128u<<10)+(ragged?int(rnd()%47)-23:0);
            unsigned stride=ragged?1+rnd()%63:4+block%2;
            b.resize(offset+n);
            auto row=&b[offset];
            for(size_t i=0;i<n;++i){
                if(i<stride || i%stride<1+(stride==5) || (ragged && rnd()%71==0))
                    row[i]=B(rnd());
                else row[i]=row[i-stride];
            }
        }
    }else if(dir==L"mui" || dir==L"nls"){
        wchar_t root[MAX_PATH];auto n=GetWindowsDirectoryW(root,MAX_PATH);need(n && n<MAX_PATH);
        auto sys=fs::path(root)/L"System32";
        std::vector<fs::path> files;
        for(auto sub:{L"en-US",L"ko-KR",L""}){
            if(bool(*sub)!=(dir==L"mui"))continue;
            if(!fs::is_directory(sys/sub))continue;
            for(auto& f:fs::directory_iterator(sys/sub,fs::directory_options::skip_permission_denied)){
                if(!f.is_regular_file() || (GetFileAttributesW(f.path().c_str())&FILE_ATTRIBUTE_REPARSE_POINT))continue;
                auto ext=f.path().extension();
                if((dir==L"mui"?ext==L".mui":ext==L".nls") && f.file_size()>256)files.push_back(f.path());
            }
        }
        std::sort(files.begin(),files.end());
        for(auto& f:files){
            if(!std::ifstream(f,std::ios::binary))continue;
            add(f);if(pos>=256u<<20)break;
        }
        need(pos>1u<<20);
    }else need(false);
    return b;
}
'''+s[end:]
(dst/'stress.cpp').write_text(s)
(lab/'stress.ps1').write_text((lab/'clean.ps1').read_text().replace('clean.cpp','stress.cpp').replace('clean.exe','stress.exe'))
