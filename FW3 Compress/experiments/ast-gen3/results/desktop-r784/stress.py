from pathlib import Path
exec(Path(__file__).with_name('paired.py').read_text())
at='    auto x=input(argv[1]);'
s=main.replace(at,r'''    auto synth=[](std::wstring name){
        Bytes v(192u<<20);
        unsigned state=535569;
        auto draw=[&](){state^=state<<13;state^=state>>17;state^=state<<5;return state;};
        need(name==L"dense" || name==L"period" || name==L"long" || name==L"small");
        size_t sizes[]={31,32,33,47,48,63,64,65,97,127,256,1024,2048,4095,16384,65536};
        for(size_t page=0;page<v.size();page+=131072){
            auto p=v.data()+page;
            unsigned gap=name==L"period"?sizes[draw()%16]:name==L"small"?1+draw()%31:name==L"long"?32+draw()%3000:32;
            for(unsigned j=0;j<131072;j++){
                unsigned r=draw();
                if(name==L"dense")p[j]=B(r%9+65);
                else p[j]=j<gap || (name!=L"period" && r%256==0)?B(r>>16):p[j-gap];
            }
        }
        return v;
    };
    auto x=synth(argv[1]);''')
assert 'auto x=synth(' in s
(dst/'stress.cpp').write_text(s)
