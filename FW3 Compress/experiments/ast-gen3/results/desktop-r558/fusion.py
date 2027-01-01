from pathlib import Path
exec(Path(__file__).with_name('driver.py').read_text())
main=main.replace('need(arm<=9);api.variant=arm;', '''need(arm<=6);
        auto filter=(void(*)(unsigned))GetProcAddress(api.active.mod,"TriMode");
        need(filter);filter(arm);''')
(dst/'fusion.cpp').write_text(main)
