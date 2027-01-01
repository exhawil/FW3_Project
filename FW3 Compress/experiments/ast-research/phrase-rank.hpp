#pragma once
#include "phrase.hpp"
#include <vector>
namespace phrase {
// Price the whole word, retaining one winner per distinct prefix.
// This is an offline screen. Sorting all observed 24-bit words is costly.
struct Rank{
    struct Entry{U score,word;};
    Entry best[65536];
    std::vector<U> words;
    void clear(){words.clear();}
    void append(const B* p,U n){
        for(U i=0;i+2<n;++i)words.push_back(load24(p+i));
    }
    void order(){std::sort(words.begin(),words.end());}
    void finish(const residual::Model& m,Book& book,U penalty) {
        for(U k=0;k<65536;++k){
            U c=m.hist[k];
            best[k]={c<2?0:m.score<5>(k,c),k};
        }
        const auto cost=[&](U n){return std::min(2816,m.lg(m.total)-m.lg(n));};
        for(size_t i=0;i<words.size();){
            U abc=words[i];size_t start=i++;
            while(i<words.size() && words[i]==abc)++i;
            U freq=U(i-start);
            if(freq<3)continue;
            int gain=cost(m.count[abc&255])+cost(m.count[(abc>>8)&255])+cost(m.count[abc>>16])-cost(freq)-int(penalty);
            if(gain<=0 || U(gain)*freq<=2048)continue;
            U score=U(gain)*freq-2048;
            auto& entry=best[abc&65535];
            if(score>entry.score)entry={score,abc|(1u<<24)};
        }
        Entry top[64]{};
        auto greater=[](Entry a,Entry b){return a.score>b.score || (a.score==b.score && a.word>b.word);};
        for(auto entry:best)if(entry.score>top[0].score){
            std::pop_heap(top,top+64,greater);
            top[63]=entry;std::push_heap(top,top+64,greater);
        }
        std::memset(book.index,0,sizeof book.index);book.mask=0;
        for(U j=0;j<64;++j){
            auto [s,k]=top[j];book.prefix[2*j]=B(k);book.prefix[2*j+1]=B(k>>8);
            if(!s)continue;
            book.index[k&65535]=B(1+j+64*(k>>24));
            book.suffix[j+1]=B(k>>16);book.mask|=W(k>>24)<<j;
        }
    }
};
}
