from pathlib import Path
exec(Path(__file__).with_name('driver.py').read_text())
patch('plan.hpp','PastMany=16','PastMany=16,Strata=17')
patch('engine.hpp','type==PastMany) &&','type==PastMany || type==Strata) &&')
patch('engine.hpp','namespace words {',(lab/'split.inc').read_text()+'\nnamespace words {')
patch('engine.hpp','        if(base.api.predict && rgb::eligible(x)){','''        if(base.api.variant && base.api.predict && rgb::eligible(x)){
            if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
            auto scratch=residualBytes.get();
            U mode=base.api.variant==4?2:base.api.variant;
            auto r=mode==1?strata::compact<1>(x,scratch):mode==2?strata::compact<2>(x,scratch):strata::compact<3>(x,scratch);
            if(auto len=r.data.size()){
                size_t z=len;
                bool use=len>=(base.api.variant==4?8192:131072);
                if(use)z=base.pack(r.data,out);
                if(z>=len){use=false;z=len;std::memcpy(out.data(),r.data.data(),len);}
                need(z && z+22<n);
                put(out.data()+z,hash(x));put(out.data()+z+8,U(use?len:0));
                put(out.data()+z+12,r.masks);put(out.data()+z+16,r.first);
                out[z+20]=B(mode);out[z+21]=x[3];return finish(Strata,z+22);
            }
        }else if(!base.api.variant && base.api.predict && rgb::eligible(x)){''')
patch('engine.hpp','        if(kind==DiffMap){','''        if(kind==Strata){
            need(n>=262144 && !(n&4095) && s.size()>=26 && s.size()<n);
            auto meta=s.last(22);auto sz=load(meta.data()+8);auto alpha=meta[21];
            auto masks=load(meta.data()+12),first=load(meta.data()+16);
            auto mode=meta[20];
            need((alpha==0 || alpha==255) && mode>=1 && mode<=3);
            s=s.first(s.size()-22);
            size_t limit=3468*(n/4096);
            if(sz){
                need(sz>=8192 && sz<=limit && s.size()>=11 && s.size()<sz);
                if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
                base.unpack(s,{residualBytes.get(),sz});
                s={residualBytes.get(),sz};
            }else need(s.size()<=limit);
            if(mode==1)strata::restore<1>(s,y,alpha,masks,first);
            else if(mode==2)strata::restore<2>(s,y,alpha,masks,first);
            else strata::restore<3>(s,y,alpha,masks,first);
            need(hash(y)==key(meta.data()));return;
        }
        if(kind==DiffMap){''')
(dst/'split.cpp').write_text(main)
