from pathlib import Path
import sys
src,dst=map(Path,sys.argv[1:3])
dst.mkdir()
(dst/'main.cpp').write_bytes((src/'main.cpp').read_bytes())
s=(src/'stream.hpp').read_text()
s=s.replace('    emit(dst,~tag);',r'''    emit(dst,~tag);
    constexpr auto bytes=room+header+3*page;
    SYSTEM_INFO sys{};
    GetSystemInfo(&sys);
    need(sys.dwPageSize==page);
    std::vector<PSAPI_WORKING_SET_EX_INFORMATION> pages;
    size_t buffers=0;
    for(auto& ptr:packetsOut.storage)if(ptr){
        ++buffers;
        auto a=uintptr_t(ptr.get());
        auto end=a+bytes;
        for(auto q=(a+page-1)&~uintptr_t(page-1);q+page<=end;q+=page){
            PSAPI_WORKING_SET_EX_INFORMATION item{};
            item.VirtualAddress=(void*)q;
            pages.push_back(item);
        }
    }
    need(!pages.empty() && QueryWorkingSetEx(GetCurrentProcess(),pages.data(),DWORD(pages.size()*sizeof(pages[0]))));
    size_t resident=0;
    for(auto& q:pages)resident+=q.VirtualAttributes.Valid;
    auto f=std::fopen("storage.csv","a");
    need(f);
    fprintf(f,"%zu,%zu,%zu\n",buffers,pages.size(),resident);
    need(!fclose(f));''')
(dst/'stream.hpp').write_bytes(s.encode())
