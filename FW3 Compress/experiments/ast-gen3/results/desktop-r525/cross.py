from pathlib import Path
exec(Path(__file__).with_name('chosen.py').read_text())
main=main.replace('if(width==1)need(SetThreadAffinityMask(GetCurrentThread(),1)!=0);','').replace('false,width>1);','false,width==1);').replace('decoder(width,reader)','decoder(width==1?20:1,reader)')
assert 'decoder(width==1?20:1,reader)' in main
(dst/'cross.cpp').write_text(main)
