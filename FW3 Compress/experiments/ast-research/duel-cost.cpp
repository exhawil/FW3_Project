// Exact bit accounting for two encodings of the same commands.
#include "cmd-pulse.hpp"
#include <cmath>
using namespace streamlab;
static Weave<2,false> writer;
static Pulse pulse;
static Entry tmp[maxCmd];
static B buf[maxWire];
struct Bill{
    U head=0,ans=0,extra=0;
    double entropy=0,model=0;
    void record(const State<8,4>& t,U n,const U* freq){
        U total=0;for(U i=0;i<n;++i)total+=freq[i];
        for(U i=0;i<n;++i){
            head+=2*std::bit_width(t.count[i]+1)-1;
            if(!freq[i])continue;
            check(t.count[i]);
            entropy+=freq[i]*std::log2(double(total)/freq[i]);
            model+=freq[i]*std::log2(256.0/t.count[i]);
        }
    }
    U sum()const{return head+ans+extra;}
};
struct Result{Bill gap,match,offset;U bytes=0,pad=0;};
template<U id>static Result audit(const Cmd* cmd,U n){
    using Shape=tier::Layout<id>;
    Result r;
    r.bytes=writer.write<0,516,3,0,id>(buf,tmp,cmd,n);
    check(r.bytes<=maxWire);
    History h;U made=0;
    auto got=pulse.read<3694724,3,id>(buf,r.bytes,[&](U j,U l,U m,U rank){
        check(j==made++ && j<n);
        U d=h.resolve(rank);
        check(l==cmd[j].literal && m==cmd[j].match && d==cmd[j].distance);
        if(rank>2)h.c=h.b;
        if(rank>1)h.b=h.a;
        h.a=d;
    });
    check(got==n && made==n);
    if(!n){check(r.bytes==2);return r;}
    U f[7][53]{};
    U z[2][3]={{256,256,256},{256,256,256}};
    for(U j=n;j-->0;){
        auto [raw,l,m,d,bits]=tmp[j];
        auto* lane=z[j&1];
        U g=std::min(3u,U(l)),p=l!=0;
        ++f[0][l];++f[p+1][m];++f[g+3][d];
        r.gap.ans+=writer.ll.push(lane[0],l);
        r.match.ans+=writer.ml[p].push(lane[1],m);
        r.offset.ans+=writer.off[g].push(lane[2],d);
        r.gap.extra+=Shape::gap.bits[l];
        r.match.extra+=(p?Shape::positive:Shape::zero).bits[m];
        r.offset.extra+=bits;
    }
    for(U j=0;j<6;++j)check(B(z[j/3][j%3])==buf[2+j]);
    r.gap.record(writer.ll,Shape::gap.size,f[0]);
    r.match.record(writer.ml[0],Shape::zero.size,f[1]);
    r.match.record(writer.ml[1],Shape::positive.size,f[2]);
    for(U j=0;j<4;++j)r.offset.record(writer.off[j],27,f[3+j]);
    r.pad=9-std::bit_width(buf[r.bytes-1]);
    check(64+r.gap.sum()+r.match.sum()+r.offset.sum()+r.pad==8*r.bytes);
    return r;
}
struct CommandGroup{
    Input wire;std::vector<Cmd> cmd;U start,end;
};
template<U layout>static auto inspect(Input data,size_t n){
    std::vector<CommandGroup> result;
    auto tag=take(data,10+(data[0]==243?(n+131071)/131072:0)).back();
    if(!(tag&1)){reader.open(data.last(128).data());data=data.first(data.size()-128);}
    size_t h=0,crc=0;
    auto state=beginBudget(data.data(),data.size(),&h,&crc);check(state && !crc);endBudget(state);
    take(data,h);U made=0;
    for(bool last=false;!last;){
        U code=U(peek(take(data,3),3)),kind=(code>>1)&3;
        check(kind<3);last=code&1;
        auto body=take(data,kind==1?1:code>>3);
        if(kind<2){made+=code>>3;continue;}
        size_t ll=0;
        if(!(tag&1) && body.size()>=3 && (wide::load24(body.data())&WIDE_MARK)==WIDE_MARK){
            auto len=reader.read<4>(literals,ll,body.data(),body.size());take(body,len);
        }else{
            U x=U(peek(body,1)),mode=x&3,fmt=(x>>2)&3;
            U head=mode<2?(fmt==1?2:fmt==3?3:1):(fmt<2?3:fmt+2);
            auto field=peek(take(body,head),head);
            ll=mode<2?field>>(head==1?3:4):(field>>4)&((W(1)<<(4*head-2))-1);
            take(body,mode==0?ll:mode==1?1:field>>(head*4+2));
        }
        auto& item=result.emplace_back(CommandGroup{body,{},made,0});
        History hist;U bytes=0,gaps=0;
        auto count=pulse.read<3694724,3,layout>(body.data(),U(body.size()),[&](U j,U l,U m,U rank){
            auto d=hist.resolve(rank);
            check(d && hist.rank(d)==rank && j==item.cmd.size());
            if(rank>2)hist.c=hist.b;
            if(rank>1)hist.b=hist.a;
            hist.a=d;
            gaps+=l;check(d<=made+gaps+bytes);
            item.cmd.push_back({l,m,d});bytes+=m;
        });
        check(count==item.cmd.size() && gaps<=ll && ll+bytes<=131072);
        made+=U(ll)+bytes;item.end=made;
    }
    check(data.empty() && made==n);
    return result;
}
int wmain(int argc,wchar_t** argv)try{
    check(argc>=5 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[1]),b(argv[2]),c(argv[3]);
    for(auto lib:{a.lib,b.lib,c.lib})for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(lib,name));check(f);f(4);
    }
    Context original(a),old(b),current(c);
    Bytes reference(capacity),wireA(capacity),wireB(capacity),out(block);
    puts("set,file,frame,part,raw,original,revised,count,old,trial,pad,gHead,gAns,gExtra,gIdeal,gModel,mHead,mAns,mExtra,mIdeal,mModel,oh,oa,oe");
    auto frame=[&](U group,U file,U j,char* p,size_t len){
        auto x=old.pack(p,len,wireA.data()),y=current.pack(p,len,wireB.data());
        old.restore(wireA.data(),x,p,out.data(),len);current.restore(wireB.data(),y,p,out.data(),len);
        U at=9+(B(wireA[0])==243?(len+131071)/131072:0);
        check(x>at && y>at);
        U code=B(wireA[at]);
        printf("%u,%u,%u,-1,%zu,%zu,%zu,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0\n",group,file,j,len,x,y);
        if(code!=232 && code!=233){check(x==y && !memcmp(wireA.data(),wireB.data(),x));return;}
        check(B(wireB[at])==code+2);
        auto list=inspect<0>({(const B*)wireA.data(),x},len);
        auto trial=inspect<10>({(const B*)wireB.data(),y},len);
        U part=0;
        size_t left=x,right=y;
        for(auto& item:list){
            auto it=std::find_if(trial.begin(),trial.end(),[&](const auto& t){return t.start==item.start && t.end==item.end;});
            if(it==trial.end() || it->cmd.size()!=item.cmd.size() ||
                (!item.cmd.empty() && memcmp(it->cmd.data(),item.cmd.data(),item.cmd.size()*sizeof(Cmd))))continue;
            U count=U(item.cmd.size());
            auto u=audit<0>(item.cmd.data(),count);
            check(u.bytes==item.wire.size() && !memcmp(buf,item.wire.data(),u.bytes));
            auto v=audit<10>(item.cmd.data(),count);
            check(v.bytes==it->wire.size() && !memcmp(buf,it->wire.data(),v.bytes));
            check(u.offset.sum()==v.offset.sum());
            left-=u.bytes;right-=v.bytes;
            printf("%u,%u,%u,%u,%zu,%zu,%zu,%u,%u,%u,%d",group,file,j,part++,len,x,y,count,u.bytes,v.bytes,int(v.pad)-int(u.pad));
            auto diff=[](Bill a,Bill b){
                printf(",%d,%d,%d,%.5f,%.5f",int(b.head)-int(a.head),int(b.ans)-int(a.ans),int(b.extra)-int(a.extra),b.entropy-a.entropy,b.model-a.model);
            };
            diff(u.gap,v.gap);diff(u.match,v.match);
            printf(",%u,%u,%u\n",u.offset.head,u.offset.ans,u.offset.extra);
        }
        if(left!=right || part!=list.size() || part!=trial.size()){
            fprintf(stderr,"set %u file %u frame %u paired %u/%zu/%zu remainder %lld\n",group,file,j,part,list.size(),trial.size(),int64_t(right)-int64_t(left));
            printf("%u,%u,%u,-2,%zu,%zu,%zu,0,%zu,%zu,0,0,0,0,0,0,0,0,0,0,0,0,0,0\n",group,file,j,len,x,y,left,right);
        }
    };
    if(argc==5)visitFrames(argv[4],[&](const char* name,U j,char* p,size_t len){
        if(name[1]<='2')frame(name[1]-'0',0,j,p,len);
    });
    else{
        Bytes input(block);
        for(int i=5;i<argc;++i){
            std::ifstream f(argv[i],std::ios::binary);check(bool(f));
            for(U j=0;;++j){
                f.read(input.data(),block);size_t n=size_t(f.gcount());
                if(!n){check(f.eof());break;}
                frame(_wtoi(argv[4]),i-5,j,input.data(),n);
            }
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
