#pragma once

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
};
struct Row {
    Id id{};
    std::string subject, sender, date, folder, account, remoteId;
    bool unread{}, flagged{};
    std::string recipients;
};
struct Summary {
    Row row;
    std::string sortedDate;
};
struct DayGroup {
    std::string day;
    Id count{};
};
enum class SummaryOrder { date, sender, recipients };
struct SummaryFilter {
    std::string_view folder, search;
    bool unreadOnly{}, ascending{};
    SummaryOrder order{SummaryOrder::date};
};
struct RemoteRow {
    std::string id, raw;
    bool unread{}, flagged{};
};

struct HistoryFile {
    Id id{};
    unsigned part{};
    std::string name, subject, sender, recipients, date, sortDate;
    std::uint64_t bytes{};
    bool outgoing{}, embedded{}, image{};
};

std::string utf8(std::wstring_view value);
std::wstring wide(std::string_view value);
std::string repair_korean(std::string_view value);
std::string read_file(const fs::path& path, size_t limit = maxMessageBytes);
void write_file(const fs::path& path, std::string_view bytes, bool replace = false);
fs::path data_directory();
fs::path default_store_path();
std::vector<fs::path> connected_store_paths();
void save_connected_store_paths(const std::vector<fs::path>&);
bool same_store_path(const fs::path&, const fs::path&) noexcept;
void delete_store_file(const fs::path&);
void compact_store_file(const fs::path& source, const fs::path& output);
std::string base64(std::string_view bytes);
std::string unbase64(std::string_view bytes);
std::string random_hex(size_t bytes);
std::string sha256(std::string_view bytes);
std::string now_date();
std::string filetime_date(std::uint64_t value);
std::string decompress_rtf(std::string_view bytes);
std::string read_msg(const fs::path& path, bool& unread);
Message parse(std::string_view raw, bool attachments = true);
Message parse_for_reply(std::string_view raw);
Message parse_attachment_metadata(std::string_view raw);
Message parse_preview_assets(std::string_view raw);
struct HtmlColorSpan {
    size_t start, end;
    std::uint32_t foreground = UINT32_MAX, background = UINT32_MAX;
};
std::string html_image_text(std::string_view html,
    const std::function<void(std::string_view source,unsigned width,unsigned height,std::string& output)>& insert,
    std::vector<HtmlColorSpan>* colors = nullptr);
size_t image_part_index(const Message& message, std::string_view source);
std::vector<bool> inline_image_parts(const Message& message);
std::vector<bool> referenced_image_parts(const Message& message);
void prepend_html_text(std::string& html,std::string_view text);
std::string compose(const Message& message, bool includeBcc = false);
std::vector<std::string> recipients(std::string_view header);
bool is_sent_folder(std::string_view folder);
Message reply(const Message& message, std::string_view self, bool all, bool forward,
              std::span<const std::string> ownAddresses = {});

class Store {
public:
    explicit Store(fs::path file = {}, bool existingOnly = false, int busyMs = 5000);
    ~Store();
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    std::vector<std::string> folders(bool occupiedOnly = false) const;
    Id data_version() const;
    void create_folder(std::string_view folder);
    void create_local_folder(std::string_view path);
    void rename_local_folder(std::string_view oldPath,std::string_view newPath);
    std::vector<Row> list(std::string_view folder, std::string_view query = {}, int limit = 500, int offset = 0,
                          bool headersOnly = false) const;
    std::vector<Summary> summaries(SummaryFilter filter, int limit, int offset) const;
    std::vector<DayGroup> summary_groups(SummaryFilter filter) const;
    Id summary_position(SummaryFilter filter, Id id) const;
    int cache_bytes() const noexcept;
    Id rebuild_search(std::stop_token stop);
    // Reports 0 at the first row, then the number of messages in each committed batch.
    Id scan_contacts(std::stop_token stop = {}, const std::function<void(Id)>& progress = {},
                     bool singleBatch = false) const;
    Row row(Id id) const;
    std::string raw(Id id) const;
    void remember_draft_version(Id id,std::string_view revision,std::string_view raw);
    std::string draft_version(Id id,std::string_view revision);
    std::string preview(Id id) const;
    bool may_have_attachments(Id id) const;
    void scan_file_history(std::stop_token stop = {},const std::function<void()>& updated = {});
    void file_history(const std::function<void(HistoryFile)>& visit,std::stop_token stop = {},
                      bool imagesOnly = false) const;
    std::optional<std::vector<HistoryFile>> cached_file_history(Id id) const;
    Id save(std::string_view folder, std::string_view raw, bool unread = true, bool flagged = false,
            std::string_view source = {}, Id draft = 0, std::string_view sortDate = {});
    void mark(Id id, bool unread);
    void flag(Id id, bool flagged);
    void move(Id id, std::string_view folder);
    Id copy_to_local(Id id,std::string_view folder);
    void relocate_remote(Id id, std::string_view origin, std::string_view destination, bool removeAll);
    void prune_remote_folder(std::string_view account, std::string_view folder, std::string_view validPrefix);
    void claim_send(Id id);
    void release_send(Id id);
    void remember_accepted_send(Id id,const Message& sentMessage);
    bool has_accepted_send(Id id) const;
    bool recover_accepted_send(Id id);
    void finish_send(Id id, std::string_view raw);
    bool has_remote(std::string_view account, std::string_view id) const;
    void sync(std::string_view account, std::string_view folder, const std::vector<RemoteRow>& messages,
              bool complete);
    int import_archive(const fs::path& file);
    Id import_message(const fs::path& path, std::string_view folder = inbox);
    void begin();
    void commit();
    void rollback() noexcept;
private:
    sqlite3* db_{};
    bool packedContents_{};
    void exec(const char* sql) const;
    void ensure_file_history() const;
    void index_file_history(Id id,const Message& message,bool outgoing) const;
    void mark_file_history_outgoing(Id id) const;
};
}
