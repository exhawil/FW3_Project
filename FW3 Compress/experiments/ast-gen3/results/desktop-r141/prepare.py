from pathlib import Path
import subprocess,sys
root=Path(__file__).resolve().parent
src=root.parents[3]/'src'
out=Path(sys.argv[1])
mode=int(sys.argv[2])
assert mode in [134,141,142,143]
subprocess.run([sys.executable,str(root.parent/'desktop-r135/disk.py'),str(out),'134'],check=True)
for f in ['main.cpp','ast_commands.h']:
 (out/f).write_bytes((src/f).read_bytes())
def patch(file,a,b):
 p=out/file
 s=p.read_text(encoding='utf8')
 assert s.count(a)==1,a
 p.write_text(s.replace(a,b),encoding='utf8')
if mode==141:
 patch('main.cpp','static bool publish_new_small_file', '''struct Timer {
    long long start=now();
    static long long now(){return chrono::duration_cast<chrono::nanoseconds>(chrono::steady_clock::now().time_since_epoch()).count();}
    void mark(int i){
        auto t=now(); times[i]+=t-start; ++counts[i];start=t;
    }
    inline static atomic<long long> times[10],counts[10];
    static void dump(){
        for(int i=0;i<10;++i)fprintf(stderr,"T,%d,%lld,%.4f\\n",i,counts[i].load(),times[i].load()*1e-6);
    }
};
static bool publish_new_small_file''')
 def main(a,b):patch('main.cpp',a,b)
 def ast(a,b):patch('ast_commands.h',a,b)
 main('    // The data has already passed CRC','    Timer t;\n    // The data has already passed CRC')
 main('    if(!bytes.empty() && !write_output(file.h','    t.mark(0);\n    if(!bytes.empty() && !write_output(file.h')
 main('    restore_modified(file.h,entry.modified);\n    if(cancelled())fail("Cancelled");\n    FILE_DISPOSITION','    t.mark(1);restore_modified(file.h,entry.modified);t.mark(2);\n    if(cancelled())fail("Cancelled");\n    FILE_DISPOSITION')
 main('    advance(bytes.size());\n    return true;', '    t.mark(3);CloseHandle(file.h);file.h=INVALID_HANDLE_VALUE;t.mark(4);\n    advance(bytes.size());\n    return true;')
 ast('    vector<Target> targets;','    Timer totalTime;\n    vector<Target> targets;')
 ast('        auto& t=targets.at(i);','        Timer timer;\n        auto& t=targets.at(i);')
 ast('        if(!t.pending)t.pending=make_unique<Pending>(t.path,changedOnly && t.overwrite,t.size);','        if(!t.pending){t.pending=make_unique<Pending>(t.path,changedOnly && t.overwrite,t.size);timer.mark(5);}')
 ast('        t.pending->written+=data.size();\n        if(last)', '        timer.mark(6);\n        t.pending->written+=data.size();\n        if(last)')
 ast('            t.pending->temp->commit(t.path,t.overwrite);','            t.pending->temp->commit(t.path,t.overwrite);timer.mark(7);')
 ast('    restore_directory_times(times);','    restore_directory_times(times);totalTime.mark(8);Timer::dump();')
 patch('archive.cpp','#include "stream_api.hpp"','#include "stream_api.hpp"\n#include <chrono>\n#include <cstdio>')
 patch('archive.cpp','    auto scatter=[&](View data){','''    auto now=[](){return std::chrono::steady_clock::now();};
    auto begin=now();
    auto scatter=[&](View data){
        auto t=now();
        auto first=output.id;''')
 patch('archive.cpp','    };\n    decode(in,','''        fprintf(stderr,"B,%zu,%zu,%zu,%.4f,%.4f\\n",first,output.id,data.size(),std::chrono::duration<double,std::milli>(t-begin).count(),std::chrono::duration<double,std::milli>(now()-t).count());
    };
    decode(in,''')

if mode>=142:
 for f in ['archive.hpp','stream_api.hpp']:
  (out/f).write_bytes((src.parent/'AST/Gen3'/f).read_bytes())
 slot='size_t,' if mode==142 else ''
 patch('archive.hpp','    bool freshLocalNtfs=false;', '''    bool freshLocalNtfs=false;
    std::function<void('''+slot+'''size_t,const ast::io::DirectoryPlan&)> reserve;''')
 patch('archive.cpp','#include <set>','#include <set>\n#include <future>')
 if mode==143:
  schedule=(root/'lookahead.inc').read_text().rstrip()
  original='''    Cursor output{tree.entries};
    auto scatter=[&](View data){
        output.batch(data.size(),workers,[&](Slice s){
            if(extraction && !extraction->selected.empty() && !extraction->selected[s.id])return;
            sink(s.id,s.offset,data.subspan(s.start,s.length),s.last,plan);
        });
    };'''
  patch('archive.cpp',original,schedule)
 else:
  patch('archive.cpp','    Cursor output{tree.entries};','''    Cursor output{tree.entries};
    std::vector<size_t> ahead;
    U start=0;
    std::future<void> opening;
    if(extraction && extraction->freshLocalNtfs && extraction->reserve &&
       workers>=4 && h.raw>=(64u<<20) && extraction->selected.empty()){
        U pos=0;
        for(size_t i=0;i<rows.size() && ahead.size()<1024;++i){
            auto& row=rows[i];
            if(row.directory)continue;
            if(pos>=(64u<<20) && row.size<=131072){
                if(ahead.empty())start=pos;
                ahead.push_back(i);
            }
            pos+=row.size;
        }
        if(ahead.size()>=64){
            opening=std::async(std::launch::async,[&]{
                io::dispatch(ahead.size(),std::min(4u,workers/2),1,4,[&]{
                    return [&](size_t slot){extraction->reserve(slot,ahead[slot],plan);};
                });
            });
        }
    }
    U sent=0;''')
  patch('archive.cpp','        output.batch(data.size()', '''        sent+=data.size();
        if(opening.valid() && sent>=start)opening.get();
        output.batch(data.size()''')
 patch('main.cpp','static bool publish_new_small_file', '''static HANDLE create_reserved_output(const fs::path& dest) {
    return CreateFileW(dest.c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
}
static bool publish_new_small_file''')
 patch('main.cpp','''                                   atomic<bool>& supported) {
    if(!supported.load(memory_order_relaxed))return false;
    Handle file;
    // The data has already passed CRC verification. An unfinished file is
    // unreadable to other handles and is deleted when this handle closes.
    file.h=CreateFileW(dest.c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_DELETE_ON_CLOSE,nullptr);''','''                                   atomic<bool>& supported,Handle* reserved=nullptr) {
    Handle file;
    if(reserved)file.h=exchange(reserved->h,INVALID_HANDLE_VALUE);
    if(!supported.load(memory_order_relaxed))return false;
    // Only a complete, verified file can clear delete-on-close.
    if(file.h==INVALID_HANDLE_VALUE)file.h=create_reserved_output(dest);''')
 if mode==143:
  patch('ast_commands.h','    unique_ptr<Pending> pending;', '    unique_ptr<Pending> pending;\n    unique_ptr<Handle> reserved;')
  patch('ast_commands.h','    extraction.finish=', '''    extraction.reserve=[&](size_t i,const auto& plan) {
        if(cancelled())fail("Cancelled");
        auto& t=targets.at(i);
        auto file=make_unique<Handle>();
        file->h=create_reserved_output(plan.output(output,i));
        if(file->h!=INVALID_HANDLE_VALUE)t.reserved=move(file);
    };
    extraction.finish=''')
  patch('ast_commands.h','        if(!offset && last && !t.pending && !t.overwrite && direct.load(memory_order_relaxed)) {','''        // Split files still use the rename transaction.
        if(!last)t.reserved.reset();
        if(!offset && last && !t.pending && !t.overwrite && (t.reserved || direct.load(memory_order_relaxed))) {''')
  patch('ast_commands.h','publish_new_small_file(info,t.path,data,direct)','publish_new_small_file(info,t.path,data,direct,t.reserved.get())')
 else:
  patch('ast_commands.h','    unique_ptr<Pending> pending;', '    unique_ptr<Pending> pending;\n    Handle* reserved=nullptr;')
  patch('ast_commands.h','    extraction.finish=', '''    unique_ptr<Handle[]> held;
    extraction.reserve=[&](size_t slot,size_t i,const auto& plan) {
        if(cancelled())fail("Cancelled");
        auto& t=targets.at(i);
        auto& file=held[slot];
        file.h=create_reserved_output(plan.output(output,i));
        if(file.h!=INVALID_HANDLE_VALUE)t.reserved=&file;
    };
    extraction.finish=''')
  patch('ast_commands.h','        targets.resize(rows.size());','''        if(extraction.freshLocalNtfs && threads>=4)held=make_unique<Handle[]>(1024);
        targets.resize(rows.size());''')
  patch('ast_commands.h','        if(!offset && last && !t.pending && !t.overwrite && direct.load(memory_order_relaxed)) {','''        // Split files still use the rename transaction.
        if(t.reserved && !last) {
            CloseHandle(exchange(t.reserved->h,INVALID_HANDLE_VALUE));
            t.reserved=nullptr;
        }
        if(!offset && last && !t.pending && !t.overwrite && (t.reserved || direct.load(memory_order_relaxed))) {''')
  patch('ast_commands.h','publish_new_small_file(info,t.path,data,direct)','publish_new_small_file(info,t.path,data,direct,t.reserved)')
