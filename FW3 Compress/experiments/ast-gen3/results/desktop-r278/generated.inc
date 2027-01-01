    if(dir==L"random32" || dir==L"walk" || dir==L"sparse" ||
       dir==L"gray" || dir==L"sprite" || dir==L"audio" || dir==L"index"){
        U seed=12345817;
        auto rnd=[&](){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;};
        int k=dir==L"random32"?0:dir==L"walk"?1:dir==L"sparse"?2:dir==L"gray"?3:dir==L"sprite"?4:dir==L"audio"?5:6;
        b.resize(64u<<20);
        U last=0;
        for(size_t i=0;i<b.size()/4;++i){
            U a=rnd(),v=0;
            switch(k){
            case 0:v=a>>8;break;
            case 1:v=(last+(a&0x030303)-0x010101)&0xffffff;break;
            case 2:v=(i%5003==0)?a>>8:last;break;
            case 3:v=B(a)*0x10101;break;
            case 4:v=(((i>>5)^(i>>17))&15)*0x110011+(a&0x100);break;
            case 5:v=a&65535;break;
            default:v=U(i/3)+(a&7);break;
            }
            last=v;put(b.data()+4*i,v|(k==5 || k==6?0:0xff000000));
        }
        return b;
    }
