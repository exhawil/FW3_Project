#pragma once
#include "cmd-state.hpp"
namespace streamlab {
// Bound each window by the maximum number of commands possible in
// a single 128 KiB block. Counts embedded beside each literal section
// assign commands back to their original blocks.
template<class Run>void pool(const std::vector<Part>& parts,U span,U budget,Run run){
    static Cmd joined[maxCmd];
    U n=0,blocks=0;
    for(auto& p:parts){
        U count=U(p.cmd.size());check(count<=maxCmd);
        if(n && (blocks==span || n+count>budget || n+count>maxCmd)){
            run(joined,n);n=blocks=0;
        }
        if(!count)continue;
        std::copy_n(p.cmd.data(),count,joined+n);n+=count;++blocks;
    }
    if(n)run(joined,n);
}
}
