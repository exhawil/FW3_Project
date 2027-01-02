#pragma once
namespace g4 {
void verifyMotion() {
    std::mt19937_64 rng(1812853853);
    const auto x=noise(frameBits,rng()),y=noise(frameBits,rng());
    const auto raw=x.bytes();
    const std::array<Borrowed,1> refs{Borrowed(raw)};
    const std::array<u32,2> levels{0,1};
    auto &ref=refs.front();
    for(u32 k=0;k<std::size(clouds);++k) {
        Trail s;s.first=k%2?0:tracks-4;s.count=4;
        s.q[0]=frameBits-1024;s.q[1]=0;s.q[2]=7;s.q[3]=frameBits-1024;
        const auto b=foreignCode(y,ref,0,1,s,k);
        require(foreignCode<false>(y,ref,0,1,s,k)==b);
        Envelope e{Foreign,frameBits,y.crc(),b};
        require(undoForeign(e,1,refs,levels,nullptr)==y);
        require(undoForeign<false>(e,1,refs,levels,nullptr)==y);good+=3;
    }
    for(u32 id=0;id<std::size(guideRules);++id) {
        TiledPath p;
        p.zone=8u<<(id%8);
        p.begin=id&1?frameBits-4096:0;
        for(u32 j=0;j<4096/p.zone;++j)
            p.q.push_back(j%4==0?0:j%4==1?frameBits-p.zone:u32(rng()%(frameBits-p.zone+1)));
        auto b=guidedCode(y,x,p,id,0,1);
        Reader src{b};
        require(0==src.get(1+G4_WINDOW));
        u32 decoded=0;auto r=walkRead(src,decoded);
        require(decoded==id && r.zone==p.zone && r.begin==p.begin && r.q==p.q);
        require(undoGuided({Guided,frameBits,y.crc(),b},1,refs,levels,nullptr)==y);
        good+=2;
    }
    Trail t;t.first=0;t.count=tracks;
    TiledPath path;path.begin=0;path.zone=16;
    for(u32 j=0;j<tracks;++j) {
        t.q[j]=1024*j;
        for(u32 k=0;k<64;++k) path.q.push_back(t.q[j]+16*k);
    }
    const auto a=seal(x,x,Raw);
    const auto f=foreignCode(x,ref,0,1,t,0);
    const auto g=guidedCode(x,x,path,6,0,1);
    const auto s=seal(x,f,Foreign),u=seal(x,g,Guided);
    for(u32 shift:{1u,123u,frameBits/128,frameBits/64-1}) {
        const auto second=y.bytes();
        const std::array<Borrowed,2> source{Borrowed(raw),Borrowed(second)};
        Bytes temp;
        auto window=borrowWindow(source,0,shift,temp);
        auto w=Tape::read(window.v,0,frameBits);
        Tape check;
        check.append(x,shift*64,frameBits-shift*64);check.append(y,0,shift*64);
        require(w==check);++good;
        auto p=seal(y,y,Raw);
        const auto v=seal(w,foreignCode(w,window,0,1,t,0,shift),Spanning);
        const auto h=seal(w,guidedCode(w,w,path,6,0,1,shift),SpanningGuide);
        auto expected=raw;expected.insert(expected.end(),second.begin(),second.end());
        expected.insert(expected.end(),temp.begin(),temp.end());
        for(auto &packet:{v,h}) {
            auto archive=join({a,p,packet},3*blockBytes);
            require(restore(archive,1)==expected && restore(archive,4)==expected);good+=2;
            auto e=open(packet.data);
            e.body.w[0]&=~(lo(shiftBits)<<(1+G4_WINDOW));
            auto bad=seal(w,e.body,packet.mode);
            mustFail([&]{restore(join({a,p,bad},3*blockBytes),2);});
            mustFail([&]{restore(join({a,packet},2*blockBytes),2);});
            mustFail([&]{restore(join({a,s,packet},3*blockBytes),3);});
            archive[archiveHeader+a.data.size()+38]^=128;
            mustFail([&]{restore(archive,3);});
        }
    }
    constexpr u32 at=1+G4_WINDOW;
    for(auto &m:{s,u}) {
        const auto file=join({a,m},2*blockBytes);
        auto expected=raw;expected.insert(expected.end(),raw.begin(),raw.end());
        require(restore(file,1)==expected && restore(file,20)==expected);good+=2;
        const auto body=open(m.data).body;
        const bool guidedMode=m.mode==Guided;
        auto corrupt=[&](const Tape &b) {
            mustFail([&]{restore(join({a,seal(x,b,m.mode)},2*blockBytes),2);});
        };
        auto field=[&](u32 begin,u32 size,u32 value) {
            Tape b;
            b.append(body,0,begin);
            b.put(value,size);
            b.append(body,begin+size,body.n-begin-size);
            corrupt(b);
        };
        field(1,G4_WINDOW,1);
        field(1,G4_WINDOW,groupCap-1);
        field(at,9,tracks-1);
        field(at+18+(guidedMode?7:4),19,frameBits-1);
        if(!guidedMode) field(at+18,4,15);
        else if(body.at(at+44)&1) {
            field(at+45,22,0);
            field(at+45,22,(1<<22)-1);
        }
        for(u32 bits:{1u,at+1,at+15,at+34,at+44,body.n-1}) {
            Tape b;b.append(body,0,bits);corrupt(b);
        }
        auto b=body;b.put(0,1);corrupt(b);
        std::array<u32,2> badTier{1,1};
        auto e=open(m.data);
        auto test=[&](const std::array<u32,2> &tier,std::atomic<u32> *ready) {
            if(guidedMode) undoGuided(e,1,refs,tier,ready);
            else undoForeign(e,1,refs,tier,ready);
        };
        mustFail([&]{test(badTier,nullptr);});
        std::atomic<u32> failed(2);
        mustFail([&]{test(levels,&failed);});
        e.crc^=1;mustFail([&]{test(levels,nullptr);});
        e.n-=1;mustFail([&]{test(levels,nullptr);});
        std::vector<Packet> many(38,m);many[0]=a;
        auto invalid=join(many,many.size()*blockBytes);
        invalid[archiveHeader+17]^=1;
        for(u32 workers:{1u,3u,20u}) mustFail([&]{restore(invalid,workers);});
    }
}
}
