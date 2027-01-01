// Decode four independent ranges. Budget a batch using the worst-case
// input (11 bits/symbol) and output (2 bytes/symbol) of every lane.
// The scalar tails touch only the exact bytes they produce.
static_assert(grouping<=16);
U pos[4],ends[4];
for(U a=0;a<4;++a){pos[a]=a*n/4;ends[a]=(a+1)*n/4;}
for(;;){
    constexpr U tokens=rounds*grouping;
    U guard=0;
    for(U a=0;a<4;++a){
        guard|=lane[a].bits-width*tokens;
        guard|=ends[a]-pos[a]-2*tokens;
    }
    if(guard>>31)break;
    for(U h=0;h<grouping;++h){
        W w[4];U used[4]{};
        for(U a=0;a<4;++a)w[a]=lane[a].load();
        for(U k=0;k<rounds;++k){
            for(U a=0;a<4;++a){
                U item=table[w[a]>>(64-width)],b=length(item);
                w[a]<<=b;used[a]+=b;
                auto val=data(item);std::memcpy(out+pos[a],&val,2);
                pos[a]+=advance(item);
            }
        }
        for(U a=0;a<4;++a)lane[a].bits-=used[a];
    }
    j+=4*tokens;
}
for(U a=0;a<4;++a){
    auto& r=lane[a];
    while(pos[a]<ends[a]){
        if(!r.bits)return fail;
        U item=table[r.load()>>(64-width)];
        if(r.bits<length(item) || advance(item)>ends[a]-pos[a])return fail;
        r.bits-=length(item);++j;
        out[pos[a]++]=B(data(item));
        if(advance(item)==2)out[pos[a]++]=B(data(item)>>8);
    }
}
if(j!=t)return fail;
o=n;
