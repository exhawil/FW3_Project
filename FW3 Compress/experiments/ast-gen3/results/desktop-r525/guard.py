from pathlib import Path
exec(Path(__file__).with_name('chosen.py').read_text())
s=(lab.parent/'desktop-r278/safety.cpp').read_text()
s=s.replace('    int raw=', '    int modes[5]{};\n    int raw=').replace('k<8;', 'k<15;')
s=s.replace('            U v=0;', '            U v=0;B channels[3]{};')
s=s.replace('                put(x.data()+4*i,a|', '''                if(k>=8 && k<=11){
                    a=0;
                    for(int j=0;j<3;j++){
                        int d=(k&1)?int(gen()%7)-3:int(gen()%4)-1;
                        channels[j]=B(channels[j]+d);
                        if(i%1021==0)channels[j]=B(gen());
                        a|=U(channels[j])<<(8*j);
                    }
                }
                if(k==12)a=(gen()%96==0)?gen()&0xffffff:(i?load(x.data()+4*i-4)&0xffffff:0);
                if(k==13)a=(i==n/4-1?0:gen()&0xffffff);
                if(k==14)a=(i%64==63?gen()&0xffffff:0);
                put(x.data()+4*i,a|''')
s=s.replace('if(k==7)x[n/2+3]^=1;', 'if(k==7 || k==10 || k==11)x[n/2+3]^=1;')
s=s.replace('DiffMap','Strata').replace('k!=5','k!=10 && k!=11')
s=s.replace('if(load(w.data()+size-5))++second;else ++raw;', '''U mode=w[size-2];need(mode>=1 && mode<=4);++modes[mode];
            if(load(w.data()+size-14))++second;else if(mode<=2)++raw;''')
s=s[:s.index('            negative([&]{put(w.data()+size-5')]+'''            negative([&]{w[size-2]=5;});
            negative([&]{put(w.data()+size-14,U(n));});
            negative([&]{put(w.data()+size-10,~U(0));});
            negative([&]{put(w.data()+size-6,~U(0));});
            negative([&]{w[size-22]^=1;});
            if(mode<=2 && !load(w.data()+size-14)){
                negative([&]{put(w.data()+header,~U(0));put(w.data()+header+12*(n/4096),U(0));});
            }
            if(mode>=3){
                auto at=header+n*3*(mode-1)/32;
                if(at+4<=size-22)negative([&]{put(w.data()+at,~U(0));});
                if(at+8<=size-22)negative([&]{put(w.data()+at+4,load(w.data()+at));});
            }
'''+s[s.index('            dec->decode(w,y);need'):]
a=s.index('    need(raw && second')
b=s.index('    return 0;',a)
s=s[:a]+r'''    puts("total,raw,second,fallback,rejected,lift,plain,two,three");
    std::printf("%d,%d,%d,%d,%d,%d,%d,%d,%d\n",total,raw,second,fallback,bad,modes[1],modes[2],modes[3],modes[4]);
    need(raw && second && fallback && modes[1] && modes[2] && modes[3] && modes[4]);
'''+s[b:]
(dst/'guard.cpp').write_text(s)
