// Pass R56, R61, current CLI paths, the hard input panel and a new scratch folder.
#define wmain pairs_entry
#include "io-pairs.cpp"
#undef wmain
int wmain(int argc,wchar_t** argv)try{
    check(argc==6,"verify-region r56 r61 current hard scratch");
    auto work=fs::absolute(argv[5]);
    check(fs::create_directory(work),"exclusive scratch");
    auto src=work/L"input.bin",dst=work/L"restore.bin",old=work/L"base.ag3",
         test=work/L"trial.ag3",now=work/L"current.ag3";
    auto base=fs::absolute(argv[1]),trial=fs::absolute(argv[2]),current=fs::absolute(argv[3]);
    Bytes x(4<<20),y(4<<20);
    std::ofstream out(src,std::ios::binary);
    for(int i=0;i<1000;++i){
        wchar_t name[20];
        swprintf_s(name,L"%04d.bin",i);
        transfer(fs::path(argv[4])/name,out,x);
    }
    out.close();
    check(out.good() && fs::file_size(src)==610000000,"length");
    run(base,true,src,old);
    run(trial,true,src,test);
    run(current,true,src,now);
    compare(old,now,x,y);
    printf("base/current %llu identical, regional trial %llu\n",
           (unsigned long long)fs::file_size(old),(unsigned long long)fs::file_size(test));
    auto verify=[&](const auto& exe,const auto& wire){
        run(exe,false,wire,dst);
        compare(src,dst,x,y);
        check(fs::remove(dst),"remove restored file");
    };
    verify(base,test);
    verify(current,test);
    verify(trial,now);
    verify(current,old);
    check(fs::remove(old)&&fs::remove(test)&&fs::remove(now)&&fs::remove(src)&&fs::remove(work),"scratch cleanup");
    puts("R56/R62 read R61, R61 read R62, R62 read R56. All bytes verified.");
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
