from pathlib import Path
exec(Path(__file__).with_name('driver.py').read_text())
prefix=(lab.parent/'desktop-r278/safety.cpp').read_text().split('int wmain')[0]
(dst/'check.cpp').write_text(prefix+'using Byte=B;using Output=Out;using Bytes=std::vector<B>;\n'+(lab/'vector.inc').read_text()+'\n'+(lab/'check.inc').read_text())
