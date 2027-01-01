from pathlib import Path
exec(Path(__file__).with_name('compact.py').read_text())
exec((base/'profile.py').read_text().split("with_name('driver.py').read_text())")[1])
assert 'team.compactRank=arm!=0;' in main
(dst/'paired.cpp').write_text(main)
