#pragma once
#include "view_geometry.hpp"

namespace imageview {
inline constexpr UINT neuralMessage = WM_APP + 3;

inline bool neural_filter(Filter filter) {
    return filter == Filter::artcnn || filter == Filter::spanv2;
}

struct NeuralFrame {
    std::shared_ptr<Image> image;
    RECT source{};
    DrawRegion remap(DrawRegion region) const;
};
std::shared_ptr<Image> upscale_neural_image(const std::shared_ptr<Image>& source, Filter filter, SIZE size);

class NeuralView {
    struct State;
    std::unique_ptr<State> state;
    HWND window;
public:
    explicit NeuralView(HWND hwnd);
    ~NeuralView();
    std::shared_ptr<const NeuralFrame> match(const std::shared_ptr<Image>& source, Filter filter, DrawRegion region);
    void cancel(bool releaseModel = false);
    bool unavailable(Filter filter) const;
};
}
