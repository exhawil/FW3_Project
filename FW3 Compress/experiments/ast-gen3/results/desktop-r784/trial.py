from pathlib import Path
exec(Path(__file__).with_name('drive.py').read_text())
main=main.replace('    Pool<RouteBase> team','''    auto change=(void(*)(unsigned))GetProcAddress(reader.active.mod,"AstTrial");
    need(change);
    Pool<RouteBase> team''').replace('        auto c=Clock::now();','        change(arm);\n        auto c=Clock::now();')
(dst/'trial.cpp').write_text(main)
