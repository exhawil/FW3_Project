from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'balanced.py').read_text())
# Two waves for complete groups that fit, and reserve every mandatory slot.
f=dst/'stream.hpp'
s=f.read_text()
s=s[:s.index('    size_t grain=128')]+'''    constexpr size_t unit=128u<<10;
    size_t floor=variant==1?2*unit:variant==2?8*unit:variant==3?12*unit:16*unit;
    size_t target=std::min<size_t>(2*width,x.size()/floor);
    target=std::max<size_t>(1,std::min(target,slots));
    return std::min(frame,((x.size()-1)/target/unit+1)*unit);
'''+s[s.index('}\nstruct Batch {'):]
f.write_text(s)
patch('engine.hpp','''                auto v=words::fetch(y.data()+left+(k-64)/2);
                words::interleave(p+k-64,flip?zero:v,flip?v:zero);''','''                auto q=y.data()+left+(k-64)/2;
                auto a=_mm256_cvtepu8_epi16(_mm_loadu_si128((const __m128i*)q));
                auto b=_mm256_cvtepu8_epi16(_mm_loadu_si128((const __m128i*)(q+16)));
                words::write(p+k-32,flip?_mm256_slli_epi16(b,8):b);
                words::write(p+k-64,flip?_mm256_slli_epi16(a,8):a);''')
s=(dst/'balanced.cpp').read_text().replace('rankTrial=arm;', 'rankTrial=arm==5?2:arm==6?1:arm;').replace('arm?3:0','arm>=5?4:arm?3:0')
(dst/'fast.cpp').write_text(s)
