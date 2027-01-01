from pathlib import Path
import sys,subprocess
lab=Path(__file__).resolve().parent
app=lab.parents[3]
gen=app/'AST/Gen3'
out=Path(sys.argv[1])
subprocess.run([sys.executable,str(lab/'make.py'),str(out)],check=True)
for f in ['archive.hpp','stream_api.hpp','stream.cpp']:
    (out/f).write_text((gen/f).read_text())
for f in ['ast_commands.h','main.cpp']:
    (out/f).write_text((app/'src'/f).read_text())
(out/'stream').mkdir(exist_ok=True)
for f in (gen/'stream').glob('*.hpp'):
    (out/'stream'/f.name).write_text(f.read_text().replace('../experiments/ast-research/',(gen/'experiments/ast-research').as_posix()+'/'))
def change(f,a,b):
    path=out/f
    src=path.read_text()
    assert src.count(a)==1,(f,a)
    path.write_text(src.replace(a,b))
change('stream/stream.hpp','inline Counts unpack(auto& src,auto& dst,auto& pool){','inline Counts unpack(auto& src,auto& dst,auto& pool,const uint64_t* previous=nullptr){')
change('stream/stream.hpp','    need(left==dst.expected);','    need(left==dst.expected);if(previous)tag=*previous;')
change('stream.cpp','U encode(ast::io::File& file', (lab/'tail.inc').read_text()+'\nU encode(ast::io::File& file')
change('stream_api.hpp','U encode(', 'bool tailPreview(ast::io::File&,U,U,U,Buffer);\nU encode(')
change('archive.hpp','    bool freshLocalNtfs=false;', '''    bool freshLocalNtfs=false;
    std::function<void(size_t,std::span<const unsigned char>)> fill;''')
change('main.cpp','Handle* reserved=nullptr) {','Handle* reserved=nullptr,bool filled=false) {')
change('main.cpp','''    if(!bytes.empty() && !write_output(file.h,bytes.data(),static_cast<DWORD>(bytes.size()),&dest))
        fail("Cannot write output file");
    restore_modified(file.h,entry.modified);''','''    if(!filled){
        if(!bytes.empty() && !write_output(file.h,bytes.data(),static_cast<DWORD>(bytes.size()),&dest))
            fail("Cannot write output file");
        restore_modified(file.h,entry.modified);
    }''')
change('ast_commands.h','    unique_ptr<Handle> reserved;', '    unique_ptr<Handle> reserved;\n    bool filled=false;')
change('ast_commands.h','    extraction.finish=', '''    extraction.fill=[&](size_t i,span<const unsigned char> bytes){
        auto& t=targets.at(i);
        if(!t.reserved)return;
        if(cancelled())fail("Cancelled");
        if(bytes.size()!=t.size)fail("Invalid preview size");
        if(!bytes.empty() && !write_output(t.reserved->h,bytes.data(),DWORD(bytes.size()),&t.path))
            fail("Cannot write reserved output");
        restore_modified(t.reserved->h,t.modified);
        t.filled=true;
    };
    extraction.finish=''')
change('ast_commands.h','        file->h=create_reserved_output(plan.output(output,i));','        t.path=plan.output(output,i);\n        file->h=create_reserved_output(t.path);')
change('ast_commands.h','direct,t.reserved.get()))return;', 'direct,t.reserved.get(),t.reserved && t.filled))return;')
change('archive.cpp','    std::future<void> opening;', '''    constexpr U group=80u<<20;
    U last=h.raw?((h.raw-1)/group)*group:0;
    size_t tail=size_t(h.raw-last);
    std::vector<U> offsets;
    std::unique_ptr<Byte[]> peek;
    if(arm>=163 && ahead.size()>=64 && start>=last && last && tail<=(48u<<20) &&
       h.raw<=32*group && extraction->fill){
        U pos=0;
        for(size_t i=0,j=0;i<rows.size() && j<ahead.size();++i){
            if(rows[i].directory)continue;
            if(i==ahead[j]){offsets.push_back(pos-last);++j;}
            pos+=rows[i].size;
        }
        require(offsets.size()==ahead.size());
        peek.reset(new(std::nothrow) Byte[tail]);
    }
    std::future<void> opening;''')
change('archive.cpp','            io::dispatch(ahead.size()', '''            if(peek && !tailPreview(in,sizeof(h),h.offset,h.raw,{peek.get(),tail}))peek.reset();
            io::dispatch(ahead.size()''')
change('archive.cpp','                        opened.fetch_add', '''                        if(peek){
                            auto len=rows[ahead[slot]].size;
                            require(offsets[slot]<=tail && len<=tail-offsets[slot]);
                            extraction->fill(ahead[slot],{peek.get()+offsets[slot],size_t(len)});
                        }
                        opened.fetch_add''')
change('archive.cpp','            opening.get();joined=us();','''            opening.get();joined=us();
            if(peek){
                require(sent-data.size()==last && data.size()==tail);
                require(!std::memcmp(peek.get(),data.data(),tail));
                peek.reset();
            }''')
change('archive.cpp','arm==161?8u:16u','arm==161?8u:arm==163?4u:arm==164?8u:16u')
