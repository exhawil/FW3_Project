from pathlib import Path
exec(Path(__file__).with_name('match.py').read_text())
modify('archive.cpp',('#include <future>','#include <future>\n#include <cstdlib>'),
('            f.read(at&~U(4095),block);','''            f.read(at&~U(4095),block);
            if(auto q=std::getenv("AST_FAIL_SAMPLE");q && (at==n/3?*q=='1':*q=='2'))
                throw std::runtime_error("sample fault");'''))
