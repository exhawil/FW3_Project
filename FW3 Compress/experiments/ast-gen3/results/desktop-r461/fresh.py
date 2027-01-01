from pathlib import Path
exec(Path(__file__).with_name('driver.py').read_text())
at='    if(dir==L"longwords"){'
assert main.count(at)==1
main=main.replace(at,(lab/'sets.inc').read_text()+'\n'+at)
(dst/'fresh.cpp').write_text(main)
