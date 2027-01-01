    if(dir==L"xml" || dir==L"policy16"){
        wchar_t root[MAX_PATH];auto n=GetWindowsDirectoryW(root,MAX_PATH);need(n && n<MAX_PATH);
        bool wide=dir==L"policy16";
        auto base=fs::path(root)/(wide?L"PolicyDefinitions":L"System32");
        std::vector<fs::path> all;
        for(auto& f:fs::recursive_directory_iterator(base,fs::directory_options::skip_permission_denied)){
            auto p=f.path();
            if(!wide && p.parent_path()!=base)continue;
            if(!f.is_regular_file() || GetFileAttributesW(p.c_str())&FILE_ATTRIBUTE_REPARSE_POINT)continue;
            if(!_wcsicmp(p.extension().c_str(),wide?L".adml":L".xml"))all.push_back(p);
        }
        std::sort(all.begin(),all.end());
        for(auto& p:all){
            auto z=fs::file_size(p);if(!z || z>(32u<<20))continue;
            std::ifstream f(p,std::ios::binary);if(!f)continue;
            if(!wide){add(p);continue;}
            Bytes buf(z);
            if(!f.read((char*)buf.data(),z))continue;
            if(z>=2 && buf[0]==255 && buf[1]==254){b.insert(b.end(),buf.begin(),buf.end());continue;}
            std::wstring text(z,0);
            int m=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,(char*)buf.data(),int(z),text.data(),int(z));
            if(m>0)b.insert(b.end(),(B*)text.data(),(B*)text.data()+2*m);
        }
        need(b.size()>=262144);return b;
    }
