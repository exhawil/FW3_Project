#include "docedit.hpp"
#include "extensions.hpp"
#include "history.hpp"
#include "mail_document.hpp"
#include "session.hpp"
#include "Fw3Data.hpp"
#include "Fw3DocumentUi.hpp"
#include "Fw3Save.hpp"
#include "Fw3Tabs.hpp"
#include "source_syntax.hpp"

#include <Scintilla.h>
#include <shellapi.h>
#include <algorithm>
#include <array>
#include <deque>
#include <memory>
#include <set>
#include <optional>
#include <thread>
#include <type_traits>

namespace {
namespace de = docedit;
namespace ui = fw3::ui;
namespace tv = fw3::text;
namespace fs = std::filesystem;
using Icon = ui::ToolIcon;
using Label = ui::ToolLabel;

constexpr int defaultTextPoints = ui::metrics::bodyText * 3 / 4;
constexpr int minimumZoom = 6 - defaultTextPoints;
constexpr int maximumZoom = 24 - defaultTextPoints;

constexpr auto className = L"FW3DocEdit";
constexpr UINT completed = WM_APP + 1, backupCompleted = WM_APP + 2;
constexpr UINT_PTR backupTimer = 1;
constexpr UINT documentTabsId = 90;
constexpr UINT backupDelay = 3000;
constexpr GUID openDialog{0xe2689239, 0x2649, 0x47c7, {0x8c, 0xc8, 0x64, 0xf8, 0x50, 0x7a, 0xb1, 0x50}};
constexpr ui::SaveFormat formats[]{{1, L"텍스트 문서", L"*.*", L"txt"}};
constexpr ui::SaveDialogConfig saveDialog{formats, de::settings};
enum Command { openFile = 100, saveFile, saveAs, settingsMenu, newFile, editView, previewView, viewInTextView,
               zoomOut, zoomIn, chooseExtension, toggleHistory, markdownBold, markdownItalic, markdownUnderline,
               markdownStrikethrough, toggleWrap, toggleFind, findPrevious, findNext, recentMode, recoveryMode, lightTheme, darkTheme, togglePreview, resetZoom,
               toggleLineSeparators, closeTab, nextTab, previousTab, newText, newMail, jumpLine, toggleWhitespace, toggleIndent, findField, focusFind };
enum class Action { open, save, preview, viewer, history, recover, restore, removeRecovery, exit };

struct InlineFormat {
    Command command;
    std::string_view opening, closing;
};

constexpr InlineFormat inlineFormats[]{
    {markdownBold, "**", "**"},
    {markdownItalic, "*", "*"},
    {markdownUnderline, "<u>", "</u>"},
    {markdownStrikethrough, "~~", "~~"}
};

constexpr bool inline_command(Command id) {
    return id >= markdownBold && id <= markdownStrikethrough;
}

struct Tool {
    Command id;
    const wchar_t* label;
    const wchar_t* hint;
    Icon icon;
    Label form = Label::iconOnly;
};

constexpr Tool tools[]{
    {openFile, L"열기", L"열기 (Ctrl+O)", Icon::folder},
    {saveFile, L"저장", L"저장 (Ctrl+S)", Icon::save},
    {saveAs, L"다른 이름으로 저장", L"다른 이름으로 저장 (Ctrl+Shift+S)", Icon::saveAs},
    {settingsMenu, L"설정", L"설정", Icon::settings},
    {newFile, L"새 문서 유형", L"새 텍스트 또는 메일 문서", Icon::newFile, Label::iconMenu},
    {editView, L"편집", L"원본 편집 (Ctrl+M)", Icon::edit, Label::segment},
    {previewView, L"미리보기", L"문서 미리보기 (Ctrl+M)", Icon::preview, Label::segment},
    {viewInTextView, L"보기 모드로 열기", L"저장된 파일을 보기 모드로 열기", Icon::explorer},
    {zoomOut, L"글자 크기 줄이기", L"글자 크기 줄이기 (Ctrl+-)", Icon::zoomOut},
    {zoomIn, L"글자 크기 키우기", L"글자 크기 키우기 (Ctrl++)", Icon::zoomIn},
    {chooseExtension, L"확장자 선택", L"문서 확장자 선택", Icon::files, Label::menu},
    {toggleHistory, L"히스토리", L"히스토리 (Ctrl+H)", Icon::history},
    {markdownBold, L"굵게", L"굵게 (Ctrl+B)", Icon::textBold},
    {markdownItalic, L"기울임", L"기울임 (Ctrl+I)", Icon::textItalic},
    {markdownUnderline, L"밑줄", L"밑줄", Icon::textUnderline},
    {markdownStrikethrough, L"취소선", L"취소선", Icon::textStrikethrough},
    {toggleWrap, L"자동 줄바꿈", L"자동 줄바꿈 (Alt+Z)", Icon::wrap, Label::toggle},
    {toggleFind, L"문서에서 찾기", L"문서에서 찾기 (Ctrl+F)", Icon::search},
    {findPrevious, L"이전 결과", L"이전 결과 (Shift+F3)", Icon::previous},
    {findNext, L"다음 결과", L"다음 결과 (F3)", Icon::next}
};
static_assert([] {
    for (size_t i = 0; i < std::size(tools); ++i)
        if (tools[i].id != openFile + static_cast<int>(i)) return false;
    return true;
}());

struct Result {
    de::Document document;
    const tv::SyntaxProfile* syntax{};
    de::FileStamp stamp;
    ui::SaveSelection selection;
    de::Encoding encoding;
    std::string rendered;
    std::string savedText;
    std::vector<de::BackupInfo> history;
    de::BackupInfo backup;
    de::SessionTab sessionTab;
    int existingTab = -1;
    std::wstring recoveredName;
    std::wstring error;
    bool saveAs{};
    bool reencoded{};
};

LRESULT sci(HWND view, UINT message, WPARAM wp = 0, LPARAM lp = 0) {
    return SendMessageW(view, message, wp, lp);
}

LRESULT CALLBACK filter_key_char(HWND view, UINT message, WPARAM wp, LPARAM lp,
                                 UINT_PTR id, DWORD_PTR) noexcept {
    if (message == WM_CHAR) {
        const bool whitespace = wp == L'\t' || wp == L'\r' || wp == L'\n';
        if (wp == 0x7f || (wp < 0x20 && (!whitespace || GetKeyState(VK_CONTROL) < 0))) return 0;
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(view, filter_key_char, id);
    return DefSubclassProc(view, message, wp, lp);
}

struct InlineSelection {
    LRESULT first{}, last{}, contentFirst{}, contentLast{};
    std::array<const InlineFormat*, std::size(inlineFormats)> nesting{};
    size_t count{};
    bool available{};

    bool has(Command command) const {
        return std::any_of(nesting.begin(), nesting.begin() + count,
                           [command](const auto* format) { return format->command == command; });
    }
};

InlineSelection inline_selection(HWND view) {
    InlineSelection result;
    if (sci(view, SCI_GETREADONLY) || sci(view, SCI_GETSELECTIONS) != 1) return result;
    result.first = result.contentFirst = sci(view, SCI_GETSELECTIONSTART);
    result.last = result.contentLast = sci(view, SCI_GETSELECTIONEND);
    if (result.last - result.first > static_cast<LRESULT>(de::maxTextBytes) ||
        sci(view, SCI_LINEFROMPOSITION, result.first) != sci(view, SCI_LINEFROMPOSITION, result.last)) return result;
    result.available = true;
    const auto length = sci(view, SCI_GETLENGTH);
    const auto matches = [view, length](LRESULT at, std::string_view marker) {
        if (at < 0 || at > length - static_cast<LRESULT>(marker.size())) return false;
        for (const char ch : marker)
            if (sci(view, SCI_GETCHARAT, at++) != ch) return false;
        return true;
    };

    // Keep the same nesting order when toggling one of several adjacent format pairs.
    for (bool outside : {true, false}) {
        while (result.count < result.nesting.size()) {
            const auto* next = std::find_if(std::begin(inlineFormats), std::end(inlineFormats), [&](const auto& format) {
                if (result.has(format.command)) return false;
                const auto open = static_cast<LRESULT>(format.opening.size());
                const auto close = static_cast<LRESULT>(format.closing.size());
                if (outside)
                    return matches(result.first - open, format.opening) && matches(result.last, format.closing);
                return result.contentLast - result.contentFirst >= open + close &&
                    matches(result.contentFirst, format.opening) && matches(result.contentLast - close, format.closing);
            });
            if (next == std::end(inlineFormats)) break;
            if (outside) {
                result.first -= static_cast<LRESULT>(next->opening.size());
                result.last += static_cast<LRESULT>(next->closing.size());
                std::move_backward(result.nesting.begin(), result.nesting.begin() + result.count,
                                   result.nesting.begin() + result.count + 1);
                result.nesting.front() = next;
                ++result.count;
            } else {
                result.contentFirst += static_cast<LRESULT>(next->opening.size());
                result.contentLast -= static_cast<LRESULT>(next->closing.size());
                result.nesting[result.count++] = next;
            }
        }
    }
    return result;
}

void toggle_inline_format(HWND view, Command command) {
    const auto selection = inline_selection(view);
    if (!selection.available) return;
    const auto count = static_cast<size_t>(selection.contentLast - selection.contentFirst);
    std::string content(count + 1, '\0');
    Sci_TextRangeFull range{{selection.contentFirst, selection.contentLast}, content.data()};
    sci(view, SCI_GETTEXTRANGEFULL, 0, reinterpret_cast<LPARAM>(&range));
    content.resize(count);

    std::array<const InlineFormat*, std::size(inlineFormats)> nesting{};
    size_t used = 0;
    for (size_t i = 0; i < selection.count; ++i) {
        const auto* format = selection.nesting[i];
        if (format->command != command) nesting[used++] = format;
    }
    if (!selection.has(command)) nesting[used++] = &inlineFormats[command - markdownBold];

    std::string replacement;
    for (size_t i = 0; i < used; ++i) replacement += nesting[i]->opening;
    const auto selectionStart = selection.first + static_cast<LRESULT>(replacement.size());
    replacement += content;
    for (size_t i = used; i > 0; --i) replacement += nesting[i - 1]->closing;

    const bool reverse = sci(view, SCI_GETCURRENTPOS) < sci(view, SCI_GETANCHOR);
    sci(view, SCI_BEGINUNDOACTION);
    sci(view, SCI_SETTARGETRANGE, selection.first, selection.last);
    sci(view, SCI_REPLACETARGET, replacement.size(), reinterpret_cast<LPARAM>(replacement.data()));
    sci(view, SCI_ENDUNDOACTION);
    const auto selectionEnd = selectionStart + static_cast<LRESULT>(count);
    sci(view, SCI_SETSEL, reverse ? selectionEnd : selectionStart, reverse ? selectionStart : selectionEnd);
}

void set_text(HWND view, std::string_view text) {
    sci(view, SCI_SETREADONLY, FALSE);
    sci(view, SCI_SETUNDOCOLLECTION, FALSE);
    sci(view, SCI_CLEARALL);
    if (!text.empty()) sci(view, SCI_ADDTEXT, text.size(), reinterpret_cast<LPARAM>(text.data()));
    sci(view, SCI_EMPTYUNDOBUFFER);
    sci(view, SCI_SETUNDOCOLLECTION, TRUE);
    sci(view, SCI_SETSAVEPOINT);
    sci(view, SCI_GOTOPOS, 0);
    sci(view, SCI_SETSCROLLWIDTH, 1);
    const auto first = text.find_first_of("\r\n");
    int eol = SC_EOL_CRLF;
    if (first != text.npos) {
        if (text[first] == '\n') eol = SC_EOL_LF;
        else if (first + 1 == text.size() || text[first + 1] != '\n') eol = SC_EOL_CR;
    }
    sci(view, SCI_SETEOLMODE, eol);
}

const tv::SyntaxProfile* source_syntax(const fs::path& path, std::string_view text) {
    const auto filename = path.filename().native();
    if (const auto* profile = tv::detect_syntax(filename, {})) return profile;

    // TextView examines the shebang or the first non-whitespace markup declaration.
    if (!text.starts_with("#!")) {
        const auto start = text.find_first_not_of(" \t\r\n");
        if (start == text.npos || text[start] != '<') return nullptr;
        text.remove_prefix(start);
    }
    auto end = std::min<size_t>(text.size(), 1024);
    if (end < text.size())
        while ((static_cast<unsigned char>(text[end]) & 0xc0) == 0x80) --end;
    return tv::detect_syntax({}, de::from_utf8(text.substr(0, end)));
}

int read_zoom() {
    const auto points = ui::read_setting(de::settings, L"TextPoints", defaultTextPoints);
    return points >= 6 && points <= 24 ? static_cast<int>(points) - defaultTextPoints : 0;
}

struct PreviewFile {
    fs::path directory;
    fs::path path;
    ~PreviewFile() {
        std::error_code ignored;
        fs::remove(path, ignored);
        fs::remove(directory, ignored);
    }
};

std::string render_draft(const fs::path& cli, const fs::path& name, std::string_view text) {
    const auto root = fw3::data::directory(de::settings);
    GUID guid{};
    wchar_t id[39]{};
    if (root.empty() || FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, id, 39))
        throw de::Error(L"미리보기 파일을 만들 수 없습니다.");
    PreviewFile file{root / (std::wstring(L".preview-") + id), {}};
    if (!fs::create_directories(file.directory)) throw de::Error(L"미리보기 폴더를 만들 수 없습니다.");
    file.path = file.directory / (name.empty() ? fs::path(L"제목 없음.txt") : name);
    (void)de::save(file.path, text, {CP_UTF8, true}, false);
    const std::wstring args[]{L"render", L"--", file.path.native()};
    return de::textview_output(cli, args, de::maxTextBytes);
}

struct DocumentTab {
    HWND editor{}, preview{};
    de::Document document;
    fs::path backupPath, backupOriginal;
    const tv::SyntaxProfile* syntax{};
    std::string_view lexer;
    std::wstring selectedExtension, suggestedStem, defaultName, statusNote;
    ULONGLONG backupDeadline{};
    uint64_t revision{}, queuedRevision{}, savedRevision{}, discardedRevision{};

    bool backup_discarded() const { return discardedRevision && discardedRevision == revision; }
    unsigned appearanceGeneration{};
    bool recovered{}, previewing{};

    bool dirty() const { return recovered || sci(editor, SCI_GETMODIFY) != 0; }
};

bool same_path(const fs::path& first, const fs::path& second) {
    return !first.empty() && !second.empty() &&
        CompareStringOrdinal(first.c_str(), -1, second.c_str(), -1, TRUE) == CSTR_EQUAL;
}

class Window {
public:
    Window(HINSTANCE instance, fs::path cli) : instance_(instance), cli_(std::move(cli)) {}
    int run(int show, const fs::path& file);

private:
    HINSTANCE instance_;
    fs::path cli_;
    HWND hwnd_{}, editor_{}, preview_{};
    HWND historyList_{}, recentMode_{}, recoveryMode_{};
    ui::DetailImages historyRowSize_;
    std::vector<de::BackupInfo> history_;
    std::vector<size_t> historyRows_;
    std::vector<std::wstring> historySummaries_;
    bool historyOpen_{}, historyLoaded_{}, recoveryModeActive_{};
    int historyLeft_{};
    HWND buttons_[std::size(tools)]{};
    ui::Context core_;
    ui::Theme theme_ = ui::read_theme(de::settings);
    ui::ToolbarLayout toolbar_;
    ui::Tabs tabs_;
    std::vector<DocumentTab> documents_;
    std::deque<fs::path> pendingOpen_;
    std::deque<de::SessionTab> pendingRestore_;
    int restoredSelection_ = -1;
    unsigned restoredCount_{};
    bool restoreFailed_{};
    int selectedTab_ = -1;
    unsigned documentNumber_{}, appearanceGeneration_{};
    int contentTop_{};
    RECT status_{};
    int barHeight_{};
    int lineDigits_{};
    int zoom_ = read_zoom();
    bool applyingZoom_{};
    bool wrap_ = tv::word_wrap();
    bool whitespace_ = ui::read_setting(de::settings, L"Whitespace", 0) != 0;
    bool indent_ = ui::read_setting(de::settings, L"AutoIndent", 1) != 0;
    HWND findField_{};
    bool findOpen_{}, noMatch_{};
    void show_find(bool show);
    void find_match(bool backwards);
    void apply_preferences();
    bool lineSeparators_ = ui::read_setting(de::settings, L"LineSeparators", 0) != 0;
    de::BackupWriter backupWriter_;
    uint64_t nextBackupRevision_{};
    bool closeAfterWork_{};
    bool changingText_{};
    std::optional<Action> action_;
    Result result_;
    std::jthread worker_;

    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    LRESULT message(UINT, WPARAM, LPARAM);
    bool init();
    HWND create_view(bool editing);
    bool add_tab();
    void activate_tab(int index);
    void close_tab(int index);
    void prepare_tab(int existing = -1);
    int find_document(const fs::path& path) const;
    DocumentTab& active() { return documents_[selectedTab_]; }
    const DocumentTab& active() const { return documents_[selectedTab_]; }
    void appearance();
    void style_views();
    void apply_line_separators();
    void layout(bool placeToolbar = true);
    void paint();
    void status();
    void update_title();
    void update_format_buttons();
    void update_margin();
    void set_syntax(const tv::SyntaxProfile* profile);
    void apply_zoom();
    void set_zoom(int points);
    void show_preview(bool show);
    void report(const std::wstring& error) const;
    bool dirty() const { return active().dirty(); }
    bool extension_available() const { return !active().document.path.has_extension(); }
    std::wstring document_name() const { return document_name(active()); }
    static std::wstring document_name(const DocumentTab& tab);
    void choose_extension();
    void note_edit();
    void arm_backup_timer();
    void flush_backup(DocumentTab& tab);
    void save_backup_now(DocumentTab& tab);
    void close_window();
    void save_session_and_close();
    void restore_session(const fs::path& file);
    void restore_next();
    void queue_backup(DocumentTab& tab, std::string text, bool baseline = false);
    void collect_backups();
    bool create_history_panel();
    void style_history_panel();
    void toggle_history(bool show);
    void merge_history(de::BackupInfo info);
    void populate_history();
    void activate_history(int row);
    RECT history_remove_rect(int row) const;
    void remove_recovery(int row);
    LRESULT history_notification(const NMHDR& notice);
    void recover(de::BackupInfo info);
    HWND button(Command id) const { return buttons_[id - openFile]; }
    std::string buffer() const { return buffer(editor_); }
    static std::string buffer(HWND view);
    void reset(de::Document document, const tv::SyntaxProfile* profile = nullptr,
               de::BackupInfo backup = {}, std::wstring recoveredName = {}, bool remember = true, bool baseline = true);
    bool confirm_discard(const DocumentTab& tab);
    void open(fs::path path);
    void open_files(std::vector<fs::path> files);
    void open_next();
    void save(bool as);
    void command(Command id);
    void finish();
    void start(Action action, std::function<void(Result&)> operation);
};

int Window::run(int show, const fs::path& file) {
    const WNDCLASSEXW cls{sizeof(cls), CS_HREDRAW | CS_VREDRAW, procedure, 0, 0, instance_,
                          LoadIconW(instance_, MAKEINTRESOURCEW(101)), LoadCursorW(nullptr, IDC_ARROW),
                          nullptr, nullptr, className, nullptr};
    if (!RegisterClassExW(&cls)) return 1;
    const auto dpi = GetDpiForSystem();
    if (!CreateWindowExW(0, className, de::appName, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                         CW_USEDEFAULT, CW_USEDEFAULT, ui::scale(920, dpi), ui::scale(640, dpi),
                         nullptr, nullptr, instance_, this)) return 1;
    ShowWindow(hwnd_, ui::restore_window_placement(hwnd_, de::settings, show));
    SetFocus(editor_);
    restore_session(file);
    ACCEL shortcuts[]{
        {FVIRTKEY | FALT, 'Z', toggleWrap}, {FVIRTKEY | FCONTROL, 'G', jumpLine},
        {FVIRTKEY | FCONTROL, 'F', focusFind}, {FVIRTKEY, VK_F3, findNext},
        {FVIRTKEY | FSHIFT, VK_F3, findPrevious},
        {FVIRTKEY | FCONTROL, 'O', openFile}, {FVIRTKEY | FCONTROL, 'S', saveFile},
        {FVIRTKEY | FCONTROL | FSHIFT, 'S', saveAs}, {FVIRTKEY | FCONTROL, 'N', newText},
        {FVIRTKEY | FCONTROL | FSHIFT, 'N', newMail},
        {FVIRTKEY | FCONTROL, 'B', markdownBold}, {FVIRTKEY | FCONTROL, 'I', markdownItalic}, {FVIRTKEY | FCONTROL, 'M', togglePreview}, {FVIRTKEY | FCONTROL, 'H', toggleHistory},
        {FVIRTKEY | FCONTROL, VK_OEM_MINUS, zoomOut}, {FVIRTKEY | FCONTROL, VK_SUBTRACT, zoomOut},
        {FVIRTKEY | FCONTROL, VK_OEM_PLUS, zoomIn}, {FVIRTKEY | FCONTROL, VK_ADD, zoomIn},
        {FVIRTKEY | FCONTROL | FSHIFT, VK_OEM_PLUS, zoomIn},
        {FVIRTKEY | FCONTROL, 'W', closeTab}, {FVIRTKEY | FCONTROL, VK_TAB, nextTab},
        {FVIRTKEY | FCONTROL | FSHIFT, VK_TAB, previousTab},
        {FVIRTKEY | FCONTROL, '0', resetZoom}, {FVIRTKEY | FCONTROL, VK_NUMPAD0, resetZoom}
    };
    const auto accel = CreateAcceleratorTableW(shortcuts, static_cast<int>(std::size(shortcuts)));
    MSG message{};
    BOOL result{};
    while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if (findOpen_ && message.message == WM_KEYDOWN) {
            if (message.wParam == VK_ESCAPE) { show_find(false); continue; }
            if (message.hwnd == findField_ && message.wParam == VK_RETURN) {
                command(GetKeyState(VK_SHIFT) < 0 ? findPrevious : findNext);
                continue;
            }
        }
        if (accel && TranslateAcceleratorW(hwnd_, accel, &message)) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (accel) DestroyAcceleratorTable(accel);
    return result < 0 ? 1 : static_cast<int>(message.wParam);
}

bool Window::init() {
    WNDCLASSW scintillaClass{};
    if (!GetClassInfoW(instance_, L"Scintilla", &scintillaClass) && !Scintilla_RegisterClasses(instance_)) return false;
    for (size_t i = 0; i < std::size(tools); ++i) {
        const auto& tool = tools[i];
        buttons_[i] = CreateWindowExW(0, L"BUTTON", tool.label, WS_CHILD | WS_VISIBLE | WS_TABSTOP |
            (tool.id == toggleWrap ? BS_CHECKBOX : 0),
            0, 0, 0, 0, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(tool.id)), instance_, nullptr);
        if (!buttons_[i] || !ui::style_tool_button(buttons_[i], core_, tool.icon, tool.form)) return false;
        ui::add_tooltip(buttons_[i], tool.hint);
    }
    SendMessageW(button(toggleWrap), BM_SETCHECK, wrap_ ? BST_CHECKED : BST_UNCHECKED, 0);
    ShowWindow(button(findPrevious), SW_HIDE);
    ShowWindow(button(findNext), SW_HIDE);
    if (!tabs_.create(hwnd_, instance_, documentTabsId, core_)) return false;
    toolbar_.attach(hwnd_, core_, de::settings);
    DragAcceptFiles(hwnd_, TRUE);
    appearance();
    return add_tab();
}

HWND Window::create_view(bool editing) {
    const auto view = CreateWindowExW(0, L"Scintilla", L"", WS_CHILD | WS_TABSTOP | WS_CLIPSIBLINGS |
                                     WS_VSCROLL | WS_HSCROLL, 0, 0, 0, 0, hwnd_, nullptr, instance_, nullptr);
    if (!view) return nullptr;
    sci(view, SCI_SETCODEPAGE, SC_CP_UTF8);
    sci(view, SCI_SETFONTQUALITY, SC_EFF_QUALITY_ANTIALIASED);
    sci(view, SCI_SETTABWIDTH, 4);
    tv::set_source_wrap(view, wrap_);
    sci(view, SCI_SETVIEWWS, whitespace_ ? SCWS_VISIBLEALWAYS : SCWS_INVISIBLE);
    sci(view, SCI_SETSCROLLWIDTHTRACKING, TRUE);
    sci(view, SCI_SETMARGINS, editing ? 1 : 0);
    if (editing) {
        if (!SetWindowSubclass(view, filter_key_char, 1, 0)) {
            DestroyWindow(view);
            return nullptr;
        }
        sci(view, SCI_SETMARGINTYPEN, 0, SC_MARGIN_NUMBER);
        sci(view, SCI_SETIDLESTYLING, SC_IDLESTYLING_TOVISIBLE);
        sci(view, SCI_FW3_SETAUTOINDENT, indent_);
        sci(view, SCI_SETMODEVENTMASK, SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT);
    } else {
        sci(view, SCI_SETREADONLY, TRUE);
    }
    return view;
}

bool Window::add_tab() {
    DocumentTab tab;
    do {
        tab.defaultName = L"제목 없음";
        const auto number = ++documentNumber_;
        if (number > 1) tab.defaultName += L" " + std::to_wstring(number);
    } while (std::any_of(documents_.begin(), documents_.end(),
                        [&](const auto& other) { return other.defaultName == tab.defaultName; }));
    if (documents_.size() == documents_.capacity())
        documents_.reserve(std::max<size_t>(1, documents_.capacity() * 2));
    tab.editor = create_view(true);
    if (!tab.editor) return false;
    const auto index = static_cast<int>(documents_.size());
    if (!tabs_.insert(index, tab.defaultName.c_str())) {
        DestroyWindow(tab.editor);
        return false;
    }
    documents_.push_back(std::move(tab));
    activate_tab(index);
    return true;
}

void Window::activate_tab(int index) {
    if (action_ || index < 0 || index >= static_cast<int>(documents_.size())) return;
    if (selectedTab_ != index) {
        if (editor_) ShowWindow(editor_, SW_HIDE);
        if (preview_) ShowWindow(preview_, SW_HIDE);
        selectedTab_ = index;
        editor_ = active().editor;
        preview_ = active().preview;
        if (active().appearanceGeneration != appearanceGeneration_) style_views();
        else apply_line_separators();
        apply_preferences();
        apply_zoom();
        lineDigits_ = 0;
        update_margin();
    }
    tabs_.select(index);
    update_title();
    show_preview(active().previewing);
    layout();
}

void Window::close_tab(int index) {
    if (action_ || index < 0 || index >= static_cast<int>(documents_.size())) return;
    auto& tab = documents_[index];
    if (!confirm_discard(tab)) return;
    flush_backup(tab);
    arm_backup_timer();
    const bool closingActive = index == selectedTab_;
    const auto editor = tab.editor, preview = tab.preview;
    if (closingActive) {
        editor_ = preview_ = nullptr;
        selectedTab_ = -1;
    } else if (index < selectedTab_) {
        --selectedTab_;
    }
    documents_.erase(documents_.begin() + index);
    tabs_.erase(index);
    if (preview) DestroyWindow(preview);
    DestroyWindow(editor);
    if (documents_.empty()) {
        if (!add_tab()) PostMessageW(hwnd_, WM_CLOSE, 0, 0);
    } else {
        if (closingActive) activate_tab(std::min(index, static_cast<int>(documents_.size()) - 1));
        else tabs_.select(selectedTab_);
    }
}

void Window::prepare_tab(int existing) {
    if (existing >= 0) {
        activate_tab(existing);
    } else if (!active().document.path.empty() || !active().backupPath.empty() || dirty() ||
               !active().selectedExtension.empty() || sci(editor_, SCI_GETLENGTH)) {
        if (!add_tab()) throw de::Error(L"문서 탭을 만들 수 없습니다.");
    }
}

int Window::find_document(const fs::path& path) const {
    for (size_t i = 0; i < documents_.size(); ++i) {
        const auto& tab = documents_[i];
        if (same_path(tab.document.path, path) || (tab.recovered && same_path(tab.backupOriginal, path)))
            return static_cast<int>(i);
    }
    return -1;
}

void Window::appearance() {
    if (!core_.update_resources(GetDpiForWindow(hwnd_), theme_)) return;
    core_.apply_window_theme(hwnd_);
    for (auto control : buttons_) {
        core_.set_font(control);
        InvalidateRect(control, nullptr, FALSE);
    }
    if (findField_) core_.set_font(findField_);
    tabs_.appearance();
    ++appearanceGeneration_;
    if (editor_) style_views();
    style_history_panel();
    core_.release_previous_fonts();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Window::style_views() {
    tv::style_source(editor_, core_, active().syntax, active().lexer);
    if (preview_) tv::style_source(preview_, core_, nullptr, {});
    for (auto view : {editor_, preview_}) {
        if (!view) continue;
        sci(view, SCI_SETMARGINLEFT, 0, core_.px(ui::space::sm));
        (void)ui::style_scrollbars(core_, view);
    }
    active().appearanceGeneration = appearanceGeneration_;
    apply_line_separators();
    lineDigits_ = 0;
    update_margin();
}

void Window::apply_line_separators() {
    for (auto view : {editor_, preview_}) {
        if (lineSeparators_) {
            const auto color = core_.high_contrast() ? core_.colors().text : core_.colors().line;
            sci(view, SCI_SETELEMENTCOLOUR, SC_ELEMENT_FW3_LINE_SEPARATOR, color | 0xff000000u);
        } else {
            sci(view, SCI_RESETELEMENTCOLOUR, SC_ELEMENT_FW3_LINE_SEPARATOR);
        }
    }
}

void Window::layout(bool placeToolbar) {
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int width = core_.dip(client.right);
    constexpr int b = ui::metrics::toolbarButton, row = ui::metrics::toolbarRow;
    constexpr int top = (row - b) / 2, edge = ui::space::sm, left = edge + b * 4;
    const int right = width - edge - 2 * b;
    const int extensionWidth = extension_available() ? 116 : 0;
    const Command fixed[]{newFile, openFile, saveFile, saveAs};
    for (int i = 0; i < static_cast<int>(std::size(fixed)); ++i)
        ui::place(button(fixed[i]), core_.rect(edge + b * i, top, edge + b * (i + 1), top + b));
    ShowWindow(button(chooseExtension), extensionWidth ? SW_SHOWNA : SW_HIDE);
    if (extensionWidth) ui::place(button(chooseExtension), core_.rect(right - extensionWidth, top, right, top + b));
    ui::place(button(toggleHistory), core_.rect(right, top, right + b, top + b));
    ui::place(button(settingsMenu), core_.rect(right + b, top, right + 2 * b, top + b));
    if (placeToolbar) {
        const ui::ToolbarLayout::Group search{
            {findField_, std::clamp(width - 190, 90, 190), {6, 5, 6, 5}},
            {button(findPrevious), b}, {button(findNext), b}};
        toolbar_.place(core_.rect(left + edge, top, right - extensionWidth - edge, top + b),
            {{{button(editView), 62}, {button(previewView), 82}}, {{button(zoomOut), b}, {button(zoomIn), b}},
             {{button(viewInTextView), b}}, {{button(markdownBold), b}, {button(markdownItalic), b},
              {button(markdownUnderline), b}, {button(markdownStrikethrough), b}},
             {{button(toggleWrap), 119}}, {{button(toggleFind), b}}, findOpen_ ? search : ui::ToolbarLayout::Group{}}, core_.px(edge), core_.px(width - edge));
    }
    barHeight_ = core_.px(row * static_cast<int>(toolbar_.rows()));
    contentTop_ = barHeight_ + core_.px(ui::tab_strip_height);
    ui::place(tabs_.window(), {0, barHeight_, client.right, contentTop_});
    status_ = {0, std::max<LONG>(contentTop_, client.bottom - core_.px(ui::metrics::detailsHeader)),
               client.right, client.bottom};
    historyLeft_ = client.right;
    if (historyOpen_ && historyList_) {
        const auto panel = std::clamp(width / 3, 188, 296);
        historyLeft_ -= core_.px(panel);
        const int y = core_.dip(contentTop_);
        const int x = width - panel + edge;
        ui::place(recentMode_, core_.rect(x, y + top, x + 83, y + top + b));
        ui::place(recoveryMode_, core_.rect(x + 83, y + top, x + 163, y + top + b));
        ui::place(historyList_, {historyLeft_ + core_.px(1), contentTop_ + core_.px(row), client.right, status_.top});
        RECT list{};
        GetClientRect(historyList_, &list);
        if (ListView_GetColumnWidth(historyList_, 0) != list.right)
            ListView_SetColumnWidth(historyList_, 0, list.right);
    }
    for (auto view : {editor_, preview_})
        if (view) ui::place(view, {0, contentTop_, historyLeft_, status_.top});
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Window::paint() {
    PAINTSTRUCT paint{};
    const auto dc = BeginPaint(hwnd_, &paint);
    RECT client{};
    GetClientRect(hwnd_, &client);
    ui::paint_toolbar(dc, {0, 0, client.right, barHeight_}, core_, {});
    toolbar_.paint(dc);
    if (findOpen_) ui::paint_toolbar_field(dc, toolbar_.item(6, 0), core_, GetFocus() == findField_, true);
    if (historyOpen_) {
        RECT panel{historyLeft_, contentTop_, client.right, status_.top};
        FillRect(dc, &panel, core_.surface_brush());
        ui::paint_toolbar(dc, {panel.left, panel.top, panel.right,
                               std::min<LONG>(panel.bottom, panel.top + core_.px(ui::metrics::toolbarRow))}, core_, {});
        SetDCBrushColor(dc, core_.colors().line);
        RECT divider{panel.left, panel.top, panel.left + 1, panel.bottom};
        FillRect(dc, &divider, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }
    ui::paint_toolbar(dc, status_, core_, {}, true);
    RECT left = status_, right = status_;
    left.left += core_.px(ui::space::md);
    left.right -= core_.px(150);
    right.right -= core_.px(ui::space::md);
    right.left = left.right;
    if (selectedTab_ < 0) {
        EndPaint(hwnd_, &paint);
        return;
    }
    const auto* text = !active().statusNote.empty() ? active().statusNote.c_str()
        : noMatch_ ? L"일치하는 항목이 없습니다."
        : active().previewing ? L"미리보기" : active().document.details.c_str();
    core_.text(dc, left, text, ui::Type::caption, core_.colors().muted);
    if (!active().previewing) {
        const auto position = sci(editor_, SCI_GETCURRENTPOS);
        const auto line = sci(editor_, SCI_LINEFROMPOSITION, position) + 1;
        const auto column = sci(editor_, SCI_GETCOLUMN, position) + 1;
        const auto location = std::to_wstring(line) + L"행, " + std::to_wstring(column) + L"열";
        core_.text(dc, right, location.c_str(), ui::Type::caption, core_.colors().muted,
                   DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_NOPREFIX);
    }
    EndPaint(hwnd_, &paint);
}

void Window::status() { InvalidateRect(hwnd_, &status_, FALSE); }

void Window::update_title() {
    const auto name = document_name();
    const auto extensionLabel = active().selectedExtension.empty() ? L"확장자 선택" : active().selectedExtension;
    SetWindowTextW(button(chooseExtension), extensionLabel.c_str());
    const auto title = (dirty() ? L"* " : L"") + name + L" - " + de::appName;
    SetWindowTextW(hwnd_, title.c_str());
    const auto tabTitle = (dirty() ? L"* " : L"") + name;
    const auto tabStatus = dirty() ? ui::TabStatus::modified
        : active().document.path.empty() ? ui::TabStatus::none : ui::TabStatus::saved;
    tabs_.update(selectedTab_, tabTitle.c_str(), tabStatus);
    for (const auto& tool : tools) {
        if (inline_command(tool.id)) continue;
        bool enabled = !action_;
        if (tool.id == viewInTextView) enabled = enabled && !active().document.path.empty();
        if (tool.id == zoomOut) enabled = enabled && zoom_ > minimumZoom;
        if (tool.id == zoomIn) enabled = enabled && zoom_ < maximumZoom;
        ui::set_tool_button_enabled(button(tool.id), enabled);
    }
    update_format_buttons();
}

void Window::update_format_buttons() {
    const auto selection = !action_ && !active().previewing && active().lexer == "markdown"
        ? inline_selection(editor_) : InlineSelection{};
    for (const auto& format : inlineFormats) {
        const auto control = button(format.command);
        ui::set_tool_button_enabled(control, selection.available);
        ui::set_tool_button_active(control, selection.available && selection.has(format.command));
    }
}

void Window::update_margin() {
    auto lines = sci(editor_, SCI_GETLINECOUNT);
    int digits = 2;
    for (lines /= 100; lines; lines /= 10) ++digits;
    if (digits == lineDigits_) return;
    lineDigits_ = digits;
    const std::string sample(digits, '9');
    const auto width = sci(editor_, SCI_TEXTWIDTH, STYLE_LINENUMBER, reinterpret_cast<LPARAM>(sample.c_str()));
    sci(editor_, SCI_SETMARGINWIDTHN, 0, width + core_.px(ui::space::md));
}

void Window::set_syntax(const tv::SyntaxProfile* profile) {
    if (active().syntax == profile) return;
    active().syntax = profile;
    const auto* name = profile ? profile->lexer : "";
    active().lexer = tv::set_source_lexer(editor_, profile, name) ? name : "";
    tv::style_source(editor_, core_, active().syntax, active().lexer);
    lineDigits_ = 0;
    update_margin();
    InvalidateRect(editor_, nullptr, FALSE);
}

void Window::apply_zoom() {
    applyingZoom_ = true;
    for (auto view : {editor_, preview_}) if (view) sci(view, SCI_SETZOOM, zoom_);
    applyingZoom_ = false;
    lineDigits_ = 0;
    update_margin();
}

void Window::set_zoom(int points) {
    const auto zoom = std::clamp(points, minimumZoom, maximumZoom);
    if (zoom_ != zoom) {
        zoom_ = zoom;
        (void)ui::write_setting(de::settings, L"TextPoints", defaultTextPoints + zoom_);
    }
    apply_zoom();
    update_title();
}

void Window::show_preview(bool show) {
    noMatch_ = false;
    active().previewing = show;
    ShowWindow(editor_, show ? SW_HIDE : SW_SHOWNA);
    if (preview_) ShowWindow(preview_, show ? SW_SHOWNA : SW_HIDE);
    ui::set_tool_button_active(button(editView), !show);
    ui::set_tool_button_active(button(previewView), show);
    update_format_buttons();
    SetFocus(show ? preview_ : editor_);
    status();
}

void Window::report(const std::wstring& error) const {
    MessageBoxW(hwnd_, error.c_str(), de::appName, MB_OK | MB_ICONERROR);
}

std::string Window::buffer(HWND view) {
    const auto size = static_cast<size_t>(sci(view, SCI_GETLENGTH));
    if (size > de::maxTextBytes) throw de::Error(L"파일이 편집 가능한 크기를 초과합니다.");
    const auto data = reinterpret_cast<const char*>(sci(view, SCI_GETCHARACTERPOINTER));
    if (!size) return {};
    if (!data) throw de::Error(L"편집 내용을 읽을 수 없습니다.");
    return {data, size};
}

std::wstring Window::document_name(const DocumentTab& tab) {
    if (tab.document.path.has_extension()) return tab.document.path.filename().native();
    auto name = tab.document.path.empty()
        ? (tab.suggestedStem.empty() ? tab.defaultName : tab.suggestedStem)
        : tab.document.path.filename().native();
    name += tab.selectedExtension;
    return name;
}

void Window::choose_extension() {
    if (!extension_available()) return;
    const auto chosen = de::choose_extension(hwnd_, button(chooseExtension), core_, active().selectedExtension);
    if (!chosen) return;
    if (chosen->mail) {
        de::new_mail_document();
        return;
    }
    if (chosen->extension == active().selectedExtension) return;
    active().selectedExtension = chosen->extension;
    de::remember_extension(active().selectedExtension);
    set_syntax(source_syntax(document_name(), buffer()));
    if (dirty() || !active().backupPath.empty()) note_edit();
    if (active().previewing) show_preview(false);
    update_title();
}

void Window::note_edit() {
    noMatch_ = false;
    const bool first = !active().backupDeadline;
    active().revision = ++nextBackupRevision_;
    active().backupDeadline = GetTickCount64() + backupDelay;
    if (first) arm_backup_timer();
}

void Window::arm_backup_timer() {
    KillTimer(hwnd_, backupTimer);
    ULONGLONG next{};
    for (const auto& tab : documents_)
        if (tab.backupDeadline && (!next || tab.backupDeadline < next)) next = tab.backupDeadline;
    if (!next) return;
    const auto now = GetTickCount64();
    if (!SetTimer(hwnd_, backupTimer, next > now ? static_cast<UINT>(next - now) : 1, nullptr) && selectedTab_ >= 0) {
        active().statusNote = L"자동 저장 타이머를 시작할 수 없습니다.";
        status();
    }
}

void Window::flush_backup(DocumentTab& tab) {
    if (!tab.backupDeadline) return;
    tab.backupDeadline = 0;
    save_backup_now(tab);
}

void Window::save_backup_now(DocumentTab& tab) {
    if (tab.backup_discarded() || tab.revision == tab.savedRevision || tab.revision == tab.queuedRevision) return;
    try {
        queue_backup(tab, buffer(tab.editor));
    } catch (const std::exception&) {
        tab.statusNote = L"복구본을 자동 저장할 수 없습니다.";
        status();
    }
}

void Window::queue_backup(DocumentTab& tab, std::string text, bool baseline) {
    try {
        if (tab.backupPath.empty())
            tab.backupPath = tab.backupOriginal.empty() ? de::new_backup_path() : de::named_backup_path(tab.backupOriginal);
        backupWriter_.submit(hwnd_, backupCompleted,
            {{tab.backupPath, tab.backupOriginal, document_name(tab), {}, tab.dirty()},
             std::move(text), baseline, baseline ? 0 : tab.revision});
        if (!baseline) tab.queuedRevision = tab.revision;
    } catch (const std::exception&) {
        tab.statusNote = L"복구본을 자동 저장할 수 없습니다.";
        status();
    }
}

void Window::collect_backups() {
    bool updated = false;
    for (auto& result : backupWriter_.take_results()) {
        for (auto& tab : documents_) {
            if (tab.backupPath != result.info.copy || (result.revision && result.revision != tab.revision)) continue;
            if (result.revision) {
                tab.queuedRevision = 0;
                if (result.saved) tab.savedRevision = result.revision;
            }
            if (!result.saved) tab.statusNote = L"복구본을 자동 저장할 수 없습니다.";
            else if (tab.statusNote == L"복구본을 자동 저장할 수 없습니다.") tab.statusNote.clear();
            status();
        }
        if (result.saved && (historyLoaded_ || historyOpen_)) {
            merge_history(std::move(result.info));
            updated = true;
        }
    }
    if (updated && historyOpen_) populate_history();
}

void Window::close_window() {
    collect_backups();
    bool waiting = false;
    for (auto& tab : documents_) {
        if (tab.dirty() && !tab.backup_discarded() && tab.revision != tab.savedRevision) {
            tab.backupDeadline = 0;
            save_backup_now(tab);
            waiting = true;
        } else if (tab.backupDeadline) {
            flush_backup(tab);
            if (tab.revision != tab.savedRevision) waiting = true;
        }
    }
    KillTimer(hwnd_, backupTimer);
    if (waiting) start(Action::exit, [this](Result&) { backupWriter_.finish(); });
    else save_session_and_close();
}

void Window::save_session_and_close() {
    std::vector<de::SessionTab> entries;
    entries.reserve(documents_.size());
    for (size_t i = 0; i < documents_.size(); ++i) {
        const auto& tab = documents_[i];
        const bool discarded = tab.backup_discarded();
        const bool recovery = tab.dirty() && !discarded;
        if (discarded && tab.dirty() && tab.document.path.empty() && tab.backupOriginal.empty()) continue;
        const auto position = [&](UINT message) { return static_cast<uint32_t>(sci(tab.editor, message)); };
        entries.push_back({tab.document.path.empty() ? tab.backupOriginal : tab.document.path,
                           discarded ? fs::path{} : tab.backupPath, document_name(tab),
                           position(SCI_GETCURRENTPOS), position(SCI_GETANCHOR), position(SCI_GETFIRSTVISIBLELINE),
                           recovery, static_cast<int>(i) == selectedTab_, discarded});
    }
    if (!de::write_session(entries)) {
        update_title();
        status();
        report(L"열려 있는 탭을 기록할 수 없습니다. 창을 열어 둡니다.");
        return;
    }
    ui::save_window_placement(hwnd_, de::settings);
    DestroyWindow(hwnd_);
}

void load_recovery(const fs::path& copy, Result& result) {
    auto saved = de::read_backup(copy);
    result.document.text = std::move(saved.text);
    result.backup = std::move(saved.info);
    result.document.details = L"복구본  ·  UTF-8";
    result.recoveredName = fs::path(result.backup.name).filename().native();
    if (result.recoveredName.empty()) result.recoveredName = L"복구한 문서";
    result.syntax = source_syntax(result.recoveredName, result.document.text);
}

void Window::restore_session(const fs::path& file) {
    if (!file.empty()) pendingOpen_.push_back(file);
    try {
        for (auto& tab : de::read_session()) pendingRestore_.push_back(std::move(tab));
    } catch (const std::exception&) {
        restoreFailed_ = true;
    }
    restore_next();
}

void Window::restore_next() {
    if (pendingRestore_.empty()) {
        if (restoredSelection_ >= 0) activate_tab(restoredSelection_);
        else if (restoredCount_) activate_tab(0);
        if (restoreFailed_) {
            active().statusNote = L"이전 탭 일부를 복원할 수 없습니다.";
            status();
        }
        restoredCount_ = 0;
        restoredSelection_ = -1;
        restoreFailed_ = false;
        open_next();
        return;
    }
    auto tab = std::move(pendingRestore_.front());
    pendingRestore_.pop_front();
    start(Action::restore, [cli = cli_, tab = std::move(tab)](Result& result) mutable {
        result.sessionTab = std::move(tab);
        const auto& entry = result.sessionTab;
        if (entry.recovery) {
            load_recovery(entry.backup, result);
        } else if (!entry.original.empty()) {
            std::error_code error;
            if (!entry.backup.empty() && !fs::exists(entry.original, error) && !error) {
                load_recovery(entry.backup, result);
                return;
            }
            result.document = de::load(cli, entry.original);
            result.syntax = source_syntax(result.document.path, result.document.text);
            if (!entry.noBackup) {
                try { result.backup.copy = de::named_backup_path(result.document.path); }
                catch (const std::exception&) {}
            }
        } else {
            result.syntax = source_syntax(entry.name, {});
        }
    });
}

bool Window::create_history_panel() {
    const auto mode_button = [&](Command id, const wchar_t* title, Icon icon) {
        const auto control = CreateWindowExW(0, L"BUTTON", title, WS_CHILD | WS_TABSTOP, 0, 0, 0, 0,
            hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_, nullptr);
        if (!control) return static_cast<HWND>(nullptr);
        if (!ui::style_tool_button(control, core_, icon, Label::segment)) {
            DestroyWindow(control);
            return static_cast<HWND>(nullptr);
        }
        return control;
    };
    historyList_ = CreateWindowExW(0, WC_LISTVIEWW, L"최근 파일",
        WS_CHILD | WS_TABSTOP | LVS_REPORT | LVS_NOCOLUMNHEADER | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_SHAREIMAGELISTS,
        0, 0, 0, 0, hwnd_, nullptr, instance_, nullptr);
    recentMode_ = mode_button(recentMode, L"최근 파일", Icon::files);
    recoveryMode_ = mode_button(recoveryMode, L"복구본", Icon::restore);
    if (!historyList_ || !recentMode_ || !recoveryMode_) {
        for (auto child : {historyList_, recentMode_, recoveryMode_}) if (child) DestroyWindow(child);
        historyList_ = recentMode_ = recoveryMode_ = nullptr;
        return false;
    }
    style_history_panel();
    ListView_SetExtendedListViewStyle(historyList_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
    LVCOLUMNW column{};
    column.mask = LVCF_WIDTH;
    column.cx = 1;
    ListView_InsertColumn(historyList_, 0, &column);
    return true;
}

void Window::style_history_panel() {
    if (!historyList_) return;
    for (auto child : {historyList_, recentMode_, recoveryMode_}) {
        core_.set_font(child);
        InvalidateRect(child, nullptr, FALSE);
    }
    (void)ui::style_list(core_, historyList_);
    (void)historyRowSize_.reset(historyList_, core_.dpi(), ui::summary_row_height);
}

void Window::toggle_history(bool show) {
    if (!historyList_ && show && !create_history_panel()) throw de::Error(L"히스토리를 표시할 수 없습니다.");
    historyOpen_ = show;
    ui::set_tool_button_active(button(toggleHistory), show);
    for (auto child : {historyList_, recentMode_, recoveryMode_}) ShowWindow(child, show ? SW_SHOWNA : SW_HIDE);
    layout();
    if (!show) {
        SetFocus(active().previewing ? preview_ : editor_);
        return;
    }
    populate_history();
    SetFocus(historyList_);
    if (!historyLoaded_) start(Action::history, [](Result& result) { result.history = de::read_history(); });
}

void Window::merge_history(de::BackupInfo info) {
    const auto existing = std::lower_bound(history_.begin(), history_.end(), info.copy,
        [](const auto& entry, const auto& path) { return entry.copy < path; });
    if (existing == history_.end() || existing->copy != info.copy) history_.insert(existing, std::move(info));
    else if (CompareFileTime(&existing->updated, &info.updated) <= 0) *existing = std::move(info);
}

std::wstring history_summary(const de::BackupInfo& entry, bool recovery) {
    SYSTEMTIME utc{}, local{};
    wchar_t date[64]{}, time[64]{};
    if (FileTimeToSystemTime(&entry.updated, &utc) && SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local)) {
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &local, nullptr, date, std::size(date), nullptr);
        GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &local, nullptr, time, std::size(time));
    }
    const auto folder = entry.original.empty() ? L"저장 전 문서" : entry.original.parent_path().filename().native();
    auto summary = std::wstring(date) + L" " + time + L"  ·  " + folder;
    if (recovery && entry.edited) summary += L"  ·  편집본";
    return summary;
}

void Window::populate_history() {
    if (!historyOpen_) return;
    historyRows_.clear();
    for (size_t i = 0; i < history_.size(); ++i)
        if (recoveryModeActive_ ? history_[i].available : !history_[i].original.empty()) historyRows_.push_back(i);
    std::stable_sort(historyRows_.begin(), historyRows_.end(), [&](size_t a, size_t b) {
        return CompareFileTime(&history_[a].updated, &history_[b].updated) > 0;
    });
    if (!recoveryModeActive_) {
        const auto byPath = [](const auto& a, const auto& b) {
            return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
        };
        std::set<std::wstring, decltype(byPath)> paths(byPath);
        std::erase_if(historyRows_, [&](size_t i) { return !paths.insert(history_[i].original.native()).second; });
    }
    if (historyRows_.size() > 100) historyRows_.resize(100);
    historySummaries_.clear();
    historySummaries_.reserve(historyRows_.size());
    for (auto i : historyRows_) historySummaries_.push_back(history_summary(history_[i], recoveryModeActive_));
    ui::set_tool_button_active(recentMode_, !recoveryModeActive_);
    ui::set_tool_button_active(recoveryMode_, recoveryModeActive_);
    SetWindowTextW(historyList_, recoveryModeActive_ ? L"복구본" : L"최근 파일");
    SendMessageW(historyList_, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(historyList_);
    for (size_t i = 0; i < historyRows_.size(); ++i) {
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = static_cast<int>(i);
        item.pszText = history_[historyRows_[i]].name.data();
        ListView_InsertItem(historyList_, &item);
    }
    SendMessageW(historyList_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(historyList_, nullptr, FALSE);
}


void Window::activate_history(int row) {
    if (action_ || row < 0 || static_cast<size_t>(row) >= historyRows_.size()) return;
    auto entry = history_[historyRows_[row]];
    if (recoveryModeActive_) recover(std::move(entry));
    else open(std::move(entry.original));
}

RECT Window::history_remove_rect(int row) const {
    RECT item{}, client{};
    if (!recoveryModeActive_ || row < 0 || !ListView_GetItemRect(historyList_, row, &item, LVIR_BOUNDS) ||
        !GetClientRect(historyList_, &client)) return {};
    const auto extent = core_.px(ui::metrics::toolbarButton);
    const LONG top = (item.top + item.bottom - extent) / 2;
    const LONG right = client.right - core_.px(ui::space::xs);
    return {right - extent, top, right, top + extent};
}

void Window::remove_recovery(int row) {
    if (action_ || !recoveryModeActive_ || row < 0 || static_cast<size_t>(row) >= historyRows_.size()) return;
    const auto entry = history_[historyRows_[row]];
    const auto message = L"이 복구본을 삭제하시겠습니까?\r\n" + entry.name +
        L"\r\n\r\n열려 있는 문서는 계속 편집할 수 있습니다. 이후 변경 사항은 다시 자동 저장됩니다.";
    if (MessageBoxW(hwnd_, message.c_str(), L"복구본 삭제", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
        return;
    KillTimer(hwnd_, backupTimer);
    start(Action::removeRecovery, [this, path = entry.copy](Result& result) {
        result.backup.copy = path;
        backupWriter_.finish();
        if (auto recent = de::delete_backup(path)) result.history.push_back(std::move(*recent));
    });
}

LRESULT Window::history_notification(const NMHDR& notice) {
    const auto index = [&](int row) -> const de::BackupInfo* {
        return row >= 0 && static_cast<size_t>(row) < historyRows_.size()
            ? &history_[historyRows_[row]] : nullptr;
    };
    const auto* data = &notice;
    switch (notice.code) {
    case NM_CUSTOMDRAW: {
        const auto& draw = *reinterpret_cast<const NMLVCUSTOMDRAW*>(data);
        if (draw.nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
        if (draw.nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
            if (const auto* entry = index(static_cast<int>(draw.nmcd.dwItemSpec))) {
                const auto painted = ui::draw_report_summary(core_, draw, entry->name.c_str(),
                    historySummaries_[draw.nmcd.dwItemSpec].c_str(),
                    recoveryModeActive_ ? ui::metrics::toolbarButton : 0);
                if (recoveryModeActive_) {
                    const auto bounds = history_remove_rect(static_cast<int>(draw.nmcd.dwItemSpec));
                    const auto inset = core_.px((ui::metrics::toolbarButton - ui::metrics::commandIcon) / 2);
                    const bool selected = (draw.nmcd.uItemState & CDIS_SELECTED) != 0;
                    const auto color = core_.high_contrast() && selected ? core_.colors().onAccent : core_.colors().error;
                    ui::draw_tool_icon(draw.nmcd.hdc, core_, Icon::remove,
                                       {bounds.left + inset, bounds.top + inset}, color);
                }
                return painted;
            }
        }
        return CDRF_DODEFAULT;
    }
    case NM_CLICK: {
        const auto& click = *reinterpret_cast<const NMITEMACTIVATE*>(data);
        const auto remove = history_remove_rect(click.iItem);
        if (PtInRect(&remove, click.ptAction)) remove_recovery(click.iItem);
        else activate_history(click.iItem);
        break;
    }
    case LVN_KEYDOWN: {
        const auto key = reinterpret_cast<const NMLVKEYDOWN*>(data)->wVKey;
        const auto row = ListView_GetNextItem(historyList_, -1, LVNI_SELECTED);
        if (key == VK_RETURN) activate_history(row);
        else if (key == VK_DELETE) remove_recovery(row);
        break;
    }
    case LVN_GETINFOTIPW: {
        auto& tip = *reinterpret_cast<NMLVGETINFOTIPW*>(const_cast<NMHDR*>(data));
        if (const auto* entry = index(tip.iItem)) {
            POINT point{};
            GetCursorPos(&point);
            ScreenToClient(historyList_, &point);
            const auto remove = history_remove_rect(tip.iItem);
            auto text = PtInRect(&remove, point) ? std::wstring(L"복구본 삭제") : historySummaries_[tip.iItem];
            if (!entry->original.empty()) text += L"\r\n" + entry->original.native();
            lstrcpynW(tip.pszText, text.c_str(), tip.cchTextMax);
        }
        break;
    }
    case LVN_GETEMPTYMARKUP: {
        auto& markup = *reinterpret_cast<NMLVEMPTYMARKUP*>(const_cast<NMHDR*>(data));
        markup.dwFlags = EMF_CENTERED;
        const auto text = action_ == Action::history ? L"히스토리를 불러오는 중…"
            : recoveryModeActive_ ? L"복구본이 없습니다." : L"최근에 연 파일이 없습니다.";
        lstrcpynW(markup.szMarkup, text, ARRAYSIZE(markup.szMarkup));
        return TRUE;
    }
    }
    return 0;
}

void Window::recover(de::BackupInfo info) {
    int existing = -1;
    for (size_t i = 0; i < documents_.size(); ++i) {
        const auto& tab = documents_[i];
        if (tab.backupPath != info.copy) continue;
        existing = static_cast<int>(i);
        if (tab.recovered || tab.dirty()) {
            activate_tab(existing);
            return;
        }
        break;
    }
    start(Action::recover, [info = std::move(info), existing](Result& result) {
        result.existingTab = existing;
        load_recovery(info.copy, result);
    });
}


void Window::reset(de::Document document, const tv::SyntaxProfile* profile, de::BackupInfo backup,
                   std::wstring recoveredName, bool remember, bool baseline) {
    flush_backup(active());
    active().backupPath = std::move(backup.copy);
    active().backupOriginal = backup.original.empty() ? document.path : std::move(backup.original);
    active().recovered = !recoveredName.empty();
    active().revision = ++nextBackupRevision_;
    active().queuedRevision = 0;
    active().savedRevision = active().recovered ? active().revision : 0;
    const fs::path suggested(recoveredName);
    active().selectedExtension = suggested.extension().native();
    active().suggestedStem = suggested.stem().native();
    changingText_ = true;
    set_text(editor_, document.text);
    changingText_ = false;
    auto text = std::move(document.text);
    active().document = std::move(document);
    set_syntax(profile);
    active().statusNote.clear();
    update_title();
    update_margin();
    show_preview(false);
    layout();
    if (!active().document.path.empty()) {
        if (remember) de::remember_extension(active().document.path.extension().native());
        if (baseline) queue_backup(active(), std::move(text), true);
    }
}

bool Window::confirm_discard(const DocumentTab& tab) {
    if (!tab.dirty()) return true;
    const auto answer = MessageBoxW(hwnd_, L"원본 파일에 변경 내용을 저장하지 않고 계속하시겠습니까?",
                                    de::appName, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
    return answer == IDYES;
}

void Window::open_files(std::vector<fs::path> files) {
    for (auto& file : files) pendingOpen_.push_back(std::move(file));
    open_next();
}

void Window::open_next() {
    while (!action_ && !pendingOpen_.empty()) {
        auto file = std::move(pendingOpen_.front());
        pendingOpen_.pop_front();
        open(std::move(file));
    }
}

void Window::open(fs::path path) {
    if (de::is_read_only_format(path)) {
        start(Action::viewer, [cli = cli_, path = std::move(path)](Result&) { de::open_in_textview(cli, path); });
        return;
    }
    path = fs::absolute(path).lexically_normal();
    if (const auto existing = find_document(path); existing >= 0) {
        activate_tab(existing);
        return;
    }
    std::vector<fs::path> openFiles;
    openFiles.reserve(documents_.size());
    for (const auto& tab : documents_)
        openFiles.push_back(tab.recovered ? tab.backupOriginal : tab.document.path);
    start(Action::open, [cli = cli_, path = std::move(path), openFiles = std::move(openFiles)](Result& result) {
        std::error_code error;
        const auto canonical = fs::canonical(path, error);
        if (!error) {
            for (size_t i = 0; i < openFiles.size(); ++i) {
                if (!same_path(openFiles[i], canonical)) continue;
                result.existingTab = static_cast<int>(i);
                return;
            }
        }
        result.document = de::load(cli, path);
        result.syntax = source_syntax(result.document.path, result.document.text);
        try {
            result.backup.copy = de::named_backup_path(result.document.path);
        } catch (const std::exception&) {
        }
    });
}

void Window::save(bool as) {
    const bool dialog = as || active().document.path.empty() || (extension_available() && !active().selectedExtension.empty());
    if (!dialog && !dirty()) return;
    if (!dialog && !active().document.exact)
        throw de::Error(L"원본 바이트를 그대로 저장할 수 없는 인코딩입니다. 다른 이름으로 저장하세요.");
    ui::SaveSelection selection;
    if (dialog) {
        auto name = document_name();
        auto format = formats[0];
        auto config = saveDialog;
        const auto extension = active().selectedExtension.empty() ? std::wstring(L"txt") : active().selectedExtension.substr(1);
        format.extension = extension.c_str();
        config.formats = {&format, 1};
        const auto result = ui::choose_save_file(hwnd_, config, active().document.path.parent_path(), name.c_str(), selection);
        if (result == S_FALSE) return;
        if (FAILED(result)) throw de::Error(L"저장 대화상자를 열 수 없습니다.");
    } else {
        selection.path = active().document.path;
        selection.replace = true;
    }
    std::error_code error;
    auto expected = std::optional<de::FileStamp>{};
    if (!active().document.path.empty() &&
        (_wcsicmp(active().document.path.c_str(), selection.path.c_str()) == 0 ||
         fs::equivalent(active().document.path, selection.path, error))) {
        if (!active().document.exact) throw de::Error(L"원본 바이트를 그대로 저장할 수 없습니다. 새 파일 이름을 선택하세요.");
        expected = active().document.stamp;
    }
    const auto other = find_document(selection.path);
    if (other >= 0 && other != selectedTab_)
        throw de::Error(L"이 파일이 다른 탭에 열려 있습니다. 다른 이름을 선택하세요.");
    if (selection.replace && other < 0) {
        std::error_code pathError;
        const auto canonical = fs::canonical(selection.path, pathError);
        const auto match = pathError ? -1 : find_document(canonical);
        if (match >= 0 && match != selectedTab_)
            throw de::Error(L"이 파일이 다른 탭에 열려 있습니다. 다른 이름을 선택하세요.");
    }
    const auto encoding = expected ? active().document.encoding : de::Encoding{};
    const bool sameOrigin = !active().backupOriginal.empty() &&
        CompareStringOrdinal(active().backupOriginal.c_str(), -1, selection.path.c_str(), -1, TRUE) == CSTR_EQUAL;
    const auto retainedBackup = (expected || sameOrigin || (active().backupOriginal.empty() && !selection.replace))
        ? active().backupPath : fs::path{};
    start(Action::save, [text = buffer(), selection, encoding, expected, dialog, retainedBackup](Result& result) mutable {
        result.syntax = source_syntax(selection.path, text);
        result.stamp = de::save(selection.path, text, encoding, selection.replace, expected ? &*expected : nullptr);
        result.selection = selection;
        result.encoding = encoding;
        result.saveAs = dialog;
        result.reencoded = !expected;
        result.savedText = std::move(text);
        result.backup.copy = retainedBackup;
        if (result.backup.copy.empty()) {
            try {
                result.backup.copy = de::named_backup_path(selection.path);
            } catch (const std::exception&) {
            }
        }
    });
}

void Window::apply_preferences() {
    for (auto view : {editor_, preview_}) {
        if (!view) continue;
        tv::set_source_wrap(view, wrap_);
        sci(view, SCI_SETVIEWWS, whitespace_ ? SCWS_VISIBLEALWAYS : SCWS_INVISIBLE);
    }
    sci(editor_, SCI_FW3_SETAUTOINDENT, indent_);
}

void Window::show_find(bool show) {
    const auto view = active().previewing ? preview_ : editor_;
    if (show && !findField_) {
        findField_ = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
            0, 0, 0, 0, hwnd_, reinterpret_cast<HMENU>(findField), instance_, nullptr);
        if (!findField_) return;
        core_.set_font(findField_);
        SendMessageW(findField_, EM_SETLIMITTEXT, 32767, 0);
        SendMessageW(findField_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"문서에서 찾기"));
    }
    noMatch_ = false;
    findOpen_ = show;
    ui::set_tool_button_active(button(toggleFind), show);
    layout();
    for (const auto control : {findField_, button(findPrevious), button(findNext)})
        ShowWindow(control, show ? SW_SHOWNA : SW_HIDE);
    if (!show) {
        SetFocus(view);
        return;
    }
    const auto length = sci(view, SCI_GETSELTEXT);
    if (length > 1 && length <= 32768 && sci(view, SCI_GETSELECTIONS) == 1) {
        std::string selected(length, '\0');
        sci(view, SCI_GETSELTEXT, 0, reinterpret_cast<LPARAM>(selected.data()));
        selected.pop_back();
        if (selected.find_first_of("\r\n") == std::string::npos)
            SetWindowTextW(findField_, de::from_utf8(selected).c_str());
    }
    SetFocus(findField_);
    SendMessageW(findField_, EM_SETSEL, 0, -1);
}

void Window::find_match(bool backwards) {
    if (!findField_ || !GetWindowTextLengthW(findField_)) {
        show_find(true);
        return;
    }
    std::wstring query(GetWindowTextLengthW(findField_) + 1, L'\0');
    query.resize(GetWindowTextW(findField_, query.data(), static_cast<int>(query.size())));
    const auto needle = de::to_utf8(query);
    const auto view = active().previewing ? preview_ : editor_;
    const auto start = sci(view, backwards ? SCI_GETSELECTIONSTART : SCI_GETSELECTIONEND);
    const auto length = sci(view, SCI_GETLENGTH);
    const auto search = [&](LRESULT from, LRESULT to) {
        sci(view, SCI_SETTARGETRANGE, from, to);
        return sci(view, SCI_SEARCHINTARGET, needle.size(), reinterpret_cast<LPARAM>(needle.data())) >= 0;
    };
    sci(view, SCI_SETSEARCHFLAGS, 0);
    const auto end = backwards ? 0 : length;
    const auto beginning = backwards ? length : 0;
    noMatch_ = !search(start, end) && (start == beginning || !search(beginning, end));
    if (!noMatch_) {
        sci(view, SCI_SETSEL, sci(view, SCI_GETTARGETSTART), sci(view, SCI_GETTARGETEND));
        sci(view, SCI_SCROLLCARET);
    }
    status();
}

void Window::command(Command id) {
    if (action_ || documents_.empty()) return;
    switch (id) {
    case newFile: {
        const auto button = GetDlgItem(hwnd_, newFile);
        RECT bounds{};
        GetWindowRect(button, &bounds);
        const auto menu = CreatePopupMenu();
        if (!menu) throw de::Error(L"문서 유형 메뉴를 열 수 없습니다.");
        AppendMenuW(menu, MF_STRING, newText, L"텍스트 문서\tCtrl+N");
        AppendMenuW(menu, MF_STRING, newMail, L"메일\tCtrl+Shift+N");
        const auto selected = ui::track_popup_menu(core_, menu, TPM_LEFTALIGN | TPM_TOPALIGN,
            bounds.left, bounds.bottom, hwnd_, {{newText,Icon::newFile},{newMail,Icon::mailForward}}, button);
        DestroyMenu(menu);
        if (selected) command(static_cast<Command>(selected));
        break;
    }
    case newMail: de::new_mail_document(); break;
    case newText:
        if (!add_tab()) throw de::Error(L"문서 탭을 만들 수 없습니다.");
        break;
    case closeTab: close_tab(selectedTab_); break;
    case nextTab:
        activate_tab((selectedTab_ + 1) % static_cast<int>(documents_.size()));
        break;
    case previousTab:
        activate_tab((selectedTab_ + static_cast<int>(documents_.size()) - 1) % static_cast<int>(documents_.size()));
        break;
    case openFile: {
        std::vector<fs::path> paths;
        const auto choice = ui::choose_open_files(hwnd_, openDialog, paths, L"문서 열기", nullptr, nullptr);
        if (FAILED(choice)) throw de::Error(L"열기 대화상자를 사용할 수 없습니다.");
        if (choice == S_OK) open_files(std::move(paths));
        break;
    }
    case saveFile: save(false); break;
    case saveAs: save(true); break;
    case chooseExtension: choose_extension(); break;
    case toggleHistory: toggle_history(!historyOpen_); break;
    case recentMode: case recoveryMode:
        recoveryModeActive_ = id == recoveryMode;
        populate_history();
        SetFocus(historyList_);
        break;
    case toggleWrap:
        wrap_ = !wrap_;
        SendMessageW(button(toggleWrap), BM_SETCHECK, wrap_ ? BST_CHECKED : BST_UNCHECKED, 0);
        apply_preferences();
        if (!ui::write_setting(tv::wrapSettings, L"WordWrap", wrap_)) report(L"자동 줄바꿈 설정을 저장할 수 없습니다.");
        SetFocus(active().previewing ? preview_ : editor_);
        break;
    case toggleIndent:
        indent_ = !indent_;
        apply_preferences();
        if (!ui::write_setting(de::settings, L"AutoIndent", indent_)) report(L"들여쓰기 설정을 저장할 수 없습니다.");
        break;
    case toggleWhitespace:
        whitespace_ = !whitespace_;
        apply_preferences();
        if (!ui::write_setting(de::settings, L"Whitespace", whitespace_)) report(L"공백 표시 설정을 저장할 수 없습니다.");
        break;
    case toggleFind: show_find(!findOpen_); break;
    case focusFind: show_find(true); break;
    case findPrevious: case findNext: find_match(id == findPrevious); break;
    case jumpLine: {
        const auto view = active().previewing ? preview_ : editor_;
        const auto current = sci(view, SCI_LINEFROMPOSITION, sci(view, SCI_GETCURRENTPOS)) + 1;
        if (const auto line = ui::choose_line_number(hwnd_, theme_, current, sci(view, SCI_GETLINECOUNT))) {
            sci(view, SCI_GOTOLINE, *line - 1);
            SetFocus(view);
        }
        break;
    }
    case zoomOut: set_zoom(zoom_ - 1); break;
    case zoomIn: set_zoom(zoom_ + 1); break;
    case resetZoom: set_zoom(0); break;
    case markdownBold: case markdownItalic: case markdownUnderline: case markdownStrikethrough:
        if (!active().previewing && active().lexer == "markdown") {
            toggle_inline_format(editor_, id);
            update_format_buttons();
            SetFocus(editor_);
        }
        break;
    case viewInTextView:
        if (!active().document.path.empty())
            start(Action::viewer, [cli = cli_, path = active().document.path](Result&) { de::open_in_textview(cli, path); });
        break;
    case togglePreview:
        command(active().previewing ? editView : previewView);
        break;
    case editView:
        active().statusNote.clear();
        show_preview(false);
        break;
    case previewView:
        if (!active().previewing)
            start(Action::preview, [cli = cli_, name = fs::path(document_name()), text = buffer()](Result& result) {
                result.rendered = render_draft(cli, name, text);
            });
        break;
    case settingsMenu: {
        const auto menu = CreatePopupMenu();
        if (!menu) break;
        AppendMenuW(menu, MF_STRING | (theme_ == ui::Theme::light ? MF_CHECKED : 0), lightTheme, L"밝은 테마");
        AppendMenuW(menu, MF_STRING | (theme_ == ui::Theme::dark ? MF_CHECKED : 0), darkTheme, L"어두운 테마");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | (lineSeparators_ ? MF_CHECKED : 0),
                    toggleLineSeparators, L"라인에 줄 표시");
        AppendMenuW(menu, MF_STRING | (whitespace_ ? MF_CHECKED : 0), toggleWhitespace, L"공백과 탭 표시");
        AppendMenuW(menu, MF_STRING | (indent_ ? MF_CHECKED : 0), toggleIndent, L"자동 들여쓰기");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, jumpLine, L"줄로 이동\tCtrl+G");
        RECT anchor{};
        GetWindowRect(button(settingsMenu), &anchor);
        const auto selected = ui::track_popup_menu(core_, menu, TPM_RIGHTALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
                                                  anchor.right, anchor.bottom, hwnd_);
        DestroyMenu(menu);
        if (selected) command(static_cast<Command>(selected));
        break;
    }
    case toggleLineSeparators:
        lineSeparators_ = !lineSeparators_;
        apply_line_separators();
        if (!ui::write_setting(de::settings, L"LineSeparators", lineSeparators_))
            report(L"라인 표시 설정을 저장할 수 없습니다.");
        break;
    case lightTheme: case darkTheme:
        theme_ = id == lightTheme ? ui::Theme::light : ui::Theme::dark;
        appearance();
        if (!ui::write_theme(de::settings, theme_)) report(L"테마 설정을 저장할 수 없습니다.");
        break;
    }
}

void Window::start(Action action, std::function<void(Result&)> operation) {
    result_ = {};
    worker_ = std::jthread([this, operation = std::move(operation)] {
        try {
            operation(result_);
        } catch (const de::Error& error) {
            result_.error = error.message;
        } catch (const std::exception&) {
            result_.error = L"작업을 완료할 수 없습니다. 파일 경로와 사용 가능한 메모리를 확인하세요.";
        }
        PostMessageW(hwnd_, completed, 0, 0);
    });
    action_ = action;
    switch (action) {
    case Action::open: active().statusNote = L"파일을 여는 중…"; break;
    case Action::save: active().statusNote = L"저장 중…"; break;
    case Action::preview: active().statusNote = L"미리보기를 만드는 중…"; break;
    case Action::viewer: active().statusNote = L"TextView를 여는 중…"; break;
    case Action::history: active().statusNote = L"히스토리를 불러오는 중…"; break;
    case Action::recover: active().statusNote = L"복구본을 여는 중…"; break;
    case Action::restore: active().statusNote = L"이전 탭을 복원하는 중…"; break;
    case Action::removeRecovery: active().statusNote = L"복구본을 삭제하는 중…"; break;
    case Action::exit: active().statusNote = L"복구본을 저장하는 중…"; break;
    }
    sci(editor_, SCI_SETREADONLY, TRUE);
    update_title();
    status();
}

void Window::finish() {
    worker_.join();
    const auto action = *action_;
    action_.reset();
    sci(editor_, SCI_SETREADONLY, FALSE);
    active().statusNote.clear();
    if (action == Action::exit) {
        collect_backups();
        const auto failed = std::find_if(documents_.begin(), documents_.end(),
            [](const auto& tab) { return tab.dirty() && !tab.backup_discarded() && tab.revision != tab.savedRevision; });
        if (result_.error.empty() && failed == documents_.end()) {
            save_session_and_close();
        } else {
            update_title();
            status();
            report(failed == documents_.end() ? result_.error :
                   L"복구본을 저장할 수 없습니다. 편집 내용을 유지하기 위해 창을 열어 둡니다.\r\n" +
                       document_name(*failed));
        }
        return;
    }
    if (action == Action::restore) {
        if (!result_.error.empty() || (restoredCount_ && !add_tab())) {
            restoreFailed_ = true;
        } else {
            const auto& entry = result_.sessionTab;
            reset(std::move(result_.document), result_.syntax, std::move(result_.backup),
                  std::move(result_.recoveredName), false, !entry.noBackup);
            if (entry.noBackup) active().discardedRevision = active().revision;
            if (!active().recovered && active().document.path.empty() && !entry.name.empty()) {
                const fs::path name(entry.name);
                active().defaultName = name.stem().native();
                active().selectedExtension = name.extension().native();
            }
            sci(editor_, SCI_SETSEL, entry.anchor, entry.caret);
            sci(editor_, SCI_SETFIRSTVISIBLELINE, entry.firstLine);
            ++restoredCount_;
            if (entry.selected) restoredSelection_ = selectedTab_;
        }
    } else if (action == Action::removeRecovery) {
        collect_backups();
        if (!result_.error.empty()) report(result_.error);
        else {
            const auto& path = result_.backup.copy;
            for (auto& tab : documents_) {
                if (tab.backupPath != path) continue;
                tab.backupDeadline = tab.savedRevision = tab.queuedRevision = 0;
                tab.discardedRevision = tab.revision;
            }
            std::erase_if(history_, [&](const auto& entry) { return entry.copy == path; });
            for (auto& recent : result_.history) merge_history(std::move(recent));
            populate_history();
        }
        arm_backup_timer();
    } else if (!result_.error.empty()) {
        report(result_.error);
    } else if (action == Action::open) {
        if (result_.existingTab >= 0) activate_tab(result_.existingTab);
        else {
            prepare_tab();
            reset(std::move(result_.document), result_.syntax, std::move(result_.backup));
        }
    } else if (action == Action::save) {
        active().document.path = result_.selection.path;
        active().document.stamp = result_.stamp;
        active().document.encoding = result_.encoding;
        active().document.exact = true;
        set_syntax(result_.syntax);
        if (result_.reencoded) active().document.details = L"UTF-8";
        if (result_.saveAs) (void)ui::remember_save_file(saveDialog, result_.selection);
        active().recovered = false;
        active().selectedExtension.clear();
        active().suggestedStem.clear();
        de::remember_extension(active().document.path.extension().native());
        active().backupPath = std::move(result_.backup.copy);
        active().backupOriginal = active().document.path;
        active().revision = ++nextBackupRevision_;
        active().backupDeadline = 0;
        arm_backup_timer();
        sci(editor_, SCI_SETSAVEPOINT);
        queue_backup(active(), std::move(result_.savedText));
        layout();
    } else if (action == Action::history) {
        if (history_.empty()) history_ = std::move(result_.history);
        else for (auto& info : result_.history) merge_history(std::move(info));
        historyLoaded_ = true;
        populate_history();
    } else if (action == Action::recover) {
        prepare_tab(result_.existingTab);
        reset(std::move(result_.document), result_.syntax, std::move(result_.backup), std::move(result_.recoveredName));
    } else if (action == Action::preview) {
        if (!preview_) {
            preview_ = active().preview = create_view(false);
            if (!preview_) throw de::Error(L"미리보기 창을 만들 수 없습니다.");
            style_views();
            apply_zoom();
            layout();
        }
        set_text(preview_, result_.rendered);
        sci(preview_, SCI_SETREADONLY, TRUE);
        show_preview(true);
    }
    result_ = {};
    update_title();
    status();
    if (action == Action::restore && !pendingRestore_.empty()) {
        restore_next();
    } else if (closeAfterWork_) {
        if (action == Action::restore) restore_next();
        closeAfterWork_ = false;
        PostMessageW(hwnd_, WM_CLOSE, 0, 0);
    } else if (action == Action::restore) {
        restore_next();
    } else {
        open_next();
    }
}

LRESULT CALLBACK Window::procedure(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_NCCREATE) {
        auto self = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto self = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) return DefWindowProcW(hwnd, message, wp, lp);
    try {
        return self->message(message, wp, lp);
    } catch (const de::Error& error) {
        self->report(error.message);
    } catch (const std::exception&) {
        self->report(L"작업을 완료할 수 없습니다.");
    }
    return message == WM_CREATE ? -1 : 0;
}

LRESULT Window::message(UINT message, WPARAM wp, LPARAM lp) {
    switch (message) {
    case WM_CREATE:
        return init() ? 0 : -1;
    case WM_SIZE:
        if (editor_ && wp != SIZE_MINIMIZED) layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* sizes = reinterpret_cast<MINMAXINFO*>(lp);
        sizes->ptMinTrackSize = {core_.px(340), core_.px(240)};
        return 0;
    }
    case WM_DPICHANGED: {
        const auto& area = *reinterpret_cast<RECT*>(lp);
        appearance();
        SetWindowPos(hwnd_, nullptr, area.left, area.top, area.right - area.left, area.bottom - area.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        layout();
        return 0;
    }
    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE:
        if (editor_) appearance();
        break;
    case ui::toolbar_rows_changed:
        layout(false);
        return 0;
    case WM_PAINT:
        paint();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SETFOCUS:
        if (editor_) SetFocus(active().previewing ? preview_ : editor_);
        return 0;
    case WM_CTLCOLOREDIT:
        if (reinterpret_cast<HWND>(lp) == findField_)
            return reinterpret_cast<LRESULT>(ui::edit_colors(core_, reinterpret_cast<HDC>(wp)));
        break;
    case WM_COMMAND: {
        if (LOWORD(wp) == findField) {
            if (HIWORD(wp) == EN_CHANGE && noMatch_) {
                noMatch_ = false;
                status();
            }
            if (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS) {
                const auto field = toolbar_.item(6, 0);
                InvalidateRect(hwnd_, &field, FALSE);
            }
            return 0;
        }
        const auto id = static_cast<Command>(LOWORD(wp));
        if (!inline_command(id) || HIWORD(wp) != 1 || GetFocus() == editor_) command(id);
        return 0;
    }
    case WM_NOTIFY: {
        const auto& notice = *reinterpret_cast<NMHDR*>(lp);
        if (notice.hwndFrom == tabs_.window()) {
            if (notice.code == TCN_SELCHANGING) return action_ ? TRUE : FALSE;
            if (notice.code == TCN_SELCHANGE) activate_tab(tabs_.selected());
            if (notice.code == ui::tab_close_requested)
                close_tab(reinterpret_cast<const ui::TabCloseNotification*>(lp)->index);
            return 0;
        }
        if (notice.hwndFrom == historyList_) return history_notification(notice);
        if (notice.code == SCN_ZOOM && !applyingZoom_ &&
            (notice.hwndFrom == editor_ || notice.hwndFrom == preview_))
            set_zoom(static_cast<int>(sci(notice.hwndFrom, SCI_GETZOOM)));
        if (notice.hwndFrom == editor_ && !changingText_) {
            if (notice.code == SCN_MODIFIED &&
                (reinterpret_cast<const SCNotification*>(lp)->modificationType & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT)))
                note_edit();
            if (notice.code == SCN_SAVEPOINTREACHED || notice.code == SCN_SAVEPOINTLEFT) update_title();
            if (notice.code == SCN_UPDATEUI) {
                if (reinterpret_cast<const SCNotification*>(lp)->updated & (SC_UPDATE_CONTENT | SC_UPDATE_SELECTION))
                    update_format_buttons();
                update_margin();
                status();
            }
        }
        break;
    }
    case WM_DROPFILES: {
        const auto drop = reinterpret_cast<HDROP>(wp);
        std::unique_ptr<std::remove_pointer_t<HDROP>, decltype(&DragFinish)> release(drop, DragFinish);
        const auto count = DragQueryFileW(drop, 0xffffffff, nullptr, 0);
        std::vector<fs::path> paths;
        paths.reserve(count);
        for (UINT i = 0; i < count; ++i) {
            const auto length = DragQueryFileW(drop, i, nullptr, 0);
            std::wstring path(length + 1, L'\0');
            if (!DragQueryFileW(drop, i, path.data(), length + 1)) throw de::Error(L"파일 경로를 읽을 수 없습니다.");
            path.resize(length);
            paths.emplace_back(std::move(path));
        }
        open_files(std::move(paths));
        return 0;
    }
    case WM_TIMER:
        if (wp == backupTimer && action_ != Action::removeRecovery) {
            const auto now = GetTickCount64();
            for (auto& tab : documents_)
                if (tab.backupDeadline && now >= tab.backupDeadline) flush_backup(tab);
            arm_backup_timer();
        }
        return 0;
    case backupCompleted:
        collect_backups();
        return 0;
    case completed:
        finish();
        return 0;
    case WM_CLOSE:
        pendingOpen_.clear();
        if (!action_) close_window();
        else if (action_ != Action::exit) closeAfterWork_ = true;
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd_, message, wp, lp);
}

} // namespace

int run_viewer(HINSTANCE instance, int show, fs::path& editPath);

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    try {
        const auto hr = OleInitialize(nullptr);
        if (FAILED(hr)) throw de::Error(L"Windows 문서 편집 기능을 초기화할 수 없습니다.");
        struct Ole { ~Ole() { OleUninitialize(); } } ole;
        const INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES};
        InitCommonControlsEx(&controls);
        int count{};
        const auto argv = CommandLineToArgvW(GetCommandLineW(), &count);
        if (!argv) return 1;
        const std::unique_ptr<wchar_t*, decltype(&LocalFree)> args(argv, LocalFree);
        if (count > 1 && std::wstring_view(argv[1]) == L"--mail")
            return de::run_mail_document(instance, std::span(argv+2, static_cast<size_t>(count-2)), show);
        auto cli = de::find_textview();
        if (cli.empty()) throw de::Error(de::installTextView);
        fs::path file;
        if (count == 3 && std::wstring_view(argv[1]) == L"--edit") file = argv[2];
        else if (count > 1) {
            const int result = run_viewer(instance, show, file);
            if (file.empty()) return result;
        }
        return Window(instance, std::move(cli)).run(show, file);
    } catch (const de::Error& error) {
        MessageBoxW(nullptr, error.message.c_str(), de::appName, MB_OK | MB_ICONERROR);
    } catch (const std::exception&) {
        MessageBoxW(nullptr, L"편집기를 시작할 수 없습니다.", de::appName, MB_OK | MB_ICONERROR);
    }
    return 1;
}
