from pathlib import Path
import subprocess,sys
root=Path(__file__).resolve().parent
s=Path(sys.argv[1])
subprocess.run([sys.executable,str(root.parent/'desktop-r151/stream.py'),str(s)],check=True)
gen=root.parents[3]/'AST/Gen3'
def edit(file,old,new):
    path=s/'stream154'/file
    txt=path.read_text()
    assert txt.count(old)==1,old
    path.write_text(txt.replace(old,new))
(s/'file156.cpp').write_text((gen/'stream.cpp').read_text().replace('"stream/','"stream154/'))
edit('route-run.hpp','inline bool splitActive=false;','')
edit('route-run.hpp','bool fast(View x)const{return splitActive && chooseProfile(x,4)==42;}','U profileOf(View x)const{return chooseProfile(x,4);}')
edit('route-run.hpp','size_t sparsePacket(View x,Out wire,Out predicted,const B** landed){','size_t sparsePacket(View x,Out wire,Out predicted,const B** landed,bool defer){')
edit('route-run.hpp','return sparse::splitFrame(x,wire,slots,predicted,landed);','return sparse::splitFrame(x,wire,slots,predicted,landed,defer,api.parallel);')
edit('route-run.hpp','const B** landed=nullptr){','const B** landed=nullptr,U profile=0){')
edit('route-run.hpp','U profile=chooseProfile(x,4);','if(!profile)profile=chooseProfile(x,4);')
edit('split.hpp','const B** landed){','const B** landed,bool defer,bool parallel){')
edit('split.hpp','}else if(flat::transfer<true,4>(x,body.data(),digest,{table.data(),x.data()}))','''}else if(defer?flat::transfer<true,4>(x,body.data(),digest,{table.data(),x.data()}):
                    flat::dispatch<true>(parallel?210:211,x,body.data(),digest,{table.data(),x.data()}))''')
edit('engine.hpp','''            if(defer){
                need(skip && writable.empty());
                if(base.fast(x))return base.sparsePacket(x,wire,predicted,landed);
                z=base.pack(x,out,writable,true,predicted,landed);
            }else z=compress(x,out,writable);''','''            if(defer)need(skip && writable.empty());
            auto profile=base.profileOf(x);
            if(profile==42)return base.sparsePacket(x,wire,predicted,landed,defer);
            z=base.pack(x,out,writable,defer,predicted,landed,profile);''')
