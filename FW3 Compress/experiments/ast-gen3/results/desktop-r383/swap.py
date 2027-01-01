from pathlib import Path
exec(Path(__file__).with_name('chosen.py').read_text())
s=main.replace('if(width==1)need(SetThreadAffinityMask(GetCurrentThread(),1)!=0);','').replace('false,width>1);','false,width==1);').replace('decoder(width,reader)','decoder(width==1?20:1,reader)')
assert 'false,width==1);' in s and 'decoder(width==1?20:1' in s
(dst/'swap.cpp').write_text(s)
