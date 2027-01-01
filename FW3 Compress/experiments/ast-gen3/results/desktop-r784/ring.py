from pathlib import Path
exec(Path(__file__).with_name('batch.py').read_text())
s=p.read_text()
a=s.index('static unsigned selection;')
b=s.index('struct Carry{',a)
s=s[:a]+s[b:]
a=s.index('    if(selection>0')
b=s.index('}catch(...){return size_t(-1);}',a)
s=s[:a]+'''    static_assert(CMD_SPAN==691 && CMD_PULSE==104358020);
    return streamRead(w,dst,cap,prior,src,U(size),lit,len,32);
'''+s[b:]
s=s.replace('struct Open{Pulse model;Cmd cmds[maxCmd];};','struct Open{Pulse model;Cmd cmds[32];};')
a=s.index('#if defined(READER_MIX) || defined(READER_FIXED)')
b=s.index('struct Carry{',a)
p.write_text(s[:a]+s[b:])
