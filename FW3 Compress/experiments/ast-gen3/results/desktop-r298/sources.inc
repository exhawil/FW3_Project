    if(dir==L"inf" || dir==L"wide" || dir==L"mof" || dir==L"kor" || dir==L"eng" || dir==L"ttc" || dir==L"nls" || dir==L"admx"){
        wchar_t root[MAX_PATH];auto n=GetWindowsDirectoryW(root,MAX_PATH);need(n && n<MAX_PATH);
        auto base=fs::path(root)/(dir==L"mof"?L"System32/wbem":dir==L"kor"?L"System32/wbem/ko-KR":
            dir==L"eng"?L"System32/wbem/en-US":dir==L"ttc"?L"Fonts":dir==L"nls"?L"System32":
            dir==L"admx"?L"PolicyDefinitions":L"INF");
        auto ext=dir==L"mof"?L".mof":dir==L"eng"||dir==L"kor"?L".mfl":dir==L"ttc"?L".ttc":
            dir==L"nls"?L".nls":dir==L"admx"?L".admx":L".inf";
        std::vector<fs::path> files;
        for(auto& f:fs::directory_iterator(base,fs::directory_options::skip_permission_denied)){
            if(!f.is_regular_file() || _wcsicmp(f.path().extension().c_str(),ext)!=0 || !f.file_size() ||
                (GetFileAttributesW(f.path().c_str())&FILE_ATTRIBUTE_REPARSE_POINT))continue;
            files.push_back(f.path());
        }
        std::sort(files.begin(),files.end());
        for(auto& f:files){
            std::ifstream file(f,std::ios::binary);if(!file)continue;
            if(dir==L"wide" && (file.get()!=255 || file.get()!=254))continue;
            add(f);
        }
        need(b.size()>=262144);return b;
    }
