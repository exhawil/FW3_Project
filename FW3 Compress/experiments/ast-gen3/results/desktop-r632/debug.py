from pathlib import Path
exec(Path(__file__).with_name('guard.py').read_text())
s=(dst/'guard.cpp').read_text()
pos=s.index('int wmain(')
s=s[:pos]+'''static unsigned progress;
#define need(expr) do {if(!(expr))throw std::runtime_error(std::to_string(__LINE__));}while(0)
'''+s[pos:]
s=s.replace('size_t n=input.size();','size_t n=input.size();progress=cases;')
s=s.replace('auto x=prior.pack(src.data,baseline.data);','auto x=old.active.pack(prior.ctx,src.data.data(),n,baseline.data.data(),room);need(x>10 && x<=room);')
s=s.replace('auto y=enc.pack(src.data,out.data);','auto y=packer.active.pack(enc.ctx,src.data.data(),n,out.data.data(),room);need(y>10 && y<=room);')
s=s.replace('codec.unpack(wire,raw.data);','need(codec.api.unpack(codec.ctx,wire.data(),wire.size(),raw.data.data(),n)==n);')
s=s.replace('fprintf(stderr,"%s\\n",e.what())','fprintf(stderr,"case %u line %s\\n",progress,e.what())')
(dst/'debug.cpp').write_text(s)
