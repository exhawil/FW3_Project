from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'even.py').read_text())
s=(dst/'even.cpp').read_text()
s=s.replace('if(width==1)need(SetThreadAffinityMask(GetCurrentThread(),1)!=0);','')
s=s.replace('false,width>1);','false,width==1);').replace('decoder(width,reader)','decoder(width==1?20:1,reader)')
(dst/'reader.cpp').write_text(s)
