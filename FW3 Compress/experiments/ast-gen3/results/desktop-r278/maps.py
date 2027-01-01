from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'trio.py').read_text())
patch('plan.hpp','Columns,Trio','Columns,Trio,DiffMap')
patch('engine.hpp','type<=Trio','type<=DiffMap')
patch('engine.hpp','inline bool useColumns;',(lab/'diffmap.hpp').read_text()+'''\ninline bool useColumns;''')
patch('engine.hpp','        if(rgb::trial && rgb::eligible(x)){','''        if(rgb::trial && rgb::trial<4 && !(n&4095) && rgb::eligible(x)){
            // At most (3*n/4)*(1+1/8+1/256) bytes plus eight bytes of
            // temporary store slack. Both destinations hold at least n.
            if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
            auto scratch=residualBytes.get();
            auto len=diffmap::compact(x,rgb::trial==1?out.data():scratch);
            size_t z=len;
            bool use=rgb::trial==2 && len>=131072;
            if(use)z=base.pack({scratch,len},out);
            else if(rgb::trial!=1)std::memcpy(out.data(),scratch,len);
            need(z && z+13<n);
            put(out.data()+z,hash(x));put(out.data()+z+8,U(use?len:0));
            out[z+12]=x[3];return finish(DiffMap,z+13);
        }
        if(rgb::trial==4 && rgb::eligible(x)){''')
patch('engine.hpp','        if(kind==Trio){','''        if(kind==DiffMap){
            need(n>=262144 && !(n&4095) && s.size()>=17 && s.size()<n);
            auto meta=s.last(13);auto sz=load(meta.data()+8);auto alpha=meta[12];
            need(alpha==0 || alpha==255);
            s=s.first(s.size()-13);
            if(sz){
                need(sz>=131072 && sz<n && s.size()>=11);
                if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
                base.unpack(s,{residualBytes.get(),sz});
                s={residualBytes.get(),sz};
            }
            diffmap::restore(s,y,alpha);need(hash(y)==key(meta.data()));return;
        }
        if(kind==Trio){''')
(dst/'maps.cpp').write_text((dst/'trio.cpp').read_text().replace('need(arm<=5);','need(arm<=4);'))
(lab/'maps.ps1').write_text((lab/'trio.ps1').read_text().replace('trio.cpp','maps.cpp').replace('trio.exe','maps.exe'))
