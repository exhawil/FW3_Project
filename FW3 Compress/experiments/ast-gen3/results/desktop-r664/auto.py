from pathlib import Path
exec(Path(__file__).with_name('selected.py').read_text())
sub('    bool lend=false;','public:\n    U option=0;\nprivate:\n    bool lend=false;')
sub('lend=linked && joinPrior;', 'lend=option && linked && joinPrior;')
main=driver(main)
(dst/'auto.cpp').write_text(main)
