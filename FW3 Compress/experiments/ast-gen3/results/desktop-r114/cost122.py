from pathlib import Path
import sys
p=Path(sys.argv[1])
f=p/'slot.hpp'
s=f.read_text()
a='#include <bit>'
assert s.count(a)==1
f.write_bytes(s.replace(a,a+'''
#include <cstdlib>
extern "C" void traceParse(unsigned route,unsigned commands,unsigned bytes,unsigned literals);
static bool useTriples(){
    static const bool enabled=std::getenv("AST_TRIPLES_122")!=nullptr;
    return enabled;
}
''').encode())
f=p/'scout.inc'
s=f.read_text()
def sub(a,b):
    global s
    assert s.count(a)==1
    s=s.replace(a,b)
sub('    const BYTE* cursor=anchor;', '''    const BYTE* cursor=anchor;
    const BYTE* inputStart=anchor;
    const BYTE* literalsStart=localRoute.lit;
    const bool triples=useTriples();''')
sub('                if(U32(window)==0){', '''                if(triples && ((U32(window)&0xffffff)==0 || (U32(window)&0xffffff00)==0)){
                    start=p+1+((U32(window)&0xffffff)!=0);
                    stop=start+3+(U32(window)==0);
                    distance=r0;
                    return true;
                }
                if(U32(window)==0){''')
sub('    localRoute.finish(tape,seq);','''    traceParse(experiment==420?2:experiment==650,localRoute.state.size,
               U32(end-inputStart),U32(localRoute.lit-literalsStart)+U32(end-anchor));
    localRoute.finish(tape,seq);''')
f.write_bytes(s.encode())
f=p/'link-writer.inc'
s=f.read_text()
head=r'''
using Meter122=unsigned long long;
static thread_local Meter122 metrics122[192];
extern "C" __declspec(dllexport) void getAttempts(Meter122* out){
    std::memcpy(out,metrics122,sizeof metrics122);
    std::memset(metrics122,0,sizeof metrics122);
}
extern "C" void traceParse(unsigned route,unsigned commands,unsigned bytes,unsigned literals){
    auto row=metrics122+8*route;
    ++row[0];row[1]+=commands;row[2]+=bytes;row[3]+=literals;
}
'''
mark='    if(z>cap)return size_t(-1);'
assert s.count(mark)==1
s=s.replace(mark,'''    auto row=metrics122+24;
    ++row[0];row[1]+=n;row[2]+=z;
    row[3]+=w.tape.freq[64]+w.tape.freq[128];
    row[4]+=w.tape.freq[65]+w.tape.freq[129];
    row[5]+=w.tape.freq[224]+w.tape.freq[256];
    row[6]+=fallback!=nullptr;
    row[7]+=z>cap;
'''+mark)
f.write_bytes((head+s).encode())
