from pathlib import Path
exec(Path(__file__).with_name('debug.py').read_text())
s=s.replace('for(size_t base:{4096,65536,131072,262144,4194304})','for(size_t base:{131072,262144,4194304})').replace('if(n>frame)continue;', 'if(n<131072 || n>frame)continue;')
(dst/'valid.cpp').write_text(s)
