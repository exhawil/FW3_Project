from pathlib import Path
import runpy,sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
runpy.run_path(str(lab.parent/'desktop-r525/chosen.py'))
main=(dst/'chosen.cpp').read_text()
a=main.index('    auto dll=')
b=main.index('    Bytes data(',a)
main=main[:a]+'''    struct Test {
        RouteApi writer,reader;
        Pool<RouteBase> enc,dec;
        Test(const fs::path& w,const fs::path& r,U width,U readWidth)
          : writer(w.c_str(),true,width>1),reader(r.c_str(),false,readWidth>1),
            enc(width,writer),dec(readWidth,reader){
            writer.predict=writer.word=writer.fringe=writer.history=true;
        }
    };
    std::unique_ptr<Test> pairs[2];
    U readWidth=width;
    for(auto arm:arms){
        need(arm=='0' || arm=='1');bool old=arm=='0';
        pairs[!old]=std::make_unique<Test>(fs::absolute(old?L"release.dll":argv[5]),
            fs::absolute(old?L"oldread.dll":L"newread.dll"),width,readWidth);
    }
'''+main[b:]
a=main.index('        need(arm<=1);')
b=main.index('        resident::Borrowed',a)
main=main[:a]+'''        auto& team=pairs[arm]->enc;auto& decoder=pairs[arm]->dec;
'''+main[b:]
(dst/'compare.cpp').write_text(main)
