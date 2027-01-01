    Edge reference(room),dest(4096);
    U total=0,reject=0,restores=0;
    for(size_t n=1;n<4096;++n){
        Edge input(n),result(n);
        auto v=input.data;
        for(U kind=0;kind<4;++kind){
            U i=0;
            for(auto& c:v){
                auto rnd=draw();
                c=kind==0?B(rnd):kind==1?B(n):kind==2?B((rnd%26)+65):B((i++/17)%8);
            }
            Bytes copy(v.begin(),v.end());
            old.select(0);packer.select(0);
            auto x=prior.pack(v,reference.data);
            auto y=enc.pack(v,out.data);
            need(x==y && out.data[0]==151 && out.data[9]==1 && y>=11 && y<8192);
            need(!std::memcmp(reference.data.data(),out.data.data(),y));
            need(!std::memcmp(v.data(),copy.data(),n));
            Edge exact(y);auto z=exact.data;
            std::memcpy(z.data(),out.data.data(),y);
            auto check=[&](View s){
                std::fill(result.data.begin(),result.data.end(),0xcd);
                dec.unpack(s,result.data);
                need(!std::memcmp(result.data.data(),copy.data(),n));++restores;
            };
            check(z);
            packer.select(0);
            auto len=packer.owned(enc.ctx,v.data(),n,out.data.data(),room);
            need(len==y && !std::memcmp(z.data(),out.data.data(),y));check(out.data.first(y));
            auto fail=[&](View s,Out dst){
                need(!dec.api.unpack(dec.ctx,s.data(),s.size(),dst.data(),dst.size()));++reject;
            };
            fail(z.first(y-1),result.data);
            fail(z.first(y/2),result.data);
            fail(z,dest.data.first(n+1));
            fail(z,dest.data.first(n-1));
            z[1]^=1;fail(z,result.data);z[1]^=1;
            z[0]=243;fail(z,result.data);z[0]=151;
            z[10]^=1;fail(z,result.data);z[10]^=1;
            out.data[y]=0;fail(out.data.first(y+1),result.data);
            std::memcpy(out.data.data()+y,z.data()+10,y-10);
            fail(out.data.first(2*y-10),result.data);
            check(reference.data.first(y));
            ++total;
        }
    }
    printf("cases,exact,rejected\n%u,%u,%u\n",total,restores,reject);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
