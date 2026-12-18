#include "canvas.hpp"
#include "Fw3DocumentUi.hpp"
#include "Fw3PasswordDialog.hpp"
#include "source_view.hpp"
#include "source_syntax.hpp"
#include "wheel_scroll.hpp"
#include "file_state.hpp"
#include "file_watch.hpp"
#include "pdf_view.hpp"
#include <mutex>
#include "recent.hpp"

#include <Scintilla.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <windowsx.h>
#include <algorithm>
#include <atomic>
#include <cwchar>
#include <cwctype>
#include <memory>
#include <optional>
#include <thread>

namespace {
namespace tv = fw3::text;
namespace ui = fw3::ui;
namespace fs = std::filesystem;

constexpr wchar_t windowClass[] = L"FW3TextView";
constexpr wchar_t appName[] = L"FW3 Document Edit · 보기";
constexpr wchar_t settings[] = L"FW3 TextView\\View";
constexpr wchar_t pdfSettings[] = L"FW3 TextView\\PDF";
constexpr GUID dialogState{0x24d53fbf, 0x1c32, 0x4cff, {0xa8, 0x45, 0x24, 0x43, 0x7d, 0x52, 0x25, 0x62}};
constexpr UINT_PTR loadTimer = 1;
constexpr UINT_PTR watchTimer = 2;
constexpr UINT_PTR findDebounceTimer = 3;
constexpr UINT_PTR findResultsTimer = 4;
constexpr UINT_PTR archiveTimer = 5;
constexpr UINT_PTR historyTimer = 6;
constexpr UINT_PTR pdfOutlineTimer = 7;
constexpr UINT repaintFind = WM_APP + 1;

enum Command {
    editDocument = 99, openFile = 101, switchView, settingsMenu, zoomIn, zoomOut, zoomReset, sourceView, previewView, toggleWrap,
    jumpLine, toggleOutline, reloadFile, highlightMenu, applyHighlight, eraseHighlight, firstHighlight = 140,
    showFind = 150, findPrevious, findNext, matchCase = 154, findEdit, toggleFind,
    toggleHistory, archiveHistory, showArchived,
    pdfPrevious = 170, pdfNext, pdfJump, pdfFitPage, pdfFitWidth, pdfFitHeight, pdfActual,
    pdfSingle, pdfFacing, toggleFullscreen, pdfContinuous, pdfBack, pdfForward,
    useLight = 201, useDark, automaticSyntax, plainSyntax, normalScroll, smoothScroll, encodingStart = 300, lexerStart = 1000
};
constexpr int defaultTextPoints = ui::metrics::bodyText * 3 / 4;
constexpr int minimumZoom = 6 - defaultTextPoints, maximumZoom = 24 - defaultTextPoints;
constexpr int panelGripWidth = 6, defaultOutlineWidth = 248, minimumOutlineWidth = 112;
constexpr int minimumDocumentWidth = 112, maximumOutlineWidth = 8192;

enum class PanelGrip { none, outline, history };

int outline_width_limit(int contentWidth) noexcept {
    const int available = std::max(0, contentWidth - panelGripWidth);
    return std::min(maximumOutlineWidth, available - std::min(minimumDocumentWidth, available / 2));
}

struct Encoding {
    const wchar_t* label;
    unsigned page;
};

constexpr Encoding encodings[]{
    {L"자동 감지", 0}, {L"Windows ANSI", 1}, {L"UTF-8", 65001}, {L"UTF-16 LE", 1200},
    {L"UTF-16 BE", 1201}, {L"UTF-32 LE", 12000}, {L"UTF-32 BE", 12001},
    {L"한국어 (CP949)", 949}, {L"일본어 (Shift-JIS)", 932},
    {L"중국어 간체 (GB18030)", 54936}, {L"중국어 번체 (Big5)", 950},
    {L"서유럽 (Windows-1252)", 1252}, {L"키릴 문자 (Windows-1251)", 1251}
};

struct Job {
    std::stop_source cancellation;
    std::atomic_bool ready = false;
    std::optional<tv::Document> document;
    std::shared_ptr<const tv::PdfDocument> pdf;
    const tv::SyntaxProfile* syntax{};
    std::string utf8;
    std::wstring error;
    bool passwordRequired{}, passwordRejected{};
    tv::FileState fileState;
    tv::FileWatch watch;
    std::optional<tv::RecentFiles> history;
};

struct PdfPassword {
    char utf8[4096]{};
    ~PdfPassword() { SecureZeroMemory(utf8, sizeof(utf8)); }
};

struct FindJob {
    std::stop_source cancellation;
    std::atomic_bool ready = false;
    std::optional<tv::FindIndex> index;
    std::mutex pdfMutex;
    std::vector<tv::PdfMatch> pdfMatches;
    bool pdfSuccess{};
};

struct ArchiveJob {
    std::atomic_bool ready = false;
    fs::path destination;
    bool missing{};
};

struct HistoryRow {
    tv::HistoryEntry file;
    std::wstring title, summary;
};

struct HistoryJob {
    std::stop_source cancellation;
    std::atomic_bool ready = false;
    std::optional<std::vector<HistoryRow>> rows;
    fs::path select;
};

struct PdfOutlineJob {
    std::atomic_bool ready = false;
    std::vector<tv::PdfBookmark> bookmarks;
};

std::wstring history_summary(const tv::HistoryEntry& file) {
    SYSTEMTIME utc{}, local{};
    wchar_t date[16]{};
    if ((file.saved.dwHighDateTime || file.saved.dwLowDateTime) &&
        FileTimeToSystemTime(&file.saved, &utc) && SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local)) {
        std::swprintf(date, ARRAYSIZE(date), L"%04u-%02u-%02u",
                      unsigned(local.wYear), unsigned(local.wMonth), unsigned(local.wDay));
    }
    const auto parent = file.source.parent_path();
    const auto folder = parent.has_filename() ? parent.filename() : parent;
    std::wstring detail = date[0] ? date : L"날짜 없음";
    if (!folder.empty()) detail += L"  ·  " + folder.native();
    return detail;
}

class Viewer {
public:
    fs::path editPath;
public:
    explicit Viewer(HINSTANCE instance)
        : instance_(instance), canvas_(ui_), source_(ui_), pdfView_(ui_), theme_(ui::read_theme(settings)) {}
    bool create(int show);
    void open(fs::path path, std::optional<unsigned> encoding = {}, size_t line = 0, bool reload = false);
    HWND hwnd() const noexcept { return hwnd_; }
    bool route_document_key(const MSG& key);

private:
    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wp, LPARAM lp);
    LRESULT message(UINT message, WPARAM wp, LPARAM lp);
    HWND button(int id, const wchar_t* label, ui::ToolIcon icon,
                ui::ToolLabel layout = ui::ToolLabel::besideIcon, DWORD style = 0) const;
    void appearance(UINT dpi);
    void layout(bool placeToolbar = true);
    void command(int id);
    void menu();
    void finish_loading();
    void display(size_t sourceLine = 0);
    size_t visible_line() const;
    void set_zoom(int points);
    void sync_view_buttons(bool canPreview);
    int preview_text_size() const noexcept;
    void update_status();
    void cancel();
    void start_loading(std::unique_ptr<PdfPassword> password = {});
    void show_status(std::wstring status);
    void remember_position() noexcept;
    void jump_to_line(size_t line);
    void refresh_outline();
    bool has_outline() const noexcept;
    void start_pdf_outline();
    void finish_pdf_outline();
    void toggle_fullscreen();
    void choose_highlight();
    void highlight(unsigned color, bool erase);
    void show_find();
    void close_find();
    void clear_find();
    void queue_find();
    void start_find();
    void finish_find();
    void finish_pdf_find();
    void select_pdf_match(size_t index);
    RECT find_toolbar_item(unsigned item) const noexcept;
    void navigate_find(int step);
    void select_match(size_t index);
    void sync_find_view();
    void find_status(std::wstring status, bool navigable = false);
    void schedule_find_paint();
    void toggle_history();
    void toggle_archived();
    void refresh_history(std::optional<tv::RecentFiles> files = {});
    void finish_history();
    void cancel_history();
    void show_history_rows(std::vector<HistoryRow> rows, const fs::path& select);
    void enable_archive_button();
    void fit_history_rows();
    void open_history_file(int row);
    void archive_history_file();
    void finish_archive();
    bool create_pdf_view();
    void switch_pdf_toolbar(bool pdf);
    bool pdf_command(int id);
    void update_pdf_buttons();
    std::wstring pdf_page_label() const;

    HINSTANCE instance_;
    HWND hwnd_{}, open_{}, edit_{}, sourceButton_{}, previewButton_{}, options_{}, bigger_{}, smaller_{}, wrapButton_{};
    HWND outlineButton_{}, highlightButton_{}, outline_{}, fullscreenButton_{};
    HWND findButton_{}, findEdit_{}, findPrev_{}, findNext_{}, findCase_{}, reloadButton_{};
    HWND historyButton_{}, historyList_{}, archiveButton_{}, archivedButton_{};
    RECT historyArea_{}, historyGrip_{}, outlineGrip_{};
    ui::DetailImages historyRowSize_;
    std::vector<HistoryRow> historyRows_;
    std::shared_ptr<HistoryJob> historyJob_;
    std::shared_ptr<ArchiveJob> archiveJob_;
    int historyWidth_ = 296, outlineWidth_ = defaultOutlineWidth, panelDragOffset_{};
    PanelGrip draggingPanel_ = PanelGrip::none;
    bool historyOpen_{}, closeAfterArchive_{};
    bool viewingArchived_{}, historyError_{};
    ui::Context ui_;
    ui::ToolbarLayout toolbar_, pdfToolbar_;
    tv::Canvas canvas_;
    tv::SourceView source_;
    tv::PdfView pdfView_;
    std::shared_ptr<const tv::PdfDocument> pdf_;
    HWND pdfPrev_{}, pdfNext_{}, pdfNumber_{}, fitPage_{}, fitWidth_{}, fitHeight_{}, actual_{}, single_{}, facing_{},
         continuousButton_{};
    std::shared_ptr<PdfOutlineJob> pdfOutlineJob_;
    std::optional<std::vector<tv::PdfBookmark>> pdfOutline_;
    bool defaultPdfFacing_{};
    bool defaultPdfContinuous_{};
    bool fullscreen_{};
    WINDOWPLACEMENT windowedPlacement_{sizeof(WINDOWPLACEMENT)};
    LONG_PTR windowedStyle_{};
    tv::PdfFit defaultPdfFit_ = tv::PdfFit::page;
    ui::Theme theme_;
    fs::path path_;
    tv::FileState fileState_;
    tv::FileWatch watch_;
    std::wstring status_ = L"파일을 열거나 여기에 끌어 놓으세요.";
    std::shared_ptr<Job> job_;
    std::shared_ptr<const tv::Document> document_;
    std::shared_ptr<FindJob> findJob_;
    std::optional<tv::FindIndex> findIndex_;
    std::optional<tv::FindMatch> activeMatch_;
    std::wstring findStatus_;
    size_t activeIndex_{};
    std::optional<size_t> pdfActiveMatch_;
    uint32_t pdfFindStart_{};
    int pendingFindStep_{};
    bool findOpen_{}, findMatchCase_{}, findPreview_{}, findPaintPending_{};
    const tv::SyntaxProfile* syntax_{};
    std::string sourceText_, selectedLexer_;
    std::vector<std::string> lexers_;
    unsigned encoding_{}, defaultEncoding_{};
    int zoom_{};
    tv::ZoomSave zoomSave_;
    size_t pendingLine_{};
    bool preview_{};
    bool preferSource_{};
    bool sourceLoaded_{};
    bool showingSource_{};
    bool wrap_{};
    bool smoothScroll_ = tv::smooth_scroll();
    bool outlineOpen_{};
    bool hasOutline_{};
    bool reloading_{};
    bool externallyChanged_{};
};

bool Viewer::create(int show) {
    const auto points = ui::read_setting(settings, L"TextPoints", defaultTextPoints);
    if (points >= 6 && points <= 24) zoom_ = static_cast<int>(points) - defaultTextPoints;
    defaultEncoding_ = ui::read_setting(settings, L"Encoding", 0);
    if (std::none_of(std::begin(encodings), std::end(encodings),
                     [&](const auto& item) { return item.page == defaultEncoding_; })) defaultEncoding_ = 0;
    preferSource_ = ui::read_setting(settings, L"PreferSource", 0) != 0;
    wrap_ = tv::word_wrap();
    canvas_.set_smooth_scroll(smoothScroll_);
    pdfView_.set_smooth_scroll(smoothScroll_);
    outlineWidth_ = static_cast<int>(std::clamp<DWORD>(ui::read_setting(settings, L"OutlineWidth", defaultOutlineWidth),
                                                     minimumOutlineWidth, maximumOutlineWidth));
    wchar_t lexer[128]{};
    if (ui::read_setting_text(settings, L"Lexer", lexer, sizeof(lexer))) {
        const std::wstring_view name(lexer);
        if (std::all_of(name.begin(), name.end(), [](wchar_t c) { return c > 0 && c < 128; }))
            for (const auto c : name) selectedLexer_.push_back(static_cast<char>(c));
    }
    WNDCLASSW wc{};
    wc.hInstance = instance_;
    wc.lpfnWndProc = procedure;
    wc.lpszClassName = windowClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(101));
    wc.style = CS_DBLCLKS;
    if (!RegisterClassW(&wc)) return false;
    const auto dpi = GetDpiForSystem();
    hwnd_ = CreateWindowExW(0, windowClass, appName, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                            CW_USEDEFAULT, CW_USEDEFAULT, ui::scale(960, dpi), ui::scale(670, dpi),
                            nullptr, nullptr, instance_, this);
    if (!hwnd_) return false;
    ui::show_window(hwnd_, settings, show);
    return true;
}

HWND Viewer::button(int id, const wchar_t* label, ui::ToolIcon icon, ui::ToolLabel layout, DWORD style) const {
    auto control = CreateWindowExW(0, L"BUTTON", label, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style,
                                  0, 0, 0, 0, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                  instance_, nullptr);
    if (control && !ui::style_tool_button(control, ui_, icon, layout)) {
        DestroyWindow(control);
        return nullptr;
    }
    return control;
}

void Viewer::appearance(UINT dpi) {
    if (!ui_.update_resources(dpi, theme_)) return;
    ui_.apply_window_theme(hwnd_);
    for (const auto control : {open_, edit_, sourceButton_, previewButton_, options_, bigger_, smaller_, wrapButton_,
                               outlineButton_, highlightButton_, findButton_, findEdit_, findPrev_, findNext_,
                               findCase_, reloadButton_, historyButton_, historyList_, archiveButton_, archivedButton_,
                               pdfPrev_, pdfNext_, pdfNumber_, fitPage_, fitWidth_, fitHeight_, actual_,
                               single_, facing_, continuousButton_, fullscreenButton_}) {
        if (!control) continue;
        ui_.set_font(control);
        InvalidateRect(control, nullptr, FALSE);
    }
    canvas_.appearance(preview_text_size());
    source_.appearance();
    if (pdf_) pdfView_.appearance();
    if (outline_) {
        ui_.set_font(outline_);
        ui::style_tree(ui_, outline_);
    }
    if (historyList_) {
        (void)ui::style_list(ui_, historyList_);
        (void)historyRowSize_.reset(historyList_, dpi, ui::summary_row_height);
    }
    ui_.release_previous_fonts();
    InvalidateRect(hwnd_, nullptr, TRUE);
}

void Viewer::layout(bool placeToolbar) {
    RECT rect{};
    GetClientRect(hwnd_, &rect);
    const auto width = ui_.dip(rect.right);
    const auto height = ui_.dip(rect.bottom);
    constexpr int toolbar = ui::metrics::toolbarRow;
    constexpr int top = (toolbar - ui::metrics::toolbarButton) / 2;
    constexpr int bottom = top + ui::metrics::toolbarButton;
    const int status = fullscreen_ ? 0 : ui::metrics::detailsHeader;
    const int fieldWidth = std::clamp(width - 204, 76, 178);
    const auto find = findOpen_ ? ui::ToolbarLayout::Group{{findCase_, 28}, {findEdit_, fieldWidth, {28, 5, 6, 5}},
             {findPrev_, 28}, {findNext_, 28}, {nullptr, pdf_ ? 88 : 58}} : ui::ToolbarLayout::Group{};
    if (!fullscreen_) ui::place(open_, ui_.rect(8, top, 36, bottom));
    if (placeToolbar && !fullscreen_ && pdf_) {
        pdfToolbar_.place(ui_.rect(40, top, width - 110, bottom),
                          {{{pdfPrev_, 28}, {pdfNumber_, defaultPdfFacing_ ? 124 : 94}, {pdfNext_, 28}},
                           {{fitPage_, 28}, {fitWidth_, 28}, {fitHeight_, 28}, {actual_, 28}},
                           {{smaller_, 28}, {bigger_, 28}},
                           {{single_, 28}, {facing_, 28}, {continuousButton_, 28}},
                           {{outlineButton_, 28}, {findButton_, 28}, {highlightButton_, 34}, {fullscreenButton_, 28}}, find},
                          ui_.px(8), ui_.px(width - 8));
    } else if (placeToolbar && !fullscreen_) {
        toolbar_.place(ui_.rect(40, top, width - 110, bottom),
                       {{{edit_, 58}, {sourceButton_, 57}, {previewButton_, 57}}, {{smaller_, 28}, {bigger_, 28}},
                        {{wrapButton_, 119}}, {{outlineButton_, 28}, {highlightButton_, 34}, {findButton_, 28}},
                        find, {{fullscreenButton_, 28}}},
                       ui_.px(8), ui_.px(width - 8));
    }
    if (!fullscreen_) {
        ui::place(reloadButton_, ui_.rect(width - 106, top, width - 78, bottom));
        ui::place(historyButton_, ui_.rect(width - 74, top, width - 46, bottom));
        ui::place(options_, ui_.rect(width - 42, top, width - 8, bottom));
    }
    const int contentTop = fullscreen_ ? 0 : toolbar * static_cast<int>((pdf_ ? pdfToolbar_ : toolbar_).rows());
    historyArea_ = historyGrip_ = outlineGrip_ = {};
    if (width > 0 && height > contentTop + status) {
        int contentRight = width;
        if (historyOpen_ && !fullscreen_) {
            const int historyWidth = std::clamp(historyWidth_, 192, std::max(192, width - minimumDocumentWidth));
            contentRight -= historyWidth + panelGripWidth;
            historyGrip_ = ui_.rect(contentRight, contentTop, contentRight + panelGripWidth, height - status);
            historyArea_ = ui_.rect(contentRight + panelGripWidth, contentTop, width, height - status);
            ui::place(historyList_, ui_.rect(contentRight + panelGripWidth, contentTop + toolbar, width - 8, height - status));
            fit_history_rows();
        }
        const int outlineWidth = std::min(outlineWidth_, outline_width_limit(contentRight));
        const bool showOutline = !fullscreen_ && outline_ && outlineOpen_ && has_outline() && outlineWidth > 0;
        const int contentLeft = showOutline ? outlineWidth + panelGripWidth : 0;
        if (outline_) {
            if (showOutline) {
                ui::place(outline_, ui_.rect(0, contentTop, outlineWidth, height - status));
                outlineGrip_ = ui_.rect(outlineWidth, contentTop, contentLeft, height - status);
            }
            ShowWindow(outline_, showOutline ? SW_SHOWNA : SW_HIDE);
        }
        const auto area = fullscreen_ ? rect : ui_.rect(contentLeft, contentTop, contentRight, height - status);
        ui::place(canvas_.hwnd(), area);
        if (source_.hwnd()) ui::place(source_.hwnd(), area);
        if (pdf_) ui::place(pdfView_.hwnd(), area);
    }
    schedule_find_paint();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Viewer::show_status(std::wstring status) {
    status_ = std::move(status);
    if (fullscreen_) return;
    RECT rect{};
    GetClientRect(hwnd_, &rect);
    rect.top = rect.bottom - ui_.px(ui::metrics::detailsHeader);
    InvalidateRect(hwnd_, &rect, FALSE);
}

void Viewer::update_status() {
    if (pdf_) {
        auto status = L"PDF   ·   " + pdf_page_label() + L" 페이지";
        if (const auto percent = pdfView_.percent()) status += L"   ·   " + std::to_wstring(percent) + L"%";
        if (pdfView_.pending()) status += L"   ·   페이지 준비 중…";
        if (const auto notice = pdfView_.text_notice()) { status += L"   ·   "; status += notice; }
        if (pdfView_.failed()) status += L"   ·   페이지를 표시할 수 없습니다";
        if (externallyChanged_) status += L"   ·   파일이 변경됨 (F5 새로고침)";
        show_status(std::move(status));
        return;
    }
    const auto& doc = *document_;
    std::wstring status(tv::name(doc.format));
    if (!preview_) {
        if (selectedLexer_ == "null") status = L"일반 텍스트";
        else if (!selectedLexer_.empty()) {
            const auto* manual = tv::default_syntax(selectedLexer_);
            status = manual ? manual->title : std::wstring(selectedLexer_.begin(), selectedLexer_.end());
        } else if (syntax_) status = syntax_->title;
    }
    status += L"   ·   " + doc.encoding + L"   ·   원본 " + std::to_wstring(doc.starts.size()) + L"줄";
    if (zoom_)
        status += L"   ·   " + std::to_wstring(MulDiv(defaultTextPoints + zoom_, 100, defaultTextPoints)) + L"%";
    if (!doc.previewError.empty()) status += L"   ·   보기 오류  " + doc.previewError;
    if (externallyChanged_) status += L"   ·   파일이 변경됨 (F5 새로고침)";
    show_status(std::move(status));
}

void Viewer::cancel() {
    KillTimer(hwnd_, loadTimer);
    if (job_) job_->cancellation.request_stop();
    job_.reset();
}

void Viewer::open(fs::path path, std::optional<unsigned> encoding, size_t line, bool reload) {
    if (path.empty()) return;
    cancel();
    pendingLine_ = line;
    reloading_ = reload;
    if (!reload) {
        clear_find();
        if (findOpen_) find_status(L"파일을 읽는 중…");
        remember_position();
        if (pdf_) {
            pdf_.reset();
            pdfOutlineJob_.reset();
            pdfOutline_.reset();
            KillTimer(hwnd_, pdfOutlineTimer);
            pdfView_.display({}, 0, tv::PdfFit::page);
            ShowWindow(pdfView_.hwnd(), SW_HIDE);
            switch_pdf_toolbar(false);
        }
        KillTimer(hwnd_, watchTimer);
        watch_ = {};
        externallyChanged_ = false;
        path_ = fs::absolute(path).lexically_normal();
        EnableWindow(reloadButton_, TRUE);
        encoding_ = encoding.value_or(defaultEncoding_);
        syntax_ = nullptr;
        sourceText_.clear();
        if (source_.hwnd()) {
            ShowWindow(source_.hwnd(), SW_HIDE);
            if (sourceLoaded_) source_.set_document({}, 0);
        }
        sourceLoaded_ = showingSource_ = false;
        canvas_.set_text_size(preview_text_size());
        ShowWindow(canvas_.hwnd(), SW_SHOWNA);
        canvas_.display(nullptr, false);
        canvas_.set_marks({});
        document_.reset();
        hasOutline_ = false;
        refresh_outline();
        sync_view_buttons(false);
        const auto title = path_.filename().wstring() + L" — " + appName;
        SetWindowTextW(hwnd_, title.c_str());
    }
    start_loading();
}

void Viewer::start_loading(std::unique_ptr<PdfPassword> password) {
    show_status(reloading_ ? L"새로고침 중…" : tv::is_pdf(path_) ? L"PDF 준비 중… 처음 열 때 엔진을 다운로드합니다." : L"파일을 읽는 중…");
    try {
        auto job = std::make_shared<Job>();
        std::thread([job, path = path_, encoding = encoding_, reload = reloading_,
                     password = std::move(password)]() mutable {
            try {
                job->watch.start(path);
                if (tv::is_pdf(path)) {
                    job->pdf = tv::open_pdf(path, password ? password->utf8 : nullptr);
                    password.reset();
                } else {
                    auto doc = tv::load(path, encoding, true, job->cancellation.get_token());
                    if (!job->cancellation.stop_requested()) {
                        job->syntax = tv::detect_syntax(path.filename().wstring(), doc.text);
                        if (job->syntax) job->utf8 = tv::source_utf8(doc.text);
                        job->document.emplace(std::move(doc));
                    }
                }
                if (!job->cancellation.stop_requested()) {
                    job->fileState = tv::read_file_state(path);
                    if (!reload && !job->cancellation.stop_requested()) {
                        try { job->history = tv::remember_recent_file(path); } catch (...) {}
                    }
                }
            } catch (const tv::PdfPasswordError&) {
                job->passwordRequired = true;
                job->passwordRejected = bool(password);
            } catch (const std::exception& error) {
                try {
                    const std::string_view message(error.what());
                    job->error.assign(message.begin(), message.end());
                } catch (...) {}
            }
            password.reset();
            job->ready.store(true, std::memory_order_release);
        }).detach();
        job_ = std::move(job);
        SetTimer(hwnd_, loadTimer, 16, nullptr);
    } catch (...) {
        show_status(L"파일을 여는 작업을 시작할 수 없습니다.");
    }
}

void Viewer::finish_loading() {
    if (!job_ || !job_->ready.load(std::memory_order_acquire)) return;
    KillTimer(hwnd_, loadTimer);
    if (job_->passwordRequired) {
        const auto locked = job_;
        // The modal dialog runs a nested message loop that can deliver a queued timer message.
        locked->ready.store(false, std::memory_order_relaxed);
        struct PasswordInput {
            wchar_t text[1024]{};
            ~PasswordInput() { SecureZeroMemory(text, sizeof(text)); }
        } input;
        const auto result = ui::prompt_password(hwnd_, theme_, L"PDF 암호",
            locked->passwordRejected ? L"암호가 틀렸습니다. 다시 입력하세요." : L"문서 열기 암호를 입력하세요.",
            input.text, static_cast<int>(std::size(input.text)));
        if (job_ != locked) return;
        job_.reset();
        if (result == IDOK) {
            auto password = std::make_unique<PdfPassword>();
            if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, input.text, -1, password->utf8,
                                    static_cast<int>(std::size(password->utf8)), nullptr, nullptr)) {
                start_loading(std::move(password));
                return;
            }
            show_status(L"PDF 암호를 읽을 수 없습니다. F5로 다시 시도하세요.");
        } else {
            show_status(result == IDCANCEL ? L"PDF 열기를 취소했습니다. F5로 다시 시도하세요."
                                           : L"PDF 암호 입력 창을 열 수 없습니다.");
        }
        if (findOpen_ && !pdf_) find_status(L"파일을 열어 주세요");
        return;
    }
    auto job = std::move(job_);
    if (!job->document && !job->pdf) {
        show_status((reloading_ ? L"새로고침 실패 (F5로 재시도)  " : L"파일을 열 수 없습니다.  ") + job->error);
        if (findOpen_ && !document_ && !pdf_) find_status(L"파일을 열어 주세요");
        return;
    }
    const bool wasPreview = preview_;
    const auto savedLine = reloading_ && (document_ || pdf_) ? visible_line() : job->fileState.line;
    const auto requested = pendingLine_ ? pendingLine_ : savedLine;
    clear_find();
    if (job->pdf) {
        if (!create_pdf_view()) {
            show_status(L"PDF 보기 창을 만들 수 없습니다.");
            return;
        }
        const auto fit = reloading_ && pdf_ ? pdfView_.fit() : defaultPdfFit_;
        const auto facing = reloading_ && pdf_ ? pdfView_.facing() : defaultPdfFacing_;
        fileState_ = std::move(job->fileState);
        pdf_ = std::move(job->pdf);
        pdfOutlineJob_.reset();
        pdfOutline_.reset();
        KillTimer(hwnd_, pdfOutlineTimer);
        watch_ = std::move(job->watch);
        SetTimer(hwnd_, watchTimer, 600, nullptr);
        externallyChanged_ = false;
        switch_pdf_toolbar(true);
        refresh_outline();
        pdfView_.display(pdf_, requested, fit, facing);
        pdfView_.set_marks(tv::pdf_highlights(fileState_));
        pdfView_.set_continuous(defaultPdfContinuous_);
        ShowWindow(canvas_.hwnd(), SW_HIDE);
        ShowWindow(pdfView_.hwnd(), SW_SHOWNA);
        if (findOpen_) queue_find();
        else if (!historyOpen_ || GetFocus() != historyList_) SetFocus(pdfView_.hwnd());
        update_pdf_buttons();
        if (historyOpen_ && !viewingArchived_ && job->history) refresh_history(std::move(job->history));
        return;
    }
    if (reloading_) {
        canvas_.display(nullptr, false);
        sourceLoaded_ = false;
    }
    document_ = std::make_shared<tv::Document>(std::move(*job->document));
    fileState_ = std::move(job->fileState);
    canvas_.set_marks(fileState_.marks);
    watch_ = std::move(job->watch);
    SetTimer(hwnd_, watchTimer, 600, nullptr);
    externallyChanged_ = false;
    syntax_ = job->syntax;
    sourceText_ = std::move(job->utf8);
    const bool canPreview = tv::has_preview(document_->format) && document_->previewError.empty();
    preview_ = canPreview && !pendingLine_ && (reloading_ ? wasPreview : document_->extension == L".epub" || !preferSource_);
    findPreview_ = preview_;
    hasOutline_ = (document_->format == tv::Format::markdown || document_->format == tv::Format::epub) && std::any_of(document_->preview.rows.begin(),
        document_->preview.rows.end(), [](const auto& row) { return row.heading != 0; });
    refresh_outline();
    sync_view_buttons(canPreview);
    const auto target = std::min(requested, document_->starts.size());
    display(target > 1 ? target : 0);
    if (pendingLine_ && showingSource_) {
        source_.focus_line(target);
        SetFocus(source_.hwnd());
    }
    update_status();
    if (historyOpen_ && !viewingArchived_ && job->history) refresh_history(std::move(job->history));
    if (findOpen_) queue_find();
}

size_t Viewer::visible_line() const {
    if (pdf_) return pdfView_.page();
    return showingSource_ ? source_.first_line() : canvas_.first_line();
}

void Viewer::display(size_t sourceLine) {
    const auto focus = GetFocus();
    const bool keepFocus = focus == canvas_.hwnd() || (source_.hwnd() && focus == source_.hwnd());
    const bool needsSource = document_ && !preview_ && (syntax_ || !selectedLexer_.empty());
    if (needsSource && (source_.hwnd() || source_.create(hwnd_, instance_))) {
        tv::set_source_smooth_scroll(source_.hwnd(), smoothScroll_);
        const auto* chosen = selectedLexer_.empty() ? syntax_ : tv::default_syntax(selectedLexer_);
        const char* language = selectedLexer_ == "null" ? "" :
            !selectedLexer_.empty() ? selectedLexer_.c_str() : syntax_->lexer;
        if (!sourceLoaded_) {
            if (sourceText_.empty()) sourceText_ = tv::source_utf8(document_->text);
            source_.set_document(sourceText_, document_->starts.size());
            source_.set_marks(fileState_.marks);
            std::string().swap(sourceText_);
            sourceLoaded_ = true;
        }
        source_.set_syntax(chosen, language);
        source_.appearance();
        source_.set_zoom(zoom_);
        layout();
        source_.set_wrap(wrap_);
        ShowWindow(canvas_.hwnd(), SW_HIDE);
        ShowWindow(source_.hwnd(), SW_SHOWNA);
        source_.go_to_line(sourceLine);
        if (keepFocus) SetFocus(source_.hwnd());
        showingSource_ = true;
        sync_find_view();
        return;
    }
    if (source_.hwnd()) ShowWindow(source_.hwnd(), SW_HIDE);
    layout();
    canvas_.set_text_size(preview_text_size());
    canvas_.display(document_ ? &*document_ : nullptr, preview_, sourceLine);
    ShowWindow(canvas_.hwnd(), SW_SHOWNA);
    if (keepFocus) SetFocus(canvas_.hwnd());
    showingSource_ = false;
    sync_find_view();
}

int Viewer::preview_text_size() const noexcept {
    return MulDiv(defaultTextPoints + zoom_, 4, 3);
}

void Viewer::set_zoom(int points) {
    points = std::clamp(points, minimumZoom, maximumZoom);
    if (zoom_ == points) return;
    zoom_ = points;
    zoomSave_.schedule(hwnd_, settings, defaultTextPoints + zoom_);
    if (showingSource_) source_.set_zoom(zoom_);
    else canvas_.set_text_size(preview_text_size());
    schedule_find_paint();
    EnableWindow(smaller_, zoom_ > minimumZoom);
    EnableWindow(bigger_, zoom_ < maximumZoom);
    if (document_) update_status();
}

void Viewer::sync_view_buttons(bool canPreview) {
    EnableWindow(edit_, document_ && document_->extension != L".epub");
    EnableWindow(sourceButton_, document_ != nullptr);
    EnableWindow(previewButton_, canPreview);
    Button_SetCheck(sourceButton_, document_ && !preview_ ? BST_CHECKED : BST_UNCHECKED);
    Button_SetCheck(previewButton_, document_ && preview_ ? BST_CHECKED : BST_UNCHECKED);
    EnableWindow(outlineButton_, hasOutline_);
    Button_SetCheck(outlineButton_, hasOutline_ && outlineOpen_ ? BST_CHECKED : BST_UNCHECKED);
    EnableWindow(highlightButton_, document_ != nullptr);
}

void Viewer::remember_position() noexcept {
    if (!document_ && !pdf_) return;
    try {
        tv::save_read_position(path_, static_cast<uint32_t>(visible_line()));
    } catch (...) {}
}

void Viewer::jump_to_line(size_t line) {
    if (!document_) return;
    preview_ = false;
    sync_view_buttons(tv::has_preview(document_->format) && document_->previewError.empty());
    line = std::clamp<size_t>(line, 1, document_->starts.size());
    display(line);
    if (showingSource_) source_.focus_line(line);
    SetFocus(showingSource_ ? source_.hwnd() : canvas_.hwnd());
    update_status();
}

void Viewer::refresh_outline() {
    const auto available = has_outline();
    EnableWindow(outlineButton_, available);
    Button_SetCheck(outlineButton_, available && outlineOpen_ ? BST_CHECKED : BST_UNCHECKED);
    if (available && outlineOpen_ && !outline_) {
        outline_ = CreateWindowExW(0, WC_TREEVIEWW, L"문서 목차",
            WS_CHILD | WS_TABSTOP | TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS | WS_CLIPSIBLINGS,
            0, 0, 0, 0, hwnd_, nullptr, instance_, nullptr);
        if (outline_) {
            ui_.set_font(outline_);
            ui::style_tree(ui_, outline_);
        }
    }
    if (!outline_ || !available || !outlineOpen_) { layout(); return; }
    const bool visible = IsWindowVisible(outline_) != FALSE;
    if (visible) SendMessageW(outline_, WM_SETREDRAW, FALSE, 0);
    TreeView_DeleteAllItems(outline_);
    if (pdf_) {
        if (!pdfOutline_) start_pdf_outline();
        std::array<HTREEITEM, 64> parents{};
        if (pdfOutline_ && !pdfOutline_->empty()) {
            for (const auto& bookmark : *pdfOutline_) {
                TVINSERTSTRUCTW insert{};
                insert.hParent = bookmark.depth ? parents[bookmark.depth - 1] : TVI_ROOT;
                insert.hInsertAfter = TVI_LAST;
                insert.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_STATE;
                insert.item.pszText = const_cast<wchar_t*>(bookmark.title.c_str());
                insert.item.lParam = bookmark.page;
                insert.item.stateMask = TVIS_EXPANDED;
                insert.item.state = bookmark.depth == 0 ? TVIS_EXPANDED : 0;
                parents[bookmark.depth] = TreeView_InsertItem(outline_, &insert);
            }
        } else {
            std::wstring label = pdfOutline_ ? L"목차를 읽을 수 없습니다." : L"목차를 불러오는 중…";
            TVINSERTSTRUCTW insert{};
            insert.hParent = TVI_ROOT;
            insert.hInsertAfter = TVI_LAST;
            insert.item.mask = TVIF_TEXT;
            insert.item.pszText = label.data();
            TreeView_InsertItem(outline_, &insert);
        }
    } else {
        std::array<HTREEITEM, 7> parents{};
        const auto& rows = document_->preview.rows;
        for (size_t i = 0; i < rows.size(); ++i) {
            const auto& row = rows[i];
            if (!row.heading) continue;
            const auto depth = std::min<size_t>(row.heading, parents.size() - 1);
            auto ancestor = depth - 1;
            while (ancestor && !parents[ancestor]) --ancestor;
            std::wstring label;
            for (const auto& cell : row.cells)
                for (const auto& run : cell) label += run.text;
            if (label.empty()) label = L"줄 " + std::to_wstring(row.line);
            TVINSERTSTRUCTW insert{};
            insert.hParent = parents[ancestor] ? parents[ancestor] : TVI_ROOT;
            insert.hInsertAfter = TVI_LAST;
            insert.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_STATE;
            insert.item.pszText = label.data();
            insert.item.lParam = static_cast<LPARAM>(i);
            insert.item.stateMask = TVIS_EXPANDED;
            insert.item.state = row.heading <= 2 ? TVIS_EXPANDED : 0;
            parents[depth] = TreeView_InsertItem(outline_, &insert);
            std::fill(parents.begin() + depth + 1, parents.end(), nullptr);
        }
    }
    if (visible) SendMessageW(outline_, WM_SETREDRAW, TRUE, 0);
    layout();
    InvalidateRect(outline_, nullptr, FALSE);
}

bool Viewer::has_outline() const noexcept {
    return pdf_ ? tv::has_pdf_outline(*pdf_) : hasOutline_;
}

void Viewer::start_pdf_outline() {
    if (pdfOutlineJob_) return;
    if (!SetTimer(hwnd_, pdfOutlineTimer, 16, nullptr)) { pdfOutline_.emplace(); return; }
    try {
        auto job = std::make_shared<PdfOutlineJob>();
        std::thread([job, pdf = pdf_] {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            try { job->bookmarks = tv::read_pdf_outline(*pdf); } catch (...) {}
            job->ready.store(true, std::memory_order_release);
        }).detach();
        pdfOutlineJob_ = std::move(job);
    } catch (...) {
        KillTimer(hwnd_, pdfOutlineTimer);
        pdfOutline_.emplace();
    }
}

void Viewer::finish_pdf_outline() {
    if (!pdfOutlineJob_ || !pdfOutlineJob_->ready.load(std::memory_order_acquire)) return;
    KillTimer(hwnd_, pdfOutlineTimer);
    const auto job = std::move(pdfOutlineJob_);
    pdfOutline_ = std::move(job->bookmarks);
    if (outlineOpen_) refresh_outline();
}

void Viewer::fit_history_rows() {
    if (IsRectEmpty(&historyArea_)) return;
    RECT client{};
    GetClientRect(historyList_, &client);
    if (client.right <= 0) return;
    if (ListView_GetColumnWidth(historyList_, 0) != client.right)
        ListView_SetColumnWidth(historyList_, 0, client.right);
    GetClientRect(historyList_, &client);
    POINT right{client.right, 0};
    MapWindowPoints(historyList_, hwnd_, &right, 1);
    constexpr int buttonTop = (ui::metrics::toolbarRow - ui::metrics::toolbarButton) / 2;
    const auto top = historyArea_.top + ui_.px(buttonTop);
    const auto bottom = top + ui_.px(ui::metrics::toolbarButton);
    ui::place(archiveButton_, {right.x - ui_.px(168), top, right.x - ui_.px(104), bottom});
    ui::place(archivedButton_, {right.x - ui_.px(100), top, right.x, bottom});
}

void Viewer::choose_highlight() {
    const auto menu = CreatePopupMenu();
    if (!menu) return;
    constexpr const wchar_t* colors[]{L"노란색", L"초록색", L"분홍색", L"하늘색"};
    for (unsigned i = 0; i < std::size(colors); ++i)
        AppendMenuW(menu, MF_STRING | (i == fileState_.color ? MF_CHECKED : 0), firstHighlight + i, colors[i]);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, applyHighlight, L"현재 색으로 강조 (Ctrl+Shift+H)");
    AppendMenuW(menu, MF_STRING, eraseHighlight, L"선택한 범위의 강조 지우기");
    RECT bounds{};
    GetWindowRect(highlightButton_, &bounds);
    const auto selection = ui::track_popup_menu(ui_, menu, TPM_LEFTALIGN, bounds.left, bounds.bottom, hwnd_);
    DestroyMenu(menu);
    if (selection) command(selection);
}

void Viewer::highlight(unsigned color, bool erase) {
    if (pdf_) {
        try {
            const auto selection = pdfView_.selection_marks(color);
            if (selection.empty() && erase) { show_status(L"강조를 지울 텍스트를 먼저 선택하세요."); return; }
            fileState_ = tv::save_pdf_highlights(path_, color, selection, erase);
            pdfView_.set_marks(tv::pdf_highlights(fileState_));
            pdfView_.clear_selection();
            if (selection.empty()) show_status(L"강조 색을 저장했습니다. 텍스트 선택 후 Ctrl+Shift+H로 적용하세요.");
            else update_status();
        } catch (...) { show_status(L"강조를 저장할 수 없습니다."); }
        return;
    }
    if (!document_) return;
    const auto range = showingSource_ ? source_.selection() : canvas_.selection();
    if (erase && !range) { show_status(L"강조를 지울 텍스트를 먼저 선택하세요."); return; }
    try {
        auto saved = tv::save_highlights(path_, color, range ? &*range : nullptr, preview_, erase);
        fileState_ = std::move(saved);
        canvas_.set_marks(fileState_.marks);
        if (sourceLoaded_) source_.set_marks(fileState_.marks);
        if (range) {
            if (showingSource_) source_.clear_selection();
            else canvas_.clear_selection();
            update_status();
        }
        else show_status(L"강조 색을 저장했습니다. 텍스트 선택 후 Ctrl+Shift+H로 적용하세요.");
    } catch (...) {
        show_status(L"강조를 저장할 수 없습니다.");
    }
}

void Viewer::show_find() {
    if (!findEdit_) {
        findEdit_ = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
            0, 0, 0, 0, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(findEdit)), instance_, nullptr);
        if (!findEdit_) return;
        findPrev_ = button(findPrevious, L"이전 일치 항목", ui::ToolIcon::previous, ui::ToolLabel::iconOnly);
        findNext_ = button(findNext, L"다음 일치 항목", ui::ToolIcon::next, ui::ToolLabel::iconOnly);
        findCase_ = button(matchCase, L"대소문자 구분", ui::ToolIcon::matchCase, ui::ToolLabel::iconOnly, BS_CHECKBOX);
        Edit_LimitText(findEdit_, 32767);
        Edit_SetCueBannerTextFocused(findEdit_, L"문서에서 찾기", TRUE);
        for (const auto control : {findEdit_, findPrev_, findNext_, findCase_})
            if (control) ui_.set_font(control);
        ui::add_tooltip(findPrev_, L"이전 일치 항목 (Shift+F3)");
        ui::add_tooltip(findNext_, L"다음 일치 항목 (F3)");
        ui::add_tooltip(findCase_, L"대소문자 구분");
    }
    if (!findOpen_) {
        findOpen_ = true;
        layout();
        for (const auto control : {findEdit_, findPrev_, findNext_, findCase_})
            if (control) ShowWindow(control, SW_SHOWNA);
        Button_SetCheck(findButton_, BST_CHECKED);
        queue_find();
    }
    SetFocus(findEdit_);
    Edit_SetSel(findEdit_, 0, -1);
}

void Viewer::close_find() {
    if (!findOpen_) return;
    findOpen_ = false;
    clear_find();
    SetFocus(pdf_ ? pdfView_.hwnd() : showingSource_ ? source_.hwnd() : canvas_.hwnd());
    for (const auto control : {findEdit_, findPrev_, findNext_, findCase_})
        if (control) ShowWindow(control, SW_HIDE);
    Button_SetCheck(findButton_, BST_UNCHECKED);
    layout();
}

void Viewer::find_status(std::wstring status, bool navigable) {
    findStatus_ = std::move(status);
    EnableWindow(findPrev_, navigable);
    EnableWindow(findNext_, navigable);
    if (findOpen_) {
        const auto count = find_toolbar_item(4);
        InvalidateRect(hwnd_, &count, FALSE);
    }
}

RECT Viewer::find_toolbar_item(unsigned item) const noexcept {
    return pdf_ ? pdfToolbar_.item(5, item) : toolbar_.item(4, item);
}

void Viewer::clear_find() {
    KillTimer(hwnd_, findDebounceTimer);
    KillTimer(hwnd_, findResultsTimer);
    if (findJob_) findJob_->cancellation.request_stop();
    findJob_.reset();
    if (findIndex_) {
        canvas_.set_find(nullptr);
        source_.paint_find(nullptr, nullptr);
        findIndex_.reset();
    }
    activeMatch_.reset();
    pdfActiveMatch_.reset();
    pdfView_.clear_matches();
    pendingFindStep_ = 0;
}

void Viewer::queue_find() {
    clear_find();
    findPreview_ = preview_;
    if (!document_ && !pdf_) {
        find_status(job_ ? L"파일을 읽는 중…" : L"파일을 열어 주세요");
    } else if (!GetWindowTextLengthW(findEdit_)) {
        find_status(L"");
    } else {
        find_status(L"검색 중…");
        if (!SetTimer(hwnd_, findDebounceTimer, 110, nullptr)) start_find();
    }
}

void Viewer::start_find() {
    KillTimer(hwnd_, findDebounceTimer);
    if (!findOpen_ || (!document_ && !pdf_) || findJob_) return;
    const auto length = GetWindowTextLengthW(findEdit_);
    if (!length) return;
    try {
        std::wstring text(static_cast<size_t>(length) + 1, L'\0');
        text.resize(GetWindowTextW(findEdit_, text.data(), length + 1));
        auto query = tv::TextQuery(std::move(text), findMatchCase_);
        auto job = std::make_shared<FindJob>();
        if (!SetTimer(hwnd_, findResultsTimer, 16, nullptr)) {
            find_status(L"검색을 시작할 수 없습니다");
            return;
        }
        if (pdf_) {
            pdfFindStart_ = static_cast<uint32_t>(pdfView_.page() - 1);
            std::thread([job, doc = pdf_, query = std::move(query)] {
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                try {
                    for (uint32_t page = 0; page < tv::pdf_pages(*doc) && !job->cancellation.stop_requested(); ++page) {
                        auto matches = tv::find_pdf_matches(*doc, page, query);
                        if (matches.empty()) continue;
                        const std::lock_guard lock(job->pdfMutex);
                        job->pdfMatches.insert(job->pdfMatches.end(), std::make_move_iterator(matches.begin()),
                                               std::make_move_iterator(matches.end()));
                    }
                    job->pdfSuccess = true;
                } catch (...) {}
                job->ready.store(true, std::memory_order_release);
            }).detach();
        } else std::thread([job, doc = document_, query = std::move(query), preview = findPreview_]() mutable {
            try {
                job->index.emplace(*doc, std::move(query), preview, job->cancellation.get_token());
            } catch (...) {}
            job->ready.store(true, std::memory_order_release);
        }).detach();
        findJob_ = std::move(job);
    } catch (...) {
        KillTimer(hwnd_, findResultsTimer);
        find_status(L"검색을 시작할 수 없습니다");
    }
}

void Viewer::finish_find() {
    if (pdf_) { finish_pdf_find(); return; }
    if (!findJob_ || !findJob_->ready.load(std::memory_order_acquire)) return;
    KillTimer(hwnd_, findResultsTimer);
    auto job = std::move(findJob_);
    findIndex_ = std::move(job->index);
    if (!findIndex_ || !findIndex_->count()) {
        find_status(findIndex_ ? L"일치 항목 없음" : L"검색할 수 없습니다");
        pendingFindStep_ = 0;
        return;
    }
    const auto row = showingSource_ ? source_.first_line() - 1 : canvas_.first_row();
    auto index = findIndex_->at_or_after(row);
    if (pendingFindStep_ < 0) index = index ? index - 1 : findIndex_->count() - 1;
    pendingFindStep_ = 0;
    select_match(index % findIndex_->count());
}

void Viewer::finish_pdf_find() {
    if (!findJob_) return;
    const bool done = findJob_->ready.load(std::memory_order_acquire);
    std::vector<tv::PdfMatch> batch;
    {
        const std::lock_guard lock(findJob_->pdfMutex);
        batch.swap(findJob_->pdfMatches);
    }
    if (done) {
        KillTimer(hwnd_, findResultsTimer);
        const auto succeeded = findJob_->pdfSuccess;
        findJob_.reset();
        if (!succeeded && batch.empty() && pdfView_.matches().empty()) {
            find_status(L"검색할 수 없습니다.");
            return;
        }
    }
    if (!done && batch.empty()) return;
    if (!batch.empty()) pdfView_.append_matches(std::move(batch));
    const auto& matches = pdfView_.matches();
    if (matches.empty()) { if (done) find_status(L"일치 항목 없음"); return; }
    if (!pdfActiveMatch_) {
        const auto at = std::lower_bound(matches.begin(), matches.end(), pdfFindStart_,
            [](const tv::PdfMatch& hit, uint32_t page) { return hit.page < page; });
        const auto index = static_cast<size_t>(at - matches.begin());
        if (pendingFindStep_ < 0 && (index || done)) select_pdf_match(index ? index - 1 : matches.size() - 1);
        else if (at != matches.end() || done || pendingFindStep_ > 0) select_pdf_match(index % matches.size());
    }
    if (pdfActiveMatch_) {
        auto status = std::to_wstring(*pdfActiveMatch_ + 1) + L" / " + std::to_wstring(matches.size());
        if (!done) status += L"+";
        find_status(std::move(status), true);
    } else find_status(std::to_wstring(matches.size()) + L"+", true);
}

void Viewer::select_pdf_match(size_t index) {
    pdfActiveMatch_ = index;
    pendingFindStep_ = 0;
    pdfView_.reveal_match(index, true);
    auto status = std::to_wstring(index + 1) + L" / " + std::to_wstring(pdfView_.matches().size());
    if (findJob_) status += L"+";
    find_status(std::move(status), true);
}

void Viewer::select_match(size_t index) {
    activeIndex_ = index;
    activeMatch_ = findIndex_->match(*document_, index);
    if (showingSource_) {
        source_.reveal_match(*activeMatch_, findIndex_->term_size());
        schedule_find_paint();
    } else {
        canvas_.set_find(&*findIndex_, activeMatch_);
        canvas_.reveal_match(*activeMatch_);
    }
    find_status(std::to_wstring(index + 1) + L" / " + std::to_wstring(findIndex_->count()), true);
}

void Viewer::navigate_find(int step) {
    if (!findOpen_) {
        show_find();
        if (GetWindowTextLengthW(findEdit_)) {
            pendingFindStep_ = step;
            start_find();
        }
    } else if (pdf_) {
        const auto count = pdfView_.matches().size();
        if (count) {
            const auto index = pdfActiveMatch_ ? *pdfActiveMatch_ : (step > 0 ? count - 1 : 0);
            select_pdf_match(step > 0 ? (index + 1) % count : (index ? index - 1 : count - 1));
        } else {
            pendingFindStep_ = step;
            start_find();
        }
    } else if (!findIndex_) {
        pendingFindStep_ = step;
        start_find();
    } else if (findIndex_->count()) {
        const auto count = findIndex_->count();
        select_match(step > 0 ? (activeIndex_ + 1) % count : (activeIndex_ ? activeIndex_ - 1 : count - 1));
    }
}

void Viewer::sync_find_view() {
    if (!findOpen_) return;
    if (findPreview_ != preview_) queue_find();
    else if (findIndex_ && findIndex_->count()) {
        canvas_.set_find(showingSource_ ? nullptr : &*findIndex_, showingSource_ ? std::nullopt : activeMatch_);
        if (showingSource_) schedule_find_paint();
        else source_.paint_find(nullptr, nullptr);
    }
}

void Viewer::schedule_find_paint() {
    if (showingSource_ && findIndex_ && findIndex_->count() && !findPaintPending_)
        findPaintPending_ = PostMessageW(hwnd_, repaintFind, 0, 0) != FALSE;
}

bool Viewer::route_document_key(const MSG& key) {
    if (key.message != WM_KEYDOWN) return false;
    if (fullscreen_ && key.wParam == VK_ESCAPE) {
        toggle_fullscreen();
        return true;
    }
    if (historyOpen_ && key.hwnd == historyList_ && key.wParam == VK_RETURN) {
        open_history_file(ListView_GetNextItem(historyList_, -1, LVNI_SELECTED));
        return true;
    }
    if (pdf_ && key.hwnd != historyList_ && (key.hwnd == hwnd_ || IsChild(hwnd_, key.hwnd))) {
        const bool pageControl = key.hwnd == hwnd_ || key.hwnd == pdfView_.hwnd() || key.hwnd == pdfPrev_ ||
                                 key.hwnd == pdfNext_ || key.hwnd == pdfNumber_;
        switch (key.wParam) {
        case VK_LEFT: if (pageControl) { pdfView_.step(-1); return true; } break;
        case VK_RIGHT: if (pageControl) { pdfView_.step(1); return true; } break;
        case 'C':
            if (key.hwnd != outline_ && key.hwnd != findEdit_ && GetKeyState(VK_CONTROL) < 0) {
                SendMessageW(pdfView_.hwnd(), WM_COPY, 0, 0);
                return true;
            }
            break;
        case VK_PRIOR: pdfView_.step(-1); return true;
        case VK_NEXT: pdfView_.step(1); return true;
        case VK_HOME: if (key.hwnd == pdfView_.hwnd()) { pdfView_.go_to(1); return true; } break;
        case VK_END: if (key.hwnd == pdfView_.hwnd()) { pdfView_.go_to(tv::pdf_pages(*pdf_)); return true; } break;
        }
    }
    if (!findOpen_) return false;
    if (key.wParam == VK_ESCAPE) close_find();
    else if (key.hwnd == findEdit_ && key.wParam == VK_RETURN) navigate_find(GetKeyState(VK_SHIFT) < 0 ? -1 : 1);
    else return false;
    return true;
}

void Viewer::toggle_history() {
    if (historyOpen_) {
        historyOpen_ = false;
        cancel_history();
        if (draggingPanel_ == PanelGrip::history) ReleaseCapture();
        if (GetFocus() == historyList_ || GetFocus() == archiveButton_ || GetFocus() == archivedButton_)
            SetFocus(historyButton_);
        ShowWindow(historyList_, SW_HIDE);
        ShowWindow(archiveButton_, SW_HIDE);
        ShowWindow(archivedButton_, SW_HIDE);
        ui::set_tool_button_active(historyButton_, false);
        layout();
        return;
    }
    if (!historyList_) {
        historyList_ = CreateWindowExW(0, WC_LISTVIEWW, L"최근에 연 파일",
            WS_CHILD | WS_TABSTOP | LVS_REPORT | LVS_NOCOLUMNHEADER | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_SHAREIMAGELISTS,
            0, 0, 0, 0, hwnd_, nullptr, instance_, nullptr);
        if (!historyList_) return;
        archiveButton_ = button(archiveHistory, L"보관", ui::ToolIcon::archive);
        archivedButton_ = button(showArchived, L"보관 항목", ui::ToolIcon::files, ui::ToolLabel::besideIcon, BS_CHECKBOX);
        if (!archiveButton_ || !archivedButton_) {
            DestroyWindow(historyList_);
            if (archiveButton_) DestroyWindow(archiveButton_);
            if (archivedButton_) DestroyWindow(archivedButton_);
            historyList_ = nullptr;
            archiveButton_ = archivedButton_ = nullptr;
            return;
        }
        ui_.set_font(historyList_);
        ui_.set_font(archiveButton_);
        ui_.set_font(archivedButton_);
        (void)ui::style_list(ui_, historyList_);
        (void)historyRowSize_.reset(historyList_, ui_.dpi(), ui::summary_row_height);
        ui::add_tooltip(archiveButton_, L"선택한 파일을 앱 Data 폴더에 복사");
        ui::add_tooltip(archivedButton_, L"보관 항목 보기 또는 최근 파일로 돌아가기");
        ListView_SetExtendedListViewStyle(historyList_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
        LVCOLUMNW column{};
        column.mask = LVCF_WIDTH;
        column.cx = 1;
        ListView_InsertColumn(historyList_, 0, &column);
        historyWidth_ = static_cast<int>(std::clamp<DWORD>(ui::read_setting(settings, L"HistoryWidth", 296), 192, 8192));
    }
    historyOpen_ = true;
    viewingArchived_ = false;
    SetWindowTextW(historyList_, L"최근에 연 파일");
    ui::set_tool_button_active(archivedButton_, false);
    show_history_rows({}, {});
    refresh_history();
    ui::set_tool_button_active(historyButton_, true);
    layout();
    ShowWindow(historyList_, SW_SHOWNA);
    ShowWindow(archiveButton_, SW_SHOWNA);
    ShowWindow(archivedButton_, SW_SHOWNA);
    SetFocus(historyList_);
}

void Viewer::toggle_archived() {
    if (!historyOpen_) return;
    viewingArchived_ = !viewingArchived_;
    SetWindowTextW(historyList_, viewingArchived_ ? L"보관 항목" : L"최근에 연 파일");
    ui::set_tool_button_active(archivedButton_, viewingArchived_);
    show_history_rows({}, {});
    refresh_history();
    InvalidateRect(hwnd_, &historyArea_, FALSE);
}

void Viewer::cancel_history() {
    KillTimer(hwnd_, historyTimer);
    if (historyJob_) historyJob_->cancellation.request_stop();
    historyJob_.reset();
}

void Viewer::refresh_history(std::optional<tv::RecentFiles> files) {
    cancel_history();
    historyError_ = false;
    try {
        auto job = std::make_shared<HistoryJob>();
        job->select = path_;
        if (!SetTimer(hwnd_, historyTimer, 24, nullptr))
            throw std::runtime_error("Could not start the history timer.");
        std::thread([job, archives = viewingArchived_, files = std::move(files)]() mutable {
            try {
                const auto stop = job->cancellation.get_token();
                auto entries = archives ? tv::read_archive_entries(stop)
                    : tv::history_details(files ? std::move(*files) : tv::read_recent_files(), stop);
                std::vector<HistoryRow> rows;
                rows.reserve(entries.size());
                for (auto& entry : entries) {
                    if (stop.stop_requested()) break;
                    auto title = entry.source.filename().wstring();
                    auto summary = history_summary(entry);
                    rows.push_back({std::move(entry), std::move(title), std::move(summary)});
                }
                job->rows = std::move(rows);
            } catch (...) {}
            job->ready.store(true, std::memory_order_release);
        }).detach();
        historyJob_ = std::move(job);
    } catch (...) {
        KillTimer(hwnd_, historyTimer);
        historyError_ = true;
    }
    InvalidateRect(historyList_, nullptr, FALSE);
}

void Viewer::finish_history() {
    if (!historyJob_ || !historyJob_->ready.load(std::memory_order_acquire)) return;
    KillTimer(hwnd_, historyTimer);
    const auto job = std::move(historyJob_);
    historyError_ = !job->rows;
    if (job->rows) show_history_rows(std::move(*job->rows), job->select);
    else InvalidateRect(historyList_, nullptr, FALSE);
}

void Viewer::enable_archive_button() {
    EnableWindow(archiveButton_, !viewingArchived_ && !archiveJob_ &&
                                 ListView_GetNextItem(historyList_, -1, LVNI_SELECTED) >= 0);
}

void Viewer::show_history_rows(std::vector<HistoryRow> rows, const fs::path& select) {
    SendMessageW(historyList_, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(historyList_);
    historyRows_ = std::move(rows);
    int selected = 0;
    for (size_t row = 0; row < historyRows_.size(); ++row) {
        auto& value = historyRows_[row];
        const auto& entry = value.file;
        const auto& path = viewingArchived_ ? entry.copy : entry.source;
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = static_cast<int>(row);
        item.pszText = value.title.data();
        ListView_InsertItem(historyList_, &item);
        if (path == select) selected = item.iItem;
    }
    if (!historyRows_.empty()) {
        ListView_SetItemState(historyList_, selected, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(historyList_, selected, FALSE);
    }
    enable_archive_button();
    SendMessageW(historyList_, WM_SETREDRAW, TRUE, 0);
    fit_history_rows();
    InvalidateRect(historyList_, nullptr, FALSE);
}

void Viewer::open_history_file(int row) {
    if (row < 0 || static_cast<size_t>(row) >= historyRows_.size()) return;
    const auto& entry = historyRows_[row].file;
    const auto& path = viewingArchived_ ? entry.copy : entry.source;
    if (path != path_ || (!document_ && !pdf_ && !job_)) open(path);
}

void Viewer::archive_history_file() {
    if (archiveJob_ || !historyOpen_ || viewingArchived_) return;
    const auto row = ListView_GetNextItem(historyList_, -1, LVNI_SELECTED);
    if (row < 0 || static_cast<size_t>(row) >= historyRows_.size()) return;
    auto job = std::make_shared<ArchiveJob>();
    if (!SetTimer(hwnd_, archiveTimer, 80, nullptr)) {
        show_status(L"파일 보관을 시작할 수 없습니다.");
        return;
    }
    try {
        std::thread([job, file = historyRows_[row].file.source] {
            try {
                job->destination = tv::archive_file(file);
            } catch (const std::system_error& error) {
                job->missing = error.code().value() == ERROR_FILE_NOT_FOUND || error.code().value() == ERROR_PATH_NOT_FOUND;
            } catch (...) {}
            job->ready.store(true, std::memory_order_release);
        }).detach();
        archiveJob_ = std::move(job);
        EnableWindow(archiveButton_, FALSE);
        show_status(L"파일을 보관하는 중…");
    } catch (...) {
        KillTimer(hwnd_, archiveTimer);
        show_status(L"파일 보관을 시작할 수 없습니다.");
    }
}

void Viewer::finish_archive() {
    if (!archiveJob_ || !archiveJob_->ready.load(std::memory_order_acquire)) return;
    KillTimer(hwnd_, archiveTimer);
    const auto job = std::move(archiveJob_);
    enable_archive_button();
    if (closeAfterArchive_) {
        DestroyWindow(hwnd_);
        return;
    }
    if (!job->destination.empty()) {
        const auto label = job->destination.parent_path().filename() == L"Archive" ?
            job->destination.filename() : job->destination.parent_path().filename() / job->destination.filename();
        show_status(L"보관 완료    FW3 Data\\FW3 TextView\\Archive\\" + label.native());
        if (historyOpen_ && viewingArchived_) refresh_history();
    } else {
        show_status(job->missing ? L"원본 파일을 찾을 수 없습니다." : L"파일을 앱 Data 폴더에 보관할 수 없습니다.");
    }
}

bool Viewer::create_pdf_view() {
    if (pdfPrev_) return true;
    if (!pdfView_.hwnd() && !pdfView_.create(hwnd_, instance_)) return false;
    using ui::ToolIcon;
    using ui::ToolLabel;
    pdfPrev_ = button(pdfPrevious, L"이전 페이지", ToolIcon::previous, ToolLabel::iconOnly);
    pdfNext_ = button(pdfNext, L"다음 페이지", ToolIcon::next, ToolLabel::iconOnly);
    pdfNumber_ = button(pdfJump, L"페이지 이동", ToolIcon::files);
    fitPage_ = button(pdfFitPage, L"전체 맞춤", ToolIcon::fitPage, ToolLabel::iconOnly, BS_CHECKBOX);
    fitWidth_ = button(pdfFitWidth, L"너비 맞춤", ToolIcon::dimensionWidth, ToolLabel::iconOnly, BS_CHECKBOX);
    fitHeight_ = button(pdfFitHeight, L"높이 맞춤", ToolIcon::dimensionHeight, ToolLabel::iconOnly, BS_CHECKBOX);
    actual_ = button(pdfActual, L"실제 크기 100%", ToolIcon::actualSize, ToolLabel::iconOnly, BS_CHECKBOX);
    single_ = button(pdfSingle, L"한 페이지 보기", ToolIcon::pageSingle, ToolLabel::iconOnly, BS_CHECKBOX);
    facing_ = button(pdfFacing, L"두 페이지 보기", ToolIcon::pageFacing, ToolLabel::iconOnly, BS_CHECKBOX);
    continuousButton_ = button(pdfContinuous, L"연속 스크롤 보기", ToolIcon::continuousPages, ToolLabel::iconOnly, BS_CHECKBOX);
    for (const auto control : {pdfPrev_, pdfNext_, pdfNumber_, fitPage_, fitWidth_, fitHeight_, actual_, single_, facing_,
                               continuousButton_}) {
        if (!control) {
            for (auto* field : {&pdfPrev_, &pdfNext_, &pdfNumber_, &fitPage_, &fitWidth_, &fitHeight_, &actual_,
                                &single_, &facing_, &continuousButton_}) {
                if (*field) DestroyWindow(*field);
                *field = nullptr;
            }
            return false;
        }
        ui_.set_font(control);
    }
    ui::add_tooltip(pdfPrev_, L"이전 페이지 (Page Up)");
    ui::add_tooltip(pdfNext_, L"다음 페이지 (Page Down)");
    ui::add_tooltip(pdfNumber_, L"페이지 번호로 이동 (Ctrl+G)");
    ui::add_tooltip(fitPage_, L"전체 맞춤");
    ui::add_tooltip(fitWidth_, L"페이지 너비를 화면에 맞춤");
    ui::add_tooltip(fitHeight_, L"페이지 높이를 화면에 맞춤");
    ui::add_tooltip(actual_, L"실제 크기 100% (Ctrl+0)");
    ui::add_tooltip(single_, L"한 페이지 보기");
    ui::add_tooltip(facing_, L"두 페이지 보기");
    ui::add_tooltip(continuousButton_, L"연속 스크롤 보기");
    pdfToolbar_.attach(hwnd_, ui_, pdfSettings);
    const auto preferred = ui::read_setting(pdfSettings, L"Fit", 0);
    if (preferred <= static_cast<DWORD>(tv::PdfFit::manual)) defaultPdfFit_ = static_cast<tv::PdfFit>(preferred);
    defaultPdfFacing_ = ui::read_setting(pdfSettings, L"FacingPages", 0) != 0;
    defaultPdfContinuous_ = ui::read_setting(pdfSettings, L"Continuous", 0) != 0;
    return true;
}

void Viewer::switch_pdf_toolbar(bool pdf) {
    (pdf ? toolbar_ : pdfToolbar_).place({}, {});
    for (const auto control : {edit_, sourceButton_, previewButton_, wrapButton_})
        ShowWindow(control, !pdf && !fullscreen_ ? SW_SHOWNA : SW_HIDE);
    for (const auto control : {highlightButton_, findButton_})
        ShowWindow(control, !fullscreen_ ? SW_SHOWNA : SW_HIDE);
    for (const auto control : {pdfPrev_, pdfNext_, pdfNumber_, fitPage_, fitWidth_, fitHeight_, actual_, single_, facing_,
                               continuousButton_})
        if (control) ShowWindow(control, pdf && !fullscreen_ ? SW_SHOWNA : SW_HIDE);
    if (!pdf) {
        EnableWindow(smaller_, zoom_ > minimumZoom);
        EnableWindow(bigger_, zoom_ < maximumZoom);
    }
}

std::wstring Viewer::pdf_page_label() const {
    auto label = std::to_wstring(pdfView_.page());
    if (pdfView_.last_page() != pdfView_.page()) label += L"–" + std::to_wstring(pdfView_.last_page());
    return label + L" / " + std::to_wstring(tv::pdf_pages(*pdf_));
}

void Viewer::update_pdf_buttons() {
    if (!pdf_) return;
    const auto pages = tv::pdf_pages(*pdf_);
    const auto page = pdfView_.page();
    const auto fit = pdfView_.fit();
    const auto percent = pdfView_.percent();
    const auto label = pdf_page_label();
    wchar_t currentLabel[40]{};
    GetWindowTextW(pdfNumber_, currentLabel, static_cast<int>(std::size(currentLabel)));
    if (label != currentLabel) SetWindowTextW(pdfNumber_, label.c_str());
    EnableWindow(pdfPrev_, page > 1);
    EnableWindow(pdfNext_, pdfView_.last_page() < pages);
    EnableWindow(bigger_, fit != tv::PdfFit::manual || percent < 500);
    EnableWindow(smaller_, fit != tv::PdfFit::manual || percent > 13);
    const auto check = [](HWND button, bool selected) {
        const auto state = selected ? BST_CHECKED : BST_UNCHECKED;
        if (Button_GetCheck(button) != state) Button_SetCheck(button, state);
    };
    check(fitPage_, fit == tv::PdfFit::page);
    check(fitWidth_, fit == tv::PdfFit::width);
    check(fitHeight_, fit == tv::PdfFit::height);
    check(actual_, fit == tv::PdfFit::manual && percent == 100);
    check(single_, !pdfView_.facing());
    check(facing_, pdfView_.facing());
    check(continuousButton_, pdfView_.continuous());
    EnableWindow(highlightButton_, TRUE);
    update_status();
}

bool Viewer::pdf_command(int id) {
    if (!pdf_) return false;
    switch (id) {
    case pdfPrevious: pdfView_.step(-1); return true;
    case pdfNext: pdfView_.step(1); return true;
    case pdfBack: pdfView_.navigate_history(false); return true;
    case pdfForward: pdfView_.navigate_history(true); return true;
    case pdfContinuous:
        pdfView_.set_continuous(!pdfView_.continuous());
        defaultPdfContinuous_ = pdfView_.continuous();
        (void)ui::write_setting(pdfSettings, L"Continuous", defaultPdfContinuous_);
        update_pdf_buttons();
        SetFocus(pdfView_.hwnd());
        return true;
    case pdfSingle:
    case pdfFacing:
        if (pdfView_.facing() != (id == pdfFacing)) {
            defaultPdfFacing_ = id == pdfFacing;
            layout();
            pdfView_.set_facing(defaultPdfFacing_);
            update_pdf_buttons();
            (void)ui::write_setting(pdfSettings, L"FacingPages", defaultPdfFacing_);
        }
        return true;
    case pdfJump:
    case jumpLine:
        if (const auto page = ui::choose_line_number(hwnd_, theme_, pdfView_.page(), tv::pdf_pages(*pdf_), true))
            pdfView_.go_to(*page);
        SetFocus(pdfView_.hwnd());
        return true;
    case zoomIn: pdfView_.zoom(1); return true;
    case zoomOut: pdfView_.zoom(-1); return true;
    case zoomReset: pdfView_.set_fit(tv::PdfFit::manual); return true;
    case pdfFitPage: case pdfFitWidth: case pdfFitHeight: case pdfActual:
        defaultPdfFit_ = static_cast<tv::PdfFit>(id - pdfFitPage);
        pdfView_.set_fit(defaultPdfFit_);
        (void)ui::write_setting(pdfSettings, L"Fit", static_cast<DWORD>(defaultPdfFit_));
        return true;
    case toggleWrap: return true;
    default: return false;
    }
}

void Viewer::toggle_fullscreen() {
    MONITORINFO monitor{sizeof(MONITORINFO)};
    if (!fullscreen_) {
        if (!GetWindowPlacement(hwnd_, &windowedPlacement_) ||
            !GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &monitor)) return;
        windowedStyle_ = GetWindowLongPtrW(hwnd_, GWL_STYLE);
    }
    if (draggingPanel_ != PanelGrip::none) ReleaseCapture();
    fullscreen_ = !fullscreen_;
    switch_pdf_toolbar(pdf_ != nullptr);
    if (fullscreen_) (pdf_ ? pdfToolbar_ : toolbar_).place({}, {});
    for (const auto control : {open_, outlineButton_, fullscreenButton_, reloadButton_, historyButton_, options_,
                               smaller_, bigger_})
        ShowWindow(control, fullscreen_ ? SW_HIDE : SW_SHOWNA);
    for (const auto control : {findEdit_, findPrev_, findNext_, findCase_})
        if (control) ShowWindow(control, !fullscreen_ && findOpen_ ? SW_SHOWNA : SW_HIDE);
    for (const auto control : {historyList_, archiveButton_, archivedButton_})
        if (control) ShowWindow(control, !fullscreen_ && historyOpen_ ? SW_SHOWNA : SW_HIDE);
    if (fullscreen_) {
        SetWindowLongPtrW(hwnd_, GWL_STYLE, windowedStyle_ & ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW));
        const auto& rect = monitor.rcMonitor;
        SetWindowPos(hwnd_, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                     SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);
    } else {
        SetWindowLongPtrW(hwnd_, GWL_STYLE, windowedStyle_);
        SetWindowPlacement(hwnd_, &windowedPlacement_);
        SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);
    }
    layout();
    SetFocus(pdf_ ? pdfView_.hwnd() : showingSource_ ? source_.hwnd() : canvas_.hwnd());
}

void Viewer::menu() {
    const auto parent = CreatePopupMenu();
    const auto encoding = CreatePopupMenu();
    if (!parent || !encoding) {
        if (parent) DestroyMenu(parent);
        if (encoding) DestroyMenu(encoding);
        return;
    }
    for (size_t i = 0; i < std::size(encodings); ++i) {
        const auto& item = encodings[i];
        AppendMenuW(encoding, MF_STRING | (encoding_ == item.page ? MF_CHECKED : 0),
                    encodingStart + i, item.label);
    }
    AppendMenuW(parent, MF_POPUP | (path_.empty() || pdf_ ? MF_GRAYED : 0), reinterpret_cast<UINT_PTR>(encoding), L"인코딩");
    if (const auto syntaxMenu = CreatePopupMenu()) {
        AppendMenuW(syntaxMenu, MF_STRING | (selectedLexer_.empty() ? MF_CHECKED : 0),
                    automaticSyntax, L"자동 감지");
        AppendMenuW(syntaxMenu, MF_STRING | (selectedLexer_ == "null" ? MF_CHECKED : 0),
                    plainSyntax, L"일반 텍스트");
        if (document_) {
            if (lexers_.empty()) lexers_ = tv::available_lexers();
            AppendMenuW(syntaxMenu, MF_SEPARATOR, 0, nullptr);
            constexpr size_t perGroup = 18;
            for (size_t start = 0; start < lexers_.size(); start += perGroup) {
                if (const auto group = CreatePopupMenu()) {
                    const auto end = std::min(lexers_.size(), start + perGroup);
                    for (size_t i = start; i < end; ++i) {
                        const auto& lexer = lexers_[i];
                        const std::wstring name(lexer.begin(), lexer.end());
                        AppendMenuW(group, MF_STRING | (selectedLexer_ == lexer ? MF_CHECKED : 0),
                                    lexerStart + i, name.c_str());
                    }
                    std::wstring range(1, static_cast<wchar_t>(std::towupper(lexers_[start].front())));
                    range += L"–";
                    range += static_cast<wchar_t>(std::towupper(lexers_[end - 1].front()));
                    AppendMenuW(syntaxMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(group), range.c_str());
                }
            }
        }
        AppendMenuW(parent, MF_POPUP | (document_ ? 0 : MF_GRAYED), reinterpret_cast<UINT_PTR>(syntaxMenu), L"원본 문법");
    }
    AppendMenuW(parent, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(parent, MF_STRING, showFind, L"문서에서 찾기 (Ctrl+F)");
    AppendMenuW(parent, MF_STRING | (document_ || pdf_ ? 0 : MF_GRAYED), jumpLine,
                pdf_ ? L"페이지로 이동 (Ctrl+G)" : L"줄 번호로 이동 (Ctrl+G)");
    AppendMenuW(parent, MF_STRING, toggleFullscreen, L"전체 화면 (F11)");
    if (pdf_) {
        AppendMenuW(parent, MF_STRING, pdfBack, L"이전 읽기 위치 (Alt+←)");
        AppendMenuW(parent, MF_STRING, pdfForward, L"다음 읽기 위치 (Alt+→)");
    }
    AppendMenuW(parent, MF_SEPARATOR, 0, nullptr);
    tv::append_scroll_choices(parent, normalScroll, smoothScroll, smoothScroll_);
    AppendMenuW(parent, MF_STRING | (theme_ == ui::Theme::light ? MF_CHECKED : 0), useLight, L"밝은 테마");
    AppendMenuW(parent, MF_STRING | (theme_ == ui::Theme::dark ? MF_CHECKED : 0), useDark, L"어두운 테마");
    RECT rect{};
    GetWindowRect(options_, &rect);
    const auto selected = ui::track_popup_menu(ui_, parent, TPM_RIGHTALIGN, rect.right, rect.bottom, hwnd_);
    DestroyMenu(parent);
    if (selected) command(selected);
}

void Viewer::command(int id) {
    if (id == editDocument) {
        if (document_ && !pdf_ && document_->extension != L".epub") {
            editPath = path_;
            DestroyWindow(hwnd_);
        }
        return;
    }
    if (id == toggleFullscreen) { toggle_fullscreen(); return; }
    if (fullscreen_ && (id == toggleHistory || (id == toggleOutline && has_outline()) || id == showFind ||
                        id == toggleFind || id == findPrevious || id == findNext))
        toggle_fullscreen();
    if (pdf_command(id)) return;
    if (id == toggleHistory) { toggle_history(); return; }
    if (id == archiveHistory) { archive_history_file(); return; }
    if (id == showArchived) { toggle_archived(); return; }
    switch (id) {
    case showFind: show_find(); return;
    case toggleFind:
        if (findOpen_) close_find();
        else show_find();
        return;
    case findPrevious: navigate_find(-1); return;
    case findNext: navigate_find(1); return;
    case matchCase:
        findMatchCase_ = !findMatchCase_;
        Button_SetCheck(findCase_, findMatchCase_ ? BST_CHECKED : BST_UNCHECKED);
        queue_find();
        SetFocus(findEdit_);
        return;
    }
    if (id == openFile) {
        fs::path path;
        const auto status = ui::choose_open_file(hwnd_, dialogState, path);
        if (status == S_OK) open(std::move(path));
        else if (FAILED(status)) show_status(L"파일 선택 창을 열 수 없습니다.");
    } else if (id == switchView || id == sourceView || id == previewView) {
        if (!document_ || (id != sourceView && !IsWindowEnabled(previewButton_))) return;
        const bool showPreview = id == switchView ? !preview_ : id == previewView;
        if (showPreview == preview_) return;
        const auto line = visible_line();
        const bool canPreview = IsWindowEnabled(previewButton_) != FALSE;
        preview_ = showPreview;
        preferSource_ = !preview_;
        sync_view_buttons(canPreview);
        ui::write_setting(settings, L"PreferSource", preferSource_);
        display(line);
        update_status();
    } else if (id == zoomIn || id == zoomOut || id == zoomReset) {
        set_zoom(id == zoomReset ? 0 : zoom_ + (id == zoomIn ? 1 : -1));
    } else if (id == toggleWrap) {
        wrap_ = !wrap_;
        SendMessageW(wrapButton_, BM_SETCHECK, wrap_ ? BST_CHECKED : BST_UNCHECKED, 0);
        canvas_.set_wrap(wrap_);
        if (showingSource_) source_.set_wrap(wrap_);
        schedule_find_paint();
        ui::write_setting(tv::wrapSettings, L"WordWrap", wrap_);
    } else if (id == jumpLine) {
        if (document_) {
            const auto last = document_->starts.size();
            if (const auto line = ui::choose_line_number(hwnd_, theme_, std::clamp<size_t>(visible_line(), 1, last), last))
                jump_to_line(*line);
        }
    } else if (id == reloadFile) {
        if ((document_ || pdf_) && !job_) open(path_, encoding_, 0, true);
        else if (!document_ && !job_ && !path_.empty()) open(path_, encoding_);
    } else if (id == toggleOutline && has_outline()) {
        outlineOpen_ = !outlineOpen_;
        if (!outlineOpen_ && draggingPanel_ == PanelGrip::outline) ReleaseCapture();
        refresh_outline();
        if (!outlineOpen_) SetFocus(pdf_ ? pdfView_.hwnd() : showingSource_ ? source_.hwnd() : canvas_.hwnd());
        else if (outline_) SetFocus(outline_);
    } else if (id == highlightMenu && (document_ || pdf_)) {
        choose_highlight();
    } else if (id == applyHighlight || id == eraseHighlight) {
        highlight(fileState_.color, id == eraseHighlight);
    } else if (id >= firstHighlight && id < firstHighlight + 4) {
        highlight(id - firstHighlight, false);
    } else if (document_ && (id == automaticSyntax || id == plainSyntax ||
               (id >= lexerStart && static_cast<size_t>(id - lexerStart) < lexers_.size()))) {
        const auto line = visible_line();
        selectedLexer_ = id == automaticSyntax ? "" : id == plainSyntax ? "null" : lexers_[id - lexerStart];
        const std::wstring lexer(selectedLexer_.begin(), selectedLexer_.end());
        ui::write_setting_text(settings, L"Lexer", lexer.c_str());
        preview_ = false;
        preferSource_ = true;
        ui::write_setting(settings, L"PreferSource", 1);
        sync_view_buttons(IsWindowEnabled(previewButton_) != FALSE);
        display(line);
        update_status();
    } else if (id == settingsMenu) {
        menu();
    } else if (id == normalScroll || id == smoothScroll) {
        smoothScroll_ = id == smoothScroll;
        tv::set_source_smooth_scroll(source_.hwnd(), smoothScroll_);
        canvas_.set_smooth_scroll(smoothScroll_);
        pdfView_.set_smooth_scroll(smoothScroll_);
        if (!tv::save_smooth_scroll(smoothScroll_)) show_status(L"스크롤 설정을 저장할 수 없습니다.");
    } else if (id == useLight || id == useDark) {
        theme_ = id == useDark ? ui::Theme::dark : ui::Theme::light;
        appearance(GetDpiForWindow(hwnd_));
        if (!ui::write_theme(settings, theme_)) show_status(L"테마 설정을 저장할 수 없습니다.");
    } else if (id >= encodingStart && id < encodingStart + static_cast<int>(std::size(encodings)) && !path_.empty()) {
        defaultEncoding_ = encodings[id - encodingStart].page;
        ui::write_setting(settings, L"Encoding", defaultEncoding_);
        open(path_);
    }
}

LRESULT Viewer::message(UINT message, WPARAM wp, LPARAM lp) {
    switch (message) {
    case WM_CREATE:
        open_ = button(openFile, L"파일 열기", ui::ToolIcon::folder, ui::ToolLabel::iconOnly);
        edit_ = button(editDocument, L"편집", ui::ToolIcon::files, ui::ToolLabel::segment);
        ui::add_tooltip(edit_, L"이 문서 편집 (Ctrl+E)");
        EnableWindow(edit_, FALSE);
        sourceButton_ = button(sourceView, L"원본", ui::ToolIcon::files, ui::ToolLabel::segment,
                               WS_GROUP | BS_AUTORADIOBUTTON);
        previewButton_ = button(previewView, L"보기", ui::ToolIcon::preview, ui::ToolLabel::segment,
                                BS_AUTORADIOBUTTON);
        smaller_ = button(zoomOut, L"텍스트 크기 줄이기", ui::ToolIcon::zoomOut, ui::ToolLabel::iconOnly, WS_GROUP);
        bigger_ = button(zoomIn, L"텍스트 크기 키우기", ui::ToolIcon::zoomIn, ui::ToolLabel::iconOnly);
        wrapButton_ = button(toggleWrap, L"자동 줄바꿈", ui::ToolIcon::wrap, ui::ToolLabel::toggle,
                             WS_GROUP | BS_CHECKBOX);
        outlineButton_ = button(toggleOutline, L"문서 목차", ui::ToolIcon::hierarchy, ui::ToolLabel::iconOnly,
                                WS_GROUP | BS_CHECKBOX);
        highlightButton_ = button(highlightMenu, L"형광 강조", ui::ToolIcon::highlight, ui::ToolLabel::iconMenu);
        findButton_ = button(toggleFind, L"문서에서 찾기", ui::ToolIcon::search, ui::ToolLabel::iconOnly, BS_CHECKBOX);
        reloadButton_ = button(reloadFile, L"새로 고침", ui::ToolIcon::refresh, ui::ToolLabel::iconOnly);
        historyButton_ = button(toggleHistory, L"히스토리", ui::ToolIcon::history, ui::ToolLabel::iconOnly, BS_CHECKBOX);
        options_ = button(settingsMenu, L"설정", ui::ToolIcon::settings, ui::ToolLabel::iconMenu);
        fullscreenButton_ = button(toggleFullscreen, L"전체 화면", ui::ToolIcon::fullscreen, ui::ToolLabel::iconOnly);
        if (!open_ || !sourceButton_ || !previewButton_ || !options_ || !bigger_ || !smaller_ || !wrapButton_ ||
            !outlineButton_ || !highlightButton_ || !findButton_ || !reloadButton_ || !historyButton_ ||
            !fullscreenButton_ || !canvas_.create(hwnd_, instance_)) return -1;
        ui::add_tooltip(open_, L"파일 열기 (Ctrl+O)");
        ui::add_tooltip(smaller_, L"텍스트 크기 줄이기");
        ui::add_tooltip(bigger_, L"텍스트 크기 키우기");
        ui::add_tooltip(wrapButton_, L"자동 줄바꿈 (Alt+Z)");
        ui::add_tooltip(outlineButton_, L"문서 목차 (Ctrl+Shift+O)");
        ui::add_tooltip(highlightButton_, L"형광 강조 (Ctrl+Shift+H)");
        ui::add_tooltip(findButton_, L"문서 찾기 열기/닫기");
        ui::add_tooltip(reloadButton_, L"새로 고침 (F5)");
        ui::add_tooltip(historyButton_, L"파일 히스토리 (Ctrl+H)");
        ui::add_tooltip(options_, L"설정");
        ui::add_tooltip(fullscreenButton_, L"전체 화면 (F11, Esc로 종료)");
        toolbar_.attach(hwnd_, ui_, settings);
        sync_view_buttons(false);
        EnableWindow(smaller_, zoom_ > minimumZoom);
        EnableWindow(bigger_, zoom_ < maximumZoom);
        EnableWindow(reloadButton_, FALSE);
        DragAcceptFiles(hwnd_, TRUE);
        appearance(GetDpiForWindow(hwnd_));
        SendMessageW(wrapButton_, BM_SETCHECK, wrap_ ? BST_CHECKED : BST_UNCHECKED, 0);
        canvas_.set_wrap(wrap_);
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == findEdit) {
            if (findOpen_ && HIWORD(wp) == EN_CHANGE) queue_find();
            else if (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS) {
                const auto field = find_toolbar_item(1);
                InvalidateRect(hwnd_, &field, FALSE);
            }
        } else if (HIWORD(wp) == 0 || HIWORD(wp) == 1) command(LOWORD(wp));
        return 0;
    case WM_CTLCOLOREDIT:
        if (reinterpret_cast<HWND>(lp) == findEdit_)
            return reinterpret_cast<LRESULT>(ui::edit_colors(ui_, reinterpret_cast<HDC>(wp)));
        break;
    case WM_NOTIFY: {
        const auto& header = *reinterpret_cast<const NMHDR*>(lp);
        if (header.hwndFrom == historyList_) {
            if (header.code == NM_CUSTOMDRAW) {
                const auto& draw = *reinterpret_cast<const NMLVCUSTOMDRAW*>(lp);
                const auto& row = draw.nmcd;
                if (row.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
                if (row.dwDrawStage == CDDS_ITEMPREPAINT && row.dwItemSpec < historyRows_.size()) {
                    const auto& value = historyRows_[row.dwItemSpec];
                    return ui::draw_report_summary(ui_, draw, value.title.c_str(), value.summary.c_str());
                }
                return CDRF_DODEFAULT;
            } else if (header.code == NM_CLICK)
                open_history_file(reinterpret_cast<const NMITEMACTIVATE*>(lp)->iItem);
            else if (header.code == LVN_ITEMCHANGED)
                enable_archive_button();
            else if (header.code == LVN_GETINFOTIPW) {
                auto& tip = *reinterpret_cast<NMLVGETINFOTIPW*>(lp);
                if (tip.iItem >= 0 && static_cast<size_t>(tip.iItem) < historyRows_.size()) {
                    const auto& row = historyRows_[tip.iItem];
                    auto text = row.summary + L"\r\n" + row.file.source.native();
                    if (viewingArchived_) text += L"\r\n" + row.file.copy.native();
                    lstrcpynW(tip.pszText, text.c_str(), tip.cchTextMax);
                }
            } else if (header.code == LVN_GETEMPTYMARKUP) {
                auto& empty = *reinterpret_cast<NMLVEMPTYMARKUP*>(lp);
                empty.dwFlags = EMF_CENTERED;
                const auto text = historyJob_ ? L"목록을 불러오는 중…" : historyError_ ? L"목록을 불러올 수 없습니다."
                    : viewingArchived_ ? L"보관한 파일이 없습니다." : L"최근에 연 파일이 없습니다.";
                lstrcpynW(empty.szMarkup, text, ARRAYSIZE(empty.szMarkup));
                return TRUE;
            }
            return 0;
        }
        if (header.hwndFrom == source_.hwnd() && header.code == SCN_UPDATEUI) {
            const auto changes = reinterpret_cast<const SCNotification*>(lp)->updated;
            if (changes & SC_UPDATE_SELECTION) source_.update_braces();
            if (changes & (SC_UPDATE_V_SCROLL | SC_UPDATE_H_SCROLL)) schedule_find_paint();
        }
        if (header.hwndFrom == outline_ && header.code == TVN_SELCHANGEDW && has_outline()) {
            const auto& change = *reinterpret_cast<const NMTREEVIEWW*>(lp);
            if (change.itemNew.hItem && (change.action == TVC_BYMOUSE || change.action == TVC_BYKEYBOARD)) {
                const auto row = static_cast<size_t>(change.itemNew.lParam);
                if (pdf_) {
                    if (row) pdfView_.go_to(row);
                } else {
                    if (!preview_) {
                        preview_ = true;
                        sync_view_buttons(true);
                        display();
                        update_status();
                    }
                    canvas_.go_to_preview_row(row);
                }
            }
        }
        return 0;
    }
    case WM_TIMER:
        if (wp == tv::ZoomSave::timer) zoomSave_.flush(hwnd_);
        if (wp == loadTimer) finish_loading();
        else if (wp == findDebounceTimer) start_find();
        else if (wp == findResultsTimer) finish_find();
        else if (wp == archiveTimer) finish_archive();
        else if (wp == historyTimer) finish_history();
        else if (wp == pdfOutlineTimer) finish_pdf_outline();
        else if (wp == watchTimer && (document_ || pdf_) && watch_.changed() && !externallyChanged_) {
            externallyChanged_ = true;
            if (!job_) update_status();
        }
        return 0;
    case repaintFind:
        findPaintPending_ = false;
        if (showingSource_ && findIndex_) source_.paint_find(document_.get(), &*findIndex_, activeMatch_);
        return 0;
    case tv::pdf_view_changed:
        update_pdf_buttons();
        return 0;
    case WM_DROPFILES: {
        const auto drop = reinterpret_cast<HDROP>(wp);
        const auto length = DragQueryFileW(drop, 0, nullptr, 0);
        std::wstring path(static_cast<size_t>(length) + 1, L'\0');
        const auto copied = DragQueryFileW(drop, 0, path.data(), length + 1);
        DragFinish(drop);
        path.resize(copied);
        if (copied) open(std::move(path));
        return 0;
    }
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
        if (pdf_) return SendMessageW(pdfView_.hwnd(), message, wp, lp);
        return showingSource_ ? 0 : SendMessageW(canvas_.hwnd(), message, wp, lp);
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && reinterpret_cast<HWND>(wp) == hwnd_) {
            POINT point{};
            GetCursorPos(&point);
            ScreenToClient(hwnd_, &point);
            if (draggingPanel_ != PanelGrip::none || PtInRect(&outlineGrip_, point) || PtInRect(&historyGrip_, point)) {
                SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                return TRUE;
            }
        }
        break;
    case WM_LBUTTONDOWN: {
        const POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (PtInRect(&outlineGrip_, point)) {
            draggingPanel_ = PanelGrip::outline;
            panelDragOffset_ = point.x - outlineGrip_.left;
        } else if (PtInRect(&historyGrip_, point)) {
            draggingPanel_ = PanelGrip::history;
            panelDragOffset_ = point.x - historyGrip_.left;
        } else break;
        SetCapture(hwnd_);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (draggingPanel_ != PanelGrip::none) {
            const auto& grip = draggingPanel_ == PanelGrip::outline ? outlineGrip_ : historyGrip_;
            if (IsRectEmpty(&grip)) { ReleaseCapture(); return 0; }
            const auto position = ui_.dip(GET_X_LPARAM(lp) - panelDragOffset_);
            if (position == ui_.dip(grip.left)) return 0;
            RECT client{};
            GetClientRect(hwnd_, &client);
            const auto width = ui_.dip(client.right);
            if (draggingPanel_ == PanelGrip::outline) {
                const auto contentWidth = IsRectEmpty(&historyGrip_) ? width : ui_.dip(historyGrip_.left);
                const auto limit = outline_width_limit(contentWidth);
                const auto target = std::clamp(position, std::min(minimumOutlineWidth, limit), limit);
                if (target == ui_.dip(grip.left)) return 0;
                outlineWidth_ = std::max(minimumOutlineWidth, target);
            } else {
                const auto target = std::clamp(width - position - panelGripWidth, 192,
                                               std::max(192, width - minimumDocumentWidth));
                if (target == historyWidth_) return 0;
                historyWidth_ = target;
            }
            layout(false);
            return 0;
        }
        break;
    case WM_LBUTTONUP:
        if (draggingPanel_ != PanelGrip::none) {
            ReleaseCapture();
            return 0;
        }
        break;
    case WM_CAPTURECHANGED: {
        const auto panel = draggingPanel_;
        draggingPanel_ = PanelGrip::none;
        if (panel == PanelGrip::outline)
            (void)ui::write_setting(settings, L"OutlineWidth", static_cast<DWORD>(outlineWidth_));
        else if (panel == PanelGrip::history)
            (void)ui::write_setting(settings, L"HistoryWidth", static_cast<DWORD>(historyWidth_));
        break;
    }
    case WM_GETMINMAXINFO: {
        auto& minimum = reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize;
        minimum.x = ui_.px(332);
        minimum.y = ui_.px(245);
        return 0;
    }
    case WM_SIZE:
        layout();
        return 0;
    case ui::toolbar_rows_changed:
        layout(false);
        return 0;
    case WM_DPICHANGED: {
        appearance(HIWORD(wp));
        auto rect = *reinterpret_cast<const RECT*>(lp);
        MONITORINFO monitor{sizeof(MONITORINFO)};
        if (fullscreen_ && GetMonitorInfoW(MonitorFromRect(&rect, MONITOR_DEFAULTTONEAREST), &monitor))
            rect = monitor.rcMonitor;
        ui::apply_dpi_rect(hwnd_, rect);
        layout();
        return 0;
    }
    case WM_THEMECHANGED:
    case WM_SYSCOLORCHANGE:
    case WM_SETTINGCHANGE:
        appearance(GetDpiForWindow(hwnd_));
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        const auto dc = BeginPaint(hwnd_, &ps);
        RECT area{};
        GetClientRect(hwnd_, &area);
        const auto& c = ui_.colors();
        ui::fill(dc, ps.rcPaint, c.canvas);
        if (fullscreen_) { EndPaint(hwnd_, &ps); return 0; }
        const auto& toolbar = pdf_ ? pdfToolbar_ : toolbar_;
        ui::paint_toolbar(dc, {0, 0, area.right,
            ui_.px(ui::metrics::toolbarRow * static_cast<int>(toolbar.rows()))}, ui_, {});
        toolbar.paint(dc);
        if (findOpen_) {
            ui::paint_toolbar_field(dc, find_toolbar_item(1), ui_, GetFocus() == findEdit_, true);
            ui_.text(dc, find_toolbar_item(4), findStatus_.c_str(), ui::Type::caption, c.muted);
        }
        for (const auto grip : {outlineGrip_, historyGrip_}) {
            if (IsRectEmpty(&grip)) continue;
            ui::fill(dc, grip, c.subtle);
            const auto center = (grip.left + grip.right) / 2;
            ui::fill(dc, {center, grip.top, center + ui_.px(1), grip.bottom}, c.line);
        }
        if (!IsRectEmpty(&historyArea_)) {
            RECT button{};
            GetWindowRect(archiveButton_, &button);
            MapWindowPoints(nullptr, hwnd_, reinterpret_cast<POINT*>(&button), 2);
            RECT title{historyArea_.left + ui_.px(12), historyArea_.top, button.left - ui_.px(4),
                       historyArea_.top + ui_.px(ui::metrics::toolbarRow)};
            ui_.text(dc, title, viewingArchived_ ? L"보관 항목" : L"히스토리", ui::Type::strong, c.text);
        }
        area.top = area.bottom - ui_.px(ui::metrics::detailsHeader);
        ui::fill(dc, {0, area.top, area.right, area.top + ui_.px(1)}, c.line);
        area.left += ui_.px(12);
        area.right -= ui_.px(12);
        ui_.text(dc, area, status_.c_str(), ui::Type::caption, c.muted);
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_CLOSE:
        if (archiveJob_) {
            closeAfterArchive_ = true;
            return 0;
        }
        break;
    case WM_DESTROY:
        zoomSave_.flush(hwnd_);
        remember_position();
        KillTimer(hwnd_, watchTimer);
        KillTimer(hwnd_, pdfOutlineTimer);
        cancel_history();
        cancel();
        clear_find();
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd_, message, wp, lp);
}

LRESULT CALLBACK Viewer::procedure(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<Viewer*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        self = static_cast<Viewer*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->hwnd_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    try {
        if (self) return self->message(message, wp, lp);
    } catch (...) {
        return message == WM_CREATE ? -1 : 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

} // namespace

int run_viewer(HINSTANCE instance, int show, fs::path& editPath) {
    if (!ui::enable_per_monitor_dpi()) return 1;
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES | ICC_TREEVIEW_CLASSES | ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&controls);
    BufferedPaintInit();

    Viewer viewer(instance);
    if (!viewer.create(show)) {
        BufferedPaintUnInit();
        return 1;
    }
    int count{};
    const auto args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (args) {
        std::optional<unsigned> encoding;
        size_t line = 0;
        int i = count > 1 && std::wstring_view(args[1]) == L"--view" ? 2 : 1;
        while (i + 1 < count) {
            const std::wstring_view option(args[i]);
            if (option == L"--encoding") encoding = wcstoul(args[i + 1], nullptr, 10);
            else if (option == L"--line" || option == L"--page") line = tv::parse_line_number(args[i + 1]);
            else break;
            i += 2;
        }
        if (i < count && std::wstring_view(args[i]) == L"--") ++i;
        if (i < count) viewer.open(args[i], encoding, line);
        LocalFree(args);
    }
    ACCEL shortcuts[]{{FVIRTKEY | FCONTROL, 'E', editDocument}, {FVIRTKEY | FCONTROL, 'O', openFile}, {FVIRTKEY | FCONTROL, 'M', switchView},
                      {FVIRTKEY | FCONTROL, 'F', showFind}, {FVIRTKEY | FCONTROL, 'H', toggleHistory},
                      {FVIRTKEY, VK_F3, findNext},
                      {FVIRTKEY | FSHIFT, VK_F3, findPrevious},
                      {FVIRTKEY | FCONTROL, VK_OEM_PLUS, zoomIn}, {FVIRTKEY | FCONTROL, VK_ADD, zoomIn},
                      {FVIRTKEY | FCONTROL, VK_OEM_MINUS, zoomOut}, {FVIRTKEY | FCONTROL, VK_SUBTRACT, zoomOut},
                      {FVIRTKEY | FCONTROL, '0', zoomReset}, {FVIRTKEY | FALT, 'Z', toggleWrap},
                      {FVIRTKEY | FCONTROL, 'G', jumpLine}, {FVIRTKEY, VK_F5, reloadFile},
                      {FVIRTKEY, VK_F11, toggleFullscreen},
                      {FVIRTKEY | FALT, VK_LEFT, pdfBack}, {FVIRTKEY | FALT, VK_RIGHT, pdfForward},
                      {FVIRTKEY | FCONTROL | FSHIFT, 'O', toggleOutline},
                      {FVIRTKEY | FCONTROL | FSHIFT, 'H', applyHighlight}};
    const auto accelerators = CreateAcceleratorTableW(shortcuts, static_cast<int>(std::size(shortcuts)));
    MSG message{};
    BOOL received{};
    while ((received = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if (!viewer.route_document_key(message) && !TranslateAcceleratorW(viewer.hwnd(), accelerators, &message) &&
            !IsDialogMessageW(viewer.hwnd(), &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    editPath = std::move(viewer.editPath);
    DestroyAcceleratorTable(accelerators);
    BufferedPaintUnInit();
    return received < 0 ? 1 : static_cast<int>(message.wParam);
}
