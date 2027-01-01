from pathlib import Path
exec(Path(__file__).with_name('past.py').read_text())
p=dst/'stream.hpp'
s=p.read_text()
s=s[:s.index('        prefix.bytes={};')]+'''        prefix=Prefix{};
'''+s[s.index('        size_t parent=0,forced=0;'):]
s=s.replace('        if(!prefix.bytes.empty())for(auto& j:jobs)j.prefix=&prefix;\n','')
p.write_text(s)
p=dst/'schedule.hpp'
s=p.read_text()
s=s[:s.index('    std::vector<uint64_t> slots;')]+'''    std::unique_ptr<U[]> slots;
    U offset[cohort]{};
    U used=0;
    size_t gain=0;
    void keep(View x,auto range,Scout& scout,U mode){
        if(!mode || !scout.slots)return;
        size_t amount=0;
        for(auto& job:range)amount+=job.borrow.length;
        if(amount<frame/4 || amount<=gain)return;
        arm=mode;gain=amount;bytes=x;used=U(range.size());
        for(U i=0;i<used;++i)offset[i]=U(range[i].raw.data()-x.data());
        slots=std::move(scout.slots);
    }
'''+s[s.index('    Links match('):]
s=s.replace('U step=arm==1?1021:arm==2?509:arm==3?509:arm==4?263:arm==5?1021:2039;', '''U step=arm==1?2039:arm==2?1021:arm==3?521:arm==4?263:arm==5?1531:4093;''')
s=s[:s.index('            auto h=token(p+i);')]+'''            auto bits=key(p+i);
            auto h=bits*0x9e3779b185ebca87ULL;
            U record=slots[h>>47];
            if(!record || ((record^U(h))>>24))continue;
            U lane=((record>>19)&31)-1;
            if(lane>=used)continue;
            U stripe=(record>>5)&16383;
            constexpr U jump=509*40503u>>16;
            U j=offset[lane]+stripe*509+stripe*((lane+1)*jump%509)%509+(record&31);
            if(j+64>bytes.size())continue;
'''+s[s.index('            if(key(p+i)!=key(q+j)'):]
s=s.replace('if(b.length<(arm==1?65536:16384))','if(b.length<65536)')
p.write_text(s)
patch('window.hpp','if(scanGroup(range,Full4))scout.scan<509,true,true,true,true,16,4096>(range,[](U){});','''if(scanGroup(range,Full4)){
                        scout.scan<509,true,true,true,true,16,4096>(range,[](U){});
                        batches[i].prefix.keep(slices[i],range,scout,width.arm);
                    }''')
patch('window.hpp','    Window a,b;', '    Prefix retained;\n    Window a,b;')
patch('window.hpp','            for(auto& j:b.jobs){\n                auto& ptr=', '''            auto& prefix=i?now->batches[i-1].prefix:retained;
            for(auto& j:b.jobs){
                if(prefix.slots && b.prefix.slots)j.prefix=&prefix;
                auto& ptr=''')
patch('window.hpp','        if(!future.valid())break;', '''        if(!future.valid())break;
        retained=std::move(now->batches[now->count-1].prefix);''')
(dst/'carry.cpp').write_text(main)
