    if(dir==L"rotated" || dir==L"inverted"){
        b=input(L"../AST948Bench1231/Baseline/02-medium");
        if(dir==L"rotated")std::rotate(b.begin(),b.begin()+(37<<20),b.end());
        else{
            const size_t blocks=b.size()>>20;
            for(size_t j=0;j<blocks/2;++j)
                std::swap_ranges(b.begin()+(j<<20),b.begin()+((j+1)<<20),b.begin()+((blocks-1-j)<<20));
        }
        return b;
    }
    if(dir==L"history" || dir==L"split"){
        auto seed=input(L"managed");
        need(seed.size()>=3*groupBytes);
        b.resize(groupBytes*(dir==L"history"?5:3));
        for(size_t g=0;g<b.size()/groupBytes;++g){
            auto p=b.data()+groupBytes*g;
            auto start=(g*groupBytes)%(seed.size()-groupBytes+1);
            if(dir==L"split")start=g*groupBytes;
            std::memcpy(p,seed.data()+start,groupBytes);
            if(g && dir==L"history"){
                for(U i=0;i<20;i+=2)std::memcpy(p+i*frame+31337*g,p-groupBytes+i*frame+197371,frame/2);
            }
            for(U i=1;i<20;i+=2)std::memcpy(p+i*frame+419937,p+(i-1)*frame+277317,frame/3);
        }
        return b;
    }
