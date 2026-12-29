#include "mail.hpp"
#include "mail_preview.hpp"
#include "mail_temp.hpp"
#include "mail_window_text.hpp"
#include "mail_images.hpp"
#include "mail_document.hpp"
#include "file_history.hpp"
#include "folder_destination.hpp"
#include "external_images.hpp"
#include "message_list.hpp"
#include "gmail.hpp"
#include "Fw3AppLaunch.hpp"
#include "Fw3Data.hpp"
#include "Fw3DocumentUi.hpp"
#include "Fw3MailDate.hpp"
#include "Fw3MailDocument.hpp"
#include "Fw3MailAttachment.hpp"
#include "Fw3MailContacts.hpp"
#include "Fw3AddressBook.hpp"
#include "Fw3ListInputProfile.hpp"
#include "Fw3Save.hpp"
#include "Fw3Toast.hpp"
#include "mailbox_dialog.h"
#include "mailbox_conversion.hpp"
#include "server_dialog.h"
#include <objbase.h>
#include <ole2.h>
#include <commdlg.h>
#include <imm.h>
#include <mmsystem.h>
#include <richedit.h>
#include <richole.h>
#include <tom.h>
#include <wrl/client.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <array>
#include <charconv>
#include <cwctype>
#include <cstring>
#include <map>
#include <deque>
#include <memory>
#include <mutex>
#include <condition_variable>
#include <functional>
#include <optional>
#include <set>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <variant>

#pragma comment(lib,"imm32.lib")
#pragma comment(lib,"oleaut32.lib")

namespace mail { std::optional<ServerAccount> choose_server_account(HWND,fw3::ui::Theme,bool naver,const ServerAccount* existing = nullptr); }

namespace {
namespace ui = fw3::ui;
using namespace mail;
using ui::ToolIcon;
using ui::ToolLabel;
constexpr wchar_t appName[] = L"FW3 MailClient";
constexpr wchar_t newMailSoundSetting[] = L"NewMailSound";
constexpr wchar_t readerName[] = L"FW3 MailClient — 메일 읽기";
constexpr wchar_t mainClass[] = L"FW3MailClientWindow";
constexpr wchar_t readerClass[] = L"FW3MailClientReader";
constexpr UINT selectionCommands = WM_APP + 187;
constexpr UINT jobDone = WM_APP + 153;
constexpr UINT quoteToggle = WM_APP + 155;
constexpr UINT imagesDone = WM_APP + 156;
constexpr UINT contactsDone = WM_APP + 157;
constexpr UINT contactsStarted = WM_APP + 158;
constexpr UINT attachmentsReady = WM_APP + 159;
constexpr UINT googleLoginProgress = WM_APP + 162;
constexpr UINT folderDragPress = WM_APP + 163;
constexpr UINT separateGoogleMailboxes = WM_APP + 164;
constexpr UINT mailSyncProgress = WM_APP + 165;
constexpr UINT googleFoldersReady = WM_APP + 166;
constexpr UINT searchDone = WM_APP + 167;
constexpr UINT mailFileDone = WM_APP + 168;
constexpr UINT folderUnreadDone = WM_APP + 169;
constexpr UINT htmlShortcut = WM_APP + 170;
constexpr UINT addressesReady = WM_APP + 174;
constexpr UINT previewReadDone = WM_APP + 175;
constexpr UINT previewReadQueued = WM_APP + 176;
constexpr UINT gmailInboxChanged = WM_APP + 177;
constexpr UINT htmlImageReady = WM_APP + 178;
constexpr UINT folderLayoutChanged = WM_APP + 179;
constexpr UINT folderExpansionChanged = WM_APP + 180;
constexpr UINT mailboxOpenDone = WM_APP + 181;
constexpr UINT localMessageStateDone = WM_APP + 182;
constexpr UINT trayEvent = WM_APP + 183;
constexpr UINT accountCheckDone = WM_APP + 185;
constexpr ULONG_PTR draftHandoff = 0x46573344;
constexpr ULONG_PTR trayHandoff = 0x46573354;
constexpr UINT trayIconId = 1;
constexpr UINT_PTR searchTimer = 23;
constexpr UINT_PTR statusTimer = 24, previewTimer = 25, folderDragTimer = 26;
constexpr UINT_PTR contactsTimer = 27;
constexpr UINT_PTR folderStateTimer = 28;
constexpr UINT_PTR autoReceiveTimer = 29;
constexpr UINT_PTR folderUnreadTimer = 30;
constexpr UINT_PTR startupFoldersTimer = 31;
constexpr ULONGLONG startupFallbackDelay = 300;
constexpr UINT_PTR jobStatusTimer = 32;
constexpr UINT_PTR readerFindTimer = 33;
constexpr UINT_PTR previewLoadTimer = 34;
constexpr UINT_PTR backgroundRowsTimer = 35;
constexpr UINT_PTR conversionReadCloseTimer = 36;
constexpr UINT_PTR mailDragTimer = 37;
constexpr UINT_PTR capturePreviewTimer = 38;
constexpr UINT backgroundRowsDelay = 150;
constexpr UINT receiveInterval = 5 * 60 * 1000, receiveRetry = 15 * 60 * 1000;
constexpr int pageSize = 128;
constexpr GUID openGuid{0xe835c9e6,0xa4e2,0x42f5,{0xb7,0x54,0x65,0x75,0x91,0xc1,0xbd,0x8f}};
constexpr GUID googleGuid{0xdf7cb5fa,0x163b,0x4dc3,{0x99,0xf1,0x1a,0xac,0x18,0x15,0x13,0x72}};
constexpr GUID mailboxGuid{0x267d5625,0x500a,0x4b76,{0xa4,0x3b,0xdd,0x67,0x84,0x99,0x2e,0xb1}};

enum Command : int {
    importMail = 1001, exportMail, refresh, settings, composeMail, replyMail, replyAll, forwardMail,
    messageMenu, searchField, foldersView, listView, openMessage, sendDraft, openReadWindow, attachmentList, openAttachment, saveAttachment,
    previewReply, previewForward, previewBody, manageStore, scanData, addressBook, showAll, showUnread, sortMessages,
    sortDirection, sortDate, sortSender, sortRecipient, sortSubject,
    copyBodyImage,
    // Keep the IDs of controls after the retired body-image command stable.
    themeLight = copyBodyImage + 2, themeDark, signIn, configureGoogle, naverAccount, serverAccount, defaultSender, syncAccount, syncAll,
    readMail, archiveMail, trashMail, moveMail, cancelJob, editDraft, toggleRecipients, addLocalFolder, renameLocalFolder, fileHistory,
    deleteLocalFolder, renameMailbox, additionalFoldersView, syncGmailAll, externalImageMenu, flagMail, restoreMail,
    toggleAutoReceive, searchScopeMenu, openOriginFolder, markFolderRead, markSelectedUnread, toggleReadingFormat,
    emptyTrashFolder, editServerAccount, restoreGoogleClient, undoTrash, saveAllAttachments, focusSearch, nextPane, previousPane,
    copyMailboxMail, readerFindEdit, readerFindNext, readerFindPrevious, readerFindClose,
    folderOrderUp, folderOrderDown, toggleNewMailSound, hideWebFolder, restoreWebFolders,
    trayOpen, exitApplication, toggleAdditional, moveMailboxMail, checkAccountConnection,
    accountChoice = 4000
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
enum class ResizeTarget { none, navigation, reading, search, additional };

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
struct ActionFocus {
    Id id{};
    int index{-1};
    std::string folder;
    std::optional<std::uint64_t> selectionVersion;
};
enum class MessageStateField { unread, flagged };
struct CopyTarget {
    fs::path database;
    std::string folder;
    bool move{};
};
struct ReaderFind {
    HWND field{}, status{}, previous{}, next{}, close{};
    RECT bar{}, input{};
    bool open{};
    std::wstring textMatch;
    CHARRANGE match{-1,-1};
};
struct TrashUndo {
    fs::path database;
    std::vector<Id> ids;
    Id revision{};
};
struct DraftSendReview {
    Id id{};
    std::string sender, revision;
    std::wstring caption;
    bool hasAccounts{};
};
struct JobResult {
    std::wstring status;
    std::string folder;
    Id id{};
    std::string deletedFolder;
    fs::path destinationDatabase;
    bool reloadConnected{};
    ActionFocus actionFocus;
    std::string syncOriginFolder;
    bool receiveFailed{};
    std::vector<fs::path> receivedMailboxes;
    std::vector<std::tuple<fs::path,std::string,int>> newMail;
    std::optional<TrashUndo> undoTrash;
    std::optional<bool> readerUnread;
    std::optional<DraftSendReview> draftReview;
    std::string previousFolder;
    std::vector<std::pair<std::string,ConnectionIssue>> syncResults;
    std::string reconnectedAccount;
};
struct ViewRow {
    Row row;
    MessageListRow display;
};
using FolderKey = std::pair<fs::path,std::string>;
using FolderOrder = std::map<FolderKey,std::vector<std::string>>;
struct FolderNode {
    HWND tree{};
    HTREEITEM item{};
    std::wstring label, unreadText;
    Id unread{};
};
struct MailboxFolders {
    fs::path path;
    std::vector<std::string> names;
    bool normalizedPst{};
    std::string googleAccount;
    std::vector<fs::path> migratedSources;
    bool operator==(const MailboxFolders&) const = default;
};

enum class MailDropMode { none, move, moveRemote, restore, trash, copy, moveMailbox };
struct MailSelectionDrag {
    const Store* store{};
    Id revision{};
    std::uint64_t selection{};
    std::string origin;
    bool local{}, remote{};
    HWND tree{};
    HTREEITEM hovered{};
    ULONGLONG hoverStarted{};
    MailDropMode mode{};
};

struct StartupFolders {
    fs::path primary, active;
    bool named{};
    const ULONGLONG started = GetTickCount64();
    std::stop_source stop;
    std::vector<MailboxFolders> mailboxes;
    std::atomic_bool ready{};
};

std::wstring pst_label_setting(const fs::path& path) {
    return L"PstLabel-" + wide(sha256(utf8(path.lexically_normal().native())));
}

std::wstring read_pst_label(const fs::path& path) {
    wchar_t saved[pstLabelLimit + 1]{};
    return ui::read_setting_text(appName,pst_label_setting(path).c_str(),saved,sizeof(saved)) && *saved ? saved : L"PST";
}

std::string_view account_folder_root(std::string_view path) {
    const auto root = path.substr(0,path.find('/'));
    return root.find('@') != root.npos ? root : std::string_view{};
}

using HiddenWebFolders = std::set<std::string,std::less<>>;
constexpr wchar_t hiddenWebFoldersSetting[] = L"HiddenWebFolders";

HiddenWebFolders read_hidden_web_folders() {
    DWORD bytes{};
    if (!fw3::data::read(appName,hiddenWebFoldersSetting,nullptr,bytes) || bytes > 1024 * 1024) return {};
    std::string buffer(bytes,'\0');
    if (!fw3::data::read(appName,hiddenWebFoldersSetting,buffer.data(),bytes)) return {};
    buffer.resize(bytes);
    const auto saved = nlohmann::json::parse(buffer,nullptr,false);
    HiddenWebFolders result;
    if (saved.is_array()) {
        for (const auto& value : saved) {
            if (!value.is_string()) continue;
            const auto& path = value.get_ref<const std::string&>();
            const auto root = account_folder_root(path);
            if (!root.empty() && path.size() > root.size() + 1) result.insert(path);
        }
    }
    return result;
}

bool web_folder_hidden(const HiddenWebFolders& folders,std::string_view path) {
    if (folders.empty() || account_folder_root(path).empty()) return false;
    for (;;) {
        const auto slash = path.rfind('/');
        if (slash == path.npos) return false;
        if (folders.contains(path)) return true;
        path = path.substr(0,slash);
    }
}

bool remote_trash_folder(std::string_view path) {
    return !account_folder_root(path).empty() && folder_kind(path) == FolderKind::trash;
}

struct ViewPage {
    std::vector<ViewRow> rows;
    std::string lastDate;
};

struct App {
    HWND window{}, folders{}, additionalFolders{}, list{}, subject{}, metadata{}, previewDate{}, expandMetadata{}, openSelected{}, readingReply{},
        readingReplyAll{}, readingForward{}, attachmentFiles{}, saveSelectedAttachment{}, readingFormat{}, externalImages{},
        body{}, previewCover{}, status{}, search{};
    HWND allFilter{}, unreadFilter{}, dateOrder{}, direction{}, cacheStatus{}, clockStatus{}, searchScope{}, undoButton{};
    ui::Context core, paper;
    ui::CompletionToasts receiveToasts;
    bool newMailSoundEnabled{};
    using InboxProgress = std::pair<size_t,size_t>;
    struct InboxUpdate {
        int count{};
        bool changed{}, progressChanged{};
        std::string error, lastSuccess;
        std::optional<InboxProgress> progress;
    };
    struct InboxUpdates {
        HWND window{};
        std::mutex mutex;
        std::map<std::string,InboxUpdate> pending;
    };
    std::shared_ptr<InboxUpdates> inboxUpdates;
    std::map<std::string,std::jthread> gmailReceivers;
    std::map<std::string,ConnectionIssue> inboxErrors;
    std::map<std::string,ConnectionIssue,std::less<>> latestSync;
    std::map<std::string,AccountReport,std::less<>> lastChecks;
    std::vector<std::string> healthAccounts;
    std::deque<std::string> pendingChecks;
    std::string activeCheck;
    std::set<std::string> notifiedAccounts;
    ConnectionIssue issue_for(std::string_view account) const {
        if (const auto it = lastChecks.find(account); it != lastChecks.end() &&
            it->second.issue() != ConnectionIssue::none) return it->second.issue();
        if (const auto it = latestSync.find(account); it != latestSync.end()) return it->second;
        return ConnectionIssue::none;
    }
    std::map<std::string,std::string> lastInboxSync;
    std::map<std::string,InboxProgress,std::less<>> gmailReceiveProgress;
    MessageList messageList;
    PreviewDocument preview;
    std::string previewSource;
    Id previewContentRevision{};
    bool previewRevisionPending{};
    std::string previewImageKey;
    external_images::Permission previewImagePermission{};
    Id previewDocumentId{};
    std::string previewParty, previewDateValue;
    bool previewPartyPending{}, previewDatePending{};
    std::optional<std::wstring> pendingSubject;
    ui::PaneFrameRequest headerFrame;
    bool previewOutgoing{};
    PreviewImages previewImages;
    HtmlPreview htmlPreview;
    struct RecentPreview {
        Id id, revision;
        size_t cost;
        std::string source;
        PreviewDocument text;
        PreviewImages assets;
    };
    std::deque<RecentPreview> recentPreviews;
    ReaderFind readerFind;
    bool htmlVisible{}, htmlRequested{}, htmlFailed{}, organizedHtml{}, imageOptionsVisible{}, externalImagesAllowed{};
    bool previewPreparing{};
    struct AttachmentBatch { size_t sequence; Id contentRevision; std::vector<MailAttachment> files; };
    std::optional<Id> previewAttachmentRevision;
    std::mutex previewAttachmentsMutex;
    std::optional<AttachmentBatch> receivedAttachments;
    std::vector<size_t> renderedImages;
    // Only one image worker runs at a time. The handle never crosses mailbox changes.
    struct PreviewReader { fs::path file; std::unique_ptr<Store> store; };
    std::shared_ptr<PreviewReader> previewReader;
    // Single slot, filled exclusively for the current selection. No queue
    // of rows or polling while idle. Completion hands the result back to UI.
    std::mutex imageMutex;
    std::condition_variable_any imageReady;
    // Transfer the entire result at once. A failed viewer can synchronously
    // request text assets while the UI is still applying the previous result.
    struct PreviewResult {
        size_t sequence{};
        Id revision{};
        std::string source, imageKey;
        external_images::Permission permission{external_images::Permission::inherit};
        PreviewDocument text;
        PreviewImages assets;
        bool failed{};
    };
    std::function<void(PreviewResult&)> imageJob;
    std::optional<PreviewResult> imageResult;
    std::optional<std::stop_source> imageCancel;
    std::jthread imageWorker;
    size_t previewSequence{};
    std::jthread addressesWorker;
    std::optional<MailAddresses> mailAddresses, receivedAddresses;
    size_t addressesSequence{};
    bool addressesFailed{};
    bool imagePending{}, loadingTextImages{};
    ULONGLONG lastPreviewRequest{};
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
    std::map<fs::path,std::wstring> mailboxLabels;
    int searchInputLength{};
    std::shared_ptr<StartupFolders> startupFolders;
    std::optional<FolderKey> startupSelection;
    struct MailboxOpenResult {
        fs::path path;
        std::unique_ptr<Store> store;
        std::optional<MailboxFolders> folders;
        std::string initialFolder;
        std::wstring error;
        bool revisionsReady{};
    };
    std::optional<FolderKey> pendingMailboxOpen;
    bool restoringMailboxOnStartup{};
    MailboxOpenResult mailboxOpenResult;
    std::jthread mailboxOpenWorker;
    bool startupFallbackShown{};
    bool rememberFolder{true};
    std::vector<FolderKey> treeFolders;
    std::map<FolderKey,FolderNode> folderItems;
    HiddenWebFolders hiddenWebFolders;
    std::map<fs::path,FolderUnreadSnapshot> folderUnread;
    std::set<fs::path> pendingFolderUnread;
    fs::path folderUnreadPath;
    std::optional<FolderUnreadSnapshot> receivedFolderUnread;
    std::jthread folderUnreadWorker;
    HTREEITEM primaryHeading{};
    HWND additionalHeader{};
    bool additionalOpen{true};
    HWND additionalBar{};
    std::optional<MailSelectionDrag> mailDrag;
    bool folderLayoutQueued{};
    HWND folderDragTree{};
    FolderKey draggedFolder;
    std::optional<POINT> folderDragOrigin;
    std::wstring folderDragLabel;
    int folderDragIcon{-1}, folderDragWidth{};
    RECT folderDropPreview{};
    HTREEITEM folderInsertMark{};
    bool folderInsertAfter{};
    ULONGLONG folderHoverStarted{};
    HWND mailboxDialog{}, googleDialog{}, addressBookDialog{};
    std::optional<ui::DialogAppearance> googleAppearance;
    std::string checkedAccount;
    ConnectionCheck accountCheckResult;
    std::jthread accountCheckWorker;
    HANDLE historyProcess{};
    std::map<int,ViewPage> pages;
    struct SearchRequest {
        fs::path database;
        std::string folder, text;
        bool unread{}, ascending{};
        SummaryOrder order{};
        size_t sequence{};
        Id reveal{};
        Id browseSelection{};
        Id browseAnchor{};
        ActionFocus actionFocus;
        bool wholeMailbox{};
        bool restoreBrowse{};
        std::optional<size_t> backgroundSelectionVersion;
        int browseAnchorRow{-1};
        SearchField field{};
        SummaryFilter filter() const { return {folder,text,unread,ascending,order,wholeMailbox,field}; }
        bool uses_date_pages() const { return text.empty() && order == SummaryOrder::date; }
    };
    struct SearchResult {
        SearchRequest request;
        SummarySearch matches;
        FolderSummary browse;
        std::wstring error;
        bool cancelled{};
    };
    std::jthread searchWorker;
    std::shared_ptr<FolderBrowseCache> folderBrowseCache = std::make_shared<FolderBrowseCache>();
    std::shared_ptr<MailSearchCache> mailSearchCache = std::make_shared<MailSearchCache>();
    std::optional<SearchRequest> queuedSearch;
    struct BrowseLocation {
        Id selected{}, anchor{};
        MessageListAnchor viewport;
    };
    std::optional<BrowseLocation> searchOrigin;
    bool enterSearchResults{};
    SearchResult receivedSearch;
    size_t searchSequence{};
    std::vector<Id> listIds;
    Id version{unavailableMailboxRevision}, previewId{};
    std::string folder{inbox};
    std::string listFolder, listQuery;
    std::wstring pstLabel{L"PST"};
    int messageCount{};
    int toolbarHeight{};
    bool loading{}, signingIn{}, recipientsExpanded{}, metadataScrollbar{}, compactActions{}, unreadOnly{}, ascending{};
    bool listUnread{}, listAscending{};
    SearchField searchField{}, listField{};
    bool searchWholeMailbox{}, listWholeMailbox{}, searchIndexMissing{};
    SummaryOrder order{SummaryOrder::date}, listOrder{SummaryOrder::date};
    int dateLineHeight{}, dateTextWidth{}, bodyWheelRemainder{}, metadataLines{}, metadataMeasureWidth{-1};
    unsigned ignoredReadButtons{};
    int preferredLeft = 190, preferredRight = 450, preferredSearch = 166;
    int preferredAdditionalHeight{}, displayedAdditionalHeight{};
    int displayedLeft{}, displayedRight{}, displayedSearch{};
    int resizeStart{}, resizeOriginal{};
    HWND navigationBar{}, readingBar{};
    RECT navigationDivider{}, readingDivider{}, navigationHeader{}, listHeader{}, readingHeader{}, readingArea{}, subjectRule{},
        attachmentLabel{}, statusArea{};
    RECT partyBand{}, dateBand{}, attachmentBand{}, bodyRule{}, readingBody{};
    int attachmentTileWidth{};
    ResizeTarget resizing = ResizeTarget::none;
    HWND buttons[std::size(tools)]{};
    JobResult result;
    std::optional<TrashUndo> undoTrash;
    std::mutex syncStatusMutex;
    std::wstring pendingSyncStatus, jobStatus;
    bool syncStatusPosted{};
    std::jthread worker;
    struct PreviewRead {
        fs::path database;
        Id id{};
        std::string folder;
        bool unread{};
    };
    std::deque<PreviewRead> previewReads;
    std::optional<PreviewRead> activePreviewRead;
    std::wstring previewReadError;
    std::pair<std::optional<Id>,std::optional<Id>> previewReadRevision;
    std::jthread previewReadWorker;
    bool closeAfterPreviewReads{};
    struct LocalMessageState {
        fs::path database;
        Id id;
        std::string folder;
        MessageStateField field;
        bool value;
    };
    std::deque<LocalMessageState> localMessageStates;
    std::optional<LocalMessageState> activeLocalMessageState;
    std::wstring localMessageStateError;
    std::pair<std::optional<Id>,std::optional<Id>> localMessageStateRevision;
    std::jthread localMessageStateWorker;
    std::function<void()> afterLocalMessageStates;
    bool closeAfterLocalMessageState{};
    std::jthread contactsWorker;
    std::atomic<Id> contactsProcessed{};
    bool contactsRequested{}, contactsRetry{}, namedMailbox{}, contactsCaching{}, searchCaching{}, normalizedPst{};
    bool viewCheckPending{}, viewRevisionSetupPending{};
    bool backgroundRowsPending{};
    Id keptReadPreview{};
    bool autoReceiveEnabled{}, autoReceiveRunning{}, compactingMailbox{}, closingForConversion{};
    UINT taskbarCreated{};
    bool trayInstalled{}, trayVersionFour{}, exitRequested{};
    bool folderRelocationRunning{}, closeAfterFolderRelocation{};
    std::optional<size_t> preparingDraft;
    ULONGLONG cacheAdjustedAt{GetTickCount64()};

    explicit App(fs::path file, Id readId = 0, std::string readerFolder = {}, bool named = false) : database(std::move(file)),
        primaryDatabase(database), store(std::make_unique<Store>(database,readId != 0,5000,
            readId ? Store::CacheUse::normal : Store::CacheUse::interactive,
            readId ? Store::OpenMode::readOnly : Store::OpenMode::durable)), namedMailbox(named) {
        if (readId) {
            reader = store->row(readId);
            folder = readerFolder.empty() ? reader->folder : std::move(readerFolder);
        } else {
            viewRevisionSetupPending = !store->try_enable_view_revision();
            viewCheckPending = viewRevisionSetupPending;
            pstLabel = read_pst_label(database);
        }
    }
    ~App() {
        if (mailboxOpenWorker.joinable()) { mailboxOpenWorker.request_stop(); mailboxOpenWorker.join(); }
        if (localMessageStateWorker.joinable()) localMessageStateWorker.join();
        if (previewReadWorker.joinable()) { previewReadWorker.request_stop(); previewReadWorker.join(); }
        if (folderUnreadWorker.joinable()) { folderUnreadWorker.request_stop(); folderUnreadWorker.join(); }
        if (searchWorker.joinable()) { searchWorker.request_stop(); searchWorker.join(); }
        if (contactsWorker.joinable()) { contactsWorker.request_stop(); contactsWorker.join(); }
        if (worker.joinable()) { worker.request_stop(); worker.join(); }
        if (imageCancel) imageCancel->request_stop();
        if (imageWorker.joinable()) { imageWorker.request_stop(); imageWorker.join(); }
        if (addressesWorker.joinable()) { addressesWorker.request_stop(); addressesWorker.join(); }
        if (historyProcess) {
            // Let the history process release its mailbox readers before the conversion child starts.
            if (closingForConversion) WaitForSingleObject(historyProcess,5000);
            CloseHandle(historyProcess);
        }
        if (folderIcons) ImageList_Destroy(folderIcons);
        if (richEdit) FreeLibrary(richEdit);
    }
    std::optional<bool> queued_local_state(Id id,MessageStateField field) const {
        const auto matches = [&](const LocalMessageState& state) {
            return state.database == database && state.id == id && state.field == field;
        };
        const auto waiting = std::ranges::find_if(localMessageStates,matches);
        if (waiting != localMessageStates.end()) return waiting->value;
        if (activeLocalMessageState && matches(*activeLocalMessageState)) return activeLocalMessageState->value;
        return std::nullopt;
    }
    bool displayed_flagged(const Row& row) const {
        return queued_local_state(row.id,MessageStateField::flagged).value_or(row.flagged);
    }
    bool displayed_unread(const Row& row) const {
        if (const auto local = queued_local_state(row.id,MessageStateField::unread)) return *local;
        const auto id = row.id;
        const auto same = [&](const PreviewRead& request) { return request.database == database && request.id == id; };
        const auto waiting = std::ranges::find_if(previewReads,same);
        if (waiting != previewReads.end()) return waiting->unread;
        if (activePreviewRead && same(*activePreviewRead)) return activePreviewRead->unread;
        return row.unread;
    }
    HWND button(int command) const {
        for (size_t i = 0; i < std::size(tools); ++i) {
            if (tools[i].command == command) return buttons[i];
        }
        return nullptr;
    }
    const ViewRow* view_row(int index, bool fetch = true);
    const Row* selected() {
        if (reader) return &*reader;
        const auto* item = view_row(messageList.selected());
        return item ? &item->row : nullptr;
    }
    SummaryFilter summary_filter() const { return {listFolder,listQuery,listUnread,listAscending,listOrder,listWholeMailbox,listField}; }
};

NOTIFYICONDATAW tray_icon(HWND window) {
    NOTIFYICONDATAW icon{};
    icon.cbSize = sizeof(icon);
    icon.hWnd = window;
    icon.uID = trayIconId;
    return icon;
}

bool add_tray_icon(App& a) {
    if (a.trayInstalled) return true;
    auto icon = tray_icon(a.window);
    icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    icon.uCallbackMessage = trayEvent;
    icon.hIcon = ui::load_tray_icon(GetModuleHandleW(nullptr),120);
    if (!icon.hIcon) icon.hIcon = reinterpret_cast<HICON>(GetClassLongPtrW(a.window,GCLP_HICONSM));
    if (!icon.hIcon) icon.hIcon = reinterpret_cast<HICON>(GetClassLongPtrW(a.window,GCLP_HICON));
    wcscpy_s(icon.szTip,appName);
    a.trayInstalled = Shell_NotifyIconW(NIM_ADD,&icon) != FALSE;
    if (a.trayInstalled) {
        icon.uVersion = NOTIFYICON_VERSION_4;
        a.trayVersionFour = Shell_NotifyIconW(NIM_SETVERSION,&icon) != FALSE;
    }
    return a.trayInstalled;
}

void remove_tray_icon(App& a) {
    if (!std::exchange(a.trayInstalled,false)) return;
    auto icon = tray_icon(a.window);
    Shell_NotifyIconW(NIM_DELETE,&icon);
}

void restore_mail_window(HWND window) {
    if (IsIconic(window)) ShowWindow(window,SW_RESTORE);
    else if (!IsWindowVisible(window)) ShowWindow(window,SW_SHOW);
    const auto popup = GetLastActivePopup(window);
    SetForegroundWindow(popup && IsWindowVisible(popup) && !IsWindowEnabled(window) ? popup : window);
}

void tray_menu(App& a,POINT point) {
    Menu menu;
    menu.add(trayOpen,L"메일 창 열기");
    menu.add(exitApplication,L"앱 종료",IsWindowEnabled(a.window) ? 0 : MF_GRAYED);
    SetMenuDefaultItem(menu.handle,trayOpen,FALSE);
    SetForegroundWindow(a.window);
    const auto selected = ui::track_popup_menu(a.core,menu.handle,TPM_RETURNCMD | TPM_RIGHTBUTTON,
        point.x,point.y,a.window,{{trayOpen,ToolIcon::mailInbox},{exitApplication,ToolIcon::close}});
    PostMessageW(a.window,WM_NULL,0,0);
    if (selected) PostMessageW(a.window,WM_COMMAND,selected,0);
}

bool reopen_hidden_mail_window() {
    HWND window{};
    while ((window = FindWindowExW(nullptr,window,mainClass,appName))) {
        if (IsWindowVisible(window)) continue;
        const auto profile = data_directory().native();
        COPYDATASTRUCT data{trayHandoff,static_cast<DWORD>(profile.size()*sizeof(wchar_t)),
            const_cast<wchar_t*>(profile.data())};
        DWORD process{};
        GetWindowThreadProcessId(window,&process);
        AllowSetForegroundWindow(process);
        DWORD_PTR restored{};
        if (SendMessageTimeoutW(window,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&data),SMTO_ABORTIFHUNG,300,&restored)
            && restored) return true;
    }
    return false;
}

std::wstring display_folder(const App& a, std::string_view path) {
    if (a.normalizedPst) return default_folder(path) ? folder_label(path) : wide(path);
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

const ViewRow* App::view_row(int index, bool fetch) {
    if (index < 0 || index >= messageCount) return nullptr;
    const int start = index - index % pageSize;
    auto page = pages.find(start);
    if (page == pages.end()) {
        if (!fetch) return nullptr;
        std::optional<SummaryCursor> after;
        const auto previous = pages.find(start - pageSize);
        if (version != unavailableMailboxRevision && previous != pages.end() && previous->second.rows.size() == pageSize)
            after.emplace(previous->second.lastDate,previous->second.rows.back().row.id,version);
        const auto length = static_cast<size_t>(std::min(pageSize,messageCount-start));
        std::optional<SummaryDayRange> days;
        if (version != unavailableMailboxRevision && listQuery.empty() && listOrder == SummaryOrder::date) {
            const auto first = messageList.group_at(start);
            const auto last = messageList.group_at(start + static_cast<int>(length) - 1);
            if (first && last && first->key.size() == 8 && last->key.size() == 8)
                days.emplace(first->key,last->key,start - first->first,version);
        }
        auto rows = listIds.empty() ? store->summaries(summary_filter(),static_cast<int>(length),start,messageCount,after,days)
            : store->summaries_by_id(listFolder,std::span(listIds).subspan(static_cast<size_t>(start),length),listWholeMailbox);
        ViewPage values;
        const bool readOnly = store->is_read_only();
        if (!rows.empty()) values.lastDate = rows.back().sortedDate;
        values.rows.reserve(rows.size());
        for (auto& summary : rows) {
            auto& row = summary.row;
            if (!row.id) { values.rows.emplace_back(); continue; }
            const bool sentFolder = listOrder == SummaryOrder::recipients ||
                ((listOrder == SummaryOrder::date || listOrder == SummaryOrder::subject) && recipient_column(row.folder));
            auto party = one_line(sentFolder ? row.recipients : row.sender);
            if (!sentFolder) {
                if (const auto address = party.rfind(L" <"); address != party.npos && party.ends_with(L">"))
                    party.resize(address);
            }
            if (party.empty()) party = sentFolder ? L"(받는 사람 없음)" : L"(보낸 사람 없음)";
            auto title = one_line(row.subject);
            if (title.empty()) title = L"(제목 없음)";
            MessageListRow item{std::move(party),std::move(title),summary_time(summary.sortedDate),
                displayed_unread(row),displayed_flagged(row),row.folder == trash ||
                    (!row.local_mail_state() && remote_trash_folder(row.folder)),
                listWholeMailbox ? display_folder(*this,row.folder) : L"",readOnly};
            values.rows.push_back({std::move(row),std::move(item)});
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
    return relative < page->second.rows.size() && page->second.rows[relative].row.id ? &page->second.rows[relative] : nullptr;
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
    SetWindowTextW(a.expandMetadata,expanded ? L"주소 정보 접기" : L"주소 정보 펼치기");
    ui::update_tooltip(a.expandMetadata,expanded ? L"주소 정보 접기" : L"보낸 사람, 받는 사람, 참조 보기");
    (void)ui::style_tool_button(a.expandMetadata,a.paper,expanded ? ToolIcon::up : ToolIcon::down,ToolLabel::iconOnly);
}

void render_mail_addresses(App& a) {
    a.previewPartyPending = false;
    a.metadataMeasureWidth = -1;
    const auto party = wide(a.previewParty);
    const auto primary = a.previewOutgoing ? L"받는 사람  " : L"보낸 사람  ";
    if (!a.recipientsExpanded) {
        ui::show_mail_addresses(a.metadata,a.paper,primary,party);
    } else if (a.mailAddresses) {
        const auto from = wide(a.mailAddresses->from), to = wide(a.mailAddresses->to);
        const auto cc = wide(a.mailAddresses->cc);
        const auto bcc = a.previewOutgoing ? wide(a.mailAddresses->bcc) : std::wstring{};
        const ui::MailAddressField fields[]{
            {L"보낸 사람  ",from.empty() ? L"—" : std::wstring_view(from)},
            {L"받는 사람  ",to.empty() ? L"—" : std::wstring_view(to)},
            {L"참조  ",cc},
            {L"숨은 참조  ",bcc}
        };
        std::array<ui::MailAddressField,std::size(fields)> visible;
        auto end = std::ranges::copy_if(fields,visible.begin(),[](const auto& field) { return !field.addresses.empty(); }).out;
        ui::show_mail_addresses(a.metadata,a.paper,std::span(visible.begin(),end));
    } else {
        const ui::MailAddressField fields[]{
            {primary,party},
            {L"",a.addressesFailed ? L"주소 정보를 읽을 수 없습니다." : L"주소 정보를 불러오는 중…"}
        };
        ui::show_mail_addresses(a.metadata,a.paper,fields);
    }
}

void request_mail_addresses(App& a) {
    if (!a.recipientsExpanded || !a.previewId || a.mailAddresses || a.addressesWorker.joinable()) return;
    a.addressesFailed = false;
    a.addressesWorker = std::jthread([&a,database=a.database,id=a.previewId,sequence=a.previewSequence]
                                    (std::stop_token stop) {
        a.receivedAddresses.reset();
        try {
            if (!stop.stop_requested()) a.receivedAddresses = Store::read_mail_addresses(database,id);
        } catch (const std::exception&) {}
        a.addressesSequence = sequence;
        PostMessageW(a.window,addressesReady,0,0);
    });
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
    if (!a.previewPreparing && !a.htmlVisible && a.previewId &&
        (a.preview.needs_width() || !a.previewImages.items.empty()) && !a.previewQueued &&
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

void layout_reading(App& a, std::span<const ui::WindowPlacement> panes = {}) {
    if (a.pendingSubject) {
        if (window_text(a.subject) != *a.pendingSubject) SetWindowTextW(a.subject,a.pendingSubject->c_str());
        a.pendingSubject.reset();
    }
    if (a.previewPartyPending) render_mail_addresses(a);
    if (std::exchange(a.previewDatePending,false)) {
        SetWindowTextW(a.previewDate,display_date(a.previewDateValue).c_str());
        measure_preview_date(a);
    }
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
    // Lay out the blank pane at the ordinary HTML viewport size so that
    // first selection does not have to reallocate the compositor surface.
    const int partyTop = showDate || !hasMessage ? date.bottom + 2*gap : dateTop;
    const int top = partyTop + gap;
    const int buttonSize = c.px(ui::metrics::compactToolbarControl);
    const bool attachments = hasMessage && !a.previewImages.attachments.empty();
    const int itemHeight = c.px(ui::compactMailAttachmentTileHeight);
    const int cellsLeft = std::min(left + c.px(91),right - 1);
    const int bandRight = std::max(cellsLeft+1,right-gap);
    const bool showSave = bandRight-cellsLeft >= c.px(88);
    const int cellsRight = bandRight - (showSave ? buttonSize + gap : 0);
    const int available = cellsRight - cellsLeft;
    const int tileWidth = std::min(c.px(ui::mailAttachmentTileWidth),available);
    const bool scrollingFiles = attachments && a.previewImages.attachments.size() > static_cast<size_t>(available / tileWidth);
    const int attachmentHeight = itemHeight + (scrollingFiles && c.high_contrast() ? GetSystemMetricsForDpi(SM_CYHSCROLL,c.dpi()) : 0);
    const bool imageOptions = hasMessage && a.imageOptionsVisible && a.previewImages.html.externalImages;
    const bool readingFormat = hasMessage && !a.previewImages.html.body.empty();
    const int formatHeight = c.px(ui::metrics::toolbarButton);
    const int formatWidth = c.px(150);
    // Keep the renderer at its final size while the selected row is read.
    // Hiding and restoring the format bar otherwise resizes the Chromium
    // surface twice and forces it to reflow the outgoing document.
    const int bodyOptionsHeight = readingFormat || imageOptions || !hasMessage || a.previewPreparing
        ? formatHeight + gap : 0;
    const int belowMetadata = c.px(2) + gap + margin
        + (attachments ? attachmentHeight + 3*gap + margin + c.px(1) : 0)
        + bodyOptionsHeight
        + (a.readerFind.open ? actionHeight + 3*gap : 0);
    const auto bodyRoom = a.readingArea.bottom - top - margin - belowMetadata - c.px(100);
    const int maxLines = std::max<int>(1,bodyRoom / line);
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
    const int metadataRight = std::max(fieldLeft+1,fieldRight-buttonSize-gap);
    const int measureWidth = metadataRight - fieldLeft;
    const bool needsScrollbar = a.recipientsExpanded && a.metadataLines > maxLines;
    const bool measure = hasMessage && (a.metadataMeasureWidth != measureWidth || needsScrollbar != a.metadataScrollbar);
    if (measure) {
        a.metadataMeasureWidth = measureWidth;
        a.metadataLines = measureMetadata(metadataRight);
        const bool scrolling = a.recipientsExpanded && a.metadataLines > maxLines;
        if (scrolling != a.metadataScrollbar) {
            a.metadataScrollbar = scrolling;
            ShowScrollBar(a.metadata,SB_VERT,scrolling);
            a.metadataLines = measureMetadata(metadataRight);
        }
    }
    const auto lines = a.metadataLines;
    const int displayed = std::clamp(lines,1,a.recipientsExpanded ? maxLines : std::min(maxLines,2));
    int y = top + displayed * line + c.px(2);
    const RECT metadata{fieldLeft,top,metadataRight,y};
    a.partyBand = {left,partyTop,right,std::max(y + gap,partyTop + buttonSize + 2*gap)};
    y = a.partyBand.bottom;
    RECT expand{};
    if (hasMessage) expand = {fieldRight-buttonSize,partyTop+gap,fieldRight,partyTop+gap+buttonSize};
    y += margin;
    const int show = hasMessage ? 1 : -1;
    RECT attachmentsArea{}, saveAttachmentArea{};
    a.attachmentLabel = a.attachmentBand = a.bodyRule = {};
    if (attachments) {
        if (a.attachmentTileWidth != tileWidth) {
            a.attachmentTileWidth = tileWidth;
            SendMessageW(a.attachmentFiles,LB_SETCOLUMNWIDTH,tileWidth,0);
        }
        a.attachmentBand = {left,y,right,y + attachmentHeight + 2 * gap};
        a.attachmentLabel = {fieldLeft,y + gap,cellsLeft - gap,y + gap + itemHeight};
        attachmentsArea = {cellsLeft,y + gap,cellsRight,y + gap + attachmentHeight};
        if (showSave) {
            const auto buttonTop = attachmentsArea.top + (itemHeight-buttonSize)/2;
            saveAttachmentArea = {bandRight-buttonSize,buttonTop,bandRight,buttonTop+buttonSize};
        }
        y = a.attachmentBand.bottom + margin;
        a.bodyRule = {left,y,right,y+c.px(1)};
        y = a.bodyRule.bottom + gap;
    }
    RECT imageOptionsArea{}, readingFormatArea{};
    auto optionLeft = left;
    if (readingFormat) {
        const int width = imageOptions ? std::min(formatWidth,std::max(1,(right-left-gap)/2)) : formatWidth;
        readingFormatArea = {left,y,std::min<int>(right,left+width),y+formatHeight};
        optionLeft = readingFormatArea.right + gap;
    }
    if (imageOptions) {
        imageOptionsArea = {optionLeft,y,std::min<int>(right,optionLeft+formatWidth),y+formatHeight};
    }
    y += bodyOptionsHeight;
    auto& find = a.readerFind;
    RECT previousMatch{}, nextMatch{}, closeFind{}, findStatus{}, findField{};
    find.bar = find.input = {};
    if (find.open) {
        const int size = c.px(ui::metrics::compactToolbarControl);
        const int findTop = y + gap;
        auto edge = right - gap;
        const auto button = [&] {
            const RECT area{edge-size,findTop,edge,findTop+size};
            edge = area.left - gap;
            return area;
        };
        closeFind = button();
        nextMatch = button();
        previousMatch = button();
        findStatus = {std::max<int>(left+c.px(108),edge-c.px(124)),findTop,edge,findTop+size};
        find.input = {left+gap,findTop,std::max<LONG>(left+gap+1,findStatus.left-gap),findTop+size};
        findField = {std::min<LONG>(find.input.right,find.input.left+c.px(22)),findTop+c.px(3),
            std::max<LONG>(find.input.left,find.input.right-gap),findTop+size-c.px(3)};
        find.bar = {left,y,right,findTop+size+gap};
        y = find.bar.bottom + gap;
    }
    a.readingBody = {left,y,right,std::max<int>(y,a.readingArea.bottom - margin)};
    if (hasMessage && a.htmlVisible && GetFocus() == a.body) {
        // Move focus while the text fallback is still visible. Hiding it first drops keyboard focus.
        a.htmlPreview.layout(a.readingBody,true);
        (void)a.htmlPreview.focus();
    }
    const ui::WindowPlacement controls[]{
        {a.openSelected,{actionsLeft,actionsTop,openEnd,actionsBottom}},
        {a.readingReply,{replyStart,actionsTop,replyEnd,actionsBottom}},
        {a.readingReplyAll,{replyAllStart,actionsTop,replyAllEnd,actionsBottom}},
        {a.readingForward,{replyAllEnd+gap,actionsTop,replyAllEnd+gap+actionWidth,actionsBottom}},
        {a.subject,{left,subjectTop,right,subjectBottom},show},
        {a.metadata,metadata,show},
        {a.expandMetadata,expand,show},
        {a.previewDate,date,showDate ? 1 : -1},
        {a.attachmentFiles,attachmentsArea,attachments ? 1 : -1},
        {a.saveSelectedAttachment,saveAttachmentArea,IsRectEmpty(&saveAttachmentArea) ? -1 : 1},
        {a.readingFormat,readingFormatArea,readingFormat ? 1 : -1},
        {a.externalImages,imageOptionsArea,imageOptions ? 1 : -1},
        {find.field,findField,find.open ? 1 : -1},
        {find.status,findStatus,find.open ? 1 : -1},
        {find.previous,previousMatch,find.open ? 1 : -1},
        {find.next,nextMatch,find.open ? 1 : -1},
        {find.close,closeFind,find.open ? 1 : -1},
        {a.previewCover,a.readingBody,!hasMessage || a.previewPreparing ? 1 : -1},
        {a.body,a.readingBody,hasMessage && !a.htmlVisible && !a.previewPreparing ? 1 : -1}
    };
    std::array<ui::WindowPlacement,std::size(controls) + 11> batch{};
    auto tail = std::ranges::copy(panes,batch.begin()).out;
    tail = std::ranges::copy(controls,tail).out;
    // First selection reveals several header controls. Invalidate their
    // combined area once instead of repainting the pane after each move.
    if (panes.empty() && hasMessage && !(GetWindowLongPtrW(a.subject,GWL_STYLE) & WS_VISIBLE)) {
        const ui::PaneLayoutPaint paint(a.subject);
        ui::place_windows(std::span(batch.begin(),tail));
        paint.repaint(a.readingArea);
    } else ui::place_windows(std::span(batch.begin(),tail));
    a.htmlPreview.layout(a.readingBody,hasMessage && a.htmlVisible);
    if (hasMessage) {
        RECT format{};
        GetClientRect(a.metadata,&format);
        RECT previous{};
        SendMessageW(a.metadata,EM_GETRECT,0,reinterpret_cast<LPARAM>(&previous));
        if (!EqualRect(&format,&previous))
            SendMessageW(a.metadata,EM_SETRECTNP,0,reinterpret_cast<LPARAM>(&format));
    }
    queue_preview(a);
    if (panes.empty()) RedrawWindow(a.window,&a.readingArea,nullptr,RDW_INVALIDATE | RDW_NOCHILDREN | RDW_NOERASE);
}

void style_list_controls(App& a);

void style_additional_header(App& a) {
    (void)ui::style_tool_button(a.additionalHeader,a.core,a.additionalOpen ? ToolIcon::down : ToolIcon::next,
                                ToolLabel::besideIcon);
}

LONG visible_folder_rows(HWND tree,HTREEITEM root,LONG limit) {
    LONG rows = 0;
    for (auto node = root ? root : TreeView_GetRoot(tree); node && rows < limit;) {
        TVITEMEXW size{};
        size.mask = TVIF_INTEGRAL;
        size.hItem = node;
        TreeView_GetItem(tree,&size);
        rows += std::max(1,size.iIntegral);
        const auto child = TreeView_GetItemState(tree,node,TVIS_EXPANDED) & TVIS_EXPANDED
            ? TreeView_GetChild(tree,node) : nullptr;
        if (child) { node = child; continue; }
        while (node != root && !TreeView_GetNextSibling(tree,node)) node = TreeView_GetParent(tree,node);
        node = node == root ? nullptr : TreeView_GetNextSibling(tree,node);
    }
    return std::min(rows,limit);
}

void layout_folder_trees(App& a) {
    const LONG top = a.navigationHeader.bottom;
    const LONG bottom = std::max(top,a.statusArea.top);
    const LONG width = a.navigationHeader.right;
    LONG split = bottom;
    LONG gripHeight = 0, headerHeight = 0;
    if (TreeView_GetRoot(a.additionalFolders) && bottom > top) {
        const LONG row = std::max(1,TreeView_GetItemHeight(a.additionalFolders));
        const LONG available = bottom - top;
        headerHeight = std::min(row,available);
        gripHeight = a.additionalOpen ? std::min<LONG>(a.core.px(ui::metrics::paneDivider),available-headerHeight) : 0;
        const LONG primaryRows = visible_folder_rows(a.folders,a.primaryHeading,10);
        const LONG primarySpace = primaryRows * TreeView_GetItemHeight(a.folders);
        const LONG rowsAvailable = std::max(0L,(available-primarySpace-headerHeight-gripHeight)/row);
        const LONG rows = visible_folder_rows(a.additionalFolders,nullptr,rowsAvailable);
        const LONG minimumPrimary = std::min(available-headerHeight-gripHeight,2L*TreeView_GetItemHeight(a.folders));
        const LONG minimumAdditional = std::min(headerHeight+gripHeight+row,available-minimumPrimary);
        const LONG height = a.additionalOpen && a.preferredAdditionalHeight
            ? std::clamp<LONG>(a.core.px(a.preferredAdditionalHeight),minimumAdditional,
                               std::max(minimumAdditional,available-minimumPrimary))
            : headerHeight+gripHeight+(a.additionalOpen ? rows*row : 0);
        split -= std::min(available,height);
    }
    a.displayedAdditionalHeight = a.core.dip(bottom-split);
    const bool resizing = a.resizing == ResizeTarget::additional;
    const ui::PaneLayoutPaint primary(resizing ? a.folders : nullptr);
    const ui::PaneLayoutPaint secondary(resizing ? a.additionalFolders : nullptr);
    const LONG headerBottom = split+gripHeight+headerHeight;
    const ui::WindowPlacement trees[]{
        {a.folders,{0,top,width,split}},
        {a.additionalBar,{0,split,width,split+gripHeight},gripHeight ? 1 : -1},
        {a.additionalHeader,{0,split+gripHeight,width,headerBottom},headerHeight ? 1 : -1},
        {a.additionalFolders,{0,headerBottom,width,bottom},headerBottom < bottom ? 1 : -1}
    };
    ui::place_windows(trees);
    RECT damage{0,top,width,bottom};
    if (resizing) primary.repaint(damage);
    else if (a.resizing != ResizeTarget::navigation) InvalidateRect(a.window,&damage,FALSE);
}

void layout_mail_status(App& a) {
    const auto& c = a.core;
    const auto& area = a.statusArea;
    const auto margin = c.px(ui::space::sm);
    const auto gap = c.px(ui::space::sm);
    const auto statusRight = area.right - margin;
    const auto clockLeft = statusRight - c.px(143);
    const auto cacheLeft = clockLeft - c.px(c.dip(area.right) < 820 ? 175 : 248);
    const auto buttonRight = cacheLeft - gap;
    const auto buttonLeft = buttonRight - c.px(85);
    const bool undoVisible = (GetWindowLongPtrW(a.undoButton,GWL_STYLE) & WS_VISIBLE) != 0;
    const auto top = area.top + c.px(1);
    const ui::WindowPlacement controls[]{
        {a.status,{margin,top,(undoVisible ? buttonLeft : cacheLeft) - gap,area.bottom}},
        {a.undoButton,{buttonLeft,top + c.px(1),buttonRight,area.bottom - c.px(1)}},
        {a.cacheStatus,{cacheLeft,top,clockLeft-gap,area.bottom}},
        {a.clockStatus,{clockLeft,top,statusRight,area.bottom}}
    };
    ui::place_windows(controls);
}

void update_trash_undo(App& a) {
    if (!a.undoButton) return;
    const bool visible = a.undoTrash && same_store_path(a.database,a.undoTrash->database);
    if (visible != ((GetWindowLongPtrW(a.undoButton,GWL_STYLE) & WS_VISIBLE) != 0)) {
        if (!visible && GetFocus() == a.undoButton) SetFocus(a.list);
        ShowWindow(a.undoButton,visible ? SW_SHOWNA : SW_HIDE);
        layout_mail_status(a);
    }
    if (visible) ui::set_tool_button_enabled(a.undoButton,!a.worker.joinable() && !a.pendingMailboxOpen);
}

void layout(App& a, bool panesOnly = false) {
    if (!a.body) return;
    const ui::PaneLayoutPaint paint(panesOnly ? a.folders : nullptr);
    const ui::PaneLayoutPaint paintAdditional(panesOnly ? a.additionalFolders : nullptr);
    RECT r{};
    GetClientRect(a.window, &r);
    const auto& c = a.core;
    if (a.reader) {
        a.readingHeader = {0,0,r.right,c.px(ui::details_header_height(c))};
        const auto bottom = std::max(a.readingHeader.bottom,r.bottom-c.px(ui::metrics::detailsHeader));
        a.readingArea = {r.left,r.top,r.right,bottom};
        a.statusArea = {0,bottom,r.right,r.bottom};
        const auto margin = c.px(ui::space::sm);
        const ui::WindowPlacement status[]{{a.status,{margin,bottom+c.px(1),r.right-margin,r.bottom}}};
        layout_reading(a,status);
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
        const int scopeWidth = a.searchField == SearchField::all ? 65 : 132;
        a.displayedSearch = std::min(a.preferredSearch,
            std::max(minSearch,width - margin * 2 - scopeWidth - c.dip(ui::ToolbarLayout::group_overhead(c,2))));
        a.toolbar.place(row, {{{a.button(composeMail),81}},
                             {{a.button(replyMail),64},{a.button(replyAll),94},{a.button(forwardMail),64},{a.button(messageMenu),iconButton}},
                             {{a.button(sendDraft),93}},
                             {{a.search,a.displayedSearch,{26,6,ui::metrics::toolbarFieldResizeGrip + 2,5}},
                              {a.searchScope,scopeWidth}},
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
    const auto previousNavigationEdge = a.navigationDivider.left;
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
    const int buttonGap = c.px(2);
    const int allWidth = c.px(58), unreadWidth = c.px(82), sortWidth = c.px(110);
    const int directionWidth = c.px(ui::metrics::compactToolbarControl);
    const auto directionLeft = orderRight - directionWidth;
    const auto sortRight = directionLeft - buttonGap;
    const bool compact = sortRight - sortWidth - filterStart < allWidth + buttonGap + unreadWidth + c.px(ui::space::xs);
    if (compact != a.compactListControls) {
        a.compactListControls = compact;
        style_list_controls(a);
    }
    const int compactFilterWidth = c.px(28);
    const auto allEnd = filterStart + (compact ? compactFilterWidth : allWidth);
    const auto unreadStart = allEnd + buttonGap;
    const ui::WindowPlacement panes[]{
        {a.navigationBar,a.navigationDivider},
        {a.readingBar,a.readingDivider},
        {a.list,{listLeft,headerBottom,listRight,std::max<LONG>(headerBottom,c.px(bottom))}},
        {a.allFilter,{filterStart,filterTop,allEnd,filterBottom}},
        {a.unreadFilter,{unreadStart,filterTop,unreadStart + (compact ? compactFilterWidth : unreadWidth),filterBottom}},
        {a.dateOrder,{sortRight - (compact ? c.px(88) : sortWidth),filterTop,sortRight,filterBottom}},
        {a.direction,{directionLeft,filterTop,orderRight,filterBottom}}
    };
    if (!panesOnly) layout_mail_status(a);
    if (!panesOnly || a.resizing == ResizeTarget::navigation) layout_folder_trees(a);
    if (panesOnly && a.resizing == ResizeTarget::navigation) ui::place_windows(panes);
    else layout_reading(a,panes);
    if (panesOnly) {
        // The folder tree stays anchored on the left and has only a vertical scrollbar.
        // Include the old and new scrollbar strips along with the panes that moved.
        const LONG navigationDamage = std::max(0L,std::min(previousNavigationEdge,a.navigationDivider.left) -
            GetSystemMetricsForDpi(SM_CXVSCROLL,c.dpi()));
        const RECT work{a.resizing == ResizeTarget::reading ? a.listHeader.left : navigationDamage,c.px(top),
                        a.resizing == ResizeTarget::navigation ? a.readingArea.left : r.right,c.px(bottom)};
        paint.repaint(work);
    }
    else RedrawWindow(a.window,nullptr,nullptr,RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_NOERASE | RDW_FRAME);
}

void style_list_controls(App& a) {
    const auto filterStyle = a.compactListControls ? ToolLabel::iconOnly : ToolLabel::besideIcon;
    (void)ui::style_tool_button(a.allFilter,a.core,ToolIcon::mailInbox,filterStyle);
    (void)ui::style_tool_button(a.unreadFilter,a.core,ToolIcon::mailUnread,filterStyle);
    (void)ui::style_tool_button(a.dateOrder,a.core,ToolIcon::none,ToolLabel::menu);
    (void)ui::style_tool_button(a.direction,a.core,a.ascending ? ToolIcon::up : ToolIcon::down,ToolLabel::iconOnly);
    ui::set_tool_button_active(a.allFilter,!a.unreadOnly);
    ui::set_tool_button_active(a.unreadFilter,a.unreadOnly);
    constexpr const wchar_t* names[]{L"날짜",L"보낸 사람",L"받는 사람",L"제목"};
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
    if (a.additionalHeader) style_additional_header(a);
    for (const auto control : {a.folders,a.additionalFolders,a.status,a.cacheStatus,a.clockStatus,a.search,a.allFilter,a.unreadFilter,
                              a.dateOrder,a.direction,a.openSelected,a.readingReply,a.readingReplyAll,a.readingForward,a.undoButton})
        a.core.set_font(control);
    for (const auto control : {a.metadata,a.previewDate,a.expandMetadata,a.attachmentFiles,a.saveSelectedAttachment,a.readingFormat,
                              a.externalImages,a.body,a.previewCover})
        a.paper.set_font(control);
    a.paper.set_font(a.subject, ui::Type::title);
    if (a.reader) {
        a.core.set_font(a.readerFind.field);
        a.core.set_font(a.readerFind.status,ui::Type::caption);
        (void)ui::style_tool_button(a.readerFind.previous,a.core,ToolIcon::up,ToolLabel::iconOnly);
        (void)ui::style_tool_button(a.readerFind.next,a.core,ToolIcon::down,ToolLabel::iconOnly);
        (void)ui::style_tool_button(a.readerFind.close,a.core,ToolIcon::close,ToolLabel::iconOnly);
    }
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
    if (a.searchScope) (void)ui::style_tool_button(a.searchScope,a.core,ToolIcon::none,ToolLabel::menu);
    style_reading_actions(a);
    (void)ui::style_tool_button(a.expandMetadata,a.paper,a.recipientsExpanded ? ToolIcon::up : ToolIcon::down,
        ToolLabel::iconOnly);
    (void)ui::style_tool_button(a.externalImages,a.paper,ToolIcon::none,ToolLabel::menu);
    (void)ui::style_tool_button(a.readingFormat,a.paper,ToolIcon::none,ToolLabel::outlined);
    (void)ui::style_tool_button(a.saveSelectedAttachment,a.paper,ToolIcon::save,ToolLabel::iconOnly);
    if (!a.reader) {
        (void)ui::style_tool_button(a.undoButton,a.core,ToolIcon::restore,ToolLabel::outlined);
        style_list_controls(a);
        a.messageList.appearance();
        ui::style_tree(a.core,a.folders,120,50);
        ui::style_tree(a.core,a.additionalFolders,120,50);
    }
    (void)ui::style_scrollbars(a.paper,a.body);
    SendMessageW(a.body,EM_SETBKGNDCOLOR,0,ui::documentPaper);
    (void)ui::style_scrollbars(a.paper,a.metadata);
    SendMessageW(a.metadata,EM_SETBKGNDCOLOR,0,a.paper.colors().subtle);
    (void)ui::style_scrollbars(a.paper,a.attachmentFiles);
    SendMessageW(a.attachmentFiles,LB_SETITEMHEIGHT,0,a.paper.px(ui::compactMailAttachmentTileHeight));
    if (const auto images = a.reader ? nullptr : ui::make_tool_images(a.folders,a.core,folderGlyphs,ui::metrics::commandIcon,true)) {
        TreeView_SetImageList(a.folders,images,TVSIL_NORMAL);
        TreeView_SetImageList(a.additionalFolders,images,TVSIL_NORMAL);
        if (a.folderIcons) ImageList_Destroy(a.folderIcons);
        a.folderIcons = images;
    }
    a.core.release_previous_fonts();
    a.paper.release_previous_fonts();
    layout(a);
}
void enable_commands(App& a) {
    update_trash_undo(a);
    const bool multiple = !a.pendingMailboxOpen && a.messageList.selection_count() > 1;
    const auto* row = multiple || a.pendingMailboxOpen ? nullptr : a.selected();
    const bool item = row != nullptr;
    for (const int id : {replyMail, replyAll, forwardMail})
        ui::set_tool_button_enabled(a.button(id), item);
    ui::set_tool_button_enabled(a.button(messageMenu),item || (multiple && !a.worker.joinable()));
    ui::set_tool_button_enabled(a.button(sendDraft), row && row->folder == drafts && row->account.empty() &&
                                !a.worker.joinable() && !a.store->is_read_only());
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

std::string plain_preview_source(std::string_view source) {
    if (source.starts_with("\xef\xbb\xbf")) source.remove_prefix(3);
    const auto first = source.find_first_not_of(" \t\r\n");
    if (first != source.npos && source[first] == '<') {
        const auto prefix = source.substr(first,std::min<size_t>(64,source.size()-first));
        const auto starts = [&](std::string_view marker) {
            if (prefix.size() < marker.size() || _strnicmp(prefix.data(),marker.data(),marker.size()) != 0) return false;
            return marker.back() == '!' || prefix.size() == marker.size() ||
                std::string_view(" >\t\r\n/").find(prefix[marker.size()]) != std::string_view::npos;
        };
        for (const std::string_view marker : {"<!doctype","<html","<head","<body","<div","<table","<p","<span","<h1","<!"}) {
            if (starts(marker)) return html_image_text(source,{});
        }
    }
    return std::string(source);
}

void render_preview(App& a, bool preserveScroll) {
    KillTimer(a.window,previewTimer);
    a.previewQueued = false;
    a.previewWidth = preview_width(a);
    a.previewFontDpi = static_cast<int>(a.paper.dpi());
    if (a.htmlVisible || a.previewPreparing) return;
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
    if (stream.dwError) SetWindowTextW(a.body,wide(plain_preview_source(a.previewSource)).c_str());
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

void clear_reader_text_match(App& a) {
    auto& find = a.readerFind;
    if (find.match.cpMax >= 0) {
        const CHARRANGE caret{find.match.cpMax,find.match.cpMax};
        SendMessageW(a.body,EM_EXSETSEL,0,reinterpret_cast<LPARAM>(&caret));
    }
    find.textMatch.clear();
    find.match = {-1,-1};
}

void find_in_reader(App& a,bool previous) {
    auto& find = a.readerFind;
    if (!find.open) return;
    KillTimer(a.window,readerFindTimer);
    const auto query = window_text(find.field);
    if (query.empty()) {
        a.htmlPreview.stop_find();
        clear_reader_text_match(a);
        SetWindowTextW(find.status,L"");
        return;
    }
    if (a.htmlVisible) {
        SetWindowTextW(find.status,L"찾는 중…");
        const auto report = [&a,query](int count) {
            if (!a.readerFind.open || !a.htmlVisible || window_text(a.readerFind.field) != query) return;
            const auto text = count < 0 ? L"HTML 검색 사용 불가" :
                count ? std::to_wstring(count) + L"개 일치" : L"일치 없음";
            SetWindowTextW(a.readerFind.status,text.c_str());
        };
        if (!a.htmlPreview.find(query,previous,report)) report(-1);
        return;
    }
    const auto end = previous ? 0L : -1L;
    const auto first = previous ? static_cast<LONG>(GetWindowTextLengthW(a.body)) : 0L;
    const auto start = find.textMatch == query && find.match.cpMin >= 0
        ? (previous ? find.match.cpMin : find.match.cpMax) : first;
    FINDTEXTEXW match{{start,end},const_cast<wchar_t*>(query.c_str()),{}};
    const auto locate = [&] {
        return SendMessageW(a.body,EM_FINDTEXTEXW,previous ? 0 : FR_DOWN,reinterpret_cast<LPARAM>(&match)) >= 0;
    };
    bool found = locate();
    if (!found && start != first) {
        match.chrg.cpMin = first;
        found = locate();
    }
    if (found) {
        find.textMatch = query;
        find.match = match.chrgText;
        SendMessageW(a.body,EM_HIDESELECTION,FALSE,0);
        SendMessageW(a.body,EM_EXSETSEL,0,reinterpret_cast<LPARAM>(&find.match));
        SendMessageW(a.body,EM_SCROLLCARET,0,0);
    } else clear_reader_text_match(a);
    SetWindowTextW(find.status,found ? L"" : L"일치 없음");
}

void show_reader_find(App& a,bool show) {
    auto& find = a.readerFind;
    if (!a.reader || !a.previewId || (!show && !find.open)) return;
    const bool wasOpen = find.open;
    find.open = show;
    if (!show) {
        KillTimer(a.window,readerFindTimer);
        a.htmlPreview.stop_find();
        clear_reader_text_match(a);
    }
    layout(a);
    if (show) {
        SetFocus(find.field);
        SendMessageW(find.field,EM_SETSEL,0,-1);
        if (!wasOpen && GetWindowTextLengthW(find.field)) SetTimer(a.window,readerFindTimer,1,nullptr);
    } else if (!a.htmlVisible || !a.htmlPreview.focus()) SetFocus(a.body);
}

bool restore_recent_preview(App& a);
void start_preview_images(App& a,std::shared_ptr<App::RecentPreview> recent = {});

void retain_current_preview(App& a) {
    const auto& assets = a.previewImages;
    if (a.reader || a.viewRevisionSetupPending || !a.previewDocumentId || !a.htmlVisible ||
        a.previewPreparing || assets.html.body.empty() ||
        assets.attachments.size() > 64) return;
    constexpr size_t budget = 24 * 1024 * 1024;
    size_t cost = assets.html.body.capacity() + assets.html.organizedBody.capacity() +
        4 * (a.previewSource.capacity() + assets.body.capacity()) + assets.attachments.size() * 8192;
    if (assets.html.surface) cost += size_t(assets.html.surface->width) * assets.html.surface->height * 4;
    for (const auto& image : assets.html.images) cost += image.bytes.capacity();
    for (const auto& item : assets.items) cost += item.dib.capacity();
    if (cost > budget) return;
    auto& cache = a.recentPreviews;
    size_t total = cost;
    for (const auto& entry : cache) total += entry.cost;
    while (!cache.empty() && (total > budget || cache.size() >= 8)) {
        total -= cache.back().cost;
        cache.pop_back();
    }
    cache.push_front({a.previewDocumentId,a.previewContentRevision,cost,
        std::move(a.previewSource),std::move(a.preview),std::move(a.previewImages)});
}

void request_preview_images(App& a) {
    const bool interrupted = a.previewPreparing;
    KillTimer(a.window,capturePreviewTimer);
    ++a.previewSequence;
    a.previewRevisionPending = false;
    a.mailAddresses.reset();
    a.addressesFailed = false;
    if (a.addressesWorker.joinable()) a.addressesWorker.request_stop();
    if (a.previewId && a.recipientsExpanded) {
        request_mail_addresses(a);
        render_mail_addresses(a);
    }
    a.bodyWheelRemainder = 0;
    a.htmlPreview.clear(a.previewId != 0);
    a.htmlVisible = a.htmlRequested = a.htmlFailed = a.organizedHtml = a.imageOptionsVisible = a.externalImagesAllowed = false;
    a.previewImageKey.clear();
    a.previewImagePermission = external_images::Permission::inherit;
    const bool hadAttachments = !a.previewImages.attachments.empty() || a.previewAttachmentRevision.has_value();
    a.previewImages = {};
    a.previewAttachmentRevision.reset();
    if (hadAttachments) SendMessageW(a.attachmentFiles,LB_RESETCONTENT,0,0);
    a.selectedImage = -1;
    a.imagePending = a.loadingTextImages = false;
    if (a.imageCancel) a.imageCancel->request_stop();
    KillTimer(a.window,previewLoadTimer);
    a.previewPreparing = a.previewId != 0;
    InvalidateRect(a.previewCover,nullptr,FALSE);
    if (a.previewId) {
        if (restore_recent_preview(a)) return;
        // Coalesce only selections that interrupt work. A completed preview
        // must never put the next selection behind the keyboard repeat timer.
        const auto now = GetTickCount64();
        const auto previous = std::exchange(a.lastPreviewRequest,now);
        const bool burst = interrupted && !a.reader && previous && now - previous < 120;
        if (!burst || !SetTimer(a.window,previewLoadTimer,16,nullptr)) start_preview_images(a);
    }
}

std::wstring external_image_sender(const Row* row) {
    if (!row) return {};
    const auto addresses = fw3::contacts::parse(wide(row->sender));
    if (addresses.size() != 1 || !fw3::contacts::valid_email(addresses.front().email)) return {};
    auto email = addresses.front().email;
    if (!email.empty()) CharLowerBuffW(email.data(),static_cast<DWORD>(email.size()));
    return email;
}

std::wstring external_image_setting(std::wstring_view sender) {
    return L"ExternalImages-" + wide(sha256(utf8(sender)));
}

void present_recent_surface(App& a) {
    if (!a.previewImages.html.surface || IsWindowVisible(a.previewCover)) return;
    SetWindowPos(a.previewCover,HWND_TOP,0,0,0,0,SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    RedrawWindow(a.previewCover,nullptr,nullptr,RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOERASE);
}

void prepare_text_preview(App& a) {
    if (!a.previewImages.deferredTextImages) {
        render_preview(a,false);
        return;
    }
    a.previewPreparing = a.loadingTextImages = true;
    a.previewImages.html.surface.reset();
    start_preview_images(a);
}

void show_html_preview(App& a,bool allowImages) {
    if (a.loadingTextImages) {
        // A quick return to HTML supersedes the outstanding text conversion.
        ++a.previewSequence;
        a.loadingTextImages = a.imagePending = false;
        if (a.imageCancel) a.imageCancel->request_stop();
    }
    if (a.htmlFailed) a.htmlPreview.close();
    KillTimer(a.window,capturePreviewTimer);
    if (allowImages || a.organizedHtml != !a.previewImages.html.organizedBody.empty())
        a.previewImages.html.surface.reset();
    a.htmlRequested = true;
    a.previewPreparing = true;
    a.htmlVisible = false;
    present_recent_surface(a);
    const bool needsCover = !IsWindowVisible(a.previewCover);

    SetWindowTextW(a.readingFormat,a.organizedHtml ? L"원본 HTML 보기" :
        a.previewImages.html.organizedBody.empty() ? L"텍스트 본문 보기" : L"정리된 본문 보기");
    a.externalImagesAllowed = allowImages;
    SetWindowTextW(a.externalImages,allowImages ? L"외부 이미지 설정" : L"외부 이미지 표시");
    a.htmlPreview.show(a.window,a.previewCover,a.previewImages.html,a.organizedHtml,allowImages,a.previewImageKey,[&a](bool ready) {
        constexpr wchar_t loadFailure[] = L"원본 HTML을 열지 못해 텍스트 본문을 표시했습니다.";
        const bool failed = !ready;
        a.previewPreparing = false;
        if (ready && a.htmlFailed && window_text(a.status) == loadFailure) SetWindowTextW(a.status,L"");
        a.htmlFailed = failed;
        if (!ready) {
            a.htmlRequested = false;
            a.organizedHtml = false;
            SetWindowTextW(a.readingFormat,L"원본 HTML 다시 열기");
            SetWindowTextW(a.status,loadFailure);
        }
        a.htmlVisible = ready;
        a.imageOptionsVisible = ready;
        if (ready && !a.reader && !a.previewImages.html.surface && !a.externalImagesAllowed &&
            a.organizedHtml == !a.previewImages.html.organizedBody.empty())
            SetTimer(a.window,capturePreviewTimer,300,nullptr);
        if (!ready) prepare_text_preview(a);
        layout_reading(a);
        if (a.readerFind.open) SetTimer(a.window,readerFindTimer,1,nullptr);
    },htmlShortcut,htmlImageReady);
    // Use Chromium's parsing time to finish the header, rather than doing
    // RichEdit layout in front of the compositor's presentation callback.
    if (!a.htmlVisible && !a.htmlPreview.replacing_in_place() &&
        (needsCover || a.previewPartyPending || a.previewDatePending)) layout_reading(a);
    if (needsCover && !a.htmlVisible && a.previewImages.html.surface)
        RedrawWindow(a.previewCover,nullptr,nullptr,RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOERASE);
}

void toggle_reading_format(App& a) {
    if (a.previewImages.html.body.empty()) return;
    if (a.htmlRequested && !a.previewImages.html.organizedBody.empty()) {
        a.organizedHtml = !a.organizedHtml;
        show_html_preview(a,a.externalImagesAllowed);
        return;
    }
    if (!a.htmlRequested) {
        show_html_preview(a,a.externalImagesAllowed);
        return;
    }
    a.htmlPreview.clear();
    a.htmlVisible = a.htmlRequested = a.imageOptionsVisible = false;
    a.previewPreparing = false;
    SetWindowTextW(a.readingFormat,a.htmlFailed ? L"원본 HTML 다시 열기" : L"원본 HTML 보기");
    prepare_text_preview(a);
    layout_reading(a);
    if (a.readerFind.open) {
        a.readerFind.textMatch.clear();
        SetTimer(a.window,readerFindTimer,1,nullptr);
    }
}

void external_image_options(App& a) {
    using external_images::Permission;
    const auto generation = a.previewSequence;
    const auto sender = external_image_sender(a.selected());
    const auto setting = sender.empty() ? std::wstring{} : external_image_setting(sender);
    const bool senderAllowed = !setting.empty() && ui::read_setting(appName,setting.c_str(),0) != 0;
    enum : UINT { once = 1, always, block, stopSender };
    Menu menu;
    if (!a.externalImagesAllowed) menu.add(once,L"이 메일의 외부 이미지 표시 및 저장");
    if (!setting.empty() && !senderAllowed)
        menu.add(always,L"이 발신자의 외부 이미지 항상 표시");
    if (a.externalImagesAllowed) menu.add(block,L"이 메일의 외부 이미지 차단");
    if (senderAllowed) menu.add(stopSender,L"이 발신자의 자동 표시 해제");
    const auto selected = menu.show(a.window,a.externalImages,a.paper);
    if (generation != a.previewSequence) return;
    const auto remember = [&](Permission value) {
        if (!external_images::set_permission(a.previewImageKey,value))
            throw std::runtime_error("이 메일의 외부 이미지 설정을 저장하지 못했습니다.");
        a.previewImagePermission = value;
    };
    switch (selected) {
    case once:
        remember(Permission::allow);
        show_html_preview(a,true);
        break;
    case always: {
        const auto question = L"“" + sender + L"”에서 보낸 메일의 외부 이미지를 앞으로 항상 표시할까요?";
        if (MessageBoxW(a.window,question.c_str(),L"외부 이미지",
                        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) break;
        if (!ui::write_setting(appName,setting.c_str(),1)) throw std::runtime_error("외부 이미지 설정을 저장할 수 없습니다.");
        if (generation == a.previewSequence && a.previewImagePermission != Permission::block) show_html_preview(a,true);
        break;
    }
    case block:
        remember(Permission::block);
        show_html_preview(a,false);
        break;
    case stopSender:
        if (!ui::write_setting(appName,setting.c_str(),0)) throw std::runtime_error("외부 이미지 설정을 저장할 수 없습니다.");
        if (a.externalImagesAllowed && a.previewImagePermission != Permission::allow) show_html_preview(a,false);
        break;
    }
}

void show_preview_attachments(App& a,std::vector<MailAttachment> files,Id contentRevision) {
    if (files.empty() || !a.previewImages.attachments.empty()) return;
    a.previewAttachmentRevision = contentRevision;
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

bool restore_recent_preview(App& a) {
    auto& cache = a.recentPreviews;
    const auto found = std::ranges::find(cache,a.previewId,&App::RecentPreview::id);
    if (found == cache.end()) return false;
    auto entry = std::move(*found);
    cache.erase(found);
    if (a.viewRevisionSetupPending || a.store->try_content_revision(entry.id) != entry.revision) return false;
    if (entry.assets.html.externalImages) {
        // Reuse only parsed mail and a strictly offline viewport. Recheck both
        // message and sender policy before the live viewer can request an image.
        if (a.imageCancel) return false;
        a.previewImages.html.surface = entry.assets.html.surface;
        present_recent_surface(a);
        start_preview_images(a,std::make_shared<App::RecentPreview>(std::move(entry)));
        return true;
    }
    a.previewContentRevision = entry.revision;
    a.previewSource = std::move(entry.source);
    a.preview = std::move(entry.text);
    a.previewImages = std::move(entry.assets);
    auto files = std::exchange(a.previewImages.attachments,{});
    show_preview_attachments(a,std::move(files),entry.revision);
    a.organizedHtml = !a.previewImages.html.organizedBody.empty();
    show_html_preview(a,false);
    return true;
}

void start_preview_images(App& a,std::shared_ptr<App::RecentPreview> recent) {
    if (!a.previewId) return;
    if (a.imageCancel) {
        a.imagePending = true;
        a.imageCancel->request_stop();
        return;
    }
    a.imagePending = false;
    const auto* row = a.selected();
    const auto account = row ? row->account : std::string{};
    const auto source = row ? row->remoteId : std::string{};
    if (!a.previewReader || a.previewReader->file != a.database)
        a.previewReader = std::make_shared<App::PreviewReader>(a.database);
    if (!a.imageWorker.joinable()) {
        a.imageWorker = std::jthread([&a](std::stop_token shutdown) {
            const auto co = CoInitializeEx(nullptr,COINIT_MULTITHREADED);
            std::unique_lock lock(a.imageMutex);
            while (a.imageReady.wait(lock,shutdown,[&] { return bool(a.imageJob); })) {
                if (shutdown.stop_requested()) break;
                auto run = std::exchange(a.imageJob,{});
                lock.unlock();
                App::PreviewResult result;
                run(result);
                run = {};
                lock.lock();
                a.imageResult.emplace(std::move(result));
                PostMessageW(a.window,imagesDone,0,0);
            }
            lock.unlock();
            if (SUCCEEDED(co)) CoUninitialize();
        });
    }
    std::stop_source cancel;
    std::function<void(App::PreviewResult&)> job = [&a, reader = a.previewReader, id = a.previewId,
            generation = a.previewSequence,account,source,stop = cancel.get_token(),
            textView = a.loadingTextImages,recent = std::move(recent)](App::PreviewResult& result) {
        try {
            const auto& database = reader->file;
            if (recent) {
                result.revision = recent->revision;
                result.source = std::move(recent->source);
                result.text = std::move(recent->text);
                result.assets = std::move(recent->assets);
            } else {
                if (!reader->store)
                    reader->store = std::make_unique<Store>(database,true,500,Store::CacheUse::metadata,Store::OpenMode::readOnly);
                result.assets = read_preview_images(*reader->store,id,stop,textView,result.source,result.revision,[&](const auto& files) {
                    {
                        std::lock_guard lock(a.previewAttachmentsMutex);
                        a.receivedAttachments = App::AttachmentBatch{generation,result.revision,files};
                    }
                    PostMessageW(a.window,attachmentsReady,0,0);
                });
            }
            if (result.assets.html.externalImages && !result.assets.html.body.empty() && !stop.stop_requested()) {
                result.imageKey = external_images::message_key(database.native(),id,account,source,
                    result.assets.html.permissionDigest);
                result.permission = external_images::permission(result.imageKey);
            }
        }
        catch (const std::exception&) {
            result.assets = {};
            result.failed = true;
        }
        if (!recent && !stop.stop_requested()) {
            try {
                const auto plain = plain_preview_source(result.source);
                result.text.load(plain);
                if (!result.assets.body.empty()) {
                    result.assets.body = plain_preview_source(result.assets.body);
                    result.text.apply_assets(plain,result.assets);
                }
            } catch (const std::exception&) {
                result.text = {};
                result.failed = true;
            }
        }
        result.sequence = generation;
    };
    a.imageCancel.emplace(std::move(cancel));
    {
        const std::lock_guard lock(a.imageMutex);
        a.imageJob = std::move(job);
    }
    a.imageReady.notify_one();
}

void update_folder_status(App& a);

bool preview_content_changed(App& a) {
    if (a.reader) return false;
    const auto revision = a.store->try_content_revision(a.previewId);
    a.previewRevisionPending = !revision;
    return revision && *revision != a.previewContentRevision;
}

void selection(App& a, bool refreshed = false) {
    const auto* row = a.messageList.selection_count() > 1 ? nullptr : a.selected();
    bool relayout = false;
    bool scheduleHeader = false;
    if (row) {
        const bool changed = a.previewDocumentId != row->id;
        const bool resetAddresses = !a.previewDocumentId || (changed && a.recipientsExpanded);
        const bool wasHtml = a.htmlVisible;
        const bool first = !a.previewDocumentId;
        if (changed) expand_recipients(a,false);
        // Read the selected record while the UI formats its header.
        if (changed || (refreshed && !a.previewPreparing && preview_content_changed(a))) {
            if (changed) retain_current_preview(a);
            a.previewId = row->id;
            a.preview = {};
            a.previewSource.clear();
            a.previewDocumentId = row->id;
            request_preview_images(a);
            relayout = true;
        }
        // Start rendering the selected document while RichEdit formats its
        // header. A slow read still updates the header on the next frame.
        scheduleHeader = changed && !a.reader && a.previewPreparing && !a.htmlRequested &&
            (first || wasHtml || IsWindowVisible(a.previewCover));
        // A fast local replacement commits the header with the WebView.
        // If the read is still pending at the next frame, layout_reading
        // covers the outgoing document as usual.
        const bool inPlace = scheduleHeader && a.htmlPreview.replacing_in_place();
        if (scheduleHeader && !inPlace && !IsWindowVisible(a.previewCover))
            scheduleHeader = SetWindowPos(a.previewCover,HWND_TOP,0,0,0,0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != FALSE;
        auto subject = row->subject.empty() ? L"(제목 없음)" : wide(row->subject);
        if (inPlace) a.pendingSubject = std::move(subject);
        else {
            a.pendingSubject.reset();
            if (window_text(a.subject) != subject) SetWindowTextW(a.subject,subject.c_str());
        }
        const bool outgoing = recipient_column(row->folder);
        const auto& party = outgoing ? row->recipients : row->sender;
        if (resetAddresses || outgoing != a.previewOutgoing || party != a.previewParty) {
            a.previewOutgoing = outgoing;
            a.previewParty = party;
            a.previewPartyPending = true;
            relayout = true;
        }
        if (first || a.previewDateValue != row->date) {
            a.previewDateValue = row->date;
            a.previewDatePending = true;
            relayout = true;
        }
        const bool draft = row->folder == drafts && row->account.empty() && !a.store->is_read_only();
        const auto label = draft ? L"초안 편집" : a.reader ? L"편집용 초안" : L"메일 열기";
        if (window_text(a.openSelected) != label) {
            SetWindowTextW(a.openSelected,label);
            ui::update_tooltip(a.openSelected,draft ? L"메일 작성 창에서 초안 편집" :
                a.reader ? L"메일 작성 창에서 편집용 초안 열기" : L"별도 창에서 메일 읽기");
        }
    } else if (a.previewId) {
        a.pendingSubject.reset();
        a.previewPartyPending = a.previewDatePending = false;
        SetWindowTextW(a.subject, L"");
        SetWindowTextW(a.metadata, L"");
        SetWindowTextW(a.previewDate,L"");
        a.dateTextWidth = 0;
        SetWindowTextW(a.body,L"");
        a.renderedImages.clear();
        retain_current_preview(a);
        a.previewId = 0;
        a.previewDocumentId = 0;
        a.previewSource.clear();
        a.preview = {};
        a.metadataMeasureWidth = -1;
        a.metadataLines = 0;
        expand_recipients(a,false);
        request_preview_images(a);
        relayout = true;
    }
    if (!scheduleHeader || !a.headerFrame.request(a.window,selectionCommands,0)) {
        if (relayout) layout_reading(a);
        enable_commands(a);
    }
    if (!refreshed && !a.reader) update_folder_status(a);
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

constexpr auto previewReadCloseStatus = L"서버에 읽음 상태를 반영하고 닫는 중… 다시 닫으면 남은 변경을 취소합니다.";

void update_folder_status(App& a) {
    if (a.closeAfterPreviewReads) {
        if (window_text(a.status) != previewReadCloseStatus) SetWindowTextW(a.status,previewReadCloseStatus);
        return;
    }
    if (a.worker.joinable() || a.pendingMailboxOpen) return;
    const auto previous = window_text(a.status);
    if (!a.gmailReceiveProgress.empty()) {
        auto progress = a.gmailReceiveProgress.find(account_folder_root(a.folder));
        if (progress == a.gmailReceiveProgress.end()) progress = a.gmailReceiveProgress.begin();
        const auto& [account,counts] = *progress;
        const auto [done,total] = counts;
        const auto caption = wide(account) + L" 동기화 중 (" + std::to_wstring(done) + L"/" + std::to_wstring(total) + L")";
        if (previous != caption) SetWindowTextW(a.status,caption.c_str());
        return;
    }
    if (!a.jobStatus.empty() && previous == a.jobStatus) return;
    const auto current = std::ranges::find(a.mailboxFolders,a.database,&MailboxFolders::path);
    std::wstring prefix;
    if (!same_store_path(a.primaryDatabase,a.database) && account_folder_root(a.folder).empty() &&
        (current == a.mailboxFolders.end() || current->googleAccount.empty())) {
        const auto label = a.mailboxLabels.find(a.database);
        if (label != a.mailboxLabels.end()) prefix = label->second;
        if (prefix.empty()) prefix = a.database.stem().native();
        prefix += L" / ";
    }
    auto caption = prefix + (a.listWholeMailbox ? L"사서함 전체 검색" : display_folder(a,a.folder)) +
        (a.listQuery.empty() ? L"  ·  " : L"  ·  검색 결과 ") + std::to_wstring(a.messageCount) + L"개";
    if (a.store->is_read_only()) caption += L"  ·  읽기 전용";
    if (const auto issue = a.issue_for(account_folder_root(a.folder)); issue != ConnectionIssue::none)
        caption += std::wstring(L"  ·  ") + issue_label(issue) + L"  ·  설정에서 계정 연결 상태 확인";
    if (a.messageList.selection_count() > 1)
        caption += L"  ·  " + std::to_wstring(a.messageList.selection_count()) + L"통 선택";
    if (!a.listQuery.empty() && a.searchIndexMissing)
        caption += L"  ·  검색 인덱스 없음";
    if (a.activePreviewRead) caption += L"  ·  서버에 읽음 상태를 반영하는 중…";
    if (a.activeLocalMessageState || !a.localMessageStates.empty()) caption += L"  ·  메일 상태를 저장하는 중…";
    if (a.viewRevisionSetupPending) caption += L"  ·  사서함 변경 상태를 준비하는 중…";
    if (previous != caption) SetWindowTextW(a.status,caption.c_str());
}

void show_job_status(App& a,const std::wstring& status) {
    if (a.closeAfterPreviewReads) return;
    SetWindowTextW(a.status,status.c_str());
    if (!a.reader && SetTimer(a.window,jobStatusTimer,8000,nullptr)) a.jobStatus = status;
    else a.undoTrash.reset();
    update_trash_undo(a);
}

void update_cache_status(App& a) {
    std::wstring cacheText;
    if (a.searchCaching) cacheText = L"검색 인덱스 구축 중…";
    else if (a.contactsCaching)
        cacheText = L"주소록 수집 " + std::to_wstring(a.contactsProcessed.load(std::memory_order_relaxed)) + L"통";
    else {
        const auto bytes = a.store->cache_bytes();
        wchar_t cache[40]{};
        if (bytes >= 1024 * 1024) swprintf_s(cache,L"SQLite 캐시 %.1f MiB",bytes / (1024.0 * 1024.0));
        else swprintf_s(cache,L"SQLite 캐시 %d KiB",bytes / 1024);
        cacheText = cache;
        if (const auto limit = a.store->cache_limit_bytes())
            cacheText += L" / " + std::to_wstring(limit / (1024 * 1024)) + L" MiB";
        if (a.contactsRetry) cacheText += L" · 주소록 재시도 대기";
    }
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
    if (a.reader || a.namedMailbox) return;
    if (a.contactsWorker.joinable()) a.contactsRequested = true;
    else SetTimer(a.window,contactsTimer,delay,nullptr);
}

void start_contact_scan(App& a) {
    if (a.reader || a.contactsWorker.joinable()) return;
    a.contactsRequested = false;
    a.contactsRetry = false;
    a.contactsProcessed.store(0,std::memory_order_relaxed);
    a.contactsWorker = std::jthread([&a,active = a.database](std::stop_token stop) {
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        bool retry = false;
        bool notified = false;
        std::vector<fs::path> attempted;
        const auto scan = [&](const fs::path& path) {
            if (stop.stop_requested() || std::ranges::any_of(attempted,[&](const auto& previous) {
                return same_store_path(previous,path);
            })) return;
            try {
                attempted.push_back(path);
                const auto result = Store::scan_mailbox_contacts(path,stop,[&](Id rows) {
                    if (!rows && !notified) {
                        notified = true;
                        PostMessageW(a.window,contactsStarted,0,0);
                    }
                    a.contactsProcessed.fetch_add(rows,std::memory_order_relaxed);
                });
                retry |= result == Store::ContactScanResult::retry;
            } catch (const std::exception&) { retry = true; }
        };
        scan(active);
        if (!stop.stop_requested()) {
            try {
                for (const auto& path : connected_store_paths()) {
                    if (stop.stop_requested()) return;
                    scan(path);
                }
            } catch (const std::exception&) { retry = true; }
            try {
                for (const auto& account : gmail_accounts()) {
                    if (stop.stop_requested()) return;
                    scan(google_store_path(account));
                }
            } catch (const std::exception&) { retry = true; }
        }
        if (!stop.stop_requested()) PostMessageW(a.window,contactsDone,retry,0);
    });
}

bool same_view(const App& a,std::string_view search) {
    return a.listFolder == a.folder && a.listQuery == search && a.listUnread == a.unreadOnly &&
        a.listAscending == a.ascending && a.listOrder == a.order &&
        (search.empty() || a.listField == a.searchField) && a.listWholeMailbox == (!search.empty() && a.searchWholeMailbox);
}

void apply_rows(App& a,std::string_view search,const std::vector<DayGroup>& days,std::vector<Id> ids,Id version,
                Id selected,bool revealSelection,MessageListAnchor anchor,int fallback = -1,bool restoreBrowse = false) {
    const bool sameFolder = a.listFolder == a.folder;
    const bool preserveScroll = same_view(a,search) || (restoreBrowse &&
        (anchor.row >= 0 || (anchor.group && std::ranges::any_of(days,[&](const DayGroup& day) {
            return day.day == *anchor.group;
        }))));
    if (restoreBrowse) a.searchOrigin.reset();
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
        if (a.order == SummaryOrder::subject) label = L"제목순";
        else if (label.empty()) label = a.order == SummaryOrder::sender ? L"보낸 사람 없음" : L"받는 사람 없음";
        sections.push_back({day.day,std::move(label),available});
        count += available;
    }
    a.loading = true;
    if (!same_view(a,search) || a.version != version || a.messageCount != count || !a.listIds.empty() || !ids.empty())
        a.pages.clear();
    a.listIds = std::move(ids);
    a.listFolder = a.folder;
    a.listQuery = search;
    a.listField = a.searchField;
    a.listWholeMailbox = !search.empty() && a.searchWholeMailbox;
    a.listUnread = a.unreadOnly;
    a.listAscending = a.ascending;
    a.listOrder = a.order;
    a.messageCount = count;
    a.version = version;
    a.messageList.set_waiting(false);
    a.messageList.replace(std::move(sections),selected >= 0 && selected < count ? static_cast<int>(selected) : -1,
                          sameFolder,preserveScroll,revealSelection,anchor,fallback,a.listWholeMailbox);
    a.loading = false;
    selection(a,true);
    update_folder_status(a);
}

void cancel_search(App& a) {
    ++a.searchSequence;
    a.queuedSearch.reset();
    if (a.searchWorker.joinable()) a.searchWorker.request_stop();
}

void start_queued_search(App& a) {
    if (!a.queuedSearch || a.searchWorker.joinable()) return;
    auto request = std::move(*a.queuedSearch);
    a.queuedSearch.reset();
    a.searchWorker = std::jthread([&a,request=std::move(request),browseCache=a.folderBrowseCache,
                                 searchCache=a.mailSearchCache](std::stop_token stop) mutable {
        App::SearchResult result;
        result.request = std::move(request);
        try {
            if (result.request.uses_date_pages())
                result.browse = Store::browse_summaries(result.request.database,result.request.filter(),
                    result.request.browseSelection,stop,result.request.browseAnchor,browseCache.get());
            else result.matches = Store::search_summaries(result.request.database,result.request.filter(),stop,searchCache.get());
        } catch (const std::exception& error) {
            if (!stop.stop_requested()) result.error = wide(error.what());
        }
        result.cancelled = stop.stop_requested();
        a.receivedSearch = std::move(result);
        PostMessageW(a.window,searchDone,0,0);
    });
}

int action_fallback(const App& a,const ActionFocus& focus,std::string_view search) {
    if (a.folder != focus.folder || !same_view(a,search)) return -1;
    const bool originalSelection = focus.selectionVersion
        ? *focus.selectionVersion == a.messageList.selection_version()
        : focus.id && a.previewId == focus.id && a.messageList.selected() == focus.index;
    return originalSelection ? focus.index : -1;
}

void queue_background_rows(App& a) {
    a.backgroundRowsPending = true;
    if (!a.keptReadPreview && a.messageList.selection_count() <= 1)
        SetTimer(a.window,backgroundRowsTimer,backgroundRowsDelay,nullptr);
}

void focus_search_results(App& a) {
    if (GetFocus() != a.search || (!a.messageCount && !a.listQuery.empty())) return;
    if (a.messageList.selected() < 0 && !a.listQuery.empty()) a.messageList.select_first_visible();
    SetFocus(a.list);
}

void refresh_rows(App& a, Id reveal = 0, ActionFocus actionFocus = {},bool keepStartupSelection = false,
                  bool background = false) {
    if (background && a.keptReadPreview) return;
    a.keptReadPreview = 0;
    if (std::exchange(a.backgroundRowsPending,false)) KillTimer(a.window,backgroundRowsTimer);
    if (!keepStartupSelection) a.startupSelection.reset();
    const auto search = utf8(window_text(a.search));
    const bool wholeMailbox = !search.empty() && a.searchWholeMailbox;
    cancel_search(a);
    const bool switchingFolder = a.listFolder != a.folder;
    if (!a.reader) {
        if (switchingFolder || reveal || a.listUnread != a.unreadOnly ||
            a.listAscending != a.ascending || a.listOrder != a.order) a.searchOrigin.reset();
        const auto currentSelection = a.previewDocumentId ? a.previewId : 0;
        if (!search.empty() && !a.searchOrigin && same_view(a,{})) {
            App::BrowseLocation origin{currentSelection,0,a.messageList.viewport_anchor()};
            if (const auto* item = a.view_row(origin.viewport.row,false)) origin.anchor = item->row.id;
            if (!origin.anchor && !origin.viewport.group) {
                const auto group = a.messageList.group_at(std::max(0,origin.viewport.row));
                if (group) origin.viewport = {-1,0,std::string(group->key)};
            }
            a.searchOrigin = std::move(origin);
        }
        const bool restoreBrowse = search.empty() && a.searchOrigin.has_value();
        const auto requestedSelection = reveal ? reveal :
            restoreBrowse ? a.searchOrigin->selected : currentSelection;
        Id anchor = 0;
        int anchorRow = -1;
        if (restoreBrowse) anchor = a.searchOrigin->anchor;
        else if (!reveal && search.empty() && a.order == SummaryOrder::date && same_view(a,search)) {
            anchorRow = a.messageList.viewport_anchor().row;
            if (const auto* item = a.view_row(anchorRow,false)) anchor = item->row.id;
        }
        a.messageList.set_waiting(true);
        if (switchingFolder) {
            a.enterSearchResults = false;
            a.pages.clear();
            a.listIds.clear();
            a.messageCount = 0;
            a.loading = true;
            a.messageList.replace({},-1,false,false,false,{});
            a.loading = false;
            selection(a);
        }
        a.queuedSearch = App::SearchRequest{a.database,a.folder,search,a.unreadOnly,a.ascending,a.order,
            a.searchSequence,reveal,requestedSelection,anchor,std::move(actionFocus),wholeMailbox,restoreBrowse};
        a.queuedSearch->field = a.searchField;
        a.queuedSearch->browseAnchorRow = anchorRow;
        if (background) a.queuedSearch->backgroundSelectionVersion = a.messageList.selection_version();
        if (!a.worker.joinable() && (switchingFolder || !same_view(a,search))) SetWindowTextW(a.status,search.empty() ?
            L"메일 목록을 불러오는 중…" : wholeMailbox ? L"현재 사서함에서 메일 검색 중…" : L"현재 폴더에서 메일 검색 중…");
        start_queued_search(a);
        return;
    }
    selection(a,true);
}

void finish_search(App& a) {
    if (!a.searchWorker.joinable()) return;
    a.searchWorker.join();
    auto result = std::move(a.receivedSearch);
    if (!result.cancelled && result.request.sequence == a.searchSequence) {
        const auto& request = result.request;
        const auto backgroundVersion = request.backgroundSelectionVersion;
        const auto viewport = backgroundVersion && request.uses_date_pages() && !request.restoreBrowse
            ? a.messageList.viewport_anchor() : MessageListAnchor{};
        // A date-page query only resolves the visible row captured when it started.
        const bool scrolled = viewport.row >= 0 && viewport.row != request.browseAnchorRow;
        if (backgroundVersion && (*backgroundVersion != a.messageList.selection_version() ||
                                  a.messageList.selection_count() > 1 || GetCapture() == a.list || scrolled ||
                                  a.keptReadPreview)) {
            a.messageList.set_waiting(false);
            queue_background_rows(a);
            return;
        }
        if (!result.error.empty()) {
            a.enterSearchResults = false;
            a.messageList.set_waiting(false);
            if (!a.worker.joinable()) {
                const auto title = result.request.text.empty() ? L"메일 목록을 불러오지 못했습니다 · " : L"메일 검색 실패 · ";
                SetWindowTextW(a.status,(title + result.error).c_str());
            }
        } else if (result.request.uses_date_pages()) {
            const bool restoreBrowse = request.restoreBrowse && a.searchOrigin.has_value();
            const auto selected = request.reveal ? request.reveal :
                (restoreBrowse || a.listFolder != a.folder) ? request.browseSelection : a.previewId;
            if (selected && selected != request.browseSelection) {
                refresh_rows(a);
                return;
            }
            MessageListAnchor anchor{};
            if (restoreBrowse) {
                anchor = a.searchOrigin->viewport;
                const auto position = result.browse.anchorPosition;
                anchor.row = position >= 0 && position < INT_MAX ? static_cast<int>(position) : -1;
            } else if (!request.reveal && same_view(a,{})) {
                anchor = a.messageList.viewport_anchor();
                const auto* item = a.view_row(std::exchange(anchor.row,-1),false);
                const auto position = result.browse.anchorPosition;
                if (item && item->row.id == request.browseAnchor && position >= 0 && position < INT_MAX)
                    anchor.row = static_cast<int>(position);
            }
            a.searchIndexMissing = false;
            apply_rows(a,{},result.browse.groups,{},result.browse.revision,selected ? result.browse.position : -1,
                request.reveal != 0,anchor,action_fallback(a,request.actionFocus,{}),restoreBrowse);
        } else {
            const auto position = [&](Id id) -> Id {
                if (!id) return -1;
                const auto it = std::ranges::find(result.matches.ids,id);
                return it == result.matches.ids.end() ? -1 : it - result.matches.ids.begin();
            };
            const auto reveal = result.request.reveal;
            const bool restoreBrowse = result.request.restoreBrowse && a.searchOrigin.has_value();
            const auto selectedId = reveal ? reveal : result.request.text.empty() && (restoreBrowse || a.listFolder != a.folder)
                ? result.request.browseSelection : a.previewId;
            const auto selected = position(selectedId);
            MessageListAnchor anchor{};
            if (restoreBrowse) {
                anchor = a.searchOrigin->viewport;
                anchor.row = static_cast<int>(position(a.searchOrigin->anchor));
            } else if (!reveal && same_view(a,result.request.text)) {
                anchor = a.messageList.viewport_anchor();
                if (const auto* item = a.view_row(anchor.row,false)) anchor.row = static_cast<int>(position(item->row.id));
                else anchor.row = -1;
            }
            const auto fallback = action_fallback(a,result.request.actionFocus,result.request.text);
            a.searchIndexMissing = result.matches.searchIndexMissing;
            apply_rows(a,result.request.text,result.matches.groups,std::move(result.matches.ids),
                result.matches.revision,selected,reveal != 0,anchor,fallback,restoreBrowse);
        }
        if (std::exchange(a.enterSearchResults,false)) focus_search_results(a);
    }
    start_queued_search(a);
}
MailboxFolders mailbox_folders(const fs::path& path, const Store& store,std::string_view googleAccount = {}) {
    MailboxFolders snapshot{path,store.folders(),store.has_normalized_pst_folders(),std::string(googleAccount)};
    if (!googleAccount.empty()) {
        snapshot.migratedSources = store.google_mailbox_sources();
        const auto prefix = std::string(googleAccount) + '/';
        const auto occupied = store.folders(true);
        std::erase_if(snapshot.names,[&](const auto& name) {
            if ((name == drafts || name == sent) && std::ranges::find(occupied,name) != occupied.end()) return false;
            return name != googleAccount && !name.starts_with(prefix);
        });
    }
    if (!snapshot.normalizedPst)
        std::erase_if(snapshot.names,[](const auto& name) { return !visible_folder(name); });
    return snapshot;
}

void select_folder_node(App& a,const FolderNode& target,bool reveal = true) {
    const auto tree = target.tree;
    auto node = target.item;
    for (auto parent = TreeView_GetParent(tree,node); parent; parent = TreeView_GetParent(tree,parent)) {
        if (reveal) TreeView_Expand(tree,parent,TVE_EXPAND);
        else if (!(TreeView_GetItemState(tree,parent,TVIS_EXPANDED) & TVIS_EXPANDED)) node = parent;
    }
    if (!reveal && TreeView_GetSelection(tree) == node) return;
    TreeView_SelectItem(tree == a.folders ? a.additionalFolders : a.folders,nullptr);
    if (reveal) layout_folder_trees(a);
    TreeView_SelectItem(tree,node);
    if (reveal) TreeView_EnsureVisible(tree,node);
}

void cancel_folder_drag(App& a);
void cancel_mail_drag(App& a);

Id unread_in(const std::vector<FolderUnreadCount>& counts,std::string_view folder) {
    const auto found = std::lower_bound(counts.begin(),counts.end(),folder,[](const auto& count,auto name) {
        return count.folder < name;
    });
    return found != counts.end() && found->folder == folder ? found->count : 0;
}

std::wstring folder_caption(const FolderNode& node) {
    return node.unreadText.empty() ? node.label : node.label + L" (" + node.unreadText + L")";
}

void queue_folder_unread(App& a,const fs::path& path) {
    if (a.reader || path.empty()) return;
    if (a.pendingFolderUnread.insert(path).second) SetTimer(a.window,folderUnreadTimer,180,nullptr);
}

void start_folder_unread(App& a) {
    if (a.folderUnreadWorker.joinable() || a.pendingFolderUnread.empty()) return;
    auto next = a.pendingFolderUnread.find(a.database);
    if (next == a.pendingFolderUnread.end()) next = a.pendingFolderUnread.begin();
    a.folderUnreadPath = a.pendingFolderUnread.extract(next).value();
    const auto previous = a.folderUnread.find(a.folderUnreadPath);
    const auto revision = previous == a.folderUnread.end() ? std::nullopt : previous->second.revision;
    a.folderUnreadWorker = std::jthread([&a,path=a.folderUnreadPath,revision](std::stop_token stop) {
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        try { a.receivedFolderUnread = Store::folder_unread_snapshot(path,stop,true,revision); }
        catch (const std::exception&) { a.receivedFolderUnread.reset(); }
        PostMessageW(a.window,folderUnreadDone,0,0);
    });
}

void finish_folder_unread(App& a) {
    if (!a.folderUnreadWorker.joinable()) return;
    a.folderUnreadWorker.join();
    const auto path = std::exchange(a.folderUnreadPath,{});
    auto snapshot = std::exchange(a.receivedFolderUnread,std::nullopt);
    if (snapshot && !a.pendingFolderUnread.contains(path) &&
        std::ranges::find(a.mailboxFolders,path,&MailboxFolders::path) != a.mailboxFolders.end()) {
        const auto apply = [&](std::string_view folder,Id count) {
            const auto found = a.folderItems.find({path,std::string(folder)});
            if (found == a.folderItems.end() || found->second.label.empty()) return;
            auto& node = found->second;
            if (node.unread == count) return;
            node.unread = count;
            node.unreadText = count ? std::to_wstring(count) : L"";
            auto caption = folder_caption(node);
            TVITEMW info{};
            info.mask = TVIF_TEXT;
            info.hItem = node.item;
            info.pszText = caption.data();
            TreeView_SetItem(node.tree,&info);
        };
        auto& previous = a.folderUnread[path];
        for (const auto& count : previous.counts)
            if (!unread_in(snapshot->counts,count.folder)) apply(count.folder,0);
        for (const auto& count : snapshot->counts) apply(count.folder,count.count);
        previous = std::move(*snapshot);
    }
    start_folder_unread(a);
}

struct FolderTreeState {
    bool primaryOpen{true}, additionalOpen{true}, loaded{};
    std::vector<FolderKey> expanded;
    fs::path savedPrimary;
    std::optional<FolderKey> active;
};

bool folder_in_branch(std::string_view name,std::string_view root) {
    return name == root || (name.size() > root.size() && name[root.size()] == '/' && name.starts_with(root));
}

struct FolderPathChange {
    const fs::path& database;
    std::string_view from,to;

    void relocate(FolderKey& key) const {
        if (same_store_path(key.first,database) && folder_in_branch(key.second,from))
            key.second.replace(0,from.size(),to);
    }
};

FolderOrder read_folder_order() {
    DWORD bytes{};
    if (!fw3::data::read(appName,L"FolderDisplayOrder",nullptr,bytes) || bytes == 0 || bytes > 8 * 1024 * 1024)
        return {};
    std::string data(bytes,'\0');
    if (!fw3::data::read(appName,L"FolderDisplayOrder",data.data(),bytes)) return {};
    data.resize(bytes);
    const auto list = nlohmann::json::parse(data,nullptr,false);
    FolderOrder result;
    if (!list.is_array()) return result;
    for (const auto& row : list) {
        if (!row.is_array() || row.size() != 3 || !row[0].is_string() || !row[1].is_string() ||
            !row[2].is_array() || !std::ranges::all_of(row[2],&nlohmann::json::is_string)) continue;
        result.emplace(FolderKey{wide(row[0].get_ref<const std::string&>()),row[1].get<std::string>()},
            row[2].get<std::vector<std::string>>());
    }
    return result;
}

void save_folder_order(const FolderOrder& order) {
    auto list = nlohmann::json::array();
    for (const auto& [parent,children] : order)
        list.push_back({utf8(parent.first.native()),parent.second,children});
    const auto data = list.dump();
    if (data.size() > 8 * 1024 * 1024 ||
        !fw3::data::write(appName,L"FolderDisplayOrder",data.data(),static_cast<DWORD>(data.size())))
        throw std::runtime_error("폴더 표시 순서를 저장하지 못했습니다.");
}

void update_folder_order_paths(const fs::path& database,std::string_view from,std::string_view to) {
    const auto renamed = [&](std::string_view name) {
        return std::string(to) + std::string(name.substr(from.size()));
    };
    const auto parent = [](std::string_view name) {
        const auto slash = name.rfind('/');
        return slash == name.npos ? std::string_view{} : name.substr(0,slash);
    };
    try {
        const auto saved = read_folder_order();
        FolderOrder updated;
        for (const auto& [folder,names] : saved) {
            if (!same_store_path(folder.first,database)) {
                updated.emplace(folder,names);
                continue;
            }
            const bool branch = folder_in_branch(folder.second,from);
            if (branch && to.empty()) continue;
            auto& children = updated[{folder.first,branch ? renamed(folder.second) : folder.second}];
            for (const auto& name : names) {
                if (!folder_in_branch(name,from)) children.push_back(name);
                else if (branch || (!to.empty() && parent(from) == parent(to))) children.push_back(renamed(name));
            }
        }
        if (updated != saved) save_folder_order(updated);
    } catch (const std::exception&) {
        // The mailbox operation has already committed. Continue refreshing the tree.
    }
}

LPARAM tree_folder_index(HWND tree,HTREEITEM node) {
    TVITEMW item{};
    item.hItem = node;
    item.mask = TVIF_PARAM;
    return node && TreeView_GetItem(tree,&item) ? item.lParam : 0;
}

FolderKey tree_folder(App& a,HWND tree,HTREEITEM node);

bool orderable_folder(const FolderKey& key) {
    return !key.first.empty() && !key.second.empty() && folder_kind(key.second) != FolderKind::account;
}

using Sibling = std::pair<HTREEITEM,FolderKey>;

std::vector<Sibling> folder_siblings(App& a,HWND tree,HTREEITEM parent,const fs::path& database) {
    std::vector<Sibling> result;
    for (auto node = TreeView_GetChild(tree,parent); node; node = TreeView_GetNextSibling(tree,node)) {
        auto key = tree_folder(a,tree,node);
        if (orderable_folder(key) && same_store_path(database,key.first)) result.emplace_back(node,std::move(key));
    }
    return result;
}

int CALLBACK compare_folder_position(LPARAM left,LPARAM right,LPARAM data) {
    const auto& position = *reinterpret_cast<const std::map<LPARAM,int>*>(data);
    const int a = position.at(left), b = position.at(right);
    return a - b;
}

void apply_folder_order(App& a,HWND tree,HTREEITEM parent,const fs::path& database,
                        const std::vector<std::string>& names) {
    const auto siblings = folder_siblings(a,tree,parent,database);
    if (siblings.size() < 2) return;
    auto sorted = siblings;
    std::map<std::string_view,size_t> rank;
    for (size_t i = 0; i < names.size(); ++i) rank.try_emplace(names[i],i);
    const auto position_of = [&](const Sibling& sibling) {
        const auto position = rank.find(sibling.second.second);
        return position == rank.end() ? names.size() : position->second;
    };
    std::ranges::stable_sort(sorted,{},position_of);
    if (siblings == sorted) return;
    std::map<HTREEITEM,HTREEITEM> replacements;
    for (size_t i = 0; i < siblings.size(); ++i) replacements.emplace(siblings[i].first,sorted[i].first);
    std::map<LPARAM,int> positions;
    int index = 0;
    for (auto node = TreeView_GetChild(tree,parent); node; node = TreeView_GetNextSibling(tree,node)) {
        const auto replacement = replacements.find(node);
        const auto key = tree_folder_index(tree,replacement == replacements.end() ? node : replacement->second);
        if (!positions.emplace(key,index++).second) return;
    }
    TVSORTCB sort{parent,compare_folder_position,reinterpret_cast<LPARAM>(&positions)};
    TreeView_SortChildrenCB(tree,&sort,FALSE);
}

std::string_view folder_leaf(std::string_view path) {
    const auto slash = path.rfind('/');
    return slash == path.npos ? path : path.substr(slash+1);
}

bool numbered_folder(std::string_view path) {
    const auto leaf = folder_leaf(path);
    return !leaf.empty() && leaf.front() >= '0' && leaf.front() <= '9';
}

void sort_numbered_folders(App& a,HWND tree,HTREEITEM parent,const fs::path& database) {
    const auto siblings = folder_siblings(a,tree,parent,database);
    std::vector<size_t> numbered;
    std::vector<std::pair<std::wstring,std::string_view>> names;
    for (size_t i = 0; i < siblings.size(); ++i) {
        const auto& path = siblings[i].second.second;
        if (numbered_folder(path)) {
            numbered.push_back(i);
            names.emplace_back(wide(folder_leaf(path)),path);
        }
    }
    const auto logical_less = [](const auto& left,const auto& right) {
        return StrCmpLogicalW(left.first.c_str(),right.first.c_str()) < 0;
    };
    if (std::ranges::is_sorted(names,logical_less)) return;
    std::ranges::stable_sort(names,logical_less);
    std::vector<std::string> order;
    order.reserve(siblings.size());
    for (const auto& sibling : siblings) order.push_back(sibling.second.second);
    for (size_t i = 0; i < numbered.size(); ++i) order[numbered[i]] = names[i].second;
    apply_folder_order(a,tree,parent,database,order);
}

FolderTreeState read_folder_tree_state() {
    FolderTreeState state;
    DWORD bytes{};
    if (!fw3::data::read(appName,L"FolderTreeState",nullptr,bytes) || bytes > 1024 * 1024) return state;
    std::string buffer(bytes,'\0');
    if (!fw3::data::read(appName,L"FolderTreeState",buffer.data(),bytes)) return state;
    buffer.resize(bytes);
    const auto saved = nlohmann::json::parse(buffer,nullptr,false);
    if (!saved.is_object()) return state;
    const auto boolean = [&](const char* key) {
        const auto entry = saved.find(key);
        return entry == saved.end() || !entry->is_boolean() || entry->get<bool>();
    };
    state.primaryOpen = boolean("primary");
    state.additionalOpen = boolean("additional");
    state.loaded = true;
    if (const auto entry = saved.find("defaultMailbox"); entry != saved.end() && entry->is_string())
        state.savedPrimary = wide(entry->get_ref<const std::string&>());
    if (const auto row = saved.find("active"); row != saved.end() && row->is_array() && row->size() == 2 &&
        (*row)[0].is_string() && (*row)[1].is_string())
        state.active.emplace(wide((*row)[0].get_ref<const std::string&>()),(*row)[1].get<std::string>());
    if (const auto rows = saved.find("expanded"); rows != saved.end() && rows->is_array()) {
        for (const auto& row : *rows) {
            if (row.is_array() && row.size() == 2 && row[0].is_string() && row[1].is_string())
                state.expanded.emplace_back(wide(row[0].get_ref<const std::string&>()),row[1].get<std::string>());
        }
    }
    return state;
}

void save_folder_tree_state(const App& a) {
    if (a.reader || a.namedMailbox || !a.primaryHeading) return;
    auto expanded = nlohmann::json::array();
    for (const auto& [key,node] : a.folderItems)
        if (TreeView_GetItemState(node.tree,node.item,TVIS_EXPANDED) & TVIS_EXPANDED)
            expanded.push_back({utf8(key.first.native()),key.second});
    const auto previous = a.startupFolders ? read_folder_tree_state() : FolderTreeState{};
    if (a.startupFolders) {
        for (const auto& key : previous.expanded)
            if (!a.folderItems.contains(key)) expanded.push_back({utf8(key.first.native()),key.second});
    }
    const bool primaryOpen = (TreeView_GetItemState(a.folders,a.primaryHeading,TVIS_EXPANDED) & TVIS_EXPANDED) != 0;
    const bool additionalOpen = a.additionalOpen;
    const auto active = a.restoringMailboxOnStartup && a.pendingMailboxOpen ? *a.pendingMailboxOpen :
        a.startupSelection.value_or(FolderKey{a.database,a.folder});
    auto state = nlohmann::json{{"primary",primaryOpen},{"additional",additionalOpen},{"expanded",std::move(expanded)},
        {"defaultMailbox",utf8(a.primaryDatabase.native())}};
    if (a.rememberFolder) state["active"] = {utf8(active.first.native()),active.second};
    const auto saved = state.dump();
    if (saved.size() <= 1024 * 1024)
        fw3::data::write(appName,L"FolderTreeState",saved.data(),static_cast<DWORD>(saved.size()));
}

std::vector<MailboxFolders> read_connected_folders(const fs::path& primary,const fs::path& active,bool named,
                                                    std::stop_token stop = {}) {
    std::vector<MailboxFolders> snapshots{{primary,{}}};
    const auto contains = [&](const fs::path& path) {
        return std::ranges::any_of(snapshots,[&](const auto& entry) { return same_store_path(entry.path,path); });
    };
    if (!named) {
        for (const auto& path : connected_store_paths())
            if (!contains(path)) snapshots.push_back({path,{}});
    }
    for (const auto& account : gmail_accounts()) {
        if (stop.stop_requested()) return {};
        auto path = google_store_path(account);
        std::error_code error;
        if (!fs::is_regular_file(path,error)) continue;
        const auto found = std::ranges::find_if(snapshots,[&](const auto& entry) { return same_store_path(entry.path,path); });
        if (found != snapshots.end()) found->googleAccount = account;
        else if (!named) snapshots.push_back({std::move(path),{},false,account});
    }
    if (!contains(active)) snapshots.push_back({active,{}});
    for (auto& entry : snapshots) {
        if (stop.stop_requested()) return {};
        if (same_store_path(entry.path,active)) continue;
        try {
            const Store store(entry.path,true,100,Store::CacheUse::metadata,Store::OpenMode::readOnly);
            entry = mailbox_folders(entry.path,store,entry.googleAccount);
        }
        catch (const std::exception&) {} // Keep the mailbox visible if its file is temporarily unavailable.
    }
    return snapshots;
}

void cancel_startup_folders(App& a) {
    if (!a.startupFolders) return;
    KillTimer(a.window,startupFoldersTimer);
    a.startupFolders->stop.request_stop();
    a.startupFolders.reset();
}

void open_mailbox_folder(App& a, const fs::path& path, const std::string& folder,bool reveal = true);
void request_mailbox_open(App& a,FolderKey target,bool restoreStartup = false);

void restore_startup_selection(App& a) {
    const auto target = std::exchange(a.startupSelection,std::nullopt);
    if (!target) return;
    const auto mailbox = std::ranges::find_if(a.mailboxFolders,[&](const auto& candidate) {
        return same_store_path(candidate.path,target->first);
    });
    if (mailbox != a.mailboxFolders.end() && a.folderItems.contains({mailbox->path,target->second})) {
        try {
            request_mailbox_open(a,{mailbox->path,target->second},true);
            return;
        } catch (const std::exception&) {
            // A missing or unavailable mailbox should not prevent launch.
        }
    }
    if (!a.startupFallbackShown) refresh_rows(a);
}

void refresh_folders(App& a,bool reloadConnected = false,bool rebuildTree = false,
                     std::optional<std::vector<MailboxFolders>> prepared = {},const FolderPathChange* pathChange = nullptr,
                     std::optional<MailboxFolders> preparedActive = {},bool reveal = false,bool provisionalStartup = false) {
    auto current = std::ranges::find_if(a.mailboxFolders,[&](const auto& entry) {
        return same_store_path(entry.path,a.database);
    });
    auto active = preparedActive ? std::move(*preparedActive) : mailbox_folders(a.database,*a.store,
        current == a.mailboxFolders.end() ? std::string_view{} : std::string_view(current->googleAccount));
    a.normalizedPst = active.normalizedPst;
    if (!prepared && !reloadConnected && !rebuildTree && !pathChange && current != a.mailboxFolders.end() && *current == active) {
        if (const auto node = a.folderItems.find({current->path,a.folder}); node != a.folderItems.end()) {
            a.loading = true;
            select_folder_node(a,node->second,reveal);
            a.loading = false;
        }
        return;
    }
    const bool finishStartup = a.startupFolders && (reloadConnected || prepared) && !provisionalStartup;
    if (finishStartup && reloadConnected) cancel_startup_folders(a);
    auto snapshots = prepared ? std::move(*prepared) : reloadConnected || a.mailboxFolders.empty()
        ? read_connected_folders(a.primaryDatabase,a.database,a.namedMailbox) : a.mailboxFolders;
    for (auto& entry : snapshots)
        if (same_store_path(entry.path,a.database)) {
            a.database = entry.path;
            active.path = entry.path;
            if (active.googleAccount != entry.googleAccount)
                active = mailbox_folders(entry.path,*a.store,entry.googleAccount);
            entry = std::move(active);
            break;
        }

    a.loading = true;
    const bool updateTree = rebuildTree || pathChange || snapshots != a.mailboxFolders;
    if (updateTree) {
        struct PauseRedraw {
            HWND tree;
            bool visible = IsWindowVisible(tree) != FALSE;
            explicit PauseRedraw(HWND control) : tree(control) {
                if (visible) SendMessageW(tree,WM_SETREDRAW,FALSE,0);
            }
            ~PauseRedraw() {
                if (!visible) return;
                SendMessageW(tree,WM_SETREDRAW,TRUE,0);
                RedrawWindow(tree,nullptr,nullptr,RDW_INVALIDATE | RDW_FRAME);
            }
        } primaryRedraw(a.folders), additionalRedraw(a.additionalFolders);
        cancel_folder_drag(a);
        cancel_mail_drag(a);
        const auto heading_open = [](HWND tree,HTREEITEM heading) {
            return !heading || (TreeView_GetItemState(tree,heading,TVIS_EXPANDED) & TVIS_EXPANDED);
        };
        auto state = a.primaryHeading ? FolderTreeState{
            heading_open(a.folders,a.primaryHeading),a.additionalOpen} :
            a.namedMailbox ? FolderTreeState{} : read_folder_tree_state();
        for (const auto& [name,item] : a.folderItems)
            if (TreeView_GetItemState(item.tree,item.item,TVIS_EXPANDED) & TVIS_EXPANDED) state.expanded.push_back(name);
        if (finishStartup && !a.namedMailbox) {
            auto saved = read_folder_tree_state();
            state.loaded = saved.loaded;
            if (!TreeView_GetRoot(a.additionalFolders)) state.additionalOpen = saved.additionalOpen;
            for (auto& key : saved.expanded)
                if (!a.folderItems.contains(key)) state.expanded.push_back(std::move(key));
        }
        if (pathChange)
            for (auto& key : state.expanded) pathChange->relocate(key);
        TreeView_DeleteAllItems(a.folders);
        TreeView_DeleteAllItems(a.additionalFolders);
        a.folderItems.clear();
        a.treeFolders.clear();
        a.primaryHeading = nullptr;
        const auto previousMailboxes = std::move(a.mailboxFolders);
        a.mailboxFolders = std::move(snapshots);
        a.mailboxLabels.clear();
        const auto detached = [&](const auto& path) {
            return std::ranges::find(a.mailboxFolders,path,&MailboxFolders::path) == a.mailboxFolders.end();
        };
        std::erase_if(a.folderUnread,[&](const auto& entry) { return detached(entry.first); });
        std::erase_if(a.pendingFolderUnread,detached);
        std::map<FolderKey,bool> migrated;
        for (const auto& mailbox : a.mailboxFolders)
            for (const auto& source : mailbox.migratedSources)
                migrated.emplace(FolderKey{source,mailbox.googleAccount},true);
        const auto accounts = mail_accounts();

        const auto insert_root = [](HWND tree,HTREEITEM parent,std::wstring label,int icon,bool spacing = false) {
            TVINSERTSTRUCTW item{};
            item.hParent = parent;
            item.hInsertAfter = TVI_LAST;
            item.itemex.mask = TVIF_TEXT | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_INTEGRAL;
            item.itemex.pszText = label.data();
            item.itemex.iImage = icon;
            item.itemex.iSelectedImage = icon >= 0 ? icon + static_cast<int>(folderGlyphs.size()) : icon;
            item.itemex.iIntegral = spacing ? 2 : 1;
            return TreeView_InsertItem(tree,&item);
        };
        for (const auto& mailbox : a.mailboxFolders) {
            const auto& path = mailbox.path;
            const bool google = !mailbox.googleAccount.empty();
            const auto previous = std::ranges::find_if(previousMailboxes,[&](const auto& previous) {
                return same_store_path(previous.path,path);
            });
            const bool newMailbox = previous == previousMailboxes.end();
            if (newMailbox || previous->names != mailbox.names) queue_folder_unread(a,path);
            const auto cachedUnread = a.folderUnread.find(path);
            const bool primary = same_store_path(path,a.primaryDatabase);
            const bool primaryIsHeading = primary && !mailbox.normalizedPst;
            const auto mailboxTree = primary || google ? a.folders : a.additionalFolders;
            auto localLabel = primaryIsHeading ? folder_label(localRoot) : read_mailbox_label(path);
            if (!primary && !google && !localLabel.empty()) a.mailboxLabels.emplace(path,localLabel);
            if (localLabel.empty()) {
                localLabel = path.stem().native();
                if (!primary && std::ranges::count_if(a.mailboxFolders,[&](const auto& entry) {
                        return same_store_path(entry.path.filename(),path.filename());
                    }) > 1) localLabel = path.native();
            }
            if (primary && !primaryIsHeading)
                a.primaryHeading = insert_root(a.folders,TVI_ROOT,folder_label(localRoot),I_IMAGENONE);
            const auto group = primary || google ? a.primaryHeading : TVI_ROOT;
            const auto localNode = insert_root(mailboxTree,primaryIsHeading ? TVI_ROOT : group,
                google ? wide(mailbox.googleAccount) : std::move(localLabel),
                static_cast<int>(google ? FolderKind::account : FolderKind::database),
                !primary && !google && TreeView_GetRoot(mailboxTree));
            if (primaryIsHeading) a.primaryHeading = localNode;
            a.folderItems.emplace(FolderKey{path,mailbox.googleAccount},FolderNode{mailboxTree,localNode});
            if (!primary) {
                a.treeFolders.emplace_back(path,mailbox.googleAccount);
                TVITEMW retry{};
                retry.mask = TVIF_PARAM;
                retry.hItem = localNode;
                retry.lParam = static_cast<LPARAM>(a.treeFolders.size());
                TreeView_SetItem(mailboxTree,&retry);
            }
            const auto pstLabel = read_pst_label(path);
            std::map<HTREEITEM,HWND> numberedParents;
            for (const auto& storedName : mailbox.names) {
                const auto accountRoot = account_folder_root(storedName);
                if (!google && !accountRoot.empty() && migrated.contains({path,std::string(accountRoot)})) continue;
                const bool connectedAccount = !google && !accountRoot.empty() &&
                    std::ranges::find(accounts,accountRoot) != accounts.end();
                const bool hidden = (google || connectedAccount) && web_folder_hidden(a.hiddenWebFolders,storedName);
                if (hidden && google) continue;
                const auto heading = hidden ? std::string(accountRoot) : std::string{};
                const auto& name = hidden ? heading : storedName;
                const auto tree = connectedAccount ? a.folders : mailboxTree;
                const auto archiveEnd = !mailbox.normalizedPst && name.starts_with("PST/") ? name.find('/',4) : name.npos;
                HTREEITEM parent = connectedAccount ? a.primaryHeading : localNode;
                const auto firstPart = primaryIsHeading && own_folder(name) ? localRoot.size() + 1 : 0;
                for (size_t start = firstPart; start < name.size();) {
                    const auto slash = name.find('/', start);
                    const auto end = slash == name.npos ? name.size() : slash;
                    const auto key = name.substr(0, end);
                    if (archiveEnd != name.npos && start == archiveEnd + 1 &&
                            pst_data_wrapper(std::string_view(name).substr(start,end - start))) {
                        start = end + 1;
                        continue;
                    }
                    auto [node, inserted] = a.folderItems.try_emplace(FolderKey{path,key},FolderNode{tree});
                    if (inserted) {
                        if (numbered_folder(key)) numberedParents.try_emplace(parent,tree);
                        auto label = start || (mailbox.normalizedPst && key == localRoot) ?
                            wide(std::string_view(name).substr(start, end - start)) : folder_label(key);
                        if (key == pstRoot && !mailbox.normalizedPst) label = pstLabel;
                        if (google && key == drafts) label = L"이 PC의 초안";
                        if (google && key == sent) label = L"이 PC에서 보낸 메일";
                        if (connectedAccount && key == accountRoot && !primary) {
                            auto source = read_mailbox_label(path);
                            label += L" · " + (source.empty() ? path.stem().native() : source);
                        }
                        if (label.empty()) label = L"/";
                        if (label == L"INBOX") label = L"받은 편지함";
                        if (key != pstRoot || mailbox.normalizedPst) {
                            node->second.label = label;
                            if (cachedUnread != a.folderUnread.end()) {
                                node->second.unread = unread_in(cachedUnread->second.counts,key);
                                if (node->second.unread) {
                                    node->second.unreadText = std::to_wstring(node->second.unread);
                                    label = folder_caption(node->second);
                                }
                            }
                        }
                        TVINSERTSTRUCTW insert{};
                        insert.hParent = parent;
                        insert.hInsertAfter = TVI_LAST;
                        insert.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_IMAGE | TVIF_SELECTEDIMAGE;
                        insert.item.pszText = label.data();
                        insert.item.iImage = static_cast<int>(folder_kind(key));
                        insert.item.iSelectedImage = insert.item.iImage + static_cast<int>(folderGlyphs.size());
                        a.treeFolders.emplace_back(path,key);
                        insert.item.lParam = static_cast<LPARAM>(a.treeFolders.size());
                        if (slash != name.npos && (!connectedAccount || key != accountRoot))
                            insert.item.lParam = -insert.item.lParam;
                        node->second.item = TreeView_InsertItem(tree,&insert);
                    }
                    parent = node->second.item;
                    if (slash == name.npos) {
                        if (inserted || (connectedAccount && key == accountRoot)) break;
                        TVITEMW info{};
                        info.mask = TVIF_PARAM;
                        info.hItem = parent;
                        info.lParam = tree_folder_index(tree,parent);
                        if (info.lParam < 0) {
                            info.lParam = -info.lParam;
                            TreeView_SetItem(tree,&info);
                        }
                        break;
                    }
                    start = slash + 1;
                }
            }
            for (const auto& [parent,tree] : numberedParents) sort_numbered_folders(a,tree,parent,path);
            if (google && newMailbox && !state.loaded)
                TreeView_Expand(mailboxTree,localNode,TVE_EXPAND);
        }
        for (const auto& [key,names] : read_folder_order())
            if (const auto parent = a.folderItems.find(key); parent != a.folderItems.end())
                apply_folder_order(a,parent->second.tree,parent->second.item,key.first,names);
        for (const auto& key : state.expanded)
            if (const auto node = a.folderItems.find(key); node != a.folderItems.end())
                TreeView_Expand(node->second.tree,node->second.item,TVE_EXPAND);
        if (a.primaryHeading) TreeView_Expand(a.folders,a.primaryHeading,state.primaryOpen ? TVE_EXPAND : TVE_COLLAPSE);
        a.additionalOpen = state.additionalOpen;
    }
    if (updateTree) {
        style_additional_header(a);
        layout_folder_trees(a);
    }
    if (const auto node = a.folderItems.find({a.database,a.folder}); node != a.folderItems.end()) {
        select_folder_node(a,node->second,reveal);
    }
    a.loading = false;
    if (pathChange && !a.namedMailbox) SetTimer(a.window,folderStateTimer,450,nullptr);
    if (finishStartup) {
        cancel_startup_folders(a);
        restore_startup_selection(a);
        PostMessageW(a.window,separateGoogleMailboxes,0,0);
    }
}

void CALLBACK load_startup_folders(PTP_CALLBACK_INSTANCE,void* argument) noexcept {
    const std::unique_ptr<std::shared_ptr<StartupFolders>> context(
        static_cast<std::shared_ptr<StartupFolders>*>(argument));
    auto& state = **context;
    try { state.mailboxes = read_connected_folders(state.primary,state.active,state.named,state.stop.get_token()); }
    catch (const std::exception&) {}
    state.ready.store(true,std::memory_order_release);
}

void start_connected_folders(App& a) {
    auto state = std::make_shared<StartupFolders>();
    state->primary = a.primaryDatabase;
    state->active = a.database;
    state->named = a.namedMailbox;
    auto* context = new std::shared_ptr<StartupFolders>(state);
    if (TrySubmitThreadpoolCallback(load_startup_folders,context,nullptr)) {
        a.startupFolders = std::move(state);
        if (SetTimer(a.window,startupFoldersTimer,75,nullptr)) return;
        refresh_folders(a,true);
        return;
    }
    delete context;
    refresh_folders(a,true);
    restore_startup_selection(a);
    PostMessageW(a.window,separateGoogleMailboxes,0,0);
}

void finish_connected_folders(App& a) {
    const auto state = a.startupFolders;
    if (!state) return;
    if (!state->ready.load(std::memory_order_acquire)) {
        if (GetTickCount64()-state->started >= startupFallbackDelay) {
            if (a.mailboxFolders.empty())
                refresh_folders(a,false,false,std::vector<MailboxFolders>{{a.primaryDatabase,{}}},nullptr,{},false,true);
            if (a.startupSelection && !a.startupFallbackShown) {
                a.startupFallbackShown = true;
                refresh_rows(a,0,{},true);
            }
        }
        return;
    }
    if (state->mailboxes.empty()) {
        cancel_startup_folders(a);
        if (a.mailboxFolders.empty())
            refresh_folders(a,false,false,std::vector<MailboxFolders>{{a.primaryDatabase,{}}});
        restore_startup_selection(a);
        SetWindowTextW(a.status,L"연결된 사서함의 폴더 정보를 확인하지 못했습니다.");
        return;
    }
    refresh_folders(a,false,false,std::move(state->mailboxes));
}
void load_folder(App& a, const std::string& folder, Id id = 0,const FolderPathChange* pathChange = nullptr) {
    a.rememberFolder = true;
    a.folder = folder;
    refresh_folders(a,false,false,{},pathChange,{},true);
    refresh_rows(a, id);
}


struct FolderNameForm {
    ui::DialogAppearance appearance;
    std::wstring value;
    bool rename{};
    bool mailbox{};
};

INT_PTR CALLBACK folder_name_proc(HWND dialog,UINT message,WPARAM wp,LPARAM lp) {
    auto* form = reinterpret_cast<FolderNameForm*>(GetWindowLongPtrW(dialog,DWLP_USER));
    if (message == WM_INITDIALOG) {
        form = reinterpret_cast<FolderNameForm*>(lp);
        SetWindowLongPtrW(dialog,DWLP_USER,reinterpret_cast<LONG_PTR>(form));
        form->appearance.apply(dialog,GetDpiForWindow(dialog));
        const auto& core = form->appearance.core;
        SetWindowTextW(dialog,form->mailbox ? L"메일함 이름 바꾸기" :
            form->rename ? L"폴더 이름 바꾸기" : L"새 폴더 추가");
        const auto label = GetDlgItem(dialog,IDC_FOLDER_LABEL);
        if (form->mailbox) SetWindowTextW(label,L"메일함 이름");
        ui::style_dialog_label(label,core,form->mailbox ? ToolIcon::database : ToolIcon::folder);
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
    if (name.empty() || name == L"." || name == L".." || name.find_first_of(L"/\\") != name.npos ||
        std::ranges::any_of(name,[](wchar_t c) { return std::iswcntrl(c); })) {
        MessageBoxW(dialog,form->mailbox ? L"사용할 수 있는 메일함 이름을 입력하세요." :
            L"사용할 수 있는 폴더 이름을 입력하세요.",appName,MB_OK | MB_ICONINFORMATION);
        return TRUE;
    }
    form->value = name;
    EndDialog(dialog,IDOK);
    return TRUE;
}

FolderKey tree_folder(App& a, HWND tree, HTREEITEM node) {
    if (!node) return {};
    const auto index = tree_folder_index(tree,node);
    const auto offset = static_cast<size_t>(index < 0 ? -index : index);
    if (offset && offset <= a.treeFolders.size()) return a.treeFolders[offset - 1];
    const auto primary = a.folderItems.find({a.primaryDatabase,{}});
    if (primary != a.folderItems.end() && primary->second.tree == tree && primary->second.item == node)
        return primary->first;
    return {};
}

bool is_google_store(const App& a,const fs::path& path) {
    return std::ranges::any_of(a.mailboxFolders,[&](const auto& mailbox) {
        return !mailbox.googleAccount.empty() && same_store_path(mailbox.path,path);
    });
}

bool can_rename_mailbox(const App& a,const FolderKey& target) {
    return !target.first.empty() && target.second.empty() && !is_google_store(a,target.first) &&
        !same_store_path(target.first,a.primaryDatabase);
}

void refresh_file_history_sources(const App& a);

void rename_mailbox_label(App& a,const fs::path& database) {
    auto label = read_mailbox_label(database);
    if (label.empty()) label = database.stem().native();
    FolderNameForm form{ui::DialogAppearance(a.theme),std::move(label),true,true};
    if (DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_FOLDER_NAME),a.window,folder_name_proc,
        reinterpret_cast<LPARAM>(&form)) != IDOK) return;
    if (!ui::write_setting_text(appName,mailbox_label_setting(database).c_str(),form.value.c_str()))
        throw std::runtime_error("메일함 이름을 저장할 수 없습니다.");
    refresh_file_history_sources(a);
    refresh_folders(a,false,true);
    update_folder_status(a);
}

void set_folder_insert_mark(App& a,HTREEITEM node,bool after = false) {
    if (node == a.folderInsertMark && (!node || after == a.folderInsertAfter)) return;
    const auto tree = a.folderDragTree;
    const auto previous = std::exchange(a.folderInsertMark,node);
    a.folderInsertAfter = after;
    for (const auto item : {previous,node}) {
        RECT row{};
        if (item && TreeView_GetItemRect(tree,item,&row,FALSE)) InvalidateRect(tree,&row,FALSE);
    }
}

void set_folder_drop_preview(App& a,RECT bounds) {
    if (EqualRect(&a.folderDropPreview,&bounds)) return;
    const auto old = std::exchange(a.folderDropPreview,bounds);
    if (!IsRectEmpty(&old)) InvalidateRect(a.folderDragTree,&old,FALSE);
    if (!IsRectEmpty(&bounds)) InvalidateRect(a.folderDragTree,&bounds,FALSE);
}

void cancel_folder_drag(App& a) {
    if (a.draggedFolder.first.empty()) return;
    a.draggedFolder = {};
    a.folderDragOrigin.reset();
    KillTimer(a.window,folderDragTimer);
    TreeView_SelectDropTarget(a.folderDragTree,nullptr);
    set_folder_insert_mark(a,nullptr);
    set_folder_drop_preview(a,{});
    a.folderDragLabel.clear();
    a.folderDragTree = nullptr;
    if (GetCapture() == a.window) ReleaseCapture();
    SetCursor(LoadCursorW(nullptr,IDC_ARROW));
}

LRESULT CALLBACK folder_drag_proc(HWND tree,UINT message,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data) {
    if (message == WM_LBUTTONDOWN) {
        const auto& a = *reinterpret_cast<App*>(data);
        if (tree == a.additionalFolders) {
            TVHITTESTINFO hit{{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)}};
            const auto node = ui::hit_test_tree(tree,hit);
            if (node && !TreeView_GetParent(tree,node) && (hit.flags & (TVHT_ONITEM | TVHT_ONITEMRIGHT))) {
                if (SendMessageW(GetParent(tree),folderDragPress,reinterpret_cast<WPARAM>(tree),lp)) return 0;
                return DefSubclassProc(tree,message,wp,lp);
            }
        }
        const auto result = DefSubclassProc(tree,message,wp,lp);
        SendMessageW(GetParent(tree),folderDragPress,reinterpret_cast<WPARAM>(tree),lp);
        return result;
    }
    if (message == TVM_EXPAND) {
        const auto item = reinterpret_cast<HTREEITEM>(lp);
        const auto before = TreeView_GetItemState(tree,item,TVIS_EXPANDED);
        const auto result = DefSubclassProc(tree,message,wp,lp);
        if (TreeView_GetItemState(tree,item,TVIS_EXPANDED) != before)
            SendMessageW(GetParent(tree),folderExpansionChanged,0,0);
        return result;
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(tree,folder_drag_proc,id);
    return DefSubclassProc(tree,message,wp,lp);
}

enum class FolderDropPosition { into, before, after };
struct FolderDrop {
    HTREEITEM node{};
    FolderKey key;
    FolderDropPosition position{FolderDropPosition::into};
};

bool additional_mailbox_root(const App& a,HWND tree,HTREEITEM node,const FolderKey& key) {
    return !a.namedMailbox && tree == a.additionalFolders && node &&
        !key.first.empty() && key.second.empty() && !TreeView_GetParent(tree,node);
}

FolderDrop folder_drop_target(App& a,POINT point) {
    if (a.worker.joinable()) return {};
    const auto tree = a.folderDragTree;
    TVHITTESTINFO hit{point};
    const auto node = ui::hit_test_tree(tree,hit);
    if (!(hit.flags & (TVHT_ONITEM | TVHT_ONITEMRIGHT))) return {};
    const auto origin = a.folderItems.find(a.draggedFolder);
    if (origin == a.folderItems.end() || node == origin->second.item) return {};
    auto target = tree_folder(a,tree,node);
    if (additional_mailbox_root(a,tree,origin->second.item,a.draggedFolder)) {
        RECT row{};
        if (!additional_mailbox_root(a,tree,node,target) || !TreeView_GetItemRect(tree,node,&row,FALSE)) return {};
        return {node,std::move(target),point.y < row.top+(row.bottom-row.top)/2
            ? FolderDropPosition::before : FolderDropPosition::after};
    }
    if (!same_store_path(a.draggedFolder.first,target.first)) return {};
    const bool canNest = !is_google_store(a,a.draggedFolder.first) &&
        is_managed_mailbox_folder(a.draggedFolder.second,!same_store_path(a.draggedFolder.first,a.primaryDatabase));
    const auto nativeParent = TreeView_GetParent(tree,node);
    RECT row{};
    if (nativeParent && nativeParent == TreeView_GetParent(tree,origin->second.item) && orderable_folder(target) &&
        TreeView_GetItemRect(tree,node,&row,FALSE)) {
        const auto band = (row.bottom - row.top) / (canNest ? 3 : 2);
        if (point.y < row.top + band)
            return {node,std::move(target),FolderDropPosition::before};
        if (!canNest || point.y >= row.bottom - band) return {node,std::move(target),FolderDropPosition::after};
    }
    if (!canNest || (!target.second.empty() && target.second != localRoot && !is_mailbox_folder(target.second))) return {};
    if (target.second.empty() && same_store_path(target.first,a.primaryDatabase)) {
        const auto mailbox = std::ranges::find(a.mailboxFolders,target.first,&MailboxFolders::path);
        if (mailbox != a.mailboxFolders.end() && !mailbox->normalizedPst) target.second = localRoot;
    }
    const auto& source = a.draggedFolder.second;
    const auto divider = source.rfind('/');
    const auto parent = divider == source.npos ? std::string_view{} : std::string_view(source).substr(0,divider);
    if (target.second == parent || target.second == source || target.second.starts_with(source + '/')) return {};
    return {node,std::move(target)};
}

void reorder_folder(App& a,HWND tree,HTREEITEM source,HTREEITEM target,bool after) {
    if (!source || !target || source == target) return;
    const auto parent = TreeView_GetParent(tree,source);
    if (!parent || parent != TreeView_GetParent(tree,target)) return;
    const auto key = tree_folder(a,tree,source);
    const auto parentKey = tree_folder(a,tree,parent);
    if (!orderable_folder(key) || !same_store_path(key.first,parentKey.first)) return;
    const auto siblings = folder_siblings(a,tree,parent,key.first);
    std::vector<std::string> names;
    names.reserve(siblings.size());
    for (const auto& [node,item] : siblings) {
        if (node == target && !after) names.push_back(key.second);
        if (node != source) names.push_back(item.second);
        if (node == target && after) names.push_back(key.second);
    }
    if (names.size() != siblings.size() ||
        std::ranges::equal(siblings,names,{},[](const Sibling& sibling) -> const std::string& {
            return sibling.second.second;
        })) return;
    auto order = read_folder_order();
    auto& saved = order[parentKey];
    std::vector<std::string> merged;
    merged.reserve(std::max(saved.size(),names.size()));
    auto visible = names.begin();
    for (const auto& previous : saved) {
        if (web_folder_hidden(a.hiddenWebFolders,previous)) merged.push_back(previous);
        else if (visible != names.end()) merged.push_back(*visible++);
    }
    merged.insert(merged.end(),visible,names.end());
    saved = std::move(merged);
    save_folder_order(order);
    apply_folder_order(a,tree,parent,key.first,names);
    TreeView_EnsureVisible(tree,source);
}

void update_folder_drag(App& a,POINT point,bool fromTimer = false) {
    const auto tree = a.folderDragTree;
    RECT bounds{};
    GetClientRect(tree,&bounds);
    if (fromTimer && PtInRect(&bounds,point)) {
        const auto rowHeight = TreeView_GetItemHeight(tree);
        if (point.y < rowHeight || point.y >= bounds.bottom - rowHeight) {
            const auto first = TreeView_GetFirstVisible(tree);
            SendMessageW(tree,WM_VSCROLL,point.y < rowHeight ? SB_LINEUP : SB_LINEDOWN,0);
            if (first != TreeView_GetFirstVisible(tree)) InvalidateRect(tree,nullptr,FALSE);
        }
    }
    const auto drop = folder_drop_target(a,point);
    bool after = drop.position == FolderDropPosition::after;
    auto marker = drop.position == FolderDropPosition::into ? nullptr : drop.node;
    if (after && additional_mailbox_root(a,tree,drop.node,drop.key)) {
        if (const auto next = TreeView_GetNextSibling(tree,drop.node)) {
            marker = next;
            after = false;
        } else if (const auto last = TreeView_GetLastVisible(tree)) marker = last;
    }
    set_folder_insert_mark(a,marker,after);
    const auto node = marker ? nullptr : drop.node;
    const auto now = GetTickCount64();
    if (node != TreeView_GetDropHilight(tree)) {
        TreeView_SelectDropTarget(tree,node);
        a.folderHoverStarted = now;
    } else if (node && now - a.folderHoverStarted >= 600 &&
        !(TreeView_GetItemState(tree,node,TVIS_EXPANDED) & TVIS_EXPANDED)) {
        TreeView_Expand(tree,node,TVE_EXPAND);
        a.folderHoverStarted = now;
    }
    const auto insert = marker ? (after ? ui::TreeInsertMark::after : ui::TreeInsertMark::before) :
        ui::TreeInsertMark::none;
    set_folder_drop_preview(a,ui::tree_drop_preview_rect(a.core,tree,marker ? marker : drop.node,insert,a.folderDragWidth));
    SetCursor(LoadCursorW(nullptr,drop.node ? IDC_ARROW : IDC_NO));
}

void relocate_folder(App& a,const FolderKey& item,std::string destination,bool rename);

void reorder_additional_mailbox(App& a,const fs::path& source,const fs::path& target,bool after) {
    {
        const MailboxSettingsLock lock;
        auto paths = connected_store_paths();
        const auto locate = [&](const fs::path& path) {
            return std::ranges::find_if(paths,[&](const auto& item) { return same_store_path(item,path); });
        };
        const auto from = locate(source), to = locate(target);
        if (from == paths.end() || to == paths.end() || from == paths.begin() || to == paths.begin() || from == to) return;
        const auto destination = to + (after ? 1 : 0);
        if (destination == from || destination == from+1) return;
        if (from < destination) std::rotate(from,from+1,destination);
        else std::rotate(destination,from,from+1);
        save_connected_store_paths(paths);
    }
    refresh_file_history_sources(a);
    refresh_folders(a,true);
}

void move_dragged_folder(App& a,POINT point) {
    const auto [node,target,position] = folder_drop_target(a,point);
    const auto [database,source] = a.draggedFolder;
    const auto origin = a.folderItems.find(a.draggedFolder);
    const auto sourceNode = origin == a.folderItems.end() ? nullptr : origin->second.item;
    const auto tree = a.folderDragTree;
    const bool mailbox = additional_mailbox_root(a,tree,sourceNode,{database,source});
    cancel_folder_drag(a);
    if (!node || a.worker.joinable() || a.afterLocalMessageStates) return;
    if (position != FolderDropPosition::into) {
        if (mailbox) reorder_additional_mailbox(a,database,target.first,position == FolderDropPosition::after);
        else reorder_folder(a,tree,sourceNode,node,position == FolderDropPosition::after);
        return;
    }
    relocate_folder(a,{database,source},target.second,false);
}

void manage_local_folder(App& a,const FolderKey& item,bool rename) {
    if (store_is_read_only(item.first)) return;
    const auto& [database,path] = item;
    const auto divider = path.rfind('/');
    FolderNameForm form{ui::DialogAppearance(a.theme),rename ? wide(std::string_view(path).substr(divider + 1)) :
        std::wstring{},rename};
    if (DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_FOLDER_NAME),a.window,folder_name_proc,
        reinterpret_cast<LPARAM>(&form)) != IDOK) return;
    if (a.worker.joinable() || a.afterLocalMessageStates) return;
    if (rename) {
        const auto prefix = divider == path.npos ? std::string{} : path.substr(0,divider + 1);
        relocate_folder(a,item,prefix + utf8(form.value),true);
        return;
    }
    const bool active = same_store_path(database,a.database);
    const bool additional = !same_store_path(database,a.primaryDatabase);
    auto parent = path;
    auto other = active ? nullptr : std::make_unique<Store>(database,true,250);
    auto& store = active ? *a.store : *other;
    if (path.empty() && !additional && !store.has_normalized_pst_folders())
        parent = localRoot;
    const auto target = (parent.empty() ? std::string{} : parent + "/") + utf8(form.value);
    store.create_mailbox_folder(target,additional);
    open_mailbox_folder(a,database,target);
    refresh_folders(a,!active);
}

void delete_local_folder(App& a,const FolderKey& target);
void empty_trash_folder(App& a,const fs::path& database);

void mark_folder_read(App& a,const FolderKey& target);

struct HiddenWebFolderForm {
    ui::DialogAppearance appearance;
    std::string account;
    std::vector<std::string> paths;
    std::vector<std::string> restored;
};

INT_PTR CALLBACK hidden_web_folder_proc(HWND dialog,UINT message,WPARAM wp,LPARAM lp) {
    auto* form = reinterpret_cast<HiddenWebFolderForm*>(GetWindowLongPtrW(dialog,DWLP_USER));
    if (message == WM_INITDIALOG) {
        form = reinterpret_cast<HiddenWebFolderForm*>(lp);
        SetWindowLongPtrW(dialog,DWLP_USER,reinterpret_cast<LONG_PTR>(form));
        form->appearance.apply(dialog,GetDpiForWindow(dialog));
        const auto& core = form->appearance.core;
        const auto heading = GetDlgItem(dialog,IDC_HIDDEN_WEB_ACCOUNT);
        SetWindowTextW(heading,wide(form->account).c_str());
        ui::style_dialog_label(heading,core,ToolIcon::mailAccount);
        const auto list = GetDlgItem(dialog,IDC_HIDDEN_WEB_LIST);
        (void)ui::style_list(core,list);
        ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        RECT bounds{};
        GetClientRect(list,&bounds);
        LVCOLUMNW column{LVCF_WIDTH};
        column.cx = bounds.right - (core.high_contrast() ? GetSystemMetricsForDpi(SM_CXVSCROLL,core.dpi()) : 0);
        ListView_InsertColumn(list,0,&column);
        for (int i = 0; i < static_cast<int>(form->paths.size()); ++i) {
            auto label = wide(std::string_view(form->paths[i]).substr(form->account.size()+1));
            if (label == L"INBOX") label = L"받은 편지함";
            LVITEMW row{LVIF_TEXT};
            row.iItem = i;
            row.pszText = label.data();
            ListView_InsertItem(list,&row);
        }
        (void)ui::style_tool_button(GetDlgItem(dialog,IDOK),core,ToolIcon::visible,ToolLabel::outlined);
        (void)ui::style_tool_button(GetDlgItem(dialog,IDCANCEL),core,ToolIcon::close,ToolLabel::outlined);
        ListView_SetItemState(list,0,LVIS_SELECTED | LVIS_FOCUSED,LVIS_SELECTED | LVIS_FOCUSED);
        SetFocus(list);
        return FALSE;
    }
    if (!form) return FALSE;
    const auto list = GetDlgItem(dialog,IDC_HIDDEN_WEB_LIST);
    if (message == WM_NOTIFY) {
        const auto& event = *reinterpret_cast<const NMHDR*>(lp);
        if (event.idFrom == IDC_HIDDEN_WEB_LIST && event.code == LVN_ITEMCHANGED)
            EnableWindow(GetDlgItem(dialog,IDOK),ListView_GetSelectedCount(list) > 0);
    }
    if (message != WM_COMMAND) return FALSE;
    if (LOWORD(wp) == IDCANCEL) { EndDialog(dialog,IDCANCEL); return TRUE; }
    if (LOWORD(wp) != IDOK) return FALSE;
    for (int row = -1; (row = ListView_GetNextItem(list,row,LVNI_SELECTED)) >= 0;)
        form->restored.push_back(form->paths[row]);
    if (!form->restored.empty()) EndDialog(dialog,IDOK);
    return TRUE;
}

void set_hidden_web_folders(App& a,HiddenWebFolders next) {
    const bool hideCurrent = !web_folder_hidden(a.hiddenWebFolders,a.folder) && web_folder_hidden(next,a.folder);
    const auto saved = nlohmann::json(next).dump();
    if (saved.size() > 1024 * 1024 ||
            !fw3::data::write(appName,hiddenWebFoldersSetting,saved.data(),static_cast<DWORD>(saved.size())))
        throw std::runtime_error("숨긴 폴더 설정을 저장할 수 없습니다.");
    a.hiddenWebFolders = std::move(next);
    refresh_folders(a,false,true);
    if (hideCurrent) {
        const auto accountInbox = std::string(account_folder_root(a.folder)) + "/INBOX";
        const auto found = a.folderItems.find({a.database,accountInbox});
        SetWindowTextW(a.search,L"");
        KillTimer(a.window,searchTimer);
        if (found != a.folderItems.end()) open_mailbox_folder(a,a.database,accountInbox);
        else if (same_store_path(a.database,a.primaryDatabase)) open_mailbox_folder(a,a.primaryDatabase,{});
        else request_mailbox_open(a,{a.primaryDatabase,std::string(inbox)});
    }
}

void restore_hidden_web_folders(App& a,std::string_view account) {
    HiddenWebFolderForm form{ui::DialogAppearance(a.theme),std::string(account)};
    const auto prefix = form.account + '/';
    for (auto path = a.hiddenWebFolders.lower_bound(prefix);
            path != a.hiddenWebFolders.end() && path->starts_with(prefix); ++path)
        form.paths.push_back(*path);
    if (form.paths.empty()) return;
    if (DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_HIDDEN_WEB_FOLDERS),a.window,
            hidden_web_folder_proc,reinterpret_cast<LPARAM>(&form)) != IDOK) return;
    auto next = a.hiddenWebFolders;
    for (const auto& path : form.restored) {
        for (auto parent = path; parent.starts_with(prefix); parent.resize(parent.rfind('/')))
            next.erase(parent);
    }
    set_hidden_web_folders(a,std::move(next));
}

void open_account_status(App& a,const std::vector<std::string>& accounts);

bool folder_context(App& a,HWND tree,POINT where,bool keyboard = false) {
    if (a.closeAfterPreviewReads) return false;
    HTREEITEM node{};
    if (keyboard) {
        node = TreeView_GetSelection(tree);
        RECT bounds{};
        if (!node || !ui::tree_label_rect(tree,node,bounds)) return false;
        where = {bounds.left,bounds.bottom};
        ClientToScreen(tree,&where);
    } else {
        TVHITTESTINFO hit{where};
        ScreenToClient(tree,&hit.pt);
        node = ui::hit_test_tree(tree,hit);
        if (!(hit.flags & (TVHT_ONITEM | TVHT_ONITEMRIGHT))) return false;
    }
    const auto target = tree_folder(a,tree,node);
    const auto& folder = target.second;
    if (target.first.empty() || a.worker.joinable()) return false;
    const bool writable = !store_is_read_only(target.first);
    const bool canManage = writable && !is_google_store(a,target.first) && (folder.empty() || is_mailbox_folder(folder));
    const auto mailbox = std::ranges::find_if(a.mailboxFolders,[&](const auto& candidate) {
        return same_store_path(candidate.path,target.first);
    });
    const auto account = account_folder_root(folder);
    const bool accountFolder = !account.empty() && folder.size() > account.size();
    const auto accounts = mailbox != a.mailboxFolders.end() && mailbox->googleAccount.empty() && !account.empty()
        ? mail_accounts() : std::vector<std::string>{};
    const bool webAccount = mailbox != a.mailboxFolders.end() && !account.empty() &&
        (mailbox->googleAccount == account || std::ranges::find(accounts,account) != accounts.end());
    const bool canMark = writable && mailbox != a.mailboxFolders.end() &&
        (is_mailbox_folder(folder) || accountFolder) && std::ranges::find(mailbox->names,folder) != mailbox->names.end();
    const auto parent = TreeView_GetParent(tree,node);
    HTREEITEM above{}, below{};
    if (parent && orderable_folder(target) && same_store_path(tree_folder(a,tree,parent).first,target.first)) {
        const auto siblings = folder_siblings(a,tree,parent,target.first);
        const auto current = std::ranges::find(siblings,node,&Sibling::first);
        if (current != siblings.end()) {
            if (current != siblings.begin()) above = std::prev(current)->first;
            if (std::next(current) != siblings.end()) below = std::next(current)->first;
        }
    }
    if (!canManage && !canMark && !above && !below && !webAccount) return false;
    Menu menu;
    if (canManage) {
        menu.add(addLocalFolder,L"새 폴더…");
        if (can_rename_mailbox(a,target)) menu.add(renameMailbox,L"메일함 이름 바꾸기…");
        if (is_managed_mailbox_folder(folder,!same_store_path(target.first,a.primaryDatabase))) {
            menu.add(renameLocalFolder,L"이름 바꾸기…");
            menu.add(deleteLocalFolder,L"폴더 삭제…");
        }
        if (canMark) menu.separator();
    }
    if (canMark) menu.add(markFolderRead,L"모두 읽음으로 표시…");
    if (canManage && folder == trash) menu.add(emptyTrashFolder,L"휴지통 비우기…");
    if (webAccount) {
        if (accountFolder) menu.add(hideWebFolder,L"폴더 숨김");
        else {
            menu.add(checkAccountConnection,L"연결 상태 및 문제 해결…");
            const auto prefix = std::string(account) + '/';
            const auto item = a.hiddenWebFolders.lower_bound(prefix);
            menu.add(restoreWebFolders,L"폴더 숨김 해제…",
                item != a.hiddenWebFolders.end() && item->starts_with(prefix) ? MF_ENABLED : MF_GRAYED);
        }
    }
    if (above || below) {
        if (canManage || canMark) menu.separator();
        if (above) menu.add(folderOrderUp,L"위로 이동");
        if (below) menu.add(folderOrderDown,L"아래로 이동");
    }
    const auto action = ui::track_popup_menu(a.core,menu.handle,TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON,
        where.x,where.y,a.window,{{addLocalFolder,ToolIcon::add},{renameLocalFolder,ToolIcon::edit},
            {renameMailbox,ToolIcon::edit},{deleteLocalFolder,ToolIcon::remove},{markFolderRead,ToolIcon::mailRead},
            {checkAccountConnection,ToolIcon::mailAccount},{emptyTrashFolder,ToolIcon::remove},{hideWebFolder,ToolIcon::hide},{restoreWebFolders,ToolIcon::visible}},tree);
    if (action == addLocalFolder || action == renameLocalFolder) manage_local_folder(a,target,action == renameLocalFolder);
    if (action == deleteLocalFolder) delete_local_folder(a,target);
    if (action == renameMailbox) rename_mailbox_label(a,target.first);
    if (action == markFolderRead) mark_folder_read(a,target);
    if (action == emptyTrashFolder) empty_trash_folder(a,target.first);
    if (action == checkAccountConnection) open_account_status(a,{std::string(account)});
    if (action == hideWebFolder) {
        auto next = a.hiddenWebFolders;
        next.insert(folder);
        set_hidden_web_folders(a,std::move(next));
    }
    if (action == restoreWebFolders) restore_hidden_web_folders(a,account);
    if (action == folderOrderUp || action == folderOrderDown)
        reorder_folder(a,tree,node,action == folderOrderUp ? above : below,action == folderOrderDown);
    return true;
}
template<class Work>
void launch(App& a, const wchar_t* status, Work&& work, bool searchCaching = false) {
    if (a.worker.joinable()) throw std::runtime_error("Another mailbox operation is in progress");
    KillTimer(a.window,jobStatusTimer);
    a.jobStatus.clear();
    a.undoTrash.reset();
    a.jobDatabase = a.database;
    a.worker = std::jthread([&a, task = std::forward<Work>(work)](std::stop_token stop) mutable {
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
void relocate_folder(App& a,const FolderKey& item,std::string destination,bool rename) {
    const auto& [database,source] = item;
    if (rename && source == destination) return;
    const bool additional = !same_store_path(database,a.primaryDatabase);
    auto start = [&a,database,source,destination=std::move(destination),rename,additional] {
        launch(a,rename ? L"폴더 이름을 바꾸는 중…" : L"폴더를 이동하는 중…",
            [database,source,destination,rename,additional](std::stop_token stop) {
                Store store(database,true);
                JobResult job{rename ? L"폴더 이름을 바꿨습니다." : L"폴더를 이동했습니다."};
                job.previousFolder = source;
                if (rename) {
                    job.folder = destination;
                    store.rename_mailbox_folder(source,destination,additional,stop);
                } else job.folder = store.move_mailbox_folder(source,destination,additional,stop);
                return job;
            });
        a.jobDatabase = database;
        a.folderRelocationRunning = true;
    };
    if (a.activeLocalMessageState || !a.localMessageStates.empty()) a.afterLocalMessageStates = std::move(start);
    else start();
}

void finish_folder_relocation(App& a) {
    auto result = std::exchange(a.result,{});
    const auto database = a.jobDatabase;
    if (!result.previousFolder.empty()) {
        const auto& from = result.previousFolder;
        const auto& to = result.folder;
        const FolderPathChange pathChange{database,from,to};
        if (a.pendingMailboxOpen) pathChange.relocate(*a.pendingMailboxOpen);
        update_folder_order_paths(database,from,to);
        for (auto& request : a.localMessageStates)
            if (same_store_path(request.database,database) && folder_in_branch(request.folder,from))
                request.folder = to + request.folder.substr(from.size());
        const bool active = same_store_path(database,a.database);
        if (active && folder_in_branch(a.folder,from))
            load_folder(a,to + a.folder.substr(from.size()),a.previewId,&pathChange);
        else refresh_folders(a,!active,false,{},&pathChange);
        if (const auto item = a.folderItems.find({database,to}); item != a.folderItems.end())
            TreeView_EnsureVisible(item->second.tree,item->second.item);
        queue_folder_unread(a,database);
    }
    enable_commands(a);
    show_job_status(a,result.status);
}

void mark_folder_read(App& a,const FolderKey& target) {
    const auto& [database,folder] = target;
    const auto caption = L"“" + display_folder(a,folder) + L"” 폴더의 메일을 모두 읽음으로 표시할까요?";
    if (MessageBoxW(a.window,caption.c_str(),L"모두 읽음으로 표시",MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
        return;
    launch(a,L"폴더의 메일을 읽음으로 표시하는 중…",[database,folder](std::stop_token stop) {
        Store store(database,true);
        const auto count = mark_mail_folder_read(store,folder,stop);
        return JobResult{L"읽음 상태를 적용했습니다. · 이 PC의 메일 " + std::to_wstring(count) + L"통 변경"};
    });
    a.jobDatabase = database;
}
void empty_trash_folder(App& a,const fs::path& database) {
    if (store_is_read_only(database)) return;
    const auto caption = L"“" + database.filename().native() + L"”의 휴지통을 비울까요?\n\n"
        L"휴지통에만 있는 메일은 영구 삭제됩니다. 다른 폴더에도 있는 메일은 해당 폴더에 남습니다.";
    if (MessageBoxW(a.window,caption.c_str(),L"휴지통 비우기",MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES ||
        a.worker.joinable()) return;
    launch(a,L"휴지통을 비우는 중…",[database](std::stop_token stop) {
        Store store(database,true,5000);
        const auto result = store.empty_local_trash(stop);
        auto status = L"휴지통에서 " + std::to_wstring(result.deleted + result.removedCopies) + L"통을 정리했습니다.";
        if (result.pending) status += L" · 발송 기록이 있는 " + std::to_wstring(result.pending) + L"통은 유지했습니다.";
        return JobResult{std::move(status)};
    });
    a.jobDatabase = database;
}
void delete_local_folder(App& a,const FolderKey& target) {
    if (store_is_read_only(target.first)) return;
    const auto& [database,path] = target;
    const auto question = L"“" + wide(path) + L"” 폴더와 하위 폴더를 삭제할까요?\n\n"
        L"이 폴더에만 있는 메일은 휴지통으로 이동합니다.";
    if (MessageBoxW(a.window,question.c_str(),L"폴더 삭제",MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
    const bool additional = !same_store_path(database,a.primaryDatabase);
    launch(a,L"폴더 삭제 중…",[database,path,additional](std::stop_token stop) {
        Store store(database,true,5000);
        const auto moved = store.delete_mailbox_folder(path,additional,stop);
        const auto folders = store.folders();
        const auto fallback = std::ranges::find(folders,trash) != folders.end() ? std::string(trash) :
            folders.empty() ? std::string(inbox) : folders.front();
        return JobResult{L"폴더를 삭제했습니다. 휴지통으로 이동한 메일 " + std::to_wstring(moved) + L"개",
            fallback,0,path};
    });
    a.jobDatabase = database;
}
std::string choose_account(App& a, HWND trigger,const std::vector<std::string>& accounts = mail_accounts()) {
    if (accounts.empty()) return {};
    if (accounts.size() == 1) return accounts[0];
    Menu menu;
    for (size_t i = 0; i < accounts.size() && i < 1000; ++i) {
        auto label = wide(accounts[i]);
        if (const auto issue = a.issue_for(accounts[i]); issue != ConnectionIssue::none)
            label += std::wstring(L"  ·  ") + issue_label(issue);
        menu.add(accountChoice + static_cast<UINT>(i),label);
    }
    const auto command = menu.show(a.window, trigger, a.core);
    if (command < accountChoice || command - accountChoice >= accounts.size()) return {};
    return accounts[command - accountChoice];
}

std::wstring gmail_sync_status(const GmailSyncResult& result) {
    auto status = L"Gmail 폴더 " + std::to_wstring(result.folders) + L"개 동기화 완료";
    if (result.failed)
        status += L" · 실패 " + std::to_wstring(result.failed) + L"개 · " + wide(result.firstError);
    return status;
}

bool record_sync(App& a,const std::string& account,ConnectionIssue issue) {
    const auto before = a.issue_for(account);
    a.latestSync[account] = issue;
    if (issue == ConnectionIssue::none) a.notifiedAccounts.erase(account);
    if (const auto last = a.lastChecks.find(account); last != a.lastChecks.end())
        last->second.synced(issue);
    return before != a.issue_for(account);
}

void post_job_progress(App& a,std::wstring status) {
    const std::lock_guard lock(a.syncStatusMutex);
    a.pendingSyncStatus = std::move(status);
    if (!a.syncStatusPosted) a.syncStatusPosted = PostMessageW(a.window,mailSyncProgress,0,0) != FALSE;
}

MailSyncProgress report_mail_sync(App& a,std::string_view account) {
    return [&a, accountLabel = L" · " + wide(account), lastFolder = std::string{}, lastDone = size_t{},
            lastTotal = std::optional<size_t>{}, lastUpdate = ULONGLONG{}]
            (std::string_view folder,size_t done,std::optional<size_t> total) mutable {
        const auto now = GetTickCount64();
        if (lastUpdate && folder == lastFolder && total == lastTotal &&
            (done == lastDone || (total && done != *total && now - lastUpdate < 180))) return;
        lastFolder = folder;
        lastDone = done;
        lastTotal = total;
        lastUpdate = now;
        if (folder.empty()) {
            post_job_progress(a,L"서버에서 폴더 목록을 확인하는 중…" + accountLabel);
            return;
        }
        const auto slash = folder.rfind('/');
        const auto name = folder.substr(slash == folder.npos ? 0 : slash + 1);
        auto caption = name == "INBOX" ? std::wstring(L"받은 편지함") : folder_label(name);
        if (total) caption += L" 동기화 중 (" + std::to_wstring(done) + L"/" + std::to_wstring(*total) + L")";
        else caption += L" · 서버에서 메일 목록을 확인하는 중…";
        post_job_progress(a,caption + accountLabel);
    };
}

GmailSyncResult sync_google_with_progress(App& a,Store& store,std::string_view account,std::stop_token stop,
                                        int* newMessages = nullptr) {
    return gmail_sync_all(store,account,stop,[window = a.window](size_t done,size_t) {
        if (!done) PostMessageW(window,googleFoldersReady,0,0);
    },report_mail_sync(a,account),newMessages);
}

void sync_all_google(App& a) {
    if (a.worker.joinable()) return;
    const auto google = gmail_accounts();
    const auto selected = account_folder_root(a.folder);
    const auto account = std::ranges::find(google,selected) == google.end()
        ? choose_account(a,a.button(refresh),google) : std::string(selected);
    if (account.empty()) return;
    const auto caption = wide(account) + L" · Gmail 서버에 연결하는 중…";
    launch(a,caption.c_str(),[&a,account](std::stop_token stop) {
        const auto path = google_store_path(account);
        Store target(path);
        JobResult result{{},{},0,{},path,true};
        int fresh{};
        try {
            const auto synced = sync_google_with_progress(a,target,account,stop,&fresh);
            result.status = gmail_sync_status(synced);
            if (!stop.stop_requested()) result.syncResults.emplace_back(account,connection_issue(synced.firstError));
        } catch (const std::exception& error) {
            if (!stop.stop_requested()) result.syncResults.emplace_back(account,connection_issue(error.what()));
            result.status = stop.stop_requested() ? L"Gmail 동기화를 취소했습니다." :
                wide(account) + L" · 동기화 실패 · " + wide(error.what());
        }
        if (fresh) result.newMail.emplace_back(path,account,fresh);
        return result;
    });
}
void import_file(App& a, const fs::path& path) {
    if (a.store->is_read_only()) return;
    if (path.empty()) return;
    launch(a, L"메일 가져오는 중…", [&a,path,database = is_google_store(a,a.database) ? a.primaryDatabase : a.database](std::stop_token stop) {
        Store store(database);
        if (_wcsicmp(path.extension().c_str(), L".fw3mail") == 0) {
            try {
                const auto count = store.import_archive(path,stop,[&a,last=ULONGLONG{}](Id done,Id total) mutable {
                    const auto now = GetTickCount64();
                    if (done && done != total && now-last < 180) return;
                    last = now;
                    post_job_progress(a,L"사서함 가져오는 중 (" + std::to_wstring(done) + L"/" + std::to_wstring(total) + L")");
                });
                return JobResult{std::to_wstring(count) + L"개 메일 가져오기 완료",{},0,{},database};
            } catch (const std::exception&) {
                if (stop.stop_requested()) return JobResult{L"사서함 가져오기를 취소했습니다.",{},0,{},database};
                throw;
            }
        }
        const auto id = store.import_message(path);
        return JobResult{L"메일을 가져왔습니다.", std::string(inbox), id,{},database};
    });
}
bool configure_google(App& a) {
    const auto path = pick_file(a.window, googleGuid, L"Google 데스크톱 OAuth 사용자 인증 정보",
                                L"Google OAuth JSON", L"*.json");
    if (path.empty()) return false;
    gmail_save_login_client(path);
    return true;
}

void separate_google_mailboxes(App& a) {
    if (a.namedMailbox || a.reader || a.worker.joinable() || a.startupFolders) return;
    std::vector<FolderKey> pending;
    for (const auto& account : gmail_accounts()) {
        const auto prefix = account + '/';
        const auto online = std::ranges::find(a.mailboxFolders,account,&MailboxFolders::googleAccount);
        for (const auto& mailbox : a.mailboxFolders) {
            if (!mailbox.googleAccount.empty() ||
                (online != a.mailboxFolders.end() && std::ranges::any_of(online->migratedSources,[&](const auto& source) {
                    return same_store_path(source,mailbox.path);
                }))) continue;
            if (std::ranges::any_of(mailbox.names,[&](const auto& name) { return name.starts_with(prefix); }))
                pending.emplace_back(mailbox.path,account);
        }
        if (online == a.mailboxFolders.end() &&
            std::ranges::none_of(pending,[&](const auto& item) { return item.second == account; }))
            pending.emplace_back(fs::path{},account);
    }
    if (pending.empty()) return;
    launch(a,L"Google 계정 메일함을 정리하는 중…",[pending = std::move(pending)](std::stop_token stop) {
        std::wstring failure;
        for (const auto& [source,account] : pending) {
            if (stop.stop_requested()) break;
            try {
                Store target(google_store_path(account),false,5000);
                target.create_folder(account);
                if (!source.empty()) target.copy_google_mailbox(source,account,stop);
            } catch (const std::exception& error) {
                if (failure.empty()) failure = wide(error.what());
            }
        }
        return JobResult{stop.stop_requested() ? L"Google 계정 메일함 정리를 취소했습니다." :
            failure.empty() ? L"Google 계정 메일함 정리 완료" : L"Google 메일함 정리 실패: " + failure};
    });
    a.jobDatabase.clear();
}

void set_google_connection(App& a,const wchar_t* heading,const wchar_t* details,bool running) {
    if (!a.googleDialog) return;
    const auto dialog = a.googleDialog;
    SetDlgItemTextW(dialog,IDC_GOOGLE_HEADING,heading);
    SetDlgItemTextW(dialog,IDC_GOOGLE_DETAILS,details);
    const auto progress = GetDlgItem(dialog,IDC_GOOGLE_PROGRESS);
    SendMessageW(progress,PBM_SETMARQUEE,running ? TRUE : FALSE,0);
    ShowWindow(progress,running ? SW_SHOWNA : SW_HIDE);
    const auto close = GetDlgItem(dialog,IDCANCEL);
    SetWindowTextW(close,running ? L"취소" : L"닫기");
    ui::set_tool_button_enabled(close,true);
}

void sign_in(App&,Id,std::string);
void setup_server(App&,bool,Id,std::string);
void edit_server_account(App&,const std::vector<std::string>&);
void show_account_status(App&);
void run_account_check(App&,bool all = false);

void setup_health_list(App& a,HWND list) {
    const auto& core = a.googleAppearance->core;
    (void)ui::style_list(core,list);
    ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    constexpr const wchar_t* labels[]{L"메일 계정",L"수신",L"발신",L"최근 동기화"};
    RECT bounds{};
    GetClientRect(list,&bounds);
    const int available = bounds.right - GetSystemMetricsForDpi(SM_CXVSCROLL,core.dpi());
    const int status = available * 21 / 100;
    for (int i = 0; i < 4; ++i) {
        LVCOLUMNW column{LVCF_WIDTH | LVCF_TEXT};
        column.cx = i == 0 ? available - status * 3 : status;
        column.pszText = const_cast<wchar_t*>(labels[i]);
        ListView_InsertColumn(list,i,&column);
    }
    for (int i = 0; i < static_cast<int>(a.healthAccounts.size()); ++i) {
        auto name = wide(a.healthAccounts[i]);
        LVITEMW row{LVIF_TEXT};
        row.iItem = i;
        row.pszText = name.data();
        ListView_InsertItem(list,&row);
    }
}

INT_PTR CALLBACK google_connection_proc(HWND dialog,UINT message,WPARAM wp,LPARAM lp) {
    auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(dialog,DWLP_USER));
    if (message == WM_INITDIALOG) {
        app = reinterpret_cast<App*>(lp);
        SetWindowLongPtrW(dialog,DWLP_USER,reinterpret_cast<LONG_PTR>(app));
        app->googleDialog = dialog;
        auto& appearance = app->googleAppearance.emplace(app->theme);
        appearance.apply(dialog,GetDpiForWindow(dialog));
        ui::style_dialog_label(GetDlgItem(dialog,IDC_GOOGLE_HEADING),appearance.core,ToolIcon::mailAccount);
        (void)ui::style_tool_button(GetDlgItem(dialog,IDCANCEL),appearance.core,ToolIcon::close,ToolLabel::outlined);
        if (GetDlgItem(dialog,IDC_HEALTH_RETRY)) {
            setup_health_list(*app,GetDlgItem(dialog,IDC_HEALTH_LIST));
            (void)ui::style_tool_button(GetDlgItem(dialog,IDC_HEALTH_ALL),appearance.core,ToolIcon::mailAccount,ToolLabel::outlined);
            (void)ui::style_tool_button(GetDlgItem(dialog,IDC_HEALTH_RETRY),appearance.core,ToolIcon::refresh,ToolLabel::outlined);
            (void)ui::style_tool_button(GetDlgItem(dialog,IDC_HEALTH_FIX),appearance.core,ToolIcon::settings,ToolLabel::outlined);
        } else set_google_connection(*app,L"Google 로그인 준비 중",L"기본 브라우저를 여는 중입니다.",true);
        return TRUE;
    }
    if (!app) return FALSE;
    if (message == WM_NCDESTROY) {
        app->googleDialog = nullptr;
        if (!app->checkedAccount.empty()) {
            app->checkedAccount.clear();
            app->activeCheck.clear();
            app->healthAccounts.clear();
            app->pendingChecks.clear();
            app->accountCheckWorker.request_stop();
        }
        return FALSE;
    }
    if (!app->checkedAccount.empty()) {
        if (message == WM_TIMER && wp == IDC_HEALTH_RETRY) {
            KillTimer(dialog,wp);
            show_account_status(*app);
            return TRUE;
        }
        if (message == WM_NOTIFY) {
            const auto& event = *reinterpret_cast<const NMHDR*>(lp);
            if (event.idFrom == IDC_HEALTH_LIST && event.code == LVN_ITEMCHANGED) {
                const auto& change = *reinterpret_cast<const NMLISTVIEW*>(lp);
                if ((change.uNewState & LVIS_SELECTED) && !(change.uOldState & LVIS_SELECTED) &&
                    static_cast<size_t>(change.iItem) < app->healthAccounts.size()) {
                    app->checkedAccount = app->healthAccounts[change.iItem];
                    show_account_status(*app);
                }
            } else if (event.idFrom == IDC_HEALTH_LIST && event.code == NM_DBLCLK &&
                       reinterpret_cast<const NMITEMACTIVATE*>(lp)->iItem >= 0)
                PostMessageW(dialog,WM_COMMAND,IDC_HEALTH_RETRY,0);
        }
        const auto id = LOWORD(wp);
        if (message == WM_COMMAND && (id == IDC_HEALTH_RETRY || id == IDC_HEALTH_ALL || id == IDC_HEALTH_FIX ||
            (id == IDOK && GetFocus() == GetDlgItem(dialog,IDC_HEALTH_LIST)))) {
            if (app->accountCheckWorker.joinable()) return TRUE;
            try {
                if (id != IDC_HEALTH_FIX) run_account_check(*app,id == IDC_HEALTH_ALL);
                else if (app->worker.joinable())
                    SetDlgItemTextW(dialog,IDC_HEALTH_GUIDE,L"진행 중인 작업이 끝나면 다시 선택하세요.");
                else {
                    const auto account = app->checkedAccount;
                    const auto& report = app->lastChecks.at(account);
                    const auto check = report.result;
                    const auto issue = report.issue();
                    DestroyWindow(dialog);
                    if (check.google) sign_in(*app,0,account);
                    else if (issue == ConnectionIssue::credentials) setup_server(*app,check.naver,0,account);
                    else edit_server_account(*app,{account});
                }
            } catch (const std::exception& e) { error_box(app->window,e); }
            return TRUE;
        }
    }
    if (message == WM_CLOSE || (message == WM_COMMAND && (LOWORD(wp) == IDCANCEL || LOWORD(wp) == IDOK))) {
        if (app->signingIn) {
            app->worker.request_stop();
            SetDlgItemTextW(dialog,IDC_GOOGLE_HEADING,L"Google 연결 취소 중");
            SetDlgItemTextW(dialog,IDC_GOOGLE_DETAILS,L"진행 중인 작업을 정리하고 있습니다.");
            ui::set_tool_button_enabled(GetDlgItem(dialog,IDCANCEL),false);
        } else DestroyWindow(dialog);
        return TRUE;
    }
    return FALSE;
}

void show_account_status(App& a) {
    const auto& account = a.checkedAccount;
    const auto dialog = a.googleDialog;
    if (account.empty() || !dialog) return;
    const auto retry = GetDlgItem(dialog,IDC_HEALTH_RETRY);
    const auto all = GetDlgItem(dialog,IDC_HEALTH_ALL);
    const auto fix = GetDlgItem(dialog,IDC_HEALTH_FIX);
    const auto list = GetDlgItem(dialog,IDC_HEALTH_LIST);
    const auto now = GetTickCount64();
    const bool running = !a.activeCheck.empty();
    const bool checking = a.activeCheck == account;
    ULONGLONG next = 0;
    bool anyReady = false;
    for (int i = 0; i < static_cast<int>(a.healthAccounts.size()); ++i) {
        const auto& key = a.healthAccounts[i];
        const auto found = a.lastChecks.find(key);
        const auto* report = found == a.lastChecks.end() ? nullptr : &found->second;
        const auto sync = a.latestSync.find(key);
        if (!report || report->retryAt <= now) anyReady = true;
        else if (!next || next > report->retryAt) next = report->retryAt;
        const auto cell = [&](int column,const wchar_t* value) {
            wchar_t old[64]{};
            ListView_GetItemText(list,i,column,old,static_cast<int>(std::size(old)));
            if (wcscmp(old,value)) ListView_SetItemText(list,i,column,const_cast<wchar_t*>(value));
        };
        const auto pending = key == a.activeCheck ? L"검사 중" : L"미검사";
        cell(1,key == a.activeCheck || !report ? pending :
            report->newerFailure != ConnectionIssue::none ? issue_label(report->newerFailure) :
            report->recovered ? L"수신 복구" : issue_label(report->result.incoming));
        cell(2,key == a.activeCheck || !report ? pending : issue_label(report->result.outgoing));
        cell(3,sync == a.latestSync.end() ? L"기록 없음" :
            sync->second == ConnectionIssue::none ? L"성공" : issue_label(sync->second));
    }
    KillTimer(dialog,IDC_HEALTH_RETRY);
    if (!running && next) SetTimer(dialog,IDC_HEALTH_RETRY,static_cast<UINT>(next-now),nullptr);
    const auto found = a.lastChecks.find(account);
    const auto* last = found == a.lastChecks.end() ? nullptr : &found->second;
    const bool waiting = last && last->retryAt > now;
    ui::set_tool_button_enabled(retry,!running && !waiting);
    SetWindowTextW(retry,waiting ? L"재검사 대기" : last ? L"다시 검사" : L"선택 검사");
    ShowWindow(all,a.healthAccounts.size() > 1 ? SW_SHOWNA : SW_HIDE);
    ui::set_tool_button_enabled(all,!running && anyReady);
    SetDlgItemTextW(dialog,IDC_HEALTH_ACCOUNT,wide(account).c_str());
    const auto endpoint = [&](int id,const wchar_t* name,const wchar_t* value,ToolIcon icon) {
        const auto label = GetDlgItem(dialog,id);
        SetWindowTextW(label,(std::wstring(name) + L"   " + value).c_str());
        ui::style_dialog_label(label,a.googleAppearance->core,icon,ui::Type::strong);
    };
    const auto issue = last ? last->issue() : ConnectionIssue::none;
    const auto sync = a.latestSync.find(account);
    const bool syncFailed = sync != a.latestSync.end() && sync->second != ConnectionIssue::none;
    const bool failed = issue != ConnectionIssue::none;
    const bool google = last && last->result.google;
    const bool naver = last && last->result.naver;
    const bool recovered = last && last->recovered;
    const auto provider = google ? L"Gmail" : naver ? L"네이버 메일" : L"메일";
    const auto heading = std::wstring(provider) + (checking ? L" 서버 검사 중…" :
        failed ? L" 연결 확인 필요" : syncFailed ? L" 동기화 확인 필요" :
        recovered ? L" 수신 복구" : last ? L" 서버 연결 정상" : L" 연결 미검사");
    const auto incoming = !last ? ConnectionIssue::skipped :
        last->newerFailure != ConnectionIssue::none ? last->newerFailure : last->result.incoming;
    const auto outgoing = last ? last->result.outgoing : ConnectionIssue::skipped;
    endpoint(IDC_HEALTH_INCOMING,L"수신",checking ? L"검사 중" : recovered ? L"정상" : issue_label(incoming),
        !checking && !recovered && incoming != ConnectionIssue::skipped && incoming != ConnectionIssue::none ?
        ToolIcon::warning : ToolIcon::mailInbox);
    endpoint(IDC_HEALTH_OUTGOING,L"발신",checking ? L"검사 대기" : issue_label(outgoing),
        !checking && outgoing != ConnectionIssue::skipped && outgoing != ConnectionIssue::none ?
        ToolIcon::warning : ToolIcon::mailSend);
    std::wstring details;
    if (checking) details = L"수신 확인 후 발신 서버 인증을 검사합니다. 메일을 내려받거나 발송하지 않습니다.";
    else if (recovered) details = L"동기화가 다시 성공했습니다. 발신 인증은 다시 검사할 수 있습니다.";
    else if (last) details = L"검사 시각   " + display_date(last->date) + L"   ·   " +
        std::to_wstring(last->result.elapsedMs) + L" ms";
    else details = L"선택 검사로 수신 서버와 발신 서버 인증을 확인하세요.";
    details += L"\n자동 수신   ";
    if (a.namedMailbox) details += L"기본 창에서 관리";
    else if (!a.autoReceiveEnabled) details += L"꺼짐";
    else if (a.gmailReceiveProgress.contains(account) || (a.autoReceiveRunning && a.worker.joinable() &&
             !a.gmailReceivers.contains(account))) details += L"확인 중";
    else if (a.inboxErrors.contains(account)) details += L"재시도 대기";
    else details += L"켜짐";
    if (syncFailed) details += std::wstring(L"    ·    최근 동기화   ") + issue_label(sync->second);
    if (!a.namedMailbox) {
        const auto success = a.lastInboxSync.find(account);
        details += L"\n이번 실행 중 마지막 자동 수신   ";
        details += success == a.lastInboxSync.end() ? L"기록 없음" : display_date(success->second);
    }
    set_google_connection(a,heading.c_str(),details.c_str(),running);
    ui::style_dialog_label(GetDlgItem(dialog,IDC_GOOGLE_HEADING),a.googleAppearance->core,
        checking ? ToolIcon::refresh : failed || syncFailed ? ToolIcon::warning : ToolIcon::mailAccount,ui::Type::strong);
    const auto advice = checking ? L"검사 중에도 목록에서 다른 계정의 결과를 볼 수 있습니다." :
        failed ? connection_advice(issue,google,naver) :
        syncFailed && !last ? L"선택 검사로 현재 연결 상태와 필요한 조치를 확인하세요." :
        syncFailed ? L"새로 고침 메뉴에서 실패한 폴더를 다시 동기화하세요." :
        !last ? L"전체 검사는 재검사 대기 중인 계정을 제외하고 한 계정씩 진행합니다." :
        !a.autoReceiveEnabled && !a.namedMailbox ? L"새 메일을 자동으로 받으려면 새로 고침 메뉴에서 ‘받은 편지함 자동 확인’을 켜세요." :
        recovered ? L"수신 문제에 대한 이전 경고를 해제했습니다." :
        L"수신과 발신 인증을 확인했습니다. 메일이 보이지 않으면 해당 폴더를 새로 고침하세요.";
    SetDlgItemTextW(dialog,IDC_HEALTH_GUIDE,advice);
    const bool repair = !checking && (google ? issue == ConnectionIssue::auth || issue == ConnectionIssue::credentials : failed);
    ShowWindow(fix,repair ? SW_SHOWNA : SW_HIDE);
    if (repair) {
        SetWindowTextW(fix,google ? L"Google로 다시 로그인" :
            issue == ConnectionIssue::credentials ? L"계정 다시 연결" : L"계정 설정 수정");
        ui::set_tool_button_enabled(fix,!running);
    }
    NotifyWinEvent(EVENT_OBJECT_NAMECHANGE,GetDlgItem(dialog,IDC_GOOGLE_HEADING),OBJID_CLIENT,CHILDID_SELF);
}

void next_account_check(App& a) {
    while (!a.pendingChecks.empty()) {
        const auto account = std::move(a.pendingChecks.front());
        a.pendingChecks.pop_front();
        if (const auto last = a.lastChecks.find(account); last != a.lastChecks.end() &&
            last->second.retryAt > GetTickCount64()) continue;
        a.activeCheck = account;
        try {
            a.accountCheckWorker = std::jthread([&a,account,window=a.window](std::stop_token stop) {
                ConnectionCheck result;
                try { result = check_mail_connection(account,stop); }
                catch (const std::exception& e) { result.incoming = connection_issue(e.what()); }
                a.accountCheckResult = result;
                PostMessageW(window,accountCheckDone,0,0);
            });
        } catch (...) {
            DestroyWindow(a.googleDialog);
            throw;
        }
        break;
    }
    show_account_status(a);
}

void run_account_check(App& a,bool all) {
    if (a.checkedAccount.empty() || a.accountCheckWorker.joinable()) return;
    if (all) a.pendingChecks.assign(a.healthAccounts.begin(),a.healthAccounts.end());
    else a.pendingChecks.push_back(a.checkedAccount);
    next_account_check(a);
}

void open_account_status(App& a,const std::vector<std::string>& accounts) {
    if (a.signingIn || a.accountCheckWorker.joinable()) {
        if (a.googleDialog) SetForegroundWindow(a.googleDialog);
        else SetWindowTextW(a.status,L"이전 연결 검사를 취소하는 중입니다. 잠시 후 다시 시도하세요.");
        return;
    }
    if (accounts.empty()) return;
    if (a.googleDialog) DestroyWindow(a.googleDialog);
    a.healthAccounts = accounts.size() == 1 ? mail_accounts() : accounts;
    if (a.healthAccounts.empty()) return;
    const auto problem = std::ranges::find_if(a.healthAccounts,[&](const auto& id) {
        return a.issue_for(id) != ConnectionIssue::none;
    });
    const auto preferred = accounts.size() == 1 ? std::string_view(accounts.front()) : account_folder_root(a.folder);
    auto selected = std::ranges::find(a.healthAccounts,preferred);
    if (accounts.size() > 1 && problem != a.healthAccounts.end()) selected = problem;
    if (selected == a.healthAccounts.end()) {
        if (accounts.size() == 1) return;
        selected = a.healthAccounts.begin();
    }
    const auto dialog = CreateDialogParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_ACCOUNT_HEALTH),
        a.window,google_connection_proc,reinterpret_cast<LPARAM>(&a));
    if (!dialog) throw std::runtime_error("계정 연결 상태 창을 열 수 없습니다.");
    const auto list = GetDlgItem(dialog,IDC_HEALTH_LIST);
    const auto index = static_cast<int>(selected-a.healthAccounts.begin());
    ListView_SetItemState(list,index,LVIS_SELECTED | LVIS_FOCUSED,LVIS_SELECTED | LVIS_FOCUSED);
    ListView_EnsureVisible(list,index,FALSE);
    a.checkedAccount = *selected;
    run_account_check(a);
    ShowWindow(dialog,SW_SHOW);
    SetFocus(list);
}

void sign_in(App& a, Id draftToKeep = 0,std::string expectedAccount = {}) {
    if (a.signingIn) {
        if (a.googleDialog) SetForegroundWindow(a.googleDialog);
        return;
    }
    if (a.worker.joinable()) return;
    if (a.googleDialog) DestroyWindow(a.googleDialog);
    const auto dialog = CreateDialogParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_GOOGLE_CONNECTION),
        a.window,google_connection_proc,reinterpret_cast<LPARAM>(&a));
    if (!dialog) throw std::runtime_error("Google 계정 연결 창을 열 수 없습니다.");
    ShowWindow(dialog,SW_SHOW);
    if (!gmail_has_login_client()) {
        set_google_connection(a,L"Google 로그인 설정이 필요합니다.",
            L"Google 로그인 설정이 포함된 설치본을 사용하세요.",false);
        return;
    }
    launch(a,L"Google 계정을 연결하는 중…",[&a,draftToKeep,window = a.window,expectedAccount](std::stop_token stop) {
        const auto progress = [window](GmailLoginStage stage) {
            PostMessageW(window,googleLoginProgress,static_cast<WPARAM>(stage),0);
        };
        std::string account;
        try { account = gmail_login({},stop,progress,expectedAccount); }
        catch (...) {
            if (stop.stop_requested()) return JobResult{L"Google 로그인을 취소했습니다."};
            throw;
        }
        const auto connected = wide(account) + L" 연결 완료";
        const auto database = google_store_path(account);
        Store store(database);
        store.create_folder(account);
        if (draftToKeep) {
            JobResult result{connected + L" · 초안을 보낼 수 있습니다.",std::string(drafts),draftToKeep};
            result.syncResults.emplace_back(account,ConnectionIssue::none);
            result.reconnectedAccount = account;
            return result;
        }
        try {
            progress(GmailLoginStage::syncingMail);
            const auto synced = sync_google_with_progress(a,store,account,stop);
            JobResult result{gmail_sync_status(synced),synced.folders ? account + "/INBOX" : std::string{},0,{},database};
            if (!stop.stop_requested()) result.syncResults.emplace_back(account,connection_issue(synced.firstError));
            result.reconnectedAccount = account;
            return result;
        } catch (const std::exception& error) {
            JobResult result{connected + (stop.stop_requested() ? L" · 동기화를 취소했습니다."
                : L" · 동기화 실패\n" + wide(error.what()))};
            if (!stop.stop_requested()) result.syncResults.emplace_back(account,connection_issue(error.what()));
            result.reconnectedAccount = account;
            return result;
        }
    });
    a.signingIn = true;
    enable_commands(a);
}
void setup_server(App& a, bool naver, Id draftToKeep = 0,std::string expectedAccount = {}) {
    if (a.worker.joinable()) return;
    auto server = choose_server_account(a.window,a.theme,naver);
    if (!server) return;
    if (!expectedAccount.empty() && _stricmp(server->address.c_str(),expectedAccount.c_str()) != 0)
        throw std::runtime_error("연결 상태 창에서 선택한 메일 주소와 일치하지 않습니다.");
    launch(a,L"수신·발신 서버에 연결하는 중…", [&a,server=std::move(*server),draftToKeep,
        database=a.primaryDatabase](std::stop_token stop) {
        save_server_account(server,stop);
        auto address = wide(server.address);
        CharLowerBuffW(address.data(),static_cast<DWORD>(address.size()));
        const auto account = utf8(address);
        try {
            Store store(database);
            store.create_folder(account);
            if (draftToKeep)
                return JobResult{L"계정 연결 완료 · 초안을 보낼 수 있습니다.",std::string(drafts),draftToKeep,{},{},true};
            const auto count = mail_sync(store,account,{},100,stop,report_mail_sync(a,account));
            JobResult result{L"계정 연결 완료 · " + std::to_wstring(count) + L"개 메일 동기화",account+"/INBOX",0,{},database};
            result.reconnectedAccount = account;
            result.syncResults.emplace_back(account,ConnectionIssue::none);
            return result;
        } catch (const std::exception& error) {
            JobResult result{stop.stop_requested() ? L"계정 연결 완료 · 동기화 취소"
                : L"계정 연결 완료 · 동기화 실패: " + wide(error.what()),{},0,{},database};
            if (!stop.stop_requested()) result.syncResults.emplace_back(account,connection_issue(error.what()));
            return result;
        }
    });
}

void edit_server_account(App& a,const std::vector<std::string>& accounts) {
    if (a.worker.joinable()) return;
    const auto account = choose_account(a,a.button(settings),accounts);
    if (account.empty()) return;
    const auto saved = server_account_settings(account);
    auto edited = choose_server_account(a.window,a.theme,false,&saved);
    if (!edited) return;
    launch(a,L"변경한 수신·발신 서버를 확인하는 중…",[edited = std::move(*edited)](std::stop_token stop) mutable {
        const auto address = edited.address;
        update_server_account(std::move(edited),stop);
        JobResult result{L"서버 계정 설정을 저장했습니다."};
        result.reconnectedAccount = address;
        return result;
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

fs::path receiving_mailbox(const App& a,std::string_view account,const std::vector<std::string>& google) {
    if (std::ranges::find(google,account) != google.end()) return google_store_path(account);
    const auto prefix = std::string(account) + '/';
    const auto stored = std::ranges::find_if(a.mailboxFolders,[&](const auto& mailbox) {
        return std::ranges::any_of(mailbox.names,[&](const auto& name) { return name == account || name.starts_with(prefix); });
    });
    return stored != a.mailboxFolders.end() ? stored->path : a.primaryDatabase;
}

void schedule_receive(App& a,UINT interval) {
    KillTimer(a.window,autoReceiveTimer);
    if (a.autoReceiveEnabled) SetTimer(a.window,autoReceiveTimer,interval,nullptr);
}

void CALLBACK retire_gmail_receiver(PTP_CALLBACK_INSTANCE,void* context) {
    delete static_cast<std::jthread*>(context);
}

void retire_gmail_receiver(std::jthread& receiver) {
    receiver.request_stop();
    auto* retired = new (std::nothrow) std::jthread(std::move(receiver));
    if (!retired) receiver.join();
    else if (!TrySubmitThreadpoolCallback(retire_gmail_receiver,retired,nullptr)) delete retired;
}

void stop_gmail_receivers(App& a) {
    if (auto updates = std::exchange(a.inboxUpdates,{})) {
        const std::lock_guard guard(updates->mutex);
        updates->window = nullptr;
        updates->pending.clear();
    }
    for (auto& entry : a.gmailReceivers) retire_gmail_receiver(entry.second);
    a.gmailReceivers.clear();
    a.inboxErrors.clear();
    a.gmailReceiveProgress.clear();
}

void start_gmail_receivers(App& a,const std::vector<std::string>& accounts) {
    bool progressRemoved = false;
    for (auto it=a.gmailReceivers.begin(); it!=a.gmailReceivers.end();) {
        if (std::ranges::find(accounts,it->first) != accounts.end()) { ++it; continue; }
        retire_gmail_receiver(it->second);
        progressRemoved |= a.gmailReceiveProgress.erase(it->first) != 0;
        it = a.gmailReceivers.erase(it);
    }
    if (progressRemoved) update_folder_status(a);
    if (accounts.empty()) return;
    if (!a.inboxUpdates) {
        a.inboxUpdates = std::make_shared<App::InboxUpdates>();
        a.inboxUpdates->window = a.window;
    }
    for (const auto& account : accounts) {
        if (a.gmailReceivers.contains(account)) continue;
        a.gmailReceivers.emplace(account,std::jthread([updates=a.inboxUpdates,account](std::stop_token stop) {
            const auto publish = [&](int count,bool changed,std::string_view error,bool progressChanged,
                                     std::optional<App::InboxProgress> progress,std::string success = {}) {
                if (stop.stop_requested()) return;
                const std::lock_guard guard(updates->mutex);
                if (!updates->window || stop.stop_requested()) return;
                const bool post = updates->pending.empty();
                auto& result = updates->pending[account];
                result.count += count;
                result.changed |= changed;
                if (progressChanged) {
                    result.progressChanged = true;
                    result.progress = progress;
                }
                if (!progress || !error.empty()) result.error = error;
                if (!success.empty()) result.lastSuccess = std::move(success);
                if (post && !PostMessageW(updates->window,gmailInboxChanged,0,0)) updates->pending.clear();
            };
            ULONGLONG lastProgress = 0;
            const auto complete = [&](int count,bool changed,std::string_view error) {
                const auto hadProgress = std::exchange(lastProgress,0) != 0;
                publish(count,changed,error,hadProgress,std::nullopt,error.empty() ? now_date() : std::string{});
            };
            const auto progress = [&](std::string_view,size_t done,std::optional<size_t> total) {
                if (!total || !*total) return;
                const auto now = GetTickCount64();
                if (lastProgress && done != *total && now - lastProgress < 180) return;
                lastProgress = now;
                publish(0,false,{},true,App::InboxProgress{done,*total});
            };
            try { watch_gmail_inbox(google_store_path(account),account,stop,complete,progress); }
            catch (const std::exception& error) { complete(0,false,error.what()); }
        }));
    }
}

void notify_new_mail(App& a,const fs::path& database,const std::string& account,int count) {
    if (count <= 0) return;
    ui::CompletionNotice notice;
    notice.title = L"새 메일 도착";
    notice.detail = wide(account);
    notice.group = notice.detail;
    notice.metrics[0] = {L"새 메일",{},ui::CompletionNotice::Metric::Count{static_cast<std::uint64_t>(count),L"통"}};
    notice.actionLabel = L"받은 편지함 열기";
    notice.autoDismiss = false;
    notice.action = [&a,database,account] {
        restore_mail_window(a.window);
        try {
            const auto folder = account + "/INBOX";
            auto target = a.folderItems.find({database,folder});
            if (target == a.folderItems.end())
                target = std::ranges::find_if(a.folderItems,[&](const auto& candidate) {
                    return candidate.first.second == folder;
                });
            if (target == a.folderItems.end()) {
                if (web_folder_hidden(a.hiddenWebFolders,folder)) {
                    if (same_store_path(a.database,database)) open_mailbox_folder(a,database,folder);
                    else request_mailbox_open(a,{database,folder});
                    return;
                }
                show_job_status(a,L"새 메일이 도착한 받은 편지함을 찾지 못했습니다.");
                return;
            }
            const auto path = target->first.first;
            a.startupSelection.reset();
            if (same_store_path(a.database,path)) open_mailbox_folder(a,path,folder);
            else request_mailbox_open(a,{path,folder});
        } catch (const std::exception& error) {
            show_job_status(a,L"받은 편지함을 열지 못했습니다. · " + wide(error.what()));
        }
    };
    a.receiveToasts.push(a.window,a.theme,std::move(notice));
    if (a.newMailSoundEnabled)
        PlaySoundW(L"MailBeep",nullptr,SND_ALIAS | SND_ASYNC | SND_NODEFAULT | SND_NOSTOP | SND_SYSTEM);
}

// Notify once per outage. Temporary network errors use the inline status only.
void notify_sign_in_required(App& a,const std::string& account,ConnectionIssue issue,bool google) {
    if (!a.autoReceiveEnabled || a.namedMailbox || a.reader || a.exitRequested ||
        (issue != ConnectionIssue::auth && issue != ConnectionIssue::credentials) ||
        a.checkedAccount == account || !a.notifiedAccounts.insert(account).second) return;
    ui::CompletionNotice notice;
    notice.title = L"메일 자동 수신 중단";
    notice.detail = wide(account);
    notice.group = L"auth/" + notice.detail;
    notice.message = connection_advice(issue,google,!google && account.ends_with("@naver.com"));
    notice.actionLabel = L"연결 상태 확인";
    notice.action = [&a,account] {
        restore_mail_window(a.window);
        try {
            if (a.issue_for(account) != ConnectionIssue::none) open_account_status(a,{account});
            else update_folder_status(a);
        } catch (const std::exception& error) { error_box(a.window,error); }
    };
    a.receiveToasts.push(a.window,a.theme,std::move(notice));
}

void finish_gmail_receive(App& a) {
    if (!a.inboxUpdates) return;
    std::map<std::string,App::InboxUpdate> pending;
    {
        const std::lock_guard guard(a.inboxUpdates->mutex);
        pending.swap(a.inboxUpdates->pending);
    }
    bool refreshTree = false, refreshList = false, progressChanged = false, connectionChanged = false;
    for (const auto& [account,result] : pending) {
        if (!a.gmailReceivers.contains(account)) continue;
        if (!result.lastSuccess.empty()) a.lastInboxSync[account] = result.lastSuccess;
        if (result.progressChanged) {
            progressChanged = true;
            if (result.progress) a.gmailReceiveProgress[account] = *result.progress;
            else a.gmailReceiveProgress.erase(account);
        }
        if (!result.error.empty()) {
            const auto issue = connection_issue(result.error);
            connectionChanged |= record_sync(a,account,issue);
            notify_sign_in_required(a,account,issue,true);
            auto& previous = a.inboxErrors[account];
            if (previous != issue) {
                previous = issue;
                if (!a.worker.joinable()) show_job_status(a,wide(account) + L" · " +
                    issue_label(issue) + L" · 설정 > 계정 연결 상태에서 확인하세요.");
            }
        } else if (!result.lastSuccess.empty()) {
            a.inboxErrors.erase(account);
            connectionChanged |= record_sync(a,account,ConnectionIssue::none);
        }
        if (!result.changed && result.count <= 0) continue;
        const auto database = google_store_path(account);
        if (result.changed) {
            refreshTree |= !a.folderItems.contains({database,account + "/INBOX"});
            queue_folder_unread(a,database);
            refreshList |= same_store_path(a.database,database);
        }
        notify_new_mail(a,database,account,result.count);
    }
    if (progressChanged || connectionChanged) update_folder_status(a);
    if (connectionChanged) InvalidateRect(a.folders,nullptr,FALSE);
    if (!a.checkedAccount.empty() && (connectionChanged || progressChanged ||
        std::ranges::any_of(pending,[](const auto& entry) { return !entry.second.lastSuccess.empty(); })))
        show_account_status(a);
    if (refreshTree) refresh_folders(a,true);
    if (refreshList) {
        const auto version = a.store->try_view_revision();
        if (!version) a.viewCheckPending = true;
        else if (a.version != *version) queue_background_rows(a);
    }
}

void receive_automatically(App& a) {
    if (!a.autoReceiveEnabled || a.namedMailbox || a.reader) return;
    if (a.closeAfterPreviewReads) {
        schedule_receive(a,30000);
        return;
    }
    if (!ui::read_setting(appName,L"AutoReceive",1)) {
        a.autoReceiveEnabled = false;
        stop_gmail_receivers(a);
        update_folder_status(a);
        return;
    }
    const auto google = gmail_accounts();
    start_gmail_receivers(a,google);
    const auto accounts = server_accounts();
    if (accounts.empty()) { schedule_receive(a,30000); return; }
    if (a.worker.joinable() || a.activePreviewRead || !a.previewReads.empty() || a.pendingMailboxOpen || a.mailboxDialog ||
        (a.googleDialog && a.checkedAccount.empty()) ||
        !IsWindowEnabled(a.window) || a.resizing != ResizeTarget::none) {
        schedule_receive(a,30000);
        return;
    }
    std::vector<FolderKey> targets;
    for (const auto& account : accounts) targets.emplace_back(receiving_mailbox(a,account,google),account);
    const bool missingFolders = std::ranges::any_of(targets,[&](const auto& target) {
        return !a.folderItems.contains({target.first,target.second + "/INBOX"});
    });
    launch(a,L"받은 편지함에서 새 메일을 확인하는 중…",[&a,targets=std::move(targets),missingFolders](std::stop_token stop) {
        const std::unique_ptr<void,decltype(&CloseHandle)> lock(CreateMutexW(nullptr,FALSE,L"Local\\FW3MailClientAutoReceive"),
            CloseHandle);
        if (!lock) {
            JobResult result{L"자동 새 메일 확인을 시작하지 못했습니다."};
            result.receiveFailed = true;
            return result;
        }
        const auto acquired = WaitForSingleObject(lock.get(),0);
        if (acquired != WAIT_OBJECT_0 && acquired != WAIT_ABANDONED)
            return JobResult{L"다른 FW3 MailClient 창에서 새 메일을 확인하고 있습니다."};
        struct Unlock { HANDLE lock; ~Unlock() { ReleaseMutex(lock); } } unlock{lock.get()};
        Id received = 0;
        std::wstring failure;
        bool refreshed = false;
        std::vector<std::pair<std::string,ConnectionIssue>> failures;
        std::vector<fs::path> receivedMailboxes;
        std::vector<std::tuple<fs::path,std::string,int>> newMail;
        for (const auto& [database,account] : targets) {
            if (stop.stop_requested()) break;
            try {
                Store store(database,false,250);
                post_job_progress(a,wide(account) + L" · 수신 서버에 연결하는 중…");
                int fresh = 0;
                const auto count = mail_receive(store,account,stop,report_mail_sync(a,account),&fresh);
                received += count;
                if (fresh) newMail.emplace_back(database,account,fresh);
                if (count) receivedMailboxes.push_back(database);
                refreshed = true;
                if (!stop.stop_requested()) failures.emplace_back(account,ConnectionIssue::none);
            } catch (const std::exception& error) {
                if (!stop.stop_requested()) failures.emplace_back(account,connection_issue(error.what()));
                receivedMailboxes.push_back(database);
                if (failure.empty()) failure = wide(account) + L" · " + issue_label(connection_issue(error.what())) +
                    L" · 설정 > 계정 연결 상태에서 확인하세요.";
            }
        }
        JobResult result{stop.stop_requested() ? L"자동 새 메일 확인을 취소했습니다." :
            failure.empty() ? L"자동 새 메일 확인 완료 · " + std::to_wstring(received) + L"통 확인" :
                              L"자동 새 메일 확인 실패 · " + failure};
        result.receiveFailed = !failure.empty();
        result.reloadConnected = missingFolders && refreshed;
        result.receivedMailboxes = std::move(receivedMailboxes);
        result.newMail = std::move(newMail);
        result.syncResults = std::move(failures);
        return result;
    });
    a.autoReceiveRunning = true;
}

void sync(App& a, bool remote, int limit = 100) {
    if (a.worker.joinable()) return;
    if (a.store->is_read_only()) { refresh_folders(a); refresh_rows(a); return; }
    const auto slash = a.folder.find('/');
    const auto selectedAccount = account_folder_root(a.folder);
    std::string account, folder;
    if (!selectedAccount.empty()) {
        const auto accounts = mail_accounts();
        if (std::ranges::find(accounts,selectedAccount) != accounts.end()) {
            account = selectedAccount;
            if (slash != a.folder.npos) folder = a.folder.substr(slash + 1);
        }
    }
    if (account.empty() && remote) {
        if (account.empty()) account = choose_account(a, a.button(refresh));
        if (account.empty()) {
            if (mail_accounts().empty()) account_setup_menu(a,a.button(refresh));
            return;
        }
    } else if (account.empty()) {
        const auto accounts = mail_accounts();
        if (accounts.size() == 1) account = accounts.front();
    }
    if (account.empty()) { refresh_folders(a); refresh_rows(a); return; }
    const auto google = gmail_accounts();
    const auto database = selectedAccount == account && std::ranges::find(google,account) == google.end()
        ? a.database : receiving_mailbox(a,account,google);
    const auto caption = wide(account) + L" · 수신 서버에 연결하는 중…";
    launch(a, caption.c_str(), [&a,account,folder,limit,database,origin=a.folder](std::stop_token stop) {
        Store store(database);
        JobResult result{{},{},0,{},database};
        int fresh{};
        try {
            const auto count = mail_sync(store,account,folder,limit,stop,report_mail_sync(a,account),&fresh);
            result.status = std::to_wstring(count) + L"개 메일 동기화";
            result.folder = account + '/' + (folder.empty() ? "INBOX" : folder);
            result.syncOriginFolder = origin;
            if (!stop.stop_requested()) result.syncResults.emplace_back(account,ConnectionIssue::none);
        } catch (const std::exception& error) {
            if (!stop.stop_requested()) result.syncResults.emplace_back(account,connection_issue(error.what()));
            result.status = stop.stop_requested() ? L"메일 동기화를 취소했습니다." :
                wide(account) + L" · 동기화 실패 · " + wide(error.what());
        }
        if (fresh) result.newMail.emplace_back(database,account,fresh);
        return result;
    });
}
std::optional<ui::SaveSelection> choose_mail_output(HWND owner,std::wstring name,bool eml,bool image = false) {
    name = safe_filename(std::move(name),eml ? L"message.eml" : L"attachment");
    const auto extension = fs::path(name).extension().wstring();
    const auto pattern = eml ? std::wstring(L"*.eml") : image && !extension.empty() ? L"*" + extension : L"*.*";
    const ui::SaveFormat format{1, eml ? L"EML 메일" : image ? L"이미지" : L"첨부 파일",pattern.c_str(),
        eml ? L"eml" : image && !extension.empty() ? extension.c_str() + 1 : L""};
    const ui::SaveDialogConfig config{std::span(&format, 1), appName,
        eml ? L"메일 저장" : image ? L"그림으로 저장" : L"첨부 파일 저장"};
    ui::SaveSelection result;
    const auto selected = ui::choose_save_file(owner,config,{},name.c_str(),result);
    if (selected == S_FALSE) return std::nullopt;
    if (FAILED(selected)) throw std::runtime_error("Could not open the save dialog");
    return result;
}

struct MailFileSource {
    fs::path database;
    Id id;
    std::optional<size_t> part;
    std::string expectedName;
    std::optional<Id> expectedRevision;
    std::optional<ArchiveIdentity> expectedArchive;
};

void start_mail_file(HWND owner,HWND status,MailFileSource source,std::wstring name,bool open,bool image = false,
                     bool all = false,bool directOpen = false);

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

std::optional<LONG> reading_text_at(HWND control,POINT point) {
    const auto position = SendMessageW(control,EM_CHARFROMPOS,0,reinterpret_cast<LPARAM>(&point));
    if (position < 0) return {};
    const auto ole = body_ole(control);
    Microsoft::WRL::ComPtr<ITextDocument> document;
    if (!ole || FAILED(ole.As(&document))) return {};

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
            PtInRect(&box,point)) return index;
    }
    return {};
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

void reading_copy_menu(App& a,HWND body,LPARAM coordinates) {
    CHARRANGE selection{};
    SendMessageW(body,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
    POINT at{GET_X_LPARAM(coordinates),GET_Y_LPARAM(coordinates)};
    int image = -1;
    std::wstring email;
    if (coordinates == -1) {
        SendMessageW(body,EM_POSFROMCHAR,reinterpret_cast<WPARAM>(&at),selection.cpMin);
        ClientToScreen(body,&at);
    } else if (selection.cpMin == selection.cpMax) {
        auto local = at;
        ScreenToClient(body,&local);
        if (body == a.body) image = body_image_at(a,local);
        else if (const auto pos = reading_text_at(body,local))
            email = ui::mail_contact_email(ui::mail_link_target(body,{*pos,*pos + 1}));
    }
    const auto generation = a.previewSequence;
    Menu menu;
    menu.add(copyBodyImage,email.empty() ? L"복사" : L"이메일 주소 복사",
             !email.empty() || image >= 0 || selection.cpMax > selection.cpMin ? 0 : MF_GRAYED);
    const auto selected = ui::track_popup_menu(a.paper,menu.handle,TPM_RIGHTBUTTON,at.x,at.y,a.window,
        {{copyBodyImage,ToolIcon::clipboard}},body);
    if (generation != a.previewSequence || selected != copyBodyImage) return;
    if (!email.empty()) {
        SetWindowTextW(a.status,ui::copy_text(a.window,email) ? L"이메일 주소를 복사했습니다." : L"이메일 주소를 복사하지 못했습니다.");
    } else if (image < 0) SendMessageW(body,WM_COPY,0,0);
    else if (static_cast<size_t>(image) < a.renderedImages.size() &&
             a.renderedImages[image] < a.previewImages.items.size())
        copy_body_image(a,a.previewImages.items[a.renderedImages[image]]);
}

void open_document(App& a,int action);

// Keep RichEdit out of HTML navigation. Its first text layout and scrollbar
// initialization are only needed for an actual plain-text document.
LRESULT CALLBACK preview_cover_proc(HWND cover,UINT message,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data) {
    if (message == WM_NCDESTROY) RemoveWindowSubclass(cover,preview_cover_proc,id);
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_PAINT) {
        const auto& a = *reinterpret_cast<App*>(data);
        const auto& surface = a.previewImages.html.surface;
        if (a.previewPreparing && surface && surface->paint(cover)) return 0;
        PAINTSTRUCT ps{};
        const auto dc = BeginPaint(cover,&ps);
        ui::fill(dc,ps.rcPaint,a.previewId ? ui::documentPaper : a.core.colors().canvas);
        EndPaint(cover,&ps);
        return 0;
    }
    return DefSubclassProc(cover,message,wp,lp);
}

LRESULT CALLBACK reading_text_proc(HWND body,UINT message,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data) {
    auto& a = *reinterpret_cast<App*>(data);
    if (message == WM_NCDESTROY) RemoveWindowSubclass(body,reading_text_proc,id);
    const bool mainBody = body == a.body;
    try {
        if (message == WM_CONTEXTMENU || message == WM_RBUTTONUP) {
            if (message == WM_RBUTTONUP) {
                POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
                ClientToScreen(body,&point);
                lp = MAKELPARAM(point.x,point.y);
            }
            reading_copy_menu(a,body,lp);
            return 0;
        }
        if (message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK) return 0;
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
        if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) {
            a.ignoredReadButtons &= ~static_cast<unsigned>(MK_LBUTTON);
            const POINT location{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            if (mainBody && body_image_at(a,location) >= 0) return 0;
            if (!reading_text_at(body,location)) {
                a.ignoredReadButtons |= MK_LBUTTON;
                return 0;
            }
        }
        if (message == WM_LBUTTONUP) {
            if (a.ignoredReadButtons & MK_LBUTTON) {
                a.ignoredReadButtons &= ~static_cast<unsigned>(MK_LBUTTON);
                return 0;
            }
            if (mainBody && !a.previewImages.items.empty()) {
                const POINT location{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
                if (const auto image = body_image_at(a,location); image >= 0) {
                    a.selectedImage = image;
                    InvalidateRect(body,nullptr,FALSE);
                    return 0;
                }
                if (a.selectedImage >= 0) {
                    a.selectedImage = -1;
                    InvalidateRect(body,nullptr,FALSE);
                }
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
struct MailFileJob {
    HWND status{};
    std::optional<ui::SaveSelection> output;
    fs::path temporaryFolder, temporaryFile, temporaryMarker;
    std::wstring error;
    std::optional<size_t> savedAttachments;
    bool directOpen{}, cancelled{};
    std::jthread worker;

    ~MailFileJob() {
        if (worker.joinable()) { worker.request_stop(); worker.join(); }
        if (!temporaryFile.empty()) DeleteFileW(temporaryFile.c_str());
        if (!temporaryMarker.empty()) DeleteFileW(temporaryMarker.c_str());
        if (!temporaryFolder.empty()) RemoveDirectoryW(temporaryFolder.c_str());
    }
};

bool document_attachment(const fs::path& file) {
    auto extension = file.extension().native();
    if (extension.empty()) return false;
    CharLowerBuffW(extension.data(),static_cast<DWORD>(extension.size()));
    constexpr std::wstring_view documents[]{
        L".png",L".jpg",L".jpeg",L".gif",L".bmp",L".tif",L".tiff",L".webp",L".heic",
        L".pdf",L".txt",L".csv",L".docx",L".xlsx",L".pptx",L".odt",L".ods",L".odp"
    };
    return std::ranges::find(documents,extension) != std::end(documents);
}

LRESULT CALLBACK mail_file_proc(HWND owner,UINT message,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data) {
    auto* active = reinterpret_cast<MailFileJob*>(data);
    if (message == WM_COMMAND && LOWORD(wp) == IDCANCEL && GetPropW(owner,fileHistoryWindowProperty)) {
        active->worker.request_stop();
        SetWindowTextW(active->status,L"파일 작업을 취소하는 중…");
        return 0;
    }
    if (message != mailFileDone && message != WM_NCDESTROY) return DefSubclassProc(owner,message,wp,lp);
    if (message == mailFileDone && wp != data) return 0;
    RemoveWindowSubclass(owner,mail_file_proc,id);
    const std::unique_ptr<MailFileJob> job(active);
    if (message == WM_NCDESTROY) return DefSubclassProc(owner,message,wp,lp);
    job->worker.join();
    if (job->cancelled) {
        auto caption = std::wstring(L"파일 작업을 취소했습니다.");
        if (job->savedAttachments && *job->savedAttachments)
            caption += L" · 이미 저장한 파일 " + std::to_wstring(*job->savedAttachments) + L"개";
        SetWindowTextW(job->status,caption.c_str());
    } else if (!job->error.empty()) {
        SetWindowTextW(job->status,L"파일을 처리하지 못했습니다.");
        MessageBoxW(owner,job->error.c_str(),appName,MB_OK|MB_ICONERROR);
    } else if (job->savedAttachments) {
        const auto caption = L"첨부 파일 " + std::to_wstring(*job->savedAttachments) + L"개를 저장했습니다.";
        SetWindowTextW(job->status,caption.c_str());
    } else if (job->output) {
        (void)ui::remember_save_file({{},appName},*job->output);
        SetWindowTextW(job->status,L"저장했습니다.");
    } else {
        Microsoft::WRL::ComPtr<IAttachmentExecute> service;
        auto result = CoCreateInstance(CLSID_AttachmentServices,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&service));
        if (SUCCEEDED(result)) result = service->SetLocalPath(job->temporaryFile.c_str());
        if (SUCCEEDED(result)) {
            if (job->directOpen && document_attachment(job->temporaryFile)) {
                result = service->Save();
                if (SUCCEEDED(result)) {
                    SHELLEXECUTEINFOW launch{sizeof(launch)};
                    launch.fMask = SEE_MASK_FLAG_NO_UI;
                    launch.hwnd = owner;
                    launch.lpVerb = L"open";
                    launch.lpFile = job->temporaryFile.c_str();
                    launch.nShow = SW_SHOWNORMAL;
                    if (!ShellExecuteExW(&launch))
                        result = HRESULT_FROM_WIN32(GetLastError());
                }
            } else result = service->Execute(owner,nullptr,nullptr);
        }
        if (SUCCEEDED(result)) {
            job->temporaryFile.clear();
            job->temporaryFolder.clear();
            job->temporaryMarker.clear();
            SetWindowTextW(job->status,L"첨부 파일을 열었습니다.");
        } else if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
            SetWindowTextW(job->status,L"첨부 파일 열기를 취소했습니다.");
        } else {
            SetWindowTextW(job->status,L"첨부 파일을 열지 못했습니다.");
            MessageBoxW(owner,L"연결된 앱으로 첨부 파일을 열 수 없습니다.",appName,MB_OK|MB_ICONERROR);
        }
    }
    return 0;
}

bool cancel_mail_file(HWND owner) {
    DWORD_PTR active{};
    if (!GetWindowSubclass(owner,mail_file_proc,1,&active)) return false;
    auto& job = *reinterpret_cast<MailFileJob*>(active);
    job.worker.request_stop();
    SetWindowTextW(job.status,L"파일 작업을 취소하는 중…");
    return true;
}

bool prepare_mail_attachment(MailFileJob& job,const MailFileSource& source,const std::wstring& name,
                             std::string bytes,std::stop_token stop) {
    if (stop.stop_requested()) return false;
    if (source.part) {
        auto attachment = parse_attachment(bytes,*source.part);
        if (!source.expectedName.empty() && attachment.name != source.expectedName)
            throw std::runtime_error("첨부 파일이 변경되었습니다. 메일 또는 파일 이력을 새로 고치세요.");
        bytes = std::move(attachment.data);
    }
    if (stop.stop_requested()) return false;
    if (job.output) {
        write_file(job.output->path,bytes,job.output->replace,stop);
        return true;
    }
    const auto root = fs::temp_directory_path() / L"FW3 MailClient Attachments";
    fs::create_directories(root);
    static std::once_flag cleaned;
    std::call_once(cleaned,[&] {
        FILETIME now{};
        GetSystemTimeAsFileTime(&now);
        try { temporary_attachments::clean(root,now,stop); }
        catch (const std::exception&) {}
    });
    if (stop.stop_requested()) return false;
    const auto folder = root / wide(random_hex(16));
    if (!fs::create_directory(folder)) throw std::runtime_error("첨부 파일 임시 폴더를 만들 수 없습니다.");
    job.temporaryFolder = folder;
    job.temporaryFile = folder / safe_filename(name,L"attachment");
    write_file(job.temporaryFile,bytes,false,stop);
    job.temporaryMarker = folder / temporary_attachments::markerName;
    temporary_attachments::mark(job.temporaryFile);
    return !stop.stop_requested();
}

void start_mail_file(HWND owner,HWND status,MailFileSource source,std::wstring name,bool open,bool image,
                     bool all,bool directOpen) {
    DWORD_PTR active{};
    if (GetWindowSubclass(owner,mail_file_proc,1,&active)) {
        SetWindowTextW(status,L"다른 파일 작업을 처리하는 중입니다.");
        return;
    }
    auto job = std::make_unique<MailFileJob>();
    job->status = status;
    job->directOpen = directOpen;
    fs::path directory;
    if (all) {
        const auto picked = ui::choose_folder(owner,L"첨부 파일을 저장할 폴더 선택",{},directory);
        if (picked == S_FALSE) return;
        if (FAILED(picked)) throw std::runtime_error("첨부 파일을 저장할 폴더를 선택할 수 없습니다.");
    } else if (!open) {
        job->output = choose_mail_output(owner,name,!source.part,image);
        if (!job->output) return;
    }
    if (GetWindowSubclass(owner,mail_file_proc,1,&active)) return;
    if (!SetWindowSubclass(owner,mail_file_proc,1,reinterpret_cast<DWORD_PTR>(job.get())))
        throw std::runtime_error("파일 작업을 시작할 수 없습니다.");
    try {
        job->worker = std::jthread([owner,state=job.get(),source=std::move(source),name=std::move(name),
                                   directory=std::move(directory)](std::stop_token stop) {
            try {
                const auto checkArchive = [&] {
                    if (source.expectedArchive && archive_identity(source.database) != source.expectedArchive)
                        throw std::runtime_error("사서함 파일이 변경되었습니다. 파일 이력을 새로 고치세요.");
                };
                checkArchive();
                auto bytes = Store::read_raw(source.database,source.id,source.expectedRevision);
                checkArchive();
                if (stop.stop_requested()) state->cancelled = true;
                else if (directory.empty()) state->cancelled = !prepare_mail_attachment(*state,source,name,std::move(bytes),stop);
                else {
                    state->savedAttachments = save_attachments(bytes,directory,stop);
                    state->cancelled = stop.stop_requested();
                }
            } catch (const std::exception& error) {
                state->cancelled = stop.stop_requested();
                if (!state->cancelled) state->error = wide(error.what());
            }
            PostMessageW(owner,mailFileDone,reinterpret_cast<WPARAM>(state),0);
        });
    } catch (...) {
        RemoveWindowSubclass(owner,mail_file_proc,1);
        throw;
    }
    (void)job.release();
    SetWindowTextW(status,open ? L"첨부 파일을 여는 중… · Esc로 취소" : L"파일을 저장하는 중… · Esc로 취소");
}

void export_eml(App& a) {
    const auto* item = a.selected();
    if (item) start_mail_file(a.window,a.status,{a.database,item->id},
        wide(item->subject.empty() ? "message.eml" : item->subject + ".eml"),false);
}

HWND find_file_history_window(HANDLE historyProcess) {
    struct Lookup { DWORD process; HWND window{}; } match{GetProcessId(historyProcess)};
    if (!match.process) return nullptr;
    EnumWindows([](HWND window,LPARAM input) -> BOOL {
        auto& lookup = *reinterpret_cast<Lookup*>(input);
        DWORD process{};
        GetWindowThreadProcessId(window,&process);
        if (process != lookup.process || GetPropW(window,fileHistoryWindowProperty) != window) return TRUE;
        lookup.window = window;
        return FALSE;
    },reinterpret_cast<LPARAM>(&match));
    return match.window;
}

void refresh_file_history_sources(const App& a) {
    if (a.historyProcess)
        if (const auto history = find_file_history_window(a.historyProcess))
            PostMessageW(history,fileHistorySourcesChanged,0,0);
}

void file_history_window(App& a) {
    if (a.historyProcess) {
        if (WaitForSingleObject(a.historyProcess,0) == WAIT_TIMEOUT) {
            if (const auto history = find_file_history_window(a.historyProcess)) {
                AllowSetForegroundWindow(GetProcessId(a.historyProcess));
                PostMessageW(history,showFileHistory,0,0);
            }
            return;
        }
        CloseHandle(a.historyProcess);
        a.historyProcess = nullptr;
    }
    const auto args = a.namedMailbox
        ? std::vector<std::wstring>{L"--file-history",a.primaryDatabase.native()}
        : std::vector<std::wstring>{L"--connected-file-history"};
    if (!fw3::app::launch(fw3::app::executable(),args,nullptr,&a.historyProcess))
        throw std::runtime_error("파일 이력 창을 열 수 없습니다.");
    AllowSetForegroundWindow(GetProcessId(a.historyProcess));
}

void file_history_action(HWND owner,HWND status,const fs::path& path,const HistoryFile& file,HistoryAction action,
                         std::optional<ArchiveIdentity> expectedArchive) {
    if (action == HistoryAction::openMail) {
        std::vector<std::wstring> args{L"--store",path.native(),store_is_read_only(path) ? L"--read" : L"--read-and-mark",
                                       std::to_wstring(file.id)};
        std::unique_ptr<void,decltype(&CloseHandle)> pinned(nullptr,CloseHandle);
        if (expectedArchive) {
            // Keep the selected archive at this path while the reader opens and marks the message.
            SECURITY_ATTRIBUTES inherit{sizeof(inherit),nullptr,TRUE};
            const auto handle = CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ | FILE_SHARE_WRITE,
                                            &inherit,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
            if (handle != INVALID_HANDLE_VALUE) pinned.reset(handle);
            if (!pinned || archive_identity(pinned.get()) != expectedArchive)
                throw std::runtime_error("사서함 파일을 열 수 없거나 파일이 변경되었습니다. 파일 이력을 새로 고치세요.");
            args.emplace_back(L"--archive-handle");
            args.push_back(std::to_wstring(reinterpret_cast<std::uintptr_t>(pinned.get())));
        }
        if (!fw3::app::launch(fw3::app::executable(),args,pinned.get())) throw std::runtime_error("메일 읽기 창을 열 수 없습니다.");
        return;
    }
    start_mail_file(owner,status,{path,file.id,file.part,file.name,{},expectedArchive},wide(file.name),
                    action != HistoryAction::saveFile,false,false,action == HistoryAction::openFileDirectly);
}

void use_attachment(App& a,bool open) {
    const auto selected = SendMessageW(a.attachmentFiles,LB_GETCURSEL,0,0);
    if (!a.previewId || selected < 0 || static_cast<size_t>(selected) >= a.previewImages.attachments.size()) return;
    const auto& attachment = a.previewImages.attachments[selected];
    start_mail_file(a.window,a.status,{a.database,a.previewId,attachment.index,utf8(attachment.name),a.previewAttachmentRevision},
                    attachment.name,open);
}

void save_all_attachments(App& a) {
    if (!a.previewId || a.previewImages.attachments.empty()) return;
    start_mail_file(a.window,a.status,{a.database,a.previewId,{},{},a.previewAttachmentRevision},{},false,false,true);
}

void attachment_save_menu(App& a) {
    if (a.previewImages.attachments.size() <= 1) {
        use_attachment(a,false);
        return;
    }
    Menu menu;
    menu.add(saveAttachment,L"선택한 첨부 파일 저장…");
    menu.add(saveAllAttachments,L"모든 첨부 파일 저장…");
    const auto generation = a.previewSequence;
    const auto selected = menu.show(a.window,a.saveSelectedAttachment,a.paper);
    if (generation != a.previewSequence) return;
    if (selected == saveAttachment) use_attachment(a,false);
    if (selected == saveAllAttachments) SendMessageW(a.window,WM_COMMAND,saveAllAttachments,0);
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
    if (a.previewImages.attachments.size() > 1) menu.add(saveAllAttachments,L"모든 첨부 파일 저장…");
    const auto generation = a.previewSequence;
    const auto action = ui::track_popup_menu(a.paper,menu.handle,TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON,
        where.x,where.y,a.window,{{openAttachment,ToolIcon::folder},{saveAttachment,ToolIcon::save}},a.attachmentFiles);
    if (generation != a.previewSequence) return;
    switch (action) {
    case openAttachment: use_attachment(a,true); break;
    case saveAttachment: use_attachment(a,false); break;
    case saveAllAttachments: SendMessageW(a.window,WM_COMMAND,saveAllAttachments,0); break;
    }
}

void open_document(App& a,int action) {
    if (action != composeMail && a.messageList.selection_count() > 1) return;
    const auto* row = a.selected();
    if (!row && action != composeMail) return;
    const bool protectedMailbox = store_is_read_only(a.database);
    const bool isDraft = row && row->account.empty() && row->folder == drafts && !protectedMailbox;
    if (action == openReadWindow || (action == openMessage && !isDraft && !a.reader)) {
        const std::wstring args[]{L"--store",a.database.native(),protectedMailbox ? L"--read" : L"--read-and-mark",std::to_wstring(row->id),wide(row->folder)};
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
    const auto& database = protectedMailbox || (action == composeMail && is_google_store(a,a.database))
        ? (a.namedMailbox ? default_store_path() : a.primaryDatabase) : a.database;
    if (!database.empty()) args.insert(args.end(), {L"--store",database.native()});
    if (protectedMailbox && action != composeMail) args.insert(args.end(),{L"--source-store",a.database.native()});
    const auto editor = fw3::app::executable();
    if (fw3::app::launch(editor,args)) return;
    throw std::runtime_error("메일 작성 창을 시작할 수 없습니다.");
}

void review_pending_send(App& a,Id id,const fs::path& database,const SendAttempt& attempt) {
    constexpr int confirmed = 101, unconfirmed = 102, automatic = 103;
    const TASKDIALOG_BUTTON choices[]{
        {automatic,L"서버의 보낸 편지함에서 찾기"},
        {confirmed,L"서버에서 발송 확인 · 보낸 편지함 복구"},
        {unconfirmed,L"미발송 확인 · 초안 잠금 해제"}
    };
    auto details = std::wstring(L"서버의 보낸 편지함에서 발송을 확인할 수 있습니다.");
    if (!attempt.messageId.empty()) {
        details += L"\n\n발신 계정  " + wide(attempt.sender) + L"\n발송 시각  " + display_date(attempt.date) +
            L"\n메시지 ID  " + wide(attempt.messageId);
    }
    TASKDIALOGCONFIG dialog{sizeof(dialog)};
    dialog.hwndParent = a.window;
    dialog.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT;
    dialog.dwCommonButtons = TDCBF_CLOSE_BUTTON;
    dialog.pszWindowTitle = appName;
    dialog.pszMainInstruction = L"메일 발송 결과 확인";
    dialog.pszContent = details.c_str();
    dialog.nDefaultButton = IDCLOSE;
    dialog.cButtons = attempt.messageId.empty() ? 1 : static_cast<UINT>(std::size(choices));
    dialog.pButtons = attempt.messageId.empty() ? choices + 2 : choices;
    int choice{};
    if (FAILED(TaskDialogIndirect(&dialog,&choice,nullptr,nullptr)))
        throw std::runtime_error("발송 결과 확인 창을 열 수 없습니다.");
    if (choice == automatic) {
        launch(a,L"서버의 보낸 편지함을 확인하는 중…",[id,database](std::stop_token stop) {
            Store store(database,true,250);
            switch (verify_send(store,id,stop)) {
            case SendVerification::recovered:
                return JobResult{L"서버에서 발송을 확인해 보낸 편지함에 복구했습니다.",std::string(sent),id};
            case SendVerification::notFound:
                return JobResult{L"서버의 보낸 편지함에서 아직 찾지 못했습니다. 초안은 확인 대기 상태입니다."};
            case SendVerification::unavailable:
                return JobResult{L"이 계정의 보낸 편지함을 자동 확인할 수 없습니다. 웹메일에서 발송 여부를 확인하세요."};
            }
            return JobResult{};
        });
        a.jobDatabase = database;
        return;
    }
    if (choice != confirmed && choice != unconfirmed) return;
    const bool sentToServer = choice == confirmed;
    launch(a,L"초안의 발송 기록을 정리하는 중…",
        [id,database,token=attempt.token,sentToServer](std::stop_token) {
            Store store(database);
            resolve_send(store,id,sentToServer,token);
            return sentToServer ? JobResult{L"보낸 편지함에 메일을 복구했습니다.",std::string(sent),id}
                : JobResult{L"초안 잠금을 해제했습니다."};
        });
    a.jobDatabase = database;
}

constexpr wchar_t readerMarkingStatus[] = L"읽음 상태를 반영하는 중…";

void update_message_state_row(App& a,Id id,MessageStateField field,std::optional<bool> value = {}) {
    bool changed = false;
    for (auto& [first,page] : a.pages) {
        for (auto& item : page.rows) {
            if (item.row.id != id) continue;
            const bool unread = field == MessageStateField::unread;
            auto& stored = unread ? item.row.unread : item.row.flagged;
            auto& shown = unread ? item.display.unread : item.display.flagged;
            if (value) stored = *value;
            const auto display = unread ? a.displayed_unread(item.row) : a.displayed_flagged(item.row);
            changed |= shown != display;
            shown = display;
        }
    }
    if (changed) {
        const auto* selected = a.view_row(a.messageList.selected(),false);
        if (selected && selected->row.id == id) a.messageList.selected_status_changed();
        else InvalidateRect(a.list,nullptr,FALSE);
    }
}

void start_local_message_state(App& a) {
    if (a.localMessageStateWorker.joinable() || a.worker.joinable() || a.localMessageStates.empty()) return;
    a.activeLocalMessageState = std::move(a.localMessageStates.front());
    a.localMessageStates.pop_front();
    a.localMessageStateError.clear();
    a.localMessageStateRevision = {};
    a.localMessageStateWorker = std::jthread([&a,request=*a.activeLocalMessageState] {
        try {
            Store store(request.database,true,2000,Store::CacheUse::metadata);
            store.begin();
            a.localMessageStateRevision.first = store.try_view_revision();
            const auto row = store.row(request.id,request.folder);
            if (!row.local_mail_state()) throw std::runtime_error("메일 상태가 서버와 동기화되는 폴더로 변경되었습니다.");
            if (request.field == MessageStateField::unread) {
                if (row.unread != request.value) store.mark(request.id,request.value);
            } else if (row.flagged != request.value) store.flag(request.id,request.value);
            store.commit();
            a.localMessageStateRevision.second = store.try_view_revision();
        } catch (const std::exception& error) { a.localMessageStateError = wide(error.what()); }
        PostMessageW(a.window,localMessageStateDone,0,0);
    });
    update_folder_status(a);
}

void queue_local_message_state(App& a,const Row& row,MessageStateField field,bool value) {
    if (a.closeAfterLocalMessageState || a.closeAfterPreviewReads) return;
    const auto id = row.id;
    if (field == MessageStateField::unread && value && a.keptReadPreview == id) {
        a.keptReadPreview = 0;
        queue_background_rows(a);
    }
    const auto waiting = std::ranges::find_if(a.localMessageStates,[&](const auto& state) {
        return state.database == a.database && state.id == id && state.field == field;
    });
    const App::LocalMessageState state{a.database,id,row.folder,field,value};
    if (waiting != a.localMessageStates.end()) *waiting = state;
    else a.localMessageStates.push_back(state);
    update_message_state_row(a,id,field);
    start_local_message_state(a);
}

void finish_waiting_folder_change(App& a) {
    if (a.afterLocalMessageStates && !a.activeLocalMessageState && a.localMessageStates.empty() &&
        !a.worker.joinable() && !a.closeAfterLocalMessageState)
        std::exchange(a.afterLocalMessageStates,{})();
}

void finish_local_message_state(App& a) {
    if (!a.localMessageStateWorker.joinable() || !a.activeLocalMessageState) return;
    a.localMessageStateWorker.join();
    const auto request = std::exchange(a.activeLocalMessageState,std::nullopt);
    const auto error = std::exchange(a.localMessageStateError,{});
    const bool unread = request->field == MessageStateField::unread;
    if (error.empty() && unread) queue_folder_unread(a,request->database);
    if (same_store_path(a.database,request->database)) {
        if (!error.empty() && unread && a.keptReadPreview == request->id) a.keptReadPreview = 0;
        update_message_state_row(a,request->id,request->field,error.empty() ? std::optional{request->value} : std::nullopt);
        const auto [before,after] = a.localMessageStateRevision;
        const auto current = a.store->try_view_revision();
        if (error.empty() && (!unread || !a.listUnread) && !a.searchWorker.joinable() && current &&
            (*current == a.version || (before == a.version && after == current && *current-a.version == 1)))
            a.version = *current;
        else queue_background_rows(a);
    }
    if (!error.empty() && !a.worker.joinable()) {
        if (!a.closingForConversion && std::exchange(a.closeAfterLocalMessageState,false)) {
            a.exitRequested = false;
            restore_mail_window(a.window);
        }
        show_job_status(a,L"메일 상태를 저장하지 못했습니다. · " + error);
    }
    start_local_message_state(a);
    finish_waiting_folder_change(a);
    if (a.closeAfterLocalMessageState && !a.activeLocalMessageState && a.localMessageStates.empty()) {
        PostMessageW(a.window,WM_CLOSE,0,0);
        return;
    }
    update_folder_status(a);
}

void start_preview_read(App& a) {
    if (a.previewReadWorker.joinable() || a.worker.joinable() || a.previewReads.empty()) return;
    a.activePreviewRead = std::move(a.previewReads.front());
    a.previewReads.pop_front();
    a.previewReadError.clear();
    a.previewReadRevision = {};
    a.previewReadWorker = std::jthread([&a,request=*a.activePreviewRead](std::stop_token stop) {
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        try {
            Store store(request.database,true,250);
            a.previewReadRevision.first = store.try_view_revision();
            if (store.row(request.id,request.folder).unread != request.unread)
                change_mail(store,request.id,"unread",request.unread,stop,request.folder);
            a.previewReadRevision.second = store.try_view_revision();
        } catch (const std::exception& error) { a.previewReadError = wide(error.what()); }
        if (!stop.stop_requested()) PostMessageW(a.window,previewReadDone,0,0);
    });
    update_folder_status(a);
}

bool can_queue_server_read(const App& a,const Row& row) {
    return !a.reader && !row.local_mail_state();
}

void queue_preview_read(App& a,const Row& row,bool unread) {
    if (a.closeAfterPreviewReads || a.closeAfterLocalMessageState) return;
    const auto id = row.id;
    if (unread && a.keptReadPreview == id) {
        a.keptReadPreview = 0;
        queue_background_rows(a);
    }
    const auto pending = std::ranges::find_if(a.previewReads,[&](const App::PreviewRead& request) {
        return request.database == a.database && request.id == id;
    });
    if (pending != a.previewReads.end()) pending->unread = unread;
    else a.previewReads.push_back({a.database,id,row.folder,unread});
    update_message_state_row(a,id,MessageStateField::unread);
    start_preview_read(a);
}

void mark_preview_clicked(App& a) {
    const auto* row = a.selected();
    if (!row || a.reader || a.store->is_read_only() || a.pendingMailboxOpen || a.messageList.selection_count() != 1 ||
        a.previewId != row->id || folder_kind(row->folder) == FolderKind::draft || !a.displayed_unread(*row)) return;
    // Let the user finish reading before removing the selected row from the unread list.
    if (a.listUnread) a.keptReadPreview = row->id;
    if (row->local_mail_state()) queue_local_message_state(a,*row,MessageStateField::unread,false);
    else queue_preview_read(a,*row,false);
}

void finish_preview_read(App& a) {
    if (!a.previewReadWorker.joinable() || !a.activePreviewRead) return;
    a.previewReadWorker.join();
    const auto request = std::exchange(a.activePreviewRead,std::nullopt);
    const auto error = std::exchange(a.previewReadError,{});
    const auto [before,after] = a.previewReadRevision;
    const bool current = same_store_path(a.database,request->database);
    if (error.empty()) {
        queue_folder_unread(a,request->database);
        if (current) {
            update_message_state_row(a,request->id,MessageStateField::unread,request->unread);
            const auto version = a.store->try_view_revision();
            if (!a.listUnread && !a.searchWorker.joinable() && version &&
                (*version == a.version || (before == a.version && after == version && *version - a.version == 1)))
                a.version = *version;
            else queue_background_rows(a);
        }
    } else {
        if (current) {
            if (a.keptReadPreview == request->id) {
                a.keptReadPreview = 0;
                if (a.backgroundRowsPending) queue_background_rows(a);
            }
            update_message_state_row(a,request->id,MessageStateField::unread);
        }
        const bool closingFailed = a.closeAfterPreviewReads && !a.closingForConversion;
        if (closingFailed) {
            a.closeAfterPreviewReads = false;
            a.exitRequested = false;
            restore_mail_window(a.window);
        }
        if (!a.worker.joinable() || closingFailed)
            show_job_status(a,L"서버에 읽음 상태를 반영하지 못했습니다. · " + error);
    }
    start_preview_read(a);
    if (a.closeAfterPreviewReads && !a.activePreviewRead && a.previewReads.empty()) {
        a.closeAfterPreviewReads = false;
        KillTimer(a.window,conversionReadCloseTimer);
        PostMessageW(a.window,WM_CLOSE,0,0);
        return;
    }
    update_folder_status(a);
}

void mark_opened_message(App& a) {
    if (!a.reader || !a.reader->unread || store_is_read_only(a.database) || folder_kind(a.folder) == FolderKind::draft) return;
    launch(a,readerMarkingStatus,
        [database=a.database,id=a.reader->id,folder=a.folder](std::stop_token stop) {
            try {
                const auto attributes = GetFileAttributesW(database.c_str());
                if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY))
                    return JobResult{};
                Store store(database,true,250);
                const auto row = store.row(id,folder);
                if (row.unread) change_mail(store,id,"unread",false,stop,row.folder);
                JobResult result;
                result.readerUnread = false;
                return result;
            } catch (const std::exception& error) {
                return JobResult{L"읽음 상태를 반영하지 못했습니다. · " + wide(error.what())};
            }
        });
}

void send_draft(App& a) {
    const auto* row = a.selected();
    if (!row || row->folder != drafts || !row->account.empty() || a.worker.joinable() || a.store->is_read_only()) return;
    const auto id = row->id;
    const auto database = a.database;
    if (a.store->has_accepted_send(id)) {
        launch(a,L"보낸 편지함을 복구하는 중…",[id,database](std::stop_token) {
            Store store(database);
            if (!store.recover_accepted_send(id) && store.row(id).folder != sent)
                throw std::runtime_error("확인된 발송 기록이 없습니다. 서버의 보낸 편지함을 확인하세요.");
            return JobResult{L"보낸 편지함에 메일을 복구했습니다.",std::string(sent),id};
        });
        return;
    }
    if (const auto attempt = a.store->pending_send(id)) {
        review_pending_send(a,id,database,*attempt);
        return;
    }
    launch(a,L"초안을 확인하는 중…",[id,database](std::stop_token stop) {
        JobResult result;
        auto& review = result.draftReview.emplace();
        review.id = id;
        const auto accounts = mail_accounts();
        review.hasAccounts = !accounts.empty();
        if (stop.stop_requested() || accounts.empty()) return result;
        Store store(database,true,250);
        const auto row = store.row(id,drafts);
        if (!row.account.empty()) throw std::runtime_error("로컬 초안만 보낼 수 있습니다.");
        const auto raw = store.raw(id);
        if (stop.stop_requested()) return JobResult{};
        const auto message = parse_mail_addresses(raw);
        const auto saved = recipients(message.from);
        review.sender = saved.size() == 1 ? saved.front() : mail_default_sender();
        if (review.sender.empty()) return result;
        if (std::ranges::none_of(accounts,[&](const auto& address) {
            return _stricmp(address.c_str(),review.sender.c_str()) == 0;
        }))
            throw std::runtime_error("초안을 편집해 연결된 발신 계정을 선택하세요.");
        if (recipients(message.to).empty() && recipients(message.cc).empty() && recipients(message.bcc).empty())
            throw std::runtime_error("받는 사람을 입력하세요.");
        review.caption = L"이 초안을 보내시겠습니까?\r\n\r\n" + wide(row.subject);
        review.caption += L"\r\n보낸 사람  " + wide(review.sender);
        if (!message.to.empty()) review.caption += L"\r\n" + wide(message.to);
        if (!message.cc.empty()) review.caption += L"\r\n참조  " + wide(message.cc);
        if (!message.bcc.empty()) review.caption += L"\r\n숨은 참조  " + wide(message.bcc);
        review.revision = sha256(raw);
        return result;
    });
    a.preparingDraft = a.previewSequence;
}

void confirm_draft_send(App& a,DraftSendReview review,const fs::path& database) {
    const auto* row = a.selected();
    if (!row || row->id != review.id || row->folder != drafts || !row->account.empty() ||
        a.messageList.selection_count() != 1 || !same_store_path(database,a.database)) return;
    if (review.sender.empty()) {
        if (!review.hasAccounts) account_setup_menu(a,a.button(sendDraft),review.id);
        else choose_default_sender(a, a.button(sendDraft));
        return;
    }
    if (MessageBoxW(a.window,review.caption.c_str(),appName,MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES) return;
    launch(a,L"메일을 보내는 중…",[review=std::move(review),database](std::stop_token stop) {
        Store store(database);
        send_mail(store,review.sender,review.id,stop,review.revision);
        return JobResult{L"메일을 보냈습니다.",std::string(sent),review.id};
    });
    a.jobDatabase = database;
}
void run_batch_action(App& a,std::variant<MailChange,CopyTarget> operation,std::string destination = {}) {
    if (a.worker.joinable() || a.pendingMailboxOpen || a.listFolder != a.folder) return;
    if (a.store->is_read_only() && std::holds_alternative<MailChange>(operation)) return;
    if (a.version == unavailableMailboxRevision) {
        show_job_status(a,L"사서함의 변경 상태를 준비하는 중입니다. 잠시 후 다시 시도하세요.");
        return;
    }
    const auto* action = std::get_if<MailChange>(&operation);
    const auto* transfer = std::get_if<CopyTarget>(&operation);
    const bool movingMailbox = transfer && transfer->move;
    if (movingMailbox && a.store->is_read_only()) return;
    const auto change = action ? std::optional{*action} : std::nullopt;
    if (change == MailChange::restore && (a.listFolder != trash || a.listWholeMailbox)) return;
    if (change == MailChange::restoreInbox && (a.listWholeMailbox || !remote_trash_folder(a.listFolder))) return;
    if ((change == MailChange::trash || change == MailChange::archive) &&
        !a.listWholeMailbox && remote_trash_folder(a.listFolder)) return;
    const auto ranges = a.messageList.selection_ranges();
    if (ranges.empty()) return;
    const auto selected = static_cast<size_t>(a.messageList.selection_count());
    const auto selectionVersion = a.messageList.selection_version();
    const auto revision = a.version;
    const auto* storeAtSelection = a.store.get();
    const auto folderAtSelection = a.listFolder;
    if (change == MailChange::trash) {
        const auto question = L"선택한 메일 " + std::to_wstring(selected) + L"통을 휴지통으로 이동할까요?";
        if (MessageBoxW(a.window,question.c_str(),L"휴지통으로 이동",MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
            return;
        if (a.worker.joinable() || a.store.get() != storeAtSelection || a.version != revision ||
            a.folder != folderAtSelection || a.messageList.selection_version() != selectionVersion) return;
    }
    std::vector<Id> ids;
    if (!a.listIds.empty()) {
        ids.reserve(selected);
        for (const auto range : ranges)
            ids.insert(ids.end(),a.listIds.begin()+range.first,a.listIds.begin()+range.end);
    } else if (selected <= static_cast<size_t>(pageSize)) {
        // Resolve small selections without resorting the folder or loading an uncached page on the UI thread.
        ids.reserve(selected);
        for (const auto range : ranges) {
            for (int index = range.first; index < range.end; ++index) {
                if (const auto* item = a.view_row(index,false)) ids.push_back(item->row.id);
            }
        }
        if (ids.size() != selected) ids.clear();
    }
    const ActionFocus focus{0,ranges.front().first,folderAtSelection,selectionVersion};
    launch(a,movingMailbox ? L"선택한 메일을 다른 사서함으로 이동하는 중…" :
            !change ? L"선택한 메일을 복사하는 중…" :
            (change == MailChange::restore || change == MailChange::restoreInbox) ? L"선택한 메일을 복원하는 중…" :
            (change == MailChange::move || change == MailChange::moveRemote) ? L"선택한 메일을 이동하는 중…" :
            L"선택한 메일을 처리하는 중…",
        [&a,database=a.database,folder=a.listFolder,unread=a.listUnread,ascending=a.listAscending,order=a.listOrder,
         wholeMailbox=a.listWholeMailbox,revision,selected,ranges,ids=std::move(ids),change,movingMailbox,
         destination=std::move(destination),focus,operation=std::move(operation)](std::stop_token stop) mutable {
            if (ids.empty()) {
                const auto matches = Store::search_summaries(database,{folder,{},unread,ascending,order},stop);
                if (stop.stop_requested()) return JobResult{L"선택한 메일 처리를 취소했습니다."};
                if (matches.revision != revision || static_cast<size_t>(ranges.back().end) > matches.ids.size())
                    return JobResult{L"메일 목록이 바뀌었습니다. 다시 선택하세요."};
                ids.reserve(selected);
                for (const auto range : ranges)
                    ids.insert(ids.end(),matches.ids.begin()+range.first,matches.ids.begin()+range.end);
            }
            Store store(database,true);
            auto report = [&a,copying=!change,movingMailbox,last=GetTickCount64()](size_t done,size_t total) mutable {
                const auto now = GetTickCount64();
                if (done != total && done && now - last < 180) return;
                last = now;
                const auto label = movingMailbox ? L"추가 메일함에 저장하는 중 (" :
                    copying ? L"선택한 메일을 복사하는 중 (" : L"선택한 서버 메일 처리 중 (";
                post_job_progress(a,label + std::to_wstring(done) + L"/" + std::to_wstring(total) + L")");
            };
            if (const auto* copy = std::get_if<CopyTarget>(&operation)) {
                const bool same = same_store_path(database,copy->database);
                if (copy->move) {
                    Store target(copy->database,true);
                    const auto moved = move_to_mailbox(store,target,ids,folder,copy->folder,wholeMailbox,revision,stop,report);
                    const auto count = std::to_wstring(moved.changed);
                    const auto total = std::to_wstring(ids.size());
                    JobResult job{moved.changed == ids.size() && moved.error.empty() && !moved.cancelled
                        ? L"메일 " + count + L"통을 추가 메일함으로 이동했습니다."
                        : L"대상에 " + total + L"통 저장 · 원본 휴지통 이동 " + count + L"통" +
                            (moved.error.empty() ? std::wstring{} : L" · " + wide(moved.error))};
                    job.destinationDatabase = copy->database;
                    job.actionFocus = focus;
                    return job;
                }
                if (same) {
                    store.begin();
                    try {
                        if (store.view_revision() != revision)
                            throw std::runtime_error("메일 목록이 바뀌었습니다. 다시 선택하세요.");
                        for (size_t index = 0; index < ids.size(); ++index) {
                            if (stop.stop_requested()) throw std::runtime_error("메일 복사를 취소했습니다.");
                            store.copy_to_local(ids[index],copy->folder);
                            report(index+1,ids.size());
                        }
                        store.commit();
                    } catch (...) {
                        store.rollback();
                        throw;
                    }
                } else {
                    Store target(copy->database,true);
                    target.copy_from_mailbox(store,ids,copy->folder,revision,stop,report);
                }
                JobResult result{L"메일 " + std::to_wstring(ids.size()) + L"통을 선택한 폴더에 복사했습니다."};
                result.destinationDatabase = copy->database;
                result.actionFocus = focus;
                return result;
            }
            auto result = change_mail_batch(store,ids,*change,folder,wholeMailbox,revision,stop,report,destination);
            const auto count = std::to_wstring(result.changed) + L"통 처리";
            if (result.cancelled) return JobResult{L"작업을 취소했습니다. · " + count};
            if (!result.error.empty()) return JobResult{count + L" · " + wide(result.error)};
            JobResult job;
            if (result.changed) job.actionFocus = focus;
            if (change == MailChange::restore)
                job.status = L"선택한 메일 " + std::to_wstring(result.changed) + L"통을 복원했습니다.";
            else if (change == MailChange::restoreInbox)
                job.status = L"메일 " + std::to_wstring(result.changed) + L"통을 받은 편지함으로 복원했습니다.";
            else if (change == MailChange::move || change == MailChange::moveRemote)
                job.status = L"선택한 메일 " + std::to_wstring(result.changed) + L"통을 이동했습니다.";
            else if (result.trashRevision) {
                job.status = L"메일 " + std::to_wstring(result.changed) + L"통을 휴지통으로 이동했습니다.";
                job.undoTrash.emplace(database,std::move(result.localTrash),*result.trashRevision);
            } else job.status = count + L" 완료";
            return job;
        });
}

void undo_trash(App& a) {
    if (!a.undoTrash || a.worker.joinable() || !same_store_path(a.database,a.undoTrash->database)) return;
    auto undo = std::move(*a.undoTrash);
    launch(a,L"휴지통 이동을 되돌리는 중…",[undo=std::move(undo)](std::stop_token stop) {
        Store store(undo.database,true);
        try {
            const auto result = change_mail_batch(store,undo.ids,MailChange::restore,trash,false,undo.revision,stop);
            if (!result.cancelled)
                return JobResult{L"메일 " + std::to_wstring(result.changed) + L"통을 원래 폴더로 복원했습니다."};
            return JobResult{L"휴지통 이동 취소를 중단했습니다."};
        } catch (const std::exception& error) {
            return JobResult{L"휴지통 이동을 되돌리지 못했습니다. · " + wide(error.what())};
        }
    });
}

void change_selected_folder(App& a,const Row& row,MailChange change,std::string destination = {}) {
    if (a.worker.joinable() || a.pendingMailboxOpen || a.afterLocalMessageStates || a.store->is_read_only()) return;
    const wchar_t* working{};
    const wchar_t* finished{};
    switch (change) {
    case MailChange::archive:
        working = L"메일을 보관하는 중…"; finished = L"메일을 보관했습니다."; break;
    case MailChange::trash:
        working = L"메일을 휴지통으로 이동하는 중…"; finished = L"메일을 휴지통으로 이동했습니다."; break;
    case MailChange::restore:
        working = L"메일을 복원하는 중…";
        finished = destination.empty() ? L"메일을 원래 폴더로 복원했습니다." : L"선택한 폴더로 메일을 복원했습니다.";
        break;
    case MailChange::restoreInbox:
        working = L"메일을 복원하는 중…"; finished = L"받은 편지함으로 메일을 복원했습니다."; break;
    case MailChange::move:
        working = L"메일을 이동하는 중…"; finished = L"선택한 폴더로 메일을 이동했습니다."; break;
    default: return;
    }
    const ActionFocus focus{row.id,a.messageList.selected(),a.folder,a.messageList.selection_version()};
    auto work = [database=a.database,id=row.id,origin=row.folder,change,destination=std::move(destination),
                 focus,finished](std::stop_token stop) {
        Store store(database,true);
        auto result = change_mail_batch(store,std::span(&id,1),change,origin,false,{},stop,{},destination,true);
        if (result.cancelled) return JobResult{L"메일 폴더 작업을 취소했습니다."};
        if (!result.error.empty()) return JobResult{wide(result.error)};
        if (!result.changed) return JobResult{L"메일 폴더가 이미 변경되었습니다."};
        JobResult job{finished};
        job.actionFocus = focus;
        if (result.trashRevision) {
            job.undoTrash.emplace(database,std::move(result.localTrash),*result.trashRevision);
        }
        return job;
    };
    auto start = [&a,database=a.database,working,work=std::move(work)]() mutable {
        launch(a,working,std::move(work));
        a.jobDatabase = database;
    };
    if (a.activeLocalMessageState || !a.localMessageStates.empty()) a.afterLocalMessageStates = std::move(start);
    else start();
}

void run_action(App& a, std::string operation, bool value = true) {
    if (a.pendingMailboxOpen || a.closeAfterLocalMessageState || (a.reader ? store_is_read_only(a.database) : a.store->is_read_only())) return;
    if (a.messageList.selection_count() > 1) {
        if (operation == "unread") run_batch_action(a,value ? MailChange::unread : MailChange::read);
        else if (operation == "archive") run_batch_action(a,MailChange::archive);
        else if (operation == "trash") run_batch_action(a,MailChange::trash);
        return;
    }
    const auto* row = a.selected();
    if (!row) return;
    const bool flagging = operation == "flag";
    const bool marking = operation == "unread";
    if (marking && can_queue_server_read(a,*row)) {
        if (a.displayed_unread(*row) != value) queue_preview_read(a,*row,value);
        return;
    }
    if ((flagging && a.displayed_flagged(*row) == value) || (marking && a.displayed_unread(*row) == value)) return;
    const auto id = row->id;
    const ActionFocus focus{id,a.messageList.selected(),a.folder};
    const auto origin = row->folder;
    if (!row->local_mail_state() && remote_trash_folder(origin) && (operation == "archive" || operation == "trash")) return;
    if (row->local_mail_state()) {
        const bool moving = operation == "archive" || operation == "trash";
        if (moving && origin == (operation == "archive" ? archive : trash)) return;
        if (moving && !a.reader) {
            change_selected_folder(a,*row,operation == "archive" ? MailChange::archive : MailChange::trash);
            return;
        }
        if (!a.reader && (flagging || marking)) {
            queue_local_message_state(a,*row,marking ? MessageStateField::unread : MessageStateField::flagged,value);
            return;
        }
        change_mail(*a.store,id,operation,value,{},origin);
        if (marking && a.reader) a.reader->unread = value;
        if (moving || marking) queue_folder_unread(a,a.database);
        if (moving) refresh_folders(a);
        refresh_rows(a,0,focus);
    } else if (!a.worker.joinable()) {
        launch(a, L"메일 변경 사항 적용 중…", [id,value,operation=std::move(operation),database=a.database,origin,focus](std::stop_token stop) {
            Store store(database);
            change_mail(store,id,operation,value,stop,origin);
            JobResult result{L"변경 사항을 적용했습니다."};
            if (operation == "unread") result.readerUnread = value;
            result.actionFocus = focus;
            return result;
        });
    }
}
bool valid_mail_drag(const App& a) {
    return a.mailDrag && a.mailDrag->store == a.store.get() && a.mailDrag->revision == a.version &&
        a.mailDrag->selection == a.messageList.selection_version() && !a.worker.joinable() &&
        !a.pendingMailboxOpen && !a.afterLocalMessageStates && !a.closeAfterPreviewReads && !a.closeAfterLocalMessageState;
}

bool begin_mail_drag(App& a) {
    if (a.reader || a.worker.joinable() || a.pendingMailboxOpen || a.afterLocalMessageStates ||
        a.closeAfterLocalMessageState || a.version == unavailableMailboxRevision || a.listFolder != a.folder) return false;
    const auto count = a.messageList.selection_count();
    const auto* row = a.selected();
    if (count < 1 || (count == 1 && !row)) return false;
    const auto origin = count == 1 ? row->folder : a.listFolder;
    a.mailDrag = MailSelectionDrag{a.store.get(),a.version,a.messageList.selection_version(),origin,
        is_mailbox_folder(origin) && (count == 1 ? row->local_mail_state() : !a.listWholeMailbox),
        !a.listWholeMailbox && row && !row->local_mail_state()};
    SetTimer(a.window,mailDragTimer,120,nullptr);
    return true;
}

void cancel_mail_drag(App& a) {
    if (!a.mailDrag) return;
    const auto tree = a.mailDrag->tree;
    a.mailDrag.reset();
    KillTimer(a.window,mailDragTimer);
    if (tree) TreeView_SelectDropTarget(tree,nullptr);
    SetCursor(LoadCursorW(nullptr,IDC_ARROW));
    update_folder_status(a);
}

bool can_move_to_additional(const App& a) {
    return !a.reader && !a.store->is_read_only() &&
        (same_store_path(a.database,a.primaryDatabase) || is_google_store(a,a.database)) &&
        a.listFolder != trash && !remote_trash_folder(a.listFolder);
}

MailDropMode mail_drop_mode(App& a,const FolderKey& target) {
    if (target.first.empty() || target.second.empty() || store_is_read_only(target.first))
        return MailDropMode::none;
    const auto mailbox = std::ranges::find(a.mailboxFolders,target.first,&MailboxFolders::path);
    if (mailbox == a.mailboxFolders.end() ||
        std::ranges::find(mailbox->names,target.second) == mailbox->names.end()) return MailDropMode::none;
    const auto& source = *a.mailDrag;
    const bool same = same_store_path(a.database,target.first);
    const auto account = account_folder_root(target.second);
    if (!account.empty() && target.second.size() > account.size()+1 && same && source.remote &&
        account == account_folder_root(source.origin) && source.origin != target.second && !a.store->is_read_only()) {
        if (remote_trash_folder(target.second))
            return remote_trash_folder(source.origin) ? MailDropMode::none : MailDropMode::trash;
        return MailDropMode::moveRemote;
    }
    if (!is_mailbox_folder(target.second) || !mailbox->googleAccount.empty()) return MailDropMode::none;
    if (!same) {
        if (target.second == drafts || target.second == trash) return MailDropMode::none;
        return can_move_to_additional(a) && !same_store_path(target.first,a.primaryDatabase) &&
            source.origin != trash && !remote_trash_folder(source.origin) ? MailDropMode::moveMailbox : MailDropMode::copy;
    }
    if (a.store->is_read_only() || source.origin == target.second) return MailDropMode::none;
    if (!source.local)
        return !is_mailbox_folder(source.origin) && own_folder(target.second) ? MailDropMode::copy : MailDropMode::none;
    if (!is_mailbox_folder(source.origin)) return MailDropMode::none;
    if (source.origin == trash) return MailDropMode::restore;
    if (target.second == trash && !a.listWholeMailbox) return MailDropMode::trash;
    return target.second == trash ? MailDropMode::none : MailDropMode::move;
}

void update_mail_drag(App& a,POINT screen,bool tick = false) {
    if (!valid_mail_drag(a)) {
        cancel_mail_drag(a);
        SetCursor(LoadCursorW(nullptr,IDC_NO));
        return;
    }
    auto& drag = *a.mailDrag;
    auto tree = WindowFromPoint(screen);
    if (tree != a.folders && tree != a.additionalFolders) tree = nullptr;
    HTREEITEM item{};
    if (tree) {
        TVHITTESTINFO hit{screen};
        ScreenToClient(tree,&hit.pt);
        if (tick) {
            RECT bounds{};
            GetClientRect(tree,&bounds);
            const auto edge = TreeView_GetItemHeight(tree) / 2;
            if (hit.pt.y < edge || hit.pt.y >= bounds.bottom-edge)
                SendMessageW(tree,WM_VSCROLL,hit.pt.y < edge ? SB_LINEUP : SB_LINEDOWN,0);
        }
        item = ui::hit_test_tree(tree,hit);
        if (!(hit.flags & (TVHT_ONITEM | TVHT_ONITEMRIGHT | TVHT_ONITEMBUTTON))) item = nullptr;
    }
    const auto now = GetTickCount64();
    if (tree != drag.tree || item != drag.hovered) {
        if (drag.tree) TreeView_SelectDropTarget(drag.tree,nullptr);
        drag.tree = tree;
        drag.hovered = item;
        drag.hoverStarted = now;
        drag.mode = item ? mail_drop_mode(a,tree_folder(a,tree,item)) : MailDropMode::none;
        if (drag.mode != MailDropMode::none) TreeView_SelectDropTarget(tree,item);
        if (drag.mode == MailDropMode::none) update_folder_status(a);
        else SetWindowTextW(a.status,drag.mode == MailDropMode::copy ? L"놓으면 이 폴더에 복사합니다." :
            drag.mode == MailDropMode::restore ? L"놓으면 이 폴더로 복원합니다." : L"놓으면 이 폴더로 이동합니다.");
    } else if (tick && item && now-drag.hoverStarted >= 650 && TreeView_GetChild(tree,item) &&
               !(TreeView_GetItemState(tree,item,TVIS_EXPANDED) & TVIS_EXPANDED)) {
        TreeView_Expand(tree,item,TVE_EXPAND);
        drag.hoverStarted = now;
    }
    SetCursor(LoadCursorW(nullptr,drag.mode == MailDropMode::none ? IDC_NO : IDC_ARROW));
}

void drop_mail_selection(App& a,POINT screen) {
    if (!a.mailDrag) { SetCursor(LoadCursorW(nullptr,IDC_ARROW)); return; }
    update_mail_drag(a,screen);
    if (!a.mailDrag) return;
    const auto tree = a.mailDrag->tree;
    const auto item = a.mailDrag->hovered;
    auto target = item ? tree_folder(a,tree,item) : FolderKey{};
    const auto mode = mail_drop_mode(a,target);
    cancel_mail_drag(a);
    if (mode == MailDropMode::none) return;
    if (mode == MailDropMode::copy || mode == MailDropMode::moveMailbox) {
        run_batch_action(a,CopyTarget{std::move(target.first),std::move(target.second),mode == MailDropMode::moveMailbox});
    } else if (mode == MailDropMode::trash) {
        run_batch_action(a,MailChange::trash);
    } else if (mode == MailDropMode::moveRemote) {
        run_batch_action(a,MailChange::moveRemote,std::move(target.second));
    } else {
        const auto change = mode == MailDropMode::restore ? MailChange::restore : MailChange::move;
        if (a.messageList.selection_count() == 1) {
            if (const auto* row = a.selected()) change_selected_folder(a,*row,change,std::move(target.second));
        } else run_batch_action(a,change,std::move(target.second));
    }
}

std::optional<std::string> choose_mail_destination(App& a,const std::vector<std::string>& candidates,
                                                   std::string_view origin,bool local,bool normalizedPst,
                                                   const wchar_t* action) {
    std::vector<FolderDestination> destinations;
    for (const auto& candidate : candidates) {
        if (candidate == origin || !is_mailbox_folder(candidate) ||
            (!local && !own_folder(candidate)) || (!normalizedPst && !visible_folder(candidate))) continue;
        auto label = default_folder(candidate) ? folder_label(localRoot) + L"/" + folder_label(candidate) :
            display_folder(a,candidate);
        destinations.push_back({{},candidate,std::move(label)});
    }
    if (destinations.empty()) {
        MessageBoxW(a.window,L"기본 메일함을 마우스 오른쪽 버튼으로 클릭해 대상 폴더를 먼저 추가하세요.",
                    appName,MB_OK | MB_ICONINFORMATION);
        return std::nullopt;
    }
    if (auto chosen = pick_folder_destination(a.window,a.theme,std::move(destinations),action))
        return std::move(chosen->folder);
    return {};
}

bool can_transfer_to_mailbox(const App& a,const MailboxFolders& mailbox,bool move) {
    return mailbox.googleAccount.empty() && !same_store_path(mailbox.path,a.database) &&
        (!move || !same_store_path(mailbox.path,a.primaryDatabase)) && !store_is_read_only(mailbox.path);
}

bool has_copy_mailbox(const App& a,bool move = false) {
    return std::ranges::any_of(a.mailboxFolders,[&](const auto& mailbox) {
        return can_transfer_to_mailbox(a,mailbox,move);
    });
}

std::optional<CopyTarget> choose_copy_target(App& a,bool move) {
    std::vector<FolderDestination> destinations;
    for (const auto& mailbox : a.mailboxFolders) {
        if (!can_transfer_to_mailbox(a,mailbox,move)) continue;
        auto label = read_mailbox_label(mailbox.path);
        if (label.empty()) label = mailbox.path.stem().native();
        if (same_store_path(mailbox.path,a.primaryDatabase)) label += L" (기본)";
        for (const auto& folder : mailbox.names) {
            if (!is_mailbox_folder(folder) || folder == drafts || folder == trash ||
                (!mailbox.normalizedPst && !visible_folder(folder))) continue;
            destinations.push_back({mailbox.path,folder,
                own_folder(folder) ? wide(std::string_view(folder).substr(localRoot.size()+1)) : folder_label(folder),label});
        }
    }
    auto target = pick_folder_destination(a.window,a.theme,std::move(destinations),move ? L"이동" : L"복사");
    if (target && std::ranges::find(a.mailboxFolders,target->database,&MailboxFolders::path) != a.mailboxFolders.end())
        return CopyTarget{std::move(target->database),std::move(target->folder),move};
    return {};
}

void message_menu(App& a, const POINT* context = nullptr) {
    if (a.pendingMailboxOpen) return;
    const bool writable = a.reader ? !store_is_read_only(a.database) : !a.store->is_read_only();
    if (a.messageList.selection_count() > 1) {
        if (a.worker.joinable()) return;
        const auto source = a.listFolder;
        const bool wholeMailbox = a.listWholeMailbox;
        const bool restoreSelection = source == trash && !wholeMailbox;
        const bool restoreRemoteSelection = !wholeMailbox && remote_trash_folder(source);
        const bool moveSelection = !wholeMailbox && !restoreSelection && is_mailbox_folder(source);
        const auto selection = a.messageList.selection_ranges();
        const auto selectionVersion = a.messageList.selection_version();
        const auto revision = a.version;
        const auto query = a.listQuery;
        const auto field = a.listField;
        const auto order = a.listOrder;
        const auto ascending = a.listAscending;
        const auto unread = a.listUnread;
        const auto* selectionStore = a.store.get();
        const auto sameSelection = [&] {
            return a.store.get() == selectionStore && a.version == revision && a.folder == source && a.listFolder == source &&
                a.listWholeMailbox == wholeMailbox && a.listQuery == query && a.listField == field && a.listOrder == order && a.listAscending == ascending &&
                a.listUnread == unread && a.messageList.selection_version() == selectionVersion &&
                a.messageList.selection_ranges() == selection;
        };
        Menu menu;
        menu.add(readMail,L"읽음으로 표시\tCtrl+Q",writable ? MF_ENABLED : MF_GRAYED);
        menu.add(markSelectedUnread,L"읽지 않음으로 표시\tCtrl+U",writable ? MF_ENABLED : MF_GRAYED);
        menu.separator();
        if (restoreSelection) {
            menu.add(restoreMail,L"원래 폴더로 복원",writable ? MF_ENABLED : MF_GRAYED);
            menu.add(moveMail,L"폴더를 선택해 복원…",writable ? MF_ENABLED : MF_GRAYED);
        } else if (restoreRemoteSelection) menu.add(restoreMail,L"받은 편지함으로 복원",writable ? MF_ENABLED : MF_GRAYED);
        else {
            if (moveSelection) menu.add(moveMail,L"폴더로 이동…",writable ? MF_ENABLED : MF_GRAYED);
            menu.add(archiveMail,L"보관",writable ? MF_ENABLED : MF_GRAYED);
            menu.add(trashMail,L"휴지통으로 이동\tDelete",writable ? MF_ENABLED : MF_GRAYED);
        }
        if (has_copy_mailbox(a)) menu.add(copyMailboxMail,L"다른 사서함에 복사…");
        if (can_move_to_additional(a) && has_copy_mailbox(a,true))
            menu.add(moveMailboxMail,L"추가 메일함으로 이동…");
        const std::initializer_list<ui::MenuIcon> icons{{readMail,ToolIcon::mailRead},
            {markSelectedUnread,ToolIcon::mailUnread},{archiveMail,ToolIcon::archive},{trashMail,ToolIcon::remove},
            {restoreMail,ToolIcon::restore},{moveMail,ToolIcon::folder},{copyMailboxMail,ToolIcon::clipboard},
            {moveMailboxMail,ToolIcon::folder}};
        const auto selected = context ? ui::track_popup_menu(a.core,menu.handle,TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON,
            context->x,context->y,a.window,icons,a.list) : menu.show(a.window,a.button(messageMenu),a.core,icons);
        if (!sameSelection()) return;
        if (selected == readMail) run_batch_action(a,MailChange::read);
        if (selected == markSelectedUnread) run_batch_action(a,MailChange::unread);
        if (selected == archiveMail) run_batch_action(a,MailChange::archive);
        if (selected == trashMail) run_batch_action(a,MailChange::trash);
        if (selected == restoreMail && restoreSelection) run_batch_action(a,MailChange::restore);
        if (selected == restoreMail && restoreRemoteSelection) run_batch_action(a,MailChange::restoreInbox);
        if (selected == moveMail && (restoreSelection || moveSelection)) {
            if (auto target = choose_mail_destination(a,a.store->folders(),source,true,a.normalizedPst,
                    restoreSelection ? L"복원" : L"이동");
                target && sameSelection())
                run_batch_action(a,restoreSelection ? MailChange::restore : MailChange::move,std::move(*target));
        }
        if (selected == copyMailboxMail || selected == moveMailboxMail) {
            if (auto target = choose_copy_target(a,selected == moveMailboxMail); target && sameSelection())
                run_batch_action(a,std::move(*target));
        }
        return;
    }
    const auto* row = a.selected();
    if (!row) return;
    const auto id = row->id;
    const auto sourceFolder = a.folder;
    const auto origin = row->folder;
    const auto sourceStore = a.store.get();
    const auto still_selected = [&] {
        if (a.pendingMailboxOpen || a.store.get() != sourceStore || a.folder != sourceFolder) return false;
        const auto* current = a.selected();
        return current && current->id == id && current->folder == origin;
    };
    const bool unread = a.displayed_unread(*row), flagged = a.displayed_flagged(*row), local = row->account.empty();
    const bool inTrash = row->folder == trash;
    const bool remoteTrash = !row->local_mail_state() && remote_trash_folder(origin);
    const bool canMove = local || (row->local_mail_state() && is_mailbox_folder(origin));
    const UINT statusAction = writable && (row->local_mail_state() || !a.worker.joinable()) ? MF_ENABLED : MF_GRAYED;
    const UINT folderAction = !writable || a.worker.joinable() || a.afterLocalMessageStates ? MF_GRAYED : MF_ENABLED;
    Menu menu;
    menu.add(openReadWindow, L"별도 창에서 읽기");
    if (a.listWholeMailbox) menu.add(openOriginFolder,L"원래 폴더 열기");
    menu.add(editDraft,row->folder == drafts && local && writable ? L"초안 편집" : L"편집용 초안 열기");
    menu.add(replyAll, L"전체 회신");
    menu.add(readMail, unread ? L"읽음으로 표시\tCtrl+Q" : L"읽지 않음으로 표시\tCtrl+U",
        writable && can_queue_server_read(a,*row) ? MF_ENABLED : statusAction);
    menu.add(flagMail, flagged ? L"중요 표시 해제" : L"중요 표시",statusAction);
    menu.separator();
    if (canMove && inTrash && a.store->has_restore_folders(id)) menu.add(restoreMail,L"원래 폴더로 복원",folderAction);
    if (remoteTrash) menu.add(restoreMail,L"받은 편지함으로 복원",folderAction);
    menu.add(moveMail,canMove ? (inTrash ? L"폴더를 선택해 복원…" : L"폴더로 이동…") : L"기본 메일함에 복사…",folderAction);
    if (!a.worker.joinable() && has_copy_mailbox(a)) menu.add(copyMailboxMail,L"다른 사서함에 복사…");
    if (folderAction == MF_ENABLED && !inTrash && !remoteTrash && can_move_to_additional(a) && has_copy_mailbox(a,true))
        menu.add(moveMailboxMail,L"추가 메일함으로 이동…");
    if (!inTrash && !remoteTrash) {
        menu.add(archiveMail,L"보관",folderAction);
        menu.add(trashMail,L"휴지통으로 이동\tDelete",folderAction);
    }
    menu.add(exportMail, L"EML로 내보내기…");
    const std::initializer_list<ui::MenuIcon> icons{
        {openReadWindow,ToolIcon::explorer},{openOriginFolder,ToolIcon::folder},
        {editDraft,ToolIcon::mailDraft},{replyAll,ToolIcon::mailReplyAll},
        {readMail,unread ? ToolIcon::mailRead : ToolIcon::mailUnread},{flagMail,ToolIcon::mailFlag},
        {restoreMail,ToolIcon::restore},{moveMail,ToolIcon::folder},{archiveMail,ToolIcon::archive},{trashMail,ToolIcon::remove},
        {exportMail,ToolIcon::exportFile},{copyMailboxMail,ToolIcon::clipboard},{moveMailboxMail,ToolIcon::folder}};
    const auto selected = context ? ui::track_popup_menu(a.core,menu.handle,TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON,
        context->x,context->y,a.window,icons,a.list) : menu.show(a.window,a.button(messageMenu),a.core,icons);
    if (selected && !still_selected()) return;
    switch (selected) {
    case openReadWindow: case editDraft: open_document(a, selected); break;
    case openOriginFolder:
        SetWindowTextW(a.search,L"");
        KillTimer(a.window,searchTimer);
        load_folder(a,origin,id);
        break;
    case replyAll: open_document(a, replyAll); break;
    case readMail: run_action(a, "unread", !unread); break;
    case flagMail: run_action(a, "flag", !flagged); break;
    case archiveMail: run_action(a, "archive"); break;
    case trashMail: run_action(a, "trash"); break;
    case restoreMail: change_selected_folder(a,*a.selected(),remoteTrash ? MailChange::restoreInbox : MailChange::restore); break;
    case exportMail: export_eml(a); break;
    case copyMailboxMail: case moveMailboxMail:
        if (auto target = choose_copy_target(a,selected == moveMailboxMail); target && still_selected() &&
            a.messageList.selection_count() == 1)
            run_batch_action(a,std::move(*target));
        break;
    case moveMail: {
        const auto destination = !canMove && is_google_store(a,a.database) ? a.primaryDatabase : a.database;
        const auto mailbox = std::ranges::find(a.mailboxFolders,destination,&MailboxFolders::path);
        const bool current = same_store_path(destination,a.database);
        const auto candidates = current ? a.store->folders() :
            mailbox == a.mailboxFolders.end() ? std::vector<std::string>{} : mailbox->names;
        const bool normalized = current ? a.normalizedPst :
            mailbox != a.mailboxFolders.end() && mailbox->normalizedPst;
        const auto target = choose_mail_destination(a,candidates,origin,canMove,normalized,
            !canMove ? L"복사" : inTrash ? L"복원" : L"이동");
        if (target && still_selected()) {
            if (canMove) change_selected_folder(a,*a.selected(),inTrash ? MailChange::restore : MailChange::move,*target);
            else if (!current) run_batch_action(a,CopyTarget{destination,*target});
            else if (!a.worker.joinable())
                launch(a,L"기본 메일함에 복사하는 중…",[database=a.database,id,folder=*target](std::stop_token stop) {
                    Store store(database,true);
                    if (stop.stop_requested()) return JobResult{L"메일 복사를 취소했습니다."};
                    store.copy_to_local(id,folder);
                    return JobResult{L"기본 메일함에 복사했습니다."};
                });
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
    a.searchOrigin.reset();
    a.messageCount = 0;
    a.version = unavailableMailboxRevision;
    a.listFolder.clear();
    a.previewDocumentId = 0;
    a.previewReader.reset();
    a.recentPreviews.clear();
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
    if (store.has_folder(inbox,true)) return std::string(inbox);
    const bool normalized = store.has_normalized_pst_folders();
    const auto hide_system_folders = [normalized](auto& names) {
        if (!normalized) std::erase_if(names,[](const auto& folder) { return !visible_folder(folder); });
    };
    auto folders = store.folders(true);
    hide_system_folders(folders);
    if (folders.empty()) {
        folders = store.folders();
        hide_system_folders(folders);
    }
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

void reset_pending_mailbox_open(App& a) {
    if (!a.pendingMailboxOpen) return;
    a.pendingMailboxOpen.reset();
    a.restoringMailboxOnStartup = false;
    EnableWindow(a.list,TRUE);
}

void show_mailbox(App& a, const fs::path& path, std::unique_ptr<Store> replacement,
                  const std::string& folder, bool reloadConnected = false,std::optional<MailboxFolders> prepared = {},
                  bool reveal = true,bool revisionsReady = false) {
    if (!prepared) {
        replacement->adjust_cache(Store::CacheUse::interactive);
        revisionsReady = replacement->try_enable_view_revision();
    }
    reset_pending_mailbox_open(a);
    const auto target = folder.empty() ? initial_mailbox_folder(*replacement) : folder;
    a.startupSelection.reset();
    a.rememberFolder = true;
    a.store = std::move(replacement);
    a.viewRevisionSetupPending = !revisionsReady;
    a.viewCheckPending = a.viewRevisionSetupPending;
    a.folderBrowseCache = std::make_shared<FolderBrowseCache>();
    a.mailSearchCache = std::make_shared<MailSearchCache>();
    a.cacheAdjustedAt = GetTickCount64();
    a.database = path;
    a.pstLabel = read_pst_label(path);
    reset_mailbox_view(a);
    a.folder = target;
    refresh_folders(a,reloadConnected,false,{},nullptr,std::move(prepared),reveal);
    queue_folder_unread(a,a.database);
    refresh_rows(a);
    update_cache_status(a);
}

void open_mailbox_folder(App& a, const fs::path& path, const std::string& folder,bool reveal) {
    reset_pending_mailbox_open(a);
    if (same_store_path(a.database,path)) {
        if (folder.empty()) {
            const auto target = initial_mailbox_folder(*a.store);
            reset_mailbox_view(a);
            load_folder(a,target);
            return;
        }
        a.rememberFolder = true;
        a.folder = folder;
        if (const auto node = a.folderItems.find({path,folder}); node != a.folderItems.end() &&
            TreeView_GetSelection(node->second.tree) != node->second.item) {
            const auto loading = std::exchange(a.loading,true);
            select_folder_node(a,node->second,reveal);
            a.loading = loading;
        }
        refresh_rows(a);
    }
    else show_mailbox(a,path,std::make_unique<Store>(path,true,250),folder,false,{},reveal);
}

void start_mailbox_open(App& a) {
    if (!a.pendingMailboxOpen || a.mailboxOpenWorker.joinable()) return;
    const auto& path = a.pendingMailboxOpen->first;
    const auto mailbox = std::ranges::find(a.mailboxFolders,path,&MailboxFolders::path);
    a.mailboxOpenWorker = std::jthread([&a,path,account=mailbox == a.mailboxFolders.end() ? std::string{} :
                                      mailbox->googleAccount](std::stop_token stop) {
        App::MailboxOpenResult result;
        result.path = path;
        try {
            auto store = std::make_unique<Store>(path,true,250,Store::CacheUse::interactive);
            if (stop.stop_requested()) return;
            result.revisionsReady = store->try_enable_view_revision();
            result.initialFolder = initial_mailbox_folder(*store);
            result.folders = mailbox_folders(path,*store,account);
            result.store = std::move(store);
        } catch (const std::exception& error) {
            result.error = wide(error.what());
        }
        if (stop.stop_requested()) return;
        a.mailboxOpenResult = std::move(result);
        PostMessageW(a.window,mailboxOpenDone,0,0);
    });
}

void request_mailbox_open(App& a,FolderKey target,bool restoreStartup) {
    a.pendingMailboxOpen = std::move(target);
    a.restoringMailboxOnStartup = restoreStartup;
    EnableWindow(a.list,FALSE);
    enable_commands(a);
    if (!a.worker.joinable())
        SetWindowTextW(a.status,restoreStartup ? L"마지막으로 열었던 폴더를 불러오는 중…" : L"사서함을 여는 중…");
    try { start_mailbox_open(a); }
    catch (...) {
        reset_pending_mailbox_open(a);
        enable_commands(a);
        throw;
    }
}

void keep_mailbox_root_selected(App& a,const FolderKey& target) {
    if (!target.second.empty()) return;
    if (const auto root = a.folderItems.find(target); root != a.folderItems.end()) {
        a.loading = true;
        TreeView_SelectItem(root->second.tree,root->second.item);
        a.loading = false;
    }
}

bool activate_folder_node(App& a,HWND tree,HTREEITEM node) {
    if (a.loading || !node) return false;
    const auto index = tree_folder_index(tree,node);
    if (index <= 0 || static_cast<size_t>(index) > a.treeFolders.size()) return false;
    const auto target = a.treeFolders[static_cast<size_t>(index - 1)];
    if (same_store_path(a.database,target.first) && a.folder == target.second && !a.pendingMailboxOpen) return true;
    try {
        if (same_store_path(a.database,target.first)) {
            open_mailbox_folder(a,target.first,target.second);
            keep_mailbox_root_selected(a,target);
        } else request_mailbox_open(a,target);
    } catch (...) {
        if (const auto previous = a.folderItems.find({a.database,a.folder}); previous != a.folderItems.end()) {
            const auto loading = std::exchange(a.loading,true);
            select_folder_node(a,previous->second);
            a.loading = loading;
        }
        throw;
    }
    return true;
}

void finish_mailbox_open(App& a) {
    if (!a.mailboxOpenWorker.joinable()) return;
    a.mailboxOpenWorker.join();
    auto result = std::exchange(a.mailboxOpenResult,{});
    if (!a.pendingMailboxOpen || result.path != a.pendingMailboxOpen->first) {
        start_mailbox_open(a);
        return;
    }
    const auto target = *a.pendingMailboxOpen;
    const bool restoring = a.restoringMailboxOnStartup;
    reset_pending_mailbox_open(a);
    if (result.store && a.folderItems.contains(target)) {
        // A folder move can complete after the open worker reads the old tree.
        if (result.folders && !target.second.empty() &&
            std::ranges::find(result.folders->names,target.second) == result.folders->names.end())
            result.folders.reset();
        show_mailbox(a,target.first,std::move(result.store),target.second.empty() ? result.initialFolder : target.second,
                     false,std::move(result.folders),!restoring,result.revisionsReady);
        keep_mailbox_root_selected(a,target);
        return;
    }
    if (const auto previous = a.folderItems.find({a.database,a.folder}); previous != a.folderItems.end()) {
        a.loading = true;
        select_folder_node(a,previous->second);
        a.loading = false;
    }
    enable_commands(a);
    if (restoring && !a.startupFallbackShown) refresh_rows(a);
    if (result.error.empty()) update_folder_status(a);
    else show_job_status(a,(restoring ? L"마지막으로 열었던 사서함을 열지 못했습니다. " :
                                        L"사서함을 열지 못했습니다. ") + result.error);
}

void prioritize_mailbox(std::vector<fs::path>& paths, const fs::path& active) {
    std::erase_if(paths,[&](const auto& path) { return same_store_path(path,active); });
    paths.insert(paths.begin(),active);
}

void change_mailbox(App& a, const fs::path& path, std::unique_ptr<Store> replacement) {
    {
        const MailboxSettingsLock lock;
        auto paths = connected_store_paths();
        if (std::ranges::none_of(paths,[&](const auto& existing) { return same_store_path(existing,a.primaryDatabase); }))
            paths.push_back(a.primaryDatabase);
        if (std::ranges::none_of(paths,[&](const auto& existing) { return same_store_path(existing,path); }))
            paths.push_back(path);
        save_connected_store_paths(paths);
    }
    refresh_file_history_sources(a);
    if (!same_store_path(a.database,path)) show_mailbox(a,path,std::move(replacement),{},true);
    else refresh_folders(a,true);
    PostMessageW(a.window,separateGoogleMailboxes,0,0);
    request_contact_scan(a);
}

bool remove_mailbox(App& a, HWND owner, const fs::path& removed,bool eraseFile) {
    const bool active = same_store_path(a.database,removed);
    const bool primary = same_store_path(a.primaryDatabase,removed);
    const auto attributes = GetFileAttributesW(removed.c_str());
    const auto status = attributes == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_SUCCESS;
    const bool missing = status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
    const auto text = (missing ? L"찾을 수 없는 사서함을 연결 목록에서 제거할까요?\n\n" :
        L"아래 사서함 파일과 그 안의 메일을 영구 삭제할까요?\n\n") + removed.native();
    if (eraseFile && MessageBoxW(owner,text.c_str(),L"FW3 Mail 사서함 삭제",MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES)
        return false;
    if (a.contactsWorker.joinable()) { a.contactsWorker.request_stop(); a.contactsWorker.join(); }
    // Invalidate any completion posted by the worker before cancellation.
    MSG completion{};
    while (PeekMessageW(&completion,a.window,contactsDone,contactsDone,PM_REMOVE)) {}
    while (PeekMessageW(&completion,a.window,contactsStarted,contactsStarted,PM_REMOVE)) {}
    a.contactsCaching = false;
    ui::update_address_book(a.addressBookDialog,false);
    update_cache_status(a);
    request_contact_scan(a,1000);
    const MailboxSettingsLock lock;
    auto previous = connected_store_paths();
    auto paths = previous;
    std::erase_if(paths,[&](const auto& path) { return same_store_path(path,removed); });
    fs::path next;
    std::unique_ptr<Store> replacement;
    bool created = false;
    if (active || primary) {
        for (const auto& candidate : paths) {
            if (primary && store_is_read_only(candidate)) continue;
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
        if (active) { a.previewReader.reset(); a.store.reset(); }
        if (eraseFile && !missing) delete_store_file(removed);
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
    refresh_file_history_sources(a);
    if (active) show_mailbox(a,next,std::move(replacement),std::string(inbox),true);
    else refresh_folders(a,true);
    return true;
}

enum class MailboxAvailability { checking, ready, missing, unavailable };

struct MailboxStorageEntry {
    std::optional<StoreStorageInfo> info;
    MailboxAvailability availability{MailboxAvailability::checking};
};

struct MailboxStorageScan {
    std::vector<fs::path> paths;
    std::vector<MailboxStorageEntry> entries;
    std::atomic_size_t completed{};
    std::atomic_bool cancelled{};
};

struct MailboxForm {
    App& app;
    ui::DialogAppearance appearance;
    std::vector<fs::path> paths;
    fs::path preferredPrimary;
    size_t configuredCount{};
    std::shared_ptr<MailboxStorageScan> storage;
    size_t displayedStorage{};
};
constexpr UINT mailboxJobStatus = WM_APP + 11;
constexpr UINT_PTR mailboxStorageTimer = 1;

void CALLBACK scan_mailbox_storage(PTP_CALLBACK_INSTANCE,void* argument) noexcept {
    const std::unique_ptr<std::shared_ptr<MailboxStorageScan>> context(
        static_cast<std::shared_ptr<MailboxStorageScan>*>(argument));
    auto& scan = **context;
    for (size_t i = 0; i < scan.paths.size() && !scan.cancelled.load(std::memory_order_relaxed); ++i) {
        const auto& path = scan.paths[i];
        auto& entry = scan.entries[i];
        try {
            entry.info = store_storage_info(path);
            entry.availability = MailboxAvailability::ready;
        } catch (const std::exception&) {
            const auto error = GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_SUCCESS;
            entry.availability = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND
                ? MailboxAvailability::missing : MailboxAvailability::unavailable;
        }
        scan.completed.store(i+1,std::memory_order_release);
    }
}

std::wstring mailbox_megabytes(Id bytes) {
    wchar_t text[32]{};
    swprintf_s(text,bytes > 0 && bytes < 50'000 ? L"%.3f" : L"%.1f",bytes / 1'000'000.0);
    return text;
}

const fs::path* selected_mailbox(HWND dialog, const MailboxForm& form) {
    const auto index = ListView_GetNextItem(GetDlgItem(dialog,IDC_MAILBOX_LIST),-1,LVNI_SELECTED);
    return index >= 0 && static_cast<size_t>(index) < form.paths.size() ? &form.paths[index] : nullptr;
}

std::wstring mailbox_list_status(const MailboxForm& form,const fs::path& path,MailboxAvailability availability) {
    const bool preferred = same_store_path(path,form.preferredPrimary);
    const bool temporary = !preferred && same_store_path(path,form.app.primaryDatabase);
    const bool active = same_store_path(path,form.app.database);
    const bool readOnly = !temporary && !preferred && store_is_read_only(path);
    if (availability == MailboxAvailability::ready)
        return preferred ? (active ? L"기본 · 열림" : L"기본") :
            temporary ? (active ? L"임시 기본 · 열림" : L"임시 기본") :
            readOnly ? L"읽기 전용" : (active ? L"열림" : L"연결됨");
    if (readOnly && availability == MailboxAvailability::checking) return L"읽기 전용";
    auto status = preferred ? std::wstring(L"기본 · ") : temporary ? L"임시 기본 · " : L"";
    status += availability == MailboxAvailability::missing ? L"파일 없음" :
              availability == MailboxAvailability::unavailable ? L"열 수 없음" : L"확인 중…";
    return status;
}

void show_mailbox_selection(HWND dialog, const MailboxForm& form) {
    const auto path = selected_mailbox(dialog,form);
    const bool idle = !form.app.worker.joinable();
    const bool additional = path && !same_store_path(*path,form.app.primaryDatabase) && !form.app.namedMailbox;
    const bool readOnly = path && store_is_read_only(*path);
    CheckDlgButton(dialog,IDC_MAILBOX_READONLY,readOnly ? BST_CHECKED : BST_UNCHECKED);
    EnableWindow(GetDlgItem(dialog,IDC_MAILBOX_READONLY),idle && additional && !form.app.pendingMailboxOpen &&
        !form.app.activeLocalMessageState && !form.app.activePreviewRead);
    SetDlgItemTextW(dialog,IDC_MAILBOX_PATH,path ? path->c_str() : L"");
    const auto index = ListView_GetNextItem(GetDlgItem(dialog,IDC_MAILBOX_LIST),-1,LVNI_SELECTED);
    std::wstring format;
    bool canOpen = path != nullptr;
    bool legacy = false;
    if (path) {
        if (!form.storage) format = L"저장 정보를 읽을 수 없습니다.";
        else if (static_cast<size_t>(index) >= form.storage->completed.load(std::memory_order_acquire))
            format = L"저장 정보 확인 중…";
        else {
            const auto& entry = form.storage->entries[index];
            if (const auto& info = entry.info) {
                legacy = !info->compressedFormat;
                if (info->mainBytes) {
                    format = L"사서함 파일 " + mailbox_megabytes(*info->mainBytes) + L" MB · ";
                    if (info->diskBytes && *info->diskBytes > *info->mainBytes)
                        format += L"보조 파일 " + mailbox_megabytes(*info->diskBytes - *info->mainBytes) + L" MB · ";
                }
                format += info->compressedFormat ? L"무손실 압축" : L"구형 저장 형식";
            } else {
                canOpen = false;
                format = entry.availability == MailboxAvailability::missing ? L"이 경로에 사서함 파일이 없습니다."
                    : L"사서함을 열 수 없습니다. 파일 형식이나 접근 권한을 확인하세요.";
            }
        }
    }
    SetDlgItemTextW(dialog,IDC_MAILBOX_FORMAT,format.c_str());
    ui::set_tool_button_enabled(GetDlgItem(dialog,IDC_MAILBOX_CONVERT),idle && legacy && !readOnly);
    ui::set_tool_button_enabled(GetDlgItem(dialog,IDC_MAILBOX_ATTACH),idle);
    ui::set_tool_button_enabled(GetDlgItem(dialog,IDC_MAILBOX_CREATE),idle);
    ui::set_tool_button_enabled(GetDlgItem(dialog,IDC_MAILBOX_DELETE),idle && path && !readOnly);
    ui::set_tool_button_enabled(GetDlgItem(dialog,IDC_MAILBOX_DETACH),idle && path);
    ui::set_tool_button_enabled(GetDlgItem(dialog,IDC_MAILBOX_REPAIR),idle && canOpen && !readOnly);
    const auto compact = GetDlgItem(dialog,IDC_MAILBOX_COMPACT);
    SetWindowTextW(compact,form.app.compactingMailbox ? L"압축 작업 취소" : L"압축 사본 만들기…");
    ui::set_tool_button_enabled(compact,(idle && canOpen) ||
        (form.app.compactingMailbox && !form.app.worker.get_stop_token().stop_requested()));
    ui::set_tool_button_enabled(GetDlgItem(dialog,IDC_MAILBOX_ACTIVATE),idle && canOpen);
    const bool configured = index >= 0 && static_cast<size_t>(index) < form.configuredCount;
    ui::set_tool_button_enabled(GetDlgItem(dialog,IDC_MAILBOX_SET_PRIMARY),
                                idle && canOpen && configured && !readOnly && !form.app.namedMailbox &&
                                !same_store_path(*path,form.preferredPrimary));
    const bool reorder = idle && configured && !form.app.namedMailbox && index >= 1;
    ui::set_tool_button_enabled(GetDlgItem(dialog,IDC_MAILBOX_UP),reorder && index > 1);
    ui::set_tool_button_enabled(GetDlgItem(dialog,IDC_MAILBOX_DOWN),
                                reorder && static_cast<size_t>(index + 1) < form.configuredCount);
}

void stop_mailbox_storage(HWND dialog,MailboxForm& form) {
    KillTimer(dialog,mailboxStorageTimer);
    if (form.storage) form.storage->cancelled.store(true,std::memory_order_relaxed);
    form.storage.reset();
    form.displayedStorage = 0;
}

void request_mailbox_storage(HWND dialog,MailboxForm& form) {
    if (form.paths.empty()) return;
    auto scan = std::make_shared<MailboxStorageScan>();
    scan->paths = form.paths;
    scan->entries.resize(scan->paths.size());
    auto* context = new std::shared_ptr<MailboxStorageScan>(scan);
    if (TrySubmitThreadpoolCallback(scan_mailbox_storage,context,nullptr)) {
        form.storage = std::move(scan);
        SetTimer(dialog,mailboxStorageTimer,120,nullptr);
    } else delete context;
}

void fill_mailbox_list(HWND dialog, MailboxForm& form,const fs::path& keepSelection = {}) {
    stop_mailbox_storage(dialog,form);
    if (form.app.namedMailbox) {
        form.paths.clear();
        for (const auto& mailbox : form.app.mailboxFolders)
            if (mailbox.googleAccount.empty()) form.paths.push_back(mailbox.path);
    } else form.paths = connected_store_paths();
    form.configuredCount = form.paths.size();
    form.preferredPrimary = form.app.namedMailbox || form.paths.empty() ? form.app.primaryDatabase : form.paths.front();
    if (std::ranges::none_of(form.paths,[&](const auto& path) { return same_store_path(path,form.app.primaryDatabase); }))
        form.paths.push_back(form.app.primaryDatabase);
    const auto list = GetDlgItem(dialog,IDC_MAILBOX_LIST);
    ListView_DeleteAllItems(list);
    request_mailbox_storage(dialog,form);
    int selected = 0;
    for (size_t i = 0; i < form.paths.size(); ++i) {
        const auto& path = form.paths[i];
        auto label = read_mailbox_label(path);
        if (label.empty()) label = path.filename().native();
        else label += L"  ·  " + path.filename().native();
        const bool active = same_store_path(path,form.app.database);
        if (keepSelection.empty() ? active : same_store_path(path,keepSelection)) selected = static_cast<int>(i);
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = static_cast<int>(i);
        item.pszText = label.data();
        const auto index = ListView_InsertItem(list,&item);
        if (index >= 0) {
            auto status = mailbox_list_status(form,path,MailboxAvailability::checking);
            wchar_t pending[] = L"—";
            ListView_SetItemText(list,index,1,status.data());
            ListView_SetItemText(list,index,2,pending);
            ListView_SetItemText(list,index,3,pending);
        }
    }
    if (!form.paths.empty()) {
        ListView_SetItemState(list,selected,LVIS_SELECTED | LVIS_FOCUSED,LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list,selected,FALSE);
    }
    show_mailbox_selection(dialog,form);
}

void layout_mailbox_dialog(HWND dialog,const ui::Context& core) {
    RECT client{};
    GetClientRect(dialog,&client);
    const int margin = core.px(ui::space::md);
    const int gap = core.px(ui::space::xs);
    const int button = core.px(ui::metrics::toolbarButton);
    const int line = core.px(22);
    const int left = margin, right = std::max(left,static_cast<int>(client.right)-margin);
    const int footer = client.bottom-margin-button;
    const int status = footer-gap-line;
    constexpr std::pair<int,int> actions[]{
        {IDC_MAILBOX_ACTIVATE,80},{IDC_MAILBOX_SET_PRIMARY,108},{IDC_MAILBOX_REPAIR,140},
        {IDC_MAILBOX_COMPACT,140},{IDC_MAILBOX_DETACH,92},{IDC_MAILBOX_DELETE,101}
    };
    int total = gap * (static_cast<int>(std::size(actions))-1);
    for (const auto& [id,width] : actions) total += core.px(width);
    const bool wrap = total > right-left;
    const int actionTop = status-gap-button-(wrap ? button+gap : 0);
    const int path = actionTop-gap-button;
    const int format = path-line;
    const int listTop = margin+button+gap;
    const int listBottom = std::max(listTop,format-gap);
    const int down = right-core.px(66), up = down-gap-core.px(60), refresh = up-gap-core.px(128);
    const int attach = left+core.px(132), create = attach+gap+core.px(144);
    const int close = right-core.px(76);
    std::array<ui::WindowPlacement,14+std::size(actions)> controls{};
    auto next = controls.begin();
    const auto place = [&](int id,int x,int y,int end,int height) {
        *next++ = {GetDlgItem(dialog,id),{x,y,std::max(x,end),y+height}};
    };
    place(IDC_MAILBOX_LABEL,left,margin,refresh-gap,button);
    place(IDC_MAILBOX_REFRESH,refresh,margin,up-gap,button);
    place(IDC_MAILBOX_UP,up,margin,down-gap,button);
    place(IDC_MAILBOX_DOWN,down,margin,right,button);
    place(IDC_MAILBOX_LIST,left,listTop,right,listBottom-listTop);
    place(IDC_MAILBOX_PATH_LABEL,left,format,left+core.px(118),line);
    place(IDC_MAILBOX_FORMAT,left+core.px(118)+gap,format,right,line);
    place(IDC_MAILBOX_PATH,left,path,right,button);
    int x = left, y = actionTop;
    for (size_t i = 0; i < std::size(actions); ++i) {
        if (wrap && i == 3) { x = left; y += button+gap; }
        const int end = x+core.px(actions[i].second);
        place(actions[i].first,x,y,end,button);
        x = end+gap;
    }
    const int conversion = right-core.px(136);
    const int readOnly = conversion-gap-core.px(90);
    place(IDC_MAILBOX_STATUS,left,status,readOnly-gap,line);
    place(IDC_MAILBOX_READONLY,readOnly,status,conversion-gap,button);
    place(IDC_MAILBOX_CONVERT,conversion,status,right,button);
    place(IDC_MAILBOX_ATTACH,left,footer,attach,button);
    place(IDC_MAILBOX_CREATE,attach+gap,footer,create,button);
    place(IDCANCEL,close,footer,right,button);
    ui::place_windows(controls);
    const auto list = GetDlgItem(dialog,IDC_MAILBOX_LIST);
    const int fixed[]{core.px(110),core.px(94),core.px(128)};
    RECT listClient{};
    GetClientRect(list,&listClient);
    const int scroll = (core.high_contrast() ? GetSystemMetricsForDpi(SM_CXVSCROLL,core.dpi()) : 0);
    const int widths[]{std::max(core.px(60),static_cast<int>(listClient.right)-fixed[0]-fixed[1]-fixed[2]-scroll),
                       fixed[0],fixed[1],fixed[2]};
    for (int i = 0; i < static_cast<int>(std::size(widths)); ++i)
        if (ListView_GetColumnWidth(list,i) != widths[i]) ListView_SetColumnWidth(list,i,widths[i]);
}

void fit_mailbox_dialog(HWND dialog) {
    MONITORINFO monitor{sizeof(monitor)};
    if (!GetMonitorInfoW(MonitorFromWindow(dialog,MONITOR_DEFAULTTONEAREST),&monitor)) return;
    RECT rect{};
    GetWindowRect(dialog,&rect);
    const auto& work = monitor.rcWork;
    const auto width = std::min(rect.right-rect.left,work.right-work.left);
    const auto height = std::min(rect.bottom-rect.top,work.bottom-work.top);
    SetWindowPos(dialog,nullptr,std::clamp(rect.left,work.left,work.right-width),
                 std::clamp(rect.top,work.top,work.bottom-height),width,height,SWP_NOZORDER | SWP_NOACTIVATE);
}

INT_PTR CALLBACK mailbox_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    auto* form = reinterpret_cast<MailboxForm*>(GetWindowLongPtrW(dialog,DWLP_USER));
    if (message == WM_INITDIALOG) {
        form = reinterpret_cast<MailboxForm*>(lp);
        form->app.mailboxDialog = dialog;
        SetWindowLongPtrW(dialog,DWLP_USER,reinterpret_cast<LONG_PTR>(form));
        form->appearance.apply(dialog,GetDpiForWindow(dialog));
        const auto& core = form->appearance.core;
        ui::style_dialog_label(GetDlgItem(dialog,IDC_MAILBOX_LABEL),core,ToolIcon::database);
        ui::style_dialog_field(GetDlgItem(dialog,IDC_MAILBOX_PATH),core);
        const auto list = GetDlgItem(dialog,IDC_MAILBOX_LIST);
        (void)ui::style_list(core,list);
        ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        constexpr const wchar_t* columns[]{L"사서함",L"상태",L"디스크 (MB)",L"재사용 가능 (MB)"};
        for (int i = 0; i < static_cast<int>(std::size(columns)); ++i) {
            LVCOLUMNW column{LVCF_WIDTH | LVCF_TEXT | LVCF_FMT};
            column.fmt = i < 2 ? LVCFMT_LEFT : LVCFMT_RIGHT;
            column.pszText = const_cast<wchar_t*>(columns[i]);
            ListView_InsertColumn(list,i,&column);
        }
        (void)ui::style_button(GetDlgItem(dialog,IDC_MAILBOX_ACTIVATE),ui::Button::primary);
        for (const auto& [id,icon] : {ui::MenuIcon{IDC_MAILBOX_ATTACH,ToolIcon::folder},
             ui::MenuIcon{IDC_MAILBOX_CREATE,ToolIcon::newFile},ui::MenuIcon{IDC_MAILBOX_DELETE,ToolIcon::remove},
             ui::MenuIcon{IDC_MAILBOX_SET_PRIMARY,ToolIcon::apply},ui::MenuIcon{IDC_MAILBOX_REPAIR,ToolIcon::hierarchy},
             ui::MenuIcon{IDC_MAILBOX_COMPACT,ToolIcon::archive},
             ui::MenuIcon{IDC_MAILBOX_CONVERT,ToolIcon::database},
             ui::MenuIcon{IDC_MAILBOX_REFRESH,ToolIcon::refresh},
             ui::MenuIcon{IDC_MAILBOX_DETACH,ToolIcon::close},ui::MenuIcon{IDC_MAILBOX_UP,ToolIcon::up},
             ui::MenuIcon{IDC_MAILBOX_DOWN,ToolIcon::down},
             ui::MenuIcon{IDCANCEL,ToolIcon::close}}) {
            const auto button = GetDlgItem(dialog,id);
            (void)ui::style_tool_button(button,core,icon,ToolLabel::outlined);
        }
        fit_mailbox_dialog(dialog);
        ui::add_tooltip(GetDlgItem(dialog,IDC_MAILBOX_CONVERT),
                        L"메일 앱을 닫고 사서함을 변환한 뒤 자동으로 다시 엽니다. 기존 연결과 원본 파일을 보존합니다.");
        ui::add_tooltip(GetDlgItem(dialog,IDC_MAILBOX_READONLY),
                        L"선택한 추가 사서함의 폴더, 메일 및 읽음 상태 변경을 막습니다.");
        layout_mailbox_dialog(dialog,core);
        try { fill_mailbox_list(dialog,*form); }
        catch (const std::exception& error) { error_box(dialog,error); EndDialog(dialog,IDCANCEL); }
        return TRUE;
    }
    if (!form) return FALSE;
    if (message == WM_SIZE) {
        if (wp != SIZE_MINIMIZED) layout_mailbox_dialog(dialog,form->appearance.core);
        return TRUE;
    }
    if (message == WM_GETMINMAXINFO) {
        const auto& core = form->appearance.core;
        RECT size{0,0,core.px(430),core.px(315)};
        AdjustWindowRectExForDpi(&size,static_cast<DWORD>(GetWindowLongPtrW(dialog,GWL_STYLE)),FALSE,
                                 static_cast<DWORD>(GetWindowLongPtrW(dialog,GWL_EXSTYLE)),core.dpi());
        reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {size.right-size.left,size.bottom-size.top};
        return TRUE;
    }
    if (message == WM_DPICHANGED) {
        form->appearance.apply(dialog,HIWORD(wp));
        ui::apply_dpi_rect(dialog,*reinterpret_cast<const RECT*>(lp));
        fit_mailbox_dialog(dialog);
        layout_mailbox_dialog(dialog,form->appearance.core);
        return TRUE;
    }
    if (message == WM_NCDESTROY) {
        stop_mailbox_storage(dialog,*form);
        form->app.mailboxDialog = nullptr;
        return FALSE;
    }
    if (message == WM_TIMER && wp == mailboxStorageTimer) {
        if (!form->storage) return TRUE;
        const auto& scan = *form->storage;
        const auto completed = scan.completed.load(std::memory_order_acquire);
        if (completed == scan.entries.size()) KillTimer(dialog,mailboxStorageTimer);
        if (completed == form->displayedStorage) return TRUE;
        const auto list = GetDlgItem(dialog,IDC_MAILBOX_LIST);
        for (size_t i = form->displayedStorage; i < completed; ++i) {
            const auto& entry = scan.entries[i];
            auto status = mailbox_list_status(*form,form->paths[i],entry.availability);
            ListView_SetItemText(list,static_cast<int>(i),1,status.data());
            const auto& info = entry.info;
            if (!info) continue;
            auto diskSize = info->diskBytes ? mailbox_megabytes(*info->diskBytes) : L"—";
            auto reusable = mailbox_megabytes(info->reusableBytes);
            ListView_SetItemText(list,static_cast<int>(i),2,diskSize.data());
            ListView_SetItemText(list,static_cast<int>(i),3,reusable.data());
        }
        form->displayedStorage = completed;
        show_mailbox_selection(dialog,*form);
        return TRUE;
    }
    if (message == WM_DRAWITEM)
        return ui::draw_button(form->appearance.core,*reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    if (message == mailboxJobStatus) {
        SetDlgItemTextW(dialog,IDC_MAILBOX_STATUS,reinterpret_cast<const wchar_t*>(lp));
        show_mailbox_selection(dialog,*form);
        return TRUE;
    }
    if (message == WM_NOTIFY) {
        const auto& event = *reinterpret_cast<const NMHDR*>(lp);
        if (event.idFrom == IDC_MAILBOX_LIST && event.code == LVN_ITEMCHANGED) {
            const auto& change = *reinterpret_cast<const NMLISTVIEW*>(lp);
            if ((change.uOldState ^ change.uNewState) & LVIS_SELECTED) show_mailbox_selection(dialog,*form);
        }
        if (event.idFrom == IDC_MAILBOX_LIST && event.code == NM_DBLCLK &&
            IsWindowEnabled(GetDlgItem(dialog,IDC_MAILBOX_ACTIVATE)))
            SendMessageW(dialog,WM_COMMAND,IDC_MAILBOX_ACTIVATE,0);
        return FALSE;
    }
    if (message != WM_COMMAND) return FALSE;
    const auto id = LOWORD(wp);
    auto& a = form->app;
    try {
        if (id == IDCANCEL || id == IDOK) { EndDialog(dialog,IDCANCEL); return TRUE; }
        if (id == IDC_MAILBOX_REFRESH) {
            const auto selected = selected_mailbox(dialog,*form);
            fill_mailbox_list(dialog,*form,selected ? *selected : fs::path{});
            request_contact_scan(a);
        } else if (id == IDC_MAILBOX_ATTACH) {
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
            if (a.worker.joinable()) return TRUE;
            if (const auto path = selected_mailbox(dialog,*form)) {
                if (!same_store_path(a.database,*path)) open_mailbox_folder(a,*path,{});
                EndDialog(dialog,IDC_MAILBOX_ACTIVATE);
            }
        } else if (id == IDC_MAILBOX_READONLY) {
            const auto selection = selected_mailbox(dialog,*form);
            if (!selection || !IsWindowEnabled(GetDlgItem(dialog,IDC_MAILBOX_READONLY))) return TRUE;
            const auto path = *selection;
            const auto index = static_cast<int>(selection-form->paths.data());
            const bool readOnly = IsDlgButtonChecked(dialog,IDC_MAILBOX_READONLY) == BST_CHECKED;
            set_store_read_only(path,readOnly);
            if (readOnly && a.folderUnreadWorker.joinable() && same_store_path(path,a.folderUnreadPath)) {
                a.folderUnreadWorker.request_stop();
                queue_folder_unread(a,path);
            }
            if (same_store_path(path,a.database)) {
                try {
                    auto replacement = std::make_unique<Store>(path,true,250,Store::CacheUse::interactive);
                    show_mailbox(a,path,std::move(replacement),a.folder);
                } catch (...) {
                    set_store_read_only(path,!readOnly);
                    throw;
                }
            }
            refresh_file_history_sources(a);
            const auto availability = form->storage &&
                static_cast<size_t>(index) < form->storage->completed.load(std::memory_order_acquire)
                ? form->storage->entries[index].availability : MailboxAvailability::checking;
            auto status = mailbox_list_status(*form,path,availability);
            ListView_SetItemText(GetDlgItem(dialog,IDC_MAILBOX_LIST),index,1,status.data());
            show_mailbox_selection(dialog,*form);
            SetDlgItemTextW(dialog,IDC_MAILBOX_STATUS,readOnly ? L"읽기 전용으로 설정했습니다." : L"읽기 전용을 해제했습니다.");
        } else if (id == IDC_MAILBOX_SET_PRIMARY) {
            if (const auto path = selected_mailbox(dialog,*form); path && !a.worker.joinable() &&
                    IsWindowEnabled(GetDlgItem(dialog,IDC_MAILBOX_SET_PRIMARY))) {
                set_default_store_path(*path);
                refresh_file_history_sources(a);
                a.primaryDatabase = *path;
                a.rememberFolder = false;
                a.startupSelection.reset();
                refresh_folders(a,true);
                refresh_rows(a,a.previewId);
                fill_mailbox_list(dialog,*form,a.primaryDatabase);
                SetDlgItemTextW(dialog,IDC_MAILBOX_STATUS,L"기본 사서함을 변경했습니다.");
            }
        } else if (id == IDC_MAILBOX_CONVERT) {
            if (const auto path = selected_mailbox(dialog,*form); path && !a.worker.joinable() &&
                IsWindowEnabled(GetDlgItem(dialog,IDC_MAILBOX_CONVERT))) {
                begin_mailbox_conversion(*path,a.namedMailbox);
                a.closingForConversion = true;
                EndDialog(dialog,IDOK);
                PostMessageW(a.window,WM_CLOSE,0,0);
            }
        } else if (id == IDC_MAILBOX_COMPACT) {
            if (a.compactingMailbox) {
                a.worker.request_stop();
                SetDlgItemTextW(dialog,IDC_MAILBOX_STATUS,L"압축을 취소하는 중…");
                SetWindowTextW(a.status,L"압축을 취소하는 중…");
                show_mailbox_selection(dialog,*form);
                return TRUE;
            }
            const auto path = selected_mailbox(dialog,*form);
            if (!path || a.worker.joinable()) return TRUE;
            const auto source = *path;
            constexpr ui::SaveFormat types[]{{1,L"FW3 Mail 사서함",L"*.fw3mail",L"fw3mail"}};
            const ui::SaveDialogConfig config{types,appName,L"압축 사서함 사본 저장"};
            const auto suggested = source.stem().native() + L" (압축).fw3mail";
            ui::SaveSelection selection;
            const auto choice = ui::choose_save_file(dialog,config,source.parent_path(),suggested.c_str(),selection);
            if (FAILED(choice)) throw std::runtime_error("사서함 저장 대화상자를 열 수 없습니다.");
            if (choice == S_OK && !a.worker.joinable()) {
                const auto output = fs::absolute(selection.path).lexically_normal();
                if (_wcsicmp(output.extension().c_str(),L".fw3mail"))
                    throw std::runtime_error("압축 사본은 .fw3mail 확장자로 저장하세요.");
                if (fs::exists(output)) throw std::runtime_error("압축 사본은 새 파일 이름으로 저장하세요.");
                launch(a,L"사서함 압축을 준비하는 중…",[&a,source,output](std::stop_token stop) {
                    const auto storage = store_storage_info(source);
                    const auto before = storage.diskBytes.value_or(storage.databaseBytes);
                    compact_store_file(source,output,stop,[&a](CompactProgress progress) {
                        std::wstring text = L"압축 사본의 빈 페이지를 정리하는 중…";
                        if (progress.stage == CompactStage::copying) text = L"사서함 데이터를 복사하는 중…";
                        if (progress.stage == CompactStage::compressing) text = L"메일 원문을 무손실 압축하는 중…";
                        if (progress.stage == CompactStage::indexing) text = L"검색 인덱스를 작은 형식으로 바꾸는 중…";
                        if (progress.stage == CompactStage::publishing) text = L"압축 사서함 파일을 저장하는 중…";
                        if (progress.total > 0)
                            text += L" (" + std::to_wstring(static_cast<int>(100.0*progress.completed/progress.total)) + L"%)";
                        else if (progress.temporaryBytes > 0) {
                            const bool gigabytes = progress.temporaryBytes >= 1'000'000'000;
                            wchar_t written[48]{};
                            swprintf_s(written,L" · 임시 파일 %.2f %s 작성",
                                progress.temporaryBytes/(gigabytes ? 1'000'000'000.0 : 1'000'000.0),
                                gigabytes ? L"GB" : L"MB");
                            text += written;
                        }
                        else if (progress.completed > 0)
                            text += L" · " + std::to_wstring(progress.completed) + L"통 처리";
                        post_job_progress(a,std::move(text));
                    });
                    std::error_code error;
                    const auto bytes = fs::file_size(output,error);
                    JobResult result;
                    result.destinationDatabase = output;
                    if (error) result.status = L"압축 사본을 저장했습니다.";
                    else {
                        wchar_t size[90]{};
                        swprintf_s(size,L"압축 사본 저장 완료 · 디스크 사용량 %.1f → %.1f MB",
                            before / 1'000'000.0,bytes / 1'000'000.0);
                        result.status = size;
                    }
                    return result;
                });
                a.compactingMailbox = true;
                SetDlgItemTextW(dialog,IDC_MAILBOX_STATUS,L"사서함 압축을 준비하는 중…");
                show_mailbox_selection(dialog,*form);
            }
        } else if (id == IDC_MAILBOX_REPAIR) {
            if (const auto path = selected_mailbox(dialog,*form); path && !a.worker.joinable()) {
                const auto database = *path;
                launch(a,L"PST 폴더 구조 교정 중…",[database](std::stop_token) {
                    Store store(database,true,5000);
                    if (!store.normalize_pst_folders()) return JobResult{L"교정할 PST 폴더 구조가 없습니다."};
                    return JobResult{L"PST 폴더 구조를 교정했습니다.",initial_mailbox_folder(store)};
                });
                a.jobDatabase = database;
                SetDlgItemTextW(dialog,IDC_MAILBOX_STATUS,L"PST 폴더 구조 교정 중…");
                show_mailbox_selection(dialog,*form);
            }
        } else if (id == IDC_MAILBOX_UP || id == IDC_MAILBOX_DOWN) {
            const auto selected = selected_mailbox(dialog,*form);
            if (selected && !a.worker.joinable() && !a.namedMailbox) {
                const auto path = *selected;
                {
                    const MailboxSettingsLock lock;
                    auto paths = connected_store_paths();
                    const auto item = std::ranges::find_if(paths,[&](const auto& candidate) {
                        return same_store_path(candidate,path);
                    });
                    if (item == paths.end()) return TRUE;
                    const auto to = item - paths.begin() + (id == IDC_MAILBOX_UP ? -1 : 1);
                    if (item == paths.begin() || to < 1 || static_cast<size_t>(to) >= paths.size()) return TRUE;
                    std::iter_swap(item,paths.begin() + to);
                    save_connected_store_paths(paths);
                }
                refresh_file_history_sources(a);
                refresh_folders(a,true);
                fill_mailbox_list(dialog,*form,path);
            }
        } else if (id == IDC_MAILBOX_DELETE || id == IDC_MAILBOX_DETACH) {
            if (const auto path = selected_mailbox(dialog,*form); path && !a.worker.joinable() &&
                remove_mailbox(a,dialog,*path,id == IDC_MAILBOX_DELETE)) {
                fill_mailbox_list(dialog,*form);
                if (id == IDC_MAILBOX_DETACH) SetDlgItemTextW(dialog,IDC_MAILBOX_STATUS,L"사서함 연결을 해제했습니다.");
            }
        }
        else return FALSE;
    } catch (const std::exception& error) {
        if (id == IDC_MAILBOX_READONLY) show_mailbox_selection(dialog,*form);
        error_box(dialog,error);
    }
    return TRUE;
}

void settings_menu(App& a) {
    Menu menu;
    const auto servers = server_accounts();
    menu.add(manageStore,L"사서함 파일 관리…",a.worker.joinable() ? MF_GRAYED : 0);
    const bool writable = !a.store->is_read_only();
    menu.add(importMail,L"메일 가져오기…",a.worker.joinable() || !writable ? MF_GRAYED : 0);
    menu.add(scanData,L"메일 검색 인덱스 구축…",a.worker.joinable() || !writable ? MF_GRAYED : 0);
    menu.separator();
    if (!servers.empty() || !gmail_accounts().empty())
        menu.add(checkAccountConnection,L"계정 연결 상태…");
    menu.add(signIn, a.signingIn ? L"Google 연결 상태…" : L"Google로 로그인…",
        a.worker.joinable() && !a.signingIn ? MF_GRAYED : 0);
    menu.add(configureGoogle, L"Google OAuth 인증 정보 가져오기…", a.worker.joinable() ? MF_GRAYED : 0);
    if (gmail_can_restore_login_client())
        menu.add(restoreGoogleClient,L"Google 로그인 기본 설정 복원…",a.worker.joinable() ? MF_GRAYED : 0);
    menu.add(naverAccount, L"네이버 메일 연결…", a.worker.joinable() ? MF_GRAYED : 0);
    menu.add(serverAccount, L"IMAP / POP3 / SMTP 직접 설정…", a.worker.joinable() ? MF_GRAYED : 0);
    if (!servers.empty()) menu.add(editServerAccount,L"연결된 서버 계정 수정…",a.worker.joinable() ? MF_GRAYED : 0);
    menu.add(defaultSender, L"기본 발신 계정…", a.worker.joinable() ? MF_GRAYED : 0);
    menu.separator();
    menu.add(toggleNewMailSound,L"새 메일 알림음 재생",a.newMailSoundEnabled ? MF_CHECKED : 0);
    menu.separator();
    menu.add(themeLight, L"밝은 테마", a.theme == ui::Theme::light ? MF_CHECKED : 0);
    menu.add(themeDark, L"어두운 테마", a.theme == ui::Theme::dark ? MF_CHECKED : 0);
    if (!a.namedMailbox) {
        menu.separator();
        menu.add(exitApplication,L"앱 종료");
    }
    const auto selected = menu.show(a.window, a.button(settings), a.core,{
        {manageStore,ToolIcon::database},{importMail,ToolIcon::folder},
        {scanData,ToolIcon::search},
        {checkAccountConnection,ToolIcon::mailAccount},{signIn,ToolIcon::mailAccount},{configureGoogle,ToolIcon::files},
        {restoreGoogleClient,ToolIcon::refresh},
        {naverAccount,ToolIcon::mailInbox},{serverAccount,ToolIcon::hierarchy},{defaultSender,ToolIcon::mailSend},
        {editServerAccount,ToolIcon::edit},
        {themeLight,ToolIcon::theme},{themeDark,ToolIcon::theme},{exitApplication,ToolIcon::close}});
    switch (selected) {
    case exitApplication: PostMessageW(a.window,WM_COMMAND,exitApplication,0); break;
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
        launch(a,L"메일 검색 인덱스를 구축하는 중…", [database = a.database](std::stop_token stop) {
            try {
                Store store(database);
                const auto count = store.rebuild_search(stop);
                if (stop.stop_requested()) return JobResult{L"검색 인덱스 구축을 취소했습니다."};
                return JobResult{L"검색 데이터 구축 완료 · " + std::to_wstring(count) + L"개 메일"};
            } catch (const std::exception&) {
                if (stop.stop_requested()) return JobResult{L"검색 인덱스 구축을 취소했습니다."};
                throw;
            }
        },true);
        break;
    case signIn: sign_in(a); break;
    case configureGoogle:
        if (configure_google(a)) SetWindowTextW(a.status, L"Google OAuth 인증 정보를 저장했습니다.");
        break;
    case restoreGoogleClient:
        if (MessageBoxW(a.window,L"설치본에 포함된 Google 로그인 설정으로 복원할까요? 연결된 계정과 저장된 메일은 유지됩니다.",
                        L"Google 로그인 설정",MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES) {
            gmail_restore_login_client();
            SetWindowTextW(a.status,L"설치본 기본 Google 로그인 설정을 복원했습니다. 적용하려면 Google로 다시 로그인하세요.");
        }
        break;
    case naverAccount: setup_server(a,true); break;
    case serverAccount: setup_server(a,false); break;
    case checkAccountConnection: open_account_status(a,mail_accounts()); break;
    case editServerAccount: edit_server_account(a,servers); break;
    case defaultSender: choose_default_sender(a, a.button(settings)); break;
    case toggleNewMailSound:
        if (!ui::write_setting(appName,newMailSoundSetting,a.newMailSoundEnabled ? 0 : 1))
            throw std::runtime_error("새 메일 알림음 설정을 저장할 수 없습니다.");
        a.newMailSoundEnabled = !a.newMailSoundEnabled;
        break;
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
    const auto google = gmail_accounts();
    if (a.worker.joinable()) {
        menu.add(cancelJob,L"작업 취소");
    } else {
        menu.add(syncAccount,L"최근 메일 동기화");
        menu.add(syncAll,L"폴더의 모든 메일 동기화");
        if (!google.empty()) menu.add(syncGmailAll,L"Gmail 전체 폴더 동기화");
    }
    const auto accounts = mail_accounts();
    if (!accounts.empty()) menu.add(checkAccountConnection,L"계정 연결 상태…");
    if (!a.namedMailbox) {
        menu.separator();
        menu.add(toggleAutoReceive,L"받은 편지함 자동 확인",a.autoReceiveEnabled ? MF_CHECKED : 0);
    }
    switch (menu.show(a.window,a.button(refresh),a.core,{{syncAccount,ToolIcon::refresh},
                         {syncAll,ToolIcon::archive},{syncGmailAll,ToolIcon::mailAccount},
                         {checkAccountConnection,ToolIcon::mailAccount},{cancelJob,ToolIcon::stop}})) {
    case syncAccount: sync(a,true); break;
    case syncAll: sync(a,true,0); break;
    case syncGmailAll: sync_all_google(a); break;
    case checkAccountConnection: open_account_status(a,accounts); break;
    case cancelJob:
        a.worker.request_stop();
        SetWindowTextW(a.status,L"작업을 취소하는 중…");
        break;
    case toggleAutoReceive:
        if (!ui::write_setting(appName,L"AutoReceive",a.autoReceiveEnabled ? 0 : 1))
            throw std::runtime_error("자동 확인 설정을 저장할 수 없습니다.");
        a.autoReceiveEnabled = !a.autoReceiveEnabled;
        schedule_receive(a,1000);
        if (!a.autoReceiveEnabled) {
            stop_gmail_receivers(a);
            if (a.autoReceiveRunning) a.worker.request_stop();
            update_folder_status(a);
        }
        break;
    }
}

void update_search_scope(App& a) {
    std::wstring caption = a.searchWholeMailbox ? L"사서함" : L"폴더";
    std::wstring hint = a.searchWholeMailbox ? L"현재 사서함 전체" : L"현재 폴더";
    if (a.searchField != SearchField::all) {
        const auto label = a.searchField == SearchField::sender ? L"보낸 사람" : L"받는 사람";
        caption.append(L" · ").append(label);
        hint.append(L" · ").append(label);
    }
    hint += L" 검색";
    SetWindowTextW(a.searchScope,caption.c_str());
    ui::update_tooltip(a.searchScope,hint.c_str());
    SendMessageW(a.search,EM_SETCUEBANNER,FALSE,reinterpret_cast<LPARAM>(hint.c_str()));
}

void create_main_controls(App& a) {
    a.navigationBar = ui::create_pane_divider(a.window,a.core,ui::DividerDirection::vertical);
    a.readingBar = ui::create_pane_divider(a.window,a.core,ui::DividerDirection::vertical);
    a.additionalBar = ui::create_pane_divider(a.window,a.core,ui::DividerDirection::horizontal);
    if (!a.navigationBar || !a.readingBar || !a.additionalBar) throw std::runtime_error("Could not create pane dividers");
    for (size_t i = 0; i < std::size(tools); ++i) {
        const auto& tool = tools[i];
        a.buttons[i] = child(a.window, WC_BUTTONW, tool.name, WS_TABSTOP, tool.command);
        ui::add_tooltip(a.buttons[i],tool.command == replyAll ? L"전체 회신 (Ctrl+Shift+R)" : tool.name);
    }
    a.search = child(a.window, WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL, searchField);
    a.searchScope = child(a.window,WC_BUTTONW,L"검색 범위",WS_TABSTOP,searchScopeMenu);
    ui::add_tooltip(a.searchScope,L"검색 범위");
    const auto field = ui::read_setting(appName,L"SearchField",0);
    if (field <= static_cast<DWORD>(SearchField::recipients)) a.searchField = static_cast<SearchField>(field);
    a.searchWholeMailbox = ui::read_setting(appName,L"SearchWholeMailbox",0) != 0;
    update_search_scope(a);
    a.folders = child(a.window, WC_TREEVIEWW, L"메일함", WS_TABSTOP | TVS_HASBUTTONS | TVS_LINESATROOT |
                      TVS_FULLROWSELECT | TVS_SHOWSELALWAYS | TVS_NOHSCROLL | TVS_EDITLABELS, foldersView);
    a.additionalHeader = child(a.window,WC_BUTTONW,L"추가 메일함",WS_TABSTOP,toggleAdditional);
    ui::add_tooltip(a.additionalHeader,L"추가 메일함 펼치기 또는 접기");
    a.additionalFolders = child(a.window,WC_TREEVIEWW,L"추가 메일함",WS_TABSTOP | TVS_HASBUTTONS | TVS_LINESATROOT |
                               TVS_FULLROWSELECT | TVS_SHOWSELALWAYS | TVS_NOHSCROLL | TVS_EDITLABELS,additionalFoldersView);
    a.allFilter = child(a.window,WC_BUTTONW,L"전체",WS_TABSTOP,showAll);
    a.unreadFilter = child(a.window,WC_BUTTONW,L"읽지 않음",WS_TABSTOP,showUnread);
    a.dateOrder = child(a.window,WC_BUTTONW,L"날짜",WS_TABSTOP,sortMessages);
    a.direction = child(a.window,WC_BUTTONW,L"최신 메일부터",WS_TABSTOP,sortDirection);
    ui::add_tooltip(a.allFilter,L"현재 폴더의 모든 메일");
    ui::add_tooltip(a.unreadFilter,L"읽지 않은 메일만 표시");
    ui::add_tooltip(a.dateOrder,L"날짜 정렬");
    ui::add_tooltip(a.direction,L"최신 메일부터");
    a.ascending = ui::read_setting(appName,L"MailDateAscending",0) != 0;
    a.order = static_cast<SummaryOrder>(std::min<DWORD>(ui::read_setting(appName,L"MailSortOrder",0),
        static_cast<DWORD>(SummaryOrder::subject)));
    a.list = a.messageList.create(a.window,a.core,listView,[&a](int index) -> const MessageListRow* {
        const auto* item = a.view_row(index);
        return item ? &item->display : nullptr;
    });
    if (!a.list) throw std::runtime_error("메일 목록을 열 수 없습니다.");
}

void create(App& a) {
    external_images::resume_saves();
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
    a.expandMetadata = child(a.window,WC_BUTTONW,L"주소 정보 펼치기",WS_TABSTOP,toggleRecipients);
    ui::add_tooltip(a.expandMetadata,L"보낸 사람, 받는 사람, 참조 보기");
    a.openSelected = child(a.window, WC_BUTTONW, L"메일 열기", WS_TABSTOP, openMessage);
    a.readingReply = child(a.window,WC_BUTTONW,L"메일 회신",WS_TABSTOP,previewReply);
    a.readingReplyAll = child(a.window,WC_BUTTONW,L"전체 회신",WS_TABSTOP,replyAll);
    a.readingForward = child(a.window,WC_BUTTONW,L"메일 전달",WS_TABSTOP,previewForward);
    a.attachmentFiles = child(a.window,WC_LISTBOXW,L"첨부 파일",
        WS_TABSTOP | WS_HSCROLL | LBS_MULTICOLUMN | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_HASSTRINGS | LBS_OWNERDRAWFIXED,
        attachmentList);
    a.saveSelectedAttachment = child(a.window,WC_BUTTONW,L"첨부 파일 저장",WS_TABSTOP,saveAttachment);
    ui::add_tooltip(a.saveSelectedAttachment,L"첨부 파일 저장");
    a.readingFormat = child(a.window,WC_BUTTONW,L"원본 HTML 보기",WS_TABSTOP,toggleReadingFormat);
    a.externalImages = child(a.window,WC_BUTTONW,L"외부 이미지 표시",WS_TABSTOP,externalImageMenu);
    ui::add_tooltip(a.openSelected,L"별도 창에서 메일 읽기");
    ui::add_tooltip(a.readingReply,L"회신 작성");
    ui::add_tooltip(a.readingReplyAll,L"전체 회신 (Ctrl+Shift+R)");
    ui::add_tooltip(a.readingForward,L"전달 작성");
    a.previewCover = child(a.window,WC_STATICW,L"",SS_NOPREFIX);
    SetWindowSubclass(a.previewCover,preview_cover_proc,1,reinterpret_cast<DWORD_PTR>(&a));
    a.body = child(a.window,MSFTEDIT_CLASS,L"",WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL |
                   ES_READONLY | ES_DISABLENOSCROLL,previewBody);
    SendMessageW(a.body,EM_SETEVENTMASK,0,ENM_LINK);
    SendMessageW(a.body,EM_SETEDITSTYLE,SES_NOFOCUSLINKNOTIFY,SES_NOFOCUSLINKNOTIFY);
    hide_reading_caret(a.body);
    SetWindowSubclass(a.body,reading_text_proc,1,reinterpret_cast<DWORD_PTR>(&a));
    a.status = child(a.window, WC_STATICW, L"", SS_NOPREFIX | SS_ENDELLIPSIS | SS_CENTERIMAGE);
    if (a.reader) {
        auto& find = a.readerFind;
        find.field = child(a.window,WC_EDITW,L"",WS_TABSTOP | ES_AUTOHSCROLL,readerFindEdit);
        SendMessageW(find.field,EM_SETLIMITTEXT,256,0);
        SendMessageW(find.field,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"본문에서 찾기"));
        find.status = child(a.window,WC_STATICW,L"",SS_NOPREFIX | SS_ENDELLIPSIS | SS_CENTERIMAGE);
        find.previous = child(a.window,WC_BUTTONW,L"이전 결과",WS_TABSTOP,readerFindPrevious);
        find.next = child(a.window,WC_BUTTONW,L"다음 결과",WS_TABSTOP,readerFindNext);
        find.close = child(a.window,WC_BUTTONW,L"본문 찾기 닫기",WS_TABSTOP,readerFindClose);
        ui::add_tooltip(find.previous,L"이전 결과 (Shift+Enter)");
        ui::add_tooltip(find.next,L"다음 결과 (Enter)");
        ui::add_tooltip(find.close,L"본문 찾기 닫기 (Esc)");
        appearance(a,GetDpiForWindow(a.window));
        selection(a);
        return;
    }
    a.cacheStatus = child(a.window,WC_STATICW,L"",SS_OWNERDRAW);
    a.clockStatus = child(a.window,WC_STATICW,L"",SS_NOPREFIX | SS_CENTERIMAGE | SS_RIGHT);
    a.undoButton = child(a.window,WC_BUTTONW,L"실행 취소",WS_TABSTOP,undoTrash);
    ShowWindow(a.undoButton,SW_HIDE);
    ui::add_tooltip(a.undoButton,L"휴지통 이동 실행 취소 (Ctrl+Z)");
    a.preferredLeft = static_cast<int>(std::clamp(ui::read_setting(appName,L"NavigationWidth",190),128ul,4000ul));
    a.preferredAdditionalHeight = static_cast<int>(std::min(ui::read_setting(appName,L"AdditionalMailboxHeight",0),8000ul));
    a.preferredRight = static_cast<int>(std::clamp(ui::read_setting(appName,L"ReadingWidth",450),224ul,7000ul));
    a.preferredSearch = static_cast<int>(std::clamp(ui::read_setting(appName,L"SearchWidth",166),116ul,640ul));
    a.toolbar.attach(a.window, a.core, L"FW3 MailClient\\Toolbar");
    appearance(a, GetDpiForWindow(a.window));
    if (!SetWindowSubclass(a.folders,folder_drag_proc,1,reinterpret_cast<DWORD_PTR>(&a)) ||
        !SetWindowSubclass(a.additionalFolders,folder_drag_proc,1,reinterpret_cast<DWORD_PTR>(&a)))
        throw std::runtime_error("폴더 끌어 놓기를 초기화할 수 없습니다.");
    a.hiddenWebFolders = read_hidden_web_folders();
    const bool normalized = a.store->has_normalized_pst_folders();
    bool restored = false;
    if (!a.namedMailbox) {
        auto saved = read_folder_tree_state();
        if (saved.active && same_store_path(saved.savedPrimary,a.primaryDatabase) && !saved.active->second.empty() &&
            !web_folder_hidden(a.hiddenWebFolders,saved.active->second)) {
            if (same_store_path(saved.active->first,a.database)) {
                if ((normalized || visible_folder(saved.active->second)) && a.store->has_folder(saved.active->second)) {
                    a.folder = std::move(saved.active->second);
                    restored = true;
                }
            } else a.startupSelection = std::move(saved.active);
        }
    }
    if (!restored && (normalized || !a.store->has_folder(a.folder))) a.folder = initial_mailbox_folder(*a.store);
    a.normalizedPst = normalized;
    if (a.startupSelection) SetWindowTextW(a.status,L"마지막으로 열었던 폴더를 불러오는 중…");
    else refresh_rows(a);
    update_status_indicators(a);
    SetTimer(a.window,statusTimer,1000,nullptr);
    a.newMailSoundEnabled = ui::read_setting(appName,newMailSoundSetting,1) != 0;
    a.autoReceiveEnabled = !a.namedMailbox && ui::read_setting(appName,L"AutoReceive",1) != 0;
    schedule_receive(a,1000);
    request_contact_scan(a,500);
    start_connected_folders(a);
}
void focus_mail_search(App& a) {
    a.enterSearchResults = false;
    SetFocus(a.search);
    SendMessageW(a.search,EM_SETSEL,0,-1);
}

void focus_mail_pane(App& a,bool backwards,bool fromHtml = false) {
    enum Pane { search, primaryFolders, additionalFolders, messages, reading, paneCount };
    const auto focus = GetFocus();
    const HWND panes[]{a.search,a.folders,a.additionalFolders,a.list,a.body};
    const HWND readingControls[]{a.body,a.metadata,a.openSelected,a.readingReply,a.readingReplyAll,a.readingForward,
        a.expandMetadata,a.attachmentFiles,a.saveSelectedAttachment,a.readingFormat,a.externalImages};
    int current = backwards ? search : reading;
    if (focus == a.search || focus == a.searchScope) current = search;
    else if (focus == a.folders || (focus && IsChild(a.folders,focus))) current = primaryFolders;
    else if (focus == a.additionalFolders || (focus && IsChild(a.additionalFolders,focus))) current = additionalFolders;
    else if (focus == a.list || focus == a.allFilter || focus == a.unreadFilter ||
             focus == a.dateOrder || focus == a.direction) current = messages;
    if (fromHtml || std::ranges::find(readingControls,focus) != std::end(readingControls)) current = reading;
    for (int step = 1; step < paneCount; ++step) {
        const auto next = (current + paneCount + (backwards ? -step : step)) % paneCount;
        if (next == reading && a.htmlVisible && a.htmlPreview.focus()) return;
        if (IsWindowVisible(panes[next]) && IsWindowEnabled(panes[next])) {
            SetFocus(panes[next]);
            return;
        }
    }
}

LRESULT command(App& a, int id, int notification) {
    if (a.closeAfterLocalMessageState || a.closeAfterPreviewReads) return 0;
    if (a.pendingMailboxOpen) {
        switch (id) {
        case replyMail: case replyAll: case forwardMail: case sendDraft: case openMessage: case openReadWindow:
        case previewReply: case previewForward: case messageMenu: return 0;
        }
    }
    switch (id) {
    case toggleAdditional:
        a.additionalOpen = !a.additionalOpen;
        style_additional_header(a);
        layout_folder_trees(a);
        if (!a.namedMailbox) SetTimer(a.window,folderStateTimer,450,nullptr);
        break;
    case refresh: sync_menu(a); break;
    case syncAccount: sync(a, false); break;
    case settings: settings_menu(a); break;
    case focusSearch:
        if (a.reader) show_reader_find(a,true);
        else focus_mail_search(a);
        break;
    case readerFindNext: case readerFindPrevious:
        if (a.readerFind.open) find_in_reader(a,id == readerFindPrevious);
        else if (a.reader) show_reader_find(a,true);
        break;
    case readerFindClose:
        show_reader_find(a,false);
        break;
    case readerFindEdit:
        if (notification == EN_CHANGE) SetTimer(a.window,readerFindTimer,120,nullptr);
        if (notification == EN_SETFOCUS || notification == EN_KILLFOCUS)
            InvalidateRect(a.window,&a.readerFind.input,FALSE);
        break;
    case nextPane: case previousPane: if (!a.reader) focus_mail_pane(a,id == previousPane); break;
    case searchScopeMenu: {
        constexpr int folderScope = 1, mailboxScope = 2, allFields = 3, senderOnly = 4, recipientsOnly = 5;
        Menu menu;
        menu.add(folderScope,L"현재 폴더",a.searchWholeMailbox ? 0 : MF_CHECKED);
        menu.add(mailboxScope,L"현재 사서함 전체",a.searchWholeMailbox ? MF_CHECKED : 0);
        menu.separator();
        menu.add(allFields,L"전체 항목",a.searchField == SearchField::all ? MF_CHECKED : 0);
        menu.add(senderOnly,L"보낸 사람",a.searchField == SearchField::sender ? MF_CHECKED : 0);
        menu.add(recipientsOnly,L"받는 사람",a.searchField == SearchField::recipients ? MF_CHECKED : 0);
        const auto selected = menu.show(a.window,a.searchScope,a.core);
        const auto oldField = a.searchField;
        const auto oldScope = a.searchWholeMailbox;
        switch (selected) {
        case folderScope: a.searchWholeMailbox = false; break;
        case mailboxScope: a.searchWholeMailbox = true; break;
        case allFields: a.searchField = SearchField::all; break;
        case senderOnly: a.searchField = SearchField::sender; break;
        case recipientsOnly: a.searchField = SearchField::recipients; break;
        }
        if (oldField != a.searchField || oldScope != a.searchWholeMailbox) {
            ui::write_setting(appName,L"SearchWholeMailbox",a.searchWholeMailbox ? 1 : 0);
            ui::write_setting(appName,L"SearchField",static_cast<DWORD>(a.searchField));
            update_search_scope(a);
            if (oldField != a.searchField) layout(a);
            if (GetWindowTextLengthW(a.search)) {
                KillTimer(a.window,searchTimer);
                refresh_rows(a);
            }
        }
        break;
    }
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
        menu.add(sortSubject,L"제목",a.order == SummaryOrder::subject ? MF_CHECKED : 0);
        const auto selected = menu.show(a.window,a.dateOrder,a.core,
            {{sortDate,ToolIcon::clock},{sortSender,ToolIcon::mailSend},{sortRecipient,ToolIcon::mailAccount}});
        if (selected >= sortDate && selected <= sortSubject && a.order != static_cast<SummaryOrder>(selected - sortDate)) {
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
    case naverAccount: setup_server(a,true); break;
    case serverAccount: setup_server(a,false); break;
    case previewReply: open_document(a,replyMail); break;
    case previewForward: open_document(a,forwardMail); break;
    case attachmentList: if (notification == LBN_DBLCLK) use_attachment(a,true); break;
    case saveAttachment: attachment_save_menu(a); break;
    case saveAllAttachments: save_all_attachments(a); break;
    case addressBook:
        ui::open_address_book(a.window,a.theme,a.addressBookDialog);
        ui::update_address_book(a.addressBookDialog,a.contactsCaching);
        break;
    case undoTrash: undo_trash(a); break;
    case fileHistory: file_history_window(a); break;
    case composeMail: case replyMail: case replyAll: case forwardMail: case openMessage: case openReadWindow: open_document(a,id); break;
    case sendDraft: send_draft(a); break;
    case messageMenu: message_menu(a); break;
    case externalImageMenu: external_image_options(a); break;
    case toggleReadingFormat: toggle_reading_format(a); break;
    case toggleRecipients:
        if (!a.previewId) break;
        expand_recipients(a,!a.recipientsExpanded);
        request_mail_addresses(a);
        render_mail_addresses(a);
        layout_reading(a);
        if (!a.recipientsExpanded) {
            SendMessageW(a.metadata,EM_SETSEL,0,0);
            SendMessageW(a.metadata,EM_SCROLLCARET,0,0);
        }
        break;
    case searchField:
        if (notification == EN_CHANGE) {
            a.enterSearchResults = false;
            a.startupSelection.reset();
            cancel_search(a);
            const auto length = GetWindowTextLengthW(a.search);
            const auto previous = std::exchange(a.searchInputLength,length);
            // Clearing restores the browse view. Backspace often revisits a cached query.
            const UINT delay = !length ? 10 : length < previous ? 45 : 160;
            if (!SetTimer(a.window,searchTimer,delay,nullptr)) refresh_rows(a);
        }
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
    const auto tree = header->hwndFrom;
    const bool folderTree = tree == a.folders || tree == a.additionalFolders;
    if (folderTree && header->code == NM_CUSTOMDRAW) {
        auto& draw = *reinterpret_cast<NMTVCUSTOMDRAW*>(lp);
        const bool dropPreview = tree == a.folderDragTree && !IsRectEmpty(&a.folderDropPreview);
        if (dropPreview && draw.nmcd.dwDrawStage == CDDS_POSTPAINT) {
            ui::draw_tree_drop_preview(a.core,draw.nmcd.hdc,tree,a.folderDropPreview,
                                       a.folderDragLabel.c_str(),a.folderDragIcon);
            return CDRF_DODEFAULT;
        }
        auto style = ui::TreeRowStyle::normal;
        auto insert = ui::TreeInsertMark::none;
        const FolderNode* caption = nullptr;
        auto warning = ToolIcon::none;
        if (draw.nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
            const auto node = reinterpret_cast<HTREEITEM>(draw.nmcd.dwItemSpec);
            if (tree == a.folderDragTree && node == a.folderInsertMark)
                insert = a.folderInsertAfter ? ui::TreeInsertMark::after : ui::TreeInsertMark::before;
            if (tree == a.folders && node == a.primaryHeading)
                style = ui::TreeRowStyle::heading;
            else if (tree == a.additionalFolders && !TreeView_GetParent(tree,node) &&
                    TreeView_GetPrevSibling(tree,node))
                style = ui::TreeRowStyle::dividerAbove;
            const auto index = draw.nmcd.lItemlParam;
            if (index > 0 && static_cast<size_t>(index) <= a.treeFolders.size()) {
                const auto& key = a.treeFolders[index - 1];
                if (tree == a.folders && a.issue_for(key.second) != ConnectionIssue::none) warning = ToolIcon::warning;
                const auto found = a.folderItems.find(key);
                if (found != a.folderItems.end() && found->second.item == node && found->second.unread)
                    caption = &found->second;
            }
        }
        auto result = ui::draw_tree_selection(a.core,draw,style,caption ? caption->label.c_str() : nullptr,
                                              caption ? caption->unreadText.c_str() : nullptr,insert,warning);
        if (dropPreview && draw.nmcd.dwDrawStage == CDDS_PREPAINT) result |= CDRF_NOTIFYPOSTPAINT;
        return result;
    }
    if (folderTree && header->code == TVN_ITEMEXPANDEDW && !a.loading) {
        SendMessageW(a.window,folderExpansionChanged,0,0);
    }
    if (folderTree && header->code == TVN_SELCHANGEDW) {
        const auto* change = reinterpret_cast<const NMTREEVIEWW*>(lp);
        if (!a.loading && change->itemNew.hItem)
            TreeView_SelectItem(tree == a.folders ? a.additionalFolders : a.folders,nullptr);
        return 0;
    }
    if (folderTree) {
        if (header->code == NM_RCLICK) {
            const auto position = GetMessagePos();
            return folder_context(a,tree,{GET_X_LPARAM(position),GET_Y_LPARAM(position)});
        }
        if (header->code == TVN_KEYDOWN && !a.worker.joinable() && !a.closeAfterPreviewReads) {
            const auto key = reinterpret_cast<const NMTVKEYDOWN*>(lp)->wVKey;
            if (key == VK_RETURN && activate_folder_node(a,tree,TreeView_GetSelection(tree))) return TRUE;
            if (key == VK_ESCAPE && !a.draggedFolder.first.empty()) {
                cancel_folder_drag(a);
                return TRUE;
            }
            if (key == VK_F2 || key == VK_DELETE) {
                const auto target = tree_folder(a,tree,TreeView_GetSelection(tree));
                if (key == VK_F2 && can_rename_mailbox(a,target)) {
                    rename_mailbox_label(a,target.first);
                    return TRUE;
                }
                if (!is_google_store(a,target.first) &&
                    is_managed_mailbox_folder(target.second,!same_store_path(target.first,a.primaryDatabase))) {
                    if (key == VK_F2) manage_local_folder(a,target,true);
                    else delete_local_folder(a,target);
                    return TRUE;
                }
            }
        }
        if (header->code == NM_SETFOCUS || header->code == NM_KILLFOCUS) {
            const auto selected = TreeView_GetSelection(tree);
            RECT row{};
            if (selected && TreeView_GetItemRect(tree,selected,&row,FALSE)) InvalidateRect(tree,&row,FALSE);
        }
        const auto pst_database = [&](HTREEITEM node) -> const fs::path* {
            if (!node) return nullptr;
            for (const auto& mailbox : a.mailboxFolders) {
                if (mailbox.normalizedPst) continue;
                const auto root = a.folderItems.find({mailbox.path,std::string(pstRoot)});
                if (root != a.folderItems.end() && root->second.tree == tree && root->second.item == node) return &mailbox.path;
            }
            return nullptr;
        };
        if (header->code == NM_DBLCLK) {
            const auto mouse = GetMessagePos();
            TVHITTESTINFO hit{{GET_X_LPARAM(mouse),GET_Y_LPARAM(mouse)}};
            ScreenToClient(tree,&hit.pt);
            const auto node = ui::hit_test_tree(tree,hit);
            if ((hit.flags & (TVHT_ONITEMICON | TVHT_ONITEMLABEL | TVHT_ONITEMRIGHT)) &&
                activate_folder_node(a,tree,node)) return TRUE;
            if ((hit.flags & (TVHT_ONITEMICON | TVHT_ONITEMLABEL)) && pst_database(node)) {
                TreeView_EditLabel(tree,node);
                return TRUE;
            }
        }
        if (header->code == TVN_BEGINLABELEDITW) {
            const auto& edit = reinterpret_cast<const NMTVDISPINFOW*>(lp)->item;
            if (!pst_database(edit.hItem)) return TRUE;
            SendMessageW(TreeView_GetEditControl(tree),EM_SETLIMITTEXT,pstLabelLimit,0);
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
    SetWindowTextW(a.status,L"메일 작성 창에서 저장한 초안입니다.");
}
std::wstring named_mailbox_title(const fs::path& database) {
    return std::wstring(appName) + L" — " + database.filename().native();
}

bool forward_draft(const fs::path& database, std::wstring_view id) {
    auto packet = std::wstring(id) + L'\n' + database.native();
    COPYDATASTRUCT data{draftHandoff, static_cast<DWORD>(packet.size()*sizeof(wchar_t)), packet.data()};
    const auto send = [&](HWND target) {
        DWORD_PTR accepted{};
        return target && SendMessageTimeoutW(target,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&data),
            SMTO_ABORTIFHUNG | SMTO_BLOCK,1000,&accepted) && accepted;
    };
    if (send(FindWindowW(mainClass,appName))) return true;
    const auto namedTitle = named_mailbox_title(database);
    for (HWND target{}; (target = FindWindowExW(nullptr,target,mainClass,namedTitle.c_str()));)
        if (send(target)) return true;
    return false;
}

ResizeTarget resize_target(const App& a, POINT point) {
    if (a.reader) return ResizeTarget::none;
    const auto grip = ui::toolbar_field_resize_grip(a.core,a.toolbar.item(fieldGroup,0));
    return PtInRect(&grip,point) ? ResizeTarget::search : ResizeTarget::none;
}
int& preferred_size(App& a, ResizeTarget target) {
    if (target == ResizeTarget::navigation) return a.preferredLeft;
    if (target == ResizeTarget::reading) return a.preferredRight;
    if (target == ResizeTarget::additional) return a.preferredAdditionalHeight;
    return a.preferredSearch;
}
bool begin_resize(App& a,POINT point) {
    if (resize_target(a,point) != ResizeTarget::search || !a.horizontalDrag.begin(a.window,point.x)) return false;
    a.resizing = ResizeTarget::search;
    a.resizeOriginal = a.preferredSearch;
    a.resizeStart = a.displayedSearch;
    SetCursor(LoadCursorW(nullptr,IDC_SIZEWE));
    return true;
}
void drag_resize(App& a,int delta) {
    if (a.resizing == ResizeTarget::additional) {
        const auto row = a.core.dip(TreeView_GetItemHeight(a.additionalFolders));
        const auto available = a.core.dip(a.statusArea.top-a.navigationHeader.bottom);
        const auto primaryMinimum = a.core.dip(2*TreeView_GetItemHeight(a.folders));
        const auto maximum = std::max(row,available-primaryMinimum);
        const auto height = delta ? std::clamp(a.resizeStart-delta,std::min(2*row,maximum),maximum) : a.resizeOriginal;
        if (a.preferredAdditionalHeight != height) {
            a.preferredAdditionalHeight = height;
            layout_folder_trees(a);
        }
        return;
    }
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
    auto& current = preferred_size(a,a.resizing);
    if (current != desired) {
        current = desired;
        layout(a,a.resizing != ResizeTarget::search);
    }
}
void finish_resize(App& a, bool save) {
    const auto target = a.resizing;
    if (target == ResizeTarget::none) return;
    const auto bar = target == ResizeTarget::navigation ? a.navigationBar :
                     target == ResizeTarget::reading ? a.readingBar :
                     target == ResizeTarget::additional ? a.additionalBar : nullptr;
    if (bar && GetCapture() == bar) {
        SendMessageW(bar,WM_CANCELMODE,0,0);
        return;
    }
    auto& value = preferred_size(a,target);
    if (save) {
        const auto key = target == ResizeTarget::navigation ? L"NavigationWidth" :
            target == ResizeTarget::reading ? L"ReadingWidth" :
            target == ResizeTarget::additional ? L"AdditionalMailboxHeight" : L"SearchWidth";
        if (value != a.resizeOriginal) ui::write_setting(appName,key,static_cast<DWORD>(value));
    } else if (value != a.resizeOriginal) {
        value = a.resizeOriginal;
        if (target == ResizeTarget::additional) layout_folder_trees(a);
        else layout(a,target != ResizeTarget::search);
    }
    a.resizing = ResizeTarget::none;
    a.horizontalDrag.end();
}

void check_mailbox_view(App& a) {
    if (a.folderRelocationRunning || (a.startupFolders && a.mailboxFolders.empty())) return;
    if (a.pendingMailboxOpen) {
        a.viewCheckPending = true;
        return;
    }
    if (!a.worker.joinable() && !a.activeLocalMessageState && !a.activePreviewRead &&
        a.store->is_read_only() != store_is_read_only(a.database)) {
        auto replacement = std::make_unique<Store>(a.database,true,250,Store::CacheUse::interactive);
        show_mailbox(a,a.database,std::move(replacement),a.folder);
        return;
    }
    const bool settingUp = a.viewRevisionSetupPending;
    if (settingUp) {
        a.viewRevisionSetupPending = !a.store->try_enable_view_revision();
        if (a.viewRevisionSetupPending) {
            a.viewCheckPending = true;
            return;
        }
    }
    const auto version = a.store->try_view_revision();
    a.viewCheckPending = !version && !a.store->is_read_only();
    if (!version) return;
    const auto currentPrimary = a.namedMailbox ? a.primaryDatabase : default_store_path();
    const bool changedPrimary = !same_store_path(currentPrimary,a.primaryDatabase);
    if (a.startupSelection && !changedPrimary) return;
    if (!changedPrimary && !settingUp && a.version == *version) return;
    if (changedPrimary) {
        a.startupSelection.reset();
        a.primaryDatabase = currentPrimary;
        a.rememberFolder = false;
    }
    const bool folderRemoved = !a.folder.empty() && !a.store->has_folder(a.folder);
    if (folderRemoved) {
        auto parent = a.folder;
        while (true) {
            const auto separator = parent.rfind('/');
            if (separator == std::string::npos) {
                parent = initial_mailbox_folder(*a.store);
                break;
            }
            parent.resize(separator);
            if (a.store->has_folder(parent)) break;
        }
        a.folder = std::move(parent);
        if (!a.namedMailbox) SetTimer(a.window,folderStateTimer,450,nullptr);
    }
    refresh_folders(a,changedPrimary,false,{},nullptr,{},folderRemoved);
    queue_folder_unread(a,a.database);
    if (changedPrimary || folderRemoved) refresh_rows(a);
    else queue_background_rows(a);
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
        if (a->taskbarCreated && message == a->taskbarCreated && a->trayInstalled) {
            a->trayInstalled = false;
            if (!add_tray_icon(*a) && !IsWindowVisible(window)) restore_mail_window(window);
            return 0;
        }
        switch (message) {
        case WM_CREATE: create(*a); return 0;
        case trayEvent:
            if (!a->trayInstalled || a->exitRequested || a->closingForConversion) return 0;
            switch (LOWORD(lp)) {
            case NIN_SELECT: case NIN_KEYSELECT: case WM_LBUTTONUP:
                restore_mail_window(window);
                break;
            case WM_CONTEXTMENU: case WM_RBUTTONUP: {
                POINT point{GET_X_LPARAM(wp),GET_Y_LPARAM(wp)};
                if (!a->trayVersionFour || (point.x == -1 && point.y == -1)) GetCursorPos(&point);
                tray_menu(*a,point);
                break;
            }
            }
            return 0;
        case WM_SIZE: case ui::toolbar_rows_changed: layout(*a); return 0;
        case WM_DPICHANGED:
            cancel_folder_drag(*a);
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
            if (a->resizing == ResizeTarget::search || (LOWORD(lp) == HTCLIENT && GetCursorPos(&point)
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
        case folderDragPress: {
            const auto tree = reinterpret_cast<HWND>(wp);
            TVHITTESTINFO hit{{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)}};
            const auto node = ui::hit_test_tree(tree,hit);
            if (a->worker.joinable() || a->closeAfterPreviewReads) return 0;
            if (!(hit.flags & (TVHT_ONITEM | TVHT_ONITEMRIGHT))) return 0;
            auto source = tree_folder(*a,tree,node);
            if (!additional_mailbox_root(*a,tree,node,source) &&
                (!orderable_folder(source) || store_is_read_only(source.first))) return 0;
            SetCapture(window);
            if (GetCapture() == window) {
                wchar_t label[4097]{};
                TVITEMW item{};
                item.mask = TVIF_TEXT | TVIF_SELECTEDIMAGE;
                item.hItem = node;
                item.pszText = label;
                item.cchTextMax = static_cast<int>(std::size(label));
                a->folderDragIcon = TreeView_GetItem(tree,&item) ? item.iSelectedImage : -1;
                a->folderDragLabel = label;
                a->folderDragWidth = ui::tree_drop_preview_width(a->core,tree,label,a->folderDragIcon);
                a->folderDragTree = tree;
                a->draggedFolder = std::move(source);
                a->folderDragOrigin = hit.pt;
                return TRUE;
            }
            return 0;
        }
        case folderLayoutChanged:
            a->folderLayoutQueued = false;
            layout_folder_trees(*a);
            if (!a->namedMailbox) SetTimer(window,folderStateTimer,450,nullptr);
            return 0;
        case folderExpansionChanged:
            if (!a->loading && !a->folderLayoutQueued)
                a->folderLayoutQueued = PostMessageW(window,folderLayoutChanged,0,0) != FALSE;
            return 0;
        case WM_MOUSEMOVE:
            if (!a->draggedFolder.first.empty()) {
                POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
                MapWindowPoints(window,a->folderDragTree,&point,1);
                if (a->folderDragOrigin) {
                    const auto origin = *a->folderDragOrigin;
                    if (std::abs(point.x - origin.x) < GetSystemMetricsForDpi(SM_CXDRAG,a->core.dpi()) &&
                        std::abs(point.y - origin.y) < GetSystemMetricsForDpi(SM_CYDRAG,a->core.dpi())) return 0;
                    a->folderDragOrigin.reset();
                    SetTimer(window,folderDragTimer,120,nullptr);
                }
                update_folder_drag(*a,point);
                return 0;
            }
            if (a->resizing == ResizeTarget::search) {
                drag_resize(*a,a->horizontalDrag.delta(a->core,GET_X_LPARAM(lp)));
                return 0;
            }
            break;
        case WM_LBUTTONUP:
            if (!a->draggedFolder.first.empty()) {
                if (a->folderDragOrigin) {
                    const auto tree = a->folderDragTree;
                    const auto source = a->folderItems.find(a->draggedFolder);
                    const auto node = source == a->folderItems.end() ? nullptr : source->second.item;
                    const bool select = additional_mailbox_root(*a,tree,node,a->draggedFolder);
                    cancel_folder_drag(*a);
                    if (select) {
                        SetFocus(tree);
                        TreeView_SelectItem(tree,node);
                    }
                    return 0;
                }
                POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
                MapWindowPoints(window,a->folderDragTree,&point,1);
                move_dragged_folder(*a,point);
                return 0;
            }
            if (a->resizing == ResizeTarget::search) {
                drag_resize(*a,a->horizontalDrag.delta(a->core,GET_X_LPARAM(lp)));
                finish_resize(*a,true);
                return 0;
            }
            break;
        case WM_CAPTURECHANGED: case WM_CANCELMODE:
            cancel_folder_drag(*a);
            finish_resize(*a,false);
            break;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            const auto dc = BeginPaint(window, &ps);
            const auto& c = a->core;
            RECT r{};
            GetClientRect(window, &r);
            ui::fill(dc, ps.rcPaint, c.colors().canvas);
            if (a->previewId) {
                ui::fill(dc, a->readingArea, ui::documentPaper);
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
            ui::paint_status_bar(dc,a->statusArea,c);
            r.bottom = c.px(a->toolbarHeight);
            ui::paint_toolbar(dc, r, c, {});
            a->toolbar.paint(dc);
            const auto field = a->toolbar.item(fieldGroup, 0);
            if (!IsRectEmpty(&field)) {
                ui::paint_toolbar_field(dc, field, c, GetFocus() == a->search, true);
                ui::paint_toolbar_field_resize_grip(dc,ui::toolbar_field_resize_grip(c,field),c);
            }
            if (a->readerFind.open) {
                ui::paint_toolbar(dc,a->readerFind.bar,c,{});
                ui::paint_toolbar_field(dc,a->readerFind.input,c,GetFocus() == a->readerFind.field,true);
            }
            EndPaint(window, &ps);
            return 0;
        }
        case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: {
            const auto dc = reinterpret_cast<HDC>(wp);
            const auto control = reinterpret_cast<HWND>(lp);
            if (control == a->search || control == a->readerFind.field)
                return reinterpret_cast<LRESULT>(ui::toolbar_edit_colors(a->core, dc, control));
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
            if (control == a->status || control == a->cacheStatus || control == a->clockStatus)
                return reinterpret_cast<LRESULT>(ui::status_bar_colors(a->core,dc));
            SetTextColor(dc, a->core.colors().text);
            SetBkColor(dc, a->core.colors().surface);
            return reinterpret_cast<LRESULT>(a->core.surface_brush());
        }
        case WM_COMMAND:
            if (LOWORD(wp) == trayOpen) {
                if (!a->exitRequested && !a->closingForConversion) restore_mail_window(window);
                return 0;
            }
            if (LOWORD(wp) == exitApplication) {
                if (!a->reader && IsWindowEnabled(window)) {
                    a->exitRequested = true;
                    PostMessageW(window,WM_CLOSE,0,0);
                }
                return 0;
            }
            return command(*a,LOWORD(wp),HIWORD(wp));
        case htmlShortcut:
            if (a->htmlVisible) {
                const auto shortcut = static_cast<PreviewShortcut>(wp);
                if (a->reader) {
                    if (shortcut == PreviewShortcut::search) show_reader_find(*a,true);
                    else if (shortcut == PreviewShortcut::closeFind) show_reader_find(*a,false);
                    else if (shortcut == PreviewShortcut::findNext || shortcut == PreviewShortcut::findPrevious)
                        find_in_reader(*a,shortcut == PreviewShortcut::findPrevious);
                } else if (shortcut == PreviewShortcut::search) focus_mail_search(*a);
                else if (shortcut == PreviewShortcut::nextPane || shortcut == PreviewShortcut::previousPane)
                    focus_mail_pane(*a,shortcut == PreviewShortcut::previousPane,true);
            }
            return 0;
        case htmlFrameReady: a->htmlPreview.present(wp); return 0;
        case htmlCopyMenuRequested: a->htmlPreview.show_copy_menu(a->paper); return 0;
        case WM_CONTEXTMENU:
            if (reinterpret_cast<HWND>(wp) == a->attachmentFiles) {
                attachment_menu(*a,lp);
                return 0;
            }
            if (const auto tree = reinterpret_cast<HWND>(wp); tree == a->folders || tree == a->additionalFolders) {
                if (lp == -1) (void)folder_context(*a,tree,{},true);
                else (void)folder_context(*a,tree,{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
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
            if (LOWORD(wp) != WA_INACTIVE && a->status && !a->reader) check_mailbox_view(*a);
            return DefWindowProcW(window,message,wp,lp);
        case WM_ACTIVATEAPP:
            if (wp && !a->reader)
                for (const auto& mailbox : a->mailboxFolders) queue_folder_unread(*a,mailbox.path);
            return DefWindowProcW(window,message,wp,lp);
        case WM_COPYDATA: {
            if (a->reader) return FALSE;
            const auto* data = reinterpret_cast<const COPYDATASTRUCT*>(lp);
            if (!data || !data->lpData || !data->cbData || data->cbData > 65536 ||
                data->cbData % sizeof(wchar_t)) return FALSE;
            std::wstring_view payload(static_cast<const wchar_t*>(data->lpData),data->cbData/sizeof(wchar_t));
            if (data->dwData == trayHandoff) {
                if (a->namedMailbox || !a->trayInstalled || a->exitRequested || a->closingForConversion ||
                    payload != data_directory().native()) return FALSE;
                restore_mail_window(window);
                return TRUE;
            }
            if (data->dwData != draftHandoff) return FALSE;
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
            restore_mail_window(window);
            return TRUE;
        }
        case WM_NOTIFY:
            if (lp && reinterpret_cast<const NMHDR*>(lp)->code == ui::pane_resize) {
                const auto& event = *reinterpret_cast<const ui::PaneResize*>(lp);
                if (event.phase == ui::PaneDrag::begin) {
                    const bool left = event.header.hwndFrom == a->navigationBar;
                    const bool bottom = event.header.hwndFrom == a->additionalBar;
                    a->resizing = bottom ? ResizeTarget::additional : left ? ResizeTarget::navigation : ResizeTarget::reading;
                    a->resizeOriginal = preferred_size(*a,a->resizing);
                    a->resizeStart = bottom ? a->displayedAdditionalHeight : left ? a->displayedLeft : a->displayedRight;
                } else if (event.phase == ui::PaneDrag::cancel) finish_resize(*a,false);
                else {
                    drag_resize(*a,event.delta);
                    if (event.phase == ui::PaneDrag::commit) finish_resize(*a,true);
                }
                return 0;
            }
            return notify(*a, lp);
        case searchDone: finish_search(*a); return 0;
        case mailboxOpenDone: finish_mailbox_open(*a); return 0;
        case folderUnreadDone: finish_folder_unread(*a); return 0;
        case previewReadDone: finish_preview_read(*a); return 0;
        case previewReadQueued: start_preview_read(*a); return 0;
        case localMessageStateDone: finish_local_message_state(*a); return 0;
        case gmailInboxChanged: finish_gmail_receive(*a); return 0;
        case accountCheckDone:
            if (a->accountCheckWorker.joinable()) a->accountCheckWorker.join();
            if (!a->activeCheck.empty()) {
                const auto account = std::exchange(a->activeCheck,{});
                const auto issue = a->accountCheckResult.issue();
                const auto cooldown = issue == ConnectionIssue::limited ? 300000ULL : 5000ULL;
                a->lastChecks[account] = {a->accountCheckResult,now_date(),GetTickCount64()+cooldown};
                InvalidateRect(a->folders,nullptr,FALSE);
                update_folder_status(*a);
                next_account_check(*a);
            }
            return 0;
        case htmlImageReady: a->htmlPreview.finish_image_requests(); return 0;
        case quoteToggle:
            if (a->previewId && a->previewId == static_cast<Id>(lp) && a->preview.toggle(wp))
                render_preview(*a,true);
            return 0;
        case messageListAction:
            if (a->closeAfterPreviewReads && wp != static_cast<WPARAM>(MessageListAction::selection) &&
                wp != static_cast<WPARAM>(MessageListAction::dragCancel)) return 0;
            switch (static_cast<MessageListAction>(wp)) {
            case MessageListAction::selection:
                a->startupSelection.reset();
                selection(*a);
                if (a->keptReadPreview != a->previewId) a->keptReadPreview = 0;
                if (a->backgroundRowsPending) queue_background_rows(*a);
                break;
            case MessageListAction::open: open_document(*a,openMessage); break;
            case MessageListAction::trash: run_action(*a,"trash"); break;
            case MessageListAction::flag:
                if (const auto* row = a->selected()) run_action(*a,"flag",!a->displayed_flagged(*row));
                break;
            case MessageListAction::markRead: run_action(*a,"unread",false); break;
            case MessageListAction::markUnread: run_action(*a,"unread",true); break;
            case MessageListAction::previewClick: mark_preview_clicked(*a); break;
            case MessageListAction::dragStart: return begin_mail_drag(*a);
            case MessageListAction::dragMove: update_mail_drag(*a,{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)}); break;
            case MessageListAction::dragDrop: drop_mail_selection(*a,{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)}); break;
            case MessageListAction::dragCancel: cancel_mail_drag(*a); break;
            case MessageListAction::contextMenu: {
                const POINT where{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
                message_menu(*a,&where);
                break;
            }
            }
            return 0;
        case WM_TIMER:
            if (wp == mailDragTimer) {
                POINT point{};
                if (GetCursorPos(&point)) update_mail_drag(*a,point,true);
                return 0;
            }
            if (wp == conversionReadCloseTimer) {
                KillTimer(window,conversionReadCloseTimer);
                if (a->closeAfterPreviewReads) PostMessageW(window,WM_CLOSE,0,0);
                return 0;
            }
            if (wp == jobStatusTimer) {
                KillTimer(window,jobStatusTimer);
                a->undoTrash.reset();
                update_trash_undo(*a);
                const auto notice = std::exchange(a->jobStatus,{});
                if (!notice.empty() && window_text(a->status) == notice) update_folder_status(*a);
                return 0;
            }
            if (wp == startupFoldersTimer) {
                finish_connected_folders(*a);
                return 0;
            }
            if (wp == autoReceiveTimer) {
                KillTimer(window,autoReceiveTimer);
                receive_automatically(*a);
                return 0;
            }
            if (wp == folderStateTimer) {
                KillTimer(window,folderStateTimer);
                save_folder_tree_state(*a);
                return 0;
            }
            if (wp == folderDragTimer) {
                POINT point{};
                if (!a->draggedFolder.first.empty() && GetCursorPos(&point) && ScreenToClient(a->folderDragTree,&point))
                    update_folder_drag(*a,point,true);
                return 0;
            }
            if (wp == statusTimer) {
                start_preview_read(*a);
                start_local_message_state(*a);
                finish_waiting_folder_change(*a);
                const auto now = GetTickCount64();
                if (!a->worker.joinable() && now - a->cacheAdjustedAt >= 30000) {
                    a->store->adjust_cache(Store::CacheUse::interactive);
                    a->cacheAdjustedAt = now;
                }
                if (a->viewCheckPending) check_mailbox_view(*a);
                if (a->previewRevisionPending && !a->previewPreparing) selection(*a,true);
                update_status_indicators(*a);
                return 0;
            }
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
            if (wp == capturePreviewTimer) {
                KillTimer(window,capturePreviewTimer);
                if (a->htmlVisible) a->htmlPreview.capture(a->previewImages.html);
                return 0;
            }
            if (wp == previewLoadTimer) {
                if (KillTimer(window,previewLoadTimer) && a->previewPreparing && !a->htmlRequested)
                    start_preview_images(*a);
                return 0;
            }
            if (wp == searchTimer) {
                if (KillTimer(window,searchTimer)) refresh_rows(*a);
                return 0;
            }
            if (wp == backgroundRowsTimer) {
                KillTimer(window,backgroundRowsTimer);
                if (a->backgroundRowsPending && a->messageList.selection_count() <= 1) {
                    if (a->searchWorker.joinable() || GetCapture() == a->list) queue_background_rows(*a);
                    else refresh_rows(*a,0,{},true,true);
                }
                return 0;
            }
            if (wp == readerFindTimer) {
                KillTimer(window,readerFindTimer);
                find_in_reader(*a,false);
                return 0;
            }
            if (wp == folderUnreadTimer) {
                KillTimer(window,folderUnreadTimer);
                start_folder_unread(*a);
                return 0;
            }
            break;
        case attachmentsReady: {
            std::optional<App::AttachmentBatch> batch;
            {
                std::lock_guard lock(a->previewAttachmentsMutex);
                batch.swap(a->receivedAttachments);
            }
            if (batch && a->previewId && batch->sequence == a->previewSequence &&
                a->store->try_content_revision(a->previewId) == batch->contentRevision)
                show_preview_attachments(*a,std::move(batch->files),batch->contentRevision);
            return 0;
        }
        case addressesReady:
            if (a->addressesWorker.joinable()) a->addressesWorker.join();
            if (a->addressesSequence == a->previewSequence) {
                a->mailAddresses = std::move(a->receivedAddresses);
                a->addressesFailed = !a->mailAddresses;
                if (a->recipientsExpanded) {
                    render_mail_addresses(*a);
                    layout_reading(*a);
                }
            } else request_mail_addresses(*a);
            return 0;
        case selectionCommands:
            if (wp) {
                if (!a->headerFrame.take(wp)) return 0;
                // Never leave the previous message on screen for a slow
                // renderer. Only a parsed replacement may finish the handoff.
                if (!a->htmlPreview.awaiting_presentation() &&
                    (a->pendingSubject || a->previewPartyPending || a->previewDatePending ||
                     (a->previewPreparing && !a->htmlRequested)))
                    layout_reading(*a);
                // Allow another ready frame in the same batch to reveal the
                // document before EnableWindow repaints the reply controls.
                if (a->htmlRequested && !IsWindowEnabled(a->openSelected) &&
                    PostMessageW(window,selectionCommands,0,0)) return 0;
            }
            enable_commands(*a);
            return 0;
        case imagesDone: {
            App::PreviewResult result;
            {
                const std::lock_guard lock(a->imageMutex);
                if (!a->imageResult) return 0;
                result = std::move(*a->imageResult);
                a->imageResult.reset();
                a->imageCancel.reset();
            }
            if (a->previewId && result.sequence == a->previewSequence) {
                a->previewContentRevision = result.revision;
                if (!result.failed && preview_content_changed(*a)) {
                    request_preview_images(*a);
                    layout_reading(*a);
                    return 0;
                }
                a->previewSource = std::move(result.source);
                const bool textView = std::exchange(a->loadingTextImages,false);
                if (!textView) {
                    a->previewImageKey = std::move(result.imageKey);
                    a->previewImagePermission = result.permission;
                    a->previewImages.html = std::move(result.assets.html);
                }
                a->previewImages.deferredTextImages = result.assets.deferredTextImages;
                a->preview = std::move(result.text);
                show_preview_attachments(*a,std::move(result.assets.attachments),a->previewContentRevision);
                a->previewImages.items = std::move(result.assets.items);
                a->previewImages.locations = std::move(result.assets.locations);
                a->previewImages.colors = std::move(result.assets.colors);
                a->previewImages.body = std::move(result.assets.body);
                a->previewImages.notice = std::move(result.assets.notice);
                if (!textView && !a->previewImages.html.body.empty()) {
                    const auto sender = a->previewImages.html.externalImages ?
                        external_image_sender(a->selected()) : std::wstring{};
                    const bool allowed = a->previewImages.html.externalImages &&
                        a->previewImagePermission != external_images::Permission::block &&
                        (a->previewImagePermission == external_images::Permission::allow || (!sender.empty() &&
                            ui::read_setting(appName,external_image_setting(sender).c_str(),0) != 0));
                    a->externalImagesAllowed = allowed;
                    a->organizedHtml = !a->previewImages.html.organizedBody.empty();
                    show_html_preview(*a,allowed);
                } else {
                    a->previewPreparing = false;
                    a->htmlPreview.clear();
                    layout_reading(*a);
                    if (result.failed && a->previewSource.empty())
                        SetWindowTextW(a->body,L"본문을 불러오지 못했습니다.");
                    else render_preview(*a,false);
                    if (a->readerFind.open) SetTimer(a->window,readerFindTimer,1,nullptr);
                }
            }
            if (a->imagePending) start_preview_images(*a);
            return 0;
        }
        case contactsStarted:
            a->contactsCaching = true;
            ui::update_address_book(a->addressBookDialog,true);
            update_cache_status(*a);
            return 0;
        case separateGoogleMailboxes:
            separate_google_mailboxes(*a);
            return 0;
        case contactsDone:
            if (a->contactsWorker.joinable()) a->contactsWorker.join();
            a->contactsCaching = false;
            ui::update_address_book(a->addressBookDialog,false,
                a->contactsProcessed.load(std::memory_order_relaxed) != 0);
            a->contactsRetry = wp != 0;
            update_cache_status(*a);
            request_contact_scan(*a,a->contactsRequested ? 250 : a->contactsRetry ? 15000 : 60000);
            return 0;
        case googleLoginProgress:
            if (a->signingIn && !a->worker.get_stop_token().stop_requested()) {
                switch (static_cast<GmailLoginStage>(wp)) {
                case GmailLoginStage::awaitingConsent:
                    set_google_connection(*a,L"브라우저에서 Google 로그인",
                        L"브라우저에서 Gmail 메일 접근에 동의하세요. 브라우저를 닫았다면 여기서 취소할 수 있습니다.",true);
                    break;
                case GmailLoginStage::checkingAccount:
                    set_google_connection(*a,L"Gmail 계정 확인 중",
                        L"Google에서 받은 권한으로 Gmail에 연결하고 있습니다.",true);
                    break;
                case GmailLoginStage::syncingMail:
                    set_google_connection(*a,L"Gmail 동기화 중",
                        L"Google 계정이 연결되었습니다. 모든 Gmail 폴더를 불러오고 있습니다.",true);
                    break;
                }
            }
            return 0;
        case googleFoldersReady:
            if (a->worker.joinable() && !a->worker.get_stop_token().stop_requested()) refresh_folders(*a,true);
            return 0;
        case mailSyncProgress: {
            std::wstring status;
            {
                const std::lock_guard lock(a->syncStatusMutex);
                status.swap(a->pendingSyncStatus);
                a->syncStatusPosted = false;
            }
            if (!status.empty() && a->worker.joinable() && !a->worker.get_stop_token().stop_requested()) {
                SetWindowTextW(a->status,status.c_str());
                if (a->signingIn) set_google_connection(*a,L"Gmail 동기화 중",status.c_str(),true);
                if (a->compactingMailbox && a->mailboxDialog)
                    SendMessageW(a->mailboxDialog,mailboxJobStatus,0,reinterpret_cast<LPARAM>(status.c_str()));
            }
            return 0;
        }
        case jobDone: {
            if (a->worker.joinable()) a->worker.join();
            bool connectionChanged = false;
            if (const auto& account = a->result.reconnectedAccount; !account.empty()) {
                connectionChanged |= a->issue_for(account) != ConnectionIssue::none;
                if (a->checkedAccount == account || a->activeCheck == account) DestroyWindow(a->googleDialog);
                a->lastChecks.erase(account);
                a->notifiedAccounts.erase(account);
                a->inboxErrors.erase(account);
                if (const auto receiver = a->gmailReceivers.find(account); receiver != a->gmailReceivers.end()) {
                    retire_gmail_receiver(receiver->second);
                    a->gmailReceivers.erase(receiver);
                    a->gmailReceiveProgress.erase(account);
                    if (a->inboxUpdates) {
                        const std::lock_guard guard(a->inboxUpdates->mutex);
                        a->inboxUpdates->pending.erase(account);
                    }
                }
                if (!a->signingIn) schedule_receive(*a,1000);
            }
            for (const auto& [account,issue] : a->result.syncResults) {
                if (a->autoReceiveRunning) {
                    if (issue == ConnectionIssue::none) {
                        a->lastInboxSync[account] = now_date();
                        a->inboxErrors.erase(account);
                    } else a->inboxErrors[account] = issue;
                }
                connectionChanged |= record_sync(*a,account,issue);
                if (a->autoReceiveRunning) notify_sign_in_required(*a,account,issue,false);
            }
            a->result.syncResults.clear();
            if (!a->autoReceiveRunning && !a->accountCheckWorker.joinable() && !a->checkedAccount.empty()) show_account_status(*a);
            if (connectionChanged) InvalidateRect(a->folders,nullptr,FALSE);
            if (std::exchange(a->folderRelocationRunning,false)) {
                if (std::exchange(a->closeAfterFolderRelocation,false)) PostMessageW(window,WM_CLOSE,0,0);
                finish_folder_relocation(*a);
                start_local_message_state(*a);
                return 0;
            }
            start_local_message_state(*a);
            if (!a->previewReads.empty() && !a->previewReadWorker.joinable())
                PostMessageW(window,previewReadQueued,0,0);
            if (const auto preparing = std::exchange(a->preparingDraft,std::nullopt)) {
                auto result = std::exchange(a->result,{});
                const auto database = a->jobDatabase;
                enable_commands(*a);
                update_folder_status(*a);
                if (*preparing == a->previewSequence && same_store_path(database,a->database)) {
                    if (result.draftReview) confirm_draft_send(*a,std::move(*result.draftReview),database);
                    else if (!result.status.empty()) show_job_status(*a,result.status);
                }
                return 0;
            }
            if (a->reader) {
                if (a->result.readerUnread) a->reader->unread = *a->result.readerUnread;
                if (!a->result.status.empty() || window_text(a->status) == readerMarkingStatus)
                    show_job_status(*a,a->result.status);
                a->result = {};
                return 0;
            }
            if (std::exchange(a->compactingMailbox,false)) {
                auto result = std::exchange(a->result,{});
                enable_commands(*a);
                show_job_status(*a,result.status);
                if (const auto dialog = a->mailboxDialog) {
                    SendMessageW(dialog,mailboxJobStatus,0,reinterpret_cast<LPARAM>(result.status.c_str()));
                    if (!result.destinationDatabase.empty() && IsWindowEnabled(dialog)) {
                        const auto prompt = result.status + L"\r\n" + result.destinationDatabase.native() +
                            L"\r\n\r\n압축 사본을 별도 창에서 열까요?";
                        if (MessageBoxW(dialog,prompt.c_str(),L"사서함 압축",MB_YESNO | MB_DEFBUTTON2 | MB_ICONINFORMATION) == IDYES) {
                            const std::wstring args[]{L"--store",result.destinationDatabase.native()};
                            if (!fw3::app::launch(fw3::app::executable(),args))
                                throw std::runtime_error("압축 사본 창을 열 수 없습니다.");
                        }
                    }
                }
                return 0;
            }
            if (std::exchange(a->autoReceiveRunning,false)) {
                if (!a->accountCheckWorker.joinable() && !a->checkedAccount.empty()) show_account_status(*a);
                auto result = std::move(a->result);
                schedule_receive(*a,result.receiveFailed ? receiveRetry : receiveInterval);
                enable_commands(*a);
                if (result.reloadConnected) refresh_folders(*a,true);
                for (const auto& path : result.receivedMailboxes) queue_folder_unread(*a,path);
                if (a->autoReceiveEnabled)
                    for (const auto& [database,account,count] : result.newMail) notify_new_mail(*a,database,account,count);
                const auto version = a->store->try_view_revision();
                if (!version) a->viewCheckPending = true;
                else if (a->version != *version) {
                    if (!result.reloadConnected) refresh_folders(*a);
                    queue_background_rows(*a);
                }
                show_job_status(*a,result.status);
                return 0;
            }
            a->store->adjust_cache(Store::CacheUse::interactive);
            a->cacheAdjustedAt = GetTickCount64();
            a->searchCaching = false;
            update_cache_status(*a);
            auto result = std::move(a->result);
            if (a->jobDatabase.empty()) {
                for (const auto& mailbox : a->mailboxFolders) queue_folder_unread(*a,mailbox.path);
            } else queue_folder_unread(*a,a->jobDatabase);
            if (!result.destinationDatabase.empty()) queue_folder_unread(*a,result.destinationDatabase);
            const bool signedIn = a->signingIn;
            if (signedIn || result.reloadConnected) refresh_file_history_sources(*a);
            if (signedIn) {
                a->signingIn = false;
                schedule_receive(*a,1000);
                set_google_connection(*a,L"Google 계정 연결",result.status.c_str(),false);
            }
            if (!result.deletedFolder.empty() && a->folder != result.deletedFolder &&
                    !a->folder.starts_with(result.deletedFolder + "/"))
                result.folder.clear();
            if (!result.syncOriginFolder.empty() && a->folder != result.syncOriginFolder)
                result.folder.clear();
            const bool currentJob = same_store_path(a->jobDatabase,a->database);
            const auto& destination = result.destinationDatabase.empty() ? a->jobDatabase : result.destinationDatabase;
            const bool differentDestination = !same_store_path(destination,a->database);
            if (signedIn || differentDestination || !currentJob || result.reloadConnected) refresh_folders(*a,true);
            if (currentJob && !result.folder.empty()) {
                if (differentDestination) open_mailbox_folder(*a,destination,result.folder);
                if (!differentDestination || result.id) load_folder(*a,result.folder,result.id);
            } else {
                if (a->jobDatabase.empty() && !a->folderItems.contains({a->database,a->folder})) {
                    const auto migrated = std::ranges::find_if(a->mailboxFolders,[&](const auto& mailbox) {
                        return !mailbox.googleAccount.empty() && a->folderItems.contains({mailbox.path,a->folder}) &&
                            std::ranges::any_of(mailbox.migratedSources,[&](const auto& source) {
                                return same_store_path(source,a->database);
                            });
                    });
                    if (migrated != a->mailboxFolders.end()) {
                        const auto database = migrated->path;
                        const auto folder = a->folder;
                        open_mailbox_folder(*a,database,folder);
                    }
                }
                if (!signedIn && !differentDestination && currentJob && !result.reloadConnected) refresh_folders(*a);
                refresh_rows(*a,0,currentJob ? std::move(result.actionFocus) : ActionFocus{});
            }
            a->undoTrash = std::move(result.undoTrash);
            for (const auto& [database,account,count] : result.newMail) notify_new_mail(*a,database,account,count);
            show_job_status(*a,result.status);
            if (a->mailboxDialog) SendMessageW(a->mailboxDialog,mailboxJobStatus,0,
                                              reinterpret_cast<LPARAM>(result.status.c_str()));
            request_contact_scan(*a);
            return 0;
        }
        case WM_CLOSE:
            if (!a->reader && !a->namedMailbox && !a->exitRequested && !a->closingForConversion) {
                if (!a->taskbarCreated) a->taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
                if (add_tray_icon(*a)) {
                    if (IsWindowVisible(window)) {
                        save_folder_tree_state(*a);
                        ShowWindow(window,SW_HIDE);
                    }
                    return 0;
                }
                a->exitRequested = true;
            }
            a->afterLocalMessageStates = {};
            if (a->folderRelocationRunning) {
                a->closeAfterFolderRelocation = true;
                a->worker.request_stop();
                SetWindowTextW(a->status,L"폴더 작업을 마치고 닫는 중…");
                return 0;
            }
            if (a->activeLocalMessageState || !a->localMessageStates.empty()) {
                a->closeAfterLocalMessageState = true;
                if (a->worker.joinable()) a->worker.request_stop();
                start_local_message_state(*a);
                SetWindowTextW(a->status,L"메일 상태를 저장하고 닫는 중…");
                return 0;
            }
            a->closeAfterLocalMessageState = false;
            if (std::exchange(a->closeAfterPreviewReads,false)) {
                // A second close explicitly abandons the remaining server changes.
                KillTimer(window,conversionReadCloseTimer);
                a->previewReads.clear();
            } else if (a->activePreviewRead || !a->previewReads.empty()) {
                a->closeAfterPreviewReads = true;
                if (a->worker.joinable()) a->worker.request_stop();
                if (a->closingForConversion) SetTimer(window,conversionReadCloseTimer,5000,nullptr);
                start_preview_read(*a);
                update_folder_status(*a);
                return 0;
            }
            save_folder_tree_state(*a);
            cancel_search(*a);
            if (a->mailboxOpenWorker.joinable()) a->mailboxOpenWorker.request_stop();
            if (a->folderUnreadWorker.joinable()) a->folderUnreadWorker.request_stop();
            if (a->worker.joinable()) a->worker.request_stop();
            if (a->previewReadWorker.joinable()) a->previewReadWorker.request_stop();
            if (a->contactsWorker.joinable()) a->contactsWorker.request_stop();
            if (a->historyProcess) {
                const auto history = find_file_history_window(a->historyProcess);
                if (history && (a->exitRequested || a->closingForConversion || !IsWindowVisible(history)))
                    PostMessageW(history,WM_CLOSE,0,0);
            }
            DestroyWindow(window);
            return 0;
        case WM_ENDSESSION:
            if (wp) {
                remove_tray_icon(*a);
                save_folder_tree_state(*a);
            }
            return 0;
        case WM_DESTROY:
            remove_tray_icon(*a);
            stop_gmail_receivers(*a);
            a->accountCheckWorker.request_stop();
            a->receiveToasts.clear();
            if (a->addressBookDialog) DestroyWindow(a->addressBookDialog);
            cancel_startup_folders(*a);
            a->htmlPreview.close();
            PostQuitMessage(0);
            return 0;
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
        INITCOMMONCONTROLSEX controls{sizeof(controls),
            ICC_LISTVIEW_CLASSES | ICC_TREEVIEW_CLASSES | ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS};
        InitCommonControlsEx(&controls);
        int argc{};
        const auto commandLine = std::unique_ptr<wchar_t*, decltype(&LocalFree)>(
            CommandLineToArgvW(GetCommandLineW(), &argc), LocalFree);
        if (!commandLine) throw std::runtime_error("Could not read the command line");
        const auto command = argc > 1 ? std::wstring_view(commandLine.get()[1]) : std::wstring_view{};
        if (command == L"--convert-mailbox") {
            if (argc != 5) throw std::invalid_argument("Expected a mailbox, the parent process handle and restart mode");
            const auto parent = reinterpret_cast<HANDLE>(std::stoull(commandLine.get()[3]));
            DWORD flags{};
            if (!parent || !GetHandleInformation(parent,&flags) || !(flags & HANDLE_FLAG_INHERIT))
                throw std::invalid_argument("Expected the inherited mail process handle");
            const auto result = run_mailbox_conversion(commandLine.get()[2],parent,
                std::wstring_view(commandLine.get()[4]) == L"named");
            if (SUCCEEDED(co)) OleUninitialize();
            return result;
        }
        if (command == L"--mail") {
            if (FAILED(co)) throw std::runtime_error("메일 작성 기능을 초기화할 수 없습니다.");
            INITCOMMONCONTROLSEX editorControls{sizeof(editorControls),ICC_STANDARD_CLASSES | ICC_TAB_CLASSES};
            InitCommonControlsEx(&editorControls);
            const auto result = docedit::run_mail_document(instance,
                std::span(commandLine.get()+2,static_cast<size_t>(argc-2)),show);
            OleUninitialize();
            return result;
        }
        if (command == L"--file-history" || command == L"--connected-file-history") {
            const bool includeConnected = command == L"--connected-file-history";
            std::vector<fs::path> stores;
            for (int i = 2; i < argc; ++i) stores.push_back(fs::absolute(commandLine.get()[i]));
            if (stores.empty() && !includeConnected) stores.push_back(default_store_path());
            run_file_history(ui::read_theme(appName),std::move(stores),file_history_action,includeConnected);
            if (SUCCEEDED(co)) OleUninitialize();
            return 0;
        }
        if (argc == 1 && reopen_hidden_mail_window()) {
            if (SUCCEEDED(co)) OleUninitialize();
            return 0;
        }
        WNDCLASSEXW cls{sizeof(cls)};
        cls.lpfnWndProc = window_proc; cls.hInstance = instance; cls.lpszClassName = mainClass;
        cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        cls.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(101));
        cls.hIconSm = static_cast<HICON>(LoadImageW(instance,MAKEINTRESOURCEW(101),IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON),GetSystemMetrics(SM_CYSMICON),LR_SHARED));
        if (!RegisterClassExW(&cls)) throw std::runtime_error("Could not register the mail window");
        cls.lpszClassName = readerClass;
        if (!RegisterClassExW(&cls)) throw std::runtime_error("Could not register the mail reader");
        int operand = 1;
        fs::path database;
        if (argc >= 3 && std::wstring_view(commandLine.get()[1]) == L"--store") {
            database = fs::absolute(commandLine.get()[2]);
            operand = 3;
        }
        if (database.empty()) database = default_store_path();
        Id draftId{}, readId{};
        std::string readerFolder;
        std::unique_ptr<void,decltype(&CloseHandle)> pinnedArchive(nullptr,CloseHandle);
        const auto readerOption = argc > operand ? std::wstring_view(commandLine.get()[operand]) : std::wstring_view{};
        const bool markRead = readerOption == L"--read-and-mark";
        if (readerOption == L"--read" || markRead) {
            if (argc == operand + 4 && std::wstring_view(commandLine.get()[operand+2]) == L"--archive-handle") {
                const auto handle = reinterpret_cast<HANDLE>(std::stoull(commandLine.get()[operand+3]));
                DWORD flags{};
                if (!handle || !GetHandleInformation(handle,&flags) || !(flags & HANDLE_FLAG_INHERIT))
                    throw std::runtime_error("Invalid inherited mailbox handle");
                pinnedArchive.reset(handle);
                const auto identity = archive_identity(handle);
                if (!identity || archive_identity(database) != identity)
                    throw std::runtime_error("사서함 파일이 변경되었습니다. 파일 이력을 새로 고치세요.");
                SetHandleInformation(handle,HANDLE_FLAG_INHERIT,0);
            } else if (argc == operand + 3) readerFolder = utf8(commandLine.get()[operand+2]);
            else if (argc != operand + 2) throw std::runtime_error("Expected a message ID and optional folder");
            readId = message_id(commandLine.get()[operand+1]);
        } else if (argc == operand+2 && std::wstring_view(commandLine.get()[operand]) == L"--draft") {
            draftId = message_id(commandLine.get()[operand+1]);
            if (forward_draft(database,commandLine.get()[operand+1])) {
                if (SUCCEEDED(co)) OleUninitialize();
                return 0;
            }
        }
        App app(std::move(database),readId,std::move(readerFolder),operand != 1);
        const auto dpi = GetDpiForSystem();
        const auto placement = readId ? readerName : appName;
        const auto title = app.namedMailbox && !readId ? named_mailbox_title(app.database) : std::wstring(placement);
        // WebView2 composes its own child windows with DWM. Let it present
        // independently from the native panes and their status-bar repaints.
        const auto window = CreateWindowExW(0,readId ? readerClass : mainClass,title.c_str(),WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                            CW_USEDEFAULT, CW_USEDEFAULT, readId ? ui::scale(790,dpi) : 1200,
                                            readId ? ui::scale(650,dpi) : 760, nullptr, nullptr, instance, &app);
        if (!window) throw std::runtime_error("Could not open FW3 MailClient");
        ui::show_window(window, placement, show);
        if (!readId && !draftId && argc == operand && IsWindowVisible(window) && !IsIconic(window))
            app.htmlPreview.initialize_viewer(window,app.previewCover);
        if (markRead) mark_opened_message(app);
        if (readerOption == L"--address-book" && argc == operand+1) SendMessageW(window,WM_COMMAND,addressBook,0);
        else if (draftId) show_draft(app,draftId);
        else if (argc == operand + 1) import_file(app, commandLine.get()[operand]);
        MSG message{};
        const ACCEL commands[] = {
            {FVIRTKEY | FCONTROL | FSHIFT, 'R', replyAll},
            {FVIRTKEY | FCONTROL, 'R', replyMail},
            {FVIRTKEY | FCONTROL, 'N', composeMail}, {FVIRTKEY, VK_F5, syncAccount},
            {FVIRTKEY | FCONTROL, 'F', focusSearch}, {FVIRTKEY, VK_F6, nextPane},
            {FVIRTKEY | FSHIFT, VK_F6, previousPane}
        };
        ACCEL readerCommands[]{commands[0],commands[1],{FVIRTKEY | FCONTROL,'F',focusSearch},
            {FVIRTKEY,VK_F3,readerFindNext},{FVIRTKEY | FSHIFT,VK_F3,readerFindPrevious}};
        HACCEL accel = readId ? CreateAcceleratorTableW(readerCommands,static_cast<int>(std::size(readerCommands)))
            : CreateAcceleratorTableW(const_cast<ACCEL*>(commands),static_cast<int>(std::size(commands)));
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            const ui::ListInputPumpSample profile(message);
            if (app.addressBookDialog &&
                (message.hwnd == app.addressBookDialog || IsChild(app.addressBookDialog,message.hwnd))) {
                if (!IsDialogMessageW(app.addressBookDialog,&message)) {
                    TranslateMessage(&message);
                    DispatchMessageW(&message);
                }
                continue;
            }
            if (!readId && message.hwnd == app.list && message.message == WM_KEYDOWN && message.wParam == 'Z' &&
                GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_SHIFT) >= 0 && GetKeyState(VK_MENU) >= 0) {
                SendMessageW(window,WM_COMMAND,undoTrash,0);
                continue;
            }
            if (app.googleDialog && (message.hwnd == app.googleDialog || IsChild(app.googleDialog,message.hwnd)) &&
                    IsDialogMessageW(app.googleDialog,&message))
                continue;
            if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE &&
                ui::is_pane_divider(message.hwnd) && app.resizing != ResizeTarget::none) {
                DispatchMessageW(&message);
                continue;
            }
            if (app.readerFind.open && message.message == WM_KEYDOWN &&
                (message.wParam == VK_ESCAPE || (message.wParam == VK_RETURN && message.hwnd == app.readerFind.field))) {
                const auto ime = ImmGetContext(message.hwnd);
                const bool composing = ime && ImmGetCompositionStringW(ime,GCS_COMPSTR,nullptr,0) > 0;
                if (ime) ImmReleaseContext(message.hwnd,ime);
                if (!composing) {
                    if (message.wParam == VK_ESCAPE) show_reader_find(app,false);
                    else find_in_reader(app,GetKeyState(VK_SHIFT) < 0);
                    continue;
                }
            }
            HWND editingTree{};
            if (!readId && message.message == WM_KEYDOWN && (message.wParam == VK_RETURN || message.wParam == VK_ESCAPE)) {
                for (const auto tree : {app.folders,app.additionalFolders})
                    if (message.hwnd == TreeView_GetEditControl(tree)) { editingTree = tree; break; }
            }
            if (editingTree) {
                const auto ime = ImmGetContext(message.hwnd);
                const bool composing = ime && ImmGetCompositionStringW(ime,GCS_COMPSTR,nullptr,0) > 0;
                if (ime) ImmReleaseContext(message.hwnd,ime);
                if (composing) {
                    TranslateMessage(&message);
                    DispatchMessageW(&message);
                } else {
                    TreeView_EndEditLabelNow(editingTree,message.wParam == VK_ESCAPE);
                }
                continue;
            }
            if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE &&
                app.resizing == ResizeTarget::none && cancel_mail_file(window)) continue;
            const bool leaveSearch = message.wParam == VK_RETURN || message.wParam == VK_DOWN;
            const bool clearSearch = message.wParam == VK_ESCAPE &&
                (message.hwnd == app.search || (message.hwnd == app.list && app.messageList.selection_count() <= 1)) &&
                GetWindowTextLengthW(app.search);
            if (!readId && message.message == WM_KEYDOWN &&
                (clearSearch || (message.hwnd == app.search && leaveSearch && GetKeyState(VK_CONTROL) >= 0 &&
                    GetKeyState(VK_SHIFT) >= 0 && GetKeyState(VK_MENU) >= 0))) {
                const auto ime = ImmGetContext(app.search);
                const bool composing = ime && ImmGetCompositionStringW(ime,GCS_COMPSTR,nullptr,0) > 0;
                if (ime) ImmReleaseContext(app.search,ime);
                if (!composing) {
                    if (clearSearch) SetWindowTextW(app.search,L"");
                    else {
                        if (KillTimer(window,searchTimer)) refresh_rows(app);
                        if (app.searchWorker.joinable()) app.enterSearchResults = true;
                        else focus_search_results(app);
                    }
                    continue;
                }
            }
            if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE && app.resizing != ResizeTarget::none) {
                finish_resize(app,false);
            } else if ((!accel || (message.hwnd != window && !IsChild(window,message.hwnd)) ||
                        !TranslateAcceleratorW(window,accel,&message)) && !IsDialogMessageW(window,&message)) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
        if (accel) DestroyAcceleratorTable(accel);
    } catch (const docedit::Error& error) {
        MessageBoxW(nullptr,error.message.c_str(),L"메일 작성",MB_OK | MB_ICONERROR);
        code = 1;
    } catch (const std::exception& error) { error_box(nullptr, error); code = 1; }
    if (SUCCEEDED(co)) OleUninitialize();
    return code;
}
