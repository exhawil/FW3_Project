#pragma once
#include "helpers.hpp"
#include "engine.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>

namespace fw3::ast {
struct FrameJob {
    Recipe recipe;
    engine::Input input;
    engine::Output output;
    engine::Result result;
    std::size_t start;
    std::size_t header;
    engine::Byte tag;
    using Buffer=std::unique_ptr<engine::Byte[]>;
    Buffer* scratch;
    bool done;
    io::CompletionBatch* batch=nullptr;
    struct Context {engine::Engine& engine;Buffer& scratch;};
    struct Worker {
        engine::Engine engine;
        Buffer scratch=std::make_unique_for_overwrite<engine::Byte[]>(engine::limit);
        Context context() noexcept {return {engine,scratch};}
    };
    void prepare(Context& lane) noexcept {
        if(tag)scratch->swap(lane.scratch);
    }
    void run(Context& lane) noexcept {
        result=lane.engine.encode(recipe,input,output);
    }
};
using FrameHelpers=io::Helpers<FrameJob>;
inline unsigned spareWorkers(std::size_t count,std::size_t workers) noexcept {
    // Limit startup on short transfers. Existing lanes can still help when
    // they finish their records, even if there is no spare thread budget.
    return count<workers?unsigned(std::min(workers-count,std::min<std::size_t>(count,2)*3)):0;
}

// Reserve the worst-case slot for each outstanding frame, then close gaps
// in input order. On any failure drain all readers before reusing the buffers.
class FrameJobs {
    FrameHelpers& helpers;
    // Construct before lending any buffers. Draining must not allocate,
    // including when an exception abandons a partially encoded record.
    io::CompletionBatch batch;
    std::array<FrameJob,8> jobs;
    unsigned count=0;
    void drain() noexcept {
        helpers.wait(std::span(jobs).first(count),batch);
    }
public:
    explicit FrameJobs(FrameHelpers& team):helpers(team) {}
    FrameJobs(const FrameJobs&)=delete;
    ~FrameJobs(){drain();}
    bool offer(Recipe recipe,engine::Input input,engine::Output output,std::size_t start,
               std::size_t header,engine::Byte tag,FrameJob::Buffer& scratch) {
        if(count==jobs.size())return false;
        auto& job=jobs[count];
        job={recipe,input,output.subspan(start+5,input.size()+engine::header),{},start,header,tag,&scratch,false};
        if(!helpers.offer(job))return false;
        ++count;
        return true;
    }
    std::size_t finish(engine::Output output,std::size_t end) {
        drain();
        const auto n=count;
        count=0;
        std::size_t gap=0;
        for(unsigned i=0;i<n;++i) {
            auto& job=jobs[i];
            if(!job.result || job.result.bytes>job.output.size())
                throw std::runtime_error("AST frame encoding failed");
            auto dst=output.data()+job.header-gap;
            dst[0]=job.tag;
            for(unsigned j=0;j<4;++j)dst[1+j]=engine::Byte(job.result.bytes>>(8*j));
            if(gap)std::memmove(dst+5,output.data()+job.header+5,job.start-job.header+job.result.bytes);
            gap+=job.output.size()-job.result.bytes;
            const auto from=job.start+5+job.output.size();
            const auto to=i+1<n?jobs[i+1].header:end;
            if(gap && to>from)std::memmove(output.data()+from-gap,output.data()+from,to-from);
        }
        return end-gap;
    }
};
} // namespace fw3::ast
