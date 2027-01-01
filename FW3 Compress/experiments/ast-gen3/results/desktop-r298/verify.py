from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'candidate.py').read_text())
old=lab.parent/'desktop-r278'
s=(dst/'candidate.cpp').read_text()
extra='\n'.join(p.read_text() for p in [lab/'more.inc',old/'generated.inc',old/'decode.inc'])
s=s.replace('    if(dir==L"inf"',extra+'\n    if(dir==L"inf"')
(dst/'verify.cpp').write_text('''#include <unordered_set>
#include <wincodec.h>
#include <wrl/client.h>
#pragma comment(lib,"windowscodecs.lib")
#pragma comment(lib,"ole32.lib")
'''+s)
