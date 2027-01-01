from pathlib import Path
exec(Path(__file__).with_name('compare.py').read_text())
main=main.replace('if(width==1)need(SetThreadAffinityMask(GetCurrentThread(),1)!=0);','').replace('U readWidth=width;','U readWidth=width==1?20:1;')
assert 'readWidth=width==1' in main
(dst/'cross.cpp').write_text(main)
