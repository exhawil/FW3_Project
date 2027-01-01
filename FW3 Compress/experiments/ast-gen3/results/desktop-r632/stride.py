from pathlib import Path
exec(Path(__file__).with_name('tools.py').read_text())
patch('slot.hpp','// For two 48-bit words', '''static unsigned choice632;
extern "C" __declspec(dllexport) void QuantMode(unsigned v){choice632=v;}
// For two 48-bit words''')
patch('slot.hpp','            return parse<mode,false,experiment,0,0,true,ROUTE_SLOT>(ms,seq,rep,src,len);',
    '            switch(choice632){\n'+''.join('            case %d:return parse<mode,false,experiment,0,0,true,ROUTE_SLOT+4096*%d>(ms,seq,rep,src,len);\n'%(j,j) for j in range(9))+'            default:std::abort();\n            }')
patch('slot.hpp','linked::Local<route> localRoute;', 'linked::Local<route&255> localRoute;')
patch('scout.inc','(route>>8)?(route>>8):','((route>>8)&15)?((route>>8)&15):')
patch('scout.inc','auto delta=step+size_t(cursor-anchor)/128;', '''constexpr unsigned arm=route>>12;
            const size_t gap632=size_t(cursor-anchor);
            constexpr unsigned scale=arm==1?64:arm==2?32:arm==3?16:arm==4?8:128;
            auto delta=step+gap632/scale;
            if constexpr(arm==5)delta=step+2*(gap632/32);
            if constexpr(arm==6)delta=step+4*(gap632/32);
            if constexpr(arm==7)delta=step+2*(gap632/16);
            if constexpr(arm==8)delta=step+4*(gap632/16);''')
