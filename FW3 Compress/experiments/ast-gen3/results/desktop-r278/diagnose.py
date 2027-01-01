from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'pixels.py').read_text())
patch('plan.hpp','#pragma once','#pragma once\n#include <source_location>\n#include <cstdio>')
patch('plan.hpp','inline void need(bool good){if(!good)throw std::runtime_error("invalid Gen3 frame");}', '''inline void need(bool good,std::source_location site=std::source_location::current()){
    if(!good){
        std::fprintf(stderr,"%s %u %s\\n",site.file_name(),site.line(),site.function_name());
        throw std::runtime_error("invalid Gen3 frame");
    }
}''')
(dst/'diagnose.cpp').write_text((dst/'pixels.cpp').read_text())
(lab/'diagnose.ps1').write_text((lab/'pixels.ps1').read_text().replace('pixels.cpp','diagnose.cpp').replace('pixels.exe','diagnose.exe'))
