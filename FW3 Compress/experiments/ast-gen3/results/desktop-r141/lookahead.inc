    Cursor output{tree.entries};
    std::vector<size_t> ahead;
    U start=0;
    std::atomic<bool> caughtUp{false};
    // Destroy the future before the slot map and the validated plan, even
    // when decoding throws. Only the sequential scatter stream owns sent.
    std::future<void> opening;
    if(extraction && extraction->freshLocalNtfs && extraction->reserve &&
       workers>=4 && h.raw>=(64u<<20) && extraction->selected.empty()){
        U pos=0;
        for(size_t i=0;i<rows.size() && ahead.size()<1024;++i){
            auto& row=rows[i];
            if(row.directory)continue;
            if(pos>=(64u<<20) && row.size<=131072){
                if(ahead.empty())start=pos;
                ahead.push_back(i);
            }
            pos+=row.size;
        }
    }
    U sent=0;
    auto scatter=[&](View data){
        sent+=data.size();
        // Zero-length entries may be emitted at the preceding range end.
        if(opening.valid() && sent>=start){
            caughtUp.store(true,std::memory_order_relaxed);
            opening.get();
        }
        output.batch(data.size(),workers,[&](Slice s){
            if(extraction && !extraction->selected.empty() && !extraction->selected[s.id])return;
            sink(s.id,s.offset,data.subspan(s.start,s.length),s.last,plan);
        });
        if(sent==data.size() && sent<start && ahead.size()>=64){
            opening=std::async(std::launch::async,[&]{
                io::dispatch(ahead.size(),std::min(4u,workers/2),1,4,[&]{
                    return [&](size_t slot){
                        if(!caughtUp.load(std::memory_order_relaxed))
                            extraction->reserve(ahead[slot],plan);
                    };
                });
            });
        }
    };
