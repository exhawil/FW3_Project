from pathlib import Path
exec(Path(__file__).with_name('graph.py').read_text())
patch('schedule.hpp','// Only the initiating thread constructs','''// Bound the dependency graph and the longest possible chain.
// Each edge points strictly backwards in packet order.
constexpr size_t maxJoinedJobs=384;
// Only the initiating thread constructs''')
patch('schedule.hpp','jobs.size()<=384','jobs.size()<=maxJoinedJobs')
patch('resident.hpp','    unsigned limit;', '''    static constexpr unsigned limit=8;
    static_assert(limit*slots<=maxJoinedJobs && slots<=256);''')
patch('resident.hpp','''    Pending(Team& p,unsigned n):pool(p),limit(n){
        need(n && n<=16);''','''    Pending(Team& p,size_t bytes):pool(p){
        size_t n=std::min<size_t>(limit,1+(bytes-1)/groupBytes);''')
patch('resident.hpp','    auto stats=unpack(source,dest,pool);','''    Counts stats;
    if constexpr(borrow && directOut){
        if(!pool.serial() && output.size()>groupBytes){
            Pending pending{pool,output.size()};
            stats=unpack(source,dest,pending);
            pending.flush();
        }else stats=unpack(source,dest,pool);
    }else stats=unpack(source,dest,pool);''')
main=main[:main.index('    if(!arm)return resident::restore')]+'''    if(arm)return resident::restore(x,y,pool);
    resident::Borrowed src{x};resident::Reserved dst(y);
    auto stats=unpack(src,dst,pool);
    need(dst.data.empty() && !src.left());
    return stats;
}
'''+main[main.index('int wmain('):]
(dst/'auto.cpp').write_text(main)
