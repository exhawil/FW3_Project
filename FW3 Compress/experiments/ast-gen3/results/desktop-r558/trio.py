from pathlib import Path
exec(Path(__file__).with_name('survey.py').read_text())
f='engine.hpp'
patch(f,(lab/'lanes.inc').read_text(),(lab/'trio.inc').read_text())
patch(f,'            if(touched){','            if(touched && (base.api.variant<=4 || touched*32>=count)){')
patch(f,'auto z=base.pack({scratch,n},out);','auto z=base.pack({scratch,n},out,{scratch,n});')
(dst/'trio.cpp').write_text(main)
