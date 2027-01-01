from pathlib import Path
import subprocess,sys
root=Path(__file__).resolve().parent
out=Path(sys.argv[1])
subprocess.run([sys.executable,str(root.parent/'desktop-r132/trial.py'),str(root.parents[3]/'AST/Gen3'),str(out),'134'],check=True)
def edit(name,old,new,number=1):
 p=out/name
 text=p.read_text(encoding='utf8')
 assert text.count(old)==number,old
 p.write_text(text.replace(old,new),encoding='utf8')
a='stream/schedule.hpp'
b='stream/stream.hpp'
edit(a,'    Out wire()const{','''    // A decode job may borrow immutable encoded bytes. They are never
    // passed to pack, alignment or any in-place transform.
    View encoded;
    View wire()const{
        if(encoded.empty())return writableWire();
        need(packet.empty() && !skip && length==encoded.size());
        return encoded;
    }
    Out writableWire()const{
        need(encoded.empty());''')
edit(a,'auto x=j.wire();','auto x=j.writableWire();')
edit(a,'need(j.length>=header && j.length<=j.packet.size());','need(j.wire().size()>=header);',2)
edit(b,'        return j.wire();','        return j.writableWire();')
edit(b,'    Counts stats;Batch batch;Packets storage;','''    constexpr bool borrow=requires{src.borrow(size_t{});};
    constexpr bool directOut=requires{dst.reserveGroup(size_t{});};
    Counts stats;Batch batch;Packets storage;''')
edit(b,'        if(!buf){','''        if constexpr(directOut){
            auto range=dst.reserveGroup(n);
            need(range.size()==n);
            buf=range.data();
        }else if(!buf){''')
edit(b,'            spans[count]=storage.packet(count);','            if constexpr(!borrow)spans[count]=storage.packet(count);')
edit(b,'        if constexpr(requires{src.packets(packets,sizes);})src.packets(packets,sizes);','''        View borrowed;
        if constexpr(borrow){
            borrowed=src.borrow(bytes);
            need(borrowed.size()==bytes);
        }else if constexpr(requires{src.packets(packets,sizes);})src.packets(packets,sizes);''')
edit(b,'                auto packet=packets[batch.jobs.size()];','''                View packet;
                if constexpr(borrow){
                    need(code<=borrowed.size());
                    packet=borrowed.first(code);
                    borrowed=borrowed.subspan(code);
                }else{
                    packet=packets[batch.jobs.size()];
                    need(packet.size()==code);
                }''')
edit(b,'                batch.jobs.push_back({{},packet,{buf+pos,len},{},code});','''                auto& job=batch.jobs.emplace_back();
                job.restored={buf+pos,len};
                job.encoded=packet;
                job.length=code;''')
edit(b,'        if(left){\n            fence.begin();','''        if constexpr(directOut){
            // No background writer can hold this output. All dependent
            // jobs and aliases are finished before reserving the next range.
            continue;
        }else if(left){
            fence.begin();''')
