#pragma once
#include "ast.hpp"
#include <array>
#include <bit>

namespace fw3::ast {
// One bounded workspace per active encoder. Commands are expressed in the
// compacted literal stream, never in archive or file-system coordinates.
class RepeatPlan {
    using Id=std::size_t;
    std::array<Repeat,repeatLimit> items;
    Id count=0,total=0;
public:
    void reset() noexcept {count=total=0;}
    Id covered() const noexcept {return total;}
    bool full() const noexcept {return count==items.size();}
    std::span<const Repeat> runs() const noexcept {return {items.data(),count};}
    Id end() const noexcept {
        return count?items[count-1].destination+items[count-1].length:0;
    }
    template<unsigned minimum=64>
    void append(Id from,Id to,Id length) noexcept {
        static_assert(minimum>=8);
        if(from>=to || to>UINT32_MAX || length>UINT32_MAX-to || count==items.size())return;
        const auto trim=end()>to?end()-to:0;
        if(length<trim+minimum)return;
        items[count++]={std::uint32_t(from+trim),std::uint32_t(to+trim),std::uint32_t(length-trim)};
        total+=length-trim;
    }
    // A later history match may extend back into a pending local match.
    // Removed bytes are not present in the engine's input.
    template<unsigned minimum=64>
    void truncate(Id stop) noexcept {
        while(count && end()>stop) {
            auto& tail=items[count-1];
            total-=tail.length;
            if(stop>=tail.destination && stop-tail.destination>=minimum) {
                tail.length=std::uint32_t(stop-tail.destination);
                total+=tail.length;
                break;
            }
            --count;
        }
    }
};
// The engine only receives the chosen recipe and verified positions.
struct RepeatSession {
    template<unsigned level>
    static constexpr bool probeRaw(Filter filter) noexcept {
        return level!=8 || filter!=Filter::branch;
    }
    // Sample the remaining literals, since removing shared headers can
    // leave an already compressed image or binary body.
    static bool denseLiterals(Bytes block,Recipe recipe) noexcept {
        if(block.size()<32768 || (recipe!=Recipe::lz4 && recipe!=Recipe::fast_code))return false;
        for(unsigned k=1;k<=3;++k) {
            auto p=block.data()+(block.size()/4)*k;
            std::uint64_t seen[4]{};
            for(unsigned i=0;i<256;++i)seen[p[i]>>6]|=1ull<<(p[i]&63);
            if(std::popcount(seen[0])+std::popcount(seen[1])+
               std::popcount(seen[2])+std::popcount(seen[3])<154)return false;
        }
        return true;
    }
    static Recipe literalRecipe(Bytes block,Recipe recipe) noexcept {
        return denseLiterals(block,recipe)?Recipe::store:recipe;
    }
    RepeatPlan plan;
    std::uint64_t found{},used{},blocks{},runs{};
    template<unsigned level=0>
    std::span<const Repeat> select(std::size_t size,Recipe& recipe) noexcept {
        found+=plan.covered();
        if(!plan.covered())return {};
        if constexpr(level>=6)if(plan.covered()*16<size)return {};
        // Direct tokens only when nearly the entire stream is accounted for.
        // Otherwise Zstd still compresses the gaps between supplied matches.
        if(plan.covered()*100>=size*98 && plan.runs().size()<=4)recipe=Recipe::match;
        else if(recipe==Recipe::store || recipe==Recipe::lz4)recipe=Recipe::fast_entropy;
        used+=plan.covered();
        runs+=plan.runs().size();
        ++blocks;
        return plan.runs();
    }
};
}
