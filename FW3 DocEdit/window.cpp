#include "docedit.hpp"
#include "editing.hpp"
#include "replacement.hpp"
#include "chooser.hpp"
#include "document.hpp"
#include "reader_pane.hpp"
#include "canvas.hpp"
#include "markdown_clipboard.hpp"
#include <Fw3Clipboard.h>
#include "extensions.hpp"
#include "history.hpp"
#include "mail_document.hpp"
#include "session.hpp"
#include "Fw3DocumentUi.hpp"
#include "Fw3Save.hpp"
#include "Fw3Tabs.hpp"
#include "source_syntax.hpp"
#include "wheel_scroll.hpp"

#include <Scintilla.h>
#include <ILoader.h>
#include <shellapi.h>
#include <shlobj.h>
#include <cstdio>
#include <ole2.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <deque>
#include <memory>
#include <set>
#include <optional>
#include <thread>
#include <type_traits>
#include <utility>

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
constexpr UINT completed = WM_APP + 1, backupCompleted = WM_APP + 2, copyCloseBlock = WM_APP + 7, copyAutoBlock = WM_APP + 8;
constexpr LRESULT backupBlockBytes = 1024 * 1024;
constexpr UINT_PTR backupTimer = 1, busyTimer = 0xD0CE, markdownFindTimer = 0xD0CF;
constexpr auto defaultExtension = L".fw3doc";
constexpr UINT documentTabsId = 90;
constexpr UINT backupDelay = 3000;
constexpr UINT backupMaxDelay = 15000;
constexpr UINT backupRetryDelay = 30000;
constexpr GUID openDialog{0xe2689239, 0x2649, 0x47c7, {0x8c, 0xc8, 0x64, 0xf8, 0x50, 0x7a, 0xb1, 0x50}};
constexpr ui::SaveFormat formats[]{{1, L"텍스트 문서", L"*.*", L"txt"}};
constexpr ui::SaveDialogConfig saveDialog{formats, de::settings};
enum Command { openFile = 100, saveFile, saveAs, settingsMenu, newFile, editView, previewView,
               zoomOut, zoomIn, chooseExtension, toggleHistory, markdownBold, markdownItalic, markdownUnderline,
               markdownStrikethrough, toggleWrap, toggleFind, findPrevious, findNext, lineSpacing, spaceSpacing, tabSpacing, documentTextColor, documentBackColor,
               scrollTabsLeft, scrollTabsRight, toggleAppearance, closeFind, actionsMenu, findCase, toggleReplace, replaceOne, replaceAll,
               recentMode, recoveryMode, lightTheme, darkTheme, togglePreview, resetZoom,
               toggleLineSeparators, closeTab, nextTab, previousTab, newMail, jumpLine, toggleWhitespace, toggleIndent, findField, focusFind,
               normalScroll, smoothScroll, chooseFindHighlight, replacementField, focusReplace,
               switchDocument, outline, documentStats, copyPath, showInFolder, reopenFile,
               markLine, nextMark, previousMark, clearMarks, listMarks,
               duplicate, removeLine, moveUp, moveDown, upperCase, lowerCase, insertDate, insertTime, insertTable,
               trimLines, compactBlank, sortLines, sortReverse, uniqueLines, toLf, toCrlf,
               headingOne, headingTwo, headingThree, bullets, numbers, quotation, fencedCode };
enum class Action { open, save, preview, textWork, history, recover, restore, removeRecovery, exit };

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
    {newFile, L"새 문서", L"새 문서 (.fw3doc) (Ctrl+N)", Icon::newFile},
    {editView, L"편집", L"원본 편집 (Ctrl+M)", Icon::edit, Label::outlined},
    {previewView, L"보기", L"문서 보기 (Ctrl+M)", Icon::preview, Label::outlined},
    {zoomOut, L"글자 크기 줄이기", L"글자 크기 줄이기 (Ctrl+-)", Icon::zoomOut},
    {zoomIn, L"글자 크기 키우기", L"글자 크기 키우기 (Ctrl++)", Icon::zoomIn},
    {chooseExtension, L"확장자 선택", L"문서 확장자 선택", Icon::none, Label::menu},
    {toggleHistory, L"히스토리", L"히스토리 (Ctrl+H)", Icon::history},
    {markdownBold, L"굵게", L"굵게 (Ctrl+B)", Icon::textBold},
    {markdownItalic, L"기울임", L"기울임 (Ctrl+I)", Icon::textItalic},
    {markdownUnderline, L"밑줄", L"밑줄", Icon::textUnderline},
    {markdownStrikethrough, L"취소선", L"취소선", Icon::textStrikethrough},
    {toggleWrap, L"자동 줄바꿈", L"자동 줄바꿈 (Alt+Z)", Icon::wrap, Label::toggle},
    {toggleFind, L"문서에서 찾기", L"문서에서 찾기 (Ctrl+F)", Icon::search},
    {findPrevious, L"이전 결과", L"이전 결과 (Shift+F3)", Icon::previous},
    {findNext, L"다음 결과", L"다음 결과 (F3)", Icon::next},
    {lineSpacing, L"줄 간격", L"줄 간격 조절 (%)", Icon::lineSpacing, Label::menu},
    {spaceSpacing, L"공백 간격", L"공백 간격 조절 (%)", Icon::dimensionWidth, Label::menu},
    {tabSpacing, L"탭 간격", L"탭 정지점 사이의 칸 수 조절", Icon::indentIncrease, Label::menu},
    {documentTextColor, L"텍스트색", L"현재 문법의 기본 텍스트색", Icon::textTool, Label::colorIcon},
    {documentBackColor, L"배경색", L"문서 배경색", Icon::fillBucket, Label::colorIcon},
    {scrollTabsLeft, L"◀", L"왼쪽 문서 탭 표시", Icon::none, Label::segment},
    {scrollTabsRight, L"▶", L"오른쪽 문서 탭 표시", Icon::none, Label::segment},
    {toggleAppearance, L"모양", L"글자색·배경색과 간격 도구 표시", Icon::palette},
    {closeFind, L"찾기 닫기", L"찾기 닫기 (Esc)", Icon::close},
    {actionsMenu, L"명령 검색", L"명령 검색 (Ctrl+Shift+P)", Icon::menu},
    {findCase, L"대소문자 구분", L"대소문자 구분", Icon::matchCase},
    {toggleReplace, L"바꾸기 표시", L"바꾸기 표시 (Ctrl+R)", Icon::edit},
    {replaceOne, L"바꾸기", L"현재 일치 항목 바꾸기 (Enter)", Icon::none, Label::outlined},
    {replaceAll, L"모두 바꾸기", L"문서 전체 바꾸기 (Ctrl+Z로 되돌리기)", Icon::none, Label::outlined}
};
static_assert([] {
    for (size_t i = 0; i < std::size(tools); ++i)
        if (tools[i].id != openFile + static_cast<int>(i)) return false;
    return true;
}());

struct MarkdownPreview {
    explicit MarkdownPreview(const ui::Context& core) : canvas(core) {}
    ~MarkdownPreview() {
        if (canvas.hwnd()) DestroyWindow(canvas.hwnd());
    }
    std::shared_ptr<const tv::Document> document;
    std::optional<tv::FindIndex> matches;
    size_t match{};
    tv::Canvas canvas;
};

struct OpenRequest {
    fs::path path;
    bool preview = true;
    size_t line{};
    unsigned encoding{};
};

constexpr UINT processLaunch = WM_APP + 3, markdownFindReady = WM_APP + 6;
constexpr ULONG_PTR launchData = 0x33444501;
struct LaunchHeader {
    uint64_t line;
    uint32_t encoding;
    uint32_t preview;
};

// Serialize discovery and creation only. A simultaneous launch waits for the
// first window to accept requests, never for its entire lifetime.
class StartupLock {
    HANDLE handle_ = CreateMutexW(nullptr, FALSE, L"Local\\FW3DocEdit.Startup");
public:
    StartupLock() {
        const DWORD result = WaitForSingleObject(handle_, 10000);
        if (result != WAIT_OBJECT_0 && result != WAIT_ABANDONED) {
            if (handle_) CloseHandle(handle_);
            throw de::Error(L"기존 편집기 창을 확인할 수 없습니다.");
        }
    }
    void release() {
        if (handle_) {
            ReleaseMutex(handle_);
            CloseHandle(handle_);
            handle_ = nullptr;
        }
    }
    ~StartupLock() { release(); }
};

void forward_launch(HWND target, const OpenRequest& request) {
    const auto path = request.path.empty() ? fs::path{} : fs::absolute(request.path);
    const LaunchHeader header{request.line, request.encoding, request.preview};
    std::vector<unsigned char> bytes(sizeof(header) + path.native().size() * sizeof(wchar_t));
    std::memcpy(bytes.data(), &header, sizeof(header));
    std::memcpy(bytes.data() + sizeof(header), path.c_str(), bytes.size() - sizeof(header));
    COPYDATASTRUCT data{launchData, static_cast<DWORD>(bytes.size()), bytes.data()};
    DWORD pid{};
    if (GetWindowThreadProcessId(target, &pid)) AllowSetForegroundWindow(pid);
    DWORD_PTR accepted{};
    if (!SendMessageTimeoutW(target, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data),
            SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, 5000, &accepted) || !accepted)
        throw de::Error(L"기존 편집기 창에 요청을 전달하지 못했습니다. 잠시 후 다시 시도하세요.");
}

struct ReleaseLoader {
    void operator()(Scintilla::ILoader* loader) const { loader->Release(); }
};
using DocumentLoader = std::unique_ptr<Scintilla::ILoader, ReleaseLoader>;

struct Result {
    DocumentLoader loaded;
    bool previewReady{}, useSource{};
    std::function<void()> applyText;
    size_t line{};
    std::optional<tv::Document> markdown;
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
    bool closeOnSave{};
    bool sessionWritten{};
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

void set_text(HWND view, std::string_view text, Scintilla::ILoader* loaded = nullptr) {
    sci(view, SCI_SETREADONLY, FALSE);
    if (loaded) {
        // SetDocPointer retains its own reference. The worker has finished all writes.
        sci(view, SCI_SETDOCPOINTER, 0, reinterpret_cast<LPARAM>(loaded->ConvertToDocument()));
    } else {
        sci(view, SCI_SETUNDOCOLLECTION, FALSE);
        sci(view, SCI_CLEARALL);
        if (!text.empty()) sci(view, SCI_ADDTEXT, text.size(), reinterpret_cast<LPARAM>(text.data()));
    }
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

const tv::SyntaxProfile* source_syntax(const fs::path& path, std::string_view text,
                                       std::string_view tail = {}) {
    const auto filename = path.filename().native();
    if (const auto* profile = tv::detect_syntax(filename, {})) return profile;

    // TextView examines the shebang or the first non-whitespace markup declaration.
    if (text.empty()) {
        text = tail;
        tail = {};
    }
    if (!text.starts_with("#!") && !(text == "#" && tail.starts_with('!'))) {
        auto start = text.find_first_not_of(" \t\r\n");
        if (start == text.npos && !tail.empty()) {
            text = tail;
            tail = {};
            start = text.find_first_not_of(" \t\r\n");
        }
        if (start == text.npos || text[start] != '<') return nullptr;
        text.remove_prefix(start);
    }
    // Include a lookahead byte for the UTF-8 boundary check, even when
    // the editor gap bisects a character at the end of the sample.
    std::string joined;
    if (text.size() <= 1024 && !tail.empty()) {
        joined.assign(text);
        joined.append(tail.substr(0, 1025 - text.size()));
        text = joined;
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

void render_markdown(std::string_view source, const fs::path& name, Result& result) {
    result.markdown = tv::markdown_draft(de::from_utf8(source), name.extension().native());
}

// Render the buffer directly. A document path is only a format hint and
// must never be used as a temporary file or passed to file cleanup.
std::string render_draft(const fs::path& name, std::string_view source) {
    const auto doc = tv::preview_draft(name.filename(), de::from_utf8(source));
    if (!tv::has_preview(doc.format) || doc.preview.rows.empty()) return std::string(source);
    std::string text;
    for (const auto& row : doc.preview.rows) {
        text.append(row.indent * 2, ' ');
        for (size_t i = 0; i < row.cells.size(); ++i) {
            if (i) text += '\t';
            for (const auto& run : row.cells[i]) {
                const auto value = de::to_utf8(run.text);
                if (doc.preview.table && value.find_first_of("\"\t\r\n") != value.npos) {
                    text += '"';
                    for (auto ch : value) {
                        if (ch == '"') text += '"';
                        text += ch;
                    }
                    text += '"';
                } else text += value;
            }
        }
        text += '\n';
        if (text.size() > de::maxTextBytes) throw de::Error(L"보기 문서가 너무 큽니다.");
    }
    if (!text.empty() && !source.ends_with('\n') && !source.ends_with('\r')) text.pop_back();
    return text;
}

// Scintilla uses WM_SETTEXT for document contents. Supply a separate MSAA
// name, and revoke it before Windows can reuse the native window handle.
LRESULT CALLBACK document_name_lifetime(HWND view, UINT message, WPARAM wp, LPARAM lp,
                                        UINT_PTR id, DWORD_PTR) {
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(view, document_name_lifetime, id);
        (void)ui::set_accessible_name(view, nullptr);
    }
    return DefSubclassProc(view, message, wp, lp);
}

void name_document_view(HWND view, const std::wstring& name, bool editing) {
    if (!view || !SetWindowSubclass(view, document_name_lifetime, 1, 0)) return;
    const auto label = name + (editing ? L" 편집" : L" 보기, 읽기 전용");
    if (ui::set_accessible_name(view, label.c_str()))
        NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, view, OBJID_CLIENT, CHILDID_SELF);
}

struct DocumentTab {
    std::unique_ptr<tv::ReaderPane> reader;
    std::unique_ptr<MarkdownPreview> markdown;
    HWND display() const { return markdown ? markdown->canvas.hwnd() : preview; }
    bool followPaste{};
    HWND editor{}, preview{};
    de::Document document;
    fs::path backupPath, backupOriginal;
    const tv::SyntaxProfile* syntax{};
    std::string_view lexer;
    std::wstring selectedExtension, suggestedStem, defaultName, statusNote, accessibleName;
    ULONGLONG backupDeadline{}, backupLimit{};
    uint64_t revision{}, queuedRevision{}, savedRevision{}, discardedRevision{};

    bool backup_discarded() const { return discardedRevision && discardedRevision == revision; }
    unsigned appearanceGeneration{};
    int lineDigits{}, zoomWheelRemainder{};
    unsigned preferencesGeneration{};
    bool recovered{}, previewing{}, previewValid{}, backupFailed{};
    struct SourcePosition {
        LRESULT anchor{}, caret{}, firstLine{}, xOffset{};
    };
    std::optional<SourcePosition> sourcePosition;

    bool shares_source() const {
        return preview && sci(preview, SCI_GETDOCPOINTER) == sci(editor, SCI_GETDOCPOINTER);
    }

    bool dirty() const { return recovered || sci(editor, SCI_GETMODIFY) != 0; }
};

bool same_path(const fs::path& first, const fs::path& second) {
    return !first.empty() && !second.empty() &&
        CompareStringOrdinal(first.c_str(), -1, second.c_str(), -1, TRUE) == CSTR_EQUAL;
}

// Only valid until the next edit or operation that moves the Scintilla gap.
std::string_view range_bytes(HWND view, LRESULT start, LRESULT end) {
    if (end <= start) return {};
    const auto data = reinterpret_cast<const char*>(sci(view, SCI_GETRANGEPOINTER, start, end - start));
    if (!data) throw de::Error(L"텍스트를 읽을 수 없습니다.");
    return {data, static_cast<size_t>(end - start)};
}

// Never move the gap to make a snapshot. Only owned copies cross threads.
// Both views must be consumed before any edit or gap-moving message.
struct SourceRange {
    std::string_view head, tail;

    std::string copy() const {
        if (tail.empty()) return std::string(head);
        std::string result;
        result.reserve(head.size() + tail.size());
        result.append(head);
        result.append(tail);
        return result;
    }
    bool equals(std::string_view text) const {
        return text.size() == head.size() + tail.size() &&
               text.starts_with(head) && text.substr(head.size()) == tail;
    }
};

SourceRange source_range(HWND view, LRESULT start, LRESULT end) {
    const auto gap = sci(view, SCI_GETGAPPOSITION);
    if (start < gap && gap < end)
        return {range_bytes(view, start, gap), range_bytes(view, gap, end)};
    return {range_bytes(view, start, end), {}};
}

bool needs_preview(HWND view, const fs::path& name) {
    // WEBVTT plus its line break is the longest content signature which
    // selects a transformed view. XML and code use the source view.
    char header[sizeof("WEBVTT\r")]{};
    const auto size = std::min<LRESULT>(sci(view, SCI_GETLENGTH), sizeof(header) - 1);
    Sci_TextRangeFull range{{0, size}, header};
    sci(view, SCI_GETTEXTRANGEFULL, 0, reinterpret_cast<LPARAM>(&range));
    return tv::has_preview(tv::source_format(name, std::string_view(header, size)));
}

class Window {
public:
#ifdef FW3_INTERACTION_TEST
    friend struct InteractionProbe;
#endif
    explicit Window(HINSTANCE instance) : instance_(instance) {}
    int run(int show, OpenRequest file, StartupLock& startup);

private:
    HINSTANCE instance_;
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
    int toolbarRight_{};
    std::wstring extensionTip_;
    HWND menuCaption_{};
    HWND captionTrigger_{};
    bool compactMenu_{};
    void show_menu_caption(Command id);
    void hide_menu_caption();
    ui::Tabs tabs_;
    int firstTab_{};
    void layout_tabs(int direction = 0);
    void layout_reader_tabs();
    tv::ReaderPreferences preferences() const { return {theme_, smoothScroll_, wrap_}; }
    void sync_readers() {
        for (auto& tab : documents_) if (tab.reader) tab.reader->apply_preferences(preferences());
    }
    std::vector<DocumentTab> documents_;
    std::deque<OpenRequest> closed_;
    std::deque<OpenRequest> pendingOpen_;
    bool readerLayout_{};
    struct ToolState {
        LONG width;
        UINT dpi;
        bool extension, format, appearance, find, compact, replacing, preview;
        HWND caption;
        bool operator==(const ToolState&) const = default;
    };
    std::optional<ToolState> placedTools_;
    std::wstring windowTitle_;
    std::deque<de::SessionTab> pendingRestore_;
    int restoredSelection_ = -1;
    unsigned restoredCount_{};
    bool restoreFailed_{};
    int selectedTab_ = -1;
    unsigned documentNumber_{}, appearanceGeneration_{}, preferencesGeneration_{1};
    int contentTop_{};
    RECT status_{}, statusLabelBounds_{};
    HWND statusLabel_{};
    std::wstring statusText_, statusDescription_;
    int barHeight_{};
    int zoom_ = read_zoom();
    DWORD linePercent_ = std::clamp(ui::read_setting(de::settings, L"LinePercent", 100), 100UL, 300UL);
    DWORD spacePercent_ = std::clamp(ui::read_setting(de::settings, L"SpacePercent", 100), 50UL, 300UL);
    DWORD tabWidth_ = std::clamp(ui::read_setting(de::settings, L"TabWidth", 4), 1UL, 16UL);
    COLORREF documentBack_ = ui::read_setting(de::settings, L"DocumentBackground", CLR_INVALID);
    std::wstring text_color_key() const;
    void choose_document_color(Command id);
    void update_color_buttons();
    void apply_spacing();
    void choose_spacing(Command id);
    tv::ZoomSave zoomSave_;
    bool applyingZoom_{};
    bool wrap_ = tv::word_wrap();
    bool smoothScroll_ = tv::smooth_scroll();
    bool appearanceOpen_ = ui::read_setting(de::settings, L"ShowAppearance", 0) != 0;
    bool whitespace_ = ui::read_setting(de::settings, L"Whitespace", 0) != 0;
    bool indent_ = ui::read_setting(de::settings, L"AutoIndent", 1) != 0;
    HWND findField_{}, resumeSearchFocus_{};
    std::array<HWND, 9> search_controls() const;
    bool findOpen_{}, noMatch_{}, caseSensitive_{}, replacing_{};
    HWND replacement_{};
    std::wstring searchNote_;
    void set_replace(bool show);
    void replace_match(bool all);
    enum class AfterEdit { end, select, start };
    void replace_range(LRESULT start, LRESULT end, std::string_view text, AfterEdit caret = AfterEdit::end);
    void run_action(Command id);
    void actions();
    void edit_text(Command id);
    void choose_line(std::vector<de::Choice> rows, bool headings);
    template<class Compute, class Apply>
    void process_text(LRESULT from, LRESULT to, Compute compute, Apply apply) {
        if (to - from < 256 * 1024) {
            apply(compute(range_bytes(editor_, from, to)));
            return;
        }
        // Only an owned snapshot crosses threads. The window locks the tab
        // against edits and switches until finish() runs the UI callback.
        start(Action::textWork, [data = source_range(editor_, from, to).copy(), compute, apply](Result& result) {
            result.applyText = [value = compute(data), apply]() mutable { apply(std::move(value)); };
        });
    }
    bool move_search_focus(HWND current, bool reverse);
    void show_find(bool show, bool withReplace = false);
    static constexpr COLORREF defaultFindBack = RGB(255, 205, 64);
    COLORREF findBack_ = ui::read_setting(de::settings, L"FindHighlight", CLR_INVALID);
    HWND matchView_{};
    LRESULT matchStart_{}, matchEnd_{};
    void paint_match() {
        if (matchView_) tv::set_source_selection(matchView_, core_, findBack_ == CLR_INVALID ? defaultFindBack : findBack_);
    }
    std::unique_ptr<tv::FindWorker> markdownFinder_;
    std::shared_ptr<tv::FindTask> markdownSearch_;
    int64_t pendingMatchOffset_{};
    std::optional<tv::FindMatch> pendingHighlight_;
    void select_markdown_match(size_t base, int64_t offset);
    void finish_markdown_find();
    void cancel_markdown_find() {
        if (!markdownSearch_) return;
        KillTimer(hwnd_, markdownFindTimer);
        markdownSearch_->cancellation.request_stop();
        markdownSearch_.reset();
        pendingHighlight_.reset();
    }
    void clear_match() {
        cancel_markdown_find();
        if (selectedTab_ >= 0 && active().markdown) {
            active().markdown->canvas.set_find(nullptr);
            active().markdown->matches.reset();
        }
        const auto view = matchView_;
        matchView_ = nullptr;
        if (view) tv::set_source_selection(view, core_);
    }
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
    bool create_tool(Command id);
    bool create_appearance_tools();
    HWND create_view(bool editing);
    bool add_tab(bool blank = true);
    void activate_tab(int index, bool loading = false);
    void close_tab(int index);
    void prepare_tab(int existing = -1);
    int find_document(const fs::path& path) const;
    DocumentTab& active() { return documents_[selectedTab_]; }
    const DocumentTab& active() const { return documents_[selectedTab_]; }
    void appearance();
    void style_views();
    void style_markdown();
    void apply_line_separators();
    void layout(bool placeToolbar = true);
    void paint();
    void status();
    void update_title();
    void update_format_buttons();
    void update_margin();
    void set_syntax(const tv::SyntaxProfile* profile);
    void apply_zoom();
    BOOL next_message(MSG& message);
    void set_zoom(int points);
    void update_zoom_buttons();
    void show_preview(bool show, HWND outgoing = nullptr);
    void style_document_rule();
    bool clipboard(HWND view, UINT code);
    void report(const std::wstring& error) const;
    bool dirty() const { return active().dirty(); }
    bool extension_available() const { return !active().document.path.has_extension(); }
    std::wstring document_name() const { return document_name(active()); }
    static std::wstring document_name(const DocumentTab& tab);
    void choose_extension();
    void note_edit();
    void arm_backup_timer();
    void flush_backup(DocumentTab& tab);
    void backup_failed(DocumentTab& tab);
    void save_backup_now(DocumentTab& tab);
    struct BackupCopy {
        size_t index{};
        uint64_t revision{};
        LRESULT size{};
        std::string bytes;
    };
    std::optional<BackupCopy> closeCopy_, autoCopy_;
    bool advance_copy(DocumentTab& tab, BackupCopy& copy, UINT message, bool first);
    void autosave_due();
    void continue_autosave();
    bool yieldBackupInput_{};
    void close_window();
    void continue_close();
    void begin_action(Action action);
    void end_action();
    void save_session_and_close();
    void restore_session(OpenRequest file);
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
    void open(OpenRequest request);
    void open_reader(const fs::path& path, size_t page);
    void display_preview(bool useSource = false);
    void focus_document();
    void open_files(std::vector<fs::path> files);
    void open_next();
    void save(bool as, bool closeOnSave = false);
    void command(Command id);
    void finish();
    void start(Action action, std::function<void(Result&)> operation);
};

int Window::run(int show, OpenRequest file, StartupLock& startup) {
    const WNDCLASSEXW cls{sizeof(cls), CS_HREDRAW | CS_VREDRAW, procedure, 0, 0, instance_,
                          LoadIconW(instance_, MAKEINTRESOURCEW(101)), LoadCursorW(nullptr, IDC_ARROW),
                          nullptr, nullptr, className, nullptr};
    if (!RegisterClassExW(&cls)) return 1;
    const auto dpi = GetDpiForSystem();
    if (!CreateWindowExW(0, className, de::appName, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                         CW_USEDEFAULT, CW_USEDEFAULT, ui::scale(920, dpi), ui::scale(640, dpi),
                         nullptr, nullptr, instance_, this)) return 1;
    ui::show_window(hwnd_, de::settings, show);
    SetFocus(editor_);
    restore_session(std::move(file));
    startup.release();
    ACCEL shortcuts[]{
        {FVIRTKEY | FCONTROL, 'R', focusReplace},
        {FVIRTKEY | FCONTROL, 'P', switchDocument}, {FVIRTKEY | FCONTROL | FSHIFT, 'P', actionsMenu},
        {FVIRTKEY | FCONTROL | FSHIFT, 'O', outline}, {FVIRTKEY | FCONTROL | FSHIFT, 'T', reopenFile},
        {FVIRTKEY | FCONTROL, VK_F2, markLine}, {FVIRTKEY, VK_F2, nextMark}, {FVIRTKEY | FSHIFT, VK_F2, previousMark},
        {FVIRTKEY | FCONTROL, 'D', duplicate}, {FVIRTKEY | FCONTROL | FSHIFT, 'K', removeLine},
        {FVIRTKEY | FALT, VK_UP, moveUp}, {FVIRTKEY | FALT, VK_DOWN, moveDown},
        {FVIRTKEY | FALT, 'Z', toggleWrap}, {FVIRTKEY | FCONTROL, 'G', jumpLine},
        {FVIRTKEY | FCONTROL, 'F', focusFind}, {FVIRTKEY, VK_F3, findNext},
        {FVIRTKEY | FSHIFT, VK_F3, findPrevious},
        {FVIRTKEY | FCONTROL, 'E', editView}, {FVIRTKEY | FCONTROL, 'O', openFile}, {FVIRTKEY | FCONTROL, 'S', saveFile},
        {FVIRTKEY | FCONTROL | FSHIFT, 'S', saveAs}, {FVIRTKEY | FCONTROL, 'N', newFile},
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
    while ((result = next_message(message)) > 0) {
        if (selectedTab_ >= 0 && active().reader && active().reader->translate(message)) continue;
        if (findOpen_ && message.message == WM_KEYDOWN) {
            if (message.wParam == VK_ESCAPE) {
                SendMessageW(hwnd_, WM_COMMAND, closeFind, 0);
                continue;
            }
            if (message.wParam == VK_TAB && GetKeyState(VK_CONTROL) >= 0 &&
                move_search_focus(message.hwnd, GetKeyState(VK_SHIFT) < 0)) continue;
            if (replacing_ && message.hwnd == replacement_ && message.wParam == VK_RETURN) {
                SendMessageW(hwnd_, WM_COMMAND, replaceOne, 0);
                continue;
            }
            if (message.wParam == VK_RETURN && message.hwnd &&
                (message.hwnd == button(findPrevious) || message.hwnd == button(findNext) ||
                 message.hwnd == button(toggleReplace) || message.hwnd == button(findCase) ||
                 message.hwnd == button(closeFind) || message.hwnd == button(replaceOne) ||
                 message.hwnd == button(replaceAll))) {
                SendMessageW(message.hwnd, BM_CLICK, 0, 0);
                continue;
            }
            if (message.hwnd == findField_ && message.wParam == VK_RETURN) {
                SendMessageW(hwnd_, WM_COMMAND, GetKeyState(VK_SHIFT) < 0 ? findPrevious : findNext, 0);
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

bool Window::create_tool(Command id) {
    const auto i = id - openFile;
    if (buttons_[i]) return true;
    const auto& tool = tools[i];
    buttons_[i] = CreateWindowExW(0, L"BUTTON", tool.label, WS_CHILD | WS_VISIBLE | WS_TABSTOP |
        (tool.id == toggleWrap ? BS_CHECKBOX : 0),
        0, 0, 0, 0, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(tool.id)), instance_, nullptr);
    if (!buttons_[i]) return false;
    if (!ui::style_tool_button(buttons_[i], core_, tool.icon, tool.form)) {
        DestroyWindow(buttons_[i]);
        buttons_[i] = nullptr;
        return false;
    }
    ui::add_tooltip(buttons_[i], tool.hint);
    return true;
}

bool Window::create_appearance_tools() {
    for (auto id : {lineSpacing, spaceSpacing, tabSpacing, documentTextColor, documentBackColor}) {
        if (!create_tool(id)) return false;
        core_.set_font(button(id));
    }
    SetWindowTextW(button(lineSpacing), std::to_wstring(linePercent_).c_str());
    SetWindowTextW(button(spaceSpacing), std::to_wstring(spacePercent_).c_str());
    SetWindowTextW(button(tabSpacing), std::to_wstring(tabWidth_).c_str());
    return true;
}

bool Window::init() {
    WNDCLASSW scintillaClass{};
    if (!GetClassInfoW(instance_, L"Scintilla", &scintillaClass) && !Scintilla_RegisterClasses(instance_)) return false;
    for (const auto& tool : tools) {
        if ((tool.id >= lineSpacing && tool.id <= scrollTabsRight) || tool.id >= findCase
            || tool.id == findPrevious || tool.id == findNext || tool.id == closeFind) continue;
        if (!create_tool(tool.id)) return false;
    }
    if (appearanceOpen_ && !create_appearance_tools()) return false;
    SendMessageW(button(toggleWrap), BM_SETCHECK, wrap_ ? BST_CHECKED : BST_UNCHECKED, 0);
    ui::set_tool_button_active(button(toggleAppearance), appearanceOpen_);
    if (!tabs_.create(hwnd_, instance_, documentTabsId, core_)) return false;
    menuCaption_ = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_CLIPSIBLINGS,
        0, 0, 0, 0, hwnd_, nullptr, instance_, nullptr);
    if (!menuCaption_ || !ui::style_tool_button(menuCaption_, core_, Icon::none, Label::segment)) return false;
    statusLabel_ = CreateWindowExW(0, WC_STATICW, L"",
        WS_CHILD | SS_LEFT | SS_CENTERIMAGE | SS_NOPREFIX | SS_ENDELLIPSIS,
        0, 0, 0, 0, hwnd_, nullptr, instance_, nullptr);
    if (!statusLabel_) return false;
    toolbar_.attach(hwnd_, core_, de::settings);
    DragAcceptFiles(hwnd_, TRUE);
    appearance();
    return add_tab();
}

HWND Window::create_view(bool editing) {
    const auto view = CreateWindowExW(0, L"Scintilla", L"", WS_CHILD | WS_TABSTOP | WS_CLIPSIBLINGS, 0, 0, 0, 0, hwnd_, nullptr, instance_, nullptr);
    if (!view) return nullptr;
    tv::configure_source_text(view);
    sci(view, SCI_FW3_SETSPACING, linePercent_, spacePercent_);
    tv::set_source_smooth_scroll(view, smoothScroll_);
    sci(view, SCI_SETTABWIDTH, tabWidth_);
    tv::set_source_wrap(view, wrap_);
    sci(view, SCI_SETSCROLLWIDTH, 1);
    sci(view, SCI_SETSCROLLWIDTHTRACKING, TRUE);
    sci(view, SCI_SETMARGINS, editing ? 2 : 0);
    if (editing) {
        if (!SetWindowSubclass(view, filter_key_char, 1, 0)) {
            DestroyWindow(view);
            return nullptr;
        }
        sci(view, SCI_SETMARGINTYPEN, 0, SC_MARGIN_NUMBER);
        sci(view, SCI_SETMARGINTYPEN, 1, SC_MARGIN_SYMBOL);
        sci(view, SCI_SETMARGINMASKN, 1, 1);
        sci(view, SCI_SETMARGINWIDTHN, 1, 0);
        sci(view, SCI_MARKERDEFINE, 0, SC_MARK_BOOKMARK);
        sci(view, SCI_SETIDLESTYLING, SC_IDLESTYLING_TOVISIBLE);
        sci(view, SCI_FW3_SETAUTOINDENT, indent_);
        sci(view, SCI_SETMODEVENTMASK, SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT);
    } else {
        sci(view, SCI_SETREADONLY, TRUE);
    }
    return view;
}

bool Window::add_tab(bool blank) {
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
    if (blank) {
        tab.selectedExtension = defaultExtension;
        tab.syntax = tv::default_syntax("markdown");
        if (tv::set_source_lexer(tab.editor, tab.syntax, "markdown")) tab.lexer = "markdown";
    }
    const auto index = static_cast<int>(documents_.size());
    if (!tabs_.insert(index, tab.defaultName.c_str())) {
        DestroyWindow(tab.editor);
        return false;
    }
    documents_.push_back(std::move(tab));
    activate_tab(index, !blank);
    return true;
}

void Window::activate_tab(int index, bool loading) {
    if (action_ || index < 0 || index >= static_cast<int>(documents_.size())) return;
    if (selectedTab_ == index) { focus_document(); return; }
    if (documents_[index].reader) {
        if (findOpen_) show_find(false);
        if (historyOpen_) toggle_history(false);
    }
    clear_match();
    searchNote_.clear();
    noMatch_ = false;
    if (selectedTab_ >= 0 && active().reader) {
        active().reader->leave_fullscreen();
        ShowWindow(active().reader->hwnd(), SW_HIDE);
    }
    // Switch text panes together after layout. Loading and reader tabs
    // have separate presentation paths and must release the old pane here.
    HWND outgoing{};
    if (selectedTab_ >= 0 && !active().reader) {
        outgoing = active().previewing ? active().display() : editor_;
        if (loading || documents_[index].reader) {
            if (outgoing) ShowWindow(outgoing, SW_HIDE);
            outgoing = nullptr;
        }
    }
    selectedTab_ = index;
    editor_ = active().editor;
    preview_ = active().preview;
    tabs_.select(index);
    if (loading) return; // reset() or open_reader() will present the finished tab.
    if (!active().reader) {
        if (active().appearanceGeneration != appearanceGeneration_) style_views();
        else update_color_buttons();
        if (active().preferencesGeneration != preferencesGeneration_) apply_preferences();
        if (sci(editor_, SCI_GETZOOM) != zoom_) apply_zoom();
    }
    update_title();
    layout();
    if (active().reader) focus_document();
    else show_preview(active().previewing, outgoing);
}

void Window::close_tab(int index) {
    if (action_ || index < 0 || index >= static_cast<int>(documents_.size())) return;
    auto& tab = documents_[index];
    if (tab.dirty()) {
        if (index != selectedTab_) activate_tab(index);
        const auto answer = MessageBoxW(hwnd_, L"변경 사항이 있습니다. 저장 하시겠습니까?",
                                        de::appName, MB_YESNOCANCEL | MB_ICONQUESTION);
        if (answer == IDYES) {
            save(false, true);
            return;
        }
        if (answer != IDNO) return;
    }
    if (!tab.document.path.empty() && !tab.recovered) {
        if (closed_.size() == 20) closed_.pop_front();
        closed_.push_back({tab.document.path, tab.previewing || tab.reader != nullptr});
    }
    flush_backup(tab);
    arm_backup_timer();
    const bool closingActive = index == selectedTab_;
    if (tab.reader) tab.reader->leave_fullscreen();
    tab.reader.reset();
    const auto editor = tab.editor, preview = tab.preview;
    if (closingActive) {
        clear_match();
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
        else {
            tabs_.select(selectedTab_);
            layout_tabs();
        }
    }
}

void Window::prepare_tab(int existing) {
    if (existing >= 0) {
        activate_tab(existing);
    } else if (!active().document.path.empty() || !active().backupPath.empty() || dirty() ||
               (!active().selectedExtension.empty() && active().selectedExtension != defaultExtension) ||
               sci(editor_, SCI_GETLENGTH)) {
        if (!add_tab(false)) throw de::Error(L"문서 탭을 만들 수 없습니다.");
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
        if (!control) continue;
        core_.set_font(control);
        InvalidateRect(control, nullptr, FALSE);
    }
    core_.set_font(menuCaption_);
    core_.set_font(statusLabel_, ui::Type::caption);
    InvalidateRect(statusLabel_, nullptr, FALSE);
    if (findField_) core_.set_font(findField_);
    if (replacement_) core_.set_font(replacement_);
    tabs_.appearance();
    ++appearanceGeneration_;
    if (editor_ && !active().reader) style_views();
    style_history_panel();
    core_.release_previous_fonts();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

std::wstring Window::text_color_key() const {
    // Profiles such as C++ and JavaScript can share the same lexer.
    std::wstring key = L"TextColor-";
    key += active().syntax ? active().syntax->title : L"Plain";
    std::replace(key.begin(), key.end(), L'/', L'_');
    return key;
}

void Window::update_color_buttons() {
    if (!appearanceOpen_) return;
    const auto text = static_cast<COLORREF>(sci(editor_, SCI_STYLEGETFORE, STYLE_DEFAULT));
    const auto back = static_cast<COLORREF>(sci(editor_, SCI_STYLEGETBACK, STYLE_DEFAULT));
    ui::set_tool_button_swatch(button(documentTextColor), de::color_argb(text));
    ui::set_tool_button_swatch(button(documentBackColor), de::color_argb(back));
}

void Window::show_menu_caption(Command id) {
    captionTrigger_ = button(id);
    SetWindowTextW(menuCaption_, tools[id - openFile].label);
    ui::set_tool_button_active(captionTrigger_, true);

    // Keep the group on its current row, including after a user rearranges it.
    const auto group = toolbar_.group(7);
    RECT client{};
    GetClientRect(hwnd_, &client);
    LONG right = group.right;
    for (unsigned i = 0; i < 7; ++i) {
        const auto other = toolbar_.group(i);
        if (other.top == group.top) right = std::max(right, other.right);
    }
    const LONG limit = group.top < core_.px(ui::metrics::toolbarRow)
        ? core_.px(toolbarRight_) : client.right - core_.px(ui::space::sm);
    compactMenu_ = limit - right < core_.px(68);
    if (compactMenu_) {
        for (auto item : {lineSpacing, spaceSpacing, tabSpacing})
            if (item != id) (void)ui::style_tool_button(button(item), core_, tools[item - openFile].icon, Label::iconMenu);
    }
    layout();
    ShowWindow(menuCaption_, SW_SHOWNA);
    const auto area = toolbar_.group(7);
    RedrawWindow(hwnd_, &area, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN);
}

void Window::hide_menu_caption() {
    if (!captionTrigger_) return;
    ui::set_tool_button_active(captionTrigger_, false);
    captionTrigger_ = nullptr;
    ShowWindow(menuCaption_, SW_HIDE);
    if (compactMenu_) {
        compactMenu_ = false;
        for (auto item : {lineSpacing, spaceSpacing, tabSpacing})
            (void)ui::style_tool_button(button(item), core_, tools[item - openFile].icon, Label::menu);
    }
    layout();
}

void Window::choose_document_color(Command id) {
    const bool text = id == documentTextColor;
    const auto key = text ? text_color_key() : std::wstring(L"DocumentBackground");
    const auto current = text ? ui::read_setting(de::settings, key.c_str(), CLR_INVALID) : documentBack_;
    const auto fallback = text ? ui::document_color(core_, ui::SyntaxColor::normal) : core_.colors().surface;
    show_menu_caption(id);
    const auto choice = de::choose_document_color(hwnd_, button(id), core_, current, fallback,
        text ? L"현재 문법의 기본 텍스트색" : L"문서 배경색", L"기본 색상");
    hide_menu_caption();
    if (!choice || *choice == current) return;
    if (!ui::write_setting(de::settings, key.c_str(), *choice)) {
        report(L"문서 색상을 저장할 수 없습니다.");
        return;
    }
    if (!text) documentBack_ = *choice;
    ++appearanceGeneration_;
    style_views();
}

void Window::style_markdown() {
    auto& canvas = active().markdown->canvas;
    canvas.set_colors(ui::read_setting(de::settings, text_color_key().c_str(), CLR_INVALID), documentBack_,
                      findBack_ == CLR_INVALID ? defaultFindBack : findBack_);
    canvas.appearance(MulDiv(defaultTextPoints + zoom_, 4, 3));
}

void Window::style_views() {
    const auto text = ui::read_setting(de::settings, text_color_key().c_str(), CLR_INVALID);
    tv::style_source(editor_, core_, active().syntax, active().lexer, text, documentBack_);
    sci(editor_, SCI_MARKERSETBACK, 0, core_.colors().accent);
    sci(editor_, SCI_MARKERSETFORE, 0, core_.colors().text);
    if (sci(editor_, SCI_GETMARGINWIDTHN, 1)) sci(editor_, SCI_SETMARGINWIDTHN, 1, core_.px(14));
    style_document_rule();
    if (preview_) tv::style_source(preview_, core_, nullptr, {}, text, documentBack_);
    if (active().markdown) style_markdown();
    update_color_buttons();
    paint_match();
    for (auto view : {editor_, preview_}) {
        if (!view) continue;
        sci(view, SCI_SETMARGINLEFT, 0, core_.px(ui::space::sm));
        (void)ui::style_scrollbars(core_, view);
    }
    active().appearanceGeneration = appearanceGeneration_;
    apply_line_separators();
    active().lineDigits = 0;
    update_margin();
}

void Window::apply_line_separators() {
    if (active().markdown) active().markdown->canvas.set_spacing(linePercent_, tabWidth_, lineSeparators_);
    for (auto view : {editor_, preview_}) {
        if (lineSeparators_) {
            const auto color = core_.high_contrast() ? core_.colors().text : core_.colors().line;
            sci(view, SCI_SETELEMENTCOLOUR, SC_ELEMENT_FW3_LINE_SEPARATOR, color | 0xff000000u);
        } else {
            sci(view, SCI_RESETELEMENTCOLOUR, SC_ELEMENT_FW3_LINE_SEPARATOR);
        }
    }
}

void Window::layout_tabs(int direction) {
    const auto strip = tabs_.window();
    RECT client{}, first{}, second{};
    GetClientRect(hwnd_, &client);
    const int count = static_cast<int>(documents_.size());
    const int width = client.right;
    const int inset = core_.px(ui::space::xs / 2);
    const int buttonWidth = core_.px(ui::tab_strip_height - ui::space::xs);
    int available = width;
    int lastStart = 0;
    if (count > 1 && TabCtrl_GetItemRect(strip, 0, &first) && TabCtrl_GetItemRect(strip, 1, &second)) {
        const int pitch = std::max(1L, second.left - first.left);
        if (count > width / pitch) {
            available = std::max(0, width - 2 * buttonWidth - 3 * inset);
            const int visible = std::max(1, available / pitch);
            lastStart = count - visible;
            if (!direction && selectedTab_ >= 0)
                firstTab_ = std::clamp(firstTab_, selectedTab_ - visible + 1, selectedTab_);
        }
    }
    const bool resetScroll = firstTab_ && !lastStart;
    firstTab_ = std::clamp(firstTab_ + direction, 0, lastStart);
    const ui::WindowPlacement band[]{{strip, {0, barHeight_, available, contentTop_}}};
    ui::place_windows(band);
    // Use the native tab control's scrolling so hit tests and close buttons move with the tabs.
    if (lastStart || resetScroll) SendMessageW(strip, WM_HSCROLL, MAKEWPARAM(SB_THUMBPOSITION, firstTab_), 0);
    if (const auto spinner = FindWindowExW(strip, nullptr, UPDOWN_CLASSW, nullptr)) ShowWindow(spinner, SW_HIDE);
    for (const auto id : {scrollTabsLeft, scrollTabsRight}) {
        if (!button(id)) {
            if (!lastStart || !create_tool(id)) continue;
            core_.set_font(button(id));
        }
        const auto control = button(id);
        if (lastStart) {
            const int x = available + inset + (id == scrollTabsRight ? buttonWidth + inset : 0);
            const int top = barHeight_ + inset;
            ui::place(control, {x, top, x + buttonWidth, top + buttonWidth});
            ui::set_tool_button_enabled(control, id == scrollTabsLeft ? firstTab_ > 0 : firstTab_ < lastStart);
        }
        ShowWindow(control, lastStart ? SW_SHOWNA : SW_HIDE);
    }
}

void Window::layout_reader_tabs() {
    barHeight_ = active().reader->toolbar_height();
    contentTop_ = barHeight_ + core_.px(ui::tab_strip_height);
    for (auto id : {newFile, openFile, settingsMenu})
        ShowWindow(button(id), barHeight_ ? SW_SHOWNA : SW_HIDE);
    if (!barHeight_) {
        for (auto control : {tabs_.window(), button(scrollTabsLeft), button(scrollTabsRight)})
            ShowWindow(control, SW_HIDE);
        return;
    }
    layout_tabs();
    ShowWindow(tabs_.window(), SW_SHOWNA);
}

// ToolbarLayout invalidates its old and new bands after positioning. Group visibility
// changes before that pass so Windows never paints an intermediate arrangement.
void show_group(std::initializer_list<HWND> controls, bool visible) {
    HDWP batch{};
    for (const auto h : controls) {
        if (!h || ((GetWindowLongPtrW(h, GWL_STYLE) & WS_VISIBLE) != 0) == visible) continue;
        if (!batch) batch = BeginDeferWindowPos(static_cast<int>(controls.size()));
        if (batch) batch = DeferWindowPos(batch, h, nullptr, 0, 0, 0, 0,
            SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOMOVE | SWP_NOSIZE | SWP_NOREDRAW |
            (visible ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
        if (!batch) {
            for (const auto control : controls) if (control) ShowWindow(control, visible ? SW_SHOWNA : SW_HIDE);
            return;
        }
    }
    if (batch && !EndDeferWindowPos(batch))
        for (const auto h : controls) if (h) ShowWindow(h, visible ? SW_SHOWNA : SW_HIDE);
}

void Window::layout(bool placeToolbar) {
    // A closing child can synchronously notify us between active tabs.
    if (selectedTab_ < 0) return;
    RECT client{};
    GetClientRect(hwnd_, &client);
    const bool reader = active().reader != nullptr;
    const int width = core_.dip(client.right);
    constexpr int b = ui::metrics::toolbarButton, row = ui::metrics::toolbarRow;
    constexpr int top = (row - b) / 2, edge = ui::space::sm, left = edge + b * 4;
    const int settingsLeft = width - edge - b;
    const int historyLeft = settingsLeft - ui::space::xs - b;
    const bool format = !reader && active().lexer == "markdown" && !active().previewing;
    ToolState state{client.right, core_.dpi(), !reader && extension_available(), format,
                          appearanceOpen_, findOpen_, compactMenu_, replacing_, findOpen_ && active().previewing, captionTrigger_};
    // Reuse a single-row toolbar when only the editing mode changed.
    if (!format && placedTools_ && placedTools_->format && toolbar_.rows() == 1) {
        auto withFormat = state;
        withFormat.format = true;
        if (*placedTools_ == withFormat) state = withFormat;
    }
    const bool changed = readerLayout_ != reader || !placedTools_ || *placedTools_ != state;
    const Command fixed[]{newFile, openFile, saveFile, saveAs};
    for (int i = 0; i < static_cast<int>(std::size(fixed)); ++i)
        ui::place(button(fixed[i]), core_.rect(edge + b * i, top, edge + b * (i + 1), top + b));
    ui::place(button(settingsMenu), core_.rect(settingsLeft, top, settingsLeft + b, top + b));
    if (reader != readerLayout_) {
        readerLayout_ = reader;
        if (reader) ShowWindow(statusLabel_, SW_HIDE);
        placedTools_.reset();
        for (const auto& tool : tools) {
            if (tool.id >= findCase || tool.id == findPrevious || tool.id == findNext || tool.id == closeFind || tool.id == chooseExtension) continue;
            if (button(tool.id)) ShowWindow(button(tool.id), reader ? SW_HIDE : SW_SHOWNA);
        }
        if (reader) {
            ShowWindow(button(chooseExtension), SW_HIDE);
            toolbar_.place({}, {});
        }
        placeToolbar = true;
    }
    if (reader) {
        // The reader reserves a band below its toolbar for our shared tab strip.
        SetWindowPos(active().reader->hwnd(), HWND_BOTTOM, 0, 0, client.right, client.bottom,
                     SWP_SHOWWINDOW | SWP_NOACTIVATE);
        layout_reader_tabs();
        return;
    }
    const int extensionRight = historyLeft - ui::space::md;
    const int extensionWidth = state.extension ? 70 : 0;
    toolbarRight_ = (extensionWidth ? extensionRight - extensionWidth : historyLeft) - edge;
    ShowWindow(button(chooseExtension), extensionWidth ? SW_SHOWNA : SW_HIDE);
    if (extensionWidth) ui::place(button(chooseExtension), core_.rect(extensionRight - extensionWidth, top, extensionRight, top + b));
    ui::place(button(toggleHistory), core_.rect(historyLeft, top, historyLeft + b, top + b));
    if (placeToolbar && changed) {
        using Button = ui::ToolbarLayout::Button;
        const Button search[]{
            {button(toggleFind), b}, {findField_, std::clamp(width - 232, 82, 196), {6, 5, 6, 5}},
            {button(findCase), b}, {button(toggleReplace), active().previewing ? 0 : b},
            {button(findPrevious), b}, {button(findNext), b}, {button(closeFind), b}};
        const Button replace[]{
            {replacement_, std::clamp(width - 192, 92, 196), {6, 5, 6, 5}},
            {button(replaceOne), 58}, {button(replaceAll), 86}};
        if (findField_) {
            show_group({findField_, button(findCase), button(findPrevious), button(findNext), button(closeFind)}, findOpen_);
            show_group({button(toggleReplace)}, findOpen_ && !active().previewing);
            if (replacement_) show_group({replacement_, button(replaceOne), button(replaceAll)}, replacing_);
        }
        std::array<ui::ToolbarLayout::Button, 6> display{};
        size_t count = 0;
        for (const auto id : {documentTextColor, documentBackColor, lineSpacing, spaceSpacing, tabSpacing}) {
            const auto control = button(id);
            if (!control) continue;
            show_group({control}, appearanceOpen_);
            if (!appearanceOpen_) continue;
            if (captionTrigger_ == control) display[count++] = {menuCaption_, 64};
            int size = b;
            if (id != documentTextColor && id != documentBackColor) {
                size = id == tabSpacing ? 68 : 72;
                if (compactMenu_ && captionTrigger_ != control) {
                    // Reclaim the caption and gap from the other spacing controls.
                    const bool color = captionTrigger_ == button(documentTextColor) || captionTrigger_ == button(documentBackColor);
                    size = color ? 48 : captionTrigger_ == button(tabSpacing) ? 38 : 36;
                }
            }
            display[count++] = {control, size};
        }
        const Button modes[]{{button(editView), 68}, {button(previewView), 68}};
        const Button zoom[]{{button(zoomOut), b}, {button(zoomIn), b}};
        const Button formatting[]{{button(markdownBold), b}, {button(markdownItalic), b},
                               {button(markdownUnderline), b}, {button(markdownStrikethrough), b}};
        const Button wrap[]{{button(toggleWrap), 109}};
        const Button appearance[]{{button(toggleAppearance), b}, {button(actionsMenu), b}};
        std::span<const Button> groups[]{modes, zoom, appearance, formatting, wrap,
            {search, findOpen_ ? std::size(search) : 1},
            {replace, replacing_ ? std::size(replace) : 0}, {display.data(), count}};
        // Keep the other commands stationary only when all groups fit.
        const auto area = core_.rect(left + edge, top, toolbarRight_, top + b);
        if (!format) {
            int used = -core_.px(ui::space::xs);
            for (const auto group : groups) {
                if (group.empty()) continue;
                int visible = 0;
                for (const auto& item : group) if (item.width > 0) {
                    used += core_.px(item.width);
                    ++visible;
                }
                used += ui::ToolbarLayout::group_overhead(core_, visible) + core_.px(ui::space::xs);
            }
            state.format = used <= area.right - area.left;
            if (!state.format) groups[3] = {};
        }
        placedTools_ = state;
        show_group({button(markdownBold), button(markdownItalic), button(markdownUnderline),
                    button(markdownStrikethrough)}, state.format);
        toolbar_.place_dynamic(area, groups,
                               core_.px(edge), core_.px(width - edge));
    }
    barHeight_ = core_.px(row * static_cast<int>(toolbar_.rows()));
    contentTop_ = barHeight_ + core_.px(ui::tab_strip_height);
    layout_tabs();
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
    const RECT bounds{0, contentTop_, historyLeft_, status_.top};
    const ui::WindowPlacement panes[]{{editor_, bounds}, {active().display(), bounds}};
    ui::place_windows(panes);
    if (!placeToolbar || historyOpen_) InvalidateRect(hwnd_, nullptr, FALSE);
    else if (changed) {
        RECT band{0, 0, client.right, contentTop_};
        InvalidateRect(hwnd_, &band, FALSE);
    }
    status();
}

void Window::paint() {
    PAINTSTRUCT paint{};
    const auto dc = BeginPaint(hwnd_, &paint);
    RECT client{};
    GetClientRect(hwnd_, &client);
    if (readerLayout_) {
        FillRect(dc, &client, core_.surface_brush());
        EndPaint(hwnd_, &paint);
        return;
    }
    if (paint.rcPaint.top < contentTop_) {
        ui::paint_toolbar(dc, {0, 0, client.right, barHeight_}, core_, {});
        toolbar_.paint(dc);
        RECT tabBand{0, barHeight_, client.right, contentTop_};
        SetDCBrushColor(dc, core_.colors().canvas);
        FillRect(dc, &tabBand, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        if (findOpen_) ui::paint_toolbar_field(dc, toolbar_.item(5, 1), core_, GetFocus() == findField_, false);
        if (replacing_) ui::paint_toolbar_field(dc, toolbar_.item(6, 0), core_, GetFocus() == replacement_, false);
    }
    if (historyOpen_) {
        RECT panel{historyLeft_, contentTop_, client.right, status_.top};
        FillRect(dc, &panel, core_.surface_brush());
        ui::paint_toolbar(dc, {panel.left, panel.top, panel.right,
                               std::min<LONG>(panel.bottom, panel.top + core_.px(ui::metrics::toolbarRow))}, core_, {});
        SetDCBrushColor(dc, core_.colors().line);
        RECT divider{panel.left, panel.top, panel.left + 1, panel.bottom};
        FillRect(dc, &divider, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }
    if (!RectVisible(dc, &status_)) {
        EndPaint(hwnd_, &paint);
        return;
    }
    ui::paint_status_bar(dc, status_, core_);
    if (selectedTab_ >= 0 && !active().previewing) {
        RECT right = status_;
        right.right -= core_.px(ui::space::md);
        right.left = statusLabelBounds_.right;
        const bool selected = !sci(editor_, SCI_GETSELECTIONEMPTY);
        const auto position = sci(editor_, SCI_GETCURRENTPOS);
        const auto line = sci(editor_, SCI_LINEFROMPOSITION, position) + 1;
        const auto column = sci(editor_, SCI_GETCOLUMN, position) + 1;
        std::wstring location;
        if (selected) {
            const auto begin = sci(editor_, SCI_GETSELECTIONSTART), end = sci(editor_, SCI_GETSELECTIONEND);
            // Avoid rescanning a multi-megabyte selection on every caret update.
            location = (end - begin > 65536 ? std::to_wstring(end - begin) + L" B" :
                std::to_wstring(sci(editor_, SCI_COUNTCHARACTERS, begin, end)) + L"자") + L" 선택  ·  ";
        }
        location += std::to_wstring(line) + L"행, " + std::to_wstring(column) + L"열";
        core_.text(dc, right, location.c_str(), ui::Type::caption, core_.colors().muted,
                   DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_NOPREFIX);
    }
    EndPaint(hwnd_, &paint);
}

void Window::status() {
    if (!statusLabel_ || selectedTab_ < 0 || readerLayout_ || active().reader || IsRectEmpty(&status_)) return;
    const auto& tab = active();
    RECT label = status_;
    label.top += core_.px(1);
    label.left += core_.px(ui::space::md);
    if (!tab.previewing) {
        const bool wideSelection = status_.right >= core_.px(500) && !sci(editor_, SCI_GETSELECTIONEMPTY);
        label.right -= core_.px(wideSelection ? 238 : 150);
    } else label.right -= core_.px(ui::space::md);
    label.right = std::max(label.left, label.right);
    if (!EqualRect(&label, &statusLabelBounds_)) {
        statusLabelBounds_ = label;
        ui::place(statusLabel_, label);
    }
    std::wstring_view message;
    if (!tab.statusNote.empty()) message = tab.statusNote;
    else if (tab.backupFailed) message = L"복구본을 자동 저장할 수 없습니다.";
    else if (markdownSearch_) message = L"검색 중…";
    else if (!searchNote_.empty()) message = searchNote_;
    else if (noMatch_) message = L"일치하는 항목이 없습니다.";
    const bool announce = !message.empty() && tab.statusNote.empty() && (!markdownSearch_ || tab.backupFailed);
    if (message.empty()) {
        auto& description = statusDescription_;
        description = tab.previewing ? L"보기  ·  " : L"편집  ·  ";
        if (tab.document.details.empty()) description += L"UTF-8";
        else description += tab.document.details;
        if (!tab.previewing) {
            const auto eol = sci(editor_, SCI_GETEOLMODE);
            description += eol == SC_EOL_CRLF ? L"  ·  CRLF" : eol == SC_EOL_LF ? L"  ·  LF" : L"  ·  CR";
        }
        message = description;
    }
    const bool changed = statusText_ != message;
    if (changed) {
        statusText_ = message;
        SetWindowTextW(statusLabel_, statusText_.c_str());
    }
    if (!(GetWindowLongPtrW(statusLabel_, GWL_STYLE) & WS_VISIBLE)) ShowWindow(statusLabel_, SW_SHOWNA);
    if (changed && announce)
        NotifyWinEvent(EVENT_OBJECT_LIVEREGIONCHANGED, statusLabel_, OBJID_CLIENT, CHILDID_SELF);
    InvalidateRect(hwnd_, &status_, FALSE);
}

void Window::update_title() {
    const auto name = document_name();
    auto& tab = active();
    if (!tab.reader && tab.accessibleName != name) {
        tab.accessibleName = name;
        name_document_view(editor_, name, true);
        name_document_view(preview_, name, false);
        if (tab.markdown) name_document_view(tab.markdown->canvas.hwnd(), name, false);
    }
    const auto& extension = active().selectedExtension;
    const auto extensionButton = button(chooseExtension);
    if (extension_available()) {
        const auto label = extension.empty() ? L"선택" : extension.c_str();
        wchar_t last[64]{};
        GetWindowTextW(extensionButton, last, static_cast<int>(std::size(last)));
        if (wcscmp(label, last) != 0) SetWindowTextW(extensionButton, label);
        extensionTip_ = L"문서 확장자 선택";
        if (!extension.empty()) extensionTip_ += L" (" + extension + L")";
        ui::update_tooltip(extensionButton, extensionTip_.c_str());
    }
    const auto tabTitle = (dirty() ? L"* " : L"") + name;
    const auto title = tabTitle + L" - " + de::appName;
    if (windowTitle_ != title) {
        windowTitle_ = title;
        SetWindowTextW(hwnd_, title.c_str());
    }
    const auto tabStatus = dirty() ? ui::TabStatus::modified
        : active().document.path.empty() ? ui::TabStatus::none : ui::TabStatus::saved;
    tabs_.update(selectedTab_, tabTitle.c_str(), tabStatus);
    for (const auto& tool : tools) {
        if (inline_command(tool.id) || tool.id == zoomOut || tool.id == zoomIn ||
            tool.id == scrollTabsLeft || tool.id == scrollTabsRight) continue;
        if (button(tool.id)) ui::set_tool_button_enabled(button(tool.id), !action_);
    }
    update_zoom_buttons();
    update_format_buttons();
}

void Window::update_zoom_buttons() {
    ui::set_tool_button_enabled(button(zoomOut), !action_ && zoom_ > minimumZoom);
    ui::set_tool_button_enabled(button(zoomIn), !action_ && zoom_ < maximumZoom);
}

void Window::update_format_buttons() {
    if (active().reader) return;
    const bool editable = !action_ && !active().previewing && active().lexer == "markdown";
    const auto selection = editable ? inline_selection(editor_) : InlineSelection{};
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
    if (digits == active().lineDigits) return;
    active().lineDigits = digits;
    const std::string sample(digits, '9');
    const auto width = sci(editor_, SCI_TEXTWIDTH, STYLE_LINENUMBER, reinterpret_cast<LPARAM>(sample.c_str()));
    sci(editor_, SCI_SETMARGINWIDTHN, 0, width + core_.px(ui::space::md));
}

void Window::style_document_rule() {
    const bool enabled = active().lexer == "markdown" &&
        !_wcsicmp(fs::path(document_name()).extension().c_str(), defaultExtension);
    if (active().lexer == "markdown")
        sci(editor_, SCI_SETPROPERTY, reinterpret_cast<WPARAM>("lexer.markdown.fw3.dash.rule"),
            reinterpret_cast<LPARAM>(enabled ? "1" : "0"));
    if (enabled)
        sci(editor_, SCI_SETELEMENTCOLOUR, SC_ELEMENT_FW3_DOCUMENT_RULE, sci(editor_, SCI_STYLEGETFORE, STYLE_DEFAULT) | 0xff000000u);
    else
        sci(editor_, SCI_RESETELEMENTCOLOUR, SC_ELEMENT_FW3_DOCUMENT_RULE);
}

void Window::set_syntax(const tv::SyntaxProfile* profile) {
    if (active().syntax == profile) {
        if (active().appearanceGeneration != appearanceGeneration_) style_views();
        else style_document_rule();
        return;
    }
    active().previewValid = false;
    active().syntax = profile;
    const auto* name = profile ? profile->lexer : "";
    active().lexer = tv::set_source_lexer(editor_, profile, name) ? name : "";
    style_views();
    InvalidateRect(editor_, nullptr, FALSE);
}

void Window::apply_zoom() {
    applyingZoom_ = true;
    if (active().previewing && active().display()) {
        if (active().markdown) active().markdown->canvas.set_text_size(MulDiv(defaultTextPoints + zoom_, 4, 3));
        else sci(preview_, SCI_SETZOOM, zoom_);
    } else {
        sci(editor_, SCI_SETZOOM, zoom_);
        active().lineDigits = 0;
        update_margin();
    }
    applyingZoom_ = false;
}

// Apply adjacent Ctrl+wheel ticks before the next unrelated message. No
// timer or wait for a second tick: a single detent still zooms immediately.
BOOL Window::next_message(MSG& message) {
    for (;;) {
        // Posted work normally runs before input and paint. Let one pending
        // event through between blocks without starving the recovery write.
        if (yieldBackupInput_) {
            yieldBackupInput_ = false;
            if (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE | PM_QS_INPUT | PM_QS_PAINT))
                return message.message != WM_QUIT;
        }
        const BOOL result = GetMessageW(&message, nullptr, 0, 0);
        if (result <= 0 || message.message != WM_MOUSEWHEEL || selectedTab_ < 0 ||
            active().reader || action_) return result;
        const HWND view = active().previewing ? active().display() : editor_;
        const auto zoomInput = [&] {
            return message.hwnd == view && message.message == WM_MOUSEWHEEL &&
                   (LOWORD(message.wParam) & (MK_CONTROL | MK_SHIFT)) == MK_CONTROL;
        };
        if (!view || !zoomInput()) {
            active().zoomWheelRemainder = 0;
            return result;
        }
        if ((view == editor_ || view == preview_) && sci(view, SCI_AUTOCACTIVE)) return result;
        int target = zoom_;
        int remainder = active().zoomWheelRemainder;
        bool queued = false;
        for (int count = 1; ; ++count) {
            remainder += GET_WHEEL_DELTA_WPARAM(message.wParam);
            target = std::clamp(target + remainder / WHEEL_DELTA, minimumZoom, maximumZoom);
            remainder %= WHEEL_DELTA;
            // Bound work per batch, even if input keeps arriving.
            if (count == 32 || !PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) break;
            if (!zoomInput()) {
                queued = true;
                break;
            }
        }
        // Peeking can dispatch synchronous window messages, including a tab close.
        if (selectedTab_ >= 0 && !active().reader && !action_ &&
            view == (active().previewing ? active().display() : editor_)) {
            active().zoomWheelRemainder = queued && message.message == WM_MOUSEWHEEL ? 0 : remainder;
            if (target != zoom_) set_zoom(target);
        }
        if (queued) return message.message != WM_QUIT;
    }
}

void Window::set_zoom(int points) {
    const auto zoom = std::clamp(points, minimumZoom, maximumZoom);
    // Scintilla may already have zoomed past the limit on Ctrl+wheel.
    if (zoom_ == zoom && points == zoom) return;
    zoom_ = zoom;
    apply_zoom();
    update_zoom_buttons();
    zoomSave_.schedule(hwnd_, de::settings, defaultTextPoints + zoom_);
}

std::wstring text_range(HWND view, LRESULT start, LRESULT end) {
    if (end <= start) return {};
    const auto data = reinterpret_cast<const char*>(sci(view, SCI_GETRANGEPOINTER, start, end - start));
    if (!data) throw de::Error(L"선택한 내용을 읽을 수 없습니다.");
    return de::from_utf8({data, static_cast<size_t>(end - start)});
}

bool Window::clipboard(HWND view, UINT code) {
    if (selectedTab_ < 0 || active().lexer != "markdown") return false;
    const bool preview = active().markdown && view == active().display() && active().previewing && active().previewValid;
    if (!preview && view != editor_) return false;
    if (code != SCN_FW3_COPY && (action_ || sci(editor_, SCI_GETREADONLY))) return false;
    if (code == SCN_FW3_CANPASTE) return tv::has_markdown();
    LRESULT from{}, to{};
    if (preview) {
        const auto& md = *active().markdown;
        const auto range = md.canvas.markdown_selection(true);
        const auto position = [&](size_t offset) {
            const auto line = md.document->line_at(offset) - 1;
            return sci(editor_, SCI_POSITIONRELATIVECODEUNITS, sci(editor_, SCI_POSITIONFROMLINE, line),
                       offset - md.document->starts[line]);
        };
        from = position(range.first);
        to = position(range.last);
        if (from < 0 || to < from) return true;
    } else {
        if (sci(view, SCI_GETSELECTIONS) != 1 || sci(view, SCI_SELECTIONISRECTANGLE)) return false;
        from = sci(view, SCI_GETSELECTIONSTART);
        to = sci(view, SCI_GETSELECTIONEND);
        if (code == SCN_FW3_COPY) {
            if (from == to) return false;
            return tv::copy_markdown(view, text_range(editor_, from, to));
        }
        if (!tv::has_markdown()) return false;
    }
    const auto pasted = tv::read_markdown(view, preview);
    if (pasted.empty()) return false;
    const auto eol = sci(editor_, SCI_GETEOLMODE);
    const auto newline = eol == SC_EOL_LF ? "\n" : eol == SC_EOL_CR ? "\r" : "\r\n";
    std::string replacement;
    const auto bytes = de::to_utf8(pasted);
    replacement.reserve(bytes.size());
    for (size_t i = 0; i < bytes.size(); ++i) {
        if (bytes[i] == '\r' || bytes[i] == '\n') {
            replacement += newline;
            if (bytes[i] == '\r' && i + 1 < bytes.size() && bytes[i+1] == '\n') ++i;
        } else replacement += bytes[i];
    }
    if (replacement.size() + sci(editor_, SCI_GETLENGTH) - (to - from) > de::maxTextBytes)
        throw de::Error(L"파일이 편집 가능한 크기를 초과합니다.");
    if (preview) show_preview(false);
    sci(editor_, SCI_SETSEL, from, to);
    sci(editor_, SCI_REPLACESEL, 0, reinterpret_cast<LPARAM>(replacement.c_str()));
    if (preview) {
        active().followPaste = true;
        command(previewView);
    }
    return true;
}

void Window::focus_document() {
    SetFocus(active().reader ? active().reader->hwnd() : active().previewing ? active().display() : editor_);
}

void Window::show_preview(bool show, HWND outgoing) {
    const bool changed = show != active().previewing;
    if (changed) { clear_match(); searchNote_.clear(); }
    noMatch_ = false;
    auto& tab = active();
    // Read-only is a document property, while selection, scroll and margins
    // belong to a view. Detach before editing so the hidden control neither
    // receives edit notifications nor has write access to the source.
    if (changed && tab.sourcePosition) {
        auto& position = *tab.sourcePosition;
        if (show) {
            sci(preview_, SCI_SETDOCPOINTER, 0, sci(editor_, SCI_GETDOCPOINTER));
            if (!tab.shares_source()) throw de::Error(L"원문을 보기 창에 연결할 수 없습니다.");
            sci(editor_, SCI_SETREADONLY, TRUE);
            sci(preview_, SCI_SETSEL, position.anchor, position.caret);
            sci(preview_, SCI_SETFIRSTVISIBLELINE, position.firstLine);
            sci(preview_, SCI_SETXOFFSET, position.xOffset);
        } else {
            position = {sci(preview_, SCI_GETANCHOR), sci(preview_, SCI_GETCURRENTPOS),
                        sci(preview_, SCI_GETFIRSTVISIBLELINE), sci(preview_, SCI_GETXOFFSET)};
            sci(preview_, SCI_SETDOCPOINTER);
            if (tab.shares_source()) throw de::Error(L"보기 창에서 원문을 분리할 수 없습니다.");
            sci(preview_, SCI_SETCODEPAGE, SC_CP_UTF8);
            sci(preview_, SCI_SETTABWIDTH, tabWidth_);
            sci(preview_, SCI_SETREADONLY, TRUE);
            sci(editor_, SCI_SETREADONLY, action_.has_value());
        }
    }
    active().previewing = show;
    // Inactive views do not need line layout until they become visible again.
    if ((show && active().markdown) || sci(show ? preview_ : editor_, SCI_GETZOOM) != zoom_) apply_zoom();
    if (show && replacing_) set_replace(false);
    if (changed && (findOpen_ || active().lexer == "markdown")) layout();
    const auto next = show ? active().display() : editor_;
    const auto previous = outgoing ? outgoing : (show ? editor_ : active().display());
    const bool hiding = previous && (GetWindowLongPtrW(previous, GWL_STYLE) & WS_VISIBLE);
    const bool showing = !(GetWindowLongPtrW(next, GWL_STYLE) & WS_VISIBLE);
    bool switched = false;
    RECT before{}, after{};
    // Suppress background exposure only when the new pane fully replaces
    // the old one. Refresh its non-client scrollbars as well as its text.
    if (hiding && showing && GetWindowRect(previous, &before) && GetWindowRect(next, &after) &&
        EqualRect(&before, &after)) {
        constexpr UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOREDRAW;
        auto pair = BeginDeferWindowPos(2);
        if (pair) pair = DeferWindowPos(pair, next, HWND_TOP, 0, 0, 0, 0, flags | SWP_SHOWWINDOW);
        if (pair) pair = DeferWindowPos(pair, previous, nullptr, 0, 0, 0, 0, flags | SWP_HIDEWINDOW | SWP_NOZORDER);
        switched = pair && EndDeferWindowPos(pair);
        if (switched) RedrawWindow(next, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN);
    }
    if (!switched) {
        if (showing) SetWindowPos(next, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        if (hiding) ShowWindow(previous, SW_HIDE);
    }
    ui::set_tool_button_active(button(editView), !show);
    ui::set_tool_button_active(button(previewView), show);
    update_format_buttons();
    SetFocus(next);
    status();
}

void Window::report(const std::wstring& error) const {
    MessageBoxW(hwnd_, error.c_str(), de::appName, MB_OK | MB_ICONERROR);
}

std::string Window::buffer(HWND view) {
    const auto size = static_cast<size_t>(sci(view, SCI_GETLENGTH));
    if (size > de::maxTextBytes) throw de::Error(L"파일이 편집 가능한 크기를 초과합니다.");
    return source_range(view, 0, static_cast<LRESULT>(size)).copy();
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
    active().previewValid = false;
    active().selectedExtension = chosen->extension;
    de::remember_extension(active().selectedExtension);
    const auto source = source_range(editor_, 0, sci(editor_, SCI_GETLENGTH));
    set_syntax(source_syntax(document_name(), source.head, source.tail));
    if (dirty() || !active().backupPath.empty()) note_edit();
    if (active().previewing) show_preview(false);
    update_title();
    layout();
}

void Window::note_edit() {
    searchNote_.clear();
    active().previewValid = false;
    clear_match();
    noMatch_ = false;
    const bool first = !active().backupDeadline;
    active().revision = ++nextBackupRevision_;
    const auto now = GetTickCount64();
    if (first || !active().backupLimit) active().backupLimit = now + backupMaxDelay;
    const auto previous = active().backupDeadline;
    active().backupDeadline = std::min(now + backupDelay, active().backupLimit);
    if (first || active().backupDeadline < previous) arm_backup_timer();
}

void Window::arm_backup_timer() {
    KillTimer(hwnd_, backupTimer);
    if (autoCopy_ || action_ == Action::exit || action_ == Action::removeRecovery) return;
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
    // Closing or replacing this tab retires its editor before another block
    // can run. Finish the remaining suffix in the already reserved string.
    if (autoCopy_ && autoCopy_->revision == tab.revision) {
        auto copy = std::exchange(autoCopy_, std::nullopt);
        advance_copy(tab, *copy, 0, false);
        arm_backup_timer();
    } else {
        save_backup_now(tab);
    }
}

void Window::backup_failed(DocumentTab& tab) {
    tab.backupFailed = true;
    if (!tab.backupDeadline && !tab.backup_discarded() && tab.dirty() && tab.revision != tab.savedRevision) {
        tab.backupDeadline = GetTickCount64() + backupRetryDelay;
        tab.backupLimit = 0;
        arm_backup_timer();
    }
    status();
}

void Window::save_backup_now(DocumentTab& tab) {
    if (tab.backup_discarded() || tab.revision == tab.savedRevision || tab.revision == tab.queuedRevision) return;
    try {
        queue_backup(tab, buffer(tab.editor));
    } catch (const std::exception&) {
        backup_failed(tab);
    }
}

void Window::queue_backup(DocumentTab& tab, std::string text, bool baseline) {
    try {
        if (tab.backupPath.empty())
            tab.backupPath = tab.backupOriginal.empty() ? de::new_backup_path() : de::named_backup_path(tab.backupOriginal);
        backupWriter_.submit(hwnd_, backupCompleted,
            {{tab.backupPath, tab.backupOriginal, document_name(tab), {}, tab.dirty(), true,
              tab.document.path.empty() ? std::nullopt : std::optional(tab.document.stamp)},
             std::move(text), baseline, baseline ? 0 : tab.revision});
        if (!baseline) tab.queuedRevision = tab.revision;
    } catch (const std::exception&) {
        backup_failed(tab);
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
            if (!result.saved) backup_failed(tab);
            else tab.backupFailed = false;
            status();
        }
        if (result.saved && (historyLoaded_ || historyOpen_)) {
            merge_history(std::move(result.info));
            updated = true;
        }
    }
    if (updated && historyOpen_) populate_history();
}

// The borrowed ranges expire at the next edit. Never keep them across a
// message boundary, even if the gap falls inside a multibyte text block.
bool Window::advance_copy(DocumentTab& tab, BackupCopy& copy, UINT message, bool first) {
    try {
        if (tab.revision != copy.revision || sci(tab.editor, SCI_GETLENGTH) != copy.size)
            throw de::Error(L"복구본을 만드는 동안 문서가 변경되었습니다.");
        if (first) {
            copy.bytes.reserve(static_cast<size_t>(copy.size));
        } else {
            const auto offset = static_cast<LRESULT>(copy.bytes.size());
            const auto end = message ? std::min(offset + backupBlockBytes, copy.size) : copy.size;
            const auto block = source_range(tab.editor, offset, end);
            copy.bytes.append(block.head);
            copy.bytes.append(block.tail);
        }
        if (copy.bytes.size() == static_cast<size_t>(copy.size)) {
            tab.backupDeadline = 0;
            queue_backup(tab, std::move(copy.bytes));
            return false;
        }
        if (message && PostMessageW(hwnd_, message, 0, 0)) {
            yieldBackupInput_ = true;
            return true;
        }
    } catch (const std::exception&) {
        // Preserve the previous recovery file and schedule the normal retry.
    }
    tab.backupDeadline = 0;
    backup_failed(tab);
    return false;
}

void Window::autosave_due() {
    if (autoCopy_) return;
    const auto now = GetTickCount64();
    for (size_t i = 0; i < documents_.size(); ++i) {
        auto& tab = documents_[i];
        if (!tab.backupDeadline || now < tab.backupDeadline) continue;
        const auto size = sci(tab.editor, SCI_GETLENGTH);
        // Continuous edits must not keep cancelling recovery indefinitely.
        if (size <= backupBlockBytes || size > static_cast<LRESULT>(de::maxTextBytes) ||
            (tab.backupLimit && now >= tab.backupLimit) || tab.backup_discarded() ||
            tab.revision == tab.savedRevision || tab.revision == tab.queuedRevision) {
            flush_backup(tab);
            continue;
        }
        autoCopy_.emplace(BackupCopy{i, tab.revision, size, {}});
        if (advance_copy(tab, *autoCopy_, copyAutoBlock, true)) break;
        autoCopy_.reset();
    }
    arm_backup_timer();
}

void Window::continue_autosave() {
    if (!autoCopy_) return;
    auto& copy = *autoCopy_;
    // Revisions are unique across tabs. If the tab moved or changed, leave
    // its deadline intact so the next timer reads the current document.
    if (copy.index < documents_.size()) {
        auto& tab = documents_[copy.index];
        if (tab.backupDeadline && tab.revision == copy.revision &&
            advance_copy(tab, copy, copyAutoBlock, false)) return;
    }
    autoCopy_.reset();
    arm_backup_timer();
}

void Window::close_window() {
    collect_backups();
    KillTimer(hwnd_, backupTimer);
    continue_close();
}

void Window::continue_close() try {
    // Keep gap-buffer pointers on the UI thread. Only complete, owned snapshots
    // enter the writer, even when a multibyte character crosses a block.
    // A queued autosave continuation becomes a no-op during shutdown.
    auto partial = std::exchange(autoCopy_, std::nullopt);
    bool waiting = closeCopy_.has_value();
    for (size_t i = closeCopy_ ? closeCopy_->index : 0; i < documents_.size(); ++i) {
        auto& tab = documents_[i];
        const bool continuing = closeCopy_.has_value();
        if (!continuing) {
            if (!tab.backupDeadline && !tab.dirty()) continue;
            tab.backupDeadline = 0;
            if (tab.backup_discarded() || tab.revision == tab.savedRevision) continue;
            waiting = true;
            if (tab.revision == tab.queuedRevision) continue;
            const auto size = sci(tab.editor, SCI_GETLENGTH);
            if (size <= backupBlockBytes || size > static_cast<LRESULT>(de::maxTextBytes)) {
                save_backup_now(tab);
                continue;
            }
            closeCopy_.emplace(BackupCopy{i, tab.revision, size, {}});
            if (partial && partial->revision == tab.revision && partial->size == size)
                closeCopy_->bytes = std::move(partial->bytes);
            if (!action_) begin_action(Action::exit);
        }
        if (advance_copy(tab, *closeCopy_, copyCloseBlock, !continuing)) return;
        closeCopy_.reset();
    }
    if (waiting) start(Action::exit, [this](Result&) { backupWriter_.finish(); });
    else save_session_and_close();
} catch (...) {
    // Starting the writer can fail after the first block locked editing.
    // Leave the window usable and rearm any outstanding recovery deadlines.
    closeCopy_.reset();
    if (action_ == Action::exit && !worker_.joinable()) end_action();
    arm_backup_timer();
    throw;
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
    // Only the UI thread may inspect the controls. Drain any remaining clean
    // snapshots and commit the immutable session without blocking its message loop.
    start(Action::exit, [this, entries = std::move(entries)](Result& result) {
        backupWriter_.finish();
        result.sessionWritten = de::write_session(entries);
        if (!result.sessionWritten)
            result.error = L"열려 있는 탭을 기록할 수 없습니다. 창을 열어 둡니다.";
    });
}

void load_recovery(const fs::path& copy, Result& result) {
    auto saved = de::read_backup(copy);
    const auto& info = saved.info;
    if (!info.original.empty()) {
        try {
            auto original = de::load(info.original);
            const FILETIME modified{original.stamp.timeLow, original.stamp.timeHigh};
            const bool unchanged = !info.originalStamp
                ? CompareFileTime(&modified, &info.updated) <= 0
                : original.stamp == *info.originalStamp;
            if (unchanged && same_path(original.path, info.original)) {
                result.document = std::move(original);
            } else {
                result.document.details = L"원본이 변경되어 복구본을 다른 이름으로 저장합니다.";
            }
        } catch (const de::Error&) {
            result.document.details = L"원본을 열 수 없어 복구본을 다른 이름으로 저장합니다.";
        }
    } else result.document.details = L"복구본  ·  UTF-8";
    result.document.text = std::move(saved.text);
    result.backup = std::move(saved.info);
    result.recoveredName = fs::path(result.backup.name).filename().native();
    if (result.recoveredName.empty()) result.recoveredName = L"복구한 문서";
    result.syntax = source_syntax(result.recoveredName, result.document.text);
}

void Window::restore_session(OpenRequest file) {
    if (!file.path.empty()) pendingOpen_.push_back(std::move(file));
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
    start(Action::restore, [tab = std::move(tab)](Result& result) mutable {
        result.sessionTab = std::move(tab);
        const auto& entry = result.sessionTab;
        if (entry.recovery) {
            load_recovery(entry.backup, result);
        } else if (de::is_read_only_format(entry.original)) {
            result.document.path = entry.original;
        } else if (!entry.original.empty()) {
            std::error_code error;
            if (!entry.backup.empty() && !fs::exists(entry.original, error) && !error) {
                load_recovery(entry.backup, result);
                return;
            }
            result.document = de::load(entry.original);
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
        focus_document();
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
    else open({std::move(entry.original)});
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
    autoCopy_.reset();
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
    start(Action::recover, [this, info = std::move(info), existing](Result& result) {
        // An immediately reopened draft can still be queued or being replaced.
        backupWriter_.wait_for_copy(info.copy);
        result.existingTab = existing;
        load_recovery(info.copy, result);
    });
}


void Window::reset(de::Document document, const tv::SyntaxProfile* profile, de::BackupInfo backup,
                   std::wstring recoveredName, bool remember, bool baseline) {
    if (active().previewing && active().sourcePosition) show_preview(false);
    active().sourcePosition.reset();
    flush_backup(active());
    active().backupFailed = false;
    active().backupPath = std::move(backup.copy);
    active().backupOriginal = backup.original.empty() ? document.path : std::move(backup.original);
    active().recovered = !recoveredName.empty();
    active().revision = ++nextBackupRevision_;
    active().queuedRevision = 0;
    active().savedRevision = active().recovered ? active().revision : 0;
    const fs::path suggested(document.path.has_extension() ? std::wstring{} : recoveredName);
    active().selectedExtension = suggested.extension().native();
    active().suggestedStem = suggested.stem().native();
    changingText_ = true;
    active().previewValid = false;
    set_text(editor_, document.text, result_.loaded.get());
    if (result_.loaded) {
        result_.loaded.reset();
        sci(editor_, SCI_SETTABWIDTH, tabWidth_);
        active().syntax = nullptr;
        active().lexer = {};
        active().appearanceGeneration = 0;
    }
    changingText_ = false;
    auto text = std::move(document.text);
    active().document = std::move(document);
    set_syntax(profile);
    if (active().preferencesGeneration != preferencesGeneration_) apply_preferences();
    if (sci(editor_, SCI_GETZOOM) != zoom_) apply_zoom();
    active().statusNote.clear();
    update_title();
    update_margin();
    show_preview(false);
    layout();
    if (!active().document.path.empty()) {
        if (remember) de::remember_extension(active().document.path.extension().native());
        if (baseline && !active().recovered) queue_backup(active(), std::move(text), true);
    }
}

void Window::open_files(std::vector<fs::path> files) {
    for (auto& file : files) pendingOpen_.push_back({std::move(file)});
    open_next();
}

void Window::open_next() {
    while (!action_ && !pendingOpen_.empty()) {
        auto file = std::move(pendingOpen_.front());
        pendingOpen_.pop_front();
        open(std::move(file));
    }
}

void Window::open_reader(const fs::path& path, size_t page) {
    auto pane = tv::create_reader(hwnd_, instance_, path, page, preferences(),
        [this](fs::path other) { open_files({std::move(other)}); });
    if (!pane) {
        reset({});
        throw de::Error(L"문서 보기 탭을 만들 수 없습니다.");
    }
    if (findOpen_) show_find(false);
    if (historyOpen_) toggle_history(false);
    ShowWindow(editor_, SW_HIDE);
    if (active().display()) ShowWindow(active().display(), SW_HIDE);
    active().document.path = path;
    active().reader = std::move(pane);
    update_title();
    layout();
    focus_document();
}

void Window::open(OpenRequest request) {
    auto path = fs::absolute(request.path).lexically_normal();
    if (const auto existing = find_document(path); existing >= 0) {
        activate_tab(existing);
        if (!active().reader) command(request.preview ? previewView : editView);
        return;
    }
    if (de::is_read_only_format(path)) {
        prepare_tab();
        open_reader(path, request.line);
        return;
    }
    std::vector<fs::path> openFiles;
    openFiles.reserve(documents_.size());
    for (const auto& tab : documents_)
        openFiles.push_back(tab.recovered ? tab.backupOriginal : tab.document.path);
    start(Action::open, [path = std::move(path), request, openFiles = std::move(openFiles)](Result& result) {
        result.line = request.line;
        std::error_code error;
        const auto canonical = fs::canonical(path, error);
        if (!error) {
            for (size_t i = 0; i < openFiles.size(); ++i) {
                if (!same_path(openFiles[i], canonical)) continue;
                result.existingTab = static_cast<int>(i);
                result.previewReady = request.preview;
                return;
            }
        }
        result.document = de::load(path, request.encoding);
        result.syntax = source_syntax(result.document.path, result.document.text);
        if (request.preview) {
            try {
                if (result.syntax && std::string_view(result.syntax->lexer) == "markdown")
                    render_markdown(result.document.text, result.document.path, result);
                else if (tv::has_preview(tv::source_format(result.document.path, result.document.text)))
                    result.rendered = render_draft(result.document.path, result.document.text);
                else result.useSource = true;
                result.previewReady = true;
            } catch (const std::exception&) {
                result.previewReady = false; // Keep the original accessible when rendering fails.
            }
        }
        try {
            result.backup.copy = de::named_backup_path(result.document.path);
        } catch (const std::exception&) {
        }
    });
}

void Window::save(bool as, bool closeOnSave) {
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
    start(Action::save, [text = buffer(), selection, encoding, expected, dialog, retainedBackup, closeOnSave](Result& result) mutable {
        result.syntax = source_syntax(selection.path, text);
        result.stamp = de::save(selection.path, text, encoding, selection.replace, expected ? &*expected : nullptr);
        result.selection = selection;
        result.encoding = encoding;
        result.saveAs = dialog;
        result.closeOnSave = closeOnSave;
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

void Window::apply_spacing() {
    if (active().markdown) active().markdown->canvas.set_spacing(linePercent_, tabWidth_, lineSeparators_);
    for (auto view : {editor_, preview_}) {
        if (!view) continue;
        sci(view, SCI_FW3_SETSPACING, linePercent_, spacePercent_);
        if (sci(view, SCI_GETTABWIDTH) != tabWidth_) sci(view, SCI_SETTABWIDTH, tabWidth_);
    }
}

void Window::choose_spacing(Command id) {
    const bool tabs = id == tabSpacing;
    auto& current = tabs ? tabWidth_ : id == lineSpacing ? linePercent_ : spacePercent_;
    const auto key = tabs ? L"TabWidth" : id == lineSpacing ? L"LinePercent" : L"SpacePercent";
    const auto menu = CreatePopupMenu();
    if (!menu) return;
    const auto add = [&](UINT value) {
        auto label = std::to_wstring(value) + (tabs ? L"칸" : L"%");
        if (value == (tabs ? 4u : 100u)) label += L" (기본값)";
        AppendMenuW(menu, MF_STRING | (current == value ? MF_CHECKED : 0), value, label.c_str());
    };
    if (tabs) {
        for (UINT value = 1; value <= 16; ++value) add(value);
    } else {
        for (UINT value : {50u, 75u, 100u, 110u, 120u, 125u, 150u, 175u, 200u, 250u, 300u})
            if (id != lineSpacing || value >= 100) add(value);
    }
    RECT anchor{};
    const auto trigger = button(id);
    show_menu_caption(id);
    GetWindowRect(trigger, &anchor);
    const auto choice = ui::track_popup_menu(core_, menu, TPM_LEFTALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
                                              anchor.left, anchor.bottom, hwnd_, {}, menuCaption_);
    hide_menu_caption();
    DestroyMenu(menu);
    if (!choice || choice == current) return;
    current = choice;
    SetWindowTextW(button(id), std::to_wstring(current).c_str());
    ++preferencesGeneration_;
    apply_spacing();
    if (!ui::write_setting(de::settings, key, current))
        report(L"간격 설정을 저장할 수 없습니다.");
}

void Window::apply_preferences() {
    active().preferencesGeneration = preferencesGeneration_;
    apply_line_separators();
    apply_spacing();
    for (auto view : {editor_, preview_}) tv::set_source_wrap(view, wrap_);
    if (active().markdown) active().markdown->canvas.set_wrap(wrap_);
    sci(editor_, SCI_SETVIEWWS, whitespace_ ? SCWS_VISIBLEALWAYS : SCWS_INVISIBLE);
    sci(editor_, SCI_FW3_SETAUTOINDENT, indent_);
}

std::array<HWND, 9> Window::search_controls() const {
    return {findField_, replacement_, button(replaceOne), button(replaceAll), button(findCase),
            button(toggleReplace), button(findPrevious), button(findNext), button(closeFind)};
}

bool Window::move_search_focus(HWND current, bool reverse) {
    const auto items = search_controls();
    if (!current) return false;
    const auto source = std::find(std::begin(items), std::end(items), current);
    if (source == std::end(items)) return false;
    auto index = static_cast<size_t>(source - items.begin());
    for (size_t n = 0; n < std::size(items); ++n) {
        index = (index + (reverse ? std::size(items) - 1 : 1)) % std::size(items);
        const auto next = items[index];
        if (!next || !IsWindowVisible(next) || !IsWindowEnabled(next)) continue;
        SetFocus(next);
        return true;
    }
    return false;
}

constexpr int maxQueryUnits = 32767;

std::wstring selected_query(HWND view) {
    if (sci(view, SCI_GETSELECTIONEMPTY) || sci(view, SCI_GETSELECTIONS) != 1 ||
        sci(view, SCI_SELECTIONISRECTANGLE)) return {};
    const auto first = sci(view, SCI_GETSELECTIONSTART), last = sci(view, SCI_GETSELECTIONEND);
    // A UTF-16 code unit requires at most three UTF-8 bytes. Reject large
    // selections before copying anything or moving the document gap.
    if (last <= first || last - first > 3 * maxQueryUnits ||
        sci(view, SCI_LINEFROMPOSITION, first) != sci(view, SCI_LINEFROMPOSITION, last)) return {};
    const int bytes = static_cast<int>(last - first);
    std::string text(bytes + 1, '\0');
    Sci_TextRangeFull range{{first, last}, text.data()};
    if (sci(view, SCI_GETTEXTRANGEFULL, 0, reinterpret_cast<LPARAM>(&range)) != bytes) return {};
    std::wstring query(std::min(bytes, maxQueryUnits), L'\0');
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), bytes,
                                          query.data(), static_cast<int>(query.size()));
    query.resize(count);
    return query;
}

void Window::show_find(bool show, bool withReplace) {
    searchNote_.clear();
    if (!show) {
        clear_match();
        if (replacing_) {
            replacing_ = false;
            ui::set_tool_button_active(button(toggleReplace), false);
        }
    }
    const auto view = active().previewing ? preview_ : editor_;
    if (show && !findField_) {
        for (auto id : {findCase, toggleReplace, findPrevious, findNext, closeFind}) {
            if (!create_tool(id)) throw de::Error(L"찾기 도구를 만들 수 없습니다.");
            core_.set_font(button(id));
        }
        // Native edit accessibility uses the preceding static label even after typing.
        CreateWindowExW(0, WC_STATICW, L"찾기", WS_CHILD, 0, 0, 0, 0, hwnd_, nullptr, instance_, nullptr);
        findField_ = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
            0, 0, 0, 0, hwnd_, reinterpret_cast<HMENU>(findField), instance_, nullptr);
        if (!findField_) return;
        core_.set_font(findField_);
        SendMessageW(findField_, EM_SETLIMITTEXT, maxQueryUnits, 0);
        SendMessageW(findField_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"찾기"));
    }
    noMatch_ = false;
    findOpen_ = show;
    resumeSearchFocus_ = nullptr;
    ui::set_tool_button_active(button(toggleFind), show);
    if (!show) {
        layout();
        focus_document();
        return;
    }
    const auto query = active().previewing && active().markdown
        ? active().markdown->canvas.selected_content(maxQueryUnits) : selected_query(view);
    if (!query.empty() && query.find_first_of(L"\r\n\0", 0, 3) == std::wstring::npos)
        SetWindowTextW(findField_, query.c_str());
    if (withReplace) {
        // Ctrl+R needs only the final toolbar layout and a single focus change.
        set_replace(true);
        return;
    }
    layout();
    SetFocus(findField_);
    SendMessageW(findField_, EM_SETSEL, 0, -1);
}

std::wstring field_text(HWND field) {
    std::wstring text(GetWindowTextLengthW(field) + 1, L'\0');
    text.resize(GetWindowTextW(field, text.data(), static_cast<int>(text.size())));
    return text;
}

void Window::set_replace(bool show) {
    if (show && !replacement_) {
        for (auto id : {replaceOne, replaceAll}) {
            if (!create_tool(id)) throw de::Error(L"바꾸기 버튼을 만들 수 없습니다.");
            core_.set_font(button(id));
        }
        CreateWindowExW(0, WC_STATICW, L"바꿀 내용", WS_CHILD, 0, 0, 0, 0, hwnd_, nullptr, instance_, nullptr);
        replacement_ = CreateWindowExW(0, WC_EDITW, L"", WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
            0, 0, 0, 0, hwnd_, reinterpret_cast<HMENU>(replacementField), instance_, nullptr);
        if (!replacement_) throw de::Error(L"바꾸기 입력란을 만들 수 없습니다.");
        core_.set_font(replacement_);
        SendMessageW(replacement_, EM_SETLIMITTEXT, maxQueryUnits, 0);
        SendMessageW(replacement_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"바꿀 내용"));
    }
    replacing_ = show;
    ui::set_tool_button_active(button(toggleReplace), show);
    layout();
    const auto field = show && GetWindowTextLengthW(findField_) ? replacement_ : findField_;
    SetFocus(field);
    SendMessageW(field, EM_SETSEL, 0, -1);
}

void Window::replace_range(LRESULT start, LRESULT end, std::string_view text, AfterEdit caret) {
    if (active().previewing || active().reader || sci(editor_, SCI_GETREADONLY)) return;
    if (sci(editor_, SCI_GETLENGTH) - (end - start) + text.size() > de::maxTextBytes)
        throw de::Error(L"결과가 편집 가능한 크기를 초과합니다.");
    sci(editor_, SCI_BEGINUNDOACTION);
    sci(editor_, SCI_SETTARGETRANGE, start, end);
    sci(editor_, SCI_REPLACETARGETMINIMAL, text.size(), reinterpret_cast<LPARAM>(text.empty() ? "" : text.data()));
    sci(editor_, SCI_ENDUNDOACTION);
    const auto last = start + static_cast<LRESULT>(text.size());
    sci(editor_, SCI_SETSEL, caret == AfterEdit::end ? last : start, caret == AfterEdit::start ? start : last);
    sci(editor_, SCI_SCROLLCARET);
}

void Window::replace_match(bool all) {
    if (!replacing_ || active().previewing || active().reader) return;
    const auto query = de::to_utf8(field_text(findField_));
    if (query.empty()) { SetFocus(findField_); return; }
    const auto value = de::to_utf8(field_text(replacement_));
    if (!all) {
        const auto first = sci(editor_, SCI_GETSELECTIONSTART), last = sci(editor_, SCI_GETSELECTIONEND);
        Sci_TextToFindFull needle{{first, last}, query.c_str(), {}};
        if (sci(editor_, SCI_GETSELECTIONS) == 1 && first < last &&
            sci(editor_, SCI_FINDTEXTFULL, caseSensitive_ ? SCFIND_MATCHCASE : 0,
                reinterpret_cast<LPARAM>(&needle)) == first && needle.chrgText.cpMax == last)
            replace_range(first, last, value);
        find_match(false);
        return;
    }
    process_text(0, sci(editor_, SCI_GETLENGTH), de::ReplacePlan(query, value, caseSensitive_), [this](de::Replacement result) {
        clear_match();
        if (result.end) {
            replace_range(result.first, result.end, result.text, AfterEdit::start);
        }
        noMatch_ = !result.count;
        if (!result.count) searchNote_.clear();
        else if (!result.end) searchNote_ = L"바꿀 내용이 원문과 같습니다.";
        else searchNote_ = std::to_wstring(result.count) + L"개 바꿈  ·  Ctrl+Z 실행 취소";
        status();
    });
}

void Window::select_markdown_match(size_t base, int64_t offset) {
    auto& md = *active().markdown;
    const auto count = static_cast<int64_t>(md.matches->count());
    noMatch_ = !count;
    if (count) {
        md.match = static_cast<size_t>((static_cast<int64_t>(base) + offset % count + count) % count);
        const auto hit = md.matches->match(*md.document, md.match);
        md.canvas.set_find(&*md.matches, hit);
        // Do not jump back if the user has scrolled after seeing the early result.
        if (pendingHighlight_ != hit) md.canvas.reveal_match(hit);
        searchNote_ = L"검색 결과 " + std::to_wstring(md.match + 1) + L" / " + std::to_wstring(count);
    }
    status();
}

void Window::finish_markdown_find() {
    if (!markdownSearch_) return;
    if (selectedTab_ < 0 || !active().previewing || !active().markdown) {
        cancel_markdown_find();
        return;
    }
    auto& md = *active().markdown;
    if (!markdownSearch_->ready.load(std::memory_order_acquire)) {
        const auto& job = *markdownSearch_;
        if (!pendingHighlight_ && pendingMatchOffset_ == (job.origin->backwards ? -1 : 0) &&
            job.firstReady.load(std::memory_order_acquire)) {
            pendingHighlight_ = job.first;
            md.canvas.set_find(nullptr, job.first, job.firstLength);
            md.canvas.reveal_match(job.first);
        }
        return;
    }
    KillTimer(hwnd_, markdownFindTimer);
    auto job = std::move(markdownSearch_);
    if (!job->index) {
        md.canvas.set_find(nullptr);
        pendingHighlight_.reset();
        searchNote_ = L"검색을 완료할 수 없습니다.";
        status();
        return;
    }
    md.matches = std::move(job->index);
    select_markdown_match(md.matches->at_or_after(job->origin->row), pendingMatchOffset_);
    pendingHighlight_.reset();
}

void Window::find_match(bool backwards) {
    searchNote_.clear();
    if (!findField_ || !GetWindowTextLengthW(findField_)) {
        show_find(true);
        return;
    }
    const auto query = field_text(findField_);
    if (active().previewing && active().markdown) {
        auto& md = *active().markdown;
        if (md.matches) {
            select_markdown_match(md.match, backwards ? -1 : 1);
            return;
        }
        if (markdownSearch_) {
            pendingMatchOffset_ += backwards ? -1 : 1;
            return;
        }
        tv::TextQuery term(query, caseSensitive_);
        if (md.document->preview.rows.size() < 2048 && md.document->text.size() < 65536) {
            md.matches.emplace(*md.document, std::move(term), true, std::stop_token{});
            select_markdown_match(md.matches->at_or_after(md.canvas.first_row()), backwards ? -1 : 0);
            return;
        }
        noMatch_ = false;
        pendingMatchOffset_ = backwards ? -1 : 0;
        try {
            if (!markdownFinder_) markdownFinder_ = std::make_unique<tv::FindWorker>();
            markdownSearch_ = std::make_shared<tv::FindTask>();
            markdownSearch_->origin = tv::FindOrigin{md.canvas.first_row(), backwards};
            markdownSearch_->notify = [window = hwnd_] { PostMessageW(window, markdownFindReady, 0, 0); };
            // The timer also handles a full Windows message queue.
            if (!SetTimer(hwnd_, markdownFindTimer, 250, nullptr)) throw de::Error(L"검색 타이머 오류");
            markdownFinder_->submit(markdownSearch_, md.document, std::move(term), true);
        } catch (const std::exception&) {
            cancel_markdown_find();
            searchNote_ = L"검색을 시작할 수 없습니다.";
        }
        status();
        return;
    }
    const auto needle = de::to_utf8(query);
    const auto view = active().previewing ? preview_ : editor_;
    const auto start = sci(view, backwards ? SCI_GETSELECTIONSTART : SCI_GETSELECTIONEND);
    const auto length = sci(view, SCI_GETLENGTH);
    const auto search = [&](LRESULT from, LRESULT to) {
        sci(view, SCI_SETTARGETRANGE, from, to);
        return sci(view, SCI_SEARCHINTARGET, needle.size(), reinterpret_cast<LPARAM>(needle.data())) >= 0;
    };
    sci(view, SCI_SETSEARCHFLAGS, caseSensitive_ ? SCFIND_MATCHCASE : 0);
    const auto end = backwards ? 0 : length;
    const auto beginning = backwards ? length : 0;
    noMatch_ = !search(start, end) && (start == beginning || !search(beginning, end));
    if (noMatch_) clear_match();
    else {
        matchStart_ = sci(view, SCI_GETTARGETSTART);
        matchEnd_ = sci(view, SCI_GETTARGETEND);
        sci(view, SCI_SETSEL, matchStart_, matchEnd_);
        matchView_ = view;
        searchNote_ = L"검색 결과  ·  " + std::to_wstring(sci(view, SCI_LINEFROMPOSITION, matchStart_) + 1) +
                      L"행, " + std::to_wstring(sci(view, SCI_GETCOLUMN, matchStart_) + 1) + L"열";
        paint_match();
        sci(view, SCI_SCROLLCARET);
    }
    status();
}

std::wstring short_label(std::string_view text) {
    size_t size = std::min<size_t>(text.size(), 192);
    while (size < text.size() && (text[size] & 0xc0) == 0x80) --size;
    auto title = de::from_utf8(text.substr(0, size));
    std::replace(title.begin(), title.end(), L'\t', L' ');
    if (size != text.size()) title += L"…";
    return title;
}

void Window::actions() {
    std::vector<de::Choice> items;
    const auto add = [&](Command id, const wchar_t* name, const wchar_t* detail) {
        items.push_back({id, name, detail});
    };
    add(switchDocument, L"열린 문서 검색", L"Ctrl+P");
    add(newFile, L"새 문서", L"Ctrl+N");
    add(openFile, L"파일 열기", L"Ctrl+O");
    if (!closed_.empty()) add(reopenFile, L"닫은 파일 다시 열기", L"Ctrl+Shift+T");
    if (!active().document.path.empty()) {
        add(copyPath, L"전체 경로 복사", L"파일");
        add(showInFolder, L"탐색기에서 파일 선택", L"파일");
    }
    if (!active().reader) {
        const bool md = active().lexer == "markdown";
        add(saveFile, L"저장", L"Ctrl+S");
        add(saveAs, L"다른 이름으로 저장", L"Ctrl+Shift+S");
        add(togglePreview, active().previewing ? L"편집으로 전환" : L"보기로 전환", L"Ctrl+M");
        add(focusFind, L"문서에서 찾기", L"Ctrl+F");
        if (!active().previewing) add(focusReplace, L"찾기 및 바꾸기", L"Ctrl+R");
        add(jumpLine, L"줄로 이동", L"Ctrl+G");
        add(documentStats, L"문서 통계", L"글자 수 · 단어 수 · 줄 수");
        if (md) add(outline, L"제목으로 이동", L"Markdown 목차 · Ctrl+Shift+O");
        add(toggleHistory, L"히스토리와 복구본", L"Ctrl+H");
        add(toggleAppearance, L"색상과 간격 도구 표시 전환", L"모양");
        add(toggleWrap, L"자동 줄바꿈 전환", L"Alt+Z");
        add(resetZoom, L"글자 크기 초기화", L"Ctrl+0");
        if (!active().previewing) {
            add(markLine, L"현재 줄 책갈피 전환", L"Ctrl+F2");
            add(listMarks, L"책갈피 목록", L"이동");
            add(nextMark, L"다음 책갈피", L"F2");
            add(previousMark, L"이전 책갈피", L"Shift+F2");
            add(clearMarks, L"책갈피 모두 지우기", L"현재 탭");
            add(duplicate, L"선택 영역 또는 줄 복제", L"Ctrl+D");
            add(removeLine, L"줄 삭제", L"Ctrl+Shift+K");
            add(moveUp, L"줄 위로 이동", L"Alt+↑");
            add(moveDown, L"줄 아래로 이동", L"Alt+↓");
            if (!sci(editor_, SCI_GETSELECTIONEMPTY)) {
                add(upperCase, L"대문자로 변환", L"선택 영역");
                add(lowerCase, L"소문자로 변환", L"선택 영역");
            }
            const auto scope = sci(editor_, SCI_GETSELECTIONEMPTY) ? L"문서 전체" : L"선택한 줄";
            add(trimLines, L"줄 끝 공백과 탭 제거", scope);
            add(compactBlank, L"연속 빈 줄 하나로 정리", scope);
            add(sortLines, L"줄 오름차순 정렬", scope);
            add(sortReverse, L"줄 내림차순 정렬", scope);
            add(uniqueLines, L"중복 줄 제거", scope);
            add(toLf, L"줄바꿈을 LF로 변환", L"문서 전체 · Unix");
            add(toCrlf, L"줄바꿈을 CRLF로 변환", L"문서 전체 · Windows");
            add(insertDate, L"오늘 날짜 삽입", L"YYYY-MM-DD");
            add(insertTime, L"현재 시각 삽입", L"HH:MM:SS");
            if (md) {
                add(headingOne, L"제목 1", L"Markdown · #");
                add(headingTwo, L"제목 2", L"Markdown · ##");
                add(headingThree, L"제목 3", L"Markdown · ###");
                add(bullets, L"글머리표 목록", L"Markdown");
                add(numbers, L"번호 목록", L"Markdown");
                add(quotation, L"인용문", L"Markdown");
                add(fencedCode, L"코드 블록", L"Markdown");
                add(insertTable, L"표 삽입", L"Markdown");
            }
        }
    }
    add(settingsMenu, L"설정", L"화면과 동작");
    const int choice = de::choose_action(hwnd_, theme_, L"명령 검색", items);
    if (choice >= 0) command(static_cast<Command>(choice));
}

void Window::choose_line(std::vector<de::Choice> rows, bool headings) {
    if (rows.empty()) {
        searchNote_ = headings ? L"#으로 시작하는 제목이 없습니다." : L"Ctrl+F2로 책갈피를 추가하세요.";
        status();
        return;
    }
    const auto line = de::choose_action(hwnd_, theme_, headings ? L"제목으로 이동" : L"책갈피", rows);
    if (line >= 0) {
        if (active().previewing) show_preview(false);
        sci(editor_, SCI_GOTOLINE, line);
        focus_document();
    }
}

void Window::run_action(Command id) {
    const auto& path = active().document.path;
    if (id == switchDocument) {
        std::vector<de::Choice> tabs;
        for (const auto& tab : documents_) {
            const int index = static_cast<int>(tabs.size());
            auto label = document_name(tab);
            if (tab.dirty()) label = L"* " + label;
            tabs.push_back({index, std::move(label), tab.document.path.empty() ?
                            L"저장 전 문서" : tab.document.path.native()});
        }
        const auto selected = de::choose_action(hwnd_, theme_, L"열린 문서", tabs, selectedTab_);
        if (selected >= 0) activate_tab(selected);
        return;
    }
    if (id == reopenFile) {
        while (!closed_.empty() && find_document(closed_.back().path) >= 0) closed_.pop_back();
        if (!closed_.empty()) {
            auto request = std::move(closed_.back());
            closed_.pop_back();
            open(std::move(request));
        }
        return;
    }
    if (id == copyPath || id == showInFolder) {
        if (path.empty()) return;
        if (id == copyPath) {
            const auto bytes = de::to_utf8(path.native());
            sci(editor_, SCI_COPYTEXT, bytes.size(), reinterpret_cast<LPARAM>(bytes.data()));
        } else {
            const auto item = ILCreateFromPathW(path.c_str());
            const auto hr = item ? SHOpenFolderAndSelectItems(item, 0, nullptr, 0) : E_FAIL;
            CoTaskMemFree(item);
            if (FAILED(hr)) throw de::Error(L"탐색기에서 파일을 선택할 수 없습니다.");
        }
        focus_document();
        return;
    }
    if (active().reader) return;
    const auto length = sci(editor_, SCI_GETLENGTH);
    const auto caret = sci(editor_, SCI_GETCURRENTPOS);
    const auto current = sci(editor_, SCI_LINEFROMPOSITION, caret);
    if (id == documentStats) {
        process_text(0, length, de::counts, [this](de::Counts c) {
            const auto description = document_name() + L"\n\n글자 수  " + std::to_wstring(c.characters) +
                L"   (공백 제외 " + std::to_wstring(c.nonSpace) + L")\n단어 수  " + std::to_wstring(c.words) +
                L"\n줄 수  " + std::to_wstring(c.lines) + L"\nUTF-8 크기  " + std::to_wstring(c.bytes) +
                L" 바이트\n\nCRLF  " + std::to_wstring(c.crlf) + L"     LF  " + std::to_wstring(c.lf) +
                L"     CR  " + std::to_wstring(c.cr);
            MessageBoxW(hwnd_, description.c_str(), L"원본 문서 통계", MB_OK | MB_ICONINFORMATION);
        });
        return;
    }
    if (id == outline && active().lexer == "markdown") {
        process_text(0, length, [](std::string_view text) {
            std::vector<de::Choice> rows;
            for (const auto& h : de::headings(text))
                rows.push_back({static_cast<int>(h.line - 1), std::wstring(2 * (h.level - 1), L' ') + short_label(h.text),
                                std::to_wstring(h.line) + L"행 · 제목 " + std::to_wstring(h.level)});
            return rows;
        }, [this](std::vector<de::Choice> rows) { choose_line(std::move(rows), true); });
        return;
    }
    if (id == listMarks) {
        std::vector<de::Choice> rows;
        for (auto line = sci(editor_, SCI_MARKERNEXT, 0, 1); line >= 0;
             line = sci(editor_, SCI_MARKERNEXT, line + 1, 1)) {
            const auto from = sci(editor_, SCI_POSITIONFROMLINE, line);
            auto title = short_label(range_bytes(editor_, from, sci(editor_, SCI_GETLINEENDPOSITION, line)));
            rows.push_back({static_cast<int>(line), title.empty() ? L"(빈 줄)" : std::move(title),
                            std::to_wstring(line + 1) + L"행"});
        }
        choose_line(std::move(rows), false);
        return;
    }
    if (id == outline || active().previewing || sci(editor_, SCI_GETREADONLY)) return;
    searchNote_.clear();
    if (id == markLine || id == clearMarks) {
        if (id == clearMarks) sci(editor_, SCI_MARKERDELETEALL, 0);
        else sci(editor_, (sci(editor_, SCI_MARKERGET, current) & 1) ? SCI_MARKERDELETE : SCI_MARKERADD, current, 0);
        sci(editor_, SCI_SETMARGINWIDTHN, 1, sci(editor_, SCI_MARKERNEXT, 0, 1) >= 0 ? core_.px(14) : 0);
    } else if (id == nextMark || id == previousMark) {
        const bool next = id == nextMark;
        const auto seek = next ? SCI_MARKERNEXT : SCI_MARKERPREVIOUS;
        auto line = current == 0 && !next ? -1 : sci(editor_, seek, next ? current+1 : current-1, 1);
        if (line < 0) line = sci(editor_, seek, next ? 0 : sci(editor_, SCI_GETLINECOUNT)-1, 1);
        if (line >= 0) sci(editor_, SCI_GOTOLINE, line);
        else searchNote_ = L"Ctrl+F2로 책갈피를 추가하세요.";
    } else if (id >= duplicate && id <= lowerCase) {
        constexpr UINT commands[]{SCI_SELECTIONDUPLICATE, SCI_LINEDELETE, SCI_MOVESELECTEDLINESUP,
                                  SCI_MOVESELECTEDLINESDOWN, SCI_UPPERCASE, SCI_LOWERCASE};
        sci(editor_, commands[id - duplicate]);
    } else edit_text(id);
    status();
    focus_document();
}

void Window::edit_text(Command id) {
    if (sci(editor_, SCI_GETSELECTIONS) != 1 || sci(editor_, SCI_SELECTIONISRECTANGLE))
        throw de::Error(L"한 영역만 선택해 주세요.");
    const auto first = sci(editor_, SCI_GETSELECTIONSTART), last = sci(editor_, SCI_GETSELECTIONEND);
    const auto mode = sci(editor_, SCI_GETEOLMODE);
    const std::string_view newline = mode == SC_EOL_CRLF ? "\r\n" : mode == SC_EOL_LF ? "\n" : "\r";
    if (id == insertDate || id == insertTime) {
        SYSTEMTIME now{};
        GetLocalTime(&now);
        char value[32]{};
        if (id == insertDate) sprintf_s(value, "%04u-%02u-%02u", now.wYear, now.wMonth, now.wDay);
        else sprintf_s(value, "%02u:%02u:%02u", now.wHour, now.wMinute, now.wSecond);
        replace_range(first, last, value);
        return;
    }
    if ((id == insertTable || id >= headingOne) && active().lexer != "markdown") return;
    const auto startLine = sci(editor_, SCI_LINEFROMPOSITION, first);
    const auto start = sci(editor_, SCI_POSITIONFROMLINE, startLine);
    if (id == insertTable) {
        const auto size = ui::choose_table_size(hwnd_, button(actionsMenu), theme_);
        if (!size) return;
        std::string table;
        if (start < first) table += newline;
        const auto position = first + static_cast<LRESULT>(table.size()) + 2;
        for (unsigned r = 0; r <= size->rows; ++r) {
            table += '|';
            for (unsigned c = 0; c < size->columns; ++c) table += r == 1 ? " --- |" : "   |";
            table += newline;
        }
        replace_range(first, last, table);
        sci(editor_, SCI_GOTOPOS, position);
        return;
    }
    if (id < trimLines || id > fencedCode) return;
    const auto length = sci(editor_, SCI_GETLENGTH);
    const bool endings = id == toLf || id == toCrlf;
    const bool whole = endings || (first == last && id < headingOne);
    const auto from = whole ? 0 : start;
    LRESULT to = length;
    if (!whole) {
        const auto lastLine = sci(editor_, SCI_LINEFROMPOSITION, last);
        if (last > first && last == sci(editor_, SCI_POSITIONFROMLINE, lastLine)) to = last;
        else to = sci(editor_, SCI_GETLINEENDPOSITION, lastLine);
    }
    const auto column = sci(editor_, SCI_GETCOLUMN, first);
    process_text(from, to, [id, newline](std::string_view bytes) {
        return de::transform_lines(bytes, static_cast<de::Change>(id - trimLines), newline);
    }, [=, this](std::string result) {
        if (!source_range(editor_, from, to).equals(result)) {
            replace_range(from, to, result, !whole && first != last ? AfterEdit::select : AfterEdit::end);
            if (whole) {
                const auto line = std::min(startLine, sci(editor_, SCI_GETLINECOUNT) - 1);
                sci(editor_, SCI_GOTOPOS, sci(editor_, SCI_FINDCOLUMN, line, column));
            } else if (id == fencedCode && first == last) {
                sci(editor_, SCI_GOTOLINE, startLine + 1);
            }
        }
        if (endings) sci(editor_, SCI_SETEOLMODE, id == toLf ? SC_EOL_LF : SC_EOL_CRLF);
    });
}

void Window::command(Command id) {
    if (action_ || selectedTab_ < 0) return;
    if (id == actionsMenu) { actions(); return; }
    if (id >= switchDocument && id <= fencedCode) { run_action(id); return; }
    if (active().reader && id != settingsMenu && id != lightTheme && id != darkTheme &&
        id != normalScroll && id != smoothScroll && id != toggleWrap && id != openFile && id != newFile && id != newMail && id != closeTab &&
        id != scrollTabsLeft && id != scrollTabsRight && id != nextTab && id != previousTab) return;
    switch (id) {
    case newMail: de::new_mail_document(); break;
    case newFile:
        if (!add_tab()) throw de::Error(L"문서 탭을 만들 수 없습니다.");
        break;
    case closeTab: close_tab(selectedTab_); break;
    case scrollTabsLeft: case scrollTabsRight:
        layout_tabs(id == scrollTabsLeft ? -1 : 1);
        focus_document();
        break;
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
    case documentTextColor: case documentBackColor: choose_document_color(id); break;
    case lineSpacing: case spaceSpacing: case tabSpacing: choose_spacing(id); break;
    case toggleWrap:
        wrap_ = !wrap_;
        ++preferencesGeneration_;
        SendMessageW(button(toggleWrap), BM_SETCHECK, wrap_ ? BST_CHECKED : BST_UNCHECKED, 0);
        sync_readers();
        if (!active().reader) apply_preferences();
        if (!ui::write_setting(tv::wrapSettings, L"WordWrap", wrap_)) report(L"자동 줄바꿈 설정을 저장할 수 없습니다.");
        focus_document();
        break;
    case toggleIndent:
        indent_ = !indent_;
        ++preferencesGeneration_;
        apply_preferences();
        if (!ui::write_setting(de::settings, L"AutoIndent", indent_)) report(L"들여쓰기 설정을 저장할 수 없습니다.");
        break;
    case toggleWhitespace:
        whitespace_ = !whitespace_;
        ++preferencesGeneration_;
        apply_preferences();
        if (!ui::write_setting(de::settings, L"Whitespace", whitespace_)) report(L"공백 표시 설정을 저장할 수 없습니다.");
        break;
    case toggleAppearance:
        if (!appearanceOpen_ && !create_appearance_tools()) {
            report(L"모양 도구를 만들 수 없습니다.");
            break;
        }
        appearanceOpen_ = !appearanceOpen_;
        update_color_buttons();
        ui::set_tool_button_active(button(toggleAppearance), appearanceOpen_);
        layout();
        focus_document();
        if (!ui::write_setting(de::settings, L"ShowAppearance", appearanceOpen_))
            report(L"모양 도구 표시 설정을 저장할 수 없습니다.");
        break;
    case findCase:
        caseSensitive_ = !caseSensitive_;
        clear_match();
        ui::set_tool_button_active(button(findCase), caseSensitive_);
        find_match(false);
        SetFocus(findField_);
        break;
    case focusReplace: case toggleReplace:
        if (!active().previewing) {
            if (!findOpen_) show_find(true, true);
            else set_replace(id == focusReplace || !replacing_);
        }
        break;
    case replaceOne: case replaceAll: replace_match(id == replaceAll); break;
    case closeFind: show_find(false); break;
    case toggleFind: show_find(!findOpen_); break;
    case focusFind: show_find(true); break;
    case findPrevious: case findNext: find_match(id == findPrevious); break;
    case jumpLine: {
        if (active().previewing && active().markdown) {
            auto& md = *active().markdown;
            if (const auto line = ui::choose_line_number(hwnd_, theme_, md.canvas.first_line(), md.document->starts.size()))
                md.canvas.display(md.document.get(), true, *line);
            focus_document();
            break;
        }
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
    case resetZoom:
        active().zoomWheelRemainder = 0;
        set_zoom(0);
        break;
    case markdownBold: case markdownItalic: case markdownUnderline: case markdownStrikethrough:
        if (!active().previewing && active().lexer == "markdown") {
            toggle_inline_format(editor_, id);
            update_format_buttons();
            SetFocus(editor_);
        }
        break;
    case togglePreview:
        command(active().previewing ? editView : previewView);
        break;
    case editView:
        if (!active().previewing) break;
        active().statusNote.clear();
        show_preview(false);
        break;
    case previewView:
        if (active().previewing) break;
        if (active().previewValid) {
            show_preview(true);
            break;
        }
        if (active().lexer != "markdown" && !needs_preview(editor_, document_name())) {
            display_preview(true);
            break;
        }
        start(Action::preview, [name = fs::path(document_name()), text = buffer(),
                                markdown = active().lexer == "markdown"](Result& result) {
            if (markdown) render_markdown(text, name, result);
            else result.rendered = render_draft(name, text);
        });
        break;
    case settingsMenu: {
        const auto menu = CreatePopupMenu();
        if (!menu) break;
        AppendMenuW(menu, MF_STRING, actionsMenu, L"명령 검색…\tCtrl+Shift+P");
        AppendMenuW(menu, MF_STRING, switchDocument, L"열린 문서…\tCtrl+P");
        if (active().reader) active().reader->append_options(menu);
        else {
            AppendMenuW(menu, MF_STRING, jumpLine, L"줄로 이동\tCtrl+G");
            if (active().lexer == "markdown") AppendMenuW(menu, MF_STRING, outline, L"제목으로 이동…\tCtrl+Shift+O");
        }
        if (GetMenuItemCount(menu)) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | (theme_ == ui::Theme::light ? MF_CHECKED : 0), lightTheme, L"밝은 테마");
        AppendMenuW(menu, MF_STRING | (theme_ == ui::Theme::dark ? MF_CHECKED : 0), darkTheme, L"어두운 테마");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        tv::append_scroll_choices(menu, normalScroll, smoothScroll, smoothScroll_);
        if (!active().reader) {
            AppendMenuW(menu, MF_STRING, chooseFindHighlight, L"검색 하이라이트 배경색…");
            AppendMenuW(menu, MF_STRING | (lineSeparators_ ? MF_CHECKED : 0),
                        toggleLineSeparators, L"줄 구분선 표시");
            AppendMenuW(menu, MF_STRING | (whitespace_ ? MF_CHECKED : 0), toggleWhitespace, L"공백과 탭 표시");
            AppendMenuW(menu, MF_STRING | (indent_ ? MF_CHECKED : 0), toggleIndent, L"자동 들여쓰기");
        }
        RECT anchor{};
        GetWindowRect(button(settingsMenu), &anchor);
        const auto selected = ui::track_popup_menu(core_, menu, TPM_RIGHTALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
                                                  anchor.right, anchor.bottom, hwnd_, {}, button(settingsMenu));
        DestroyMenu(menu);
        if (selected >= tv::readerOptionBase && active().reader)
            active().reader->option(selected - tv::readerOptionBase);
        else if (selected) command(static_cast<Command>(selected));
        break;
    }
    case chooseFindHighlight: {
        const auto chosen = de::choose_document_color(hwnd_, button(settingsMenu), core_, findBack_,
            defaultFindBack, L"검색 하이라이트 배경색", L"기본 색상");
        if (chosen) {
            findBack_ = *chosen;
            if (active().markdown) style_markdown();
            paint_match();
            if (!ui::write_setting(de::settings, L"FindHighlight", findBack_))
                report(L"검색 하이라이트 배경색을 저장할 수 없습니다.");
        }
        break;
    }
    case normalScroll: case smoothScroll:
        smoothScroll_ = id == smoothScroll;
        sync_readers();
        for (const auto& tab : documents_) {
            if (tab.reader) continue;
            tv::set_source_smooth_scroll(tab.editor, smoothScroll_);
            tv::set_source_smooth_scroll(tab.preview, smoothScroll_);
            if (tab.markdown) tab.markdown->canvas.set_smooth_scroll(smoothScroll_);
        }
        if (!tv::save_smooth_scroll(smoothScroll_)) report(L"스크롤 설정을 저장할 수 없습니다.");
        break;
    case toggleLineSeparators:
        lineSeparators_ = !lineSeparators_;
        ++preferencesGeneration_;
        apply_line_separators();
        if (!ui::write_setting(de::settings, L"LineSeparators", lineSeparators_))
            report(L"라인 표시 설정을 저장할 수 없습니다.");
        break;
    case lightTheme: case darkTheme:
        theme_ = id == lightTheme ? ui::Theme::light : ui::Theme::dark;
        sync_readers();
        appearance();
        if (!ui::write_theme(de::settings, theme_)) report(L"테마 설정을 저장할 수 없습니다.");
        break;
    }
}

void Window::start(Action action, std::function<void(Result&)> operation) {
    result_ = {};
    DocumentLoader loader;
    if (action == Action::open || action == Action::restore || action == Action::recover)
        loader.reset(reinterpret_cast<Scintilla::ILoader*>(sci(editor_, SCI_CREATELOADER)));
    worker_ = std::jthread([this, operation = std::move(operation), loader = std::move(loader)]() mutable {
        try {
            operation(result_);
            const auto& text = result_.document.text;
            if (loader && text.size() >= 256 * 1024 && result_.error.empty()) {
                if (loader->AddData(text.data(), static_cast<Sci_Position>(text.size())) != SC_STATUS_OK)
                    throw de::Error(L"문서를 편집할 메모리가 부족합니다.");
                result_.loaded = std::move(loader);
            }
        } catch (const de::Error& error) {
            result_.error = error.message;
        } catch (const std::exception&) {
            result_.error = L"작업을 완료할 수 없습니다. 파일 경로와 사용 가능한 메모리를 확인하세요.";
        }
        PostMessageW(hwnd_, completed, 0, 0);
    });
    if (action != Action::exit || action_ != Action::exit) begin_action(action);
}

void Window::begin_action(Action action) {
    action_ = action;
    switch (action) {
    case Action::open: active().statusNote = L"파일을 여는 중…"; break;
    case Action::save: active().statusNote = L"저장 중…"; break;
    case Action::textWork: active().statusNote = L"문서 처리 중…"; break;
    case Action::preview: active().statusNote = L"보기 화면을 준비하는 중…"; break;
    case Action::history: active().statusNote = L"히스토리를 불러오는 중…"; break;
    case Action::recover: active().statusNote = L"복구본을 여는 중…"; break;
    case Action::restore: active().statusNote = L"이전 탭을 복원하는 중…"; break;
    case Action::removeRecovery: active().statusNote = L"복구본을 삭제하는 중…"; break;
    case Action::exit: active().statusNote = L"복구본과 열린 탭을 저장하는 중…"; break;
    }
    sci(editor_, SCI_SETREADONLY, TRUE);
    // The command gate and read-only document take effect immediately. Avoid flashing
    // every toolbar button off and on during short operations and chained restores.
    if (SetTimer(hwnd_, busyTimer, 160, nullptr))
        return;
    if (action != Action::preview) update_title();
    status();
}

void Window::display_preview(bool useSource) {
    cancel_markdown_find();
    if (active().shares_source()) throw de::Error(L"원문을 편집 모드로 전환한 뒤 다시 시도하세요.");
    active().sourcePosition.reset();
    if (result_.markdown) {
        auto& md = active().markdown;
        if (!md) {
            md = std::make_unique<MarkdownPreview>(core_);
            if (!md->canvas.create(hwnd_, instance_)) {
                md.reset();
                throw de::Error(L"문서 보기 창을 만들 수 없습니다.");
            }
            name_document_view(md->canvas.hwnd(), document_name(), false);
            md->canvas.pasteMarkdown = [this] { SendMessageW(hwnd_, WM_PASTE, 0, 0); };
            style_markdown();
            md->canvas.set_smooth_scroll(smoothScroll_);
            md->canvas.set_spacing(linePercent_, tabWidth_, lineSeparators_);
            md->canvas.set_wrap(wrap_);
        }
        const auto line = active().followPaste ? size_t(sci(editor_, SCI_LINEFROMPOSITION,
            sci(editor_, SCI_GETCURRENTPOS)) + 1) : md->canvas.first_line();
        active().followPaste = false;
        md->canvas.set_find(nullptr);
        md->matches.reset();
        md->canvas.display(nullptr, false);
        md->document = std::make_shared<const tv::Document>(std::move(*result_.markdown));
        ui::place(md->canvas.hwnd(), {0, contentTop_, historyLeft_, status_.top});
        md->canvas.display(md->document.get(), true, line);
    } else {
        active().markdown.reset();
        if (!preview_) {
            preview_ = active().preview = create_view(false);
            if (!preview_) throw de::Error(L"보기 창을 만들 수 없습니다.");
            name_document_view(preview_, document_name(), false);
            tv::style_source(preview_, core_, nullptr, {}, static_cast<COLORREF>(sci(editor_, SCI_STYLEGETFORE, STYLE_DEFAULT)), documentBack_);
            sci(preview_, SCI_SETMARGINLEFT, 0, core_.px(ui::space::sm));
            (void)ui::style_scrollbars(core_, preview_);
            sci(preview_, SCI_SETZOOM, zoom_);
            apply_line_separators();
        }
        ui::place(preview_, {0, contentTop_, historyLeft_, status_.top});
        if (useSource) {
            active().sourcePosition.emplace();
            sci(preview_, SCI_SETSCROLLWIDTH, 1);
        } else {
            // Transformed formats own a separate buffer. Never write through a shared view.
            set_text(preview_, result_.rendered);
            sci(preview_, SCI_SETREADONLY, TRUE);
        }
    }
    active().previewValid = true;
    show_preview(true);
}

void Window::end_action() {
    KillTimer(hwnd_, busyTimer);
    action_.reset();
    sci(editor_, SCI_SETREADONLY, active().shares_source());
    active().statusNote.clear();
}

void Window::finish() {
    worker_.join();
    const auto action = *action_;
    end_action();
    std::optional<Command> requestedMode;
    if (action == Action::exit) {
        collect_backups();
        const auto failed = std::find_if(documents_.begin(), documents_.end(),
            [](const auto& tab) { return tab.dirty() && !tab.backup_discarded() && tab.revision != tab.savedRevision; });
        if (result_.error.empty() && failed == documents_.end()) {
            if (result_.sessionWritten) DestroyWindow(hwnd_);
            else save_session_and_close();
        } else {
            update_title();
            status();
            arm_backup_timer();
            report(failed == documents_.end() ? result_.error :
                   L"복구본을 저장할 수 없습니다. 편집 내용을 유지하기 위해 창을 열어 둡니다.\r\n" +
                       document_name(*failed));
        }
        return;
    }
    if (action == Action::restore) {
        if (!result_.error.empty() || (restoredCount_ && !add_tab(false))) {
            restoreFailed_ = true;
        } else {
            const auto& entry = result_.sessionTab;
            if (de::is_read_only_format(result_.document.path)) open_reader(result_.document.path, 0);
            else reset(std::move(result_.document), result_.syntax, std::move(result_.backup),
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
                tab.backupFailed = false;
            }
            std::erase_if(history_, [&](const auto& entry) { return entry.copy == path; });
            for (auto& recent : result_.history) merge_history(std::move(recent));
            populate_history();
        }
        arm_backup_timer();
    } else if (!result_.error.empty()) {
        report(result_.error);
    } else if (action == Action::textWork) {
        auto apply = std::move(result_.applyText);
        if (apply) apply();
    } else if (action == Action::open) {
        if (result_.existingTab >= 0) {
            activate_tab(result_.existingTab);
            requestedMode = result_.previewReady ? previewView : editView;
        } else {
            prepare_tab();
            reset(std::move(result_.document), result_.syntax, std::move(result_.backup));
            if (result_.previewReady) display_preview(result_.useSource);
            if (result_.line) {
                const auto row = result_.line - 1;
                sci(editor_, SCI_GOTOLINE, row);
                if (active().previewing && active().markdown)
                    active().markdown->canvas.display(active().markdown->document.get(), true, result_.line);
                else if (active().previewing) sci(preview_, SCI_GOTOLINE, row);
            }
        }
    } else if (action == Action::save) {
        if (result_.saveAs) active().previewValid = false;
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
        if (result_.closeOnSave) close_tab(selectedTab_);
        else layout();
    } else if (action == Action::history) {
        if (history_.empty()) history_ = std::move(result_.history);
        else for (auto& info : result_.history) merge_history(std::move(info));
        historyLoaded_ = true;
        populate_history();
    } else if (action == Action::recover) {
        prepare_tab(result_.existingTab);
        reset(std::move(result_.document), result_.syntax, std::move(result_.backup), std::move(result_.recoveredName));
    } else if (action == Action::preview) {
        display_preview();
    }
    result_ = {};
    if (action != Action::preview) update_title();
    status();
    if (requestedMode && !closeAfterWork_) command(*requestedMode);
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
    case tv::readerToggleWrap:
        if (selectedTab_ >= 0 && active().reader && active().reader->hwnd() == reinterpret_cast<HWND>(wp))
            command(toggleWrap);
        return 0;
    case tv::readerToolbarChanged:
        if (readerLayout_ && selectedTab_ >= 0 && active().reader &&
            active().reader->hwnd() == reinterpret_cast<HWND>(wp)) layout_reader_tabs();
        return 0;
    case WM_COPYDATA: {
        const auto data = reinterpret_cast<const COPYDATASTRUCT*>(lp);
        if (!data || data->dwData != launchData || !data->lpData || closeAfterWork_ || action_ == Action::exit ||
            data->cbData < sizeof(LaunchHeader) || data->cbData > sizeof(LaunchHeader) + 32768 * sizeof(wchar_t) ||
            data->cbData % sizeof(wchar_t)) return FALSE;
        LaunchHeader header{};
        std::memcpy(&header, data->lpData, sizeof(header));
        if (header.preview > 1) return FALSE;
        std::wstring path((data->cbData - sizeof(header)) / sizeof(wchar_t), L'\0');
        if (!path.empty()) {
            std::memcpy(path.data(), static_cast<const unsigned char*>(data->lpData) + sizeof(header),
                        path.size() * sizeof(wchar_t));
            if (path.find(L'\0') != path.npos || !fs::path(path).is_absolute()) return FALSE;
            pendingOpen_.push_back({std::move(path), header.preview != 0, static_cast<size_t>(header.line), header.encoding});
        }
        // Defer UI work until the launching process has received the acknowledgement.
        return PostMessageW(hwnd_, processLaunch, 0, 0);
    }
    case processLaunch:
        if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
        SetForegroundWindow(GetLastActivePopup(hwnd_));
        if (IsWindowEnabled(hwnd_)) open_next();
        return 0;
    case WM_PASTE:
        if (selectedTab_ >= 0 && active().previewing && active().markdown)
            clipboard(active().display(), SCN_FW3_PASTE);
        return 0;
    case WM_ENABLE:
        // The custom color picker disables its owner after closing the palette.
        if (!wp && captionTrigger_) hide_menu_caption();
        if (wp && !pendingOpen_.empty()) PostMessageW(hwnd_, processLaunch, 0, 0);
        break;
    case WM_CREATE:
        return init() ? 0 : -1;
    case WM_SIZE:
        if (editor_ && wp != SIZE_MINIMIZED) layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* sizes = reinterpret_cast<MINMAXINFO*>(lp);
        sizes->ptMinTrackSize = {core_.px(340), core_.px(384)};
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
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE) {
            resumeSearchFocus_ = nullptr;
            if (findOpen_) {
                const auto focus = GetFocus();
                const auto items = search_controls();
                if (focus && std::find(items.begin(), items.end(), focus) != items.end())
                    resumeSearchFocus_ = focus;
            }
        }
        break;
    case WM_SETFOCUS: {
        const auto resume = resumeSearchFocus_;
        resumeSearchFocus_ = nullptr;
        if (findOpen_ && resume && IsWindowVisible(resume) && IsWindowEnabled(resume))
            SetFocus(resume);
        else if (editor_) focus_document();
        return 0;
    }
    case WM_CTLCOLORSTATIC:
        if (reinterpret_cast<HWND>(lp) == statusLabel_) {
            const auto dc = reinterpret_cast<HDC>(wp);
            const auto brush = ui::status_bar_colors(core_, dc);
            SetTextColor(dc, core_.colors().muted);
            return reinterpret_cast<LRESULT>(brush);
        }
        break;
    case WM_CTLCOLOREDIT:
        if (reinterpret_cast<HWND>(lp) == findField_ || reinterpret_cast<HWND>(lp) == replacement_)
            return reinterpret_cast<LRESULT>(ui::edit_colors(core_, reinterpret_cast<HDC>(wp)));
        break;
    case WM_COMMAND: {
        if (LOWORD(wp) == replacementField) {
            if (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS) {
                const auto field = toolbar_.item(6, 0);
                InvalidateRect(hwnd_, &field, FALSE);
            }
            return 0;
        }
        if (LOWORD(wp) == findField) {
            if (HIWORD(wp) == EN_CHANGE) {
                clear_match();
                searchNote_.clear();
                noMatch_ = false;
                status();
            }
            if (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS) {
                const auto field = toolbar_.item(5, 1);
                InvalidateRect(hwnd_, &field, FALSE);
            }
            return 0;
        }
        const auto id = static_cast<Command>(LOWORD(wp));
        if (HIWORD(wp) == 1 && (id == markLine || (id >= duplicate && id <= moveDown)) &&
            GetFocus() != editor_) return 0;
        if (!inline_command(id) || HIWORD(wp) != 1 || GetFocus() == editor_) command(id);
        return 0;
    }
    case WM_NOTIFY: {
        const auto& notice = *reinterpret_cast<NMHDR*>(lp);
        if (notice.code == SCN_STYLENEEDED) {
            // Unlexed documents already use the default style. Acknowledge the
            // requested range, otherwise idle styling keeps requesting it forever.
            const auto end = reinterpret_cast<const SCNotification*>(lp)->position;
            sci(notice.hwndFrom, SCI_STARTSTYLING, end);
            return 0;
        }
        if (notice.code == SCN_FW3_COPY || notice.code == SCN_FW3_PASTE || notice.code == SCN_FW3_CANPASTE)
            return clipboard(notice.hwndFrom, notice.code);
        if (notice.hwndFrom == tabs_.window()) {
            if (notice.code == TCN_SELCHANGING) return action_ ? TRUE : FALSE;
            if (notice.code == TCN_SELCHANGE) activate_tab(tabs_.selected());
            if (notice.code == ui::tab_close_requested)
                close_tab(reinterpret_cast<const ui::TabCloseNotification*>(lp)->index);
            return 0;
        }
        if (notice.hwndFrom == historyList_) return history_notification(notice);
        if (notice.code == SCN_UPDATEUI && matchView_ && notice.hwndFrom == matchView_ &&
            (reinterpret_cast<const SCNotification*>(lp)->updated & SC_UPDATE_SELECTION) &&
            (sci(matchView_, SCI_GETSELECTIONS) != 1 || sci(matchView_, SCI_GETSELECTIONSTART) != matchStart_ ||
             sci(matchView_, SCI_GETSELECTIONEND) != matchEnd_)) {
            clear_match();
            searchNote_.clear();
            status();
        }
        if (notice.code == SCN_ZOOM && !applyingZoom_ &&
            (notice.hwndFrom == editor_ || notice.hwndFrom == preview_))
            set_zoom(static_cast<int>(sci(notice.hwndFrom, SCI_GETZOOM)));
        if (notice.hwndFrom == editor_ && !changingText_) {
            if (notice.code == SCN_MODIFIED &&
                (reinterpret_cast<const SCNotification*>(lp)->modificationType & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT)))
                note_edit();
            if (notice.code == SCN_SAVEPOINTREACHED || notice.code == SCN_SAVEPOINTLEFT) update_title();
            if (notice.code == SCN_UPDATEUI) {
                const auto updated = reinterpret_cast<const SCNotification*>(lp)->updated;
                if (updated & SC_UPDATE_CONTENT) update_margin();
                if (updated & (SC_UPDATE_CONTENT | SC_UPDATE_SELECTION)) {
                    update_format_buttons();
                    status();
                }
            }
        }
        break;
    }
    case WM_DROPFILES: {
        const auto drop = reinterpret_cast<HDROP>(wp);
        std::unique_ptr<std::remove_pointer_t<HDROP>, decltype(&DragFinish)> release(drop, DragFinish);
        if (closeAfterWork_ || action_ == Action::exit) return 0;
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
    case markdownFindReady:
        finish_markdown_find();
        return 0;
    case WM_TIMER:
        if (wp == markdownFindTimer) { finish_markdown_find(); return 0; }
        if (wp == busyTimer) {
            KillTimer(hwnd_, busyTimer);
            if (action_) {
                if (action_ != Action::preview) update_title();
                status();
            }
        }
        if (wp == tv::ZoomSave::timer) zoomSave_.flush(hwnd_);
        if (wp == backupTimer && action_ != Action::removeRecovery && action_ != Action::exit)
            autosave_due();
        return 0;
    case copyAutoBlock:
        continue_autosave();
        return 0;
    case copyCloseBlock:
        if (closeCopy_ && action_ == Action::exit) continue_close();
        return 0;
    case backupCompleted:
        collect_backups();
        return 0;
    case completed:
        if (action_ && worker_.joinable()) finish();
        return 0;
    case WM_CLOSE:
        pendingOpen_.clear();
        if (!action_) close_window();
        else if (action_ != Action::exit) closeAfterWork_ = true;
        return 0;
    case WM_DESTROY:
        cancel_markdown_find();
        zoomSave_.flush(hwnd_);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd_, message, wp, lp);
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    try {
        int count{};
        const auto argv = CommandLineToArgvW(GetCommandLineW(), &count);
        if (!argv) return 1;
        const std::unique_ptr<wchar_t*, decltype(&LocalFree)> args(argv, LocalFree);
        const bool mail = count > 1 && std::wstring_view(argv[1]) == L"--mail";
        OpenRequest request;
        int i = 1;
        if (i < count && std::wstring_view(argv[i]) == L"--edit") {
            request.preview = false;
            ++i;
        } else if (i < count && std::wstring_view(argv[i]) == L"--view") ++i;
        while (i + 1 < count) {
            const std::wstring_view option(argv[i]);
            if (option == L"--encoding") request.encoding = wcstoul(argv[i + 1], nullptr, 10);
            else if (option == L"--line" || option == L"--page") request.line = tv::parse_line_number(argv[i + 1]);
            else break;
            i += 2;
        }
        if (i < count && std::wstring_view(argv[i]) == L"--") ++i;
        if (i < count) request.path = argv[i];
        std::optional<StartupLock> startup;
        if (!mail) {
            startup.emplace();
            if (const auto previous = FindWindowW(className, nullptr)) {
                startup->release();
                forward_launch(previous, request);
                return 0;
            }
        }
        const auto hr = OleInitialize(nullptr);
        if (FAILED(hr)) throw de::Error(L"Windows 문서 편집 기능을 초기화할 수 없습니다.");
        struct Ole { ~Ole() { OleUninitialize(); } } ole;
        const INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES | ICC_TREEVIEW_CLASSES};
        InitCommonControlsEx(&controls);
        if (mail)
            return de::run_mail_document(instance, std::span(argv+2, static_cast<size_t>(count-2)), show);
        return Window(instance).run(show, std::move(request), *startup);
    } catch (const de::Error& error) {
        MessageBoxW(nullptr, error.message.c_str(), de::appName, MB_OK | MB_ICONERROR);
    } catch (const std::exception&) {
        MessageBoxW(nullptr, L"편집기를 시작할 수 없습니다.", de::appName, MB_OK | MB_ICONERROR);
    }
    return 1;
}
