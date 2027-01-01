#pragma once
// Shared by single-thread diagnostics and the worker-local queue adapter.
// Two 16-bit lookup keys per dword. Keep the even bytes in registers.
static void applyPairs(Byte* out,const Byte* p,size_t n,const Byte* table){
    if(wide){
        const auto low=_mm256_set1_epi32(65535);
        const auto even=_mm256_set1_epi32(0x00ff00ff);
        for(;n>=32;n-=32,p+=32,out+=32){
            auto v=_mm256_loadu_si256((const __m256i*)p);
            auto a=_mm256_i32gather_epi32((const int*)table,_mm256_and_si256(v,low),1);
            auto b=_mm256_i32gather_epi32((const int*)table,_mm256_srli_epi32(v,16),1);
            auto odd=_mm256_or_si256(_mm256_and_si256(_mm256_slli_epi32(a,8),_mm256_set1_epi32(0xff00)),_mm256_slli_epi32(b,24));
            _mm256_storeu_si256((__m256i*)out,_mm256_or_si256(_mm256_and_si256(v,even),odd));
        }
    }
    pairs<true>(out,p,n,table);
}
static Byte bestSymbol(const Count& row){
    if(!wide)return Byte(std::max_element(row.begin(),row.end())-row.begin());
    // Encode tiebreak in the low byte. At most 65,536 observations per row.
    auto p=(const __m256i*)row.data();
    auto a=_mm256_setzero_si256(),b=a;
    for(unsigned j=0;j<32;j+=2){
        a=_mm256_max_epu32(a,_mm256_loadu_si256(p+j));
        b=_mm256_max_epu32(b,_mm256_loadu_si256(p+j+1));
    }
    a=_mm256_max_epu32(a,b);
    auto v=_mm_max_epu32(_mm256_castsi256_si128(a),_mm256_extracti128_si256(a,1));
    v=_mm_max_epu32(v,_mm_srli_si128(v,8));
    v=_mm_max_epu32(v,_mm_srli_si128(v,4));
    return Byte(~_mm_cvtsi128_si32(v));
}
static void identity(Byte* table){
    for(unsigned i=0;i<256;++i)std::memset(table+i*256,i,256);
}
static void exchange(Byte* table,unsigned c,Byte x,Byte y){
    auto& a=table[256*x+c];auto& b=table[256*y+c];
    check(x!=y && a==x && b==y);
    a=y;b=x;
}
static size_t parse(const Byte* h,size_t n){
    check(n>=1);
    if(!*h){layers=0;return 1;}
    check(*h<=4);
    layers=1+((*h-1)&1);steps=*h>2?8:4;
    size_t at=1;
    for(unsigned i=0;i<layers;++i){
        auto table=i?backMap:mapB;
        identity(table);
        for(unsigned j=0;j<steps;++j){
            check(n-at>=3);
            Byte target=h[at];
            unsigned count=get16(h+at+1);at+=3;
            check(count<=256 && n-at>=2*count);
            for(unsigned z=0;z<count;++z,at+=2)exchange(table,h[at],h[at+1],target);
        }
    }
    return at;
}
// By default use all pairs. A nonzero minimum is the denominator of
// the required gain in bits per literal.
static bool learn(const Byte* p,size_t n,Byte* table,unsigned minimum=0,bool validate=false){
    const size_t train=validate?(n*3/4)&~size_t(1):n;
    Count init{};
    if(wide)for(unsigned j=0;j<256;++j)init[j]=255-j;
    std::fill_n(histogram,256,init);global={};
    const unsigned bits=wide?8:0;
    for(size_t i=0;i+1<train;i+=2){
        histogram[p[i]][p[i+1]]+=1u<<bits;
        ++global[p[i]];++global[p[i+1]];
    }
    const auto targets=sorted(global,steps);
    identity(table);
    auto start=header;
    double benefit=0;
    for(unsigned j=0;j<steps;++j){
        Byte y=targets[j];
        size_t at=header;header+=3;model[at]=y;
        for(unsigned c=0;c<256;++c){
            auto& row=histogram[c];
            if(table[y*256+c]!=y)continue;
            Byte x=bestSymbol(row);
            auto nx=row[x]>>bits,ny=row[y]>>bits;
            if(nx<5)continue;
            if(nx>ny+3 && global[y]>global[x]){
                auto gain=(nx-ny)*std::log2((1.+global[y])/(1.+global[x]));
                if(gain>=8.){
                    model[header++]=Byte(c);model[header++]=x;
                    exchange(table,c,x,y);
                    benefit+=gain;row[y]=0;
                }
            }
            row[x]=0;
        }
        put16(model+at+1,Word((header-at-3)/2));
    }
    if(benefit<(header-start) || header==start+steps*3 || (minimum && benefit*minimum<train)){
        header=start;return false;
    }
    if(validate){
        // Score only pairs that were not used to build the map. Keep the
        // earlier distribution fixed, so a reversal on the tail can veto it.
        std::array<double,256> weight;
        for(unsigned j=0;j<256;++j)weight[j]=std::log2(1.+global[j]);
        double net=0;
        for(size_t i=train;i+1<n;i+=2){
            auto x=p[i+1],y=table[256u*x+p[i]];
            net+=weight[y]-weight[x];
        }
        if(net*minimum<n-train){header=start;return false;}
    }
    return true;
}
static void lift(void* store,const unsigned*,const unsigned*,const void*,size_t)noexcept try{
    auto& s=*static_cast<SeqStore_t*>(store);
    auto p=s.litStart;
    size_t n=s.lit-p;
    if(waiting){
        waiting=false;seen=unsigned(n);
        if(n<16384)return;
        steps=policy>2?8:4;
        const unsigned minimum=policy>=5?64u>>((policy-5)%3):0;
        const bool validate=policy>=8;
        if(!learn(p,n,mapA,minimum,validate))return;
        layers=1;
        applyPairs(p,p,n,mapA);
        if((policy>=5 || !(policy&1)) && learn(p+1,n-1,nextMap,minimum,validate)){
            layers=2;applyPairs(p+1,p+1,n-1,nextMap);
        }
        model[0]=Byte(layers+(steps==8?2:0));
        return;
    }
    if(layers)applyPairs(p,p,n,mapA);
    if(layers==2 && n)applyPairs(p+1,p+1,n-1,nextMap);
}catch(...){failed=true;}
static Byte* undo(const Byte* a,size_t n,const Byte* b,size_t k)noexcept{
    if(n>maxLit || k>maxLit-n)return nullptr;
    if(k){
        ++splitBlocks;std::memcpy(laneA,a,n);std::memcpy(laneA+n,b,k);
        a=laneA;n+=k;
    }
    if(layers==2 && n){
        laneB[0]=a[0];
        applyPairs(laneB+1,a+1,n-1,backMap);
        a=laneB;
    }
    applyPairs(laneB,a,n,mapB);std::memset(laneB+n,0,64);
    return laneB;
}
static void verifyLift(){
    // Nontrivial involutions for both layers and all 256 contexts.
    for(unsigned j=0;j<65536;++j){
        mapB[j]=Byte((j>>8)^j);backMap[j]=Byte((j>>8)^j^57u);
    }
    Byte p[258],original[258];
    for(unsigned i=0;i<258;++i)original[i]=Byte(i*73u+137u);
    layers=2;
    for(unsigned n=0;n<=257;++n){
        pairs<false>(p,original,n,mapB);
        if(n)pairs<false>(p+1,p+1,n-1,backMap);
        for(unsigned k=0;k<=n;++k)check(!std::memcmp(original,undo(p,k,p+k,n-k),n));
    }
    check(!undo(p,maxLit,p,1));
    const Byte dup[]={1,2,2,0,3,4,3,4},shortRow[]={1,2,2,0,1,2};
    auto invalid=[](const Byte* h,size_t n){
        try{parse(h,n);}catch(const std::exception&){return true;}return false;
    };
    check(invalid(dup,sizeof dup) && invalid(shortRow,sizeof shortRow) && invalid(dup,0));
}
