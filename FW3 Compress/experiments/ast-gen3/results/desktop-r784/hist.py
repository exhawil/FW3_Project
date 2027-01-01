from pathlib import Path
import sys
exec(Path(__file__).with_name('prior.py').read_text())
root=Path(sys.argv[1]).resolve()
p=root/'cmd-native.cpp'
s=p.read_text()
s='#include <atomic>\n'+s
at='extern "C" size_t commandRead('
assert s.count(at)==1
s=s.replace(at,r'''static std::atomic<W> reports[1024]{};
extern "C" __declspec(dllexport) W getProfile(U k){return reports[k].load();}
static void profile(const Cmd* c,U n,size_t cap,size_t len){
    U cols[1024]{};
    spanrun::Recent<3> hist;
    U chain=0,wide=(cap-len>W(n)*21);
    for(U i=0;i<n;++i){
        auto [l,m,r]=c[i];
        auto d=hist.next(r);
        U ll=l<4?l:l<=7?4:l<=15?5:l<=31?6:7;
        U mm=m<8?m-3:m<=16?5:m<=32?6:7;
        U rank=r<=3?r-1:3;
        U dd=d<8?0:d<16?1:d<32?2:3;
        if(!r||m<3)continue;
        ++cols[ll*32+mm*4+rank];
        ++cols[256+ll*32+mm*4+dd];
        cols[512+ll*32+mm*4+rank]+=m+l;
        ++cols[768+wide];
        ++cols[770+(r<=3)];
        ++cols[772+(l+m<=32)];
        ++cols[774+(l+m<=16)];
        ++cols[776+(m<=d)];
        ++cols[778+(d<32 && m>d)];
        ++cols[780+(d==1)];
        ++cols[782+(l<=16 && m<=16 && d>=16)];
        ++cols[784+(l<=16 && m<=32 && d>=32)];
        ++cols[786+(l==0)];
        ++cols[788+(l==0 && m<=16 && d>=16)];
        ++cols[790+(l<=7 && m<=32 && r>3)];
        ++cols[792+(r>3 && d>=32)];
        ++cols[794+(m<=8 && l<=8)];
        ++cols[796+(m<=32 && d>=32)];
        ++cols[798+(l<=8 && m<=16 && d>=m)];
        ++cols[800+(d>=16 || m<=d)];
        ++cols[802+(l<=8 && m<=8 && d>=8)];
        ++cols[804+(l<=16 && m<=32 && d>=16)];
        ++cols[806+(l<=16 && m<=32 && d>=std::min(m,16u))];
        ++cols[808+(l<=32 && m<=32 && d>=std::min(m,32u))];
        bool ok=l<=16 && m<=16 && d>=std::min(m,16u);
        chain=ok?chain+1:0;
        ++cols[810+std::min(15u,chain)];
        ++cols[830+std::min(32u,m)];
        ++cols[870+std::min(32u,l)];
        ++cols[910+std::min(32u,d)];
    }
    ++cols[950];
    for(U i=0;i<1024;++i)if(cols[i])reports[i].fetch_add(cols[i],std::memory_order_relaxed);
}
'''+at)
key='    static_assert(!(CMD_SPAN&64));'
assert s.count(key)==1
p.write_text(s.replace(key,key+'\n    profile(w.cmds,count,cap,len);'))
