from pathlib import Path
import sys
p=Path(sys.argv[1])
exec((Path(__file__).parent/'cost122.py').read_text())
f=p/'link-writer.inc'
s=f.read_text()
mark='static size_t finishTape(B* dst,size_t cap){'
assert s.count(mark)==1
code=r'''
// Measure real command sections without publishing any experimental bytes.
struct Scratch123 {
    linked::Tape tmp;
    Engine model;
    Open reader;
    B buf[12*maxCmd+2048+64];
};
static U shift123(U k,U gap,U rank){
    if(!k)return 0;
    U rule=(k-1)/4;
    bool use=rule==0?rank<=3:rule==1?rank<=2:rule==2?rank==1:rank<=3 && gap!=0;
    return use?1+(k-1)%4:0;
}
static void replay123(linked::Tape& orig,U extra,const B* src,U bytes){
    static_assert(tier::selected==10 && folded::selected==3);
    static_assert(tier::Layout<10>::zero.bits[15]==0);
    static thread_local std::unique_ptr<Scratch123> holder;
    if(!holder)holder.reset(new Scratch123);
    auto& h=*holder;
    U n=orig.size;
    auto fail=[](){std::abort();};
    if(n>maxCmd || bytes>maxWire)fail();
    if(h.reader.model.read<CMD_PULSE>(src,bytes,[&](U i,U g,U m,U r){
        if(i>=n)fail();
        h.reader.cmds[i]={g,m,r};
    })!=n)fail();
    auto& t=h.tmp;
    std::memcpy(t.high,orig.high,extra*sizeof(U));
    t.size=n;
    for(U k=0;k<=16;++k){
        t.extra=extra;
        std::memcpy(t.freq,orig.freq,sizeof(t.freq));
        for(U j=0;j<n;++j){
            auto item=orig.tokens[j];
            if(item.m<16){
                const U offset=item.l?128:64;
                --t.freq[offset+item.m];
                item.m=B((item.m+shift123(k,item.l,item.d+1))&15);
                ++t.freq[offset+item.m];
            }
            t.tokens[j]=item;
        }
        U z=h.model.write<0,CMD_STAGE>(h.buf,nullptr,TapeInput{t},n);
        if(t.extra || z>maxWire || (!k && (bytes!=z || std::memcmp(src,h.buf,z))))fail();
        U seen=0;
        if(h.reader.model.read<CMD_PULSE>(h.buf,z,[&](U i,U g,U m,U r){
            if(i>=n || m<3)fail();
            const auto ref=h.reader.cmds[i];
            if(m<19)m=3+((m-3+16-shift123(k,g,r))&15);
            if(ref.literal!=g || ref.match!=m || ref.distance!=r)fail();
            ++seen;
        })!=n || seen!=n)fail();
        auto row=metrics122+32+8*k;
        ++row[0];row[1]+=n;row[2]+=bytes;row[3]+=z;
        row[4]+=z<bytes;row[5]+=z>bytes;
        row[6]+=z<bytes?bytes-z:0;
        row[7]+=z>bytes?z-bytes:0;
    }
}
'''
s=s.replace(mark,code+mark)
s=s.replace('    U z=w.model.write<0,CMD_STAGE>(out,nullptr,','    U oldExtra=w.tape.extra;\n    U z=w.model.write<0,CMD_STAGE>(out,nullptr,')
s=s.replace('    if(z>cap)return size_t(-1);','    if(z>cap)return size_t(-1);\n    replay123(w.tape,oldExtra,out,z);')
f.write_bytes(s.encode())
