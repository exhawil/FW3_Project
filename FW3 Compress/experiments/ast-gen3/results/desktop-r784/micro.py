from pathlib import Path
exec(Path(__file__).with_name('verify.py').read_text())
p=dst/'verify.cpp'
s=p.read_text().replace('false,argc==2','false,true')
s=s.replace('    DuoBase enc(','''    auto single=(Api::Fn)GetProcAddress(reader.active.mod,"AstUnpack");
    need(single && single!=reader.active.unpack);
    unsigned dropped=0,equal=0;
    DuoBase enc(''')
s=s.replace('        ++cases;',r'''        z[2]^=0x10;
        for(size_t k:{size_t(10),y/3,2*y/3,y-1}){
            z[k]^=0x40;
            auto got=reader.active.unpack(dec.ctx,z.data(),y,raw.data.data(),n);
            if(got){
                need(got==n && !std::memcmp(raw.data.data(),input.data(),n));++equal;
            }else ++dropped;
            z[k]^=0x40;
        }
        std::fill(raw.data.begin(),raw.data.end(),0xcd);
        need(single(dec.ctx,z.data(),y,raw.data.data(),n)==n);
        need(!std::memcmp(raw.data.data(),input.data(),n));
        check(dec,z);
        ++cases;''')
s=s.replace('for(size_t base:{131072,262144,4194304})','for(size_t base:{4096,8192,16384,24576,32768,49152,65536,98304,131072})')
s=s.replace('if(n<131072 || n>frame)continue;', 'if(n<4096 || n>=131072)continue;')
s=s[:s.index('    auto libs=input')]+r'''    need(!changed && decoded==5*cases && rejected==5*cases && dropped+equal==cases*4);
    printf("cases,changed,decoded,rejected,dropped,equal\n%u,%u,%u,%u,%u,%u\n",cases,changed,decoded+cases,rejected,dropped,equal);
'''+s[s.index('    return 0;\n}catch'):]
assert '++dropped' in s and 'if(n<4096' in s
(dst/'micro.cpp').write_text(s)
