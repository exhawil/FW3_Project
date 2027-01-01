// A previous, fully published group is a read-only dictionary for the
// next group. Only its index is temporary. It is never sent to the decoder.
struct Prefix {
    View bytes;
    U arm=0;
    std::vector<uint64_t> slots;
    static uint64_t token(const B* p){
        return (key(p)^std::rotl(key(p+19),23)^std::rotl(key(p+56),39))*0x9e3779b185ebca87ULL;
    }
    void index(View prior,U mode){
        arm=mode;bytes=prior;
        auto step=mode==1?4093u:mode==2?2039u:mode==3?1021u:mode==4?509u:mode==5?1021u:2039u;
        slots.assign(131072,0);
        for(U i=0;i+96<=bytes.size();i+=step){
            auto j=i+Scout::landmark(bytes.data()+i);
            auto h=token(bytes.data()+j);
            slots[h>>47]=(h<<32)|(j+1);
        }
    }
    Links match(View x)const{
        Links b;
        if(x.size()<262144)return b;
        auto p=x.data(),q=bytes.data();
        U step=arm==1?1021:arm==2?509:arm==3?509:arm==4?263:arm==5?1021:2039;
        U end=0,spent=0;
        for(U k=0;k+96<=x.size() && spent<x.size();k+=step){
            if(k+31<end)continue;
            U i=k+Scout::landmark(p+k);
            auto h=token(p+i);
            auto record=slots[h>>47];
            if(!record || U(record>>32)!=U(h))continue;
            U j=U(record)-1;
            if(key(p+i)!=key(q+j) || key(p+i+56)!=key(q+j+56))continue;
            if(key(p+i)==key(p+i+1) && key(p+i)==key(p+i+56))continue;
            U m=U(std::min(x.size()-i,bytes.size()-j));
            U before=0,after=0;
            while(after+32<=m){
                auto a=words::fetch(p+i+after),c=words::fetch(q+j+after);
                U diff=~U(_mm256_movemask_epi8(_mm256_cmpeq_epi8(a,c)));
                after+=std::countr_zero(diff);
                if(diff)break;
            }
            if(after<64)continue;
            while(after<m && p[i+after]==q[j+after])++after;
            while(before+32<=std::min(i,j)){
                auto a=words::fetch(p+i-before-32),c=words::fetch(q+j-before-32);
                U diff=~U(_mm256_movemask_epi8(_mm256_cmpeq_epi8(a,c)));
                before+=std::countl_zero(diff);
                if(diff)break;
            }
            while(before<std::min(i,j) && p[i-before-1]==q[j-before-1])++before;
            end=i+after;spent+=before+after;
            U n=std::min<U>(before+after,U(x.size())-131072);
            if(n>=4096)b.offer<16>({1,j-before,i-before,n},U(x.size()));
        }
        if(b.length<(arm==1?65536:16384))return {};
        return b;
    }
};
