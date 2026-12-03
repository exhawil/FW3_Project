#include "neural_view.hpp"
#include "associations.hpp"
#include <winrt/Windows.AI.MachineLearning.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <windows.ai.machinelearning.native.h>
#include <immintrin.h>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace imageview {
namespace {
namespace ml = winrt::Windows::AI::MachineLearning;
constexpr int tileSize = 256, halo = 20, tileCore = tileSize - 2 * halo;
constexpr double resultPixelBudget = 8'388'608;

size_t model_index(Filter filter) { return filter == Filter::artcnn ? 0 : 1; }

struct Job {
    std::shared_ptr<Image> source;
    Filter filter;
    RECT crop;
    bool operator==(const Job& other) const {
        return source == other.source && filter == other.filter && EqualRect(&crop, &other.crop);
    }
};

RECT viewport_crop(const Image& image, DrawRegion region) {
    const auto start = [](double value) { return static_cast<LONG>(std::floor(value / tileCore)) * tileCore; };
    const auto end = [](double value) { return static_cast<LONG>(std::ceil(value / tileCore)) * tileCore; };
    return {std::max(0L, start(region.sourceLeft)), std::max(0L, start(region.sourceTop)),
            std::min(LONG(image.width), end(region.sourceRight)), std::min(LONG(image.height), end(region.sourceBottom))};
}

float* tensor_buffer(ITensorNative* tensor, size_t elements) {
    BYTE* bytes = nullptr;
    UINT32 capacity = 0;
    winrt::check_hresult(tensor->GetBuffer(&bytes, &capacity));
    if (!bytes || capacity < elements * sizeof(float)) winrt::throw_hresult(E_UNEXPECTED);
    return reinterpret_cast<float*>(bytes);
}

class Model {
    ml::LearningModelSession session{nullptr};
    ml::LearningModelBinding binding{nullptr};
    ml::TensorFloat input{nullptr};
    winrt::com_ptr<ITensorNative> output;
    winrt::hstring inputName;
public:
    const int scale, channels;
    explicit Model(Filter filter) : scale(filter == Filter::artcnn ? 2 : 4), channels(scale == 2 ? 1 : 3) {
        const auto directory = viewer_executable(false).parent_path();
        const auto path = directory / (scale == 2 ? L"ArtCNN-C4F16.onnx" : L"SPANV2-x4.onnx");
        auto model = ml::LearningModel::LoadFromFilePath(path.native());
        inputName = model.InputFeatures().GetAt(0).Name();
        const auto outputName = model.OutputFeatures().GetAt(0).Name();
        const ml::LearningModelDevice gpu(ml::LearningModelDeviceKind::DirectXHighPerformance);
        session = ml::LearningModelSession(model, gpu);
        binding = ml::LearningModelBinding(session);
        const auto tensor = ml::TensorFloat::Create({1, channels, tileSize * scale, tileSize * scale});
        output = tensor.as<ITensorNative>();
        binding.Bind(outputName, tensor);
    }
    float* input_pixels() {
        // Each tile gets fresh backing storage, filled before Bind uploads it to WinML.
        input = ml::TensorFloat::Create({1, channels, tileSize, tileSize});
        return tensor_buffer(input.as<ITensorNative>().get(), size_t(channels) * tileSize * tileSize);
    }
    const float* run() const {
        binding.Bind(inputName, input);
        session.Evaluate(binding, L"FW3 ImageView");
        return tensor_buffer(output.get(), size_t(channels) * tileSize * tileSize * scale * scale);
    }
};

struct Rgb { float r, g, b; };
float luma(Rgb c) { return c.r * 0.2126f + c.g * 0.7152f + c.b * 0.0722f; }

struct SourcePixels {
    const Image& image;
    DIBSECTION dib{};
    bool alpha;
    explicit SourcePixels(const Image& source) : image(source), alpha(source.alpha) {
        if (GetObjectW(image.bitmap, sizeof(dib), &dib) != sizeof(dib) || !dib.dsBm.bmBits)
            winrt::throw_hresult(E_FAIL);
        if (alpha) alpha = has_transparency();
    }
    const BYTE* at(int x, int y) const {
        return static_cast<const BYTE*>(dib.dsBm.bmBits) + size_t(y) * dib.dsBm.bmWidthBytes + x * 4;
    }
private:
    bool has_transparency() const {
        const auto mask = _mm_set1_epi32(-16777216);
        for (int y = 0; y < image.height; ++y) {
            const auto* row = at(0, y);
            int x = 0;
            for (; x + 4 <= image.width; x += 4) {
                const auto pixels = _mm_loadu_si128(reinterpret_cast<const __m128i*>(row + x * 4));
                const auto opaque = _mm_cmpeq_epi32(_mm_and_si128(pixels, mask), mask);
                if (_mm_movemask_ps(_mm_castsi128_ps(opaque)) != 15) return true;
            }
            for (; x < image.width; ++x)
                if (row[x * 4 + 3] != 255) return true;
        }
        return false;
    }
};

struct AxisSample {
    int first, second;
    float weight;
    AxisSample(float position, int length) {
        const auto lower = static_cast<int>(std::floor(position));
        first = std::clamp(lower, 0, length - 1);
        second = std::clamp(lower + 1, 0, length - 1);
        weight = position - lower;
    }
};

float blend(float topLeft, float topRight, float bottomLeft, float bottomRight, float x, float y) {
    return std::lerp(std::lerp(topLeft, topRight, x), std::lerp(bottomLeft, bottomRight, x), y);
}
float sample_plane(const float* source, int width, AxisSample x, AxisSample y) {
    return blend(source[y.first * width + x.first], source[y.first * width + x.second],
                 source[y.second * width + x.first], source[y.second * width + x.second], x.weight, y.weight);
}

template<bool art, bool withAlpha>
void pack_tile_pixels(float* view, const SourcePixels& source, int left, int top) {
    constexpr int area = tileSize * tileSize;
    std::array<int, tileSize> offsets;
    for (int x = 0; x < tileSize; ++x) offsets[x] = std::clamp(left + x, 0, source.image.width - 1) * 4;
    for (int y = 0; y < tileSize; ++y) {
        const int sourceY = std::clamp(top + y, 0, source.image.height - 1);
        const auto* row = source.at(0, sourceY);
        for (int x = 0; x < tileSize; ++x) {
            const auto* p = row + offsets[x];
            const float factor = withAlpha ? (p[3] ? 1.f / p[3] : 0.f) : 1.f / 255;
            const Rgb rgb{p[2] * factor, p[1] * factor, p[0] * factor};
            const int position = y * tileSize + x;
            if constexpr (art) view[position] = luma(rgb);
            else {
                view[position] = rgb.r;
                view[area + position] = rgb.g;
                view[2 * area + position] = rgb.b;
            }
        }
    }
}
void pack_tile(Model& model, const SourcePixels& source, int left, int top) {
    auto* input = model.input_pixels();
    if (model.channels == 1) {
        if (source.alpha) pack_tile_pixels<true, true>(input, source, left, top);
        else pack_tile_pixels<true, false>(input, source, left, top);
    } else {
        if (source.alpha) pack_tile_pixels<false, true>(input, source, left, top);
        else pack_tile_pixels<false, false>(input, source, left, top);
    }
}

BYTE component(float value) {
    if (!(value > 0)) return 0;
    return static_cast<BYTE>(std::min(255.f, value * 255 + 0.5f));
}

struct OutputMapping {
    AxisSample input, output;
    OutputMapping(float pos, int length, int tileOrigin, int scale)
        : input(pos - 0.5f, length), output((pos - tileOrigin) * scale - 0.5f, tileSize * scale) {}
};

void write_native_rgb(const float* result, BYTE* output, int stride, int scale, int pitch, RECT dest) {
    const auto plane = stride * stride;
    const auto maximum = _mm_set1_ps(255.f);
    const auto half = _mm_set1_ps(.5f);
    const auto alpha = _mm_set1_epi32(-16777216);
    const auto convert = [&](const float* pixels) {
        const auto clamped = _mm_max_ps(_mm_loadu_ps(pixels), _mm_setzero_ps());
        return _mm_cvttps_epi32(_mm_min_ps(_mm_add_ps(_mm_mul_ps(clamped, maximum), half), maximum));
    };
    for (int y = dest.top; y < dest.bottom; ++y) {
        const auto* red = result + (halo * scale + y - dest.top) * stride + halo * scale;
        const auto* green = red + plane;
        const auto* blue = green + plane;
        auto* row = output + (size_t(y) * pitch + dest.left) * 4;
        const int count = dest.right - dest.left;
        int x = 0;
        for (; x + 4 <= count; x += 4) {
            const auto rg = _mm_or_si128(_mm_slli_epi32(convert(red + x), 16), _mm_slli_epi32(convert(green + x), 8));
            const auto bgra = _mm_or_si128(alpha, _mm_or_si128(rg, convert(blue + x)));
            _mm_storeu_si128(reinterpret_cast<__m128i*>(row + x * 4), bgra);
        }
        for (; x < count; ++x) {
            row[x * 4] = component(std::min(blue[x], 1.f));
            row[x * 4 + 1] = component(std::min(green[x], 1.f));
            row[x * 4 + 2] = component(std::min(red[x], 1.f));
            row[x * 4 + 3] = 255;
        }
    }
}

template<bool art, bool withAlpha, bool native>
void write_tile_pixels(const Model& model, const SourcePixels& source, const float* result, BYTE* output, SIZE size,
                       RECT crop, RECT dest, int tileLeft, int tileTop) {
    const auto stride = tileSize * model.scale;
    const auto plane = stride * stride;
    const float stepX = float(crop.right - crop.left) / size.cx, stepY = float(crop.bottom - crop.top) / size.cy;
    std::vector<OutputMapping> columns;
    columns.reserve(dest.right - dest.left);
    for (auto x = dest.left; x < dest.right; ++x)
        columns.emplace_back(crop.left + (x + 0.5f) * stepX, source.image.width, tileLeft - halo, model.scale);
    for (auto y = dest.top; y < dest.bottom; ++y) {
        const OutputMapping row(crop.top + (y + 0.5f) * stepY, source.image.height, tileTop - halo, model.scale);
        auto* pixels = output + (size_t(y) * size.cx + dest.left) * 4;
        const auto* upper = source.at(0, row.input.first);
        const auto* lower = source.at(0, row.input.second);
        for (const auto& column : columns) {
            float alpha = 1.f;
            Rgb rgb{};
            if constexpr (art || withAlpha) {
                const auto* tl = upper + column.input.first * 4;
                const auto* tr = upper + column.input.second * 4;
                const auto* bl = lower + column.input.first * 4;
                const auto* br = lower + column.input.second * 4;
                const auto sample = [&](int channel) {
                    return blend(tl[channel], tr[channel], bl[channel], br[channel],
                                 column.input.weight, row.input.weight);
                };
                if constexpr (withAlpha) alpha = sample(3) / 255;
                if constexpr (art) {
                    if (alpha > 0) {
                        const float f = 1 / (255 * alpha);
                        rgb = {sample(2) * f, sample(1) * f, sample(0) * f};
                    }
                }
            }
            const auto inferred = [&](int channel) {
                const auto* data = result + plane * channel;
                return native ? data[row.output.first * stride + column.output.first]
                              : sample_plane(data, stride, column.output, row.output);
            };
            if constexpr (art) {
                const float detail = inferred(0) - luma(rgb);
                rgb = {rgb.r + detail, rgb.g + detail, rgb.b + detail};
            } else rgb = {inferred(0), inferred(1), inferred(2)};
            pixels[0] = component(std::min(rgb.b, 1.f) * alpha);
            pixels[1] = component(std::min(rgb.g, 1.f) * alpha);
            pixels[2] = component(std::min(rgb.r, 1.f) * alpha);
            pixels[3] = component(alpha);
            pixels += 4;
        }
    }
}

void write_tile(const Model& model, const SourcePixels& source, const float* result, BYTE* output, SIZE size,
                RECT crop, int tileLeft, int tileTop) {
    const auto width = crop.right - crop.left, height = crop.bottom - crop.top;
    const RECT dest{
        static_cast<LONG>(int64_t(tileLeft - crop.left) * size.cx / width),
        static_cast<LONG>(int64_t(tileTop - crop.top) * size.cy / height),
        static_cast<LONG>(int64_t(std::min(tileLeft + tileCore, int(crop.right)) - crop.left) * size.cx / width),
        static_cast<LONG>(int64_t(std::min(tileTop + tileCore, int(crop.bottom)) - crop.top) * size.cy / height)};
    const bool native = size.cx == width * model.scale && size.cy == height * model.scale;
    if (native && model.channels == 3 && !source.alpha) {
        write_native_rgb(result, output, tileSize * model.scale, model.scale, size.cx, dest);
        return;
    }
    const auto write = [&]<bool art, bool withAlpha>() {
        if (native) write_tile_pixels<art, withAlpha, true>(model, source, result, output, size, crop, dest, tileLeft, tileTop);
        else write_tile_pixels<art, withAlpha, false>(model, source, result, output, size, crop, dest, tileLeft, tileTop);
    };
    if (model.channels == 1) {
        if (source.alpha) write.operator()<true, true>();
        else write.operator()<true, false>();
    } else if (source.alpha) write.operator()<false, true>();
    else write.operator()<false, false>();
}

template<class Cancel>
std::shared_ptr<const NeuralFrame> infer(const Job& job, Model& model, Cancel cancelled, SIZE size = {}) {
    const auto crop = job.crop;
    const auto width = crop.right - crop.left, height = crop.bottom - crop.top;
    const bool exporting = size.cx && size.cy;
    if (!exporting) {
        const auto scale = std::min({double(model.scale), 8192.0 / width, 8192.0 / height,
                                    std::sqrt(resultPixelBudget / (double(width) * height))});
        size = {std::max(1L, static_cast<LONG>(width * scale)), std::max(1L, static_cast<LONG>(height * scale))};
    }
    const SourcePixels source(*job.source);
    BYTE* pixels = nullptr;
    auto image = make_image_bitmap(size, source.alpha, pixels, exporting);
    for (int y = crop.top; y < crop.bottom; y += tileCore) {
        for (int x = crop.left; x < crop.right; x += tileCore) {
            if (cancelled()) return {};
            pack_tile(model, source, x - halo, y - halo);
            const auto* output = model.run();
            if (cancelled()) return {};
            write_tile(model, source, output, pixels, size, crop, x, y);
        }
    }
    return std::make_shared<NeuralFrame>(NeuralFrame{std::move(image), crop});
}
}

std::shared_ptr<Image> upscale_neural_image(const std::shared_ptr<Image>& source, Filter filter, SIZE size) {
    struct Runtime {
        HRESULT result = RoInitialize(RO_INIT_MULTITHREADED);
        ~Runtime() { if (SUCCEEDED(result)) RoUninitialize(); }
    } runtime;
    winrt::check_hresult(runtime.result);
    Model model(filter);
    return infer({source, filter, {0, 0, source->width, source->height}}, model, [] { return false; }, size)->image;
}

struct NeuralView::State {
    HWND window;
    mutable std::mutex lock;
    std::condition_variable changed;
    std::optional<Job> pending, requested;
    std::atomic<uint64_t> revision{0};
    std::atomic<bool> stopping{false};
    std::shared_ptr<const NeuralFrame> result;
    bool unavailable[2]{};
    bool unload = false;
    std::thread worker;

    explicit State(HWND hwnd) : window(hwnd), worker([this] { run(); }) {}
    ~State() {
        {
            const std::lock_guard guard(lock);
            stopping = true;
        }
        changed.notify_one();
        worker.join();
    }

    void run() {
        const HRESULT apartment = RoInitialize(RO_INIT_MULTITHREADED);
        std::optional<Model> model;
        std::optional<Filter> active;
        while (!stopping) {
            std::unique_lock hold(lock);
            changed.wait(hold, [&] { return stopping || unload || pending.has_value(); });
            if (stopping) break;
            if (unload) {
                unload = false;
                hold.unlock();
                model.reset();
                active.reset();
                continue;
            }
            const auto id = revision.load();
            if (changed.wait_for(hold, std::chrono::milliseconds(65), [&] { return stopping || revision != id; }))
                continue;
            const auto job = std::move(*pending);
            pending.reset();
            hold.unlock();
            const auto cancelled = [&] { return stopping || revision != id; };
            try {
                winrt::check_hresult(apartment);
                if (active != job.filter) {
                    model.reset();
                    active.reset();
                    model.emplace(job.filter);
                    active = job.filter;
                }
                auto frame = infer(job, *model, cancelled);
                if (!frame || cancelled()) continue;
                hold.lock();
                if (!cancelled()) {
                    result = std::move(frame);
                    PostMessageW(window, neuralMessage, 0, 0);
                }
            } catch (const winrt::hresult_error& error) {
                OutputDebugStringW(error.message().c_str());
                hold.lock();
                if (!cancelled()) {
                    unavailable[model_index(job.filter)] = true;
                    PostMessageW(window, neuralMessage, 0, 0);
                }
                model.reset();
                active.reset();
            } catch (...) {
                hold.lock();
                if (!cancelled()) {
                    unavailable[model_index(job.filter)] = true;
                    PostMessageW(window, neuralMessage, 0, 0);
                }
            }
        }
        model.reset();
        if (SUCCEEDED(apartment)) RoUninitialize();
    }
};

DrawRegion NeuralFrame::remap(DrawRegion region) const {
    const double x = double(image->width) / (source.right - source.left);
    const double y = double(image->height) / (source.bottom - source.top);
    region.sourceLeft = (region.sourceLeft - source.left) * x;
    region.sourceRight = (region.sourceRight - source.left) * x;
    region.sourceTop = (region.sourceTop - source.top) * y;
    region.sourceBottom = (region.sourceBottom - source.top) * y;
    return region;
}

NeuralView::NeuralView(HWND hwnd) : window(hwnd) {}
NeuralView::~NeuralView() = default;

std::shared_ptr<const NeuralFrame> NeuralView::match(const std::shared_ptr<Image>& image, Filter filter, DrawRegion region) {
    if (!region.visible() || region.right - region.left <= region.sourceRight - region.sourceLeft + 0.5 ||
        region.bottom - region.top <= region.sourceBottom - region.sourceTop + 0.5) {
        cancel();
        return {};
    }
    const Job job{image, filter, viewport_crop(*image, region)};
    if (IsRectEmpty(&job.crop)) return {};
    if (!state) state = std::make_unique<State>(window);
    const std::lock_guard guard(state->lock);
    if (state->unavailable[model_index(filter)]) return {};
    if (state->requested == job) return state->result;
    state->result.reset();
    state->requested = job;
    state->pending = job;
    ++state->revision;
    state->changed.notify_one();
    return {};
}

void NeuralView::cancel(bool releaseModel) {
    if (!state) return;
    const std::lock_guard guard(state->lock);
    if (!state->requested && !releaseModel) return;
    state->pending.reset();
    state->requested.reset();
    state->result.reset();
    state->unload |= releaseModel;
    ++state->revision;
    state->changed.notify_one();
}

bool NeuralView::unavailable(Filter filter) const {
    if (!state) return false;
    const std::lock_guard guard(state->lock);
    return state->unavailable[model_index(filter)];
}
}
