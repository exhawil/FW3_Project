from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'verify.py').read_text())
s=(dst/'verify.cpp').read_text()
s=s.replace('    if(dir==L"longwords")',(lab/'xml.inc').read_text()+'\n    if(dir==L"longwords")')
s=s.replace('if(width==1)need(SetThreadAffinityMask(GetCurrentThread(),1)!=0);','')
s=s.replace('false,width>1);','false,width==1);').replace('decoder(width,reader)','decoder(width==1?20:1,reader)')
(dst/'crossread.cpp').write_text(s)
