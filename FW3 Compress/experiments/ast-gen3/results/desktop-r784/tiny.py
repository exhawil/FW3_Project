from pathlib import Path
exec(Path(__file__).with_name('modes.py').read_text())
add(r'''        constexpr U lead=variant==1||variant==3||variant==5||variant==7?16:32;
        constexpr U head=variant==7?16:width;
        constexpr U step=head==16?16:32;
        size_t pos=0,read=0;
        for(auto p=cmds;p!=cmds+count;++p){
            auto [l,m,r]=*p;
            U d=history.next(r);
            auto out=dst+pos;
            size_t at=pos+l,after=at+m;
            if(d-1>=prior+at)return runner::bad;
            if constexpr(variant==1 || variant==2 || variant==7){
                if((l<=lead)&(m<=head)&(d>=m)&(pos+lead+head<=cap)&(read+lead<=len)&(d>=std::min(m,step))){
                    std::memcpy(out,lit+read,lead);
                    for(U j=0;j<head;j+=step)std::memmove(out+l+j,out+l+j-d,step);
                    pos=after;read+=l;continue;
                }
            }
            bool ok;
            if constexpr(variant==5||variant==6){
                ok=((cap-after-(head-1))|(len-read-l-lead)|(size_t(d)-std::min(m,step)))>>63==0;
            }else if constexpr(variant==8){
                ok=(after+head-1<=cap)&(read+l+lead<=len)&(d>=m);
            }else ok=(after+head-1<=cap)&(read+l+lead<=len)&(d>=std::min(m,step));
            if(ok){
                std::memcpy(out,lit+read,lead);
                for(U j=lead;j<l;j+=lead)std::memcpy(out+j,lit+read+j,lead);
                auto q=out+l;
                for(U j=0;j<head;j+=step)std::memmove(q+j,q+j-d,step);
                for(U j=head;j<m;j+=step)std::memcpy(q+j,q+j-d,step);
            }else{
                if(read+l>len || after>cap)return runner::bad;
                if(l)std::memcpy(out,lit+read,l);
                runner::scatter(out+l,d,m);
            }
            pos=after;read+=l;
        }
        if(pos+len-read>cap)return runner::bad;
        if(read<len)std::memcpy(dst+pos,lit+read,len-read);
        return pos+len-read;''')
