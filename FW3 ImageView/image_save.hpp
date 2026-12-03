#pragma once
#include "archive.hpp"
#include "Fw3Save.hpp"
#include <optional>

namespace imageview {

namespace save {
enum Format : DWORD { png = 1, jpeg, tiff, bmp, webp };
enum Option : DWORD { interlace = 1, pngFilter, quality, subsampling, compression, bmpAlpha, webpLossless };
}

struct CaptureCrop {
    RECT rect;
    int halfDegrees = 0;
    bool flipX = false, flipY = false;
};

[[nodiscard]] SIZE capture_extent(SIZE original, int halfDegrees) noexcept;

struct ImageSaveSource {
    fs::path path;
    std::wstring entry;
    uint32_t entryIndex = 0;
    Selection selection;
    std::optional<CaptureCrop> crop;
};

const fw3::ui::SaveDialogConfig& image_save_dialog();
void save_image(const ImageSaveSource& source, const fw3::ui::SaveSelection& selection);

} // namespace imageview
