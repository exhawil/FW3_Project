from pathlib import Path
exec(Path(__file__).with_name('fast.py').read_text())
f='engine.hpp'
patch(f,'lanes::pick(x.data()+unit*i,base.api.variant);','lanes::pick(x.data()+unit*i,3);')
patch(f,'if(touched && (base.api.variant<8 || touched*(base.api.variant==8?16:8)>=count)){','''constexpr U mass[]={0,1,1,64,32,24,20,16,14,12};
            if(touched && (mass[base.api.variant]==1 || touched*mass[base.api.variant]>=count)){''')
patch(f,'auto z=base.pack({scratch,n},out);','auto z=base.api.variant==1?base.pack({scratch,n},out):base.pack({scratch,n},out,{scratch,n});')
(dst/'owned.cpp').write_text(main)
