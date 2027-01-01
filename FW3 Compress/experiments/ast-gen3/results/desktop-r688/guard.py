from pathlib import Path
exec(Path(__file__).with_name('final.py').read_text())
e=(lab.parent/'desktop-r278/safety.cpp').read_text().split('int wmain')[0]
test=(lab.parent/'desktop-r651/guard.inc').read_text()
test=test.replace('if(group && i<2)','if(group)').replace('3*room+65536','32*room')
test=test.replace('group==1 && !i && fault','group==1 && ((!i && fault && fault<=7) || (i==12 && fault==8) || (i==19 && fault==9))')
test=test.replace('Kind kind=PastMany;', 'Kind kind=i?Bundle:PastMany;').replace('if(fault==5)','if(fault==5 || fault>=8)').replace('5,6,7,0','5,6,7,8,9,0')
(dst/'guard.cpp').write_text(main[:main.index('int wmain(')]+e[e.index('struct Edge'):]+'''
auto restoreArm(U,View x,Out y,auto& pool){return resident::restore(x,y,pool);}
'''+test)
