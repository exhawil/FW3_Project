#pragma once

#include "remote_capture.hpp"

#include <memory>

struct ID3D11Device;
struct ID3D11Texture2D;

namespace fw3::transfer::remote {

class NvidiaInterpolation {
public:
    static std::unique_ptr<NvidiaInterpolation> open(ID3D11Device& device, DisplaySize size);
    ~NvidiaInterpolation();

    enum class Result { accepted, repeated, failed };
    Result submit(ID3D11Texture2D& source, bool interpolate);
    ID3D11Texture2D& output() const;

private:
    struct State;
    explicit NvidiaInterpolation(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

class NvidiaEnhancement {
public:
    static std::unique_ptr<NvidiaEnhancement> open(ID3D11Device& device);
    ~NvidiaEnhancement();
    bool process(ID3D11Texture2D& source, ID3D11Texture2D& output, DisplaySize sourceSize, DisplaySize outputSize);

private:
    struct State;
    explicit NvidiaEnhancement(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

}
