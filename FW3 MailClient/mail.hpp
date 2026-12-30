#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

struct sqlite3;

namespace mail {
namespace fs = std::filesystem;
using Id = std::int64_t;
inline constexpr size_t maxMessageBytes = 100 * 1024 * 1024;
inline constexpr std::string_view inbox = "Inbox", drafts = "Drafts", sent = "Sent",
    archive = "Archive", trash = "Trash";
inline constexpr std::string_view localRoot = "Local";
bool is_mailbox_folder(std::string_view path) noexcept;
bool is_managed_mailbox_folder(std::string_view path,bool includeDefaultFolders = false) noexcept;

struct Attachment {
    enum class Tnef { none, file, containerWithFiles };
    std::string name, type, data;
    std::string contentId, contentLocation;
    bool inlinePart{}, derived{};
    size_t indexedBytes = SIZE_MAX;
    Tnef tnef{};
};
struct Message {
    std::string from, to, cc, bcc, subject, date, messageId, replyTo, references, inReplyTo;
    std::string body, html;
    std::vector<Attachment> attachments;
    bool bodyFromHtml{};
};
struct MailAddresses {
    std::string from, to, cc, bcc;
};
struct Row {
    Id id{};
    std::string subject, sender, date, folder, account, remoteId;
    bool unread{}, flagged{};
    std::string recipients;
    bool local_mail_state() const noexcept { return account.empty() || remoteId.starts_with("pop3:"); }
};
struct Summary {
    Row row;
    std::string sortedDate;
};
struct DayGroup {
    std::string day;
    Id count{};
};
struct FolderUnreadCount {
    std::string folder;
    Id count{};
};
struct ArchiveIdentity {
    std::uint32_t volume{}, high{}, low{};
    bool operator==(const ArchiveIdentity&) const = default;
};
std::optional<ArchiveIdentity> archive_identity(const fs::path& path);

struct FolderUnreadRevision {
    ArchiveIdentity file;
    std::array<Id,2> changes;
    bool operator==(const FolderUnreadRevision&) const = default;
};
struct FolderUnreadSnapshot {
    std::vector<FolderUnreadCount> counts;
    std::optional<FolderUnreadRevision> revision;
};
inline constexpr Id unavailableMailboxRevision = -1;
enum class SummaryOrder { date, sender, recipients, subject };
enum class SearchField { all, sender, recipients };
struct SummaryFilter {
    std::string_view folder, search;
    bool unreadOnly{}, ascending{};
    SummaryOrder order{SummaryOrder::date};
    bool wholeMailbox{};
    SearchField field{};
};
struct SummarySearch {
    std::vector<Id> ids;
    std::vector<DayGroup> groups;
    Id revision{};
    bool searchIndexMissing{};
};
struct FolderSummary {
    std::vector<DayGroup> groups;
    Id revision{}, position{-1}, anchorPosition{-1};
};
class FolderBrowseCache {
    friend class Store;
    struct Entry {
        std::string folder;
        std::vector<DayGroup> groups;
        std::array<Id,2> revision;
        bool unread{}, ascending{}, rankByDate{}, boundRank{};
    };
    std::optional<ArchiveIdentity> file;
    std::vector<Entry> entries;
};
class MailSearchCache {
    friend class Store;
    struct Entry {
        ArchiveIdentity file;
        Id revision;
        std::string folder, search;
        bool unread, ascending, wholeMailbox;
        SummaryOrder order;
        SearchField field;
        bool scanned;
        SummarySearch result;
    };
    std::vector<Entry> recent;
};
struct SummaryCursor {
    std::string_view date;
    Id id;
    Id revision;
};
struct SummaryDayRange {
    std::string_view firstDay, lastDay;
    int offset;
    Id revision;
};
struct RemoteRow {
    std::string id, raw;
    bool unread{}, flagged{}, notifyArrival{};
};
struct SendAttempt {
    std::string sender, date, messageId, token;
};

struct HistoryFile {
    Id id{};
    unsigned part{};
    std::string name, subject, sender, recipients, date, sortDate;
    std::uint64_t bytes{};
    bool outgoing{}, embedded{}, image{};
};
struct HistoryFileKey { Id id{}; unsigned part{}; };
struct HistoryFileName {
    HistoryFileKey key;
    std::wstring name;
    Id sortDate{};
    std::uint64_t bytes{};
    bool outgoing{}, image{}, embedded{};
};

std::string utf8(std::wstring_view value);
std::wstring wide(std::string_view value);
std::string repair_korean(std::string_view value);
std::string read_file(const fs::path& path, size_t limit = maxMessageBytes);
void write_file(const fs::path& path, std::string_view bytes, bool replace = false, std::stop_token stop = {});
fs::path data_directory();
fs::path default_store_path();
fs::path google_store_path(std::string_view account);
std::vector<fs::path> connected_store_paths();
bool store_is_read_only(const fs::path&);
void set_store_read_only(const fs::path&,bool);
void save_connected_store_paths(const std::vector<fs::path>&);
std::wstring mailbox_label_setting(const fs::path& path);
std::wstring read_mailbox_label(const fs::path& path);
bool same_store_path(const fs::path&, const fs::path&) noexcept;
void set_default_store_path(const fs::path&);
class MailboxSettingsLock {
public:
    MailboxSettingsLock();
    ~MailboxSettingsLock();
    MailboxSettingsLock(const MailboxSettingsLock&) = delete;
    MailboxSettingsLock& operator=(const MailboxSettingsLock&) = delete;
private:
    void* mutex_{};
};
void delete_store_file(const fs::path&);
struct StoreStorageInfo {
    Id databaseBytes{};
    Id reusableBytes{};
    bool compressedFormat{};
    std::optional<Id> diskBytes, walBytes, mainBytes;
};
struct TrashPurge {
    Id deleted{}, removedCopies{}, pending{};
};
StoreStorageInfo store_storage_info(const fs::path& path);
enum class CompactStage { copying, compressing, rebuilding, indexing, publishing };
struct CompactProgress {
    CompactStage stage;
    Id completed{}, total{}, temporaryBytes{};
};
void compact_store_file(const fs::path& source, const fs::path& output,std::stop_token stop = {},
                        const std::function<void(CompactProgress)>& progress = {});
struct StorageConversion {
    Id before{}, after{};
    fs::path backup;
};
StorageConversion convert_store_storage(const fs::path& source,std::stop_token stop = {},
                                       const std::function<void(CompactProgress)>& progress = {});
std::string base64(std::string_view bytes);
std::string unbase64(std::string_view bytes);
std::string random_hex(size_t bytes);
std::string sha256(std::string_view bytes);
std::string now_date();
std::string filetime_date(std::uint64_t value);
std::string decompress_rtf(std::string_view bytes);
std::string read_msg(const fs::path& path, bool& unread);
Message parse(std::string_view raw, bool attachments = true);
Attachment parse_attachment(std::string_view raw,size_t index);
void save_attachment_parts(std::string_view raw,std::string_view indexLines,const fs::path& directory,
                           std::stop_token stop = {});
size_t save_attachments(std::string_view raw,const fs::path& directory,std::stop_token stop = {});
std::wstring safe_filename(std::wstring name,const wchar_t* fallback);
Message parse_for_reply(std::string_view raw);
Message parse_attachment_metadata(std::string_view raw);
inline constexpr size_t maxMailHeaderBytes = 256 * 1024;
MailAddresses parse_mail_addresses(std::string_view raw);
Message parse_preview_assets(std::string_view raw);
struct HtmlColorSpan {
    size_t start, end;
    std::uint32_t foreground = UINT32_MAX, background = UINT32_MAX;
};
std::string html_image_text(std::string_view html,
    const std::function<void(std::string_view source,unsigned width,unsigned height,std::string& output)>& insert,
    std::vector<HtmlColorSpan>* colors = nullptr,
    const std::function<void(std::string_view)>& imageCandidate = {});
size_t image_part_index(const Message& message, std::string_view source);
std::vector<bool> inline_image_parts(const Message& message);
std::vector<bool> referenced_image_parts(const Message& message);
void prepend_html_text(std::string& html,std::string_view text);
std::string quoted_message_html(const Message& original,std::string html);
struct BccHeaderRange { size_t offset{}, bytes{}; };
std::string compose(const Message& message,bool includeBcc = false,BccHeaderRange* bccHeader = nullptr);
std::vector<std::string> recipients(std::string_view header);
bool is_sent_folder(std::string_view folder);
Message reply(const Message& message,std::string_view defaultSender,bool all,bool forward,
              std::span<const std::string> ownAddresses = {},std::string_view receivingAccount = {},
              bool inSentFolder = false);

class Store {
public:
    enum class CacheUse { normal, interactive, metadata };
    enum class OpenMode { durable, newStagingArchive, readOnly };
    [[nodiscard]] bool is_read_only() const noexcept;
    enum class ContactScanResult { finished, unavailable, retry };
    explicit Store(fs::path file = {}, bool existingOnly = false, int busyMs = 5000,
                   CacheUse cacheUse = CacheUse::normal,OpenMode mode = OpenMode::durable);
    ~Store();
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    std::vector<std::string> folders(bool occupiedOnly = false) const;
    bool has_folder(std::string_view folder,bool occupiedOnly = false) const;
    bool has_normalized_pst_folders() const;
    bool normalize_pst_folders();
    Id data_version() const;
    void enable_view_revision();
    bool try_enable_view_revision();
    Id view_revision() const;
    std::optional<Id> try_view_revision() const;
    Id content_revision(Id id) const;
    std::optional<Id> try_content_revision(Id id) const;
    void create_folder(std::string_view folder);
    void create_local_folder(std::string_view path);
    void rename_local_folder(std::string_view oldPath,std::string_view newPath,std::stop_token stop = {});
    void create_mailbox_folder(std::string_view path,bool includeDefaultFolders = false);
    void rename_mailbox_folder(std::string_view oldPath,std::string_view newPath,bool includeDefaultFolders = false,
                               std::stop_token stop = {});
    std::string move_mailbox_folder(std::string_view path,std::string_view parent,bool includeDefaultFolders = false,
                                    std::stop_token stop = {});
    Id delete_mailbox_folder(std::string_view path,bool includeDefaultFolders = false,std::stop_token stop = {});
    std::vector<Row> list(std::string_view folder, std::string_view query = {}, int limit = 500, int offset = 0,
                          bool headersOnly = false, bool wholeMailbox = false, SearchField field = SearchField::all) const;
    std::vector<Summary> summaries(SummaryFilter filter, int limit, int offset, int folderCount = -1,
                                   std::optional<SummaryCursor> after = std::nullopt,
                                   std::optional<SummaryDayRange> days = std::nullopt) const;
    static SummarySearch search_summaries(const fs::path& file,SummaryFilter filter,std::stop_token stop = {},
                                          MailSearchCache* cache = nullptr);
    static FolderSummary browse_summaries(const fs::path& file,SummaryFilter filter,Id selected = 0,
                                          std::stop_token stop = {},Id anchor = 0,FolderBrowseCache* cache = nullptr);
    static std::optional<FolderUnreadSnapshot> folder_unread_snapshot(const fs::path& file,std::stop_token stop = {},
        bool prepareIndex = false,std::optional<FolderUnreadRevision> previous = {});
    std::vector<Summary> summaries_by_id(std::string_view folder,std::span<const Id> ids,bool wholeMailbox = false) const;
    int cache_bytes() const noexcept;
    int cache_limit_bytes() const noexcept { return cacheLimitKiB_ * 1024; }
    void adjust_cache(CacheUse use);
    Id rebuild_search(std::stop_token stop);
    // Reports 0 at the first row, then the number of messages in each committed batch.
    Id scan_contacts(std::stop_token stop = {}, const std::function<void(Id)>& progress = {},
                     bool singleBatch = false) const;
    static ContactScanResult scan_mailbox_contacts(const fs::path& file,std::stop_token stop,
                                                  const std::function<void(Id)>& progress);
    static Id visit_contact_headers(const fs::path& file,
                                    const std::function<void(std::string_view,std::string_view)>& consume,
                                    std::stop_token stop = {});
    Row row(Id id,std::string_view folder = {},bool wholeMailbox = false) const;
    bool in_sent_folder(Id id) const;
    std::string raw(Id id) const;
    static std::string read_raw(const fs::path& file,Id id,std::optional<Id> expectedRevision = {});
    MailAddresses mail_addresses(Id id) const;
    static MailAddresses read_mail_addresses(const fs::path& file,Id id);
    void remember_draft_version(Id id,std::string_view revision);
    std::string draft_version(Id id,std::string_view revision);
    std::string preview(Id id) const;
    bool may_have_mime_parts(Id id,bool includeHtml = false) const;
    void scan_file_history(std::stop_token stop = {},const std::function<void()>& updated = {});
    bool file_history_needs_scan() const;
    void enable_file_history_revision();
    std::optional<Id> try_file_history_revision() const;
    void file_history(const std::function<void(HistoryFile)>& visit,std::stop_token stop = {},
                      bool imagesOnly = false,std::span<const std::string> excludedAccounts = {}) const;
    void file_history_names(const std::function<void(HistoryFileName)>& visit,std::stop_token stop = {},
                            std::span<const std::string> excludedAccounts = {}) const;
    void file_history_subjects(std::span<const Id> ids,
        const std::function<void(Id,std::wstring)>& visit,std::stop_token stop = {}) const;
    void search_file_history(const std::function<bool(std::wstring_view)>& matches,
                             const std::function<void(HistoryFile)>& visit,
                             std::span<const std::string> excludedAccounts = {}) const;
    std::vector<std::optional<HistoryFile>> file_history_page(std::span<const HistoryFileKey> keys,
                                                             std::stop_token stop = {}) const;
    std::optional<std::vector<HistoryFile>> cached_file_history(Id id) const;
    struct PreparedSave {
        std::string_view raw;  // The caller owns the MIME bytes until the save finishes.
        Message indexed;
        std::optional<std::string> packed;
    };
    PreparedSave prepare_save(std::string_view raw,bool prepack = true) const;
    Id save_prepared(std::string_view folder,const PreparedSave& prepared,bool unread = true,bool flagged = false,
                     std::string_view source = {},Id draft = 0,std::string_view sortDate = {});
    Id save(std::string_view folder, std::string_view raw, bool unread = true, bool flagged = false,
            std::string_view source = {}, Id draft = 0, std::string_view sortDate = {});
    void mark(Id id, bool unread);
    Id mark_folder_read(std::string_view folder, std::string_view account = {}, std::string_view sourcePrefix = {},
                        std::stop_token stop = {});
    void flag(Id id, bool flagged);
    void move(Id id, std::string_view folder,std::string_view source = {});
    void move_between_folders(Id id,std::string_view source,std::string_view target);
    bool has_restore_folders(Id id) const;
    void restore(Id id,std::string_view target = {});
    TrashPurge empty_local_trash(std::stop_token stop = {});
    Id copy_to_local(Id id,std::string_view folder,const Store* source = nullptr);
    void copy_from_mailbox(const Store& source,std::span<const Id> ids,std::string_view folder,
                           std::optional<Id> expectedRevision = {},std::stop_token stop = {},
                           const std::function<void(size_t,size_t)>& progress = {},bool forMove = false);
    void relocate_remote(Id id, std::string_view origin, std::string_view destination, bool removeAll,
                         std::string_view destinationSource = {});
    void claim_send(Id id,const Message& message,std::string_view original,Id sourceDataVersion);
    void release_send(Id id);
    std::wstring send_mutex_name(Id id) const;
    std::optional<SendAttempt> pending_send(Id id) const;
    void remember_accepted_send(Id id,const Message& sentMessage);
    bool has_accepted_send(Id id) const;
    bool recover_accepted_send(Id id);
    void finish_send(Id id, std::string_view raw);
    std::vector<bool> remote_presence(std::string_view account,std::span<const std::string_view> sources,
                                      bool includeDiscardedPop = false) const;
    std::optional<Id> receive_cursor(std::string_view account,std::string_view generation) const;
    void save_receive_cursor(std::string_view account,std::string_view generation,Id uid);
    size_t sync(std::string_view account, std::string_view folder, const std::vector<RemoteRow>& messages,
              bool complete,std::stop_token stop = {},int* newMessages = nullptr);
    int import_archive(const fs::path& file,std::stop_token stop = {},
                       const std::function<void(Id,Id)>& progress = {});
    bool copy_google_mailbox(const fs::path& source,std::string_view account,std::stop_token stop = {});
    std::vector<fs::path> google_mailbox_sources() const;
    Id import_message(const fs::path& path, std::string_view folder = inbox);
    void begin();
    void begin_read() const;
    void commit();
    void rollback() noexcept;
private:
    sqlite3* db_{};
    int busyMs_;
    int cacheLimitKiB_{};
    bool packedContents_{};
    mutable std::optional<bool> utf8Database_;
    void exec(const char* sql) const;
    void ensure_file_history() const;
    const char* file_history_image_column() const;
    void index_file_history(Id id,const Message& message,bool outgoing) const;
    void mark_file_history_outgoing(Id id) const;
    void publish_accepted_send(Id id,const PreparedSave& prepared);
    void relocate_mailbox_folder(std::string_view oldPath,std::string_view newPath);
};
}
