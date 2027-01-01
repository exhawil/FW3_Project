from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'patchwork.py').read_text())
f=dst/'engine.hpp'
s=f.read_text().replace('size_t fold(View x,B* dst,B* table,bool flip,unsigned limit)','size_t fold(View x,B* dst,B* table,bool flip,unsigned limit,bool detach)')
s=s.replace('    size_t count=x.size()/512;', '    size_t count=x.size()/512;\n    auto sidecar=table;',1)
s=s.replace('table[j]=0;out+=256;', '*sidecar++=0;out+=256;')
s=s.replace('out[256+2*z]=B(pos);out[257+2*z]=p[2*pos+!flip];','sidecar[2*z]=B(pos);sidecar[2*z+1]=p[2*pos+!flip];')
s=s.replace('''        table[j]=B(z);
        if(z==255){std::memcpy(out,p,512);out+=512;}
        else out+=256+2*z;''','''        if(z==255){std::memcpy(out,p,512);out+=512;}
        else sidecar+=2*z,out+=256;
        *sidecar++=B(z);''')
s=s.replace('    return size_t(out-dst)+tail;', '''    size_t n=size_t(out-dst)+tail;
    if(n+size_t(sidecar-table)>=x.size()*7/8)return 0;
    std::memcpy(dst+n,table,size_t(sidecar-table));
    return n+size_t(sidecar-table);''',1)
s=s.replace('''    B table[frame/512];
    need(len>=count+tail && len<y.size());
    std::memcpy(table,y.data()+len-count,count);
    size_t left=len-count-tail;''','''    B table[frame/512*9];
    size_t end=len;
    size_t bulk=0;
    for(size_t j=0;j<count;j++){
        need(end);
        auto z=y[--end];
        if(z==255){++bulk;continue;}
        need(z<=4 && end>=2*z);end-=2*z;
    }
    need(end==tail+(bulk+count)*256);
    size_t pos=len-end;
    std::memcpy(table,y.data()+end,pos);
    size_t left=end-tail;''')
s=s.replace('unsigned z=table[j];','unsigned z=table[--pos];').replace('unsigned n=z==255?512:256+2*z;', 'unsigned n=z==255?512:256;')
s=s.replace('''        B saved[128];
        if(z)std::memcpy(saved,q+256,2*z);''','''        pos-=2*z;
        auto saved=table+pos;''')
s=s.replace('constexpr U limits[]={0,0,1,4,16,64};','constexpr U limits[]={0,1,2,4,1,2,4};')
s=s.replace('''                    B table[frame/512];
                    size_t count=n/512;
                    size_t len=fringe::fold(x,scratch,table,phase==2,limits[base.api.trial]);
                    if(len+count<n*7/8){
                        std::memcpy(scratch+len,table,count);len+=count;
                        auto z=base.pack({scratch,len},out);''','''                    B table[frame/512*9];
                    size_t len=fringe::fold(x,scratch,table,phase==2,limits[base.api.trial],true);
                    if(len){
                        auto z=base.pack({scratch,len},out);''')
s=s.replace('    auto sidecar=table;', '    auto sidecar=table;')
s=s.replace('bool flip,unsigned limit,bool detach','bool flip,unsigned limit,bool eager')
s=s.replace('    size_t count=x.size()/512;', '    size_t count=x.size()/512;')
s=s.replace('limits[base.api.trial],true','limits[base.api.trial],base.api.trial>=4')
s=s.replace('''            if(std::popcount(mask)+z>limit)''','''            if(eager && (mask&(mask-1))){z=255;break;}
            if(std::popcount(mask)+z>limit)''')
f.write_text(s)
(dst/'side.cpp').write_text((dst/'patchwork.cpp').read_text().replace('arm<=5','arm<=6'))
