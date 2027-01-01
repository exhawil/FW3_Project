from pathlib import Path
exec(Path(__file__).with_name('drive.py').read_text())
patch('schedule.hpp','bool ranked=false,bool compact=false){','bool ranked=false,bool compact=false,std::span<const B> localIndex={}){')
patch('schedule.hpp','                    need(span.back<=i%cohort);','''                    need(localIndex.empty() || (localIndex.size()==jobs.size() && localIndex[i]<=i));
                    need(span.back<=(localIndex.empty()?i:localIndex[i])%cohort);''')
patch('stream.hpp','        pool.run(batch.jobs,Islands,false,pending.valid()?&fence:nullptr);','''        if constexpr(borrow && directOut && requires{pool.submit(batch,offsets,buf);}){
            static_assert(requires{dst.keepsPrior();});
            pool.submit(batch,offsets,buf);
            left-=n;prior={buf,n};continue;
        }else pool.run(batch.jobs,Islands,false,pending.valid()?&fence:nullptr);''')
patch('resident.hpp','// A caller owns', (lab/'window.inc').read_text()+'\n// A caller owns')
main=main.replace('int wmain(','''static auto restoreArm(U arm,View x,Out y,auto& pool){
    if(!arm)return resident::restore(x,y,pool);
    resident::Borrowed src{x};resident::Reserved dst(y);
    resident::Pending pending{pool,arm};
    auto stats=unpack(src,dst,pending);
    pending.flush();
    need(dst.data.empty() && !src.left());
    return stats;
}
int wmain(''')
(dst/'batch.cpp').write_text(main)
