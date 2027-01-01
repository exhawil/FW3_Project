from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
d=Path(sys.argv[1])
api=d.parent.parent/'src/ast/duo-api.cpp'
def patch(file,a,b):
    p=d/file
    s=p.read_text()
    assert s.count(a)==1,(file,a)
    p.write_text(s.replace(a,b))
patch('targets.hpp','namespace targets {',(lab/'fuse.inc').read_text()+'\nnamespace targets {')
patch('targets.hpp','''            const auto i=off/step;
            if(map[i/8]&(1u<<(i%8))){''','''            const auto i=off/step;
            bool flagged=(map[i/8]&(1u<<(i%8)))!=0;
            auto stripeData=dst.subspan(off,std::min(step,stop-off));
            if constexpr(!inverse)triples::process<false>(stripeData,flagged);
            if(flagged){''')
patch('targets.hpp','            }\n        }\n#ifdef LITERAL_TIMING\n        if constexpr(inverse)','''            }
            if constexpr(inverse)triples::process<true>(stripeData,flagged);
        }
#ifdef LITERAL_TIMING
        if constexpr(inverse)''')
patch(api,'extern "C" {','''extern "C" {
FWEXPORT void TriMode(unsigned mode) noexcept {triples::trial=mode<=6?mode:0;}''')
patch(api,'        auto z=ac(','''        triples::active=triples::trial;triples::changed=false;
        auto z=ac(''')
patch(api,'        return z>10','''        if(z>10 && triples::changed){
            if(dest[0]!=243)return 0;
            dest[0]=Byte(129+triples::active);
        }
        return z>10''')
patch(api,'''    if(src[0]!=151 && src[0]!=243)return 0;
    const bool mapped=src[0]==243;''','''    triples::active=src[0]>=130 && src[0]<=135?src[0]-129:0;
    if(src[0]!=151 && src[0]!=243 && !triples::active)return 0;
    const bool mapped=src[0]!=151;''')
for file in ['duo-gate.inc','yield-lean.inc','border-gate.inc','gate.cpp']:
    patch(file,'s[0]==243','(s[0]==243 || (s[0]>=130 && s[0]<=135))')
patch('filtered.hpp','s[0]>=224 && s[0]<=249','((s[0]>=224 && s[0]<=249) || (s[0]>=130 && s[0]<=135))')
patch('filtered.hpp','const unsigned id=447+s[0]-224;', 'const unsigned id=s[0]<224?466:447+s[0]-224;')
