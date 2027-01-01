#include "huffman_tree.h"
#include <bit>
#include <cstring>
#include <emmintrin.h>
extern "C" {
#include "common/huf.h"
#include "common/error_private.h"
}
static_assert(HUF_TABLELOG_MAX==12 && HUF_SYMBOLVALUE_MAX==255);
namespace {

// Text often uses a small subset of a wide alphabet. Keep active symbols
// in byte order for both stable sorting and canonical code assignment.
unsigned sparse_sort(nodeElt* sorted,const unsigned* freq,unsigned maxSymbol,uint8_t* ids) {
    // Above 164 the pinned sort may reorder ties. A frequent space
    // can rule out this path before scanning the rest of the alphabet.
    constexpr unsigned limit=164;
    if(freq[32]>limit)return 0;
    unsigned used=0,peak=0,i=0;
    for(;i+15<=maxSymbol;i+=16) {
        auto load=[&](unsigned j) {
            return _mm_loadu_si128(reinterpret_cast<const __m128i*>(freq+i+j));
        };
        // Signed saturation preserves zero vs nonzero even for large counts.
        auto ab=_mm_packs_epi32(load(0),load(4));
        auto cd=_mm_packs_epi32(load(8),load(12));
        auto zero=_mm_cmpeq_epi8(_mm_packs_epi16(ab,cd),_mm_setzero_si128());
        unsigned mask=unsigned(_mm_movemask_epi8(zero))^65535u;
        while(mask) {
            const unsigned j=i+std::countr_zero(mask);
            ids[used++]=uint8_t(j);
            if(peak<freq[j])peak=freq[j];
            mask&=mask-1;
        }
    }
    for(;i<=maxSymbol;++i)if(freq[i]) {
        ids[used++]=uint8_t(i);
        if(peak<freq[i])peak=freq[i];
    }
    if(peak>limit)return 0;
    uint16_t start[limit+1]{};
    for(unsigned k=0;k<used;++k)++start[freq[ids[k]]];
    unsigned next=0;
    for(unsigned k=peak;k;--k) {
        auto count=start[k];
        start[k]=uint16_t(next);
        next+=count;
    }
    for(unsigned k=0;k<used;++k) {
        auto id=ids[k];
        auto weight=freq[id];
        sorted[start[weight]++]={weight,0,id,0};
    }
    return used;
}

int ast_count_sort(nodeElt* sorted,const unsigned* freq,unsigned maxSymbol) {
    if(maxSymbol>=3 && !(freq[1]|freq[2]|freq[3]))return 0;
    unsigned peak=0;
    for(unsigned i=0;i<=maxSymbol;++i)if(freq[i]>peak)peak=freq[i];
    if(peak<192 || peak>=1024)return 0;
    uint16_t end[1024];
    std::memset(end,0,(peak+1)*sizeof(*end));
    for(unsigned i=0;i<=maxSymbol;++i)++end[freq[i]];
    if(end[0]*2u>maxSymbol)return 0;
    unsigned next=0;
    for(unsigned k=peak;k;--k) {
        auto n=end[k];
        end[k]=uint16_t(next);
        next+=n;
    }
    end[0]=uint16_t(next);
    for(unsigned i=0;i<=maxSymbol;++i) {
        auto weight=freq[i];
        sorted[end[weight]++]={weight,0,uint8_t(i),0};
    }
    return 1;
}

// Pinned Zstd quicksort may permute equal counts from bucket 166 on.
// Only a group crossing a code-length boundary can change the wire table.
int ast_split_tie(const nodeElt* sorted,int last) {
    for(int i=1;i<=last && sorted[i].count>=165;++i)
        if(sorted[i-1].nbBits!=sorted[i].nbBits && sorted[i-1].count==sorted[i].count)return 1;
    return 0;
}

// Leaves are sorted heaviest first. Internal weights form an ascending
// queue. Ties must consume internal weights before leaves.
int ast_tree_lengths(nodeElt* sorted,unsigned maxSymbol) {
    unsigned size=maxSymbol+1;
    while(size && !sorted[size-1].count)--size;
    if(size<2)return -1;

    uint32_t queue[256];
    uint16_t remaining[256];
    unsigned left=size,head=0,tail=0;
    while(left) {
        remaining[tail]=uint16_t(left);
        if(left>=2 && (head==tail || sorted[left-2].count<queue[head])) {
            left-=2;
            queue[tail++]=sorted[left].count+sorted[left+1].count;
        } else if(head+1<tail && queue[head+1]<=sorted[left-1].count) {
            queue[tail++]=queue[head]+queue[head+1];
            head+=2;
        } else {
            queue[tail++]=sorted[--left].count+queue[head++];
        }
    }

    // Once every leaf is consumed all later merges are internal. Walk
    // entire levels backwards, without storing or chasing parent links.
    // Before merge j, 2*j children have been used, size-left of them leaves.
    unsigned first=size-2,assigned=0;
    for(unsigned depth=1;;++depth) {
        const unsigned cut=first<tail ? remaining[first] : 0;
        while(assigned<cut)sorted[assigned++].nbBits=uint8_t(depth);
        if(!first)break;
        first=2*first-(size-cut);
    }
    return int(size-1);
}

// Equal lengths occupy contiguous ranks in descending frequency order.
// Derive the population of each rank from its boundaries. Zero lengths
// share an inert code, so gaps in the alphabet need no conditional store.
void ast_assign_codes(size_t* table,const nodeElt* sorted,int last,
                      unsigned maxSymbol,unsigned maxBits,const uint8_t* ids,unsigned used) {
    uint8_t lengths[256]{};
    size_t code[13],step[13];
    code[0]=step[0]=0;
    unsigned base=0;
    for(unsigned len=maxBits;len;--len) {
        const int end=last;
        while(last>=0 && sorted[last].nbBits==len)
            lengths[sorted[last--].byte]=uint8_t(len);
        const auto shift=unsigned(sizeof(size_t)*8)-len;
        code[len]=(size_t(base)<<shift)|len;
        step[len]=size_t(1)<<shift;
        base=(base+unsigned(end-last))>>1;
    }
    table[0]=maxBits|(maxSymbol<<8);
    if(used) {
        std::memset(table+1,0,(maxSymbol+1)*sizeof(size_t));
        for(unsigned i=0;i<used;++i) {
            const unsigned j=ids[i];
            const unsigned len=lengths[j];
            table[j+1]=code[len];
            code[len]+=step[len];
        }
        return;
    }
    for(unsigned i=0;i<=maxSymbol;++i) {
        const unsigned len=lengths[i];
        table[i+1]=code[len];
        code[len]+=step[len];
    }
}
}

extern "C" size_t ast_build_table(HUF_CElt* table,const unsigned* freq,unsigned maxSymbol,
                                  unsigned limit,void* scratch,size_t bytes) {
    const auto original=[&] {
        return HUF_buildCTable_wksp(table,freq,maxSymbol,limit,scratch,bytes);
    };
    if(maxSymbol>255 || !limit || limit>12 || bytes<HUF_CTABLE_WORKSPACE_SIZE ||
       reinterpret_cast<uintptr_t>(scratch)%alignof(nodeElt))return original();
    auto nodes=ast_tree_nodes(scratch);
    uint8_t ids[256];
    const unsigned used=maxSymbol>=96 && !(freq[1]|freq[2]|freq[3]) ?
        sparse_sort(nodes,freq,maxSymbol,ids) : 0;
    const bool direct=used || ast_count_sort(nodes,freq,maxSymbol)!=0;
    if(!direct) {
        std::memset(nodes,0,(maxSymbol+1)*sizeof(*nodes));
        ast_sort_nodes(nodes,freq,maxSymbol,scratch);
    }
    const int last=ast_tree_lengths(nodes,used?used-1:maxSymbol);
    if(last<0)return ERROR(GENERIC);
    const auto depth=ast_limit_tree(nodes,unsigned(last),limit);
    if(depth>12 || (direct && ast_split_tie(nodes,last)))return original();
    ast_assign_codes(table,nodes,last,maxSymbol,depth,ids,used);
    return depth;
}
