from pathlib import Path
exec(Path(__file__).with_name('compare.py').read_text())
at='    if(dir==L"longwords"){'
assert main.count(at)==1
main=main.replace(at,(lab/'fresh.inc').read_text()+'\n'+at)
(dst/'fresh.cpp').write_text(main)
