from pathlib import Path
import sys
dst=Path(sys.argv[1]).resolve()
dst.mkdir(parents=True)
lab=Path(__file__).resolve().parent
base=dst.parent/'tiny/experiments/ast-research'
src=(lab.parents[2]/'ast-research/run-guard.cpp').read_text()
tail=src[src.index('#include <random>'):]
tail=tail.replace('int main()try{','template<unsigned Trial> void runCase(){\n    valid=invalid=0;rng.seed(1541);')
tail=tail.replace('spanrun::Fast<CMD_EXEC>', 'spanrun::Fast<CMD_EXEC,Trial>')
tail=tail[:tail.index('    puts("mode')] + r'''    printf("%u,%u,%u\n",Trial,valid,invalid);
}
int main(){
    puts("trial,valid,invalid");
    runCase<1>();runCase<2>();runCase<3>();runCase<4>();
    runCase<5>();runCase<6>();runCase<7>();runCase<8>();
}
'''
tail=tail.replace('rng()%128,prior','rng()%257,prior')
tail=tail.replace('exercise(', 'exercise<Trial>(').replace('static void exercise<Trial>(', 'template<unsigned Trial> static void exercise(')
hist=(base/'cmd-core.hpp').read_text()
r=(base/'run-copy.hpp').read_text()
s='''#define WIN32_LEAN_AND_MEAN
#define RANGE_FAST
#define CMD_EXEC 691
#include <windows.h>
#include <cstdio>
#include <algorithm>
#include <array>
#include <cstring>
#include <immintrin.h>
#include <cstdint>
#include <cstdlib>
static void check(bool x){if(!x)std::abort();}
namespace streamlab {
using U=uint32_t;using B=uint8_t;using W=uint64_t;
constexpr U maxCmd=131072/3;
'''+hist[hist.index('struct Cmd{'):hist.index('};',hist.index('struct Cmd{'))+2]+'\n'+hist[hist.index('struct History{'):]
s+=r[r.index('namespace streamlab {'):r.index('template<U mode,bool ordinary')]+ '}}\n'
s+=(base/'range-rank.hpp').read_text().split('#include "run-copy.hpp"')[1]+'\n'+tail
(dst/'safety.cpp').write_text(s)
