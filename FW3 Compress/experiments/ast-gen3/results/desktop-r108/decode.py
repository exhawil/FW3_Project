from pathlib import Path
import sys
s=(Path(__file__).resolve().parents[2]/"io-pairs.cpp").read_text()
a=s.index('    puts("trial,arm,bytes')
b=s.index('    return 0;',a)
out=s[:a]+r'''    run(exe[0],true,source,orig);
    puts("trial,arm,bytes,unpack_ms,unpack_peak,cpu_ms,read");
    for(int t=-1;t<16;++t)for(int k=0;k<2;++k){
        int arm=k^(std::max(t,0)&1);
        auto z=run(exe[arm],false,orig,out);
        compare(source,out,x,y);
        printf("%d,%d,%llu,%.4f,%zu,%.3f,%llu\n",t,arm,(unsigned long long)fs::file_size(orig),
               z.ms,z.peak,z.cpu,(unsigned long long)z.read);
        fflush(stdout);
        check(fs::remove(out),"output cleanup");
    }
    check(fs::remove(orig) && fs::remove(source) && fs::remove(work),"scratch cleanup");
'''+s[b:]
Path(sys.argv[1]).write_bytes(out.encode())
