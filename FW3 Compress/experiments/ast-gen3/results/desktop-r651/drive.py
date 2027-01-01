from pathlib import Path
import sys,runpy
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
runpy.run_path(str(lab.parent/'desktop-r632/strict.py'))
s=(dst/'strict.cpp').read_text()
def patch(file,a,b):
    p=dst/file
    t=p.read_text()
    assert t.count(a)==1,(file,a)
    p.write_text(t.replace(a,b))
main=s[:s.index('    struct Test {')]+'''    RouteApi writer(fs::absolute(argv[5]).c_str(),true,width>1),reader(fs::absolute(L"release.dll").c_str(),false,width>1);
    writer.predict=writer.word=writer.fringe=writer.history=true;
    Pool<RouteBase> team(width,writer),decoder(width,reader);
    Bytes data(x.size()+x.size()/4+room),result(x.size());
'''+s[s.index('        resident::Borrowed src{View{x}};'):s.index('        std::fill(result.begin()')]+'''    auto fingerprint=hash(wire);
    puts("threads,trial,arm,raw,bytes,pack,restore,peak,source,wire,jobs,links,saved,depth");
    for(int i=-1;i<int(rounds);++i)for(size_t k=0;k<arms.size();++k){
        unsigned arm=arms[(k+size_t(i<0?0:i))%arms.size()]-L'0';
        std::fill(result.begin(),result.end(),0xcd);
        auto c=Clock::now();
        auto counted=restoreArm(arm,wire,Out(result),decoder);
        auto d=Clock::now();
        need(x==result && hash(wire)==fingerprint && counted.jobs==stats.jobs && hash(x)==orig);
'''+s[s.index('        PROCESS_MEMORY_COUNTERS mem{};'):]
