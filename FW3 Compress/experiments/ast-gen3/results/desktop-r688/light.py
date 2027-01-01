from pathlib import Path
exec(Path(__file__).with_name('drive.py').read_text())
sub('    bool lend=false;', '''public:
    U option=0;
private:
    bool lend=false;
'''+(lab/'light.inc').read_text())
sub('        lend=linked && joinPrior;', '''        if(joinPrior && linked && !heavy && option)prioritize();
        lend=linked && joinPrior;''')
(dst/'light.cpp').write_text(driver(main))
