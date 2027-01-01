from pathlib import Path
exec(Path(__file__).with_name('driver.py').read_text())
patch('plan.hpp','Strata=17','Strata=17,Lanes=18')
patch('engine.hpp','type==Strata) &&','type==Strata || type==Lanes) &&')
patch('engine.hpp','namespace words {',(lab/'lanes.inc').read_text()+'\nnamespace words {')
patch('engine.hpp','        if(n>=131072){\n            size_t z=0;', '''        if(n>=131072 && base.api.variant){
            constexpr size_t unit=lanes::tile;
            B codes[frame/unit];
            size_t count=n/unit,touched=0;
            for(size_t i=0;i<count;++i){
                auto code=lanes::pick(x.data()+unit*i,base.api.variant);
                codes[i]=B(code);
                touched+=code!=0;
            }
            if(touched){
                if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
                auto scratch=residualBytes.get();
                size_t copied=0;
                for(size_t i=0;i<count;++i)if(codes[i]){
                    auto off=unit*i;
                    std::memcpy(scratch+copied,x.data()+copied,off-copied);
                    lanes::fold(x.data()+off,scratch+off,codes[i]);copied=off+unit;
                }
                std::memcpy(scratch+copied,x.data()+copied,n-copied);
                auto z=base.pack({scratch,n},out);
                if(z && z+count+8<n){
                    auto meta=out.data()+z;
                    put(meta,hash(x));std::memcpy(meta+8,codes,count);
                    return finish(Lanes,z+count+8);
                }
            }
        }
        if(n>=131072){
            size_t z=0;''')
patch('engine.hpp','        if(kind==Strata){','''        if(kind==Lanes){
            size_t count=n/lanes::tile;
            need(n>=131072 && s.size()>=count+19 && s.size()<n);
            auto meta=s.last(count+8);
            base.unpack(s.first(s.size()-meta.size()),y);
            for(size_t i=0;i<count;++i){
                auto code=meta[8+i];
                if(code)lanes::undo(y.data()+lanes::tile*i,code);
            }
            need(hash(y)==key(meta.data()));return;
        }
        if(kind==Strata){''')
(dst/'survey.cpp').write_text(main)
