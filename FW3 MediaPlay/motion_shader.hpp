#pragma once
// All inputs are GPU-resident. Flow vectors use signed S10.5 pixel units.
constexpr char motionShader[]=R"(
Texture2D<float4> A:register(t0), B:register(t1);
Texture2D<int2> F:register(t2), R:register(t3);
Texture2D<uint> costA:register(t5), costB:register(t6);
Buffer<float> cut:register(t4);
RWBuffer<float> metric:register(u0);
SamplerState lin:register(s0);
cbuffer Params:register(b0){float2 inv; float t; float priorStill; float2 sizeOF; float2 unused;}
// All displacement math is in flow-input pixels, independent of the colour resolution.
float2 flow(Texture2D<int2> v,float2 uv){
    return float2(v.Load(int3(clamp(uv*sizeOF*.5,0,sizeOF*.5-1),0)))/32;
}
groupshared float4 delta[256];
groupshared uint moving[256];
groupshared float2 candidate[256];
[numthreads(16,16,1)]
void detect(uint3 xy:SV_GroupThreadID,uint i:SV_GroupIndex){
    float4 sum=0;
    float2 best=0;
    float quality=1;
    [unroll] for(int k=0;k<4;k++){
        float2 uv=(float2(xy.xy)*2+float2(k&1,k>>1)+.5)/32;
        float3 a=A.SampleLevel(lin,uv,0).rgb,b=B.SampleLevel(lin,uv,0).rgb;
        float diff=dot(abs(a-b),float3(.25,.6,.15));
        sum.x+=diff;
        if(diff>.075){
            float2 f=flow(F,uv),r=flow(R,uv);
            float2 q=uv+f/sizeOF,p=uv+r/sizeOF;
            float2 err=float2(length(f+flow(R,q)),length(r+flow(F,p)));
            float2 photo=float2(length(a-B.SampleLevel(lin,q,0).rgb),length(b-A.SampleLevel(lin,p,0).rgb));
            // Only short, repeatable trajectories can represent the camera.
            float score=max(err.x/1.5,photo.x/.12);
            if(score<quality && length(f/sizeOF)<.03){
                best=f;quality=score;
            }
            sum.y+=1;
            sum.z+=any(max(err/3,photo/.20)>1);
            sum.w+=max(length(f/sizeOF),length(r/sizeOF))>.03;
        }
    }
    moving[i]=(sum.w>0?1:0)|(sum.z>0?2:0);
    candidate[i]=quality<1?best:float2(1e5,1e5);
    delta[i]=sum;
    GroupMemoryBarrierWithGroupSync();
    for(uint step=128;step!=0;step>>=1){
        if(i<step)delta[i]+=delta[i+step];
        GroupMemoryBarrierWithGroupSync();
    }
    float4 evidence=delta[0];
    // A held cel followed by a large displacement can give plausible but
    // contradictory vectors over the whole moving layer. Decide once for
    // all phases, never pixel-by-pixel inside that layer.
    bool jump=evidence.y>=24 && evidence.w>evidence.y*.45;
    bool unstable=evidence.z>evidence.y*(priorStill>0?.32:.75);
    bool jumpGuard=jump&&unstable;
    bool localFailure=evidence.z>=12 && evidence.z>evidence.y*.16;
    // A held drawing can change pose without translating. In this case
    // neither a large displacement nor a camera consensus is required.
    bool poseGuard=priorStill>0 && localFailure && evidence.z>evidence.y*.52;
    float2 pan=0;
    bool panGuard=false;
    bool voteNeeded=localFailure && evidence.x<=.19*1024;
    GroupMemoryBarrierWithGroupSync();
    if(voteNeeded){
        // Vote in flow space, so a few moving foreground blocks cannot drag
        // the background estimate across an occlusion.
        float2 center=candidate[i],total=0;
        float votes=0;
        [loop] for(uint j=0;j<256;j++){
            float2 v=candidate[j],d=v-center;
            if(dot(d,d)<1.5625){total+=v;votes++;}
        }
        bool valid=center.x<1e4;
        float weight=valid?votes*votes*votes:0;
        delta[i]=float4(total*weight,votes*weight,valid?1:0);
    }else delta[i]=0;
    GroupMemoryBarrierWithGroupSync();
    for(uint stride=128;stride;stride>>=1){
        if(i<stride)delta[i]+=delta[i+stride];
        GroupMemoryBarrierWithGroupSync();
    }
    if(voteNeeded){
        float4 vote=delta[0];
        panGuard=vote.w>=10 && vote.z>pow(vote.w*.6,4);
        if(panGuard)pan=vote.xy/vote.z/sizeOF;
    }
    bool protect=(jumpGuard||panGuard||poseGuard)&&evidence.x<=.19*1024;
    if(!i){
        metric[0]=protect?-1.0:evidence.x/1024;
        metric[257]=pan.x;metric[258]=pan.y;
        metric[259]=localFailure&&!protect&&evidence.x<=.19*1024?1:0;
    }
    if(protect){
        // Pad by one cell to include newly uncovered pixels at the silhouette.
        uint mask=0;
        [unroll] for(int y=-1;y<=1;y++)
            [unroll] for(int x=-1;x<=1;x++){
                int2 tile=clamp(int2(xy.xy)+int2(x,y),0,15);
                mask|=moving[tile.y*16+tile.x];
            }
        // Include failed small vectors alongside large ones in the same pair.
        metric[1+i]=(mask&(jumpGuard?3:2))?1:0;
    }
}
// Build a continuous displacement field once per difficult frame pair.
// A trajectory votes near its projected midpoint, not its source coordinate.
float3 deposit(float2 v,float2 back,float2 displacement){
    float2 miss=(v+back);
    float weight=exp2(-dot(displacement,displacement)*.65)/(1+dot(miss,miss)*.25);
    return float3(v*weight,weight);
}
[numthreads(8,8,1)]
void midpoint(uint3 id:SV_DispatchThreadID){
    if(metric[259]==0)return;
    float2 grid=float2(64,32);
    float2 uv=(float2(id.xy)+.5)/grid;
    float3 sum=0;
    [loop] for(int y=-3;y<=3;y++){
        [loop] for(int x=-3;x<=3;x++){
            float2 off=float2(x,y);
            float2 q=uv+off/grid;
            float2 a=flow(F,q),b=flow(R,q);
            sum+=deposit(a,flow(R,q+a/sizeOF),off+.5*a*grid/sizeOF);
            sum+=deposit(-b,-flow(F,q+b/sizeOF),off+.5*b*grid/sizeOF);
        }
    }
    float2 v=sum.xy/(sum.z+.025)/sizeOF;
    uint index=260+2*(id.y*64+id.x);
    metric[index]=v.x;metric[index+1]=v.y;
}
float2 readMid(int2 cell){
    int index=260+2*(cell.y*64+cell.x);
    return float2(cut[index],cut[index+1]);
}
float2 midFlow(float2 uv){
    float2 q=clamp(uv*float2(64,32)-.5,0,float2(63,31));
    int2 i=int2(q),j=min(i+1,int2(63,31));
    float2 f=frac(q);
    return lerp(lerp(readMid(i),readMid(int2(j.x,i.y)),f.x),
                lerp(readMid(int2(i.x,j.y)),readMid(j),f.x),f.y);
}
float guardWeight(float2 uv){
    float2 q=clamp(uv*16-.5,0,15);
    int2 a=int2(q),b=min(a+1,15);
    float2 f=smoothstep(.15,.85,frac(q));
    return lerp(lerp(cut[1+a.y*16+a.x],cut[1+a.y*16+b.x],f.x),
                lerp(cut[1+b.y*16+a.x],cut[1+b.y*16+b.x],f.x),f.y);
}
float4 vertex(uint i:SV_VertexID):SV_Position {
    // Clockwise after the viewport Y flip. ClearState restores D3D11 back-face culling.
    return float4(i==2?3:-1,i==1?3:-1,0,1);
}
float4 downsample(float4 p:SV_Position):SV_Target {
    return A.SampleLevel(lin,p.xy*inv,0);
}
float2 refine(Texture2D<int2> v,float2 uv){
    float2 q=clamp(uv*sizeOF*.5-.5,0,sizeOF*.5-1);
    int2 i=int2(q), j=min(i+1,int2(sizeOF*.5)-1);
    float2 f=frac(q);
    float2 a=v.Load(int3(i,0)), b=v.Load(int3(j.x,i.y,0));
    float2 c=v.Load(int3(i.x,j.y,0)), d=v.Load(int3(j,0));
    float2 center=lerp(lerp(a,b,step(.5,f.x)),lerp(c,d,step(.5,f.x)),step(.5,f.y));
    // Avoid spreading a foreground vector across a discontinuity.
    float4 dist=float4(dot(a-center,a-center),dot(b-center,b-center),
                       dot(c-center,c-center),dot(d-center,d-center));
    float4 weights=float4(1-f.x,f.x,1-f.x,f.x)*float4(1-f.y,1-f.y,f.y,f.y)/(1+dist/4096);
    return (weights.x*a+weights.y*b+weights.z*c+weights.w*d)/(32*dot(weights,float4(1,1,1,1)));
}
// Test a small footprint, since a single matching pixel can also be a moving texture.
float changeAt(float2 uv){
    float3 delta=abs(A.SampleLevel(lin,uv,0).rgb-B.SampleLevel(lin,uv,0).rgb);
    return max(delta.r,max(delta.g,delta.b));
}
float4 shade(float4 p:SV_Position):SV_Target {
    float2 uv=p.xy*inv;
    if(t<=0)return A.SampleLevel(lin,uv,0);
    if(t>=1)return B.SampleLevel(lin,uv,0);
#ifdef REMOTE_DESKTOP
    // Preserve stationary text and thin UI strokes even when the motion
    // grid cannot resolve them. A flat background is not an anchored edge.
    int3 at=int3(p.xy,0);
    float3 center=A.Load(at).rgb;
    [branch] if(all(center==B.Load(at).rgb)){
        float3 right=A.Load(at,int2(1,0)).rgb;
        float3 below=A.Load(at,int2(0,1)).rgb;
        float3 left=A.Load(at,int2(-1,0)).rgb;
        float3 above=A.Load(at,int2(0,-1)).rgb;
        float3 edge=max(max(abs(center-right),abs(center-below)),max(abs(center-left),abs(center-above)));
        [branch] if(any(edge>.04) && all(right==B.Load(at,int2(1,0)).rgb) &&
            all(below==B.Load(at,int2(0,1)).rgb) && all(left==B.Load(at,int2(-1,0)).rgb) &&
            all(above==B.Load(at,int2(0,-1)).rgb))return float4(center,1);
    }
#endif
    float protect=0;
    [branch] if(cut[0]<0)protect=guardWeight(uv);
    [branch] if(cut[0]>.19)return (t<.5)?A.Load(int3(p.xy,0)):B.Load(int3(p.xy,0));
    float3 fallback=0;
    [branch] if(protect>0){
        float2 pan=float2(cut[257],cut[258]);
        fallback=t<.5?A.SampleLevel(lin,uv-t*pan,0).rgb:B.SampleLevel(lin,uv+(1-t)*pan,0).rgb;
        if(protect>=1)return float4(fallback,1);
    }
    [branch] if(cut[259]>0){
        float2 v=midFlow(uv);
        // Trace the requested time back to the midpoint lattice.
        v=midFlow(uv+(.5-t)*v);
        float3 oldColor=A.SampleLevel(lin,uv-t*v,0).rgb;
        float3 newColor=B.SampleLevel(lin,uv+(1-t)*v,0).rgb;
        float contrast=smoothstep(.03,.17,length(oldColor-newColor));
        return float4(lerp(oldColor,newColor,lerp(t,smoothstep(.38,.52,t),.96*contrast)),1);
    }
    float2 a=flow(F,uv), b=flow(R,uv);
    float3 srcA=A.Load(int3(p.xy,0)).rgb, srcB=B.Load(int3(p.xy,0)).rgb;
    float3 stillColor=lerp(srcA,srcB,t);
    if(!any(a)&&!any(b))return float4(stillColor,1);
    float3 diff=abs(srcA-srcB);
    float change=max(diff.r,max(diff.g,diff.b));
    float lockWeight=0;
    if(change<.055&&(min(dot(a,a),dot(b,b))<.25||dot(a,b)>=0)){
        float2 dx=inv*float2(1.5,.5);
        float2 dy=inv*float2(-.5,1.5);
        float patch=max(max(changeAt(uv-dx),changeAt(uv+dx)),max(changeAt(uv-dy),changeAt(uv+dy)));
        lockWeight=1-smoothstep(.006,.032,max(change,patch*.3));
        if(lockWeight>=1)return float4(stillColor,1);
    }
    float2 initialA=a,initialB=b;
    a=refine(F,uv-t*a/sizeOF);
    b=refine(R,uv-(1-t)*b/sizeOF);
    // For consistent trajectories, use one displacement so the two warped
    // samples stay registered across different interpolation phases.
    float pair=1-smoothstep(.12,1.1,length(a+b));
    float2 mean=.5*(a-b);
    a=lerp(a,mean,pair);
    b=lerp(b,-mean,pair);
    float2 x=uv-t*a/sizeOF,y=uv-(1-t)*b/sizeOF;
    float3 c=A.SampleLevel(lin,x,0).rgb,d=B.SampleLevel(lin,y,0).rgb;
    // Test each trajectory at its opposite endpoint, not at the same screen pixel.
    float ea=length(a+flow(R,x+a/sizeOF));
    float eb=length(b+flow(F,y+b/sizeOF));
    float wa=(1-t)/(1+ea*ea), wb=t/(1+eb*eb);
    // Unbound cost SRVs read zero. Relative costs suppress the less reliable
    // trajectory without making a noisy but equally matched pair disappear.
    float ca=costA.Load(int3(clamp(x*sizeOF*.5,0,sizeOF*.5-1),0));
    float cb=costB.Load(int3(clamp(y*sizeOF*.5,0,sizeOF*.5-1),0));
    wa*=(8+min(ca,cb))/(8+ca);
    wb*=(8+min(ca,cb))/(8+cb);
    if(any(abs(x-.5)>.5))wa=0;
    if(any(abs(y-.5)>.5))wb=0;
    float3 result=(wa*c+wb*d)/max(wa+wb,1e-6);
    float conflict=smoothstep(.08,.38,length(c-d));
    float reject=1-smoothstep(.012,.16,wa+wb);
    // If both paths are valid but show different layers, prefer one over a double image.
    result=lerp(result,wb>wa?d:c,conflict*smoothstep(.05,.45,abs(wb-wa)));
    if(reject>0){
        float3 nearColor=lerp(srcA,srcB,smoothstep(.45,.55,t));
        result=lerp(result,nearColor,reject);
    }
    // For a foreground moving over a static layer, try the moving vector
    // from the visible side. Use it only when both projected colours agree.
    float2 speeds=float2(dot(initialA,initialA),dot(initialB,initialB));
    if(min(speeds.x,speeds.y)<.25&&max(speeds.x,speeds.y)>4&&change>.04){
        float2 v=speeds.x>speeds.y?initialA:-initialB;
        // Near an occlusion the first flow cell often straddles both layers.
        // Look a few cells into the visible moving side for a cleaner candidate.
        float2 offset=v*min(.65,6/length(v))/sizeOF;
        float2 inner=speeds.x>speeds.y?flow(F,uv+offset):-flow(R,uv-offset);
        float2 drift=inner-v;
        if(dot(drift,drift)<.25*dot(v,v))v=inner;
        float3 l=A.SampleLevel(lin,uv-t*v/sizeOF,0).rgb;
        float3 r=B.SampleLevel(lin,uv+(1-t)*v/sizeOF,0).rgb;
        float match=1-smoothstep(.02,.095,length(l-r));
        float2 edgeFlow=speeds.x>speeds.y?flow(F,uv-t*v/sizeOF):-flow(R,uv+(1-t)*v/sizeOF);
        float clear=1-smoothstep(.18,.7,dot(edgeFlow,v)/dot(v,v));
        float3 uncovered=speeds.x>speeds.y?srcB:srcA;
        result=lerp(result,uncovered,clear*smoothstep(.08,.22,length(l-r)));
        result=lerp(result,lerp(l,r,t),match);
    }
    // When both warped paths break at an occlusion, use endpoint round trips
    // to distinguish an exposed background from a moving foreground.
    if(reject>.1&&change>.025&&min(speeds.x,speeds.y)>.25){
        float fa=length(initialA+flow(R,uv+initialA/sizeOF));
        float fb=length(initialB+flow(F,uv+initialB/sizeOF));
        float side=smoothstep(.8,3,abs(fa-fb))*(1-smoothstep(.6,2,min(fa,fb)));
        result=lerp(result,fa<fb?srcB:srcA,side*reject);
    }
    result=lerp(result,stillColor,lockWeight);
    return float4(lerp(result,fallback,protect),1);
}
)";
