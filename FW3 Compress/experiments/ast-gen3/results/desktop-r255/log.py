from pathlib import Path
exec(Path(__file__).with_name('hint.py').read_text())
modify('stream.cpp',('#include "stream_api.hpp"','#include "stream_api.hpp"\n#include <cstdio>\n#include <cstdlib>'),
('        file.select(direct);','''        if(auto path=std::getenv("AST_METERS"))if(auto log=std::fopen(path,"a")){
            std::fprintf(log,"%s,%zu,%zu,%llu,%d\\n",std::getenv("AST_CASE"),raw,packed,bytes,int(direct));
            std::fclose(log);
        }
        file.select(direct);'''))
