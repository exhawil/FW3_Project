from pathlib import Path
exec(Path(__file__).with_name('guard.py').read_text())
s=(dst/'guard.cpp').read_text()
s=s.replace('groupBytes*2+frame','groupBytes*8+frame').replace('3*room+65536','200*1024*1024').replace('group<3;','group<9;')
s=s.replace('group==2?1:group==0?21:20','group==8?1:20').replace('group==0 && i>=19?frame/2:frame','frame')
s=s.replace('if(group && i<2)','if(group || i)')
s=s.replace('group==1 && past?U(groupBytes-3*frame/4):0','past?U(groupBytes-frame):0')
s=s.replace('group==1 && past?U(groupBytes-frame/2):U(frame/2)','past?U(groupBytes-frame/2):U(frame/2)')
s=s[:s.index('    U pass=0,reject=0;')]+r'''    Corpus c;c.create(writer,0,false);
    Edge dest(c.x.size());
    U pass=0,reject=0;
    for(U width:{2,20}){
        Pool<RouteBase> pool(width,reader);
        for(U mode:{0,8,8,8}){
            std::fill(dest.data.begin(),dest.data.end(),0xcd);
            auto stats=restoreArm(mode,c.data,dest.data,pool);
            need(stats.jobs==161 && !std::memcmp(dest.data.data(),c.x.data(),c.x.size()));++pass;
            for(auto n:{size_t(0),size_t(15),c.data.size()-9,c.data.size()-1}){
                bool ok=true;
                try{restoreArm(mode,View(c.data).first(n),dest.data,pool);}catch(const std::runtime_error&){ok=false;}
                need(!ok);++reject;
            }
        }
    }
    printf("raw,wire,passed,rejected\n%zu,%zu,%u,%u\n",c.x.size(),c.data.size(),pass,reject);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
'''
(dst/'chain.cpp').write_text(s)
