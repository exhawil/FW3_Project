//!DESC FW3 directional detail
//!HOOK MAIN
//!BIND HOOKED
//!WHEN OUTPUT.w MAIN.w / 1.05 > OUTPUT.h MAIN.h / 1.05 > *
float fw3Y(vec2 offset) {
    return dot(HOOKED_tex(HOOKED_pos+offset*HOOKED_pt).rgb,vec3(.2126,.7152,.0722));
}
vec4 hook(){
    vec4 base=HOOKED_tex(HOOKED_pos);
    float y=dot(base.rgb,vec3(.2126,.7152,.0722));
    vec2 a=vec2(fw3Y(vec2(-1,0)),fw3Y(vec2(0,-1)));
    vec2 b=vec2(fw3Y(vec2(1,0)),fw3Y(vec2(0,1)));
    vec2 hi=max(a,b),lo=min(a,b);
    vec2 span=max(hi,vec2(y))-min(lo,vec2(y));
    // Attenuate both weak fluctuations and very high contrast transitions.
    vec2 gain=smoothstep(vec2(.015),vec2(.075),span)*
              (1.0-smoothstep(vec2(.20),vec2(.52),span));
    vec2 detail=(y-.5*(a+b))*gain;
    float delta=clamp(.32*(detail.x+detail.y),-.032,.032);
    float floorY=min(y,min(lo.x,lo.y));
    float ceilY=max(y,max(hi.x,hi.y));
    delta=clamp(delta,floorY-y,ceilY-y);
    return vec4(clamp(base.rgb+delta,0.0,1.0),base.a);
}
