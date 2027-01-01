from pathlib import Path
exec(Path(__file__).with_name('drive.py').read_text())
main=main.replace('    Pool<RouteBase> team(width,writer),decoder(width,reader);','''    RouteApi other(fs::absolute(L"candidate.dll").c_str(),false,width>1);
    Pool<RouteBase> team(width,writer);
    static RouteApi* alternative;
    static unsigned choose;
    alternative=&other;
    struct Pair: RouteBase{
        DuoBase alt;
        explicit Pair(RouteApi& api):RouteBase(api),alt(alternative->active){}
        void unpack(View x,Out y){need(!api.select);(choose?alt:active).unpack(x,y);}
    };
    Pool<Pair> decoder(width,reader);''').replace('        auto c=Clock::now();','        choose=arm;\n        auto c=Clock::now();')
assert 'struct Pair:' in main and 'choose=arm' in main
(dst/'paired.cpp').write_text(main)
