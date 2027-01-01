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
        for(size_t i=blocked;i<overlap;++i)
            std::swap(storage[i],storage[slots+overlap-i-1]);
        if(blocked){
            struct Rank {size_t index; U score;};
            std::array<Rank,slots> rank;
            for(size_t i=0;i<jobs.size();++i)rank[i]={i,weight(jobs[i].raw)};
            std::sort(rank.begin(),rank.begin()+jobs.size(),[](Rank a,Rank b){
                return a.score!=b.score?a.score>b.score:a.index<b.index;
            });
            std::array<std::unique_ptr<B[]>,slots> owners;
            for(size_t i=0;i<jobs.size();++i){
                size_t m=(i+blocked)%jobs.size();
                auto k=rank[i].index;
                owners[k]=std::move(storage[m]);
                if(m<blocked)release[k]=m+1;
            }
            for(size_t i=0;i<jobs.size();++i)storage[i]=std::move(owners[i]);
        }
        for(size_t m=0;m<jobs.size();++m){
'''+s[j:]
s=s.replace('jobs[m].releaseAt=fork || m>=overlap?0:m+1;', 'jobs[m].releaseAt=release[m];')
(dst/'stream.hpp').write_bytes(s.encode())
