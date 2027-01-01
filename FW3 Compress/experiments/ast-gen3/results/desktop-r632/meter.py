from pathlib import Path
exec(Path(__file__).with_name('tools.py').read_text())
patch('duo-build.ps1','    Save-BorderFile duo-enc.c $c',r'''    $c=Edit-BorderText $c '    BYTE* const original = zc->seqStore.litStart;' '    extern unsigned long long tick632(void);extern void note632(size_t,size_t,size_t,unsigned long long,unsigned long long);unsigned long long stamp=tick632(),until=stamp;size_t literal632=0;BYTE* const original = zc->seqStore.litStart;'
    $c=Edit-BorderText $c '        bss=ZSTD_buildSeqStore(zc,src,srcSize);' '        bss=ZSTD_buildSeqStore(zc,src,srcSize);until=tick632();'
    $c=Edit-BorderText $c '    commandStore=&zc->seqStore;' '    literal632=(size_t)(zc->seqStore.lit-original);commandStore=&zc->seqStore;'
    $c=Edit-BorderText $c '    if (!ZSTD_isError(cSize) && cSize > 1) {' '    if(!ZSTD_isError(cSize))note632(srcSize,cSize,literal632,until-stamp,tick632()-until);if (!ZSTD_isError(cSize) && cSize > 1) {'
    Save-BorderFile duo-enc.c $c''')
patch('../../src/ast/duo-api.cpp','#include "duo-gate.cpp"', '''#include "duo-gate.cpp"
#include <atomic>
#include <chrono>
namespace timing632 {
using Word=unsigned long long;
struct alignas(64) Totals {Word row[8];};
Totals data[8]{};
void add(unsigned r,size_t n,size_t z,size_t literal,Word parse,Word write){
    Word v[]={1,n,z,literal,parse,write};
    for(int i=0;i<6;++i) std::atomic_ref<Word>(data[r].row[i]).fetch_add(v[i],std::memory_order_relaxed);
}
}
extern "C" unsigned long long tick632(){
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
extern "C" void note632(size_t n,size_t z,size_t literal,unsigned long long parse,unsigned long long write){
    timing632::add(z<=1?unsigned(z):100*z>=99*n?2:100*z>=95*n?3:100*z>=80*n?4:5,n,z,literal,parse,write);
}
extern "C" FWEXPORT void QuantMode(unsigned){}
extern "C" FWEXPORT void GetMeter632(void* dest){std::memcpy(dest,timing632::data,sizeof(timing632::data));}''')
patch('../../src/ast/duo-api.cpp','        auto z=ac(', '        auto t=tick632();auto z=ac(')
patch('../../src/ast/duo-api.cpp','        if(z>10 && triples::changed){','''        timing632::add(size_t(z)>=n?6:7,n,z,0,tick632()-t,0);
        if(z>10 && triples::changed){''')
