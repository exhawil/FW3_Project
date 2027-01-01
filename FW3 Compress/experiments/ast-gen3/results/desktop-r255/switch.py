from pathlib import Path
exec(Path(__file__).with_name('match.py').read_text())
modify('stream.cpp',('#include "stream_api.hpp"','#include "stream_api.hpp"\n#include <cstdio>\n#include <cstdlib>'),
('        const bool direct=packed>=raw-raw/4 || bytes>=2*raw;', '''        auto id=std::getenv("AST_TRIAL");
        const bool enabled=id && std::atoi(id)==257;
        const bool direct=packed>=raw-raw/4 || (enabled && bytes>=2*raw);
        if(auto path=std::getenv("AST_METERS"))if(auto log=std::fopen(path,"a")){
            std::fprintf(log,"%s,%zu,%zu,%llu,%d\\n",std::getenv("AST_CASE"),raw,packed,bytes,int(direct));
            std::fclose(log);
        }'''))
