from pathlib import Path
exec(Path(__file__).with_name('survey.py').read_text())
patch('engine.hpp',(lab/'lanes.inc').read_text(),(lab/'fast.inc').read_text())
patch('engine.hpp','            if(touched){','''            if(touched && (base.api.variant<8 || touched*(base.api.variant==8?16:8)>=count)){''')
(dst/'fast.cpp').write_text(main)
