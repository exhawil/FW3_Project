#pragma once
#include "design.hpp"
#include <mutex>

namespace fw3::design {
inline constexpr std::size_t maxImageBytes = 24 * 1024 * 1024;

struct ImagePixels {
    unsigned width{}, height{};
    std::vector<std::uint8_t> bgra;
};

struct ShapeImage {
    std::vector<std::uint8_t> encoded;
    std::shared_ptr<ImagePixels> pixels() const;
private:
    mutable std::mutex pixelsMutex;
    mutable std::weak_ptr<ImagePixels> decoded;
};

std::shared_ptr<const ShapeImage> load_shape_image(const std::filesystem::path& path);
std::shared_ptr<const ShapeImage> load_shape_image(std::vector<std::uint8_t> bytes);
std::optional<Point> shape_image_size(const ShapeImage& image);
std::shared_ptr<const ShapeImage> read_shape_image(std::wstring_view base64);
std::string encode_shape_image(const ShapeImage& image);
std::string reference_png_base64(const ShapeImage& image);
bool image_fill_fits(const Document& doc, std::span<const int> indices, const std::shared_ptr<const ShapeImage>& image,
                     std::span<const Shape> incoming = {});
double image_reference_length(const Shape& shape, Bounds localFrame);
}
