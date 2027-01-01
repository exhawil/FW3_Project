int wmain()try{
    RouteApi packer(fs::absolute(L"FW3Ast.dll").c_str(),true,false);
    RouteApi reader(fs::absolute(L"newread.dll").c_str(),false,false);
    RouteApi old(fs::absolute(L"release.dll").c_str(),true,false);
    RouteApi oldReader(fs::absolute(L"oldread.dll").c_str(),false,false);
    DuoBase enc(packer.active),dec(reader.active),prior(old.active),before(oldReader.active);
    Edge out(room),baseline(room);
    U seed=632;auto draw=[&](){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;};
    U cases=0,changed=0,rejected=0,decoded=0;
    auto run=[&](View input){
        size_t n=input.size();
        Edge src(n),raw(n);std::memcpy(src.data.data(),input.data(),n);
        old.select(74);packer.select(74);
        auto x=prior.pack(src.data,baseline.data);
        auto y=enc.pack(src.data,out.data);
        need(!std::memcmp(src.data.data(),input.data(),n));
        changed+=(x!=y || std::memcmp(baseline.data.data(),out.data.data(),x)!=0);
        auto check=[&](DuoBase& codec,View wire){
            std::fill(raw.data.begin(),raw.data.end(),0xcd);
            codec.unpack(wire,raw.data);
            need(!std::memcmp(raw.data.data(),input.data(),n));++decoded;
        };
        Edge exact(y);
        auto z=exact.data;std::memcpy(z.data(),out.data.data(),y);
        check(before,z);check(dec,z);check(dec,baseline.data.first(x));
        packer.select(74);
        auto bytes=packer.owned(enc.ctx,src.data.data(),n,out.data.data(),room);
        need(bytes==y && !std::memcmp(out.data.data(),z.data(),y));
        check(before,out.data.first(bytes));
        for(auto length:{size_t(0),size_t(10),y/2,y-1}){
            need(!reader.active.unpack(dec.ctx,z.data(),length,raw.data.data(),n));++rejected;
        }
        z[2]^=0x10;
        need(!reader.active.unpack(dec.ctx,z.data(),y,raw.data.data(),n));++rejected;
        ++cases;
    };
    for(size_t base:{4096,65536,131072,262144,4194304})
        for(int offset:{-37,-13,-12,-11,-7,-1,0,1,11,12,13,37}){
            size_t n=base+offset;if(n>frame)continue;
            Bytes bytes(n);
            for(U t=0;t<7;t++){
                for(size_t i=0;i<n;i++){
                    U x=draw();
                    bytes[i]=B(t==0?x:t==1?x%9+65:t==2?0:t==3?i%251:t==4?(i%769<530?x:i%16):t==5?(i%6?x%40:0):i*53);
                }
                if(t==6){
                    for(size_t i=0;i+1200<=n;i+=1200){
                        for(size_t k=0;k<510+(i/1200)%6;k++)bytes[i+k]=B(draw());
                    }
                }
                run(bytes);
            }
        }
    auto libs=input(L"libraries");
    for(size_t i=0;i+frame<=libs.size();i+=frame)run(View(libs).subspan(i,frame));
    need(changed && decoded==4*cases && rejected==5*cases);
    printf("cases,changed,decoded,rejected\n%u,%u,%u,%u\n",cases,changed,decoded,rejected);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
