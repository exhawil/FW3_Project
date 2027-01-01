from pathlib import Path
exec(Path(__file__).with_name('driver.py').read_text())
# Always use exact comparisons. Relax only the sampling and size limits.
patch('borrow.hpp','struct Scout {','inline U trial=0;\nstruct Scout {')
patch('schedule.hpp','    return hits>=2 && hits*3>=group.size()*(mode>=Multi?2:1);','    return trial?group.size()>1:hits>=2 && hits*3>=group.size()*(mode>=Multi?2:1);')
patch('borrow.hpp','if(!structured(x))continue;', 'if(trial ? x.size()<262144 : !structured(x))continue;')
patch('borrow.hpp','if(!found && examined>=','if(!trial && !found && examined>=')
patch('borrow.hpp','b.length>=4096','b.length>=1024')
patch('borrow.hpp','length>=16384','length>=4096')
patch('borrow.hpp','auto hash=bits*0x9e3779b185ebca87ULL;', '''if(trial>=4)bits^=std::rotl(key(p+i+8),19);
                auto hash=bits*0x9e3779b185ebca87ULL;''')
patch('borrow.hpp','    std::unique_ptr<U[]> slots;', '''    std::unique_ptr<U[]> slots;
    void compare(auto jobs,auto publish){
        if(trial==3 || trial==4)scan<383,true,true,true,true,16,4096>(jobs,publish);
        else if(trial==5)scan<383,true,true,true,true,16,1024>(jobs,publish);
        else if(trial==6)scan<263,true,true,true,true,16,1024>(jobs,publish);
        else scan<509,true,true,true,true,16,4096>(jobs,publish);
    }''')
for name in ('schedule.hpp','stream.hpp','window.hpp'):
    p=dst/name
    s=p.read_text()
    s=s.replace('scout.template scan<509,true,true,true,true,16,4096>(', 'scout.compare(')
    s=s.replace('scout.scan<509,true,true,true,true,16,4096>(', 'scout.compare(')
    p.write_text(s)
patch('engine.hpp','        size_t z=compress(residual,wire.subspan(header,room),writable);','''        size_t z;
        if(trial>=2 && words::choose(residual)){
            std::swap(tempResidual,residualBytes);
            z=encode(residual,wire,{},false);
            std::swap(tempResidual,residualBytes);
            need(z<=room-links.trailer());
            std::memmove(wire.data()+header,wire.data(),z);
        }else z=compress(residual,wire.subspan(header,room),writable);''')
patch('engine.hpp','    std::unique_ptr<B[]> residualBytes;', '    std::unique_ptr<B[]> residualBytes,tempResidual;')
patch('engine.hpp','        base.unpack(s.first(s.size()-links.trailer()),y.subspan(gaps.offset,n-links.length));','''        auto body=s.first(s.size()-links.trailer());
        auto target=y.subspan(gaps.offset,n-links.length);
        if(body.size()>=header && load(body.data())==magic){
            need(body[11]==Shrink || body[11]==Duo || body[11]==DiffMap);
            decode(body,target);
        }else base.unpack(body,target);''')
main=main.replace('api.predict=api.word=api.fringe=true;', 'need(arm<=6);trial=arm;api.predict=api.word=api.fringe=true;')
(dst/'relax.cpp').write_text(main)
