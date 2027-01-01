from pathlib import Path
import sys
src,dst=map(Path,sys.argv[1:3])
dst.mkdir()
def stage(file,old,new):
    s=(src/file).read_text(encoding='utf8')
    assert s.count(old)==1,old
    (dst/file).write_bytes(s.replace(old,new).encode())
(dst/'main.cpp').write_bytes((src/'main.cpp').read_bytes())
s=(src/'stream.hpp').read_text()
i=s.index('        for(size_t m=0;m<jobs.size();++m){')
j=s.index('            auto storageView=packet(m);',i)
s=s[:i]+'''        const size_t blocked=overlap-std::min(ahead,overlap);
        std::array<size_t,slots> release{};
        for(size_t i=0;i<blocked;++i)release[i]=i+1;
        for(size_t i=blocked;i<overlap;++i)
            std::swap(storage[i],storage[slots+overlap-i-1]);
        if(blocked){
            std::array<U,slots> cost;
            for(size_t i=0;i<jobs.size();++i)cost[i]=weight(jobs[i].raw);
            // Give only the last four releases to the lightest jobs.
            for(size_t i=blocked;i>0 && blocked-i<ahead;--i){
                size_t from=0;
                while(release[from]!=i)++from;
                size_t k=from;
                for(size_t m=0;m<jobs.size();++m)
                    if((!release[m] || release[m]<i) && cost[m]<cost[k])k=m;
                if(k!=from){
                    std::swap(storage[k],storage[from]);
                    std::swap(release[k],release[from]);
                }
            }
        }
        for(size_t m=0;m<jobs.size();++m){
'''+s[j:]
s=s.replace('jobs[m].releaseAt=fork || m>=overlap?0:m+1;', 'jobs[m].releaseAt=release[m];')
(dst/'stream.hpp').write_bytes(s.encode())
