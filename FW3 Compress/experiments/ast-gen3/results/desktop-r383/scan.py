from pathlib import Path
exec(Path(__file__).with_name('relax.py').read_text())
patch('borrow.hpp','''if(trial>=4)bits^=std::rotl(key(p+i+8),19);
                auto hash=bits*0x9e3779b185ebca87ULL;''','''auto token=bits;
                if(trial>=4)token^=std::rotl(key(p+i+8),19);
                auto hash=token*0x9e3779b185ebca87ULL;''')
(dst/'scan.cpp').write_text(main)
