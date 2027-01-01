    static void transferPacket(View x,Out y){
        need(x.size()==y.size());
#if ARM >= 145
        if(x.size()>=(256u<<10)){
            auto head=(-uintptr_t(y.data()))&63;
            if(head)std::memcpy(y.data(),x.data(),head);
            size_t i=head;
            for(;i+64<=x.size();i+=64){
                auto src=(const __m256i*)(x.data()+i);
                auto dst=(__m256i*)(y.data()+i);
                _mm256_stream_si256(dst,_mm256_loadu_si256(src));
                _mm256_stream_si256(dst+1,_mm256_loadu_si256(src+1));
            }
            if(i<x.size())std::memcpy(y.data()+i,x.data()+i,x.size()-i);
            _mm_sfence();
            return;
        }
#endif
        std::memcpy(y.data(),x.data(),x.size());
    }
    static void publishPacket(const Job& job,Out y){
        auto wire=job.wire();
        need(y.size()==wire.size() && y.size()>=header);
#if ARM >= 146
        // On the deferred path only the Direct header is initialized.
        if(wire[11]==Direct){
            need(job.raw.size()==y.size()-header);
            std::memcpy(y.data(),wire.data(),header);
            transferPacket(job.raw,y.subspan(header));
            return;
        }
#endif
        transferPacket(wire,y);
    }
