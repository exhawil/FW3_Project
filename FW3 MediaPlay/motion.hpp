#pragma once
#include "mpv_engine.hpp"
#include "gpu_protocol.hpp"
#include <atomic>
#include <memory>
namespace fw3::media {
constexpr UINT motionReady=WM_APP+83;
constexpr UINT motionFailed=WM_APP+81;
class Motion {
    struct State;
    std::unique_ptr<State> state_;
public:
    // Limit both the transition and corresponding audio lookahead for sparse sources.
    static constexpr double maxTransitionSeconds=0.1;
    Motion();
    ~Motion();
    enum class Result { ok, gpu, input, output };
    bool serve(const gpu::Handles& handles);
    Result interpolate(UINT width,UINT height,UINT factor,UINT percent,HANDLE input,HANDLE output);
    bool start(MpvEngine&,HWND,HWND,double,double,unsigned);
    void stop();
    void reset();
    bool owns(HWND) const;
    void resize(int,int);
    bool active() const { return !!state_; }
    std::atomic<bool> costActive{};
    std::atomic<unsigned> protectedPairs{},hintPairs{},analysisSize{},generated{},presented{},gpuUs{},missed{},fps10{};
};
}
