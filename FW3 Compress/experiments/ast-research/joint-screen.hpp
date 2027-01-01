#pragma once
// Section-only experiment. Match states and distance states stay on
// the same lane even when the current gap implies its distance.
namespace joint::screen {
using T=State<8,4>;
using Code=folded::Code<3>;
constexpr U G=Shape::gap.size,M=Shape::zero.size;
static_assert(G==33 && M==42);
static T gap,match[4],off[4];
static B data[maxWire+8],headerBits[2048];
static U rankAt[maxCmd],symbol[maxCmd];
struct Policy{
    U limit,kind;
    U tables()const{return kind==2?4:kind==3||kind==5?3:2;}
    U groupFor(U l,bool implied)const{
        switch(kind){
        case 1:return l==1||l==2;
        case 2:return std::min(l,3u);
        case 3:return l?1+(l>2):0;
        case 4:return implied;
        case 5:return implied?2:l!=0;
        case 6:return l!=0;
        default:return l!=0;
        }
    }
};
constexpr Policy policies[]={{0,0},{0,1},{0,2},{0,3},
    {3,4},{5,4},{12,4},{20,4},{3,5},{5,5},{12,5},{20,5},
    {3,6},{5,6},{12,6},{20,6}};
template<U K>static bool gapModel(Stack* out,Source* in){
    static_assert(K<=53);
    if(out){gap.setup<K>(*out);return true;}
    return gap.load<K>(*in);
}
static bool setup(U limit,Stack* out,Source* in){
    switch(limit){
    case 0:return gapModel<G>(out,in);
    case 3:return gapModel<G+3>(out,in);
    case 5:return gapModel<G+5>(out,in);
    case 12:return gapModel<G+12>(out,in);
    case 20:return gapModel<G+20>(out,in);
    default:return false;
    }
}
static U encode(Policy cfg,U n){
    data[0]=B(n);data[1]=B(n>>8);
    if(!n)return 2;
    std::fill_n(gap.count,G+cfg.limit,0);
    for(U i=0;i<cfg.tables();++i)std::fill_n(match[i].count,M,0);
    for(auto& t:off)std::fill_n(t.count,27,0);
    for(U j=0;j<n;++j){
        auto [r,l,m,d,bits]=tmp[j];
        bool implied=l<cfg.limit && r==1u+(l==0);
        U a=l+G*implied;
        symbol[j]=a;rankAt[j]=r;
        ++gap.count[a];++match[cfg.groupFor(l,implied)].count[m];
        if(!implied)++off[std::min(3u,U(l))].count[d];
    }
    Stack headers{headerBits},bits{data+8};
    check(setup(cfg.limit,&headers,nullptr));
    for(U i=0;i<cfg.tables();++i)match[i].setup<M>(headers);
    for(auto& t:off)t.setup<27>(headers);
    struct Lane{U a=256,b=256,c=256,delay=0,len=0;};
    Lane lane[2];
    for(U j=n;j-->0;){
        auto [r,l,m,d,width]=tmp[j];
        auto& s=lane[j&1];U a=s.a,b=s.b,c=s.c;
        bool implied=symbol[j]>=G;
        U u=gap.push(s.a,symbol[j]);
        U v=match[cfg.groupFor(l,implied)].push(s.b,m);
        U w=implied?0:off[std::min(3u,U(l))].push(s.c,d);
        U L=Shape::gap.bits[l],P=Shape::zero.bits[m];
        auto x=work[j];
        check(L+P+width<=54 && (!implied || !width));
        bits.push(_bzhi_u32(x.literal,L)|(W(_bzhi_u32(x.match-3,P))<<L)|
                  (W(_bzhi_u32(r,width))<<(L+P)),L+P+width);
        bits.push(s.delay|(_bzhi_u32(b,v)<<s.len)|(_bzhi_u32(c,w)<<(s.len+v)),s.len+v+w);
        s.delay=_bzhi_u32(a,u);s.len=u;
    }
    for(U j=2;j-->0;){
        auto s=lane[j];data[2+3*j]=B(s.a);data[3+3*j]=B(s.b);data[4+3*j]=B(s.c);
        bits.push(s.delay,s.len);
    }
    for(U j=0;j<headers.bytes;++j)bits.push(headerBits[j],8);
    bits.push(headers.value,headers.used);
    return 8+bits.finish();
}
static void verify(Policy cfg,U n,U bytes){
    check(n==data[0]+256u*data[1]);
    if(!n){check(bytes==2);return;}
    check(bytes>8 && bytes<=maxWire && data[bytes-1]);
    Source src{data+8,U(8*(bytes-9)+std::bit_width(data[bytes-1])-1)};
    for(U i=4;i-->0;)check(off[i].load<27>(src));
    for(U i=cfg.tables();i-->0;)check(match[i].load<M>(src));
    check(setup(cfg.limit,nullptr,&src));
    struct Lane{U a,b,c,l;};
    Lane lane[2]{};
    auto advance=[&](T& t,U& state){
        auto x=t.dec.slot[state];state=x.base+src.pop(x.bits);
        check(state<256);return U(x.symbol);
    };
    for(U i=0;i<2;++i){
        auto& s=lane[i];s={data[2+3*i],data[3+3*i],data[4+3*i],0};
        if(i<n)s.l=advance(gap,s.a);
    }
    for(U j=0;j<n;++j){
        auto& s=lane[j&1];
        bool implied=s.l>=G;U l=s.l-G*implied;
        U d=implied?U(l==0):advance(off[std::min(3u,l)],s.c);
        U m=advance(match[cfg.groupFor(l,implied)],s.b);
        if(j+2<n)s.l=advance(gap,s.a);
        U r=Code::base(d)+src.pop(Code::bits(d));
        U len=Shape::zero.base[m]+src.pop(Shape::zero.bits[m]);
        U g=Shape::gap.base[l]+src.pop(Shape::gap.bits[l]);
        check(r==rankAt[j] && g==work[j].literal && len==work[j].match);
    }
    check(!src.bits);
    for(auto s:lane)check(!(s.a|s.b|s.c));
}
static void run(U n,Input wire){
    for(U i=0;i<std::size(policies);++i){
        U bytes=encode(policies[i],n);
        if(!i)check(wire.size()==bytes && !memcmp(wire.data(),data,bytes));
        verify(policies[i],n,bytes);
        printf("%u,%u,%u,%u,%u,%u,%u\n",group,frame,part,i,n,U(wire.size()),bytes);
    }
    ++part;
}
}
