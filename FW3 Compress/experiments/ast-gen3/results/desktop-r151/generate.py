from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
scratch=Path(sys.argv[1])
src=(lab.parents[3]/'AST/Gen3/stream/sparse.hpp').read_text()
def replace(txt,a,b):
    assert txt.count(a)==1,a
    return txt.replace(a,b)
src=src[src.index('template<unsigned mode>\ninline size_t parse'):src.index('template<unsigned mode>\ninline size_t encode')]
src=replace(src,'parse(View s,Out dst,U* table,uint64_t& digest)','splitParse(View s,Out dst,U* table,uint64_t& digest,size_t& cmds)')
src=replace(src,'used=3,count=0','used=0')
src=replace(src,'used+=islands::mini::write<4>(dst.data()+used,gap,end-first,distance,previous);','''need(end-first>=12 && used+gap+cmds+9<=dst.size());
        cmds+=reverseRecord(dst.data()+dst.size()-cmds,gap,end-first,distance,previous);''')
src=replace(src,'++count;','')
src=replace(src,'islands::put(dst.data(),count);','need(used+s.size()-anchor+cmds<=dst.size());')
(scratch/'split-parse.inc').write_text(src)
code=(lab/'bench.cpp').read_text()
code=replace(code,'#include "route-run.hpp"','#include "split.hpp"')
code=replace(code,'auto& base=codec.base;', 'auto& base=codec.base;')
code=replace(code,'size_t z=RouteBase::pack','size_t z=RouteBase::pack')
code=replace(code,'Plan p,Stat& s)','Plan p,Stat& s,bool split)')
code=replace(code,'auto& table=base.slots;', '''if(split){
        auto n=sparse::splitFrame(x,wire,base.slots,base.api.parallel);
        s.inner+=ms(a,Clock::now());return n;
    }
    auto& table=base.slots;''')
code=replace(code,'arm==2?enc.encode(raw,packet,plan,true,&s.skip):fixed(enc,raw,packet,plan,s)','fixed(enc,raw,packet,plan,s,arm==3)')
code=replace(code,'dec.decode(buf,out);','if(buf[11]==sparse::Split)sparse::restoreSplit(buf,out);else dec.decode(buf,out);')
code=replace(code,'for(int k=0;k<4;++k)','for(int k=0;k<2;++k)')
code=replace(code,'arm=r<0?k:((reverse?3-k:k)+r)%4;', 'arm=2+(r<0?k:((reverse?1-k:k)+r)%2);')
code=replace(code,'if(arm>=2)need(reference[i]==h);','if(arm==2 || s.type!=sparse::Split)need(reference[i]==h);')
(scratch/'split.cpp').write_text(code)
