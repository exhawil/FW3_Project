int wmain()try{
    U seed=991045;
    auto draw=[&](){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;};
    U count=0,changed=0,legacy=0,reject=0,live=0,newer=0,owned=0;
    for(U n:{1,39,48,121,512,1024,2047,2048,2049,2071,4095,4096,4097,8191,8192,16383,16384,16385}){
        Edge buf(n);auto x=buf.data;
        for(U j=0;j<3;j++)for(U t=0;t<64;t++){
            for(auto& b:x)b=B(draw());
            Bytes ref(x.begin(),x.end());
            bool acted=false;
            for(size_t off=0;off+2048<=n;off+=2048){
                auto p=x.data()+off;
                if(t<48){
                    U a=draw();
                    for(U k=j*4;k+12<=2048;k+=12){
                        auto b=a+1+draw()%65535;
                        put(p+k,a);put(p+k+4,b);put(p+k+8,draw());a=b+draw()%65536;
                    }
                    if(t%3==0)for(U k=80;k<1952;k++)p[k]=B(draw());
                }
                std::memcpy(ref.data()+off,p,2048);
                auto phase=triples::phase(p,1980);
                if(!phase)continue;
                acted=true;
                U end=0,last=0;
                auto src=p+phase;
                for(U i=0;i<160;++i){
                    U a=load(src),b=load(src+4),c=load(src+8),delta=c-last;
                    U cols[]={a-end,b-a,(delta<<1)^U(0-(delta>>31))};
                    for(U f=0;f<3;f++)for(U h=0;h<4;h++)
                        ref[off+phase+i+(4*f+h)*160]=B(cols[f]>>(8*h));
                    end=b;last=c;src+=12;
                }
            }
            Bytes orig(x.begin(),x.end());
            triples::changed=false;triples::active=true;
            triples::process<false>(x);
            need(acted==triples::changed && !std::memcmp(x.data(),ref.data(),n));
            triples::process<true>(x);
            need(!std::memcmp(x.data(),orig.data(),n));changed+=acted;++count;
        }
    }
    RouteApi packer(fs::absolute(L"FW3Ast.dll").c_str(),true,false);
    RouteApi reader(fs::absolute(L"newread.dll").c_str(),false,false);
    RouteApi old(fs::absolute(L"release.dll").c_str(),true,false);
    RouteApi oldReader(fs::absolute(L"oldread.dll").c_str(),false,false);
    DuoBase enc(packer.active),dec(reader.active),prior(old.active),before(oldReader.active);
    Edge output(room),raw(frame),ownedData(frame);
    auto sample=input(L"libraries");
    for(size_t i=0;i+frame<=sample.size();i+=frame){
        View v=View(sample).subspan(i,frame);
        packer.select(74);old.select(74);
        auto z=prior.pack(v,output.data);
        dec.unpack(output.data.first(z),raw.data);need(!std::memcmp(raw.data.data(),v.data(),frame));++legacy;
        for(U a:{0,1}){
            auto writable=ownedData.data;
            std::memcpy(writable.data(),v.data(),frame);
            packer.select(74);
            auto len=a?packer.owned(enc.ctx,writable.data(),frame,output.data.data(),room):enc.pack(v,output.data);
            need(len>=11 && len<=room);
            Edge exact(len);auto s=exact.data;std::memcpy(s.data(),output.data.data(),len);
            dec.unpack(s,raw.data);need(!std::memcmp(raw.data.data(),v.data(),frame));++live;
            if(s[0]!=130)continue;
            ++newer;owned+=a;
            auto fail=[&](size_t n){
                need(!reader.active.unpack(dec.ctx,s.data(),n,raw.data.data(),frame));++reject;
            };
            need(!oldReader.active.unpack(before.ctx,s.data(),len,raw.data.data(),frame));++reject;
            for(size_t n:{size_t(0),size_t(10),size_t(18),len/2,len-1})fail(n);
            s[0]=243;fail(len);s[0]=130;
            for(size_t p:{size_t(1),size_t(5)}){s[p]^=1;fail(len);s[p]^=1;}
            dec.unpack(s,raw.data);need(!std::memcmp(raw.data.data(),v.data(),frame));
        }
    }
    need(newer>owned && owned && changed && count>changed);
    puts("cases,changed,legacy,live,newer,owned,rejected");
    std::printf("%u,%u,%u,%u,%u,%u,%u\n",count,changed,legacy,live,newer,owned,reject);return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
