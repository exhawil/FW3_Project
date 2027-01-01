from pathlib import Path
import sys
p=Path(sys.argv[1])
s=(Path(__file__).parent/'../desktop-r82/paired.cpp').read_text()
s=s.replace('int wmain(int argc',r'''
struct Options125{RouteApi& a;RouteApi& b;int arm=0;};
struct Pair125{
    Options125& pick;
    RouteBase a,b;
    explicit Pair125(Options125& o):pick(o),a(o.a),b(o.b){}
    size_t pack(View x,Out y,Out writable={}){
        return (pick.arm?b:a).pack(x,y,writable);
    }
    void unpack(View x,Out y){need(false);}
};
int wmain(int argc''')
s=s.replace('Pool<RouteBase> p0(workers,a),p1(workers,b);','Options125 options{a,b};Pool<Pair125> pool(workers,options);')
s=s.replace('auto& pool=arm?p1:p0;', 'options.arm=arm; // Published at the scheduler barrier before any work.')
assert 'options.arm=' in s and 'Pool<Pair125>' in s
p.write_bytes(s.encode())
if len(sys.argv)>2 and sys.argv[2]=='cycles':
    s=s.replace('QueryThreadCycleTime(GetCurrentThread(),','QueryProcessCycleTime(GetCurrentProcess(),').replace('workers==1?ticks:0','ticks')
    assert 'QueryProcessCycleTime(' in s
    p.write_bytes(s.encode())
