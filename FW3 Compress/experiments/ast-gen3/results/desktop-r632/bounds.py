from pathlib import Path
exec(Path(__file__).with_name('debug.py').read_text())
s=s[:s.index('int wmain(')]+r'''int wmain()try{
    RouteApi packer(fs::absolute(L"FW3Ast.dll").c_str(),true,false);
    RouteApi reader(fs::absolute(L"newread.dll").c_str(),false,false);
    RouteApi old(fs::absolute(L"release.dll").c_str(),true,false);
    RouteApi oldReader(fs::absolute(L"oldread.dll").c_str(),false,false);
    DuoBase enc(packer.active),dec(reader.active),prior(old.active),before(oldReader.active);
    Edge out(room);U seed=632;
    auto draw=[&](){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;};
    puts("n,t,arm,bytes,root,tag,old,new");
    for(size_t n:{4059,1,10,127,2048,4095,4096,4097,65535,131071,131072,131073,262144}){
        Edge src(n),raw(n);
        for(int t=0;t<3;t++){
            for(auto& c:src.data)c=t==0?B(draw()):t==1?'a':B(65+draw()%20);
            for(int arm:{0,1}){
                old.select(74);packer.select(74);
                auto& p=arm?enc:prior;
                auto y=p.api.pack(p.ctx,src.data.data(),n,out.data.data(),room);
                auto ok=[&](DuoBase& v){
                    std::fill(raw.data.begin(),raw.data.end(),0);
                    return y>10 && y<=room && v.api.unpack(v.ctx,out.data.data(),y,raw.data.data(),n)==n && !std::memcmp(raw.data.data(),src.data.data(),n);
                };
                printf("%zu,%d,%d,%zu,%d,%d,%d,%d\n",n,t,arm,y,y?out.data[0]:0,y?out.data[9]:0,ok(before),ok(dec));fflush(stdout);
            }
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
'''
(dst/'bounds.cpp').write_text(s)
