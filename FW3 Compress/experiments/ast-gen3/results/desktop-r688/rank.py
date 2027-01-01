from pathlib import Path
exec(Path(__file__).with_name('drive.py').read_text())
sub('    bool lend=false;', '''public:
    U option=0;
private:
    bool lend=false;
'''+(lab/'estimate.inc').read_text())
sub('        lend=linked && joinPrior;', '''        if(joinPrior && option)orderSeq();
        lend=linked && joinPrior;''')
(dst/'rank.cpp').write_text(driver(main))
