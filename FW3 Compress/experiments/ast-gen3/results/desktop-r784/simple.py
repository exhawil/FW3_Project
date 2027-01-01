from pathlib import Path
import sys
exec(Path(__file__).with_name('prior.py').read_text())
root=Path(sys.argv[1]).resolve()
p=root/'range-rank.hpp'
s=p.read_text()
start=s.index('        auto out=dst;')
stop=s.index('    }\n    size_t finish',start)
p.write_text(s[:start]+'''        static_assert(mode==691);
        size_t pos=0,read=0;
        for(auto p=cmds;p!=cmds+count;++p){
            auto [l,m,r]=*p;
            U d=history.next(r);
            auto out=dst+pos;
            size_t at=pos+l,after=at+m;
            if(d-1>=prior+at)return runner::bad;
            if((after+width-1<=cap)&(read+l+gap<=len)&(d>=m)){
                std::memcpy(out,lit+read,gap);
                for(U j=gap;j<l;j+=gap)std::memcpy(out+j,lit+read+j,gap);
                auto q=out+l;
                for(U j=0;j<width;j+=stride)std::memmove(q+j,q+j-d,stride);
                for(U j=width;j<m;j+=stride)std::memcpy(q+j,q+j-d,stride);
            }else{
                if(read+l>len || after>cap)return runner::bad;
                if(l)std::memcpy(out,lit+read,l);
                runner::scatter(out+l,d,m);
            }
            pos=after;read+=l;
        }
        if(pos+len-read>cap)return runner::bad;
        if(read<len)std::memcpy(dst+pos,lit+read,len-read);
        return pos+len-read;
'''+s[stop:])
