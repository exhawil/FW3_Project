    if(dir==L"original" || dir==L"dickens" || dir==L"webster" || dir==L"xml" || dir==L"reymont"){
        add(L"../AST948Bench1231/silesia.tar");
        if(dir==L"original")return b;
        for(size_t i=0;i+512<=b.size();){
            auto hdr=b.data()+i;
            if(!hdr[0])break;
            size_t size=0;
            for(size_t t=124;t<136;t++){
                B c=hdr[t];if(c==' ' || c==0)continue;
                need(c>='0' && c<='7');size=size*8+c-'0';
            }
            i+=512;need(size<=b.size()-i);
            auto name=dir.string();
            if(name.size()<100 && !std::memcmp(hdr,name.c_str(),name.size()+1)){
                // A fixed expansion of every octet, preserving all original values.
                Bytes out(size*2);
                for(size_t t=0;t<size;t++)out[2*t]=b[i+t];
                return out;
            }
            i+=(size+511)&~size_t(511);
        }
        need(false);
    }
