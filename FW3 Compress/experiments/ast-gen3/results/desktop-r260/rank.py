from pathlib import Path
import sys,shutil
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1])
root=lab.parents[3]/'AST/Gen3/stream'
dst.mkdir(parents=True,exist_ok=True)
for f in root.glob('*.hpp'):shutil.copy(f,dst/f.name)
def edit(s,a,b):
    assert s.count(a)==1,a
    return s.replace(a,b)
s=(dst/'schedule.hpp').read_text()
s=edit(s,'inline bool scanGroup(','''inline unsigned policyId;
inline U rankJob(const Job& job){
    auto x=job.raw;
    const U n=U(x.size());
    if(!policyId || policyId==5 || n<128)return weight(x);
    const U left=n-std::min(n,job.borrow.length);
    if(policyId==1)return U(uint64_t(weight(x))*left/n);
    if(policyId==2){
        U s=spread(x);
        U rate=s<8192?1:s<65536?15:s<524288?22:s<1572864?11:4;
        return rate*left;
    }
    // Estimate the share of actual search work between the two cheap extremes.
    U mass=0,dups=0;
    for(U i=0;i<8;i++){
        auto p=x.data()+i*(n-128)/7;
        uint64_t mask=0;
        for(U k=0;k<128;k+=4){
            U v;std::memcpy(&v,p+k,4);
            mask|=uint64_t(1)<<((v*2654435761u)>>26);
            mass+=!(v&0x80808080u) || !(v&0xff00);
        }
        dups+=32-std::popcount(mask);
    }
    U rate=(mass<28 && dups<66)?1:dups<69?16:dups<93?23:dups<133?15:dups<190?9:4;
    return rate*left;
}
inline bool scanGroup(''')
s=edit(s,'j.plan.weight=weight(j.raw);','j.plan.weight=mode==Prepared?rankJob(j):weight(j.raw);')
s=edit(s,'if(high>2*low && high>4*frame)','if((high>2*low || (write && mode==Prepared && policyId && policyId!=5)) && high>4*frame)')
(dst/'schedule.hpp').write_text(s)
s=(lab.parent/'desktop-r228/resident-window.hpp').read_text()
s=edit(s,'            count=0;', '            count=0; View slices[4];')
s=edit(s,'part[count]={};batches[count].plan(v,part[count]);++count;', '''part[count]={};slices[count]=v;
                if(policyId<4)batches[count].plan(v,part[count]);
                ++count;''')
s=edit(s,'                Scout scout;', '''                if(policyId>=4)batches[i].plan(slices[i],part[i]);
                Scout scout;''')
(dst/'window.hpp').write_text(s)
s=(lab/'plain.cpp').read_text().replace('../desktop-r228/resident-window.hpp','window.hpp')
s=s[:s.index('    RouteApi reference')]+'''    Pool<RouteBase> team(width,api);
    Bytes expected;
'''+s[s.index('    Pool<RouteBase> decoder'):]
s=edit(s,'need(arm<=1); auto& team=arm?current:baseline;', 'need(arm<=5); policyId=arm;')
s=edit(s,'        std::fill(result.begin()', '''        if(expected.empty())expected.assign(wire.begin(),wire.end());
        else need(wire.size()==expected.size() && std::memcmp(wire.data(),expected.data(),wire.size())==0);
        std::fill(result.begin()''')
(dst/'rank.cpp').write_text(s)
(lab/'rank.ps1').write_text((lab/'bench.ps1').read_text().replace('$PSScriptRoot/bench.cpp','$Scratch/rank.cpp').replace('bench.exe','rank.exe'))
