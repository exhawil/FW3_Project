"""Generate the file-test driver against the installed .ast CLI. Run beside io-pairs.cpp's parent."""
from pathlib import Path
import sys
dest=Path(sys.argv[1])
src=(Path(__file__).resolve().parents[1]/"io-pairs.cpp").read_text()
src=src[:src.index('int wmain(')]
line='auto cmd=quote(exe)+(encode?L" "+pack+L" ":L" unpack ")+quote(src)+L" "+quote(dst);'
assert src.count(line)==1
src=src.replace(line,'''
    auto cmd=pack==L"gen2"?
        quote(exe)+(encode?L" compress ":L" extract ")+quote(src)+L" --output "+quote(dst)+
            L" --threads 20"+(encode?L"":L" --on-conflict fail"):
        quote(exe)+(encode?L" pack ":L" unpack ")+quote(src)+L" "+quote(dst);
''')
with dest.open('x',encoding='utf-8') as f:
    f.write(src+r'''
int wmain(int argc,wchar_t** argv)try{
    check(argc==5,"gen2-pair fw3.exe lead75.exe panel work");
    const fs::path exe[]={fs::absolute(argv[1]),fs::absolute(argv[2])};
    const fs::path panel=argv[3],work=fs::absolute(argv[4]);
    check(fs::create_directory(work),"new scratch directory");
    auto source=work/L"input.bin",dir=work/L"out";
    Bytes x(4<<20),y(x.size());
    std::ofstream file(source,std::ios::binary);
    for(int i=0;i<1000;++i){
        wchar_t name[24];swprintf_s(name,L"%04d.bin",i);
        transfer(panel/name,file,x);
    }
    file.close();
    check(file.good() && fs::file_size(source)==610000000,"panel size");
    puts("trial,arm,bytes,pack_ms,unpack_ms,pack_peak,unpack_peak,pack_cpu_ms,unpack_cpu_ms,verified");
    for(int t=-1;t<4;++t)for(int k=0;k<2;++k){
        int arm=k^((std::max(t,0)+(panel.filename().native().at(1)-L'0'))&1);
        auto wire=work/(arm?L"trial.ag3":L"trial.ast");
        auto out=arm?work/L"out.bin":dir/L"trial"/L"input.bin";
        auto label=arm?L"gen3":L"gen2";
        auto a=run(exe[arm],true,source,wire,label);
        auto b=run(exe[arm],false,wire,arm?out:dir,label);
        compare(source,out,x,y);
        printf("%d,%d,%llu,%.4f,%.4f,%zu,%zu,%.4f,%.4f,610000000\n",t,arm,(unsigned long long)fs::file_size(wire),
               a.ms,b.ms,a.peak,b.peak,a.cpu,b.cpu);
        fflush(stdout);
        check(fs::remove(out) && (arm || (fs::remove(dir/L"trial") && fs::remove(dir))) && fs::remove(wire),"cleanup");
    }
    check(fs::remove(source) && fs::remove(work),"scratch cleanup");
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
''')
