from pathlib import Path
exec(Path(__file__).with_name('planes.py').read_text())
patch(f,'inline bool eligible(View x){','inline bool eligible(View x,U level=0){')
patch(f,'return changes>=4 && changes<=768;', '''constexpr U limits[]={768,768,864,960,1056,1152,1248,1344,1440,1536};
    return changes>=4 && changes<=limits[level];''')
patch(f,'if(base.api.variant && base.api.predict && rgb::eligible(x)','if(base.api.variant && base.api.predict && rgb::eligible(x,base.api.variant)')
patch(f,'U mode=2+(base.api.variant-1)%3;', 'constexpr U mode=3;')
patch(f,'base.api.variant>3?32768:131072','32768')
(dst/'gate.cpp').write_text(main)
