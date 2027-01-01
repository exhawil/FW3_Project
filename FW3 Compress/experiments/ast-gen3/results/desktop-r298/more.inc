    if(dir==L"longwords"){
        b.resize((290u<<20)+301);
        U r=41571;
        for(size_t i=0;i<b.size();i++){
            r^=r<<13;r^=r>>17;r^=r<<5;
            b[i]=((i&1) && (i>>20)%31!=11)?B(0):B(32+r%95);
        }
        return b;
    }
    if(dir==L"unseen"){
        wchar_t root[MAX_PATH];auto n=GetWindowsDirectoryW(root,MAX_PATH);need(n && n<MAX_PATH);
        std::unordered_set<uint64_t> seen;
        auto read=[&](const wchar_t* sub,bool skip){
            auto base=fs::path(root)/sub;
            std::vector<fs::path> all;
            std::error_code ec;
            for(auto it=fs::recursive_directory_iterator(base,fs::directory_options::skip_permission_denied,ec);
                !ec && it!=fs::recursive_directory_iterator();it.increment(ec)){
                auto p=it->path();
                auto attr=GetFileAttributesW(p.c_str());
                if(attr&FILE_ATTRIBUTE_REPARSE_POINT){it.disable_recursion_pending();continue;}
                if(!it->is_regular_file())continue;
                auto e=p.extension().wstring();
                if(!_wcsicmp(e.c_str(),L".inf") || !_wcsicmp(e.c_str(),L".mof") || !_wcsicmp(e.c_str(),L".mfl")
                    || !_wcsicmp(e.c_str(),L".psd1") || !_wcsicmp(e.c_str(),L".psm1")
                    || !_wcsicmp(e.c_str(),L".ps1xml") || !_wcsicmp(e.c_str(),L".cdxml"))all.push_back(p);
            }
            std::sort(all.begin(),all.end());
            size_t count=0,start=b.size();
            for(auto& p:all){
                auto z=fs::file_size(p,ec);if(ec || z<2 || z>(32u<<20))continue;
                std::ifstream f(p,std::ios::binary);Bytes a(z);
                if(!f.read((char*)a.data(),z) || a[0]!=255 || a[1]!=254 || !seen.insert(hash(a)).second || skip)continue;
                if(b.size()+z>(256u<<20))break;
                b.insert(b.end(),a.begin(),a.end());++count;
            }
            std::fprintf(stderr,"%zu %zu\n",count,b.size()-start);
        };
        read(L"INF",true);read(L"System32/wbem",true);
        read(L"System32/DriverStore/FileRepository",false);
        read(L"SysWOW64/wbem",false);read(L"System32/WindowsPowerShell/v1.0",false);
        need(b.size()>=262144);return b;
    }
