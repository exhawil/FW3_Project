#include "placement.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bit>
#include <cstdint>

namespace fw3::ast::io {
Placement::Placement(bool codec) noexcept {
    if(!codec)return;
    ULONG needed=0;
    if(!GetProcessDefaultCpuSets(GetCurrentProcess(),nullptr,0,&needed) || needed)return;
    DWORD_PTR allowed=0,system=0;
    if(!GetProcessAffinityMask(GetCurrentProcess(),&allowed,&system) || allowed!=system)return;
    // The bounded fast path only handles a single processor group.
    alignas(SYSTEM_CPU_SET_INFORMATION) unsigned char storage[8192];
    ULONG used=0;
    if(!GetSystemCpuSetInformation(reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(storage),
                                   sizeof(storage),&used,GetCurrentProcess(),0))return;
    unsigned low=256,high=0;
    std::uint64_t cores=0;
    for(ULONG offset=0;offset<used;) {
        auto item=reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION*>(storage+offset);
        offset+=item->Size;
        if(item->Type!=CpuSetInformation)continue;
        const auto& cpu=item->CpuSet;
        if(cpu.Group || cpu.CoreIndex>=64)return;
        if(cpu.Allocated && !cpu.AllocatedToTargetProcess)continue;
        if(cpu.EfficiencyClass<low)low=cpu.EfficiencyClass;
        if(cpu.EfficiencyClass<high)continue;
        if(cpu.EfficiencyClass>high) {
            high=cpu.EfficiencyClass;
            cores=0;
            count=0;
        }
        if(count==64)return;
        ids[count++]=cpu.Id;
        cores|=std::uint64_t(1)<<cpu.CoreIndex;
    }
    if(low<high)preferred=std::popcount(cores);
}

Placement::Scope::Scope(const Placement& plan,std::size_t slot) noexcept {
    if(slot>=plan.preferred)return;
    ULONG needed=0;
    HANDLE thread=GetCurrentThread();
    if(GetThreadSelectedCpuSets(thread,nullptr,0,&needed) && !needed)
        changed=SetThreadSelectedCpuSets(thread,plan.ids,plan.count)!=FALSE;
}
Placement::Scope::~Scope() {
    if(changed)SetThreadSelectedCpuSets(GetCurrentThread(),nullptr,0);
}
} // namespace fw3::ast::io
#endif
