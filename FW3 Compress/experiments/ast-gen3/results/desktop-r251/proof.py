from pathlib import Path
exec(Path(__file__).with_name('select.py').read_text())
modify('file.cpp',('#include "file.hpp"','#include "file.hpp"\n#include <cstdio>\n#include <cstdlib>\n#include <cstring>'),
('    bool done=false;', '''    unsigned long long borrowed=0;
    static void inject(const char* point){
        if(auto test=std::getenv("AST_ERROR");test && !std::strcmp(test,point)){
            SetLastError(ERROR_DISK_FULL);
            fail(point);
        }
    }
    bool done=false;'''),
('            transfer<true>(h,pos-used,View{aligned,n});','''            inject("packet");
            borrowed+=n;
            transfer<true>(h,pos-used,View{aligned,n});'''),
('        transfer<true>(h,0,View{head,page});','''        inject("header");
        transfer<true>(h,0,View{head,page});'''),
('            FILE_END_OF_FILE_INFO info{};', '''            inject("trim");
            FILE_END_OF_FILE_INFO info{};'''),
('fail("trim AST");\n        }','''fail("trim AST");
        }
        if(auto path=std::getenv("AST_METERS"))if(auto f=std::fopen(path,"a")){
            std::fprintf(f,"%s,finish,%llu,%llu\\n",std::getenv("AST_CASE"),pos,borrowed);
            std::fclose(f);
        }'''))
modify('stream.cpp',('#include "stream_api.hpp"','#include "stream_api.hpp"\n#include <cstdio>\n#include <cstdlib>'),
('file.select(packed>=raw-raw/4);','''if(auto path=std::getenv("AST_METERS"))if(auto f=std::fopen(path,"a")){
        std::fprintf(f,"%s,select,%zu,%zu\\n",std::getenv("AST_CASE"),raw,packed);
        std::fclose(f);
    }
    file.select(packed>=raw-raw/4);'''))
