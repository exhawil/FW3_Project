from pathlib import Path
exec(Path(__file__).with_name('drive.py').read_text())
base=lab.parents[3]/'AST/Gen3/experiments/ast-research/wide-tables.hpp'
sub('namespace ast3 {','''namespace ast3 {
namespace measure {
using W=uint64_t;
constexpr U alpha=320;
'''+base.read_text().replace('#pragma once','')+'\n}\n')
sub('    bool lend=false;', '''public:
    U option=0;
private:
    bool lend=false;
'''+(lab/'command.inc').read_text())
sub('        lend=linked && joinPrior;', '''        if(joinPrior && option)orderSeq();
        lend=linked && joinPrior;''')
(dst/'command.cpp').write_text(driver(main))
