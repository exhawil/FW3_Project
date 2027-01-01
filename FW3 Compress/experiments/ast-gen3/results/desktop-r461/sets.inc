    if(dir==L"components" || dir==L"legacy32" || dir==L"locale"){
        wchar_t root[MAX_PATH];auto n=GetWindowsDirectoryW(root,MAX_PATH);need(n && n<MAX_PATH);
        auto base=fs::path(root)/L"WinSxS";
        bool locale=dir==L"locale";
        std::vector<fs::path> all;
        auto opts=fs::directory_options::skip_permission_denied;
        for(auto& sub:fs::directory_iterator(base,opts)){
            auto p=sub.path();
            if(!sub.is_directory() || (GetFileAttributesW(p.c_str())&FILE_ATTRIBUTE_REPARSE_POINT))continue;
            auto name=p.filename().wstring();
            if(!locale && !name.starts_with(dir==L"components"?L"amd64_":L"x86_"))continue;
            if(locale && name.find(L"_en-us_")==name.npos && name.find(L"_ko-kr_")==name.npos)continue;
            for(auto& f:fs::directory_iterator(p,opts)){
                auto path=f.path();
                if(GetFileAttributesW(path.c_str())&FILE_ATTRIBUTE_REPARSE_POINT)continue;
                if(f.is_regular_file() && !_wcsicmp(path.extension().c_str(),locale?L".mui":L".dll"))all.push_back(path);
            }
        }
        std::sort(all.begin(),all.end());
        std::unordered_set<uint64_t> used;
        for(auto& path:all){
            std::error_code ec;
            auto z=fs::file_size(path,ec);
            if(ec || z<4096 || z>(20u<<20) || !std::ifstream(path,std::ios::binary))continue;
            size_t start=pos;add(path);
            if(!used.insert(hash(View(b).subspan(start))).second){pos=start;b.resize(start);}
            if(pos>=(dir==L"legacy32"?184u:216u)*1048576)break;
        }
        need(pos>8u<<20);
        return b;
    }
    if(dir==L"raster"){
        b.resize(204u<<20);
        U rng=42121;
        for(size_t i=0;i<b.size();i+=4){
            rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;
            U x=(i/4)%4096,y=U(i/16384),shift=((y/688)%4)*2;
            b[i]=B((x>>shift)+(y>>2));b[i+1]=B((y>>1)+((rng&31)>>shift));
            b[i+2]=B((x+y)>>(1+shift));b[i+3]=255;
        }
        return b;
    }
