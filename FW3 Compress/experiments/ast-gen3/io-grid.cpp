// Run the study executable with a balanced crossover and a frozen wire oracle.
#define wmain pairs_entry
#include "io-pairs.cpp"
#undef wmain
int wmain(int argc,wchar_t** argv)try{
    check(argc==6,"io-grid frozen-cli study-cli panel scratch arms");
    auto oracle=fs::absolute(argv[1]),exe=fs::absolute(argv[2]);
    auto panel=fs::absolute(argv[3]),work=fs::absolute(argv[4]);
    std::wstring arms=argv[5];
    size_t count=arms.size();
    check(count==4 && arms.find_first_not_of(L"ABCDEFGHIJKLMNOPQRSTUVWXYZ")==arms.npos,"arms");
    check(fs::create_directory(work),"scratch");
    auto src=work/L"src.bin",ref=work/L"ref.ag3",actual=work/L"temp.ag3",restored=work/L"out.bin";
    Bytes x(4<<20),y(x.size());
    std::ofstream file(src,std::ios::binary);
    for(int i=0;i<1000;++i){
        wchar_t name[24];swprintf_s(name,L"%04d.bin",i);
        transfer(panel/name,file,x);
    }
    file.close();
    check(file.good() && fs::file_size(src)==610000000,"panel");
    run(oracle,true,src,ref);
    run(oracle,false,ref,restored);
    compare(src,restored,x,y);
    check(fs::remove(restored),"initial cleanup");
    puts("trial,arm,bytes,pack_ms,unpack_ms,pack_peak,unpack_peak,cpu_ms,read_bytes");
    for(int t=-1;t<4;++t)for(int j:{0,1,3,2}){
        wchar_t arm=arms[(std::max(t,0)+j)%count];
        auto a=run(exe,true,src,actual,std::wstring(1,arm));
        check(a.read>=fs::file_size(src),"read accounting");
        auto b=run(oracle,false,actual,restored);
        compare(src,restored,x,y);
        compare(ref,actual,x,y);
        printf("%d,%c,%llu,%.4f,%.4f,%zu,%zu,%.4f,%llu\n",t,char(arm),
               (unsigned long long)fs::file_size(actual),a.ms,b.ms,a.peak,b.peak,a.cpu,a.read);
        fflush(stdout);
        check(fs::remove(actual)&&fs::remove(restored),"trial cleanup");
    }
    check(fs::remove(ref)&&fs::remove(src)&&fs::remove(work),"cleanup");
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
