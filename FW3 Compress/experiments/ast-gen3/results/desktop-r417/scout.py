from pathlib import Path
exec(Path(__file__).with_name('common.py').read_text())
patch('borrow.hpp','struct Scout {','''inline U lead=0;
struct Scout {''')
patch('borrow.hpp','if((k+17)*step<=x.size())_mm_prefetch((const char*)(p+at(k+16,id)),_MM_HINT_T0);','''auto depth=lead==1?4u:lead==2?8u:lead==4?24u:lead==5?32u:lead==6?48u:lead==7?64u:16u;
                if((k+depth+1)*step+64<=x.size()){
                    auto f=(const char*)(p+at(k+depth,id));
                    _mm_prefetch(f,_MM_HINT_T0);
                    if(lead)_mm_prefetch(f+64,_MM_HINT_T0);
                }''')
patch('window.hpp','inline Counts windowPack','''inline double planMs;
inline Counts windowPack''')
patch('window.hpp','    if(left)now->plan(take(),ranked,pool.wordWidth());','''    auto start=std::chrono::steady_clock::now();
    if(left)now->plan(take(),ranked,pool.wordWidth());
    planMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();''')
main=main.replace('api.arm=arm;', 'api.arm=arm;lead=arm;planMs=0;').replace('saved,depth','saved,depth,planning').replace('printf(",%u\\n",depth);','printf(",%u,%.5f\\n",depth,planMs);')
assert 'depth,planMs' in main
(dst/'scout.cpp').write_text(main)
