    if(dir==L"repository" || dir==L"jumbo"){
        wchar_t w[MAX_PATH];auto n=GetWindowsDirectoryW(w,MAX_PATH);need(n && n<MAX_PATH);
        auto base=fs::path(w)/L"System32";
        bool jumbo=dir==L"jumbo";
        if(!jumbo)base/=L"DriverStore/FileRepository";
        auto opts=fs::directory_options::skip_permission_denied;
        std::vector<fs::path> set;
        for(auto it=fs::recursive_directory_iterator(base,opts);it!=fs::recursive_directory_iterator();++it){
            auto f=it->path();
            if(GetFileAttributesW(f.c_str())&FILE_ATTRIBUTE_REPARSE_POINT){
                it.disable_recursion_pending();continue;
            }
            if(it->is_directory()){
                if(jumbo)it.disable_recursion_pending();
                continue;
            }
            if(!it->is_regular_file() || _wcsicmp(f.extension().c_str(),L".dll"))continue;
            auto z=it->file_size();
            if(z>(jumbo?(16u<<20):32768u) && z<=(jumbo?(128u<<20):(16u<<20)))set.push_back(f);
        }
        std::sort(set.begin(),set.end());
        std::unordered_set<uint64_t> seen;
        for(auto& path:set){
            if(!std::ifstream(path,std::ios::binary))continue;
            auto start=pos;
            add(path);
            if(!seen.insert(hash(View(b).subspan(start))).second){b.resize(start);pos=start;}
            if(pos>=256u<<20)break;
        }
        need(pos>=16u<<20);
        return b;
    }
