// Standalone research policy. Inspect only the common header and method byte.
// Keep the ordinary queue and let the OS choose logical processors.
#pragma once
namespace gap_workers {
struct Share {
    size_t raw=0, sparse=0;
    void add(const unsigned char* p,size_t size,size_t bytes){
        raw+=bytes;
        if(size>=13 && p[0]==151 && (p[9]==139 || p[9]==244))sparse+=bytes;
    }
    unsigned width(unsigned mode,unsigned workers,unsigned physical,size_t frames)const{
        if(!mode || frames<2*size_t(workers) || !raw || sparse<raw-raw/4)return workers;
        if(mode==1)return std::min(workers,std::max(1u,physical));
        return 1+(workers-1)/(mode==2?2u:3u);
    }
};
}
