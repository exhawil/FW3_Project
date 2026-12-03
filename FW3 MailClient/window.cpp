#include "mail.hpp"
#include "mail_preview.hpp"
#include "mail_images.hpp"
#include "file_history.hpp"
#include "message_list.hpp"
#include "gmail.hpp"
#include "Fw3AppLaunch.hpp"
#include "Fw3DocumentUi.hpp"
#include "Fw3MailDate.hpp"
#include "Fw3MailDocument.hpp"
#include "Fw3MailAttachment.hpp"
#include "Fw3AddressBook.hpp"
#include "Fw3Save.hpp"
#include "mailbox_dialog.h"
#include <objbase.h>
#include <ole2.h>
#include <commdlg.h>
#include <imm.h>
#include <richedit.h>
#include <richole.h>
#include <tom.h>
#include <wrl/client.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <algorithm>
#include <atomic>
#include <array>
#include <charconv>
#include <cwctype>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>

#pragma comment(lib,"imm32.lib")
#pragma comment(lib,"oleaut32.lib")

namespace mail { std::optional<ServerAccount> choose_server_account(HWND, fw3::ui::Theme, bool naver); }

namespace {
namespace ui = fw3::ui;
using namespace mail;
using ui::ToolIcon;
using ui::ToolLabel;
constexpr wchar_t appName[] = L"FW3 MailClient";
constexpr wchar_t readerName[] = L"FW3 MailClient — 메일 읽기";
constexpr wchar_t mainClass[] = L"FW3MailClientWindow";
constexpr wchar_t readerClass[] = L"FW3MailClientReader";
constexpr UINT jobDone = WM_APP + 153;
constexpr UINT quoteToggle = WM_APP + 155;
constexpr UINT imagesDone = WM_APP + 156;
constexpr UINT contactsDone = WM_APP + 157;
constexpr UINT contactsStarted = WM_APP + 158;
constexpr UINT attachmentsReady = WM_APP + 159;
constexpr UINT startPreviewAssets = WM_APP + 160;
constexpr ULONG_PTR draftHandoff = 0x46573344;
constexpr UINT_PTR searchTimer = 23;
constexpr UINT_PTR statusTimer = 24, previewTimer = 25;
constexpr UINT_PTR contactsTimer = 27;
constexpr int pageSize = 128;
constexpr GUID openGuid{0xe835c9e6,0xa4e2,0x42f5,{0xb7,0x54,0x65,0x75,0x91,0xc1,0xbd,0x8f}};
constexpr GUID googleGuid{0xdf7cb5fa,0x163b,0x4dc3,{0x99,0xf1,0x1a,0xac,0x18,0x15,0x13,0x72}};
constexpr GUID mailboxGuid{0x267d5625,0x500a,0x4b76,{0xa4,0x3b,0xdd,0x67,0x84,0x99,0x2e,0xb1}};

enum Command : int {
    importMail = 1001, exportMail, refresh, settings, composeMail, replyMail, replyAll, forwardMail,
    messageMenu, searchField, foldersView, listView, openMessage, sendDraft, openReadWindow, attachmentList, openAttachment, saveAttachment,
    previewReply, previewForward, previewBody, manageStore, scanData, addressBook, showAll, showUnread, sortMessages,
    sortDirection, sortDate, sortSender, sortRecipient,
    copyBodyImage, saveBodyImage,
    themeLight, themeDark, signIn, configureGoogle, naverAccount, serverAccount, defaultSender, syncAccount, syncAll,
    readMail, archiveMail, trashMail, moveMail, cancelJob, editDraft, toggleRecipients, addLocalFolder, renameLocalFolder, fileHistory,
    accountChoice = 4000, folderChoice = 10000
};
struct Tool {
    int command;
    const wchar_t* name;
    ToolIcon icon;
    ToolLabel label;
};
constexpr Tool tools[] = {
    {refresh,L"메일 동기화",ToolIcon::refresh,ToolLabel::iconMenu},
    {settings,L"설정",ToolIcon::settings,ToolLabel::iconOnly},
    {composeMail,L"새 메일",ToolIcon::newFile,ToolLabel::besideIcon},
    {replyMail,L"회신",ToolIcon::mailReply,ToolLabel::besideIcon},
    {replyAll,L"전체 회신",ToolIcon::mailReplyAll,ToolLabel::besideIcon},
    {forwardMail,L"전달",ToolIcon::mailForward,ToolLabel::besideIcon},
    {sendDraft,L"초안 보내기",ToolIcon::mailSend,ToolLabel::besideIcon},
    {addressBook,L"주소록",ToolIcon::addressBook,ToolLabel::besideIcon},
    {fileHistory,L"파일 이력",ToolIcon::history,ToolLabel::besideIcon},
    {messageMenu,L"메일 작업",ToolIcon::edit,ToolLabel::iconMenu},
};
constexpr auto iconButton = ui::metrics::toolbarButton;
constexpr auto fieldGroup = 3u;
constexpr int minLeft = 128, minMiddle = 184, minRight = 224, minSearch = 116, maxSearch = 640;

enum class FolderKind { folder, inbox, draft, sent, archive, trash, account, database };
constexpr std::array folderGlyphs{ToolIcon::folder, ToolIcon::mailInbox, ToolIcon::mailDraft, ToolIcon::mailSend,
    ToolIcon::archive, ToolIcon::remove, ToolIcon::mailAccount, ToolIcon::database};
enum class ResizeTarget { none, navigation, reading, search };

FolderKind folder_kind(std::string_view path) {
    if (path == "PST") return FolderKind::database;
    const auto slash = path.rfind('/');
    if (slash == path.npos && path.find('@') != path.npos) return FolderKind::account;
    auto name = std::string(path.substr(slash == path.npos ? 0 : slash + 1));
    for (auto& c : name) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    if (name == "inbox" || name == "받은 편지함" || name == "받은메일함") return FolderKind::inbox;
    if (name == "drafts" || name == "draft" || name == "초안" || name == "임시보관함") return FolderKind::draft;
    if (is_sent_folder(path)) return FolderKind::sent;
    if (name == "archive" || name == "all mail" || name == "보관함" || name == "전체보관함") return FolderKind::archive;
    if (name == "trash" || name == "deleted items" || name == "휴지통") return FolderKind::trash;
    return FolderKind::folder;
}

bool recipient_column(std::string_view folder) {
    const auto kind = folder_kind(folder);
    return kind == FolderKind::draft || kind == FolderKind::sent;
}

std::wstring window_text(HWND control) {
    std::wstring result(static_cast<size_t>(GetWindowTextLengthW(control)) + 1, L'\0');
    result.resize(GetWindowTextW(control, result.data(), static_cast<int>(result.size())));
    return result;
}
std::wstring folder_label(std::string_view name) {
    if (name == localRoot) return L"기본 메일함";
    if (name == inbox) return L"받은 편지함";
    if (name == drafts) return L"초안";
    if (name == sent) return L"보낸 편지함";
    if (name == archive) return L"보관함";
    if (name == trash) return L"휴지통";
    return wide(name);
}

bool own_folder(std::string_view path) { return path.starts_with("Local/"); }
bool default_folder(std::string_view path) {
    return path == inbox || path == drafts || path == sent || path == archive || path == trash;
}

constexpr std::string_view pstRoot = "PST";
constexpr size_t pstLabelLimit = 120;

bool pst_name_is(std::string_view name, std::string_view candidate) {
    return name.size() == candidate.size() && _strnicmp(name.data(), candidate.data(), name.size()) == 0;
}

bool pst_system_folder(std::string_view name) {
    constexpr std::string_view system[]{
        "IPM_COMMON_VIEWS", "ItemProcSearch", "SPAM Search Folder 2",
        "루트 찾기", "Finder", "Search Root", "Categories Rename Search Folder"
    };
    return std::ranges::any_of(system,[&](auto item) { return pst_name_is(name,item); });
}

bool pst_data_wrapper(std::string_view name) {
    return pst_name_is(name,"최상위 Outlook 데이터 파일") || pst_name_is(name,"Top of Outlook Data File") ||
           pst_name_is(name,"Top of Personal Folders");
}

bool visible_folder(std::string_view path) {
    if (!path.starts_with("PST/")) return true;
    const auto archiveEnd = path.find('/',4);
    if (archiveEnd == path.npos) return true;
    auto tail = path.substr(archiveEnd + 1);
    if (pst_data_wrapper(tail)) return false;
    while (!tail.empty()) {
        const auto end = tail.find('/');
        if (pst_system_folder(tail.substr(0,end))) return false;
        if (end == tail.npos) break;
        tail.remove_prefix(end + 1);
    }
    return true;
}
void error_box(HWND owner, const std::exception& error) {
    MessageBoxW(owner, wide(error.what()).c_str(), appName, MB_OK | MB_ICONERROR);
}
struct Menu {
    HMENU handle = CreatePopupMenu();
    ~Menu() { if (handle) DestroyMenu(handle); }
    void add(UINT id, const std::wstring& label, UINT flags = 0) const {
        AppendMenuW(handle, MF_STRING | flags, id, label.c_str());
    }
    void separator() const { AppendMenuW(handle, MF_SEPARATOR, 0, nullptr); }
    UINT show(HWND owner, HWND trigger, const ui::Context& core, std::initializer_list<ui::MenuIcon> icons = {}) const {
        RECT r{};
        GetWindowRect(trigger, &r);
        return ui::track_popup_menu(core, handle, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON,
                                    r.left, r.bottom, owner, icons, trigger);
    }
};
fs::path pick_file(HWND owner, const GUID& client, const wchar_t* title, const wchar_t* filter, const wchar_t* pattern) {
    fs::path path;
    const auto result = ui::choose_open_file(owner, client, path, title, filter, pattern);
    if (FAILED(result)) throw std::runtime_error("Could not open the file picker");
    return path;
}
struct JobResult {
    std::wstring status;
    std::string folder;
    Id id{};
};
struct ViewRow {
    Row row;
    MessageListRow display;
};
using FolderKey = std::pair<fs::path,std::string>;
struct MailboxFolders {
    fs::path path;
    std::vector<std::string> names;
    bool operator==(const MailboxFolders&) const = default;
};

std::wstring pst_label_setting(const fs::path& path) {
    return L"PstLabel-" + wide(sha256(utf8(path.lexically_normal().native())));
}

std::wstring read_pst_label(const fs::path& path) {
    wchar_t saved[pstLabelLimit + 1]{};
    return ui::read_setting_text(appName,pst_label_setting(path).c_str(),saved,sizeof(saved)) && *saved ? saved : L"PST";
}

struct App {
    HWND window{}, folders{}, list{}, subject{}, metadata{}, previewDate{}, expandMetadata{}, openSelected{}, readingReply{},
        readingReplyAll{}, readingForward{}, attachmentFiles{}, body{}, status{}, search{};
    HWND allFilter{}, unreadFilter{}, dateOrder{}, direction{}, cacheStatus{}, clockStatus{};
    ui::Context core, paper;
    MessageList messageList;
    PreviewDocument preview;
    std::string previewSource;
    Id previewDocumentId{};
    std::string previewParty, previewDateValue;
    bool previewOutgoing{};
    PreviewImages previewImages, receivedImages;
    struct AttachmentBatch { size_t sequence; std::vector<MailAttachment> files; };
    std::mutex previewAttachmentsMutex;
    std::optional<AttachmentBatch> receivedAttachments;
    std::vector<size_t> renderedImages;
    std::jthread imageWorker;
    size_t previewSequence{}, receivedSequence{};
    bool imagePending{}, imageStartQueued{};
    int selectedImage{-1};
    int previewWidth{};
    int previewFontDpi{};
    bool previewQueued{}, compactListControls{};
    ui::ToolbarLayout toolbar;
    ui::HorizontalDrag horizontalDrag;
    HIMAGELIST folderIcons{};
    HMODULE richEdit{};
    ui::Theme theme = ui::read_theme(appName);
    fs::path database;
    fs::path primaryDatabase, jobDatabase;
    std::unique_ptr<Store> store;
    std::optional<Row> reader;
    std::vector<MailboxFolders> mailboxFolders;
    std::vector<FolderKey> treeFolders;
    std::map<FolderKey,HTREEITEM> folderItems;
    std::map<int,std::vector<ViewRow>> pages;
    Id version{}, previewId{};
    std::string folder{inbox};
    std::string listFolder, listQuery;
    std::wstring pstLabel{L"PST"};
    int messageCount{};
    int toolbarHeight{};
    bool loading{}, signingIn{}, recipientsExpanded{}, metadataScrollbar{}, compactActions{}, unreadOnly{}, ascending{};
    bool listUnread{}, listAscending{};
    SummaryOrder order{SummaryOrder::date}, listOrder{SummaryOrder::date};
    int dateLineHeight{}, dateTextWidth{}, bodyWheelRemainder{}, metadataLines{}, metadataMeasureWidth{-1};
    bool metadataOverflow{};
    unsigned ignoredReadButtons{};
    int preferredLeft = 190, preferredRight = 450, preferredSearch = 166;
    int displayedLeft{}, displayedRight{}, displayedSearch{};
    int resizeStart{}, resizeOriginal{};
    RECT navigationDivider{}, readingDivider{}, navigationHeader{}, listHeader{}, readingHeader{}, readingArea{}, subjectRule{},
        attachmentLabel{}, statusArea{};
    RECT partyBand{}, dateBand{}, attachmentBand{}, bodyRule{};
    int attachmentTileWidth{};
    ResizeTarget resizing = ResizeTarget::none;
    HWND buttons[std::size(tools)]{};
    JobResult result;
    std::jthread worker;
    std::jthread contactsWorker;
    std::atomic<Id> contactsProcessed{};
    bool contactsRequested{}, contactsRetry{}, namedMailbox{}, contactsCaching{}, searchCaching{};

    explicit App(fs::path file, Id readId = 0, std::string readerFolder = {}, bool named = false) : database(std::move(file)),
        primaryDatabase(database), store(std::make_unique<Store>(database,readId != 0)), namedMailbox(named) {
        if (readId) {
            reader = store->row(readId);
            folder = readerFolder.empty() ? reader->folder : std::move(readerFolder);
        } else pstLabel = read_pst_label(database);
    }
    ~App() {
        if (contactsWorker.joinable()) { contactsWorker.request_stop(); contactsWorker.join(); }
        if (worker.joinable()) { worker.request_stop(); worker.join(); }
        if (imageWorker.joinable()) { imageWorker.request_stop(); imageWorker.join(); }
        if (folderIcons) ImageList_Destroy(folderIcons);
        if (richEdit) FreeLibrary(richEdit);
    }
    HWND button(int command) const {
        for (size_t i = 0; i < std::size(tools); ++i) {
            if (tools[i].command == command) return buttons[i];
        }
        return nullptr;
    }
    const ViewRow* view_row(int index);
    const Row* selected() {
        if (reader) return &*reader;
        const auto* item = view_row(messageList.selected());
        return item ? &item->row : nullptr;
    }
    SummaryFilter summary_filter() const { return {listFolder,listQuery,listUnread,listAscending,listOrder}; }
};

std::wstring display_folder(const App& a, std::string_view path) {
    if (path == pstRoot) return a.pstLabel;
    if (own_folder(path)) return folder_label(localRoot) + L"/" + wide(path.substr(localRoot.size() + 1));
    if (!path.starts_with("PST/")) return folder_label(path);
    std::wstring label = a.pstLabel;
    size_t depth = 1;
    for (size_t start = 4; start < path.size(); ++depth) {
        const auto slash = path.find('/',start);
        const auto part = path.substr(start,slash == path.npos ? path.npos : slash - start);
        if (depth != 2 || !pst_data_wrapper(part)) {
            label += L'/';
            label += wide(part);
        }
        if (slash == path.npos) break;
        start = slash + 1;
    }
    return label;
}

std::wstring display_date(std::string_view date) {
    auto value = fw3::maildate::korean(date);
    return value.empty() ? wide(date) : value;
}

SYSTEMTIME compact_timestamp(std::string_view key) {
    if (key.size() != 8 && key.size() != 14) return {};
    const auto part = [&](size_t start,size_t len) {
        unsigned value{};
        const auto last = key.data() + start + len;
        const auto result = std::from_chars(key.data() + start,last,value);
        return static_cast<WORD>(result.ec == std::errc{} && result.ptr == last ? value : 0);
    };
    SYSTEMTIME time{part(0,4),part(4,2),0,part(6,2)};
    if (key.size() == 14) {
        time.wHour = part(8,2);
        time.wMinute = part(10,2);
        time.wSecond = part(12,2);
    }
    return time;
}

std::wstring summary_time(std::string_view date) {
    const auto time = fw3::maildate::at_offset({compact_timestamp(date)},9 * 60);
    if (!time.wYear) return {};
    wchar_t label[24]{};
    swprintf_s(label,L"%ls %u:%02u",time.wHour >= 12 ? L"오후" : L"오전",(time.wHour + 11) % 12 + 1,time.wMinute);
    return label;
}

std::uint64_t calendar_ticks(SYSTEMTIME time) {
    time.wHour = time.wMinute = time.wSecond = time.wMilliseconds = 0;
    FILETIME stamp{};
    if (!SystemTimeToFileTime(&time,&stamp)) return 0;
    return (std::uint64_t(stamp.dwHighDateTime) << 32) | stamp.dwLowDateTime;
}

std::wstring group_label(std::string_view key, std::uint64_t today) {
    const auto date = compact_timestamp(key);
    const auto ticks = calendar_ticks(date);
    if (!date.wYear || !ticks) return L"날짜 없음";
    constexpr auto oneDay = 864000000000ULL;
    if (ticks == today) return L"오늘";
    if (ticks + oneDay == today) return L"어제";
    if (ticks < today && today - ticks < 7 * oneDay) {
        constexpr const wchar_t* weekdays[]{L"일요일",L"월요일",L"화요일",L"수요일",L"목요일",L"금요일",L"토요일"};
        return weekdays[(ticks / oneDay + 1) % 7];
    }
    wchar_t label[40]{};
    swprintf_s(label,L"%u년 %u월 %u일",date.wYear,date.wMonth,date.wDay);
    return label;
}

std::wstring one_line(std::string_view value) {
    auto text = wide(value);
    std::wstring line;
    line.reserve(text.size());
    bool space = false;
    for (const auto ch : text) {
        if (!ch || std::iswspace(ch) || ch == L'\u00a0') space = !line.empty();
        else {
            if (space) line += L' ';
            line += ch;
            space = false;
        }
    }
    return line;
}

const ViewRow* App::view_row(int index) {
    if (index < 0 || index >= messageCount) return nullptr;
    const int start = index - index % pageSize;
    auto page = pages.find(start);
    if (page == pages.end()) {
        auto rows = store->summaries(summary_filter(),pageSize,start);
        std::vector<ViewRow> values;
        values.reserve(rows.size());
        for (auto& summary : rows) {
            auto& row = summary.row;
            const bool sentFolder = listOrder == SummaryOrder::recipients ||
                (listOrder == SummaryOrder::date && recipient_column(listFolder));
            auto party = one_line(sentFolder ? row.recipients : row.sender);
            if (!sentFolder) {
                if (const auto address = party.rfind(L" <"); address != party.npos && party.ends_with(L">"))
                    party.resize(address);
            }
            if (party.empty()) party = sentFolder ? L"(받는 사람 없음)" : L"(보낸 사람 없음)";
            auto title = one_line(row.subject);
            if (title.empty()) title = L"(제목 없음)";
            MessageListRow item{std::move(party),std::move(title),summary_time(summary.sortedDate),row.unread};
            values.push_back({std::move(row),std::move(item)});
        }
        constexpr size_t cachedPages = 4;
        if (pages.size() >= cachedPages) {
            const auto first = pages.begin();
            const auto last = std::prev(pages.end());
            pages.erase(std::abs(start - first->first) >= std::abs(start - last->first) ? first : last);
        }
        page = pages.emplace(start,std::move(values)).first;
    }
    const auto relative = static_cast<size_t>(index - start);
    return relative < page->second.size() ? &page->second[relative] : nullptr;
}
HWND child(HWND owner, const wchar_t* cls, const wchar_t* label, DWORD style, int id = 0) {
    auto hwnd = CreateWindowExW(0, cls, label, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | style, 0, 0, 0, 0,
                                owner, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    if (!hwnd) throw std::runtime_error("Could not create a mail control");
    return hwnd;
}

void expand_recipients(App& a, bool expanded) {
    if (a.recipientsExpanded == expanded) return;
    a.recipientsExpanded = expanded;
    SetWindowTextW(a.expandMetadata,expanded ? L"접기" : L"펼치기");
    ui::update_tooltip(a.expandMetadata,expanded ? L"주소 목록 접기" : L"주소 목록 펼치기");
    (void)ui::style_tool_button(a.expandMetadata,a.paper,expanded ? ToolIcon::up : ToolIcon::down,ToolLabel::iconOnly);
}

void measure_preview_date(App& a) {
    const auto value = window_text(a.previewDate);
    a.dateTextWidth = 0;
    if (value.empty()) return;
    if (const auto dc = GetDC(a.previewDate)) {
        const auto font = SelectObject(dc,a.paper.font());
        SIZE extent{};
        if (GetTextExtentPoint32W(dc,value.c_str(),static_cast<int>(value.size()),&extent)) a.dateTextWidth = extent.cx;
        SelectObject(dc,font);
        ReleaseDC(a.previewDate,dc);
    }
}

int preview_width(App& a) {
    RECT text{};
    SendMessageW(a.body,EM_GETRECT,0,reinterpret_cast<LPARAM>(&text));
    return std::max(1L,text.right - text.left - 1);
}

void queue_preview(App& a) {
    if (a.previewId && (a.preview.needs_width() || !a.previewImages.items.empty()) && !a.previewQueued &&
        (preview_width(a) != a.previewWidth || a.previewFontDpi != static_cast<int>(a.paper.dpi()))) {
        a.previewQueued = SetTimer(a.window,previewTimer,36,nullptr) != 0;
    }
}

void style_reading_actions(App& a) {
    const auto label = a.compactActions ? ToolLabel::iconOnly : ToolLabel::besideIcon;
    (void)ui::style_tool_button(a.openSelected,a.core,ToolIcon::preview,label);
    (void)ui::style_tool_button(a.readingReply,a.core,ToolIcon::mailReply,label);
    (void)ui::style_tool_button(a.readingReplyAll,a.core,ToolIcon::mailReplyAll,label);
    (void)ui::style_tool_button(a.readingForward,a.core,ToolIcon::mailForward,label);
}

void layout_reading(App& a, std::span<const ui::WindowPlacement> panes = {},bool liveResize = false) {
    const auto& c = a.core;
    const int gap = c.px(ui::space::xs);
    const int margin = c.px(ui::space::sm);
    const int left = a.readingArea.left + margin;
    const int right = std::max<int>(left + 1,a.readingArea.right - margin);
    const int actionHeight = c.px(ui::metrics::compactToolbarControl);
    const int actionsTop = a.readingHeader.top + (a.readingHeader.bottom - a.readingHeader.top - actionHeight) / 2;
    const int actionsBottom = actionsTop + actionHeight;
    const int actionsLeft = a.readingHeader.left + c.px(45);
    const int labeledOpenWidth = c.px(100);
    const int labeledActionWidth = c.px(84);
    const int labeledReplyAllWidth = c.px(94);
    const bool compact = right-actionsLeft < labeledOpenWidth+labeledActionWidth*2+labeledReplyAllWidth+gap*3;
    if (compact != a.compactActions) {
        a.compactActions = compact;
        style_reading_actions(a);
    }
    const int actionWidth = compact ? actionHeight : labeledActionWidth;
    const int openEnd = actionsLeft + (compact ? actionHeight : labeledOpenWidth);
    const int replyStart = openEnd + gap;
    const int replyEnd = replyStart + actionWidth;
    const int replyAllStart = replyEnd+gap;
    const int replyAllEnd = replyAllStart+(compact ? actionHeight : labeledReplyAllWidth);
    const int subjectTop = a.readingHeader.bottom + gap;
    const int subjectBottom = subjectTop + c.px(30);
    a.subjectRule = {left,subjectBottom,right,subjectBottom + c.px(1)};
    const int fieldLeft = left + 2 * gap + c.px(ui::metrics::commandIcon);
    const int line = ui::mail_address_line_height(a.paper);
    const bool hasMessage = a.previewId != 0;
    const int fieldRight = std::max(fieldLeft + 1,right - gap);
    const int dateLine = std::max(1,a.dateLineHeight);
    const bool showDate = hasMessage && a.dateTextWidth > 0;
    const int dateHeight = a.dateTextWidth > fieldRight - fieldLeft ? 2 * dateLine : dateLine;
    const int dateTop = a.subjectRule.bottom + margin;
    const RECT date{fieldLeft,dateTop + gap,fieldRight,dateTop + gap + dateHeight};
    a.dateBand = showDate ? RECT{left,dateTop,right,date.bottom + gap} : RECT{};
    const int partyTop = showDate ? a.dateBand.bottom + gap : dateTop;
    const int top = partyTop + gap;
    const int maxLines = std::max<int>(3,(a.readingArea.bottom - top - c.px(112)) / line);
    const auto measureMetadata = [&](int rightEdge) -> int {
        if (!hasMessage) return 0;
        RECT outer{}, format{};
        GetWindowRect(a.metadata,&outer);
        if (outer.right - outer.left != rightEdge - fieldLeft)
            SetWindowPos(a.metadata,nullptr,0,0,rightEdge - fieldLeft,std::max<int>(outer.bottom - outer.top,2 * line),
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW);
        GetClientRect(a.metadata,&format);
        format.right = std::max(1L,format.right);
        format.bottom = std::max<LONG>(format.bottom,2 * line);
        SendMessageW(a.metadata,EM_SETRECTNP,0,reinterpret_cast<LPARAM>(&format));
        return static_cast<int>(SendMessageW(a.metadata,EM_GETLINECOUNT,0,0));
    };
    const int buttonSize = c.px(ui::metrics::compactToolbarControl);
    const auto right_with_button = [&] { return std::max(fieldLeft+1,fieldRight-buttonSize-gap); };
    const int measureWidth = fieldRight - fieldLeft;
    const bool needsScrollbar = a.metadataOverflow && a.recipientsExpanded && a.metadataLines > maxLines;
    const bool measure = hasMessage && (a.metadataMeasureWidth != measureWidth || needsScrollbar != a.metadataScrollbar);
    if (measure) {
        a.metadataMeasureWidth = measureWidth;
        a.metadataLines = measureMetadata(fieldRight);
        a.metadataOverflow = a.metadataLines > 2;
        const int measuredRight = a.metadataOverflow ? right_with_button() : fieldRight;
        if (a.metadataOverflow) a.metadataLines = measureMetadata(measuredRight);
        const bool scrolling = a.metadataOverflow && a.recipientsExpanded && a.metadataLines > maxLines;
        if (scrolling != a.metadataScrollbar) {
            a.metadataScrollbar = scrolling;
            ShowScrollBar(a.metadata,SB_VERT,scrolling);
            a.metadataLines = measureMetadata(measuredRight);
        }
        if (!a.metadataOverflow) expand_recipients(a,false);
    }
    const bool overflow = a.metadataOverflow;
    const auto lines = a.metadataLines;
    const int metadataRight = overflow ? right_with_button() : fieldRight;
    const int displayed = std::clamp(lines,1,a.recipientsExpanded ? maxLines : 2);
    int y = top + displayed * line + c.px(2);
    const RECT metadata{fieldLeft,top,metadataRight,y};
    a.partyBand = {left,partyTop,right,y + gap};
    y = a.partyBand.bottom;
    RECT expand{};
    if (overflow) expand = {fieldRight-buttonSize,y-buttonSize,fieldRight,y};
    y += margin;
    const int show = hasMessage ? 1 : -1;
    const bool attachments = hasMessage && !a.previewImages.attachments.empty();
    RECT attachmentsArea{};
    a.attachmentLabel = a.attachmentBand = a.bodyRule = {};
    if (attachments) {
        const int itemHeight = c.px(ui::compactMailAttachmentTileHeight);
        const int cellsLeft = std::min(left + c.px(91),right - 1);
        const int cellsRight = std::max(cellsLeft+1,right-gap);
        const int available = cellsRight - cellsLeft;
        const int tileWidth = std::min(c.px(ui::mailAttachmentTileWidth),available);
        if (a.attachmentTileWidth != tileWidth) {
            a.attachmentTileWidth = tileWidth;
            SendMessageW(a.attachmentFiles,LB_SETCOLUMNWIDTH,tileWidth,0);
        }
        const bool scrollingFiles = a.previewImages.attachments.size() > static_cast<size_t>(available / tileWidth);
        const int height = itemHeight + (scrollingFiles ? GetSystemMetricsForDpi(SM_CYHSCROLL,c.dpi()) : 0);
        a.attachmentBand = {left,y,right,y + height + 2 * gap};
        a.attachmentLabel = {fieldLeft,y + gap,cellsLeft - gap,y + gap + itemHeight};
        attachmentsArea = {cellsLeft,y + gap,cellsRight,y + gap + height};
        y = a.attachmentBand.bottom + margin;
        a.bodyRule = {left,y,right,y+c.px(1)};
        y = a.bodyRule.bottom + gap;
    }
    const ui::WindowPlacement controls[]{
        {a.openSelected,{actionsLeft,actionsTop,openEnd,actionsBottom}},
        {a.readingReply,{replyStart,actionsTop,replyEnd,actionsBottom}},
        {a.readingReplyAll,{replyAllStart,actionsTop,replyAllEnd,actionsBottom}},
        {a.readingForward,{replyAllEnd+gap,actionsTop,replyAllEnd+gap+actionWidth,actionsBottom}},
        {a.subject,{left,subjectTop,right,subjectBottom}},
        {a.metadata,metadata,show},
        {a.expandMetadata,expand,overflow ? 1 : -1},
        {a.previewDate,date,showDate ? 1 : -1},
        {a.attachmentFiles,attachmentsArea,attachments ? 1 : -1},
        {a.body,{left,y,right,std::max<int>(y,a.readingArea.bottom - margin)},show}
    };
    std::array<ui::WindowPlacement,std::size(controls) + 9> batch{};
    auto tail = std::ranges::copy(panes,batch.begin()).out;
    tail = std::ranges::copy(controls,tail).out;
    std::array<HWND,batch.size()> repaint{};
    size_t changed{};
    if (liveResize) {
        for (const auto& item : std::span(batch.begin(),tail)) {
            RECT before{};
            GetWindowRect(item.window,&before);
            MapWindowPoints(HWND_DESKTOP,a.window,reinterpret_cast<POINT*>(&before),2);
            const bool visible = (GetWindowLongPtrW(item.window,GWL_STYLE) & WS_VISIBLE) != 0;
            if (item.visibility >= 0 && (visible || item.visibility > 0) &&
                (!EqualRect(&before,&item.bounds) || !visible))
                repaint[changed++] = item.window;
        }
    }
    ui::place_windows(std::span(batch.begin(),tail));
    if (hasMessage) {
        RECT format{};
        GetClientRect(a.metadata,&format);
        RECT previous{};
        SendMessageW(a.metadata,EM_GETRECT,0,reinterpret_cast<LPARAM>(&previous));
        if (!EqualRect(&format,&previous))
            SendMessageW(a.metadata,EM_SETRECTNP,0,reinterpret_cast<LPARAM>(&format));
    }
    for (const auto child : std::span(repaint.data(),changed))
        RedrawWindow(child,nullptr,nullptr,RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_NOERASE | RDW_FRAME);
    queue_preview(a);
    if (panes.empty()) RedrawWindow(a.window,&a.readingArea,nullptr,RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_NOERASE);
}

void style_list_controls(App& a);

void layout(App& a, bool panesOnly = false) {
    if (!a.body) return;
    RECT r{};
    GetClientRect(a.window, &r);
    const auto& c = a.core;
    if (a.reader) {
        a.readingArea = r;
        a.readingHeader = {0,0,r.right,c.px(ui::details_header_height(c))};
        layout_reading(a);
        return;
    }
    const int width = c.dip(r.right), height = c.dip(r.bottom);
    const int margin = ui::space::sm, gap = ui::space::xs;
    const int stop = width - margin - iconButton;
    const int fixedY = (ui::metrics::toolbarRow - iconButton) / 2;
    const auto fixed = [&](int id, int x) {
        ui::place(a.button(id), c.rect(x, fixedY, x + iconButton, fixedY + iconButton));
    };
    if (!panesOnly) {
        fixed(settings, stop);
        fixed(refresh, stop - iconButton - gap);
        const auto row = c.rect(margin,fixedY,stop - iconButton - 2 * gap,fixedY + iconButton);
        a.displayedSearch = std::min(a.preferredSearch,
            std::max(minSearch,width - margin * 2 - c.dip(ui::ToolbarLayout::group_overhead(c,1))));
        a.toolbar.place(row, {{{a.button(composeMail),81}},
                             {{a.button(replyMail),64},{a.button(replyAll),94},{a.button(forwardMail),64},{a.button(messageMenu),iconButton}},
                             {{a.button(sendDraft),93}},
                             {{a.search,a.displayedSearch,{26,6,ui::metrics::toolbarFieldResizeGrip + 2,5}}},
                             {{a.button(addressBook),76},{a.button(fileHistory),91}}},
                        c.px(margin),c.px(width - margin));
        a.toolbarHeight = static_cast<int>(a.toolbar.rows()) * ui::metrics::toolbarRow;
    }
    constexpr auto divider = ui::metrics::paneDivider;
    const int top = a.toolbarHeight;
    const int bottom = std::max(top, height - ui::metrics::detailsHeader);
    const int headerBottom = c.px(top) + c.px(ui::details_header_height(c));
    const auto leftBase = panesOnly && a.resizing == ResizeTarget::reading ? a.displayedLeft : minLeft;
    if (!panesOnly || a.resizing != ResizeTarget::navigation)
        a.displayedRight = std::clamp(a.preferredRight,minRight,std::max(minRight,width-leftBase-minMiddle-2*divider));
    if (!panesOnly || a.resizing != ResizeTarget::reading)
        a.displayedLeft = std::clamp(a.preferredLeft,minLeft,std::max(minLeft,width-a.displayedRight-minMiddle-2*divider));
    const int middleStart = a.displayedLeft + divider;
    const int rightStart = std::max(middleStart, width - a.displayedRight);
    const int middleEnd = std::max(middleStart, rightStart - divider);
    a.navigationDivider = c.rect(a.displayedLeft,top,middleStart,bottom);
    a.readingDivider = c.rect(middleEnd,top,rightStart,bottom);
    a.readingArea = {c.px(rightStart),c.px(top),r.right,c.px(bottom)};
    a.navigationHeader = {0,c.px(top),c.px(a.displayedLeft),headerBottom};
    a.listHeader = {c.px(middleStart),c.px(top),c.px(middleEnd),headerBottom};
    a.readingHeader = {a.readingArea.left,a.readingArea.top,r.right,headerBottom};
    a.statusArea = {0,c.px(bottom),r.right,r.bottom};
    const LONG listLeft = a.listHeader.left, listRight = a.listHeader.right;
    const int controlHeight = c.px(ui::metrics::compactToolbarControl);
    const LONG filterTop = (a.listHeader.top + a.listHeader.bottom - controlHeight) / 2;
    const LONG filterBottom = filterTop + controlHeight;
    const LONG filterStart = listLeft + c.px(ui::space::xs);
    const LONG orderRight = listRight - c.px(ui::space::xs);
    const bool compact = c.dip(listRight - listLeft) < 270;
    if (compact != a.compactListControls) {
        a.compactListControls = compact;
        style_list_controls(a);
    }
    const auto allEnd = filterStart + c.px(compact ? 28 : 58);
    const auto unreadStart = allEnd + c.px(2);
    const auto directionLeft = orderRight - c.px(24);
    const auto sortRight = directionLeft - c.px(2);
    const auto statusLeft = c.px(margin);
    const auto statusRight = r.right - statusLeft;
    const auto clockLeft = statusRight - c.px(143);
    const auto cacheLeft = clockLeft - c.px(248);
    const auto statusY = a.statusArea.top + c.px(1);
    const ui::WindowPlacement panes[]{
        {a.folders,{0,headerBottom,c.px(a.displayedLeft),std::max<LONG>(headerBottom,c.px(bottom))}},
        {a.list,{listLeft,headerBottom,listRight,std::max<LONG>(headerBottom,c.px(bottom))}},
        {a.status,{statusLeft,statusY,cacheLeft - c.px(12),r.bottom}},
        {a.cacheStatus,{cacheLeft,statusY,clockLeft - c.px(12),r.bottom}},
        {a.clockStatus,{clockLeft,statusY,statusRight,r.bottom}},
        {a.allFilter,{filterStart,filterTop,allEnd,filterBottom}},
        {a.unreadFilter,{unreadStart,filterTop,unreadStart + c.px(compact ? 28 : 82),filterBottom}},
        {a.dateOrder,{sortRight - c.px(compact ? 88 : 110),filterTop,sortRight,filterBottom}},
        {a.direction,{directionLeft,filterTop,orderRight,filterBottom}}
    };
    layout_reading(a,panes,panesOnly);
    const RECT work{0,c.px(top),r.right,c.px(bottom)};
    if (panesOnly) RedrawWindow(a.window,&work,nullptr,RDW_INVALIDATE | RDW_NOCHILDREN | RDW_NOERASE);
    else RedrawWindow(a.window,nullptr,nullptr,RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_NOERASE | RDW_FRAME);
}

void update_tree_icon(App& a, HTREEITEM node, bool focused) {
    if (!node) return;
    TVITEMW item{};
    item.hItem = node;
    item.mask = TVIF_IMAGE | TVIF_SELECTEDIMAGE;
    if (!TreeView_GetItem(a.folders,&item)) return;
    const int desired = item.iImage + (focused && (a.core.theme() == ui::Theme::light || a.core.high_contrast())
        ? static_cast<int>(folderGlyphs.size()) : 0);
    if (item.iSelectedImage != desired) {
        item.mask = TVIF_SELECTEDIMAGE;
        item.iSelectedImage = desired;
        TreeView_SetItem(a.folders,&item);
    }
}

void style_list_controls(App& a) {
    const auto filterStyle = a.compactListControls ? ToolLabel::iconOnly : ToolLabel::besideIcon;
    (void)ui::style_tool_button(a.allFilter,a.core,ToolIcon::mailInbox,filterStyle);
    (void)ui::style_tool_button(a.unreadFilter,a.core,ToolIcon::mailUnread,filterStyle);
    (void)ui::style_tool_button(a.dateOrder,a.core,ToolIcon::none,ToolLabel::menu);
    (void)ui::style_tool_button(a.direction,a.core,a.ascending ? ToolIcon::up : ToolIcon::down,ToolLabel::iconOnly);
    ui::set_tool_button_active(a.allFilter,!a.unreadOnly);
    ui::set_tool_button_active(a.unreadFilter,a.unreadOnly);
    constexpr const wchar_t* names[]{L"날짜",L"보낸 사람",L"받는 사람"};
    const auto label = std::wstring(a.compactListControls ? L"" : L"기준: ") + names[static_cast<size_t>(a.order)];
    SetWindowTextW(a.dateOrder,label.c_str());
    ui::update_tooltip(a.dateOrder,L"메일 정렬 기준");
    const auto direction = a.order == SummaryOrder::date ? (a.ascending ? L"오래된 메일부터" : L"최신 메일부터") :
        (a.ascending ? L"가나다순 정렬" : L"가나다 역순 정렬");
    SetWindowTextW(a.direction,direction);
    ui::update_tooltip(a.direction,direction);
}

void appearance(App& a, UINT dpi) {
    if (!a.core.update_resources(dpi, a.theme) || !a.paper.update_resources(dpi,ui::Theme::light)) return;
    a.core.apply_window_theme(a.window);
    for (const auto control : {a.folders,a.status,a.cacheStatus,a.clockStatus,a.search,a.allFilter,a.unreadFilter,
                              a.dateOrder,a.direction,a.openSelected,a.readingReply,a.readingReplyAll,a.readingForward})
        a.core.set_font(control);
    for (const auto control : {a.metadata,a.previewDate,a.expandMetadata,a.attachmentFiles,a.body})
        a.paper.set_font(control);
    a.paper.set_font(a.subject, ui::Type::title);
    a.metadataMeasureWidth = -1;
    measure_preview_date(a);
    a.dateLineHeight = a.paper.px(a.paper.body_text_size() + 4);
    if (const auto dc = GetDC(a.previewDate)) {
        const auto font = SelectObject(dc,a.paper.font());
        TEXTMETRICW metrics{};
        if (GetTextMetricsW(dc,&metrics)) a.dateLineHeight = metrics.tmHeight;
        SelectObject(dc,font);
        ReleaseDC(a.previewDate,dc);
    }
    for (size_t i = 0; i < std::size(tools); ++i)
        (void)ui::style_tool_button(a.buttons[i], a.core, tools[i].icon, tools[i].label);
    style_reading_actions(a);
    (void)ui::style_tool_button(a.expandMetadata,a.paper,a.recipientsExpanded ? ToolIcon::up : ToolIcon::down,
        ToolLabel::iconOnly);
    if (!a.reader) {
        style_list_controls(a);
        a.messageList.appearance();
        ui::style_tree(a.core,a.folders,120,50);
    }
    (void)ui::style_scrollbars(a.paper,a.body);
    SendMessageW(a.body,EM_SETBKGNDCOLOR,0,ui::documentPaper);
    (void)ui::style_scrollbars(a.paper,a.metadata);
    SendMessageW(a.metadata,EM_SETBKGNDCOLOR,0,a.paper.colors().subtle);
    (void)ui::style_scrollbars(a.paper,a.attachmentFiles);
    SendMessageW(a.attachmentFiles,LB_SETITEMHEIGHT,0,a.paper.px(ui::compactMailAttachmentTileHeight));
    if (const auto images = a.reader ? nullptr : ui::make_tool_images(a.folders,a.core,folderGlyphs,ui::metrics::commandIcon,true)) {
        TreeView_SetImageList(a.folders,images,TVSIL_NORMAL);
        if (a.folderIcons) ImageList_Destroy(a.folderIcons);
        a.folderIcons = images;
        update_tree_icon(a,TreeView_GetSelection(a.folders),GetFocus() == a.folders);
    }
    a.core.release_previous_fonts();
    a.paper.release_previous_fonts();
    layout(a);
}
void enable_commands(App& a) {
    const auto* row = a.selected();
    const bool item = row != nullptr;
    for (const int id : {replyMail, replyAll, forwardMail, messageMenu})
        ui::set_tool_button_enabled(a.button(id), item);
    ui::set_tool_button_enabled(a.button(sendDraft), row && row->folder == drafts && row->account.empty() && !a.worker.joinable());
    ui::set_tool_button_enabled(a.openSelected,item);
    ui::set_tool_button_enabled(a.readingReply,item);
    ui::set_tool_button_enabled(a.readingReplyAll,item);
    ui::set_tool_button_enabled(a.readingForward,item);
}

DWORD CALLBACK stream_preview(DWORD_PTR cookie, LPBYTE buffer, LONG length, LONG* written) {
    auto& remaining = *reinterpret_cast<std::string_view*>(cookie);
    const auto count = std::min(remaining.size(),static_cast<size_t>(length));
    if (count) std::memcpy(buffer,remaining.data(),count);
    remaining.remove_prefix(count);
    *written = static_cast<LONG>(count);
    return 0;
}

void render_preview(App& a, bool preserveScroll) {
    KillTimer(a.window,previewTimer);
    a.previewQueued = false;
    a.previewWidth = preview_width(a);
    a.previewFontDpi = static_cast<int>(a.paper.dpi());
    POINT scroll{};
    if (preserveScroll) SendMessageW(a.body,EM_GETSCROLLPOS,0,reinterpret_cast<LPARAM>(&scroll));
    const auto dc = GetDC(a.body);
    if (!dc) return;
    struct Release { HWND window; HDC dc; ~Release() { ReleaseDC(window,dc); } } release{a.body,dc};
    const auto rtf = a.preview.rtf(dc,a.previewWidth,a.paper,a.previewImages);
    std::string_view remaining(rtf);
    EDITSTREAM stream{reinterpret_cast<DWORD_PTR>(&remaining),0,stream_preview};
    const bool visible = IsWindowVisible(a.body);
    if (visible) SendMessageW(a.body,WM_SETREDRAW,FALSE,0);
    SendMessageW(a.body,EM_STREAMIN,SF_RTF,reinterpret_cast<LPARAM>(&stream));
    a.renderedImages.clear();
    if (stream.dwError) SetWindowTextW(a.body,wide(a.previewSource).c_str());
    else if (!a.previewImages.items.empty()) {
        SendMessageW(a.body,EM_SETREADONLY,FALSE,0);
        wchar_t marker[]{bodyImageMarker,L'\0'};
        FINDTEXTEXW match{{0,-1},marker,{}};
        for (const auto& placement : a.preview.image_order()) {
            const auto index = placement.index;
            if (index >= a.previewImages.items.size()) continue;
            if (SendMessageW(a.body,EM_FINDTEXTEXW,FR_DOWN,reinterpret_cast<LPARAM>(&match)) < 0) break;
            SendMessageW(a.body,EM_EXSETSEL,0,reinterpret_cast<LPARAM>(&match.chrgText));
            if (insert_body_image(a.body,a.previewImages.items[index],
                                  a.previewWidth-a.paper.px(ui::space::sm),a.paper.dpi(),placement.width,placement.height)) {
                a.renderedImages.push_back(index);
                match.chrg.cpMin = match.chrgText.cpMin + 1;
            } else {
                SendMessageW(a.body,EM_REPLACESEL,FALSE,reinterpret_cast<LPARAM>(L""));
                match.chrg.cpMin = match.chrgText.cpMin;
            }
        }
        SendMessageW(a.body,EM_EMPTYUNDOBUFFER,0,0);
        SendMessageW(a.body,EM_SETREADONLY,TRUE,0);
    }
    SendMessageW(a.body,EM_SETSEL,0,0);
    SendMessageW(a.body,EM_SETSCROLLPOS,0,reinterpret_cast<LPARAM>(&scroll));
    if (visible) {
        SendMessageW(a.body,WM_SETREDRAW,TRUE,0);
        RedrawWindow(a.body,nullptr,nullptr,RDW_INVALIDATE | RDW_NOERASE | RDW_FRAME);
    }
}

void request_preview_images(App& a) {
    ++a.previewSequence;
    a.bodyWheelRemainder = 0;
    a.previewImages = {};
    SendMessageW(a.attachmentFiles,LB_RESETCONTENT,0,0);
    a.selectedImage = -1;
    a.imagePending = false;
    if (a.imageWorker.joinable()) a.imageWorker.request_stop();
    if (a.previewId && !a.imageStartQueued)
        a.imageStartQueued = PostMessageW(a.window,startPreviewAssets,0,0) != FALSE;
}

void show_preview_attachments(App& a,std::vector<MailAttachment> files) {
    if (files.empty() || !a.previewImages.attachments.empty()) return;
    a.previewImages.attachments = std::move(files);
    SendMessageW(a.attachmentFiles,WM_SETREDRAW,FALSE,0);
    for (const auto& attachment : a.previewImages.attachments) {
        const auto caption = attachment.name + L", " + ui::attachment_size(attachment.bytes);
        SendMessageW(a.attachmentFiles,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(caption.c_str()));
    }
    SendMessageW(a.attachmentFiles,LB_SETCURSEL,0,0);
    SendMessageW(a.attachmentFiles,WM_SETREDRAW,TRUE,0);
    layout_reading(a);
}

void start_preview_images(App& a) {
    if (!a.previewId) return;
    if (a.imageWorker.joinable()) {
        a.imagePending = true;
        a.imageWorker.request_stop();
        return;
    }
    a.imagePending = false;
    if (a.reader && !a.contactsWorker.joinable()) {
        auto contacts = a.preview.address_contacts();
        for (const auto* header : {&a.reader->sender,&a.reader->recipients})
            for (auto& contact : fw3::contacts::parse(wide(*header))) contacts.push_back(std::move(contact));
        if (!contacts.empty()) a.contactsWorker = std::jthread([contacts = std::move(contacts)] {
            try { fw3::contacts::learn(contacts); } catch (const std::exception&) {}
        });
    }
    a.imageWorker = std::jthread([&a, database = a.database, id = a.previewId, generation = a.previewSequence]
                               (std::stop_token stop) {
        const auto co = CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        try {
            a.receivedImages = read_preview_images(database,id,stop,[&](const auto& files) {
                {
                    std::lock_guard lock(a.previewAttachmentsMutex);
                    a.receivedAttachments = App::AttachmentBatch{generation,files};
                }
                PostMessageW(a.window,attachmentsReady,0,0);
            });
        }
        catch (const std::exception&) { a.receivedImages = {}; }
        a.receivedSequence = generation;
        if (SUCCEEDED(co)) CoUninitialize();
        PostMessageW(a.window,imagesDone,0,0);
    });
}

void selection(App& a, bool refreshed = false) {
    const auto* row = a.selected();
    bool newPreview = false;
    bool relayout = false;
    if (row) {
        const bool changed = a.previewDocumentId != row->id;
        if (changed) expand_recipients(a,false);
        const auto subject = row->subject.empty() ? L"(제목 없음)" : wide(row->subject);
        if (window_text(a.subject) != subject) SetWindowTextW(a.subject,subject.c_str());
        const bool outgoing = recipient_column(a.folder);
        const auto& party = outgoing ? row->recipients : row->sender;
        if (changed || outgoing != a.previewOutgoing || party != a.previewParty) {
            ui::show_mail_addresses(a.metadata,a.paper,outgoing ? L"받는 사람  " : L"보낸 사람  ",
                wide(party));
            a.previewOutgoing = outgoing;
            a.previewParty = party;
            a.metadataMeasureWidth = -1;
            relayout = true;
        }
        if (changed || a.previewDateValue != row->date) {
            a.previewDateValue = row->date;
            SetWindowTextW(a.previewDate,display_date(row->date).c_str());
            measure_preview_date(a);
            relayout = true;
        }
        if (changed || refreshed) {
            auto source = a.store->preview(row->id);
            a.previewId = row->id;
            if (a.previewDocumentId != row->id || source != a.previewSource) {
                a.preview.load(source);
                a.previewSource = std::move(source);
                a.previewDocumentId = row->id;
                request_preview_images(a);
                newPreview = true;
                relayout = true;
            }
        }
        const bool draft = row->folder == drafts && row->account.empty();
        const auto label = draft ? L"초안 편집" : a.reader ? L"편집용 초안" : L"메일 열기";
        if (window_text(a.openSelected) != label) {
            SetWindowTextW(a.openSelected,label);
            ui::update_tooltip(a.openSelected,draft ? L"Document Edit에서 초안 편집" :
                a.reader ? L"Document Edit에서 편집용 초안 열기" : L"별도 창에서 메일 읽기");
        }
    } else if (a.previewId) {
        SetWindowTextW(a.subject, L"");
        SetWindowTextW(a.metadata, L"");
        SetWindowTextW(a.previewDate,L"");
        a.dateTextWidth = 0;
        SetWindowTextW(a.body,L"");
        a.renderedImages.clear();
        a.previewId = 0;
        a.previewDocumentId = 0;
        a.previewSource.clear();
        a.preview = {};
        a.metadataMeasureWidth = -1;
        a.metadataOverflow = false;
        a.metadataLines = 0;
        request_preview_images(a);
        expand_recipients(a,false);
        relayout = true;
    }
    if (relayout) layout_reading(a);
    if (newPreview) render_preview(a,false);
    enable_commands(a);
}

void quote_link(App& a, const ENLINK& link) {
    if (link.msg != WM_LBUTTONUP) return;
    const auto toggle = [&](std::wstring_view value) {
        const auto prefix = value.rfind(quoteLinkPrefix);
        if (prefix == value.npos) return false;
        auto digits = value.substr(prefix + quoteLinkPrefix.size());
        digits = digits.substr(0,digits.find_first_not_of(L"0123456789"));
        if (digits.empty() || digits.size() > 8) return false;
        size_t index = 0;
        for (const auto ch : digits) index = index * 10 + (ch - L'0');
        PostMessageW(a.window,quoteToggle,index,static_cast<LPARAM>(a.previewId));
        return true;
    };
    const auto target = ui::mail_link_target(link.nmhdr.hwndFrom,link.chrg);
    if (ui::activate_mail_contact(a.window,a.theme,target) || link.nmhdr.hwndFrom != a.body || toggle(target)) return;
    const LONG first = std::max(0L,link.chrg.cpMin - 40);
    const LONG last = std::min(link.chrg.cpMax,first + 127);
    if (last <= first) return;
    wchar_t text[128]{};
    TEXTRANGEW input{{first,last},text};
    if (SendMessageW(a.body,EM_GETTEXTRANGE,0,reinterpret_cast<LPARAM>(&input)) > 0) toggle(text);
}

void update_folder_status(App& a) {
    if (a.worker.joinable()) return;
    const auto prefix = same_store_path(a.primaryDatabase,a.database) ? std::wstring{} : a.database.stem().native() + L" / ";
    const auto caption = prefix + display_folder(a,a.folder) + L"  ·  " + std::to_wstring(a.messageCount) + L"개";
    SetWindowTextW(a.status,caption.c_str());
}

void update_cache_status(App& a) {
    std::wstring cacheText;
    if (a.searchCaching || a.contactsCaching) cacheText = L"DB 캐시 중...";
    else {
        const auto bytes = a.store->cache_bytes();
        wchar_t cache[40]{};
        if (bytes >= 1024 * 1024) swprintf_s(cache,L"DB 캐시 %.1f MiB",bytes / (1024.0 * 1024.0));
        else swprintf_s(cache,L"DB 캐시 %d KiB",bytes / 1024);
        cacheText = cache;
    }
    if (a.contactsCaching)
        cacheText += L" · 주소록 수집 " + std::to_wstring(a.contactsProcessed.load(std::memory_order_relaxed)) + L"통";
    else if (a.contactsRetry) cacheText += L" · 주소록 재시도 대기";
    if (window_text(a.cacheStatus) != cacheText) {
        SetWindowTextW(a.cacheStatus,cacheText.c_str());
        InvalidateRect(a.cacheStatus,nullptr,FALSE);
    }
}

void draw_cache_status(const App& a,const DRAWITEMSTRUCT& item) {
    const auto& c = a.core;
    const auto label = window_text(item.hwndItem);
    auto area = item.rcItem;
    ui::fill(item.hDC,area,c.colors().subtle);
    const auto icon = c.px(ui::metrics::commandIcon);
    const auto gap = c.px(ui::space::xs);
    const auto previous = SelectObject(item.hDC,c.font());
    SIZE size{};
    GetTextExtentPoint32W(item.hDC,label.c_str(),static_cast<int>(label.size()),&size);
    SelectObject(item.hDC,previous);
    const auto left = std::max<LONG>(area.left,area.right - size.cx - gap - icon);
    ui::draw_tool_icon(item.hDC,c,ToolIcon::database,{left,(area.top + area.bottom - icon) / 2},c.colors().muted);
    area.left = left + icon + gap;
    c.text(item.hDC,area,label.c_str(),ui::Type::body,c.colors().text,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
}

void draw_attachment(const App& a,const DRAWITEMSTRUCT& item) {
    if (item.itemID >= a.previewImages.attachments.size()) {
        ui::fill(item.hDC,item.rcItem,a.paper.colors().subtle);
        return;
    }
    const auto& file = a.previewImages.attachments[item.itemID];
    ui::draw_attachment(a.paper,item,file.name,ui::attachment_size(file.bytes),file.icon.get(),
        item.itemID + 1 < a.previewImages.attachments.size(),true);
}


void update_status_indicators(App& a) {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t time[40]{};
    swprintf_s(time,L"%04u.%02u.%02u %02u:%02u:%02u",now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond);
    SetWindowTextW(a.clockStatus,time);
    update_cache_status(a);
}

void request_contact_scan(App& a, UINT delay = 250) {
    if (a.reader) return;
    if (a.contactsWorker.joinable()) a.contactsRequested = true;
    else SetTimer(a.window,contactsTimer,delay,nullptr);
}

void start_contact_scan(App& a) {
    if (a.reader || a.contactsWorker.joinable()) return;
    a.contactsRequested = false;
    a.contactsRetry = false;
    a.contactsProcessed.store(0,std::memory_order_relaxed);
    a.contactsWorker = std::jthread([&a,active = a.database,namedMailbox = a.namedMailbox](std::stop_token stop) {
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        bool retry = false;
        bool notified = false;
        const auto scan = [&](const fs::path& path) {
            if (stop.stop_requested()) return;
            std::error_code error;
            if (!fs::is_regular_file(path,error)) { retry |= static_cast<bool>(error); return; }
            try {
                Store store(path,true,250);
                store.scan_contacts(stop,[&](Id rows) {
                    if (!rows && !notified) {
                        notified = true;
                        PostMessageW(a.window,contactsStarted,0,0);
                    }
                    a.contactsProcessed.fetch_add(rows,std::memory_order_relaxed);
                });
            } catch (const std::exception&) { retry = true; }
        };
        scan(active);
        if (!namedMailbox && !stop.stop_requested()) {
            try {
                for (const auto& path : connected_store_paths()) {
                    if (stop.stop_requested()) return;
                    if (!same_store_path(path,active)) scan(path);
                }
            } catch (const std::exception&) { retry = true; }
        }
        if (!stop.stop_requested()) PostMessageW(a.window,contactsDone,retry,0);
    });
}

void refresh_rows(App& a, Id current = 0) {
    const auto version = a.store->data_version();
    if (!current && a.previewDocumentId) current = a.previewId;
    const auto search = utf8(window_text(a.search));
    const SummaryFilter filter{a.folder,search,a.unreadOnly,a.ascending,a.order};
    const auto days = a.store->summary_groups(filter);
    const auto selected = current ? a.store->summary_position(filter,current) : -1;
    SYSTEMTIME utc{};
    GetSystemTime(&utc);
    const auto today = calendar_ticks(fw3::maildate::at_offset({utc},9 * 60));
    std::vector<MessageListDay> sections;
    sections.reserve(days.size());
    int count = 0;
    for (const auto& day : days) {
        const auto available = static_cast<int>(std::min<Id>(day.count,INT_MAX - count));
        if (!available) break;
        auto label = a.order == SummaryOrder::date ? group_label(day.day,today) : one_line(repair_korean(day.day));
        if (label.empty()) label = a.order == SummaryOrder::sender ? L"보낸 사람 없음" : L"받는 사람 없음";
        sections.push_back({day.day,std::move(label),available});
        count += available;
    }
    a.loading = true;
    const bool sameFolder = a.listFolder == a.folder;
    const bool preserveScroll = sameFolder && a.listQuery == search && a.listUnread == a.unreadOnly &&
        a.listAscending == a.ascending && a.listOrder == a.order;
    a.pages.clear();
    a.listFolder = a.folder;
    a.listQuery = search;
    a.listUnread = a.unreadOnly;
    a.listAscending = a.ascending;
    a.listOrder = a.order;
    a.messageCount = count;
    a.messageList.replace(std::move(sections),selected >= 0 && selected < count ? static_cast<int>(selected) : -1,
                          sameFolder,preserveScroll);
    a.loading = false;
    selection(a,true);
    a.version = version;
    update_folder_status(a);
}
std::vector<std::string> visible_folders(const Store& store) {
    auto names = store.folders();
    std::erase_if(names,[](const auto& name) { return !visible_folder(name); });
    return names;
}

void select_folder_node(HWND tree, HTREEITEM node) {
    for (auto parent = TreeView_GetParent(tree,node); parent; parent = TreeView_GetParent(tree,parent))
        TreeView_Expand(tree,parent,TVE_EXPAND);
    TreeView_SelectItem(tree,node);
    TreeView_EnsureVisible(tree,node);
}

void refresh_folders(App& a, bool reloadConnected = false) {
    auto names = visible_folders(*a.store);
    auto current = std::ranges::find_if(a.mailboxFolders,[&](const auto& entry) {
        return same_store_path(entry.path,a.database);
    });
    if (!reloadConnected && current != a.mailboxFolders.end() && current->names == names) {
        if (const auto node = a.folderItems.find({current->path,a.folder}); node != a.folderItems.end()) {
            a.loading = true;
            select_folder_node(a.folders,node->second);
            a.loading = false;
        }
        return;
    }
    auto snapshots = a.mailboxFolders;
    if (reloadConnected || snapshots.empty()) {
        snapshots.clear();
        const auto paths = connected_store_paths();
        const auto registered = [&](const fs::path& path) { return same_store_path(path,a.primaryDatabase); };
        snapshots.push_back({a.primaryDatabase,{}});
        if (!a.namedMailbox || std::ranges::any_of(paths,registered)) {
            for (const auto& path : paths) {
                if (std::ranges::any_of(snapshots,[&](const auto& entry) { return same_store_path(entry.path,path); }))
                    continue;
                snapshots.push_back({path,{}});
            }
        }
        if (std::ranges::none_of(snapshots,[&](const auto& entry) { return same_store_path(entry.path,a.database); }))
            snapshots.push_back({a.database,{}});
        for (auto& entry : snapshots) {
            if (same_store_path(entry.path,a.database)) continue;
            try { entry.names = visible_folders(Store(entry.path,true,100)); }
            catch (const std::exception&) {} // Keep the mailbox visible if its file is temporarily unavailable.
        }
    }
    for (auto& entry : snapshots)
        if (same_store_path(entry.path,a.database)) {
            a.database = entry.path;
            entry.names = std::move(names);
            break;
        }

    a.loading = true;
    if (snapshots != a.mailboxFolders) {
        const bool firstTree = a.folderItems.empty();
        std::vector<FolderKey> expanded;
        for (const auto& [name, item] : a.folderItems)
            if (TreeView_GetItemState(a.folders, item, TVIS_EXPANDED) & TVIS_EXPANDED) expanded.push_back(name);
        TreeView_DeleteAllItems(a.folders);
        a.folderItems.clear();
        a.treeFolders.clear();
        a.mailboxFolders = std::move(snapshots);

        for (const auto& mailbox : a.mailboxFolders) {
            const auto& path = mailbox.path;
            const bool primary = same_store_path(path,a.primaryDatabase);
            auto localLabel = primary ? folder_label(localRoot) : path.stem().native();
            if (!primary && std::ranges::count_if(a.mailboxFolders,[&](const auto& entry) {
                    return same_store_path(entry.path.filename(),path.filename());
                }) > 1) localLabel = path.native();
            TVINSERTSTRUCTW localItem{};
            localItem.hParent = TVI_ROOT;
            localItem.hInsertAfter = TVI_LAST;
            localItem.item.mask = TVIF_TEXT | TVIF_IMAGE | TVIF_SELECTEDIMAGE;
            localItem.item.pszText = localLabel.data();
            localItem.item.iImage = localItem.item.iSelectedImage = static_cast<int>(FolderKind::database);
            const auto localNode = TreeView_InsertItem(a.folders,&localItem);
            a.folderItems.emplace(FolderKey{path,localRoot},localNode);
            if (!primary) {
                a.treeFolders.emplace_back(path,std::string{});
                TVITEMW retry{};
                retry.mask = TVIF_PARAM;
                retry.hItem = localNode;
                retry.lParam = static_cast<LPARAM>(a.treeFolders.size());
                TreeView_SetItem(a.folders,&retry);
            }
            const auto pstLabel = read_pst_label(path);
            for (const auto& name : mailbox.names) {
                const auto archiveEnd = name.starts_with("PST/") ? name.find('/',4) : name.npos;
                HTREEITEM parent = !primary || default_folder(name) ? localNode : TVI_ROOT;
                for (size_t start = 0; start < name.size();) {
                    const auto slash = name.find('/', start);
                    const auto end = slash == name.npos ? name.size() : slash;
                    const auto key = name.substr(0, end);
                    if (archiveEnd != name.npos && start == archiveEnd + 1 &&
                            pst_data_wrapper(std::string_view(name).substr(start,end - start))) {
                        start = end + 1;
                        continue;
                    }
                    auto [node, inserted] = a.folderItems.try_emplace(FolderKey{path,key}, nullptr);
                    if (inserted) {
                        auto label = start ? wide(std::string_view(name).substr(start, end - start)) : folder_label(key);
                        if (key == pstRoot) label = pstLabel;
                        if (label.empty()) label = L"/";
                        if (label == L"INBOX") label = L"받은 편지함";
                        TVINSERTSTRUCTW insert{};
                        insert.hParent = parent;
                        insert.hInsertAfter = TVI_LAST;
                        insert.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_IMAGE | TVIF_SELECTEDIMAGE;
                        insert.item.pszText = label.data();
                        insert.item.iImage = insert.item.iSelectedImage = static_cast<int>(folder_kind(key));
                        node->second = TreeView_InsertItem(a.folders, &insert);
                    }
                    parent = node->second;
                    if (slash == name.npos) {
                        a.treeFolders.emplace_back(path,name);
                        TVITEMW info{};
                        info.mask = TVIF_PARAM;
                        info.hItem = parent;
                        info.lParam = static_cast<LPARAM>(a.treeFolders.size());
                        TreeView_SetItem(a.folders, &info);
                        break;
                    }
                    start = slash + 1;
                }
            }
            if (firstTree && primary && localNode) TreeView_Expand(a.folders,localNode,TVE_EXPAND);
        }
        for (const auto& key : expanded)
            if (const auto node = a.folderItems.find(key); node != a.folderItems.end())
                TreeView_Expand(a.folders, node->second, TVE_EXPAND);
    }
    if (const auto node = a.folderItems.find({a.database,a.folder}); node != a.folderItems.end()) {
        select_folder_node(a.folders,node->second);
    }
    a.loading = false;
}
void load_folder(App& a, const std::string& folder, Id id = 0) {
    a.folder = folder;
    refresh_folders(a);
    refresh_rows(a, id);
}

void open_mailbox_folder(App& a, const fs::path& path, const std::string& folder);

struct FolderNameForm {
    ui::DialogAppearance appearance;
    std::wstring value;
    bool rename{};
};

INT_PTR CALLBACK folder_name_proc(HWND dialog,UINT message,WPARAM wp,LPARAM lp) {
    auto* form = reinterpret_cast<FolderNameForm*>(GetWindowLongPtrW(dialog,DWLP_USER));
    if (message == WM_INITDIALOG) {
        form = reinterpret_cast<FolderNameForm*>(lp);
        SetWindowLongPtrW(dialog,DWLP_USER,reinterpret_cast<LONG_PTR>(form));
        form->appearance.apply(dialog,GetDpiForWindow(dialog));
        const auto& core = form->appearance.core;
        SetWindowTextW(dialog,form->rename ? L"폴더 이름 바꾸기" : L"새 폴더 추가");
        ui::style_dialog_label(GetDlgItem(dialog,IDC_FOLDER_LABEL),core,ToolIcon::folder);
        const auto edit = GetDlgItem(dialog,IDC_FOLDER_NAME);
        ui::style_dialog_field(edit,core);
        SendMessageW(edit,EM_SETLIMITTEXT,120,0);
        SetWindowTextW(edit,form->value.c_str());
        SendMessageW(edit,EM_SETSEL,0,-1);
        (void)ui::style_tool_button(GetDlgItem(dialog,IDOK),core,ToolIcon::apply);
        (void)ui::style_tool_button(GetDlgItem(dialog,IDCANCEL),core,ToolIcon::close);
        SetFocus(edit);
        return FALSE;
    }
    if (!form || message != WM_COMMAND) return FALSE;
    if (LOWORD(wp) == IDCANCEL) { EndDialog(dialog,IDCANCEL); return TRUE; }
    if (LOWORD(wp) != IDOK) return FALSE;
    wchar_t value[121]{};
    GetDlgItemTextW(dialog,IDC_FOLDER_NAME,value,static_cast<int>(std::size(value)));
    std::wstring_view name(value);
    while (!name.empty() && std::iswspace(name.front())) name.remove_prefix(1);
    while (!name.empty() && std::iswspace(name.back())) name.remove_suffix(1);
    if (name.empty() || name == L"." || name == L".." || name.find_first_of(L"/\\") != name.npos) {
        MessageBoxW(dialog,L"폴더 이름을 입력하세요. /와 \\ 문자는 사용할 수 없습니다.",appName,MB_OK | MB_ICONINFORMATION);
        return TRUE;
    }
    form->value = name;
    EndDialog(dialog,IDOK);
    return TRUE;
}

FolderKey tree_folder(App& a, HTREEITEM node) {
    if (!node) return {};
    for (const auto& mailbox : a.mailboxFolders) {
        const auto root = a.folderItems.find({mailbox.path,std::string(localRoot)});
        if (root != a.folderItems.end() && root->second == node) return {mailbox.path,std::string(localRoot)};
    }
    TVITEMW item{};
    item.mask = TVIF_PARAM;
    item.hItem = node;
    if (!TreeView_GetItem(a.folders,&item) || item.lParam <= 0 ||
        static_cast<size_t>(item.lParam) > a.treeFolders.size()) return {};
    return a.treeFolders[static_cast<size_t>(item.lParam - 1)];
}

void manage_local_folder(App& a,const FolderKey& item,bool rename) {
    const auto& [database,path] = item;
    const auto divider = path.rfind('/');
    FolderNameForm form{ui::DialogAppearance(a.theme),rename ? wide(std::string_view(path).substr(divider + 1)) :
        std::wstring{},rename};
    if (DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_FOLDER_NAME),a.window,folder_name_proc,
        reinterpret_cast<LPARAM>(&form)) != IDOK) return;
    const auto target = (rename ? path.substr(0,divider) : path) + "/" + utf8(form.value);
    if (!same_store_path(database,a.database))
        open_mailbox_folder(a,database,std::string(inbox));
    if (rename) {
        a.store->rename_local_folder(path,target);
        const auto active = a.folder == path || a.folder.starts_with(path + "/") ?
            target + a.folder.substr(path.size()) : target;
        load_folder(a,active);
    } else {
        a.store->create_local_folder(target);
        load_folder(a,target);
    }
}

bool folder_context(App& a,POINT where,bool keyboard = false) {
    HTREEITEM node{};
    if (keyboard) {
        node = TreeView_GetSelection(a.folders);
        RECT bounds{};
        if (!node || !ui::tree_label_rect(a.folders,node,bounds)) return false;
        where = {bounds.left,bounds.bottom};
        ClientToScreen(a.folders,&where);
    } else {
        TVHITTESTINFO hit{where};
        ScreenToClient(a.folders,&hit.pt);
        node = ui::hit_test_tree(a.folders,hit);
        if (!(hit.flags & (TVHT_ONITEM | TVHT_ONITEMRIGHT))) return false;
    }
    const auto target = tree_folder(a,node);
    const auto& folder = target.second;
    if (folder != localRoot && !own_folder(folder)) return false;
    Menu menu;
    menu.add(addLocalFolder,L"새 폴더…");
    if (own_folder(folder)) menu.add(renameLocalFolder,L"이름 바꾸기…");
    const auto action = ui::track_popup_menu(a.core,menu.handle,TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON,
        where.x,where.y,a.window,{{addLocalFolder,ToolIcon::add},{renameLocalFolder,ToolIcon::edit}},a.folders);
    if (action == addLocalFolder || action == renameLocalFolder) manage_local_folder(a,target,action == renameLocalFolder);
    return true;
}
template<class Work>
void launch(App& a, const wchar_t* status, Work&& work, bool searchCaching = false) {
    if (a.worker.joinable()) throw std::runtime_error("Another mailbox operation is in progress");
    a.jobDatabase = a.database;
    a.worker = std::jthread([&a, task = std::forward<Work>(work)](std::stop_token stop) {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        try { a.result = task(stop); }
        catch (const std::exception& error) { a.result = {wide(error.what())}; }
        if (SUCCEEDED(co)) CoUninitialize();
        PostMessageW(a.window, jobDone, 0, 0);
    });
    SetWindowTextW(a.status, status);
    if (searchCaching) {
        a.searchCaching = true;
        update_cache_status(a);
    }
    enable_commands(a);
}
std::string choose_account(App& a, HWND trigger) {
    const auto accounts = mail_accounts();
    if (accounts.empty()) return {};
    if (accounts.size() == 1) return accounts[0];
    Menu menu;
    for (size_t i = 0; i < accounts.size() && i < 1000; ++i)
        menu.add(accountChoice + static_cast<UINT>(i), wide(accounts[i]));
    const auto command = menu.show(a.window, trigger, a.core);
    if (command < accountChoice || command - accountChoice >= accounts.size()) return {};
    return accounts[command - accountChoice];
}
void import_file(App& a, const fs::path& path) {
    if (path.empty()) return;
    launch(a, L"메일 가져오는 중…", [path, database = a.database](std::stop_token) {
        Store store(database);
        if (_wcsicmp(path.extension().c_str(), L".fw3mail") == 0) {
            const auto count = store.import_archive(path);
            return JobResult{std::to_wstring(count) + L"개 메일 가져오기 완료"};
        }
        const auto id = store.import_message(path);
        return JobResult{L"메일을 가져왔습니다.", std::string(inbox), id};
    });
}
bool configure_google(App& a) {
    const auto path = pick_file(a.window, googleGuid, L"Google 데스크톱 OAuth 사용자 인증 정보",
                                L"Google OAuth JSON", L"*.json");
    if (path.empty()) return false;
    gmail_save_login_client(path);
    return true;
}
void sign_in(App& a, Id draftToKeep = 0) {
    if (a.signingIn) { a.worker.request_stop(); return; }
    if (a.worker.joinable()) return;
    if (!gmail_has_login_client()) {
        if (MessageBoxW(a.window, L"처음 연결하려면 Google Cloud에서 내려받은 데스크톱 앱 OAuth JSON이 필요합니다.\n\n"
                L"인증 정보 파일을 선택하시겠습니까?", L"Google로 로그인", MB_OKCANCEL | MB_ICONINFORMATION) != IDOK ||
            !configure_google(a)) return;
    }
    launch(a, L"기본 브라우저에서 Google 로그인을 완료하세요.", [draftToKeep, database = a.database](std::stop_token stop) {
        std::string account;
        try { account = gmail_login({}, stop); }
        catch (...) {
            if (stop.stop_requested()) return JobResult{L"Google 로그인을 취소했습니다."};
            throw;
        }
        if (draftToKeep) return JobResult{L"Google 로그인 완료 · 초안을 보낼 수 있습니다.", std::string(drafts), draftToKeep};
        try {
            Store store(database);
            const auto count = gmail_sync(store, account, {}, 100, stop);
            return JobResult{L"Google 로그인 완료 · " + std::to_wstring(count) + L"개 메일 동기화", account + "/INBOX"};
        } catch (const std::exception& error) {
            return JobResult{stop.stop_requested() ? L"Google 로그인 완료 · 동기화 취소"
                : L"Google 로그인 완료 · 동기화 실패: " + wide(error.what())};
        }
    });
    a.signingIn = true;
    enable_commands(a);
}
void setup_server(App& a, bool naver, Id draftToKeep = 0) {
    if (a.worker.joinable()) return;
    auto server = choose_server_account(a.window,a.theme,naver);
    if (!server) return;
    launch(a,L"수신·발신 서버에 연결하는 중…", [server=std::move(*server),draftToKeep,database=a.database](std::stop_token stop) {
        save_server_account(server,stop);
        if (draftToKeep) return JobResult{L"계정 연결 완료 · 초안을 보낼 수 있습니다.",std::string(drafts),draftToKeep};
        try {
            Store store(database);
            const auto count = mail_sync(store,server.address,{},100,stop);
            auto address = wide(server.address);
            CharLowerBuffW(address.data(),static_cast<DWORD>(address.size()));
            return JobResult{L"계정 연결 완료 · " + std::to_wstring(count) + L"개 메일 동기화",utf8(address)+"/INBOX"};
        } catch (const std::exception& error) {
            return JobResult{stop.stop_requested() ? L"계정 연결 완료 · 동기화 취소"
                : L"계정 연결 완료 · 동기화 실패: " + wide(error.what())};
        }
    });
}
void account_setup_menu(App& a, HWND trigger, Id draftToKeep = 0) {
    Menu menu;
    menu.add(signIn,L"Google로 로그인…");
    menu.add(naverAccount,L"네이버 메일 연결…");
    menu.add(serverAccount,L"IMAP / POP3 / SMTP 직접 설정…");
    switch (menu.show(a.window,trigger,a.core,{{signIn,ToolIcon::mailAccount},
            {naverAccount,ToolIcon::mailInbox},{serverAccount,ToolIcon::hierarchy}})) {
    case signIn: sign_in(a,draftToKeep); break;
    case naverAccount: setup_server(a,true,draftToKeep); break;
    case serverAccount: setup_server(a,false,draftToKeep); break;
    }
}
void choose_default_sender(App& a, HWND trigger);
void sync(App& a, bool remote, int limit = 100) {
    if (a.worker.joinable()) return;
    const auto slash = a.folder.find('/');
    std::string account, folder;
    if (slash != a.folder.npos && a.folder.substr(0, slash).find('@') != a.folder.npos) {
        account = a.folder.substr(0, slash);
        folder = a.folder.substr(slash + 1);
    } else if (remote) {
        if (folder_kind(a.folder) == FolderKind::account) {
            const auto accounts = mail_accounts();
            if (std::ranges::find(accounts,a.folder) != accounts.end()) account = a.folder;
        }
        if (account.empty()) account = choose_account(a, a.button(refresh));
        if (account.empty()) {
            if (mail_accounts().empty()) account_setup_menu(a,a.button(refresh));
            return;
        }
    } else {
        const auto accounts = mail_accounts();
        if (accounts.size() == 1) account = accounts.front();
    }
    if (account.empty()) { refresh_folders(a); refresh_rows(a); return; }
    launch(a, L"메일 동기화 중…", [account, folder, limit, database = a.database](std::stop_token stop) {
        Store store(database);
        const auto count = mail_sync(store, account, folder, limit, stop);
        return JobResult{std::to_wstring(count) + L"개 메일 동기화", account + '/' + (folder.empty() ? "INBOX" : folder)};
    });
}
std::wstring safe_filename(std::wstring name,const wchar_t* fallback) {
    name = fs::path(name).filename().wstring();
    for (auto& c : name) if (c < 32 || wcschr(L"<>:\"/\\|?*", c)) c = L'_';
    while (!name.empty() && (name.back() == L'.' || name.back() == L' ')) name.pop_back();
    return name.empty() ? fallback : name;
}

void save_bytes(App& a, std::wstring name, std::string_view bytes, bool eml, bool image = false,HWND owner = nullptr) {
    name = safe_filename(std::move(name),eml ? L"message.eml" : L"attachment");
    const auto extension = fs::path(name).extension().wstring();
    const auto pattern = eml ? std::wstring(L"*.eml") : image && !extension.empty() ? L"*" + extension : L"*.*";
    const ui::SaveFormat format{1, eml ? L"EML 메일" : image ? L"이미지" : L"첨부 파일",pattern.c_str(),
        eml ? L"eml" : image && !extension.empty() ? extension.c_str() + 1 : L""};
    const ui::SaveDialogConfig config{std::span(&format, 1), appName,
        eml ? L"메일 저장" : image ? L"그림으로 저장" : L"첨부 파일 저장"};
    ui::SaveSelection result;
    const auto selected = ui::choose_save_file(owner ? owner : a.window, config, {}, name.c_str(), result);
    if (selected == S_FALSE) return;
    if (FAILED(selected)) throw std::runtime_error("Could not open the save dialog");
    write_file(result.path, bytes, result.replace);
    (void)ui::remember_save_file(config, result);
    SetWindowTextW(a.status, L"저장했습니다.");
}

RECT image_bounds(App& a, IRichEditOle& ole, int index) {
    REOBJECT object{sizeof(object)};
    if (index < 0 || FAILED(ole.GetObject(index,&object,REO_GETOBJ_NO_INTERFACES))) return {};
    POINTL position{};
    SendMessageW(a.body,EM_POSFROMCHAR,reinterpret_cast<WPARAM>(&position),object.cp);
    const auto dpi = a.paper.dpi();
    return {position.x,position.y,position.x + MulDiv(object.sizel.cx,dpi,2540),
        position.y + MulDiv(object.sizel.cy,dpi,2540)};
}

Microsoft::WRL::ComPtr<IRichEditOle> body_ole(HWND body) {
    Microsoft::WRL::ComPtr<IRichEditOle> ole;
    SendMessageW(body,EM_GETOLEINTERFACE,0,reinterpret_cast<LPARAM>(ole.GetAddressOf()));
    return ole;
}

void hide_reading_caret(HWND control) {
    const auto ole = body_ole(control);
    Microsoft::WRL::ComPtr<ITextDocument2> document;
    if (ole && SUCCEEDED(ole.As(&document))) document->SetCaretType(tomNullCaret);
}

bool reading_text_at(HWND control,POINT point) {
    const auto position = SendMessageW(control,EM_CHARFROMPOS,0,reinterpret_cast<LPARAM>(&point));
    if (position < 0) return false;
    const auto ole = body_ole(control);
    Microsoft::WRL::ComPtr<ITextDocument> document;
    if (!ole || FAILED(ole.As(&document))) return false;

    // The hit test returns the nearest insertion point, even in blank space.
    // Check the visible character box on either side of that point.
    for (long index = static_cast<long>(position); index >= 0 && index >= position - 1; --index) {
        Microsoft::WRL::ComPtr<ITextRange> range;
        long character{};
        RECT box{};
        if (document->Range(index,index,&range) == S_OK &&
            range->GetChar(&character) == S_OK && character >= L' ' &&
            range->GetPoint(tomStart | tomClientCoord | TA_TOP | TA_LEFT,&box.left,&box.top) == S_OK &&
            range->GetPoint(tomStart | tomClientCoord | TA_BOTTOM | TA_RIGHT,&box.right,&box.bottom) == S_OK &&
            PtInRect(&box,point)) return true;
    }
    return false;
}

int body_image_at(App& a, POINT point) {
    if (a.renderedImages.empty()) return -1;
    const auto ole = body_ole(a.body);
    if (!ole) return -1;
    const auto count = ole->GetObjectCount();
    for (int i = 0; i < count; ++i) {
        const auto bounds = image_bounds(a,*ole.Get(),i);
        if (PtInRect(&bounds,point)) return i;
    }
    return -1;
}

void copy_body_image(App& a,const PreviewImage& image) {
    const auto data = GlobalAlloc(GMEM_MOVEABLE,image.dib.size());
    if (!data) throw std::runtime_error("이미지를 클립보드에 복사할 수 없습니다.");
    const auto pixels = GlobalLock(data);
    if (!pixels) { GlobalFree(data); throw std::runtime_error("이미지를 클립보드에 복사할 수 없습니다."); }
    std::memcpy(pixels,image.dib.data(),image.dib.size());
    GlobalUnlock(data);
    if (!OpenClipboard(a.window)) { GlobalFree(data); throw std::runtime_error("클립보드를 열 수 없습니다."); }
    const bool copied = EmptyClipboard() && SetClipboardData(CF_DIB,data);
    CloseClipboard();
    if (!copied) { GlobalFree(data); throw std::runtime_error("이미지를 클립보드에 복사할 수 없습니다."); }
    SetWindowTextW(a.status,L"그림을 복사했습니다.");
}

void image_menu(App& a,int index,POINT location) {
    const auto& order = a.renderedImages;
    if (index < 0 || static_cast<size_t>(index) >= order.size() || order[index] >= a.previewImages.items.size()) return;
    const auto imageIndex = order[index];
    const auto generation = a.previewSequence;
    a.selectedImage = index;
    InvalidateRect(a.body,nullptr,FALSE);
    UpdateWindow(a.body);
    ClientToScreen(a.body,&location);
    Menu menu;
    menu.add(copyBodyImage,L"복사");
    menu.add(saveBodyImage,L"그림으로 저장…");
    const auto selected = ui::track_popup_menu(a.core,menu.handle,TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON,
        location.x,location.y,a.window,{{copyBodyImage,ToolIcon::clipboard},{saveBodyImage,ToolIcon::saveAs}},a.body);
    if (generation != a.previewSequence) return;
    const auto& image = a.previewImages.items[imageIndex];
    if (selected == copyBodyImage) copy_body_image(a,image);
    else if (selected == saveBodyImage) {
        const auto message = parse(a.store->raw(a.previewId));
        if (image.partIndex >= message.attachments.size()) throw std::runtime_error("원본 그림을 찾을 수 없습니다.");
        const auto& original = message.attachments[image.partIndex];
        save_bytes(a,image.name.empty() ? L"그림" : image.name,original.data,false,true);
    }
}

void open_document(App& a,int action,std::wstring_view excerpt = {});

std::wstring selected_reply_text(HWND body) {
    CHARRANGE selection{};
    SendMessageW(body,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
    if (selection.cpMax <= selection.cpMin ||
        static_cast<size_t>(selection.cpMax-selection.cpMin) > fw3::maildoc::ReplyExcerpt::capacity) return {};
    const auto ole = body_ole(body);
    Microsoft::WRL::ComPtr<ITextDocument> document;
    Microsoft::WRL::ComPtr<ITextRange> range;
    Microsoft::WRL::ComPtr<ITextRange2> visible;
    if (!ole || FAILED(ole.As(&document)) || FAILED(document->Range(selection.cpMin,selection.cpMax,&range)) ||
        FAILED(range.As(&visible))) return {};
    BSTR raw{};
    if (FAILED(visible->GetText2(tomNoHidden,&raw))) return {};
    const std::unique_ptr<wchar_t,decltype(&SysFreeString)> owned(raw,SysFreeString);
    std::wstring text(raw ? raw : L"",SysStringLen(raw));
    std::erase_if(text,[](wchar_t ch) { return ch==L'\ufffc' || ch==L'\ufff9' || ch==L'\ufffb' || ch==L'\uffff'; });
    std::ranges::replace(text,L'\a',L'\t');
    const auto first = text.find_first_not_of(L" \t\r\n");
    if (first == text.npos || text.size() > fw3::maildoc::ReplyExcerpt::capacity) return {};
    return text.substr(first,text.find_last_not_of(L" \t\r\n")-first+1);
}

bool reply_selection_menu(App& a,LPARAM coordinates) {
    const auto text = selected_reply_text(a.body);
    if (text.empty()) return false;
    POINT at{GET_X_LPARAM(coordinates),GET_Y_LPARAM(coordinates)};
    if (coordinates == -1) {
        CHARRANGE selection{};
        SendMessageW(a.body,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
        SendMessageW(a.body,EM_POSFROMCHAR,reinterpret_cast<WPARAM>(&at),selection.cpMin);
        ClientToScreen(a.body,&at);
    }
    const auto generation = a.previewSequence;
    Menu menu;
    constexpr UINT copy = 1;
    menu.add(copy,L"복사");
    menu.separator();
    menu.add(replyMail,L"선택한 내용에 회신");
    menu.add(replyAll,L"선택한 내용에 전체 회신");
    const auto action = ui::track_popup_menu(a.paper,menu.handle,TPM_RIGHTBUTTON,at.x,at.y,a.window,
        {{copy,ToolIcon::clipboard},{replyMail,ToolIcon::mailReply},{replyAll,ToolIcon::mailReplyAll}},a.body);
    if (generation == a.previewSequence) {
        if (action == copy) SendMessageW(a.body,WM_COPY,0,0);
        if (action == replyMail || action == replyAll) open_document(a,action,text);
    }
    return true;
}

LRESULT CALLBACK reading_text_proc(HWND body,UINT message,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data) {
    auto& a = *reinterpret_cast<App*>(data);
    if (message == WM_NCDESTROY) RemoveWindowSubclass(body,reading_text_proc,id);
    const bool mainBody = body == a.body;
    try {
        if (mainBody && message == WM_CONTEXTMENU && reply_selection_menu(a,lp)) return 0;
        if (mainBody && message == WM_MOUSEWHEEL && !a.renderedImages.empty() &&
            !(GET_KEYSTATE_WPARAM(wp) & (MK_CONTROL | MK_SHIFT))) {
            UINT lines = 3;
            SystemParametersInfoW(SPI_GETWHEELSCROLLLINES,0,&lines,0);
            if (!lines) {
                a.bodyWheelRemainder = 0;
                return 0;
            }

            SCROLLINFO range{sizeof(range),SIF_RANGE | SIF_PAGE | SIF_POS};
            if (!GetScrollInfo(body,SB_VERT,&range)) return 0;
            const auto last = std::int64_t(range.nMax) - std::max<std::int64_t>(0,std::int64_t(range.nPage) - 1);
            if (last <= range.nMin) {
                a.bodyWheelRemainder = 0;
                return 0;
            }

            // A RichEdit line can include a full-height OLE image. Use the normal
            // text line height as the wheel unit throughout a mixed-content body.
            const auto step = lines == WHEEL_PAGESCROLL ? std::int64_t(range.nPage) :
                std::int64_t(lines) * a.paper.px(a.paper.body_text_size() + 4);
            const auto movement = a.bodyWheelRemainder + step * GET_WHEEL_DELTA_WPARAM(wp);
            a.bodyWheelRemainder = static_cast<int>(movement % WHEEL_DELTA);
            const auto y = static_cast<LONG>(std::clamp<std::int64_t>(range.nPos - movement / WHEEL_DELTA,range.nMin,last));
            if (y != range.nPos) {
                POINT target{};
                SendMessageW(body,EM_GETSCROLLPOS,0,reinterpret_cast<LPARAM>(&target));
                target.y = y;
                SendMessageW(body,EM_SETSCROLLPOS,0,reinterpret_cast<LPARAM>(&target));
            }
            if ((y == range.nMin && movement > 0) || (y == last && movement < 0))
                a.bodyWheelRemainder = 0;
            return 0;
        }
        if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK ||
            message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK) {
            const auto button = message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK ? MK_LBUTTON : MK_RBUTTON;
            a.ignoredReadButtons &= ~static_cast<unsigned>(button);
            const POINT location{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            if (mainBody && body_image_at(a,location) >= 0) return 0;
            if (mainBody && button == MK_RBUTTON) {
                CHARRANGE selected{};
                SendMessageW(body,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selected));
                if (selected.cpMax > selected.cpMin) {
                    const auto at = SendMessageW(body,EM_CHARFROMPOS,0,reinterpret_cast<LPARAM>(&location));
                    if (at >= selected.cpMin && at < selected.cpMax) return 0;
                }
            }
            if (!reading_text_at(body,location)) {
                a.ignoredReadButtons |= button;
                return 0;
            }
        }
        if (message == WM_LBUTTONUP || message == WM_RBUTTONUP) {
            const auto button = message == WM_LBUTTONUP ? MK_LBUTTON : MK_RBUTTON;
            if (a.ignoredReadButtons & button) {
                a.ignoredReadButtons &= ~static_cast<unsigned>(button);
                return 0;
            }
            if (mainBody && !a.previewImages.items.empty()) {
                const POINT location{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
                if (const auto image = body_image_at(a,location); image >= 0) { image_menu(a,image,location); return 0; }
                if (a.selectedImage >= 0) {
                    a.selectedImage = -1;
                    InvalidateRect(body,nullptr,FALSE);
                }
            }
            if (mainBody && message == WM_RBUTTONUP) {
                POINT at{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
                ClientToScreen(body,&at);
                if (reply_selection_menu(a,MAKELPARAM(at.x,at.y))) return 0;
            }
        }
        const auto result = DefSubclassProc(body,message,wp,lp);
        if (mainBody && message == WM_PAINT && a.selectedImage >= 0) {
            const auto ole = body_ole(body);
            if (!ole) return result;
            auto bounds = image_bounds(a,*ole.Get(),a.selectedImage);
            if (IsRectEmpty(&bounds)) return result;
            const int gap = a.paper.px(ui::space::xs);
            InflateRect(&bounds,gap,gap);
            RECT area{};
            GetClientRect(body,&area);
            if (const auto dc = GetDC(body)) {
                IntersectClipRect(dc,area.left,area.top,area.right,area.bottom);
                if (const auto pen = CreatePen(PS_DOT,1,a.paper.colors().muted)) {
                    const auto oldPen = SelectObject(dc,pen);
                    const auto brush = SelectObject(dc,GetStockObject(NULL_BRUSH));
                    SetBkMode(dc,TRANSPARENT);
                    Rectangle(dc,bounds.left,bounds.top,bounds.right,bounds.bottom);
                    SelectObject(dc,brush);
                    SelectObject(dc,oldPen);
                    DeleteObject(pen);
                }
                ReleaseDC(body,dc);
            }
        }
        return result;
    } catch (const std::exception& error) {
        error_box(a.window,error);
        return 0;
    }
}
void export_eml(App& a) {
    const auto* item = a.selected();
    if (item) save_bytes(a, wide(item->subject.empty() ? "message.eml" : item->subject + ".eml"), a.store->raw(item->id), true);
}

void execute_attachment(HWND owner,std::wstring name,std::string_view bytes) {
    const auto root = fs::temp_directory_path() / L"FW3 MailClient Attachments";
    fs::create_directories(root);
    const auto folder = root / wide(random_hex(16));
    if (!fs::create_directory(folder)) throw std::runtime_error("첨부 파일 임시 폴더를 만들 수 없습니다.");
    const auto file = folder / safe_filename(std::move(name),L"attachment");
    try {
        write_file(file,bytes);
        Microsoft::WRL::ComPtr<IAttachmentExecute> service;
        auto result = CoCreateInstance(CLSID_AttachmentServices,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&service));
        if (SUCCEEDED(result)) result = service->SetLocalPath(file.c_str());
        if (SUCCEEDED(result)) result = service->Execute(owner,nullptr,nullptr);
        if (SUCCEEDED(result)) return;
        if (result != HRESULT_FROM_WIN32(ERROR_CANCELLED))
            throw std::runtime_error("연결된 앱으로 첨부 파일을 열 수 없습니다.");
    } catch (...) {
        DeleteFileW(file.c_str());
        RemoveDirectoryW(folder.c_str());
        throw;
    }
    DeleteFileW(file.c_str());
    RemoveDirectoryW(folder.c_str());
}

void file_history_window(App& a) {
    std::vector<fs::path> stores{a.database};
    for (auto& path : connected_store_paths())
        if (std::ranges::none_of(stores,[&](const auto& active) { return same_store_path(path,active); }))
            stores.push_back(std::move(path));
    show_file_history(a.window,a.theme,std::move(stores),[&a](HWND owner,const fs::path& path,
                       const HistoryFile& file,HistoryAction action) {
        if (action == HistoryAction::openMail) {
            const std::wstring args[]{L"--store",path.native(),L"--read",std::to_wstring(file.id)};
            if (!fw3::app::launch(fw3::app::executable(),args)) throw std::runtime_error("메일 읽기 창을 열 수 없습니다.");
            return;
        }
        Store store(path,true);
        const auto message = parse(store.raw(file.id));
        if (file.part >= message.attachments.size() || message.attachments[file.part].name != file.name)
            throw std::runtime_error("첨부 파일이 변경되었습니다. 파일 이력을 새로 고치세요.");
        const auto& bytes = message.attachments[file.part].data;
        if (action == HistoryAction::openFile) execute_attachment(owner,wide(file.name),bytes);
        else save_bytes(a,wide(file.name),bytes,false,false,owner);
    });
}

void use_attachment(App& a,bool open) {
    const auto selected = SendMessageW(a.attachmentFiles,LB_GETCURSEL,0,0);
    if (!a.previewId || selected < 0 || static_cast<size_t>(selected) >= a.previewImages.attachments.size()) return;
    const auto& attachment = a.previewImages.attachments[selected];
    const auto message = parse(a.store->raw(a.previewId));
    if (attachment.index >= message.attachments.size()) throw std::runtime_error("첨부 파일을 찾을 수 없습니다.");
    const auto& bytes = message.attachments[attachment.index].data;
    if (open) execute_attachment(a.window,attachment.name,bytes);
    else save_bytes(a,attachment.name,bytes,false);
}

void attachment_menu(App& a,LPARAM coordinates) {
    if (!a.previewId || a.previewImages.attachments.empty()) return;
    POINT where{};
    int selected{};
    RECT bounds{};
    if (coordinates == -1) {
        selected = static_cast<int>(SendMessageW(a.attachmentFiles,LB_GETCURSEL,0,0));
        if (selected < 0 || SendMessageW(a.attachmentFiles,LB_GETITEMRECT,selected,reinterpret_cast<LPARAM>(&bounds)) == LB_ERR)
            return;
        where = {bounds.left,bounds.bottom};
        ClientToScreen(a.attachmentFiles,&where);
    } else {
        where = {GET_X_LPARAM(coordinates),GET_Y_LPARAM(coordinates)};
        auto local = where;
        ScreenToClient(a.attachmentFiles,&local);
        const auto hit = SendMessageW(a.attachmentFiles,LB_ITEMFROMPOINT,0,MAKELPARAM(local.x,local.y));
        if (HIWORD(hit)) return;
        selected = LOWORD(hit);
        if (SendMessageW(a.attachmentFiles,LB_GETITEMRECT,selected,reinterpret_cast<LPARAM>(&bounds)) == LB_ERR ||
            !PtInRect(&bounds,local)) return;
    }
    SendMessageW(a.attachmentFiles,LB_SETCURSEL,selected,0);
    Menu menu;
    menu.add(openAttachment,L"열기");
    menu.add(saveAttachment,L"저장");
    switch (ui::track_popup_menu(a.paper,menu.handle,TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON,
            where.x,where.y,a.window,{{openAttachment,ToolIcon::folder},{saveAttachment,ToolIcon::save}},a.attachmentFiles)) {
    case openAttachment: use_attachment(a,true); break;
    case saveAttachment: use_attachment(a,false); break;
    }
}

void open_document(App& a,int action,std::wstring_view excerpt) {
    const auto* row = a.selected();
    if ((!row && action != composeMail) || (!excerpt.empty() && (!row || row->id != a.previewId))) return;
    const bool isDraft = row && row->account.empty() && row->folder == drafts;
    if (action == openReadWindow || (action == openMessage && !isDraft && !a.reader)) {
        const std::wstring args[]{L"--store",a.database.native(),L"--read",std::to_wstring(row->id),wide(a.folder)};
        if (!fw3::app::launch(fw3::app::executable(),args)) throw std::runtime_error("메일 읽기 창을 열 수 없습니다.");
        return;
    }
    std::vector<std::wstring> args{L"--mail"};
    if (action == composeMail) args.push_back(L"new");
    else {
        const auto mode = action == replyMail ? L"reply" : action == replyAll ? L"all"
            : action == forwardMail ? L"forward" : isDraft ? L"edit" : L"copy";
        args.insert(args.end(), {mode, std::to_wstring(row->id)});
    }
    if (!a.database.empty()) args.insert(args.end(), {L"--store", a.database.native()});
    const auto editor = fw3::app::find(L"FW3DocumentEdit.exe");
    if (!excerpt.empty()) {
        using fw3::maildoc::ReplyExcerpt;
        SECURITY_ATTRIBUTES attributes{sizeof(attributes),nullptr,TRUE};
        const std::unique_ptr<void,decltype(&CloseHandle)> mapping(
            CreateFileMappingW(INVALID_HANDLE_VALUE,&attributes,PAGE_READWRITE,0,sizeof(ReplyExcerpt),nullptr),CloseHandle);
        const std::unique_ptr<void,decltype(&UnmapViewOfFile)> view(mapping ?
            MapViewOfFile(mapping.get(),FILE_MAP_WRITE,0,0,sizeof(ReplyExcerpt)) : nullptr,UnmapViewOfFile);
        if (!view || excerpt.size() > ReplyExcerpt::capacity) throw std::runtime_error("회신에 인용할 내용을 전달하지 못했습니다.");
        auto& data = *static_cast<ReplyExcerpt*>(view.get());
        data.length = static_cast<std::uint32_t>(excerpt.size());
        std::ranges::copy(excerpt,data.text);
        args.insert(args.end(),{L"--quote-handle",std::to_wstring(reinterpret_cast<ULONG_PTR>(mapping.get()))});
        if (fw3::app::launch(editor,args,mapping.get())) return;
    } else if (fw3::app::launch(editor,args)) return;
    throw std::runtime_error("FW3 Document Edit를 설치한 뒤 메일을 여세요.");
}

void send_draft(App& a) {
    const auto* row = a.selected();
    if (!row || row->folder != drafts || !row->account.empty() || a.worker.joinable()) return;
    const auto id = row->id;
    if (a.store->has_accepted_send(id)) {
        launch(a,L"보낸 편지함을 복구하는 중…",[id,database = a.database](std::stop_token) {
            Store store(database);
            if (!store.recover_accepted_send(id))
                throw std::runtime_error("확인된 발송 기록이 없습니다. 서버의 보낸 편지함을 확인하세요.");
            return JobResult{L"보낸 편지함에 메일을 복구했습니다.",std::string(sent),id};
        });
        return;
    }
    const auto raw = a.store->raw(id);
    const auto message = parse(raw, false);
    const auto saved = recipients(message.from);
    const auto sender = saved.size() == 1 ? saved.front() : mail_default_sender();
    const auto accounts = mail_accounts();
    if (!sender.empty() && std::ranges::none_of(accounts,[&](const auto& address) {
        return _stricmp(address.c_str(),sender.c_str()) == 0;
    }))
        throw std::runtime_error("초안을 편집해 연결된 발신 계정을 선택하세요.");
    if (sender.empty()) {
        if (accounts.empty()) account_setup_menu(a,a.button(sendDraft),row->id);
        else choose_default_sender(a, a.button(sendDraft));
        return;
    }
    const auto to = recipients(message.to);
    const auto cc = recipients(message.cc);
    const auto bcc = recipients(message.bcc);
    if (to.empty() && cc.empty() && bcc.empty()) throw std::runtime_error("받는 사람을 입력하세요.");
    auto caption = L"이 초안을 보내시겠습니까?\r\n\r\n" + wide(message.subject);
    caption += L"\r\n보낸 사람  " + wide(sender);
    if (!message.to.empty()) caption += L"\r\n" + wide(message.to);
    if (MessageBoxW(a.window, caption.c_str(), appName, MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES) return;
    const auto revision = sha256(raw);
    launch(a, L"메일을 보내는 중…", [id, sender, revision, database = a.database](std::stop_token stop) {
        Store store(database);
        send_mail(store, sender, id, stop, revision);
        return JobResult{L"메일을 보냈습니다.", std::string(sent), id};
    });
}
void run_action(App& a, std::string operation, bool value = true) {
    const auto* row = a.selected();
    if (!row) return;
    const auto id = row->id;
    if (row->account.empty()) {
        change_mail(*a.store, id, operation, value);
        refresh_rows(a, id);
    } else {
        launch(a, L"메일 변경 사항 적용 중…", [id, value, operation = std::move(operation), database = a.database](std::stop_token stop) {
            Store store(database);
            change_mail(store, id, operation, value, stop);
            return JobResult{L"변경 사항을 적용했습니다."};
        });
    }
}
void message_menu(App& a, const POINT* context = nullptr) {
    const auto* row = a.selected();
    if (!row) return;
    const auto id = row->id;
    const bool unread = row->unread, local = row->account.empty();
    Menu menu;
    menu.add(openReadWindow, L"별도 창에서 읽기");
    menu.add(editDraft,row->folder == drafts && local ? L"초안 편집" : L"편집용 초안 열기");
    menu.add(replyAll, L"전체 회신");
    menu.add(readMail, unread ? L"읽음으로 표시" : L"읽지 않음으로 표시");
    menu.separator();
    menu.add(moveMail,local ? L"폴더로 이동…" : L"기본 메일함에 복사…");
    menu.add(archiveMail, L"보관");
    menu.add(trashMail, L"휴지통으로 이동");
    menu.add(exportMail, L"EML로 내보내기…");
    const std::initializer_list<ui::MenuIcon> icons{
        {openReadWindow,ToolIcon::explorer},{editDraft,ToolIcon::mailDraft},{replyAll,ToolIcon::mailReplyAll},
        {readMail,unread ? ToolIcon::mailRead : ToolIcon::mailUnread},
        {moveMail,ToolIcon::folder},{archiveMail,ToolIcon::archive},{trashMail,ToolIcon::remove},
        {exportMail,ToolIcon::exportFile}};
    const auto selected = context ? ui::track_popup_menu(a.core,menu.handle,TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON,
        context->x,context->y,a.window,icons,a.list) : menu.show(a.window,a.button(messageMenu),a.core,icons);
    switch (selected) {
    case openReadWindow: case editDraft: open_document(a, selected); break;
    case replyAll: open_document(a, replyAll); break;
    case readMail: run_action(a, "unread", !unread); break;
    case archiveMail: run_action(a, "archive"); break;
    case trashMail: run_action(a, "trash"); break;
    case exportMail: export_eml(a); break;
    case moveMail: {
        Menu destinations;
        std::vector<std::string> folders;
        for (const auto& candidate : a.store->folders()) {
            if (folders.size() == 10000) break;
            const auto root = std::string_view(candidate).substr(0,candidate.find('/'));
            if (candidate == a.folder || candidate == localRoot ||
                (!local && !own_folder(candidate)) || root.find('@') != root.npos || !visible_folder(candidate)) continue;
            const auto label = default_folder(candidate) ? folder_label(localRoot) + L"/" + folder_label(candidate) :
                display_folder(a,candidate);
            destinations.add(folderChoice + static_cast<UINT>(folders.size()),label);
            folders.push_back(candidate);
        }
        if (folders.empty()) {
            MessageBoxW(a.window,L"기본 메일함을 마우스 오른쪽 버튼으로 클릭해 대상 폴더를 먼저 추가하세요.",
                        appName,MB_OK | MB_ICONINFORMATION);
            break;
        }
        const auto to = destinations.show(a.window, a.button(messageMenu), a.core);
        if (to >= folderChoice && to - folderChoice < folders.size()) {
            if (local) {
                a.store->move(id,folders[to - folderChoice]);
                refresh_rows(a);
            } else {
                a.store->copy_to_local(id,folders[to - folderChoice]);
                refresh_rows(a,id);
                SetWindowTextW(a.status,L"기본 메일함에 복사했습니다.");
            }
        }
        break;
    }
    }
}
void choose_default_sender(App& a, HWND trigger) {
    const auto accounts = mail_accounts();
    if (accounts.empty()) { account_setup_menu(a,trigger); return; }
    Menu senders;
    const auto current = mail_default_sender();
    for (size_t i = 0; i < accounts.size() && i < 1000; ++i)
        senders.add(accountChoice + static_cast<UINT>(i), wide(accounts[i]), accounts[i] == current ? MF_CHECKED : 0);
    const auto sender = senders.show(a.window, trigger, a.core);
    if (sender >= accountChoice && sender - accountChoice < accounts.size()) {
        mail_set_default_sender(accounts[sender - accountChoice]);
        SetWindowTextW(a.status, L"기본 발신 계정을 저장했습니다.");
    }
}

void reset_mailbox_view(App& a) {
    KillTimer(a.window,searchTimer);
    a.loading = true;
    SetWindowTextW(a.search,L"");
    KillTimer(a.window,searchTimer);
    a.pages.clear();
    a.messageCount = 0;
    a.listFolder.clear();
    a.previewDocumentId = 0;
    if (a.unreadOnly) {
        a.unreadOnly = false;
        style_list_controls(a);
    }
}

std::unique_ptr<Store> create_store_file(const fs::path& path) {
    auto staging = path;
    staging += L"." + wide(random_hex(8)) + L".tmp";
    write_file(staging,{});
    try {
        { Store creating(staging); }
        if (!MoveFileExW(staging.c_str(),path.c_str(),MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("새 사서함 파일을 만들 수 없습니다. 아직 사용하지 않은 파일 이름을 선택하세요.");
    } catch (...) { DeleteFileW(staging.c_str()); throw; }
    return std::make_unique<Store>(path,true);
}

std::string initial_mailbox_folder(const Store& store) {
    auto folders = store.folders(true);
    std::erase_if(folders,[](const auto& folder) { return !visible_folder(folder); });
    if (folders.empty()) return std::string(inbox);
    const auto priority = [](const std::string& folder) {
        switch (folder_kind(folder)) {
        case FolderKind::inbox: return folder == inbox ? 0 : 1;
        case FolderKind::draft: case FolderKind::trash: return 3;
        default: return 2;
        }
    };
    return *std::ranges::min_element(folders,{},priority);
}

void show_mailbox(App& a, const fs::path& path, std::unique_ptr<Store> replacement,
                  const std::string& folder, bool reloadConnected = false) {
    const auto target = folder.empty() ? initial_mailbox_folder(*replacement) : folder;
    a.store = std::move(replacement);
    a.database = path;
    a.pstLabel = read_pst_label(path);
    reset_mailbox_view(a);
    a.folder = target;
    refresh_folders(a,reloadConnected);
    refresh_rows(a);
    update_cache_status(a);
}

void open_mailbox_folder(App& a, const fs::path& path, const std::string& folder) {
    if (same_store_path(a.database,path)) {
        if (folder.empty()) {
            const auto target = initial_mailbox_folder(*a.store);
            reset_mailbox_view(a);
            load_folder(a,target);
            return;
        }
        a.folder = folder;
        refresh_rows(a);
    }
    else show_mailbox(a,path,std::make_unique<Store>(path,true,250),folder);
}

void prioritize_mailbox(std::vector<fs::path>& paths, const fs::path& active) {
    std::erase_if(paths,[&](const auto& path) { return same_store_path(path,active); });
    paths.insert(paths.begin(),active);
}

class MailboxSettingsLock {
public:
    MailboxSettingsLock() : mutex_(CreateMutexW(nullptr,FALSE,L"Local\\FW3.MailClient.ConnectedMailboxes")) {
        if (!mutex_) throw std::runtime_error("사서함 목록을 열 수 없습니다.");
        const auto status = WaitForSingleObject(mutex_,0);
        if (status == WAIT_OBJECT_0 || status == WAIT_ABANDONED) return;
        CloseHandle(mutex_);
        throw std::runtime_error("다른 창에서 사서함 목록을 변경 중입니다. 잠시 후 다시 시도하세요.");
    }
    ~MailboxSettingsLock() { ReleaseMutex(mutex_); CloseHandle(mutex_); }
    MailboxSettingsLock(const MailboxSettingsLock&) = delete;
    MailboxSettingsLock& operator=(const MailboxSettingsLock&) = delete;
private:
    HANDLE mutex_;
};

void change_mailbox(App& a, const fs::path& path, std::unique_ptr<Store> replacement) {
    {
        const MailboxSettingsLock lock;
        auto paths = connected_store_paths();
        prioritize_mailbox(paths,a.primaryDatabase);
        if (std::ranges::none_of(paths,[&](const auto& existing) { return same_store_path(existing,path); }))
            paths.push_back(path);
        save_connected_store_paths(paths);
    }
    if (!same_store_path(a.database,path)) show_mailbox(a,path,std::move(replacement),{},true);
    else refresh_folders(a,true);
    request_contact_scan(a);
}

bool delete_mailbox(App& a, HWND owner, const fs::path& removed) {
    const bool active = same_store_path(a.database,removed);
    const bool primary = same_store_path(a.primaryDatabase,removed);
    const auto attributes = GetFileAttributesW(removed.c_str());
    const auto status = attributes == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_SUCCESS;
    const bool missing = status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
    const auto text = (missing ? L"찾을 수 없는 사서함을 연결 목록에서 제거할까요?\n\n" :
        L"아래 사서함 파일과 그 안의 메일을 영구 삭제할까요?\n\n") + removed.native();
    if (MessageBoxW(owner,text.c_str(),L"FW3 Mail 사서함 삭제",MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES)
        return false;
    if (a.contactsWorker.joinable()) { a.contactsWorker.request_stop(); a.contactsWorker.join(); }
    // Invalidate any completion posted by the worker before cancellation.
    MSG completion{};
    while (PeekMessageW(&completion,a.window,contactsDone,contactsDone,PM_REMOVE)) {}
    while (PeekMessageW(&completion,a.window,contactsStarted,contactsStarted,PM_REMOVE)) {}
    a.contactsCaching = false;
    update_cache_status(a);
    request_contact_scan(a,1000);
    const MailboxSettingsLock lock;
    auto previous = connected_store_paths();
    prioritize_mailbox(previous,a.primaryDatabase);
    auto paths = previous;
    std::erase_if(paths,[&](const auto& path) { return same_store_path(path,removed); });
    fs::path next;
    std::unique_ptr<Store> replacement;
    bool created = false;
    if (active || primary) {
        for (const auto& candidate : paths) {
            try { replacement = std::make_unique<Store>(candidate,true); }
            catch (const std::exception&) { continue; }
            next = candidate;
            break;
        }
        if (!replacement) {
            next = data_directory() / (L"mail-" + wide(random_hex(6)) + L".fw3mail");
            replacement = create_store_file(next);
            created = true;
        }
        if (primary) prioritize_mailbox(paths,next);
    }
    bool saved = false;
    try {
        save_connected_store_paths(paths);
        saved = true;
        if (active) a.store.reset();
        if (!missing) delete_store_file(removed);
    } catch (...) {
        try {
            auto original = a.store ? nullptr : std::make_unique<Store>(removed,true);
            if (saved) save_connected_store_paths(previous);
            if (original) a.store = std::move(original);
        } catch (const std::exception&) {
            if (!a.store) show_mailbox(a,next,std::move(replacement),std::string(inbox),true);
            throw;
        }
        replacement.reset();
        if (created) { try { delete_store_file(next); } catch (const std::exception&) {} }
        throw;
    }
    if (primary) a.primaryDatabase = next;
    if (active) show_mailbox(a,next,std::move(replacement),std::string(inbox),true);
    else refresh_folders(a,true);
    return true;
}

struct MailboxForm {
    App& app;
    ui::DialogAppearance appearance;
    std::vector<fs::path> paths;
};

const fs::path* selected_mailbox(HWND dialog, const MailboxForm& form) {
    const auto index = SendDlgItemMessageW(dialog,IDC_MAILBOX_LIST,CB_GETCURSEL,0,0);
    return index >= 0 && static_cast<size_t>(index) < form.paths.size() ? &form.paths[index] : nullptr;
}

void show_mailbox_selection(HWND dialog, const MailboxForm& form) {
    const auto path = selected_mailbox(dialog,form);
    SetDlgItemTextW(dialog,IDC_MAILBOX_PATH,path ? path->c_str() : L"");
    ui::set_tool_button_enabled(GetDlgItem(dialog,IDC_MAILBOX_DELETE),path != nullptr);
    ui::set_tool_button_enabled(GetDlgItem(dialog,IDC_MAILBOX_ACTIVATE),
                                path && !same_store_path(*path,form.app.database));
}

void fill_mailbox_list(HWND dialog, MailboxForm& form) {
    form.paths = connected_store_paths();
    prioritize_mailbox(form.paths,form.app.primaryDatabase);
    const auto list = GetDlgItem(dialog,IDC_MAILBOX_LIST);
    SendMessageW(list,CB_RESETCONTENT,0,0);
    for (const auto& path : form.paths) {
        auto label = path.filename().native();
        if (same_store_path(path,form.app.database)) label += L"  (사용 중)";
        SendMessageW(list,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
    }
    SendMessageW(list,CB_SETCURSEL,0,0);
    show_mailbox_selection(dialog,form);
}

void layout_mailbox_actions(HWND dialog, const ui::Context& core) {
    RECT bounds{};
    GetClientRect(dialog,&bounds);
    bounds.left += core.px(ui::space::lg);
    bounds.right -= core.px(ui::space::lg);
    bounds.bottom -= core.px(ui::space::lg);
    const HWND leading[]{GetDlgItem(dialog,IDC_MAILBOX_ATTACH),GetDlgItem(dialog,IDC_MAILBOX_CREATE)};
    const HWND trailing[]{GetDlgItem(dialog,IDC_MAILBOX_ACTIVATE),GetDlgItem(dialog,IDC_MAILBOX_DELETE),
                          GetDlgItem(dialog,IDCANCEL)};
    ui::layout_dialog_actions(core,bounds,leading,trailing);
}

INT_PTR CALLBACK mailbox_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    constexpr UINT updateLayout = WM_APP + 10;
    auto* form = reinterpret_cast<MailboxForm*>(GetWindowLongPtrW(dialog,DWLP_USER));
    if (message == WM_INITDIALOG) {
        form = reinterpret_cast<MailboxForm*>(lp);
        SetWindowLongPtrW(dialog,DWLP_USER,reinterpret_cast<LONG_PTR>(form));
        form->appearance.apply(dialog,GetDpiForWindow(dialog));
        const auto& core = form->appearance.core;
        ui::style_dialog_label(GetDlgItem(dialog,IDC_MAILBOX_LABEL),core,ToolIcon::database);
        ui::style_dialog_field(GetDlgItem(dialog,IDC_MAILBOX_PATH),core);
        for (const auto& [id,icon] : {ui::MenuIcon{IDC_MAILBOX_ATTACH,ToolIcon::folder},
             ui::MenuIcon{IDC_MAILBOX_CREATE,ToolIcon::newFile},ui::MenuIcon{IDC_MAILBOX_DELETE,ToolIcon::remove},
             ui::MenuIcon{IDC_MAILBOX_ACTIVATE,ToolIcon::apply},
             ui::MenuIcon{IDCANCEL,ToolIcon::close}}) {
            const auto button = GetDlgItem(dialog,id);
            (void)ui::style_tool_button(button,core,icon);
        }
        layout_mailbox_actions(dialog,core);
        try { fill_mailbox_list(dialog,*form); }
        catch (const std::exception& error) { error_box(dialog,error); EndDialog(dialog,IDCANCEL); }
        return TRUE;
    }
    if (!form) return FALSE;
    if (message == WM_DPICHANGED) PostMessageW(dialog,updateLayout,0,0);
    if (message == updateLayout) { layout_mailbox_actions(dialog,form->appearance.core); return TRUE; }
    if (message != WM_COMMAND) return FALSE;
    const auto id = LOWORD(wp);
    auto& a = form->app;
    try {
        if (id == IDCANCEL || id == IDOK) { EndDialog(dialog,IDCANCEL); return TRUE; }
        if (id == IDC_MAILBOX_LIST && HIWORD(wp) == CBN_SELCHANGE) {
            show_mailbox_selection(dialog,*form);
            return TRUE;
        }
        if (id == IDC_MAILBOX_ATTACH) {
            auto path = pick_file(dialog,mailboxGuid,L"사서함 파일 연결",L"FW3 Mail 사서함",L"*.fw3mail");
            if (!path.empty()) {
                path = fs::canonical(path);
                if (_wcsicmp(path.extension().c_str(),L".fw3mail"))
                    throw std::runtime_error("확장자가 .fw3mail인 사서함 파일을 선택하세요.");
                auto replacement = std::make_unique<Store>(path,true);
                change_mailbox(a,path,std::move(replacement));
                fill_mailbox_list(dialog,*form);
            }
        } else if (id == IDC_MAILBOX_CREATE) {
            constexpr ui::SaveFormat types[]{{1,L"FW3 Mail 사서함",L"*.fw3mail",L"fw3mail"}};
            const ui::SaveDialogConfig config{types,appName,L"사서함 파일 생성"};
            ui::SaveSelection selection;
            const auto choice = ui::choose_save_file(dialog,config,a.database.parent_path(),L"새 사서함.fw3mail",selection);
            if (FAILED(choice)) throw std::runtime_error("사서함 저장 대화상자를 열 수 없습니다.");
            if (choice == S_OK) {
                auto path = fs::absolute(selection.path).lexically_normal();
                auto replacement = create_store_file(path);
                change_mailbox(a,path,std::move(replacement));
                fill_mailbox_list(dialog,*form);
            }
        } else if (id == IDC_MAILBOX_ACTIVATE) {
            if (const auto path = selected_mailbox(dialog,*form); path && !same_store_path(a.database,*path)) {
                show_mailbox(a,*path,std::make_unique<Store>(*path,true),{},true);
                fill_mailbox_list(dialog,*form);
            }
        } else if (id == IDC_MAILBOX_DELETE) {
            if (const auto path = selected_mailbox(dialog,*form); path && delete_mailbox(a,dialog,*path))
                fill_mailbox_list(dialog,*form);
        }
        else return FALSE;
    } catch (const std::exception& error) { error_box(dialog,error); }
    return TRUE;
}

void settings_menu(App& a) {
    Menu menu;
    menu.add(manageStore,L"사서함 파일 관리…",a.worker.joinable() ? MF_GRAYED : 0);
    menu.add(importMail,L"메일 가져오기…",a.worker.joinable() ? MF_GRAYED : 0);
    menu.add(scanData,L"데이터 스캔…",a.worker.joinable() ? MF_GRAYED : 0);
    menu.separator();
    menu.add(signIn, a.signingIn ? L"Google 로그인 취소" : L"Google로 로그인…",
        a.worker.joinable() && !a.signingIn ? MF_GRAYED : 0);
    menu.add(configureGoogle, L"Google OAuth 인증 정보 가져오기…", a.worker.joinable() ? MF_GRAYED : 0);
    menu.add(naverAccount, L"네이버 메일 연결…", a.worker.joinable() ? MF_GRAYED : 0);
    menu.add(serverAccount, L"IMAP / POP3 / SMTP 직접 설정…", a.worker.joinable() ? MF_GRAYED : 0);
    menu.add(defaultSender, L"기본 발신 계정…", a.worker.joinable() ? MF_GRAYED : 0);
    menu.separator();
    menu.add(themeLight, L"밝은 테마", a.theme == ui::Theme::light ? MF_CHECKED : 0);
    menu.add(themeDark, L"어두운 테마", a.theme == ui::Theme::dark ? MF_CHECKED : 0);
    const auto selected = menu.show(a.window, a.button(settings), a.core,{
        {manageStore,ToolIcon::database},{importMail,ToolIcon::folder},{scanData,ToolIcon::search},
        {signIn,ToolIcon::mailAccount},{configureGoogle,ToolIcon::files},
        {naverAccount,ToolIcon::mailInbox},{serverAccount,ToolIcon::hierarchy},{defaultSender,ToolIcon::mailSend},
        {themeLight,ToolIcon::theme},{themeDark,ToolIcon::theme}});
    switch (selected) {
    case manageStore: {
        MailboxForm form{a,ui::DialogAppearance(a.theme)};
        if (DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_MAILBOX_FILES),a.window,mailbox_proc,
            reinterpret_cast<LPARAM>(&form)) == -1) throw std::runtime_error("사서함 파일 관리 창을 열 수 없습니다.");
        break;
    }
    case importMail:
        import_file(a, pick_file(a.window, openGuid, L"메일 가져오기", L"FW3 Mail, EML, Outlook MSG", L"*.fw3mail;*.eml;*.msg"));
        break;
    case scanData:
        launch(a,L"데이터 스캔 중…", [database = a.database](std::stop_token stop) {
            try {
                Store store(database);
                const auto count = store.rebuild_search(stop);
                if (stop.stop_requested()) return JobResult{L"데이터 스캔을 취소했습니다."};
                return JobResult{L"검색 데이터 구축 완료 · " + std::to_wstring(count) + L"개 메일"};
            } catch (const std::exception&) {
                if (stop.stop_requested()) return JobResult{L"데이터 스캔을 취소했습니다."};
                throw;
            }
        },true);
        break;
    case signIn: sign_in(a); break;
    case configureGoogle:
        if (configure_google(a)) SetWindowTextW(a.status, L"Google OAuth 인증 정보를 저장했습니다.");
        break;
    case naverAccount: setup_server(a,true); break;
    case serverAccount: setup_server(a,false); break;
    case defaultSender: choose_default_sender(a, a.button(settings)); break;
    case themeLight:
    case themeDark: {
        a.theme = selected == themeDark ? ui::Theme::dark : ui::Theme::light;
        (void)ui::write_theme(appName, a.theme);
        appearance(a, GetDpiForWindow(a.window));
        break;
    }
    }
}

void sync_menu(App& a) {
    Menu menu;
    if (a.worker.joinable()) {
        menu.add(cancelJob,L"작업 취소");
    } else {
        menu.add(syncAccount,L"최근 메일 동기화");
        menu.add(syncAll,L"폴더의 모든 메일 동기화");
    }
    switch (menu.show(a.window,a.button(refresh),a.core,{{syncAccount,ToolIcon::refresh},
                         {syncAll,ToolIcon::archive},{cancelJob,ToolIcon::stop}})) {
    case syncAccount: sync(a,true); break;
    case syncAll: sync(a,true,0); break;
    case cancelJob: a.worker.request_stop(); break;
    }
}

void create_main_controls(App& a) {
    for (size_t i = 0; i < std::size(tools); ++i) {
        const auto& tool = tools[i];
        a.buttons[i] = child(a.window, WC_BUTTONW, tool.name, WS_TABSTOP, tool.command);
        ui::add_tooltip(a.buttons[i],tool.command == replyAll ? L"전체 회신 (Ctrl+Shift+R)" : tool.name);
    }
    a.search = child(a.window, WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL, searchField);
    SendMessageW(a.search, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(L"이 폴더 검색"));
    a.folders = child(a.window, WC_TREEVIEWW, L"메일함", WS_TABSTOP | TVS_HASBUTTONS | TVS_LINESATROOT |
                      TVS_FULLROWSELECT | TVS_SHOWSELALWAYS | TVS_NOHSCROLL | TVS_EDITLABELS, foldersView);
    a.allFilter = child(a.window,WC_BUTTONW,L"전체",WS_TABSTOP,showAll);
    a.unreadFilter = child(a.window,WC_BUTTONW,L"읽지 않음",WS_TABSTOP,showUnread);
    a.dateOrder = child(a.window,WC_BUTTONW,L"날짜",WS_TABSTOP,sortMessages);
    a.direction = child(a.window,WC_BUTTONW,L"최신 메일부터",WS_TABSTOP,sortDirection);
    ui::add_tooltip(a.allFilter,L"현재 폴더의 모든 메일");
    ui::add_tooltip(a.unreadFilter,L"읽지 않은 메일만 표시");
    ui::add_tooltip(a.dateOrder,L"날짜 정렬");
    ui::add_tooltip(a.direction,L"최신 메일부터");
    a.ascending = ui::read_setting(appName,L"MailDateAscending",0) != 0;
    a.order = static_cast<SummaryOrder>(std::min<DWORD>(ui::read_setting(appName,L"MailSortOrder",0),2));
    a.list = a.messageList.create(a.window,a.core,listView,[&a](int index) -> const MessageListRow* {
        const auto* item = a.view_row(index);
        return item ? &item->display : nullptr;
    });
    if (!a.list) throw std::runtime_error("메일 목록을 열 수 없습니다.");
}

void create(App& a) {
    if (!a.reader) create_main_controls(a);
    a.subject = child(a.window, WC_STATICW, L"", SS_NOPREFIX | SS_ENDELLIPSIS | SS_CENTERIMAGE);
    a.richEdit = LoadLibraryExW(L"msftedit.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!a.richEdit) throw std::runtime_error("메일 미리보기를 초기화할 수 없습니다.");
    a.metadata = child(a.window,MSFTEDIT_CLASS,L"",ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY);
    SendMessageW(a.metadata,EM_SETMARGINS,EC_LEFTMARGIN | EC_RIGHTMARGIN,0);
    SendMessageW(a.metadata,EM_SETEVENTMASK,0,ENM_LINK);
    hide_reading_caret(a.metadata);
    SetWindowSubclass(a.metadata,reading_text_proc,1,reinterpret_cast<DWORD_PTR>(&a));
    a.previewDate = child(a.window,WC_STATICW,L"",SS_NOPREFIX);
    a.expandMetadata = child(a.window,WC_BUTTONW,L"펼치기",WS_TABSTOP,toggleRecipients);
    ui::add_tooltip(a.expandMetadata,L"주소 목록 펼치기");
    a.openSelected = child(a.window, WC_BUTTONW, L"메일 열기", WS_TABSTOP, openMessage);
    a.readingReply = child(a.window,WC_BUTTONW,L"메일 회신",WS_TABSTOP,previewReply);
    a.readingReplyAll = child(a.window,WC_BUTTONW,L"전체 회신",WS_TABSTOP,replyAll);
    a.readingForward = child(a.window,WC_BUTTONW,L"메일 전달",WS_TABSTOP,previewForward);
    a.attachmentFiles = child(a.window,WC_LISTBOXW,L"첨부 파일",
        WS_TABSTOP | WS_HSCROLL | LBS_MULTICOLUMN | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_HASSTRINGS | LBS_OWNERDRAWFIXED,
        attachmentList);
    ui::add_tooltip(a.openSelected,L"별도 창에서 메일 읽기");
    ui::add_tooltip(a.readingReply,L"Document Edit에서 회신 작성");
    ui::add_tooltip(a.readingReplyAll,L"전체 회신 (Ctrl+Shift+R)");
    ui::add_tooltip(a.readingForward,L"Document Edit에서 전달 작성");
    a.body = child(a.window,MSFTEDIT_CLASS,L"",WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL |
                   ES_READONLY | ES_DISABLENOSCROLL,previewBody);
    SendMessageW(a.body,EM_SETEVENTMASK,0,ENM_LINK);
    SendMessageW(a.body,EM_SETEDITSTYLE,SES_NOFOCUSLINKNOTIFY,SES_NOFOCUSLINKNOTIFY);
    hide_reading_caret(a.body);
    SetWindowSubclass(a.body,reading_text_proc,1,reinterpret_cast<DWORD_PTR>(&a));
    if (a.reader) {
        appearance(a,GetDpiForWindow(a.window));
        selection(a);
        return;
    }
    a.status = child(a.window, WC_STATICW, L"", SS_NOPREFIX | SS_ENDELLIPSIS | SS_CENTERIMAGE);
    a.cacheStatus = child(a.window,WC_STATICW,L"",SS_OWNERDRAW);
    a.clockStatus = child(a.window,WC_STATICW,L"",SS_NOPREFIX | SS_CENTERIMAGE | SS_RIGHT);
    a.preferredLeft = static_cast<int>(std::clamp(ui::read_setting(appName,L"NavigationWidth",190),128ul,4000ul));
    a.preferredRight = static_cast<int>(std::clamp(ui::read_setting(appName,L"ReadingWidth",450),224ul,7000ul));
    a.preferredSearch = static_cast<int>(std::clamp(ui::read_setting(appName,L"SearchWidth",166),116ul,640ul));
    a.toolbar.attach(a.window, a.core, L"FW3 MailClient\\Toolbar");
    appearance(a, GetDpiForWindow(a.window));
    refresh_folders(a);
    refresh_rows(a);
    update_status_indicators(a);
    SetTimer(a.window,statusTimer,1000,nullptr);
    request_contact_scan(a,500);
}
LRESULT command(App& a, int id, int notification) {
    switch (id) {
    case refresh: sync_menu(a); break;
    case syncAccount: sync(a, false); break;
    case settings: settings_menu(a); break;
    case showAll: case showUnread:
        if (a.unreadOnly != (id == showUnread)) {
            a.unreadOnly = id == showUnread;
            style_list_controls(a);
            refresh_rows(a);
        }
        break;
    case sortMessages: {
        Menu menu;
        menu.add(1,L"정렬 기준",MF_GRAYED);
        menu.separator();
        menu.add(sortDate,L"날짜",a.order == SummaryOrder::date ? MF_CHECKED : 0);
        menu.add(sortSender,L"보낸 사람",a.order == SummaryOrder::sender ? MF_CHECKED : 0);
        menu.add(sortRecipient,L"받는 사람",a.order == SummaryOrder::recipients ? MF_CHECKED : 0);
        const auto selected = menu.show(a.window,a.dateOrder,a.core,
            {{sortDate,ToolIcon::clock},{sortSender,ToolIcon::mailSend},{sortRecipient,ToolIcon::mailAccount}});
        if (selected >= sortDate && selected <= sortRecipient && a.order != static_cast<SummaryOrder>(selected - sortDate)) {
            a.order = static_cast<SummaryOrder>(selected - sortDate);
            a.ascending = a.order != SummaryOrder::date;
            style_list_controls(a);
            refresh_rows(a);
            ui::write_setting(appName,L"MailSortOrder",static_cast<DWORD>(a.order));
            ui::write_setting(appName,L"MailDateAscending",a.ascending ? 1 : 0);
        }
        break;
    }
    case sortDirection:
        a.ascending = !a.ascending;
        style_list_controls(a);
        refresh_rows(a);
        ui::write_setting(appName,L"MailDateAscending",a.ascending ? 1 : 0);
        break;
    case signIn: sign_in(a); break;
    case serverAccount: setup_server(a,true); break;
    case previewReply: open_document(a,replyMail); break;
    case previewForward: open_document(a,forwardMail); break;
    case attachmentList: if (notification == LBN_DBLCLK) use_attachment(a,true); break;
    case addressBook: (void)ui::show_address_book(a.window,a.theme,false); break;
    case fileHistory: file_history_window(a); break;
    case composeMail: case replyMail: case replyAll: case forwardMail: case openMessage: case openReadWindow: open_document(a,id); break;
    case sendDraft: send_draft(a); break;
    case messageMenu: message_menu(a); break;
    case toggleRecipients:
        expand_recipients(a,!a.recipientsExpanded);
        layout_reading(a);
        if (!a.recipientsExpanded) {
            SendMessageW(a.metadata,EM_SETSEL,0,0);
            SendMessageW(a.metadata,EM_SCROLLCARET,0,0);
        }
        break;
    case searchField:
        if (notification == EN_CHANGE) SetTimer(a.window, searchTimer, 160, nullptr);
        if (notification == EN_SETFOCUS || notification == EN_KILLFOCUS) InvalidateRect(a.window, nullptr, FALSE);
        break;
    }
    return 0;
}
LRESULT notify(App& a, LPARAM lp) {
    const auto* header = reinterpret_cast<const NMHDR*>(lp);
    if ((header->hwndFrom == a.body || header->hwndFrom == a.metadata) && header->code == EN_LINK) {
        const auto& link = *reinterpret_cast<const ENLINK*>(lp);
        if (link.msg != WM_LBUTTONUP) return FALSE;
        quote_link(a,link);
        return TRUE;
    }
    if (header->hwndFrom == a.folders && header->code == NM_CUSTOMDRAW)
        return ui::draw_tree_selection(a.core,*reinterpret_cast<NMTVCUSTOMDRAW*>(lp));
    if (header->hwndFrom == a.folders && header->code == TVN_SELCHANGEDW) {
        const auto* change = reinterpret_cast<const NMTREEVIEWW*>(lp);
        update_tree_icon(a,change->itemNew.hItem,GetFocus() == a.folders);
        if (a.loading) return 0;
        const auto index = change->itemNew.lParam;
        if (index > 0 && static_cast<size_t>(index) <= a.treeFolders.size()) {
            const auto target = a.treeFolders[static_cast<size_t>(index - 1)];
            try { open_mailbox_folder(a,target.first,target.second); }
            catch (...) {
                if (const auto previous = a.folderItems.find({a.database,a.folder}); previous != a.folderItems.end()) {
                    a.loading = true;
                    TreeView_SelectItem(a.folders,previous->second);
                    a.loading = false;
                }
                throw;
            }
        }
        return 0;
    }
    if (header->hwndFrom == a.folders) {
        if (header->code == NM_RCLICK) {
            const auto position = GetMessagePos();
            return folder_context(a,{GET_X_LPARAM(position),GET_Y_LPARAM(position)});
        }
        if (header->code == TVN_KEYDOWN && reinterpret_cast<const NMTVKEYDOWN*>(lp)->wVKey == VK_F2) {
            const auto path = tree_folder(a,TreeView_GetSelection(a.folders));
            if (own_folder(path.second)) { manage_local_folder(a,path,true); return TRUE; }
        }
        if (header->code == NM_SETFOCUS || header->code == NM_KILLFOCUS)
            update_tree_icon(a,TreeView_GetSelection(a.folders),header->code == NM_SETFOCUS);
        const auto pst_database = [&](HTREEITEM node) -> const fs::path* {
            if (!node) return nullptr;
            for (const auto& mailbox : a.mailboxFolders) {
                const auto root = a.folderItems.find({mailbox.path,std::string(pstRoot)});
                if (root != a.folderItems.end() && root->second == node) return &mailbox.path;
            }
            return nullptr;
        };
        if (header->code == NM_DBLCLK) {
            const auto mouse = GetMessagePos();
            TVHITTESTINFO hit{{GET_X_LPARAM(mouse),GET_Y_LPARAM(mouse)}};
            ScreenToClient(a.folders,&hit.pt);
            const auto pst = ui::hit_test_tree(a.folders,hit);
            if ((hit.flags & (TVHT_ONITEMICON | TVHT_ONITEMLABEL)) && pst_database(pst)) {
                TreeView_EditLabel(a.folders,pst);
                return TRUE;
            }
        }
        if (header->code == TVN_BEGINLABELEDITW) {
            const auto& edit = reinterpret_cast<const NMTVDISPINFOW*>(lp)->item;
            if (!pst_database(edit.hItem)) return TRUE;
            SendMessageW(TreeView_GetEditControl(a.folders),EM_SETLIMITTEXT,pstLabelLimit,0);
            return FALSE;
        }
        if (header->code == TVN_ENDLABELEDITW) {
            const auto& edit = reinterpret_cast<const NMTVDISPINFOW*>(lp)->item;
            const auto path = pst_database(edit.hItem);
            if (!path || !edit.pszText) return FALSE;
            const std::wstring_view label(edit.pszText);
            if (label.size() > pstLabelLimit || std::ranges::all_of(label,[](wchar_t ch) { return std::iswspace(ch); }) ||
                std::ranges::any_of(label,[](wchar_t ch) { return std::iswcntrl(ch); })) return FALSE;
            if (!ui::write_setting_text(appName,pst_label_setting(*path).c_str(),edit.pszText))
                throw std::runtime_error("PST 표시 이름을 저장할 수 없습니다.");
            if (same_store_path(*path,a.database)) {
                a.pstLabel = label;
                if (a.folder == pstRoot || a.folder.starts_with("PST/")) update_folder_status(a);
            }
            return TRUE;
        }
        return 0;
    }
    return 0;
}

Id message_id(std::wstring_view value) {
    const auto digits = utf8(value);
    Id id{};
    const auto result = std::from_chars(digits.data(), digits.data()+digits.size(), id);
    if (result.ec != std::errc{} || result.ptr != digits.data()+digits.size() || id <= 0)
        throw std::runtime_error("Invalid message ID");
    return id;
}
void show_draft(App& a, Id id) {
    const auto row = a.store->row(id);
    if (row.folder != drafts || !row.account.empty()) throw std::runtime_error("The selected mail is not a local draft");
    KillTimer(a.window, searchTimer);
    SetWindowTextW(a.search,L"");
    KillTimer(a.window, searchTimer);
    a.unreadOnly = false;
    style_list_controls(a);
    load_folder(a,std::string(drafts),id);
    SetWindowTextW(a.status,L"Document Edit에서 저장한 초안입니다.");
}
bool forward_draft(const fs::path& database, std::wstring_view id) {
    const auto target = FindWindowW(mainClass,nullptr);
    if (!target) return false;
    auto packet = std::wstring(id) + L'\n' + database.native();
    COPYDATASTRUCT data{draftHandoff, static_cast<DWORD>(packet.size()*sizeof(wchar_t)), packet.data()};
    DWORD_PTR accepted{};
    return SendMessageTimeoutW(target,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&data),
        SMTO_ABORTIFHUNG | SMTO_BLOCK,1000,&accepted) && accepted;
}

ResizeTarget resize_target(const App& a, POINT point) {
    if (a.reader) return ResizeTarget::none;
    if (PtInRect(&a.navigationDivider,point)) return ResizeTarget::navigation;
    if (PtInRect(&a.readingDivider,point)) return ResizeTarget::reading;
    const auto grip = ui::toolbar_field_resize_grip(a.core,a.toolbar.item(fieldGroup,0));
    return PtInRect(&grip,point) ? ResizeTarget::search : ResizeTarget::none;
}
int& preferred_width(App& a, ResizeTarget target) {
    if (target == ResizeTarget::navigation) return a.preferredLeft;
    if (target == ResizeTarget::reading) return a.preferredRight;
    return a.preferredSearch;
}
bool begin_resize(App& a, POINT point) {
    const auto target = resize_target(a,point);
    if (target == ResizeTarget::none || !a.horizontalDrag.begin(a.window,point.x)) return false;
    a.resizing = target;
    a.resizeOriginal = preferred_width(a,target);
    a.resizeStart = target == ResizeTarget::navigation ? a.displayedLeft :
        target == ResizeTarget::reading ? a.displayedRight : a.displayedSearch;
    SetCursor(LoadCursorW(nullptr,IDC_SIZEWE));
    if (target == ResizeTarget::navigation) InvalidateRect(a.window,&a.navigationDivider,FALSE);
    if (target == ResizeTarget::reading) InvalidateRect(a.window,&a.readingDivider,FALSE);
    return true;
}
void drag_resize(App& a, int x) {
    const auto delta = a.horizontalDrag.delta(a.core,x);
    RECT area{};
    GetClientRect(a.window,&area);
    const auto width = a.core.dip(area.right);
    constexpr auto gaps = 2 * ui::metrics::paneDivider;
    int desired = a.resizeOriginal;
    if (delta) {
        if (a.resizing == ResizeTarget::navigation)
            desired = std::clamp(a.resizeStart+delta,minLeft,std::max(minLeft,width-a.displayedRight-minMiddle-gaps));
        else if (a.resizing == ResizeTarget::reading)
            desired = std::clamp(a.resizeStart-delta,minRight,std::max(minRight,width-a.displayedLeft-minMiddle-gaps));
        else desired = std::clamp(a.resizeStart+delta,minSearch,maxSearch);
    }
    auto& current = preferred_width(a,a.resizing);
    if (current != desired) {
        current = desired;
        layout(a,a.resizing != ResizeTarget::search);
    }
}
void finish_resize(App& a, bool save) {
    const auto target = a.resizing;
    if (target == ResizeTarget::none) return;
    auto& value = preferred_width(a,target);
    if (save) {
        const auto key = target == ResizeTarget::navigation ? L"NavigationWidth" :
            target == ResizeTarget::reading ? L"ReadingWidth" : L"SearchWidth";
        if (value != a.resizeOriginal) ui::write_setting(appName,key,static_cast<DWORD>(value));
    } else if (value != a.resizeOriginal) {
        value = a.resizeOriginal;
        layout(a,target != ResizeTarget::search);
    }
    a.resizing = ResizeTarget::none;
    a.horizontalDrag.end();
    if (target == ResizeTarget::navigation) InvalidateRect(a.window,&a.navigationDivider,FALSE);
    if (target == ResizeTarget::reading) InvalidateRect(a.window,&a.readingDivider,FALSE);
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    auto* a = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        a = static_cast<App*>(reinterpret_cast<const CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(a));
        a->window = window;
    }
    if (!a) return DefWindowProcW(window, message, wp, lp);
    try {
        switch (message) {
        case WM_CREATE: create(*a); return 0;
        case WM_SIZE: case ui::toolbar_rows_changed: layout(*a); return 0;
        case WM_DPICHANGED:
            finish_resize(*a,false);
            ui::apply_dpi_rect(window, *reinterpret_cast<const RECT*>(lp));
            appearance(*a, HIWORD(wp));
            return 0;
        case WM_SETTINGCHANGE: case WM_THEMECHANGED:
            if (a->body) appearance(*a, GetDpiForWindow(window));
            return 0;
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {a->core.px(a->reader ? 425 : 655), a->core.px(435)};
            return 0;
        case WM_ERASEBKGND: return 1;
        case WM_SETCURSOR: {
            POINT point{};
            if (a->resizing != ResizeTarget::none || (LOWORD(lp) == HTCLIENT && GetCursorPos(&point)
                && ScreenToClient(window,&point) && resize_target(*a,point) != ResizeTarget::none)) {
                SetCursor(LoadCursorW(nullptr,IDC_SIZEWE)); return TRUE;
            }
            break;
        }
        case WM_LBUTTONDOWN: {
            const POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            if (begin_resize(*a,point)) return 0;
            const auto field = a->toolbar.item(fieldGroup,0);
            if (PtInRect(&field,point)) { SetFocus(a->search); return 0; }
            break;
        }
        case WM_MOUSEMOVE:
            if (a->resizing != ResizeTarget::none) { drag_resize(*a,GET_X_LPARAM(lp)); return 0; }
            break;
        case WM_LBUTTONUP:
            if (a->resizing != ResizeTarget::none) { drag_resize(*a,GET_X_LPARAM(lp)); finish_resize(*a,true); return 0; }
            break;
        case WM_CAPTURECHANGED: case WM_CANCELMODE: finish_resize(*a,false); break;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            const auto dc = BeginPaint(window, &ps);
            const auto& c = a->core;
            RECT r{};
            GetClientRect(window, &r);
            ui::fill(dc, ps.rcPaint, c.colors().canvas);
            ui::fill(dc, a->readingArea, ui::documentPaper);
            if (a->previewId) {
                const auto& paper = a->paper;
                const auto gap = c.px(ui::space::xs);
                ui::fill(dc,a->subjectRule,paper.colors().line);
                ui::fill(dc,a->partyBand,paper.colors().subtle);
                ui::fill(dc,a->dateBand,paper.colors().hover);
                const int iconSize = paper.px(ui::metrics::commandIcon);
                if (!IsRectEmpty(&a->attachmentLabel)) {
                    ui::fill(dc,a->attachmentBand,paper.colors().subtle);
                    ui::fill(dc,a->bodyRule,paper.colors().line);
                    ui::draw_tool_icon(dc,paper,ToolIcon::files,
                        {a->attachmentBand.left + gap,(a->attachmentLabel.top+a->attachmentLabel.bottom-iconSize)/2},
                        paper.colors().muted);
                    paper.text(dc,a->attachmentLabel,L"첨부 파일",ui::Type::body,paper.colors().text,
                        DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
                }
                const int addressOffset = (ui::mail_address_line_height(paper) - iconSize) / 2;
                ui::draw_tool_icon(dc,paper,ToolIcon::mailAccount,{a->partyBand.left + gap,a->partyBand.top + gap + addressOffset},
                                   paper.colors().muted);
                if (!IsRectEmpty(&a->dateBand))
                    ui::draw_tool_icon(dc,paper,ToolIcon::clock,
                        {a->dateBand.left + gap,a->dateBand.top + gap + (a->dateLineHeight - iconSize) / 2},paper.colors().muted);
            }
            ui::paint_section_header(dc,a->navigationHeader,c,L"메일함");
            ui::paint_section_header(dc,a->listHeader,c,L"",true);
            ui::paint_section_header(dc,a->readingHeader,c,L"메일");
            ui::paint_pane_divider(dc,a->navigationDivider,c,a->resizing == ResizeTarget::navigation);
            ui::paint_pane_divider(dc,a->readingDivider,c,a->resizing == ResizeTarget::reading);
            ui::paint_status_bar(dc,a->statusArea,c);
            r.bottom = c.px(a->toolbarHeight);
            ui::paint_toolbar(dc, r, c, {});
            a->toolbar.paint(dc);
            const auto field = a->toolbar.item(fieldGroup, 0);
            if (!IsRectEmpty(&field)) {
                ui::paint_toolbar_field(dc, field, c, GetFocus() == a->search, true);
                ui::paint_toolbar_field_resize_grip(dc,ui::toolbar_field_resize_grip(c,field),c);
            }
            EndPaint(window, &ps);
            return 0;
        }
        case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: {
            const auto dc = reinterpret_cast<HDC>(wp);
            const auto control = reinterpret_cast<HWND>(lp);
            if (control == a->search) return reinterpret_cast<LRESULT>(ui::toolbar_edit_colors(a->core, dc, control));
            if (control == a->metadata || control == a->previewDate || control == a->attachmentFiles) {
                const auto& paper = a->paper.colors();
                const auto background = control == a->previewDate ? paper.hover : paper.subtle;
                SetTextColor(dc,paper.text);
                SetBkColor(dc,background);
                SetDCBrushColor(dc,background);
                return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
            }
            if (control == a->subject || control == a->body)
                return reinterpret_cast<LRESULT>(ui::document_edit_colors(dc));
            SetTextColor(dc, a->core.colors().text);
            if (control == a->status || control == a->cacheStatus || control == a->clockStatus) {
                SetBkColor(dc,a->core.colors().subtle);
                SetDCBrushColor(dc,a->core.colors().subtle);
                return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
            }
            SetBkColor(dc, a->core.colors().surface);
            return reinterpret_cast<LRESULT>(a->core.surface_brush());
        }
        case WM_COMMAND: return command(*a, LOWORD(wp), HIWORD(wp));
        case WM_CONTEXTMENU:
            if (reinterpret_cast<HWND>(wp) == a->body && reply_selection_menu(*a,lp)) return 0;
            if (reinterpret_cast<HWND>(wp) == a->attachmentFiles) {
                attachment_menu(*a,lp);
                return 0;
            }
            if (reinterpret_cast<HWND>(wp) == a->folders) {
                if (lp == -1) (void)folder_context(*a,{},true);
                else (void)folder_context(*a,{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
                return 0;
            }
            break;
        case WM_DRAWITEM: {
            const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
            if (item.hwndItem == a->cacheStatus) {
                draw_cache_status(*a,item);
                return TRUE;
            }
            if (item.hwndItem == a->attachmentFiles) {
                draw_attachment(*a,item);
                return TRUE;
            }
            return ui::draw_button(a->core,item);
        }
        case WM_ACTIVATE:
            if (LOWORD(wp) != WA_INACTIVE && a->status && a->version != a->store->data_version()) {
                refresh_folders(*a);
                refresh_rows(*a);
            }
            return DefWindowProcW(window,message,wp,lp);
        case WM_COPYDATA: {
            if (a->reader) return FALSE;
            const auto* data = reinterpret_cast<const COPYDATASTRUCT*>(lp);
            if (!data || data->dwData != draftHandoff || !data->lpData || !data->cbData || data->cbData > 65536 ||
                data->cbData % sizeof(wchar_t)) return FALSE;
            std::wstring_view payload(static_cast<const wchar_t*>(data->lpData),data->cbData/sizeof(wchar_t));
            const auto line = payload.find(L'\n');
            if (line == payload.npos) return FALSE;
            const fs::path database(payload.substr(line+1));
            try {
                const auto id = message_id(payload.substr(0,line));
                if (!same_store_path(database,a->database)) {
                    const auto mailbox = std::ranges::find_if(a->mailboxFolders,[&](const auto& item) {
                        return same_store_path(database,item.path);
                    });
                    if (mailbox == a->mailboxFolders.end()) return FALSE;
                    const auto path = mailbox->path;
                    auto store = std::make_unique<Store>(path,true,250);
                    const auto row = store->row(id);
                    if (row.folder != drafts || !row.account.empty()) return FALSE;
                    show_mailbox(*a,path,std::move(store),std::string(drafts));
                }
                show_draft(*a,id);
            } catch (...) { return FALSE; }
            if (IsIconic(window)) ShowWindow(window,SW_RESTORE);
            SetForegroundWindow(window);
            return TRUE;
        }
        case WM_NOTIFY: return notify(*a, lp);
        case quoteToggle:
            if (a->previewId && a->previewId == static_cast<Id>(lp) && a->preview.toggle(wp))
                render_preview(*a,true);
            return 0;
        case messageListAction:
            switch (static_cast<MessageListAction>(wp)) {
            case MessageListAction::selection: selection(*a); break;
            case MessageListAction::open: open_document(*a,openReadWindow); break;
            case MessageListAction::trash: run_action(*a,"trash"); break;
            case MessageListAction::contextMenu: {
                const POINT where{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
                message_menu(*a,&where);
                break;
            }
            }
            return 0;
        case WM_TIMER:
            if (wp == statusTimer) { update_status_indicators(*a); return 0; }
            if (wp == contactsTimer) {
                KillTimer(window,contactsTimer);
                start_contact_scan(*a);
                return 0;
            }
            if (wp == previewTimer) {
                KillTimer(window,previewTimer);
                a->previewQueued = false;
                if (a->previewId) render_preview(*a,true);
                return 0;
            }
            if (wp == searchTimer) {
                KillTimer(window, searchTimer);
                refresh_rows(*a);
                return 0;
            }
            break;
        case startPreviewAssets:
            a->imageStartQueued = false;
            start_preview_images(*a);
            return 0;
        case attachmentsReady: {
            std::optional<App::AttachmentBatch> batch;
            {
                std::lock_guard lock(a->previewAttachmentsMutex);
                batch.swap(a->receivedAttachments);
            }
            if (batch && a->previewId && batch->sequence == a->previewSequence)
                show_preview_attachments(*a,std::move(batch->files));
            return 0;
        }
        case imagesDone:
            if (a->imageWorker.joinable()) a->imageWorker.join();
            if (a->previewId && a->receivedSequence == a->previewSequence &&
                (!a->receivedImages.items.empty() || !a->receivedImages.attachments.empty() ||
                    !a->receivedImages.colors.empty() || !a->receivedImages.notice.empty())) {
                show_preview_attachments(*a,std::move(a->receivedImages.attachments));
                a->previewImages.items = std::move(a->receivedImages.items);
                a->previewImages.locations = std::move(a->receivedImages.locations);
                a->previewImages.colors = std::move(a->receivedImages.colors);
                a->previewImages.body = std::move(a->receivedImages.body);
                a->previewImages.notice = std::move(a->receivedImages.notice);
                if (!a->previewImages.locations.empty() || !a->previewImages.colors.empty()) {
                    a->preview.load(a->previewImages.body,a->previewImages.locations,a->previewImages.colors);
                    render_preview(*a,true);
                }
            }
            a->receivedImages = {};
            if (a->imagePending && !a->imageStartQueued) start_preview_images(*a);
            return 0;
        case contactsStarted:
            a->contactsCaching = true;
            update_cache_status(*a);
            return 0;
        case contactsDone:
            if (a->contactsWorker.joinable()) a->contactsWorker.join();
            a->contactsCaching = false;
            a->contactsRetry = wp != 0;
            update_cache_status(*a);
            request_contact_scan(*a,a->contactsRequested ? 250 : a->contactsRetry ? 15000 : 60000);
            return 0;
        case jobDone: {
            if (a->worker.joinable()) a->worker.join();
            a->searchCaching = false;
            update_cache_status(*a);
            a->signingIn = false;
            auto result = std::move(a->result);
            if (same_store_path(a->jobDatabase,a->database) && !result.folder.empty())
                load_folder(*a,result.folder,result.id);
            else {
                refresh_folders(*a,!same_store_path(a->jobDatabase,a->database));
                refresh_rows(*a);
            }
            SetWindowTextW(a->status, result.status.c_str());
            request_contact_scan(*a);
            return 0;
        }
        case WM_CLOSE:
            if (a->worker.joinable()) a->worker.request_stop();
            if (a->contactsWorker.joinable()) a->contactsWorker.request_stop();
            ui::save_window_placement(window, a->reader ? readerName : appName);
            DestroyWindow(window);
            return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        }
    } catch (const std::exception& error) {
        error_box(window, error);
        if (message == WM_CREATE) return -1;
        return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    const auto co = OleInitialize(nullptr);
    int code = 0;
    try {
        (void)ui::enable_per_monitor_dpi();
        INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_LISTVIEW_CLASSES | ICC_TREEVIEW_CLASSES | ICC_STANDARD_CLASSES};
        InitCommonControlsEx(&controls);
        WNDCLASSEXW cls{sizeof(cls)};
        cls.lpfnWndProc = window_proc; cls.hInstance = instance; cls.lpszClassName = mainClass;
        cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        cls.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(101));
        if (!RegisterClassExW(&cls)) throw std::runtime_error("Could not register the mail window");
        cls.lpszClassName = readerClass;
        if (!RegisterClassExW(&cls)) throw std::runtime_error("Could not register the mail reader");
        int argc{};
        const auto commandLine = std::unique_ptr<wchar_t*, decltype(&LocalFree)>(
            CommandLineToArgvW(GetCommandLineW(), &argc), LocalFree);
        int operand = 1;
        fs::path database;
        if (argc >= 3 && std::wstring_view(commandLine.get()[1]) == L"--store") {
            database = fs::absolute(commandLine.get()[2]);
            operand = 3;
        }
        if (database.empty()) database = default_store_path();
        Id draftId{}, readId{};
        std::string readerFolder;
        if (argc > operand && std::wstring_view(commandLine.get()[operand]) == L"--read") {
            if (argc != operand + 2 && argc != operand + 3)
                throw std::runtime_error("Expected --read <message ID> [folder]");
            readId = message_id(commandLine.get()[operand+1]);
            if (argc == operand + 3) readerFolder = utf8(commandLine.get()[operand+2]);
        } else if (argc == operand+2 && std::wstring_view(commandLine.get()[operand]) == L"--draft") {
            draftId = message_id(commandLine.get()[operand+1]);
            if (forward_draft(database,commandLine.get()[operand+1])) {
                if (SUCCEEDED(co)) OleUninitialize();
                return 0;
            }
        }
        App app(std::move(database),readId,std::move(readerFolder),operand != 1);
        const auto dpi = GetDpiForSystem();
        const auto title = readId ? readerName : appName;
        const auto window = CreateWindowExW(0,readId ? readerClass : mainClass,title,WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                            CW_USEDEFAULT, CW_USEDEFAULT, readId ? ui::scale(790,dpi) : 1200,
                                            readId ? ui::scale(650,dpi) : 760, nullptr, nullptr, instance, &app);
        if (!window) throw std::runtime_error("Could not open FW3 MailClient");
        ShowWindow(window, ui::restore_window_placement(window,title,show));
        if (draftId) show_draft(app,draftId);
        else if (argc == operand + 1) import_file(app, commandLine.get()[operand]);
        MSG message{};
        const ACCEL commands[] = {
            {FVIRTKEY | FCONTROL | FSHIFT, 'R', replyAll},
            {FVIRTKEY | FCONTROL, 'N', composeMail}, {FVIRTKEY, VK_F5, syncAccount}
        };
        HACCEL accel = CreateAcceleratorTableW(const_cast<ACCEL*>(commands),readId ? 1 : static_cast<int>(std::size(commands)));
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            if (!readId && message.message == WM_KEYDOWN && (message.wParam == VK_RETURN || message.wParam == VK_ESCAPE) &&
                message.hwnd == TreeView_GetEditControl(app.folders)) {
                const auto ime = ImmGetContext(message.hwnd);
                const bool composing = ime && ImmGetCompositionStringW(ime,GCS_COMPSTR,nullptr,0) > 0;
                if (ime) ImmReleaseContext(message.hwnd,ime);
                if (composing) {
                    TranslateMessage(&message);
                    DispatchMessageW(&message);
                } else {
                    TreeView_EndEditLabelNow(app.folders,message.wParam == VK_ESCAPE);
                }
                continue;
            }
            if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE && app.resizing != ResizeTarget::none) {
                finish_resize(app,false);
            } else if (!readId && message.message == WM_KEYDOWN && message.wParam == 'F' && GetKeyState(VK_CONTROL) < 0) {
                SetFocus(app.search);
                SendMessageW(app.search, EM_SETSEL, 0, -1);
            } else if ((!accel || !TranslateAcceleratorW(window,accel,&message)) && !IsDialogMessageW(window,&message)) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
        if (accel) DestroyAcceleratorTable(accel);
    } catch (const std::exception& error) { error_box(nullptr, error); code = 1; }
    if (SUCCEEDED(co)) OleUninitialize();
    return code;
}
