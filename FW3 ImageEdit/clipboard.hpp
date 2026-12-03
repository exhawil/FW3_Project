#pragma once
#include "raster.hpp"

namespace edit {
struct PixelExtraction;
struct ClipboardVersion {
    DWORD sequence{};
    HWND owner{};
    bool operator==(const ClipboardVersion&) const = default;
};
struct ClipboardImage {
    std::shared_ptr<Image> image;
    POINT origin{};
    bool changed{};
};
ClipboardVersion clipboard_version();
bool clipboard_has_origin();
// The caller initializes COM. PNG decoding runs after the clipboard is closed.
ClipboardImage read_clipboard(ClipboardVersion requested,bool atOrigin);
class ClipboardPayload {
public:
    explicit ClipboardPayload(const PixelExtraction& pixels);
    ~ClipboardPayload();
    ClipboardPayload(const ClipboardPayload&)=delete;
    ClipboardPayload& operator=(const ClipboardPayload&)=delete;
    std::optional<ClipboardVersion> publish(HWND owner,ClipboardVersion requested);
private:
    HGLOBAL bitmap_{},origin_{};
};
}
