#pragma once
/* Private frame transform. The caller has already removed the three
   Zstd repeat codes. All distances are positive and at most 4 MiB. */
static inline unsigned astRotate(unsigned inverse,unsigned d,unsigned pred,unsigned base,unsigned width){
    unsigned start=pred-width/2;
    if(start<=base || start>(1u<<22)-width+1 || d<base || d>=start+width)return d;
    if(inverse)return d<base+width?start+(d-base):d-width;
    return d<start?d+width:base+(d-start);
}
/* Reserve a small continuous interval. Ordinary distances no longer
   depend on any prior value. The encoder only spends a shortcut on a
   match that would have required more bits. */
static inline unsigned astBandBase(unsigned mode){return (32u<<((mode-79)%6))-3;}
static inline unsigned astBandWidth(unsigned mode){return mode>=115?24:mode>=103?16:4u<<((mode-79)/6);}
static inline unsigned astBand(unsigned mode,unsigned inverse,unsigned d,unsigned a,unsigned b,unsigned c){
    unsigned base=astBandBase(mode),width=astBandWidth(mode);
    unsigned pred=mode>=109 && mode<115?c:mode>=103 && mode<109?a:b;
    unsigned k=d-base;
    if(inverse){
        if(k>=width)return d-(d>=base?width:0);
        unsigned q=mode>=115?(k<8?b:k<16?a:c)+(k&7)-4:pred+k-width/2;
        return q>=2*base+3 && q<=(1u<<22)?q:~0u;
    }
    if(d>=2*base+3){
        if(mode>=115){
            if(d-b+4<8)return base+(d-b+4);
            if(d-a+4<8)return base+8+(d-a+4);
            if(d-c+4<8)return base+16+(d-c+4);
        }else if(d-pred+width/2<width)return base+(d-pred+width/2);
    }
    return d+(d>=base?width:0);
}
static inline unsigned astDistance(unsigned mode,unsigned inverse,unsigned d,
                                   unsigned a,unsigned b,unsigned c){
    if(!mode)return d;
    if(mode>120){
        /* Negative control. Same reserved range, no promoted commands. */
        unsigned model=mode==121?97:116;
        unsigned low=astBandBase(model),width=astBandWidth(model);
        if(inverse)return d-low<width?~0u:d-(d>=low?width:0);
        return d+(d>=low?width:0);
    }
    if(mode>=79)return astBand(mode,inverse,d,a,b,c);
    unsigned v=(mode-1)%6;
    unsigned kind=(mode-1)/6;
    unsigned base=v==0?1:v==1?29:v==2?125:v==3?509:v==4?2045:8189;
    unsigned width=v==0?4:v==1?8:v==2?16:v==3?32:v==4?64:128;
    unsigned pred=kind==1?b:kind==2?c:a;
    if(mode>48){
        /* Promote several recent neighborhoods. Later rotations
           operate in the already transformed coordinates. Invert
           in reverse order, including when neighborhoods intersect. */
        unsigned w=mode<=72?width:16;
        unsigned h=mode<=72?base:(v==0?29:v==1?61:v==2?93:v==3?125:v==4?189:253);
        unsigned x=kind==8?a:c;
        unsigned y=kind==10?a:b;
        unsigned z=kind==10?b:a;
        if(inverse){
            if(kind>=10)d=astRotate(1,d,z,h,w);
            d=astRotate(1,d,y,h,w);
            return astRotate(1,d,x,h,w);
        }
        d=astRotate(0,d,x,h,w);
        d=astRotate(0,d,y,h,w);
        if(kind>=10)d=astRotate(0,d,z,h,w);
        return d;
    }
    if(kind==3)width=4;
    if(kind==4)width=256;
    if(kind==5)pred=a+a-b;
    if(kind==6){pred=a;width=2;}
    if(kind==7){pred=b;width=2;}
    if(kind>=6){
        /* Remove the center. Promote just the two neighbors. */
        if(pred<=base+2 || pred>=(1u<<22) || d<base || d>pred+1 || d==pred)return d;
        if(inverse)return d==base?pred-1:d==base+1?pred+1:d==pred+1?pred-2:d-2;
        return d==pred-1?base:d==pred+1?base+1:d==pred-2?pred+1:d+2;
    }
    /* Rotate two adjacent intervals. The inverse restores the entire
       permutation before updating the repeat history. */
    return astRotate(inverse,d,pred,base,width);
}
