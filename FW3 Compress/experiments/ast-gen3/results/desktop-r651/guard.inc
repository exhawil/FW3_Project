struct Corpus {
    Bytes x=Bytes(groupBytes*2+frame),data=Bytes(3*room+65536);
    void create(RouteApi& writer,U fault,bool duplicate){
        auto enc=std::make_unique<Engine<RouteBase>>(writer);
        Bytes work(header+room);
        auto cursor=data.data();
        auto append=[&](auto v){put(cursor,v);cursor+=sizeof(v);};
        uint64_t tag=fileMagic^x.size();
        append(fileMagic);append(uint64_t(x.size()));
        for(size_t group=0;group<3;++group){
            Batch b;
            size_t count=group==2?1:group==0?21:20;
            b.count=count;
            auto info=cursor;cursor+=12+4*count;
            size_t offset=group*groupBytes;
            for(size_t i=0;i<count;i++){
                size_t n=group==0 && i>=19?frame/2:frame;
                auto y=Out(x).subspan(offset,n);
                U start=U(offset/8+3),step=U(1+2*i);
                if(duplicate && group==0 && i==20){
                    b.codes[i]=alias|19;
                    std::memcpy(y.data(),y.data()-n,n);offset+=n;continue;
                }
                ramp(y,start,step);
                size_t z;
                if(group && i<2){
                    bool past=i==0;
                    Links links;
                    auto add=[&](U from,U to,U len){
                        links.spans[links.count++]={1,from,to,len};
                        links.length+=len;
                        auto src=past?x.data()+(group-1)*groupBytes:y.data()-frame;
                        std::memcpy(y.data()+to,src+from,len);
                    };
                    add(group==1 && past?U(groupBytes-3*frame/4):0,0,U(frame/2));
                    add(group==1 && past?U(groupBytes-frame/2):U(frame/2),U(frame/2),U(frame/4));
                    z=enc->link(y,work,links,{},past);
                    if(group==1 && !i && fault){
                        auto p=work.data()+z-links.trailer();
                        Kind kind=PastMany;
                        if(fault==1)put(p+8,U(2));
                        if(fault==2)put(p+12,U(groupBytes-1));
                        if(fault==3){kind=Bundle;put(p+12,U(0));put(p+28,U(0));}
                        if(fault==4)put(p+16,U(frame-1));
                        if(fault==5)*p^=0x80;
                        if(fault==6)put(work.data()+z-4,U(17));
                        if(fault==7)put(p+20,U(0xffffffff));
                        seal(work,kind,U(n),z-header);
                    }
                }else{
                    put(work.data()+header,hash(y));put(work.data()+header+8,start);put(work.data()+header+12,step);
                    z=seal(work,Linear,U(n),16);
                }
                need(z<=size_t(data.data()+data.size()-cursor));
                b.codes[i]=U(z);std::memcpy(cursor,work.data(),z);
                auto& j=b.jobs.emplace_back();j.encoded={cursor,z};j.length=z;
                cursor+=z;offset+=n;
            }
            put(info,U(count));std::memcpy(info+4,b.codes.data(),4*count);
            tag=b.stamp(tag);put(info+4+4*count,tag);
        }
        append(~tag);data.resize(cursor-data.data());
    }
};
int wmain()try{
    RouteApi writer(fs::absolute(L"FW3Ast.dll").c_str(),true,true);
    RouteApi reader(fs::absolute(L"release.dll").c_str(),false,true);
    U pass=0,reject=0;
    for(U width:{1,2,8,20}){
        Pool<RouteBase> pool(width,reader);
        for(bool alias:{false,true}){
            Corpus c;Edge out(c.x.size());
            for(U fault:{0,1,2,3,4,5,6,7,0}){
                c.data.resize(3*room+65536);c.create(writer,fault,alias);
                Edge exact(c.data.size());std::memcpy(exact.data.data(),c.data.data(),c.data.size());
                for(U mode:{0,8}){
                    std::fill(out.data.begin(),out.data.end(),0xcd);
                    bool ok=true;
                    try{restoreArm(mode,exact.data,out.data,pool);}catch(const std::runtime_error&){ok=false;}
                    need(ok==(fault==0));
                    if(ok){need(!std::memcmp(c.x.data(),out.data.data(),c.x.size()));++pass;}else ++reject;
                }
            }
        }
    }
    printf("passed,rejected\n%u,%u\n",pass,reject);return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
