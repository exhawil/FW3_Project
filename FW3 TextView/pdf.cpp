#include "pdf.hpp"
#include "find.hpp"

#include <windows.h>
#include <fpdf_doc.h>
#include <fpdf_formfill.h>
#include <fpdf_text.h>
#include <fpdfview.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <mutex>
#include <stdexcept>
#include <unordered_set>

namespace fw3::text {
namespace {
constexpr double spreadGutter = 16;
struct Pdfium {
    std::mutex mutex;
    HMODULE module{};
    decltype(&FPDF_InitLibraryWithConfig) init{};
    decltype(&FPDF_GetLastError) lastError{};
    decltype(&FPDF_LoadMemDocument64) loadDocument{};
    decltype(&FPDF_CloseDocument) closeDocument{};
    decltype(&FPDF_GetPageCount) countPages{};
    decltype(&FPDF_LoadPage) loadPage{};
    decltype(&FPDF_ClosePage) closePage{};
    decltype(&FPDF_GetPageWidthF) pageWidth{};
    decltype(&FPDF_GetPageHeightF) pageHeight{};
    decltype(&FPDFBitmap_CreateEx) createBitmap{};
    decltype(&FPDFBitmap_FillRect) fillBitmap{};
    decltype(&FPDFBitmap_Destroy) destroyBitmap{};
    decltype(&FPDF_RenderPageBitmap) renderPage{};
    decltype(&FPDF_GetFormType) formType{};
    decltype(&FPDFDOC_InitFormFillEnvironment) openForm{};
    decltype(&FPDFDOC_ExitFormFillEnvironment) closeForm{};
    decltype(&FORM_OnAfterLoadPage) openFormPage{};
    decltype(&FORM_OnBeforeClosePage) closeFormPage{};
    decltype(&FPDF_FFLDraw) drawForm{};
    decltype(&FPDFBookmark_GetFirstChild) firstBookmark{};
    decltype(&FPDFBookmark_GetNextSibling) nextBookmark{};
    decltype(&FPDFBookmark_GetTitle) bookmarkTitle{};
    decltype(&FPDFBookmark_GetDest) bookmarkDest{};
    decltype(&FPDFBookmark_GetAction) bookmarkAction{};
    decltype(&FPDFAction_GetType) actionType{};
    decltype(&FPDFDest_GetDestPageIndex) destPage{};
    decltype(&FPDF_GetDocUserPermissions) userPermissions{};
    decltype(&FPDF_PageToDevice) pageToDevice{};
    decltype(&FPDFText_LoadPage) loadText{};
    decltype(&FPDFText_ClosePage) closeText{};
    decltype(&FPDFText_CountChars) countChars{};
    decltype(&FPDFText_GetUnicode) unicode{};
    decltype(&FPDFText_GetLooseCharBox) charBox{};
    decltype(&FPDFText_GetCharBox) glyphBox{};
    decltype(&FPDF_GetPageSizeByIndexF) pageSize{};
    decltype(&FPDFLink_Enumerate) nextLink{};
    decltype(&FPDFLink_GetAnnotRect) linkRect{};
    decltype(&FPDFLink_GetDest) linkDest{};
    decltype(&FPDFLink_GetAction) linkAction{};

    Pdfium() {
        std::array<wchar_t, 32768> path{};
        const auto count = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (!count || count == path.size()) throw std::runtime_error("Could not locate the PDF engine.");
        const auto library = std::filesystem::path(path.data()).replace_filename(L"pdfium.dll");
        module = LoadLibraryExW(library.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module) throw std::runtime_error("Could not load the PDF engine.");
        const auto bind = [this](auto& function, const char* name) {
            function = std::bit_cast<std::remove_reference_t<decltype(function)>>(GetProcAddress(module, name));
            if (!function) throw std::runtime_error("The PDF engine is incompatible with TextView.");
        };
        try {
            bind(init, "FPDF_InitLibraryWithConfig");
            bind(lastError, "FPDF_GetLastError");
            bind(loadDocument, "FPDF_LoadMemDocument64");
            bind(closeDocument, "FPDF_CloseDocument");
            bind(countPages, "FPDF_GetPageCount");
            bind(loadPage, "FPDF_LoadPage");
            bind(closePage, "FPDF_ClosePage");
            bind(pageWidth, "FPDF_GetPageWidthF");
            bind(pageHeight, "FPDF_GetPageHeightF");
            bind(createBitmap, "FPDFBitmap_CreateEx");
            bind(fillBitmap, "FPDFBitmap_FillRect");
            bind(destroyBitmap, "FPDFBitmap_Destroy");
            bind(renderPage, "FPDF_RenderPageBitmap");
            bind(formType, "FPDF_GetFormType");
            bind(openForm, "FPDFDOC_InitFormFillEnvironment");
            bind(closeForm, "FPDFDOC_ExitFormFillEnvironment");
            bind(openFormPage, "FORM_OnAfterLoadPage");
            bind(closeFormPage, "FORM_OnBeforeClosePage");
            bind(drawForm, "FPDF_FFLDraw");
            bind(firstBookmark, "FPDFBookmark_GetFirstChild");
            bind(nextBookmark, "FPDFBookmark_GetNextSibling");
            bind(bookmarkTitle, "FPDFBookmark_GetTitle");
            bind(bookmarkDest, "FPDFBookmark_GetDest");
            bind(bookmarkAction, "FPDFBookmark_GetAction");
            bind(actionType, "FPDFAction_GetType");
            bind(destPage, "FPDFDest_GetDestPageIndex");
            bind(userPermissions, "FPDF_GetDocUserPermissions");
            bind(pageToDevice, "FPDF_PageToDevice");
            bind(loadText, "FPDFText_LoadPage");
            bind(closeText, "FPDFText_ClosePage");
            bind(countChars, "FPDFText_CountChars");
            bind(unicode, "FPDFText_GetUnicode");
            bind(charBox, "FPDFText_GetLooseCharBox");
            bind(glyphBox, "FPDFText_GetCharBox");
            bind(pageSize, "FPDF_GetPageSizeByIndexF");
            bind(nextLink, "FPDFLink_Enumerate");
            bind(linkRect, "FPDFLink_GetAnnotRect");
            bind(linkDest, "FPDFLink_GetDest");
            bind(linkAction, "FPDFLink_GetAction");
        } catch (...) {
            FreeLibrary(module);
            throw;
        }
        FPDF_LIBRARY_CONFIG config{};
        config.version = 2;
        init(&config);
    }
};

Pdfium& pdfium() {
    // PDF workers can finish while the window closes. Keep the loaded engine alive for the process.
    static auto* engine = new Pdfium;
    return *engine;
}

PdfTextBox normalized_box(const Pdfium& engine, FPDF_PAGE page, FS_RECTF box) {
    if (!std::isfinite(box.left) || !std::isfinite(box.right) || !std::isfinite(box.top) || !std::isfinite(box.bottom)) return {};
    int x1{}, y1{}, x2{}, y2{};
    if (!engine.pageToDevice(page, 0, 0, pdf_text_extent, pdf_text_extent, 0, box.left, box.top, &x1, &y1) ||
        !engine.pageToDevice(page, 0, 0, pdf_text_extent, pdf_text_extent, 0, box.right, box.bottom, &x2, &y2)) return {};
    const auto clip = [](int value) { return std::clamp(value, 0, pdf_text_extent); };
    return {clip(std::min(x1, x2)), clip(std::min(y1, y2)), clip(std::max(x1, x2)), clip(std::max(y1, y2))};
}
}

struct PdfDocument {
    HANDLE file = INVALID_HANDLE_VALUE, mapping{};
    const void* bytes{};
    FPDF_DOCUMENT document{};
    FPDF_FORMFILLINFO formInfo{};
    FPDF_FORMHANDLE form{};
    uint32_t pages{};
    bool hasOutline{};
    bool copyAllowed{};
    ~PdfDocument() {
        if (document) {
            auto& engine = pdfium();
            const std::lock_guard lock(engine.mutex);
            if (form) engine.closeForm(form);
            engine.closeDocument(document);
        }
        if (bytes) UnmapViewOfFile(bytes);
        if (mapping) CloseHandle(mapping);
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    }
};

bool is_pdf(const std::filesystem::path& path) {
    return _wcsicmp(path.extension().c_str(), L".pdf") == 0;
}

PdfPasswordError::PdfPasswordError(bool supplied)
    : std::runtime_error(supplied ? "Incorrect PDF password."
                                 : "This PDF requires a password. For info, use --password-stdin.") {}

std::shared_ptr<const PdfDocument> open_pdf(const std::filesystem::path& path, const char* password) {
    auto result = std::make_shared<PdfDocument>();
    result->file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    LARGE_INTEGER size{};
    if (result->file == INVALID_HANDLE_VALUE || !GetFileSizeEx(result->file, &size) || size.QuadPart <= 0)
        throw std::runtime_error("Could not read the PDF file.");
    result->mapping = CreateFileMappingW(result->file, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!result->mapping) throw std::runtime_error("Could not map the PDF file.");
    result->bytes = MapViewOfFile(result->mapping, FILE_MAP_READ, 0, 0, 0);
    if (!result->bytes) throw std::runtime_error("Could not read the PDF file.");
    auto& engine = pdfium();
    const std::lock_guard lock(engine.mutex);
    result->document = engine.loadDocument(result->bytes, static_cast<size_t>(size.QuadPart), password);
    if (!result->document) {
        if (engine.lastError() == FPDF_ERR_PASSWORD) throw PdfPasswordError(password != nullptr);
        throw std::runtime_error("The PDF engine could not open this file.");
    }
    const auto pages = engine.countPages(result->document);
    if (pages <= 0) throw std::runtime_error("This PDF has no pages.");
    if (engine.formType(result->document) == FORMTYPE_ACRO_FORM) {
        result->formInfo.version = 1;
        result->form = engine.openForm(result->document, &result->formInfo);
    }
    result->pages = static_cast<uint32_t>(pages);
    result->hasOutline = engine.firstBookmark(result->document, nullptr) != nullptr;
    constexpr unsigned long copyPermission = 1UL << 4; // PDF encryption permission bit 5.
    result->copyAllowed = (engine.userPermissions(result->document) & copyPermission) != 0;
    return result;
}

uint32_t pdf_pages(const PdfDocument& pdf) noexcept { return pdf.pages; }
bool pdf_copy_allowed(const PdfDocument& pdf) noexcept { return pdf.copyAllowed; }
bool has_pdf_outline(const PdfDocument& pdf) noexcept { return pdf.hasOutline; }

std::vector<PdfBookmark> read_pdf_outline(const PdfDocument& pdf) {
    std::vector<PdfBookmark> result;
    if (!pdf.hasOutline) return result;
    auto& engine = pdfium();
    std::unordered_set<FPDF_BOOKMARK> visited;
    // Limit nesting and title size for malformed or excessively large outlines.
    const auto visit = [&](auto&& self, FPDF_BOOKMARK item, unsigned depth) -> void {
        while (item && result.size() < 10000 && visited.insert(item).second) {
            FPDF_BOOKMARK child{}, next{};
            {
                const std::lock_guard lock(engine.mutex);
                const auto bytes = engine.bookmarkTitle(item, nullptr, 0);
                std::wstring title;
                if (bytes > sizeof(wchar_t) && bytes <= 8192) {
                    title.resize(bytes / sizeof(wchar_t));
                    engine.bookmarkTitle(item, title.data(), bytes);
                    title.pop_back();
                }
                const auto action = engine.bookmarkAction(item);
                const auto dest = !action || engine.actionType(action) == PDFACTION_GOTO
                    ? engine.bookmarkDest(pdf.document, item) : nullptr;
                const auto index = dest ? engine.destPage(pdf.document, dest) : -1;
                const auto page = index >= 0 && static_cast<uint32_t>(index) < pdf.pages
                    ? static_cast<uint32_t>(index) + 1 : 0;
                if (title.empty()) title = page ? L"페이지 " + std::to_wstring(page) : L"목차 항목";
                result.push_back({std::move(title), page, depth});
                if (depth < 63) child = engine.firstBookmark(pdf.document, item);
                next = engine.nextBookmark(pdf.document, item);
            }
            if (child) self(self, child, depth + 1);
            item = next;
        }
    };
    FPDF_BOOKMARK root{};
    {
        const std::lock_guard lock(engine.mutex);
        root = engine.firstBookmark(pdf.document, nullptr);
    }
    visit(visit, root, 0);
    return result;
}

double pdf_scale(PdfSize page, const PdfOptions& options) noexcept {
    if (page.width <= 0 || page.height <= 0) return 1;
    const auto width = options.viewport.width / page.width;
    const auto height = options.viewport.height / page.height;
    switch (options.fit) {
    case PdfFit::page: return std::min(width, height);
    case PdfFit::width: return width;
    case PdfFit::height: return height;
    default: return options.zoom * options.dpi / 96;
    }
}

std::vector<PdfCharacter> read_pdf_text(const PdfDocument& pdf, uint32_t index, bool forCopy) {
    if (forCopy && !pdf.copyAllowed) return {};
    auto& engine = pdfium();
    const std::lock_guard lock(engine.mutex);
    const std::unique_ptr<std::remove_pointer_t<FPDF_PAGE>, decltype(engine.closePage)>
        page(engine.loadPage(pdf.document, static_cast<int>(index)), engine.closePage);
    if (!page) return {};
    const std::unique_ptr<std::remove_pointer_t<FPDF_TEXTPAGE>, decltype(engine.closeText)>
        text(engine.loadText(page.get()), engine.closeText);
    if (!text) return {};
    const auto count = engine.countChars(text.get());
    if (count <= 0) return {};
    std::vector<PdfCharacter> result;
    result.reserve(count);
    for (int i = 0; i < count; ++i) {
        PdfCharacter character{engine.unicode(text.get(), i), {}, {}};
        FS_RECTF box{};
        if (character.unicode != '\r' && character.unicode != '\n' && engine.charBox(text.get(), i, &box)) {
            character.box = normalized_box(engine, page.get(), box);
            if (forCopy && character.box.visible() && character.unicode > L' ') {
                double left{}, right{}, bottom{}, top{};
                if (engine.glyphBox(text.get(), i, &left, &right, &bottom, &top))
                    character.hitBox = normalized_box(engine, page.get(), {float(left), float(top), float(right), float(bottom)});
            }
        }
        result.push_back(character);
    }
    return result;
}

void append_pdf_character(std::wstring& text, uint32_t code) {
    if (code && code < 0x10000 && !(code >= 0xd800 && code <= 0xdfff)) text += static_cast<wchar_t>(code);
    else if (code >= 0x10000 && code <= 0x10ffff) {
        text += static_cast<wchar_t>(0xd800 + ((code - 0x10000) >> 10));
        text += static_cast<wchar_t>(0xdc00 + ((code - 0x10000) & 0x3ff));
    }
}

void append_pdf_text_box(std::vector<PdfTextBox>& boxes, PdfTextBox box) {
    if (!box.visible()) return;
    if (!boxes.empty()) {
        auto& previous = boxes.back();
        const auto height = std::min(previous.bottom - previous.top, box.bottom - box.top);
        const auto overlap = std::min(previous.bottom, box.bottom) - std::max(previous.top, box.top);
        const auto gap = std::max(previous.left, box.left) - std::min(previous.right, box.right);
        if (overlap * 2 >= height && gap <= height / 3) {
            previous = {std::min(previous.left, box.left), std::min(previous.top, box.top),
                        std::max(previous.right, box.right), std::max(previous.bottom, box.bottom)};
            return;
        }
    }
    boxes.push_back(box);
}

std::vector<PdfMatch> find_pdf_matches(const PdfDocument& pdf, uint32_t page, const TextQuery& query) {
    const auto characters = read_pdf_text(pdf, page, false);
    std::wstring text;
    std::vector<uint32_t> indices;
    text.reserve(characters.size());
    indices.reserve(characters.size());
    for (uint32_t i = 0; i < characters.size(); ++i) {
        const auto& character = characters[i];
        const auto code = character.unicode;
        if (code == '\r' || code == '\n' || code == ' ' || code == '\t') {
            if (!text.empty() && text.back() != L' ') text += L' ';
        } else if (character.box.visible()) append_pdf_character(text, code);
        indices.resize(text.size(), i);
    }
    std::vector<PdfMatch> matches;
    if (!query.size()) return matches;
    for (auto from = query.next(text); from != std::wstring::npos; from = query.next(text, from + query.size())) {
        PdfMatch match{page, {}};
        const auto last = indices[from + query.size() - 1];
        for (auto i = indices[from]; i <= last; ++i) append_pdf_text_box(match.boxes, characters[i].box);
        if (!match.boxes.empty()) matches.push_back(std::move(match));
    }
    return matches;
}

std::vector<PdfSize> read_pdf_layout(const PdfDocument& pdf, std::stop_token stop) {
    auto& engine = pdfium();
    std::vector<PdfSize> sizes;
    sizes.reserve(pdf.pages);
    for (uint32_t page = 0; page < pdf.pages && !stop.stop_requested(); ++page) {
        FS_SIZEF size{};
        const std::lock_guard lock(engine.mutex);
        if (!engine.pageSize(pdf.document, page, &size) || !std::isfinite(size.width) || !std::isfinite(size.height) ||
            size.width <= 0 || size.height <= 0) size = {612, 792};
        sizes.push_back({size.width * (96.0 / 72), size.height * (96.0 / 72)});
    }
    return sizes;
}

PdfSize pdf_spread_size(PdfSize left, PdfSize right) noexcept {
    return right.width > 0 ? PdfSize{left.width + spreadGutter + right.width, std::max(left.height, right.height)} : left;
}

PdfBitmap render_pdf(const PdfDocument& pdf, uint32_t index, const PdfOptions& options, bool preview) {
    auto& engine = pdfium();
    const std::lock_guard lock(engine.mutex);
    using Page = std::unique_ptr<std::remove_pointer_t<FPDF_PAGE>, decltype(engine.closePage)>;
    const auto load = [&](uint32_t number) {
        auto page = Page(engine.loadPage(pdf.document, static_cast<int>(number)), engine.closePage);
        if (!page) throw std::runtime_error("Could not read the PDF page.");
        return page;
    };
    const auto size = [&](const Page& page) {
        const PdfSize paper{engine.pageWidth(page.get()) * (96.0 / 72), engine.pageHeight(page.get()) * (96.0 / 72)};
        if (!std::isfinite(paper.width) || !std::isfinite(paper.height) || paper.width <= 0 || paper.height <= 0)
            throw std::runtime_error("Invalid PDF page size.");
        return paper;
    };
    const auto first = load(index);
    const auto left = size(first);
    const auto second = options.facing && index + 1 < pdf.pages ? load(index + 1) : Page(nullptr, engine.closePage);
    const auto right = second ? size(second) : PdfSize{};
    const auto rightStart = left.width + spreadGutter;
    const auto paper = pdf_spread_size(left, right);
    const auto budget = preview ? 1200000.0 : 13000000.0;
    const auto scale = std::clamp(pdf_scale(paper, options), 0.000001, 1000000.0);
    const auto raster = std::min({scale, 8192 / std::max(paper.width, paper.height),
                                  std::sqrt(budget / (paper.width * paper.height))});
    const auto pixels = [raster](double dip) { return static_cast<int>(std::lround(dip * raster)); };
    const auto width = std::max(second ? 2 : 1, pixels(paper.width));
    const auto height = std::max(1, pixels(paper.height));
    PdfBitmap result{paper, static_cast<uint32_t>(width), static_cast<uint32_t>(height),
                     std::vector<uint8_t>(size_t(width) * height * 4)};
    const std::unique_ptr<std::remove_pointer_t<FPDF_BITMAP>, decltype(engine.destroyBitmap)>
        bitmap(engine.createBitmap(width, height, FPDFBitmap_BGRx, result.pixels.data(), width * 4), engine.destroyBitmap);
    if (!bitmap) throw std::runtime_error("Could not allocate the PDF bitmap.");
    constexpr int flags = FPDF_ANNOT | FPDF_LCD_TEXT;
    const auto draw = [&](const Page& page, PdfSheet sheet) {
        engine.fillBitmap(bitmap.get(), sheet.x, 0, sheet.width, sheet.height, 0xffffffff);
        engine.renderPage(bitmap.get(), page.get(), sheet.x, 0, sheet.width, sheet.height, 0, flags);
        if (pdf.form) {
            engine.openFormPage(page.get(), pdf.form);
            engine.drawForm(pdf.form, bitmap.get(), page.get(), sheet.x, 0, sheet.width, sheet.height, 0, flags);
            engine.closeFormPage(page.get(), pdf.form);
        }
    };
    const auto links = [&](const Page& page, std::vector<PdfLink>& list) {
        int offset{};
        FPDF_LINK link{};
        while (engine.nextLink(page.get(), &offset, &link)) {
            const auto action = engine.linkAction(link);
            if (action && engine.actionType(action) != PDFACTION_GOTO) continue;
            const auto dest = engine.linkDest(pdf.document, link);
            const auto index = dest ? engine.destPage(pdf.document, dest) : -1;
            FS_RECTF rect{};
            if (index < 0 || static_cast<uint32_t>(index) >= pdf.pages || !engine.linkRect(link, &rect)) continue;
            const auto box = normalized_box(engine, page.get(), rect);
            if (box.visible()) list.push_back({static_cast<uint32_t>(index), box});
        }
    };
    if (second) {
        const auto rightX = std::clamp(pixels(rightStart), 1, width - 1);
        result.sheets = {{{0, std::clamp(pixels(left.width), 1, rightX), std::max(1, pixels(left.height))},
                          {rightX, width - rightX, std::max(1, pixels(right.height))}}};
        draw(first, result.sheets[0]);
        draw(second, result.sheets[1]);
        links(second, result.links[1]);
    } else {
        result.sheets[0] = {0, width, height};
        draw(first, result.sheets[0]);
    }
    links(first, result.links[0]);
    return result;
}
} // namespace fw3::text
