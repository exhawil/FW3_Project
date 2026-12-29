#pragma once
#include "raster.hpp"
#include <filesystem>
#include <stdexcept>

namespace edit {
struct PixelExtraction;
struct Document;
enum class Format : DWORD { png = 1, jpeg, bmp, tiff, project };
inline constexpr wchar_t rasterPattern[]=L"*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff;*.ico;*.webp;*.heic;*.avif;*.jxr";
const wchar_t* format_extension(Format format);
inline constexpr int defaultJpegQuality=92;
struct JpegOptions {
    int quality=defaultJpegQuality;
    Pixel background=0xffffffu;
};
struct ExportPreset {
    int width{},height{},quality=defaultJpegQuality;
    Format format=Format::png;
};
struct ExportPreview {
    std::shared_ptr<Image> image;
    uint64_t bytes{};
};
std::shared_ptr<Image> resize_export(std::shared_ptr<Image> image,SIZE size,std::stop_token stop={});
enum class ScaleMode {exact,nearest,fit,batch};
std::shared_ptr<Image> fit_preview(std::shared_ptr<Image> image,SIZE limits,std::stop_token stop={},
                                   ScaleMode mode=ScaleMode::fit);
std::shared_ptr<Image> load_scaled(const std::filesystem::path& path,SIZE size,ScaleMode mode,std::stop_token stop={});
ExportPreview jpeg_preview(std::shared_ptr<Image> image,ExportPreset preset,SIZE previewSize,std::stop_token stop={});
std::optional<ExportPreset> read_export_preset(unsigned slot);
bool write_export_preset(unsigned slot,const ExportPreset& preset);
struct Info { UINT width{}, height{}, frames{}; };
struct HResultError : std::runtime_error {
    HResultError(HRESULT result,const char* step);
    const HRESULT result;
};
class Apartment {
public:
    explicit Apartment(DWORD mode);
    ~Apartment();
    Apartment(const Apartment&) = delete;
    Apartment& operator=(const Apartment&) = delete;
};
Info inspect(const std::filesystem::path& path);
Pixel sample_raster(const std::filesystem::path& path,POINT point,int radius);
std::shared_ptr<Image> load(const std::filesystem::path& path, UINT* frames = nullptr,std::stop_token stop={});
std::shared_ptr<Image> load_frame(const std::filesystem::path& path,UINT index); // Zero-based.
std::shared_ptr<Image> load_memory(const BYTE* bytes,UINT size);
Format format_of(const std::filesystem::path& path);
void save(const Image& image, const std::filesystem::path& path, Format format, bool replace = true,
          JpegOptions jpeg = {},std::stop_token stop={});
void save(const PixelExtraction& pixels,const std::filesystem::path& path,Format format,bool replace=true,
          JpegOptions jpeg={},std::stop_token stop={});
void save_composite(const Document& doc,const std::filesystem::path& path,Format format,bool replace,JpegOptions jpeg,
                    std::stop_token stop={});
void save_mask_image(const Image& mask,const std::filesystem::path& path,Format format,bool replace=true,
                     std::stop_token stop={});
}
