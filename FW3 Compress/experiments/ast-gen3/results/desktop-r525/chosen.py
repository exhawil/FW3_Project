from pathlib import Path
exec(Path(__file__).with_name('triples.py').read_text())
s=(dst/f).read_text()
s=s.replace('inline U probe(View x,U arm){','inline U probe(View x){')
s=s.replace('    if(!arm)return changes>=4 && changes<=768;\n','').replace('arm>=2 && ','').replace('arm>=3 && ','')
s=s.replace('    auto other=maps+128*units;\n','').replace('    View other;\n','')
for end in ['    U used=U(maps-dst)','    in=in.subspan(size);']:
    a=s.index('    if constexpr(false){')
    s=s[:a]+s[s.index(end,a):]
s=s.replace('auto& index=(false && chroma)?other:maps;', 'auto& index=maps;').replace('bool second=true && chroma;','bool second=chroma;').replace('true?b:a','b').replace('true?green-first:values','green-first').replace('if constexpr(true)std::memmove','std::memmove').replace(' && (true || first==in.size())','').replace('other.empty() && ','')
s=s.replace('// Private word transform. No assumption about text validity or byte order.\nnamespace tiny', '''// Raw two- and three-bit planes have a fixed size. Ordered exceptions
// carry a 24-bit residual offset and one full byte. Cap the list at n/64.
namespace tiny''')
s=s.replace('namespace strata {','''// Split packet. Flags, masks, middle-channel values and outer-channel
// values. For every 4096 source bytes reserve 12+384+1024+2048 bytes.
// Two extra eight-byte gaps cover the final overlapping gathers.
namespace strata {''')
s=s.replace('namespace words {','// Private word transform. No assumption about text validity or byte order.\nnamespace words {')
base=(dst/'engine.hpp').read_text()
ref=(lab.parent/'desktop-r278/predict.hpp').read_text()
eligible=ref[ref.index('inline bool eligible'):ref.index('inline bool forward')]
s=s.replace('inline U probe(View x){',eligible+'inline U probe(View x){')
s=s.replace('auto signal=base.api.predict?rgb::probe(x,base.api.variant):0;', 'auto signal=base.api.strata && base.api.predict?rgb::probe(x):0;')
s=s.replace('if(base.api.variant && signal){','if(signal){').replace('!base.api.variant && signal','!base.api.strata && base.api.predict && rgb::eligible(x)')
s=s.replace('if(auto z=signal==3?tiny::pack<2>(x,scratch):tiny::pack<3>(x,scratch)){\n                    std::memcpy(out.data(),scratch,z);','if(auto z=signal==3?tiny::pack<2>(x,out.data()):tiny::pack<3>(x,out.data())){')
s=s.replace('    // Estimate the number of changes in the lifted channels. A fixed\n    // alpha byte alone is weak evidence, especially on numeric arrays.\n    U changes=0,raw=0', '    // Compare raw and green-relative changes. Variation distinguishes\n    // many tiny differences from regular progressions.\n    U changes=0,raw=0')
s=s.replace('''            if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
            auto scratch=residualBytes.get();
            if(signal>=3){''','''            if(signal>=3){''').replace('            U mode=signal;', '''            if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
            auto scratch=residualBytes.get();
            U mode=signal;''')
assert 'variant' not in s and 'rgb::eligible(x)' in s
(dst/f).write_text(s)
patch('route-run.hpp','U variant=0;', 'bool strata=true;')
main=main.replace('need(arm<=9);api.variant=arm;', 'need(arm<=1);api.strata=arm!=0;')
main=main.replace('if(dir==L"images" || dir==L"holdout")','if(dir==L"images" || dir==L"holdout" || dir==L"middle")')
main=main.replace('        files.resize(files.size()/2);','''        if(dir==L"middle"){
            auto third=files.size()/3;
            files=std::vector<fs::path>(files.begin()+third,files.begin()+third*2);
        }else files.resize(files.size()/2);
        size_t used=0;''')
main=main.replace('pos+=bytes;if(pos>=192u<<20)break;', 'pos+=bytes;++used;if(pos>=192u<<20)break;')
main=main.replace('        need(pos>=8u<<20);','''        if(dir!=L"middle")need(used<=files.size()*2/3);
        need(pos>=8u<<20);''')
(dst/'chosen.cpp').write_text(main)
