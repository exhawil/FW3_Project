#include "pdf_ocr.hpp"

#include <windows.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.Streams.h>
#include <algorithm>
#include <cmath>

#pragma comment(lib, "windowsapp.lib")

namespace fw3::text {
namespace {
namespace imaging = winrt::Windows::Graphics::Imaging;
namespace ocr = winrt::Windows::Media::Ocr;
namespace streams = winrt::Windows::Storage::Streams;

struct Apartment {
    Apartment() { winrt::init_apartment(winrt::apartment_type::multi_threaded); }
    ~Apartment() { winrt::uninit_apartment(); }
};

void append_word(std::vector<PdfCharacter>& characters, const ocr::OcrWord& word, const PdfBitmap& bitmap) {
    const auto text = word.Text();
    const std::wstring_view value(text);
    const auto bounds = word.BoundingRect();
    if (value.empty() || bounds.Width <= 0 || bounds.Height <= 0) return;
    const auto coordinate = [](double pixel, uint32_t dimension) {
        return std::clamp(static_cast<int>(std::lround(pixel * pdf_text_extent / dimension)), 0, pdf_text_extent);
    };
    const auto top = coordinate(bounds.Y, bitmap.height);
    const auto bottom = coordinate(bounds.Y + bounds.Height, bitmap.height);
    size_t count = 0;
    for (const auto ch : value) if (!IS_LOW_SURROGATE(ch)) ++count;
    if (!count) return;
    WORD direction{};
    GetStringTypeW(CT_CTYPE2, value.data(), 1, &direction);
    const bool rtl = direction == C2_RIGHTTOLEFT;
    const auto stride = double(bounds.Width) / count;
    for (size_t i = 0, part = 0; i < value.size();) {
        uint32_t code = value[i++];
        if (IS_HIGH_SURROGATE(code) && i < value.size() && IS_LOW_SURROGATE(value[i]))
            code = 0x10000 + ((code - 0xd800) << 10) + (value[i++] - 0xdc00);
        if (code >= 0xd800 && code <= 0xdfff) continue;
        const auto slot = rtl ? count - 1 - part : part;
        ++part;
        const auto left = coordinate(bounds.X + stride * slot, bitmap.width);
        const auto right = coordinate(bounds.X + stride * (slot + 1), bitmap.width);
        characters.push_back({code, {left, top, right, bottom}});
    }
}
}

PdfOcrStatus recognize_pdf_page(const PdfDocument& pdf, uint32_t page, std::vector<PdfCharacter>& characters) {
    try {
        const Apartment apartment;
        auto engine = ocr::OcrEngine::TryCreateFromUserProfileLanguages();
        if (!engine) {
            const auto languages = ocr::OcrEngine::AvailableRecognizerLanguages();
            if (languages.Size()) engine = ocr::OcrEngine::TryCreateFromLanguage(languages.GetAt(0));
        }
        if (!engine) return PdfOcrStatus::unavailable;
        const auto limit = double(std::min(2800u, ocr::OcrEngine::MaxImageDimension()));
        if (limit < 1) return PdfOcrStatus::failed;
        const auto bitmap = render_pdf(pdf, page, {PdfFit::page, {limit, limit}});
        const auto size = bitmap.width * bitmap.height;
        streams::Buffer buffer(size);
        buffer.Length(size);
        auto* gray = buffer.data();
        for (uint32_t i = 0; i < size; ++i) {
            const auto* bgr = bitmap.pixels.data() + size_t(i) * 4;
            gray[i] = static_cast<uint8_t>((29 * bgr[0] + 150 * bgr[1] + 77 * bgr[2] + 128) >> 8);
        }
        const auto image = imaging::SoftwareBitmap::CreateCopyFromBuffer(buffer, imaging::BitmapPixelFormat::Gray8,
                                                                          bitmap.width, bitmap.height);
        const auto result = engine.RecognizeAsync(image).get();
        std::vector<PdfCharacter> recognized;
        for (const auto& line : result.Lines()) {
            if (!recognized.empty()) { recognized.push_back({L'\r', {}}); recognized.push_back({L'\n', {}}); }
            bool space = false;
            for (const auto& word : line.Words()) {
                if (space) recognized.push_back({L' ', {}});
                append_word(recognized, word, bitmap);
                space = true;
            }
        }
        if (std::none_of(recognized.begin(), recognized.end(), [](const auto& ch) { return ch.box.visible(); }))
            return PdfOcrStatus::empty;
        characters = std::move(recognized);
        return PdfOcrStatus::none;
    } catch (...) {
        return PdfOcrStatus::failed;
    }
}

} // namespace fw3::text
