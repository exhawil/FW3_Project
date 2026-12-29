#include "gmail.hpp"
#include "Fw3MailDocument.hpp"
#include "Fw3MailContacts.hpp"
#include "Fw3FileNameSearch.hpp"
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <span>
#include <stdexcept>

namespace {
using namespace mail;
std::stop_source& console_stop_source() {
    static std::stop_source source;
    return source;
}

BOOL WINAPI cancel_console_command(DWORD event) {
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT) return FALSE;
    console_stop_source().request_stop();
    return TRUE;
}

struct ConsoleCancellation {
    std::stop_token token = console_stop_source().get_token();
    BOOL registered = SetConsoleCtrlHandler(cancel_console_command,TRUE);
    ~ConsoleCancellation() { if (registered) SetConsoleCtrlHandler(cancel_console_command,FALSE); }
};

constexpr std::string_view usage = R"(FW3 MailClient
Usage: fw3mail [--store <database.fw3mail>] <command>

  folders
  cache-info [--interactive]    Report this connection's SQLite cache usage and limit in bytes
  storage-info [--disk]         Report SQLite size and reusable bytes. Include disk and WAL bytes with --disk
  default-mailbox [connected.fw3mail]     Read or change the default mailbox
  mailbox-read-only <connected.fw3mail> [on|off]  Read or change additional mailbox access (JSON)
  repair-pst-folders             Promote folders from a legacy PST conversion to the mailbox root
  mkdir <folder>
  mkdir-local <Local/folder>
  rename-local <Local/old-name> <Local/new-name>
  create-folder <path> [--include-default]
  rename-folder <old-path> <new-path> [--include-default]
  move-folder <path> <parent|/> [--include-default]
  delete-folder <path> [--include-default]  Move affected mail to Trash and print the moved count
  move-to <id> <source> <target>  Move mail between existing folders in the current mailbox
  restore <id> [target-folder]   Restore a local message from Trash
  restore-inbox <id> [trash-folder]  Move a server Trash message to Inbox
  empty-trash --confirm          Permanently delete local mail only in Trash
  copy-local <id> <Local/folder>
  list <folder> [limit] [offset]
  folder-summary <folder> [--unread]    Report daily message counts (JSON)
  folder-unread                  Report folders that have unread mail (JSON)
  read-folder <folder>            Mark the entire folder as read, including server mail for IMAP
  mail-batch <read|unread|archive|trash> [folder]   Read one message ID per line from stdin
  mail-batch restore [target-folder]              Restore local Trash messages by ID from stdin
  mail-batch restore-inbox <trash-folder>         Restore server Trash messages by ID from stdin
  mail-batch move <source-folder> <target-folder>  Move local messages by ID from stdin
  mail-batch copy <source.fw3mail> <target-folder> Copy IDs from stdin into the --store mailbox
  mail-batch move-to <source.fw3mail> <target-folder> [source-folder]
                                  Move IDs from stdin into the --store mailbox
  search <folder> <text> [--from|--to] [limit] [offset]
  search-mailbox <text> [--from|--to] [limit] [offset]
  search-index                   Rebuild the local full-text search index
  compact <output.fw3mail> [--progress]  Write a smaller copy of the current mailbox
  convert-storage               Upgrade the current mailbox in place and retain the original
  contacts-scan [--batch]         Resume learning contacts from the current mailbox
  contacts-rebuild               Replace the shared address book from connected local mail headers
  contacts-find <query> [--contains]  Find addresses by prefix or filter across contact fields (JSON)
  show <id>                       Decoded text, HTML and attachment metadata (JSON)
  addresses <id>                  Decode From, To, Cc and Bcc without parsing the message body (JSON)
  inspect <file.eml|file.msg|->            Decode a message without importing it (JSON)
  body <id> [text|html]           Write the selected UTF-8 body
  raw <id> [file.eml]             Original RFC 5322/MIME bytes
  attachments <id>                Attachment names and sizes (JSON)
  file-history [--cached] [--images]  Sent and received file history (UTF-8 JSON Lines)
  file-history-search [--cached] <name|-> [extensions]  Search connected mailboxes, or the explicit --store
  extract <id> <zero-based-index> <output-file|->
  extract-all <id> <directory>  Save named attachments and print the file count
  extract-parts <id> <directory>  Read one attachment index per line, write <index>.part per file
  import <file.eml|file.msg|archive.fw3mail> [folder-for-message]
  draft <to> <subject> <body.txt|-> [--html file] [--cc address] [--bcc address]
        [--attach file]... [--inline content-id file]... [--id draft-id]
  draft-eml <file.eml|-> [draft-id]
  reply-draft <id> [all|forward] [--text file] [--html file] [--to address]
  read | unread | flag | unflag | archive | trash <id> [source-folder]
  move <id> <local-folder>
  accounts
  accounts --senders            Default sender on the first line, then one connected address per line
  default-sender [account]        Read or update the default mail sender
  document-open <id> <view|edit|copy|reply|all|forward> [--attachment-sizes|--inline-info]  Document Edit stream
  document-html-text             Read HTML from stdin and emit display text
  document-save <id|0> <edit|copy|reply|all|forward|new|recover> [--revision|--document] [--source-store <file>]
     Read edited stream from stdin. --document returns an ID line followed by the saved document.
  gmail-login [desktop-client.json]   Opens the browser using the configured client
  gmail-login-source              Show the source of the Google sign-in configuration (JSON)
  gmail-use-packaged-client --confirm    Restore the installer-provided Google sign-in configuration
  copy-google-mailbox <account> <source.fw3mail>    Copy a legacy Google cache into the explicit --store
  gmail-sync [account|-] [folder|-] [limit|--all]
  gmail-check [account|-] [folder|-]    Test read-only Gmail access and decode one message (JSON)
  gmail-check --connection [account|-]  Test Gmail authentication and inbox access (JSON)
  gmail-check --idle [account|-]        Test read-only Gmail IDLE and reconnect (JSON)
  gmail-sync-all [account]        Sync every selectable Gmail folder to the account mailbox
  server-account-add <imap|pop3> <email> <user> <receive-host> <port> <tls|starttls>
                     <smtp-host> <port> <tls|starttls> [--keep-password]
                                                       Reads the password from stdin unless retained
  mail-sync [account|-] [folder|-] [limit|--all]
  mail-receive <account>         Check for new Inbox mail using the saved receive cursor
  account-check <account>        Check inbox and SMTP without downloading or sending mail (JSON)
  mail-smtp-check [account]      Authenticate to the outgoing server without sending a message (JSON)
  send <draft-id> [account] [--revision <sha256>]
  send-recover <draft-id>        Finish a server-acknowledged send locally, without SMTP
  send-status <draft-id>         Report pending or acknowledged delivery details (JSON)
  send-verify <draft-id>         Check the server's Sent folder and recover a matching draft (JSON)
  send-resolve <draft-id> <attempt-token|-> <--confirmed-sent|--confirmed-not-sent>
  --help
  --version                      Print the installed build version

Lists and message metadata use UTF-8 JSON. Mutation commands that create a
message print its numeric ID. The default Gmail sync limit is 100 messages.
)";
void output(std::string_view text, FILE* stream = stdout, bool binary = false) {
    const auto handle = reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(stream)));
    DWORD mode{};
    if (GetConsoleMode(handle, &mode)) {
        if (binary) throw std::invalid_argument("Redirect binary output or provide an output file");
        const auto value = wide(text);
        DWORD written{};
        for (size_t pos = 0; pos < value.size(); pos += written) {
            if (!WriteConsoleW(handle, value.data() + pos, static_cast<DWORD>(std::min<size_t>(8192, value.size() - pos)),
                               &written, nullptr) || !written) throw std::runtime_error("Could not write console output");
        }
    } else if (fwrite(text.data(), 1, text.size(), stream) != text.size()) {
        throw std::runtime_error("Could not write command output");
    }
}
std::string json_string(std::string_view text) {
    std::string out = "\"";
    constexpr char digits[] = "0123456789abcdef";
    out.reserve(text.size() + 2);
    for (const unsigned char c : text) {
        if (c == '"' || c == '\\') { out += '\\'; out += static_cast<char>(c); }
        else if (c < 32) { out += "\\u00"; out += digits[c >> 4]; out += digits[c & 15]; }
        else out += static_cast<char>(c);
    }
    out += '"';
    return out;
}
struct Arguments {
    std::span<wchar_t*> args;
    size_t size() const { return args.size(); }
    std::string operator[](size_t i) const { return utf8(args[i]); }
    fs::path path(size_t i) const { return args[i]; }
    void count(size_t min, size_t max) const {
        if (size() < min || size() > max) throw std::invalid_argument("Incorrect argument count. Run fw3mail --help.");
    }
};
Id number(std::string_view text, Id lo = 1, Id hi = INT64_MAX) {
    Id out{};
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), out);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || out < lo || out > hi)
        throw std::invalid_argument("Invalid numeric argument");
    return out;
}
template<class T, class Writer>
void array(const std::vector<T>& values, Writer write) {
    output("[");
    bool first = true;
    for (const auto& value : values) {
        if (!first) output(",");
        first = false;
        output(write(value));
    }
    output("]\n");
}
std::string row_json(const Row& row) {
    return "{\"id\":" + std::to_string(row.id) + ",\"subject\":" + json_string(row.subject) + ",\"from\":" + json_string(row.sender) +
        ",\"date\":" + json_string(row.date) + ",\"folder\":" + json_string(row.folder) + ",\"account\":" + json_string(row.account) +
        ",\"unread\":" + (row.unread ? "true" : "false") + ",\"flagged\":" + (row.flagged ? "true" : "false") + '}';
}
std::string attachment_json(const Attachment& a) {
    const auto bytes = a.indexedBytes == SIZE_MAX ? a.data.size() : a.indexedBytes;
    return "{\"name\":" + json_string(a.name) + ",\"type\":" + json_string(a.type) + ",\"bytes\":" + std::to_string(bytes) +
        ",\"contentId\":" + json_string(a.contentId) + ",\"contentLocation\":" + json_string(a.contentLocation) +
        ",\"inline\":" + (a.inlinePart ? "true" : "false") + ",\"derived\":" + (a.derived ? "true" : "false") + '}';
} 
void show_message(const Message& m, const Row* row = nullptr) {
    output("{");
    if (row) output("\"message\":" + row_json(*row) + ",");
    else output("\"from\":" + json_string(m.from) + ",\"subject\":" + json_string(m.subject) + ",\"date\":" + json_string(m.date) + ",");
    output("\"to\":" + json_string(m.to) + ",\"cc\":" + json_string(m.cc) + ",\"bcc\":" + json_string(m.bcc) +
           ",\"messageId\":" + json_string(m.messageId) + ",\"replyTo\":" + json_string(m.replyTo) +
           ",\"inReplyTo\":" + json_string(m.inReplyTo) + ",\"references\":" + json_string(m.references) +
           ",\"body\":" + json_string(m.body) + ",\"html\":" + json_string(m.html) + ",\"attachments\":");
    array(m.attachments, attachment_json);
    output("}\n");
}
std::string read_body(const fs::path& path) {
    if (path != L"-") return read_file(path);
    DWORD mode{};
    if (GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode))
        throw std::invalid_argument("Redirect standard input to use '-'");
    std::string result;
    char bytes[8192];
    while (const auto count = fread(bytes, 1, sizeof(bytes), stdin)) {
        if (count > maxMessageBytes - result.size()) throw std::runtime_error("Input exceeds size limit");
        result.append(bytes, count);
    }
    if (ferror(stdin)) throw std::runtime_error("Could not read standard input");
    return result;
}
std::string read_utf8(const fs::path& file) {
    auto value = read_body(file);
    if (value.starts_with("\xef\xbb\xbf")) value.erase(0, 3);
    if (!value.empty() && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                                              static_cast<int>(value.size()), nullptr, 0))
        throw std::invalid_argument("Draft text and HTML must use UTF-8");
    return value;
}
Attachment attachment(const fs::path& file) {
    auto type = "application/octet-stream";
    const auto ext = file.extension();
    if (_wcsicmp(ext.c_str(), L".png") == 0) type = "image/png";
    else if (_wcsicmp(ext.c_str(), L".gif") == 0) type = "image/gif";
    else if (_wcsicmp(ext.c_str(), L".jpg") == 0 || _wcsicmp(ext.c_str(), L".jpeg") == 0) type = "image/jpeg";
    else if (_wcsicmp(ext.c_str(), L".webp") == 0) type = "image/webp";
    else if (_wcsicmp(ext.c_str(), L".bmp") == 0) type = "image/bmp";
    else if (_wcsicmp(ext.c_str(), L".tif") == 0 || _wcsicmp(ext.c_str(), L".tiff") == 0) type = "image/tiff";
    else if (_wcsicmp(ext.c_str(), L".pdf") == 0) type = "application/pdf";
    else if (_wcsicmp(ext.c_str(), L".eml") == 0) type = "message/rfc822";
    return {utf8(file.filename().wstring()), type, read_file(file), {}, {}, false};
}
namespace wire = fw3::maildoc;

Message reply_from_store(Store& store,Id id,const Message& original,bool all,bool forward) {
    const auto own = mail_accounts();
    const auto receiving = store.row(id).account;
    return reply(original,mail_default_sender(),all,forward,own,receiving,
                 !forward && !own.empty() && store.in_sent_folder(id));
}

Message editing_message(Store& store, Id id, std::string_view mode,Message message) {
    if (mode == "view") return message;
    if (mode == "edit") {
        const auto row = store.row(id);
        if (row.folder != drafts || !row.account.empty()) throw std::invalid_argument("Only a local draft can be edited in place");
        return message;
    }
    if (mode == "copy") {
        message.from.clear();
        message.messageId.clear();
        message.date.clear();
        message.bcc.clear();
        return message;
    }
    if (mode == "reply" || mode == "all" || mode == "forward")
        return reply_from_store(store,id,message,mode == "all",mode == "forward");
    throw std::invalid_argument("Unknown mail document mode");
}

wire::Document document_view(const Message& message, std::string revision,bool readableAttachments) {
    wire::Document result{message.from, message.to, message.cc, message.bcc, message.subject,
                          message.date, message.body, message.html, std::move(revision)};
    const auto embedded = inline_image_parts(message);
    for (size_t i = 0; i < message.attachments.size(); ++i) {
        const auto& part = message.attachments[i];
        if (readableAttachments ? embedded[i] : part.derived) continue;
        const auto bytes = part.indexedBytes == SIZE_MAX ? part.data.size() : part.indexedBytes;
        result.attachments.push_back({static_cast<std::uint32_t>(i),part.name,
            static_cast<std::uint32_t>(std::min<size_t>(bytes,UINT32_MAX - 1)),
            !embedded[i] ? std::string{} : part.contentId.empty() ? part.contentLocation : part.contentId});
    }
    return result;
}

struct PreparedDocument {
    std::string raw, sourceRevision;
};

[[noreturn]] void draft_conflict() {
    throw std::runtime_error("FW3_DRAFT_CONFLICT: The source mail changed. Save a separate draft to keep these edits.");
}

void require_editable_draft(const Store& store,Id id) {
    const auto row = store.row(id);
    if (row.folder != drafts || !row.account.empty()) draft_conflict();
}

PreparedDocument prepare_document(Store& store, Id id, std::string_view mode, wire::Document document) {
    if ((id == 0) != (mode == "new") || mode == "view") throw std::invalid_argument("Invalid mail document target");
    Message message;
    PreparedDocument prepared;
    if (id) {
        auto original = store.raw(id);
        prepared.sourceRevision = sha256(original);
        if (mode == "edit") require_editable_draft(store,id);
        if (prepared.sourceRevision != document.revision) {
            if (mode == "edit") draft_conflict();
            if (mode != "recover") throw std::runtime_error("The source mail changed. Open it again before saving.");
            original = store.draft_version(id,document.revision);
            if (original.empty()) throw std::runtime_error("이전 초안 원본을 찾지 못했습니다. 작성 내용은 열린 창에 남아 있습니다.");
        }
        if (mode == "recover") {
            if (!store.row(id).account.empty()) throw std::invalid_argument("Only a local draft can be recovered");
            message = parse(original);
            message.messageId.clear();
        } else {
            auto parsed = mode == "reply" || mode == "all" ? parse_for_reply(original) : parse(original);
            message = editing_message(store,id,mode,std::move(parsed));
        }
    }
    const auto sourceInline = inline_image_parts(message);
    if (!document.from.empty()) {
        const auto accounts = mail_accounts();
        const auto account = std::ranges::find_if(accounts,[&](const auto& address) {
            return _stricmp(address.c_str(),document.from.c_str()) == 0;
        });
        if (account != accounts.end()) message.from = *account;
        else if (document.from != message.from)
            throw std::invalid_argument("초안을 저장하려면 연결된 발신 계정을 선택하세요.");
    }
    message.to = std::move(document.to);
    message.cc = std::move(document.cc);
    message.bcc = std::move(document.bcc);
    message.subject = std::move(document.subject);
    message.body = std::move(document.text);
    message.html = std::move(document.html);
    const auto includedInline = std::ranges::any_of(sourceInline,[](bool inlinePart) { return inlinePart; }) ?
        referenced_image_parts(message) : std::vector<bool>(sourceInline.size());
    message.date = now_date();
    auto existing = std::move(message.attachments);
    std::vector<bool> used(existing.size());
    size_t remaining = maxMessageBytes * 3 / 4;
    for (const auto& part : document.attachments) {
        if (part.index == wire::newFile || part.index == wire::newInlineImage) {
            std::string_view filename(part.value), contentId;
            if (part.index == wire::newInlineImage) {
                const auto split = filename.find('\n');
                if (split == filename.npos) throw std::invalid_argument("An inline image needs a content ID");
                contentId = filename.substr(0,split);
                filename.remove_prefix(split + 1);
                if (contentId.empty() || contentId.size() > 128 ||
                    contentId.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-@") != contentId.npos)
                    throw std::invalid_argument("Invalid inline image content ID");
                if (message.html.find("cid:" + std::string(contentId)) == message.html.npos) continue;
            }
            const auto path = fs::path(wide(filename));
            if (!path.is_absolute()) throw std::invalid_argument("An attachment path must be absolute");
            if (fs::file_size(path) > remaining) throw std::runtime_error("Mail attachments exceed the size limit");
            auto item = attachment(path);
            if (!contentId.empty()) {
                if (!item.type.starts_with("image/")) throw std::invalid_argument("The inline attachment is not an image");
                item.contentId = contentId;
                item.inlinePart = true;
            }
            message.attachments.push_back(std::move(item));
        } else {
            if (part.index >= existing.size() || existing[part.index].derived || used[part.index])
                throw std::invalid_argument("Invalid existing attachment index");
            used[part.index] = true;
            if (sourceInline[part.index] && !includedInline[part.index]) continue;
            message.attachments.push_back(std::move(existing[part.index]));
        }
        const auto bytes = message.attachments.back().data.size();
        if (bytes > remaining) throw std::runtime_error("Mail attachments exceed the size limit");
        remaining -= bytes;
    }
    prepared.raw = compose(message,true);
    return prepared;
}

void print_id(Id id) { output(std::to_string(id) + '\n'); }
std::string optional(const Arguments& a, size_t i) {
    if (a.size() <= i || a[i] == "-") return {};
    return a[i];
}

fs::path receive_store(fs::path explicitStore,std::string_view account,bool googleOnly = false) {
    if (!explicitStore.empty()) return explicitStore;
    if (!googleOnly) {
        const auto gmail = gmail_accounts();
        if (std::ranges::find(gmail,account) == gmail.end()) return {};
    }
    return google_store_path(account);
}

void write_history_file(const HistoryFile& file,std::string_view suffix = {}) {
    auto row = "{\"id\":" + std::to_string(file.id) + ",\"part\":" + std::to_string(file.part) +
        ",\"name\":" + json_string(file.name) + ",\"bytes\":" + std::to_string(file.bytes) +
        ",\"subject\":" + json_string(file.subject) + ",\"date\":" + json_string(file.date) +
        ",\"direction\":\"" + (file.outgoing ? "sent" : "received") + "\",\"embedded\":" +
        (file.embedded ? "true" : "false") + ",\"image\":" + (file.image ? "true" : "false");
    row += suffix;
    row += "}\n";
    output(row);
}

int run(Arguments a) {
    fs::path file;
    if (a.size() >= 2 && a[0] == "--store") {
        file = a.path(1);
        a.args = a.args.subspan(2);
    }
    if (!a.size() || a[0] == "--help" || a[0] == "-h") { output(usage); return 0; }
    if (a[0] == "--version") {
        a.count(1,1);
        output(FW3_MAIL_VERSION "\n");
        return 0;
    }
    const auto command = a[0];
    a.args = a.args.subspan(1);
    if (command == "file-history") {
        a.count(0,2);
        bool cached = false, images = false;
        for (size_t i = 0; i < a.size(); ++i) {
            if (a[i] == "--cached" && !cached) cached = true;
            else if (a[i] == "--images" && !images) images = true;
            else throw std::invalid_argument("Use file-history [--cached] [--images]");
        }
        Store store(file,cached,5000,Store::CacheUse::normal,
            cached ? Store::OpenMode::readOnly : Store::OpenMode::durable);
        if (!cached) store.scan_file_history();
        store.file_history([](HistoryFile file) { write_history_file(file); },{},images);
        return 0;
    }
    if (command == "file-history-search") {
        const bool cached = a.size() && a[0] == "--cached";
        if (cached) a.args = a.args.subspan(1);
        a.count(1,2);
        const auto query = fw3::file_search::query_text(wide(optional(a,0)));
        const auto extensions = fw3::file_search::extensions(wide(optional(a,1)));
        std::function<bool(std::wstring_view)> matches;
        if (!query.empty() || !extensions.empty()) matches = [&](std::wstring_view name) {
            return fw3::file_search::contains(name,query) &&
                fw3::file_search::matches_extension(name,extensions);
        };
        bool failed = false;
        const auto report = [&](std::string_view error) {
            failed = true;
            output(std::string(error) + "\n",stderr);
        };
        const auto requested = file.empty() ? std::span<const fs::path>{} : std::span(&file,1);
        for (const auto& mailbox : file_history_mailboxes(requested,file.empty(),report)) {
            try {
                Store store(mailbox.path,true,5000,Store::CacheUse::normal,
                    cached ? Store::OpenMode::readOnly : Store::OpenMode::durable);
                if (!cached) store.scan_file_history();
                const auto suffix = ",\"mailbox\":" + json_string(utf8(mailbox.path.native()));
                store.search_file_history(matches,[&](const HistoryFile& row) { write_history_file(row,suffix); },
                                          mailbox.excludedAccounts);
            } catch (const std::exception& error) { report(error.what()); }
        }
        return failed ? 1 : 0;
    }
    if (command == "accounts") {
        a.count(0,1);
        const auto accounts = mail_accounts();
        if (!a.size()) array(accounts,json_string);
        else {
            if (a[0] != "--senders") throw std::invalid_argument("Unknown accounts option");
            auto lines = mail_default_sender() + '\n';
            for (const auto& address : accounts) lines += address + '\n';
            output(lines);
        }
        return 0;
    }
    if (command == "server-account-add") {
        a.count(9,10);
        const bool keepPassword = a.size() == 10;
        if (keepPassword && a[9] != "--keep-password") throw std::invalid_argument("Expected --keep-password");
        const auto protocol = a[0];
        if (protocol != "imap" && protocol != "pop3") throw std::invalid_argument("Expected imap or pop3");
        const auto starttls = [](std::string_view mode) {
            if (mode == "starttls") return true;
            if (mode == "tls") return false;
            throw std::invalid_argument("Expected tls or starttls");
        };
        auto password = keepPassword ? std::string{} : read_utf8(L"-");
        if (password.ends_with('\n')) password.pop_back();
        if (password.ends_with('\r')) password.pop_back();
        ServerAccount server{a[1],a[2],std::move(password),a[3],a[6],
            protocol == "pop3" ? ReceiveProtocol::pop3 : ReceiveProtocol::imap,
            static_cast<unsigned>(number(a[4],1,65535)),static_cast<unsigned>(number(a[7],1,65535)),
            starttls(a[5]),starttls(a[8])};
        if (keepPassword) update_server_account(std::move(server));
        else save_server_account(server);
        return 0;
    }
    if (command == "default-sender") {
        a.count(0, 1);
        if (a.size()) mail_set_default_sender(a[0]);
        output(json_string(mail_default_sender()) + '\n');
        return 0;
    }
    if (command == "gmail-login") {
        a.count(0,1);
        output(json_string(gmail_login(a.size() ? a.path(0) : fs::path{})) + '\n');
        return 0;
    }
    if (command == "gmail-login-source") {
        a.count(0,0);
        auto source = "unavailable";
        switch (gmail_login_client_source()) {
        case GmailLoginClientSource::packaged: source = "packaged"; break;
        case GmailLoginClientSource::custom: source = "custom"; break;
        case GmailLoginClientSource::connectedAccount: source = "connected_account"; break;
        case GmailLoginClientSource::unavailable: break;
        }
        output("{\"source\":" + json_string(source) + "}\n");
        return 0;
    }
    if (command == "gmail-use-packaged-client") {
        a.count(1,1);
        if (a[0] != "--confirm") throw std::invalid_argument("Expected --confirm");
        gmail_restore_login_client();
        return 0;
    }
    if (command == "inspect") {
        a.count(1, 1);
        const auto path = a.path(0);
        bool unread{};
        const auto bytes = _wcsicmp(path.extension().c_str(), L".msg") == 0 ? read_msg(path, unread) : read_body(path);
        show_message(parse(bytes));
        return 0;
    }
    if (command == "contacts-rebuild") {
        a.count(0,0);
        std::vector<fs::path> stores;
        const auto append = [&](const fs::path& path,bool expected) {
            std::error_code error;
            if (!fs::is_regular_file(path,error)) {
                if (error && error != std::errc::no_such_file_or_directory)
                    throw std::system_error(error,"Cannot check mailbox");
                if (expected) throw std::runtime_error("Connected mailbox is unavailable: " + utf8(path.native()));
                return;
            }
            if (std::ranges::none_of(stores,[&](const auto& item) { return same_store_path(item,path); }))
                stores.push_back(path);
        };
        if (file.empty()) {
            for (const auto& path : connected_store_paths()) append(path,true);
            for (const auto& account : gmail_accounts()) append(google_store_path(account),false);
        } else append(file,true);
        if (stores.empty()) throw std::runtime_error("No readable mailbox files to rebuild the address book");
        const ConsoleCancellation cancellation;
        const auto& stop = cancellation.token;
        std::vector<std::wstring> ownAddresses;
        for (const auto& account : mail_accounts()) ownAddresses.push_back(wide(account));
        Id messages = 0;
        const auto count = fw3::contacts::rebuild([&](const fw3::contacts::ContactBatch& accept) {
            std::vector<fw3::contacts::Contact> batch;
            const auto flush = [&] {
                if (batch.empty()) return;
                accept(batch);
                batch.clear();
            };
            for (size_t i = 0; i < stores.size() && !stop.stop_requested(); ++i) {
                messages += Store::visit_contact_headers(stores[i],[&](std::string_view sender,std::string_view recipients) {
                    for (const auto header : {sender,recipients}) {
                        for (auto& contact : fw3::contacts::parse(wide(repair_korean(header))))
                            batch.push_back(std::move(contact));
                    }
                    if (batch.size() >= 1024) flush();
                },stop);
                if (!stop.stop_requested())
                    output("Scanned mailbox " + std::to_string(i + 1) + "/" + std::to_string(stores.size()) + "\n",stderr);
            }
            flush();
        },ownAddresses,stop);
        output("{\"contacts\":" + std::to_string(count) + ",\"mailboxes\":" + std::to_string(stores.size()) +
               ",\"messages\":" + std::to_string(messages) + ",\"unavailable\":0}\n");
        return 0;
    }
    if (command == "contacts-find") {
        a.count(1,2);
        const bool contains = a.size() == 2;
        if (contains && a[1] != "--contains") throw std::invalid_argument("Expected --contains");
        const auto query = wide(a[0]);
        std::vector<fw3::contacts::Contact> matches;
        if (contains) {
            auto entries = fw3::contacts::read();
            const auto indices = fw3::contacts::matching_indices(entries,query);
            matches.reserve(indices.size());
            for (const auto i : indices) matches.push_back(std::move(entries[i]));
        } else matches = fw3::contacts::suggest(query);
        array(matches,[](const auto& contact) {
            return "{\"name\":" + json_string(utf8(contact.name)) + ",\"englishName\":" +
                json_string(utf8(contact.englishName)) + ",\"organization\":" + json_string(utf8(contact.organization)) +
                ",\"email\":" + json_string(utf8(contact.email)) + ",\"company\":" + json_string(utf8(contact.company)) +
                ",\"address\":" + json_string(utf8(contact.address)) + ",\"phone1\":" + json_string(utf8(contact.phone1)) +
                ",\"phone2\":" + json_string(utf8(contact.phone2)) + ",\"hasPhoto\":" + (contact.photo.empty() ? "false" : "true") + '}';
        });
        return 0;
    }
    if (command == "document-html-text") {
        a.count(0,0);
        output(html_image_text(read_body(L"-"),{}),stdout,true);
        return 0;
    }
    if (command == "convert-storage") {
        a.count(0,0);
        const ConsoleCancellation cancellation;
        const auto result = convert_store_storage(file.empty() ? default_store_path() : file,cancellation.token);
        output("{\"before_bytes\":" + std::to_string(result.before) + ",\"after_bytes\":" +
               std::to_string(result.after) + ",\"backup\":" + json_string(utf8(result.backup.native())) + "}\n");
        return 0;
    }
    if (command == "compact") {
        a.count(1,2);
        const bool progress = a.size() == 2;
        if (progress && a[1] != "--progress") throw std::invalid_argument("Expected --progress");
        const ConsoleCancellation cancellation;
        const std::function<void(CompactProgress)> reporter = progress ? +[](CompactProgress update) {
            if (update.temporaryBytes) return;
            if (update.completed || update.total) return;
            switch (update.stage) {
            case CompactStage::copying: output("Copying mailbox pages\n",stderr); break;
            case CompactStage::compressing: output("Compressing message contents\n",stderr); break;
            case CompactStage::rebuilding: output("Removing unused mailbox pages\n",stderr); break;
            case CompactStage::indexing: output("Updating the mailbox search index\n",stderr); break;
            case CompactStage::publishing: break;
            }
        } : nullptr;
        compact_store_file(file.empty() ? default_store_path() : file,a.path(0),cancellation.token,reporter);
        return 0;
    }
    if (command == "storage-info") {
        a.count(0,1);
        if (a.size() && a[0] != "--disk") throw std::invalid_argument("Expected storage-info [--disk]");
        const auto storage = store_storage_info(file.empty() ? default_store_path() : file);
        auto json = "{\"database_bytes\":" + std::to_string(storage.databaseBytes) +
                    ",\"reusable_bytes\":" + std::to_string(storage.reusableBytes);
        if (a.size()) {
            const auto bytes = [](std::optional<Id> value) { return value ? std::to_string(*value) : "null"; };
            json += ",\"disk_bytes\":" + bytes(storage.diskBytes) + ",\"wal_bytes\":" + bytes(storage.walBytes);
        }
        output(json + "}\n");
        return 0;
    }
    if (command == "folder-unread") {
        a.count(0,0);
        const auto snapshot = Store::folder_unread_snapshot(file.empty() ? default_store_path() : file).value();
        array(snapshot.counts,[](const FolderUnreadCount& entry) {
            return "{\"folder\":" + json_string(entry.folder) + ",\"count\":" + std::to_string(entry.count) + "}";
        });
        return 0;
    }
    if (command == "folder-summary") {
        a.count(1,2);
        if (a.size() == 2 && a[1] != "--unread") throw std::invalid_argument("Expected --unread");
        const auto result = Store::browse_summaries(file.empty() ? default_store_path() : file,
            {a[0],{},a.size() == 2});
        array(result.groups,[](const DayGroup& day) {
            return "{\"day\":" + json_string(day.day) + ",\"count\":" + std::to_string(day.count) + "}";
        });
        return 0;
    }
    if (command == "default-mailbox") {
        a.count(0,1);
        if (a.size()) set_default_store_path(fs::absolute(a.path(0)));
        output(json_string(utf8(default_store_path().native())) + '\n');
        return 0;
    }
    if (command == "mailbox-read-only") {
        a.count(1,2);
        const auto path = fs::absolute(a.path(0)).lexically_normal();
        if (a.size() == 2) {
            if (a[1] != "on" && a[1] != "off") throw std::invalid_argument("Expected on or off");
            set_store_read_only(path,a[1] == "on");
        }
        output(store_is_read_only(path) ? "{\"read_only\":true}\n" : "{\"read_only\":false}\n");
        return 0;
    }
    if (command == "repair-pst-folders") {
        a.count(0,0);
        Store store(file.empty() ? default_store_path() : file,true);
        output(store.normalize_pst_folders() ? "{\"changed\":true}\n" : "{\"changed\":false}\n");
        return 0;
    }
    if (command == "cache-info") {
        a.count(0,1);
        if (a.size() && a[0] != "--interactive") throw std::invalid_argument("Expected --interactive");
        const Store store(file,true,5000,a.size() ? Store::CacheUse::interactive : Store::CacheUse::normal);
        output("{\"used_bytes\":" + std::to_string(store.cache_bytes()) +
               ",\"limit_bytes\":" + std::to_string(store.cache_limit_bytes()) + "}\n");
        return 0;
    }
    if (command == "account-check") {
        a.count(1,1);
        const auto accounts = mail_accounts();
        const auto account = a[0];
        if (std::ranges::find(accounts,account) == accounts.end()) throw std::invalid_argument("Unknown mail account");
        const ConsoleCancellation cancellation;
        const auto result = check_mail_connection(account,cancellation.token);
        const auto failed = result.issue() != ConnectionIssue::none;
        const auto advice = connection_advice(result.issue(),result.google,result.naver);
        output("{\"incoming\":" + json_string(issue_code(result.incoming)) + ",\"smtp\":" +
            json_string(issue_code(result.outgoing)) + ",\"elapsed_ms\":" + std::to_string(result.elapsedMs) +
            ",\"advice\":" + json_string(utf8(advice)) + "}\n",failed ? stderr : stdout);
        return failed ? 1 : 0;
    }
    if (command == "mail-smtp-check") {
        a.count(0,1);
        smtp_check(optional(a,0));
        output("{\"authenticated\":true}\n");
        return 0;
    }
    if (command == "gmail-check") {
        a.count(0,2);
        if (a.size() && a[0] == "--connection") {
            const ConsoleCancellation cancellation;
            const auto result = gmail_check_connection(optional(a,1),cancellation.token);
            output("{\"folders\":" + std::to_string(result.folders) + ",\"messages\":" +
                std::to_string(result.messages) + "}\n");
            return 0;
        }
        if (a.size() && a[0] == "--idle") {
            const ConsoleCancellation cancellation;
            const auto result = gmail_idle_check(optional(a,1),cancellation.token);
            output("{\"idle_advertised\":" + std::string(result.advertised ? "true" : "false") +
                ",\"idle_acknowledged\":" + (result.acknowledged ? "true" : "false") +
                ",\"connection_ms\":" + std::to_string(result.connectionMs) +
                ",\"idle_ms\":" + std::to_string(result.idleMs) +
                ",\"reconnect_ms\":" + std::to_string(result.reconnectMs) + "}\n");
            return result.advertised && !result.acknowledged ? 1 : 0;
        }
        const auto result = gmail_check(optional(a,0),optional(a,1));
        output("{\"folders\":" + std::to_string(result.folders) + ",\"messages\":" +
            std::to_string(result.messages) + ",\"sample_bytes\":" + std::to_string(result.sampleBytes) +
            ",\"attachments\":" + std::to_string(result.attachments) +
            ",\"has_body\":" + (result.hasBody ? "true" : "false") + "}\n");
        return 0;
    }
    if (command == "gmail-sync-all") {
        a.count(0,1);
        const auto accounts = gmail_accounts();
        if (!a.size() && accounts.size() != 1)
            throw std::runtime_error("Specify one connected Gmail account");
        const auto account = a.size() ? std::string(a[0]) : accounts.front();
        if (std::ranges::find(accounts,account) == accounts.end())
            throw std::runtime_error("Gmail account is not connected");
        Store target(file.empty() ? google_store_path(account) : file);
        const ConsoleCancellation cancellation;
        const auto result = gmail_sync_all(target,account,cancellation.token,[](size_t done,size_t total) {
            output("Gmail folders: " + std::to_string(done) + "/" + std::to_string(total) + '\n',stderr);
        });
        output("{\"folders\":" + std::to_string(result.folders) + ",\"failed\":" + std::to_string(result.failed) +
               ",\"mail_locations\":" + std::to_string(result.mailLocations) + "}\n");
        if (result.failed) output(result.firstError + '\n',stderr);
        return result.failed ? 1 : 0;
    }
    if (command == "mail-receive") {
        a.count(1,1);
        const auto account = std::string(a[0]);
        const auto accounts = mail_accounts();
        if (std::ranges::find(accounts,account) == accounts.end()) throw std::runtime_error("Mail account is not connected");
        Store target(receive_store(std::move(file),account));
        const ConsoleCancellation cancellation;
        print_id(mail_receive(target,account,cancellation.token));
        return 0;
    }
    if (command == "gmail-sync" || command == "mail-sync") {
        a.count(0,3);
        const bool googleOnly = command == "gmail-sync";
        const auto accounts = googleOnly ? gmail_accounts() : mail_accounts();
        const auto requested = optional(a,0);
        const auto account = requested.empty() && accounts.size() == 1 ? accounts.begin() :
            std::ranges::find_if(accounts,[&](const auto& item) { return _stricmp(item.c_str(),requested.c_str()) == 0; });
        if (account == accounts.end()) throw std::runtime_error("Specify one connected mail account");
        const auto limit = a.size() < 3 ? 100 : a[2] == "--all" ? 0 : static_cast<int>(number(a[2],1,10000));
        Store target(receive_store(std::move(file),*account,googleOnly));
        const auto sync = googleOnly ? gmail_sync : mail_sync;
        const ConsoleCancellation cancellation;
        print_id(sync(target,*account,optional(a,1),limit,cancellation.token,{},nullptr));
        return 0;
    }
    if (command == "addresses") {
        a.count(1,1);
        const auto fields = Store::read_mail_addresses(file.empty() ? default_store_path() : file,number(a[0]));
        output("{\"from\":" + json_string(fields.from) + ",\"to\":" + json_string(fields.to) +
            ",\"cc\":" + json_string(fields.cc) + ",\"bcc\":" + json_string(fields.bcc) + "}\n");
        return 0;
    }
    const bool copyBatch = command == "mail-batch" && a.size() && a[0] == "copy";
    const bool transferBatch = command == "mail-batch" && a.size() && a[0] == "move-to";
    const bool existing = command == "document-open" || command == "empty-trash" || copyBatch || transferBatch ||
        (command == "document-save" && a.size() >= 2 && a[1] != "new");
    constexpr std::array<std::string_view,4> browseCommands{"folders","list","search","search-mailbox"};
    constexpr std::array<std::string_view,8> messageReadCommands{
        "document-open","extract-parts","extract-all","extract","show","attachments","body","raw"
    };
    const bool browse = std::ranges::find(browseCommands,command) != browseCommands.end();
    bool readOnly = command == "send-status" ||
        std::ranges::find(messageReadCommands,command) != messageReadCommands.end();
    if (browse) {
        if (file.empty()) file = default_store_path();
        std::error_code error;
        // Keep the initial empty mailbox behavior of the browse commands.
        readOnly = fs::exists(file,error) || static_cast<bool>(error);
    }
    Store store(file,existing,5000,Store::CacheUse::normal,readOnly ? Store::OpenMode::readOnly : Store::OpenMode::durable);
    if (command == "document-open") {
        a.count(2, 3);
        const bool attachmentSizes = a.size() == 3;
        const bool inlineInfo = attachmentSizes && a[2] == "--inline-info";
        if (attachmentSizes && !inlineInfo && a[2] != "--attachment-sizes")
            throw std::invalid_argument("Unknown mail document option");
        const auto id = number(a[0]);
        const auto raw = store.raw(id);
        const auto mode = a[1];
        auto parsed = mode == "reply" || mode == "all" ? parse_for_reply(raw) : parse_attachment_metadata(raw);
        output(wire::encode(document_view(editing_message(store,id,mode,std::move(parsed)),sha256(raw),mode == "view"),
            attachmentSizes,inlineInfo),stdout,true);
    } else if (command == "document-save") {
        a.count(2,5);
        const bool includeRevision = a.size() >= 3 && a[2] == "--revision";
        const bool includeDocument = a.size() >= 3 && a[2] == "--document";
        const size_t option = includeRevision || includeDocument ? 3 : 2;
        const auto sourceId = number(a[0],0);
        const auto mode = a[1];
        const bool externalSource = a.size() != option;
        std::optional<Store> source;
        if (externalSource) {
            if (a.size() != option+2 || a[option] != "--source-store" ||
                (mode != "copy" && mode != "reply" && mode != "all" && mode != "forward"))
                throw std::invalid_argument("Unknown draft option");
            source.emplace(a.path(option+1),true,5000,Store::CacheUse::normal,Store::OpenMode::readOnly);
        }
        auto document = wire::decode(read_body(L"-"));
        const auto sourceDataVersion = sourceId && !externalSource ? store.data_version() : 0;
        if (source) source->begin_read();
        const auto prepared = prepare_document(source ? *source : store,sourceId,mode,std::move(document));
        source.reset();
        const auto revision = includeRevision || includeDocument ? sha256(prepared.raw) : std::string{};
        const auto payload = store.prepare_save(prepared.raw);
        const auto saved = includeDocument ?
            wire::encode(document_view(payload.indexed,revision,false),true,true) : std::string{};
        store.begin();
        try {
            if (sourceId && !externalSource) {
                if (mode == "edit") require_editable_draft(store,sourceId);
                // The transaction prevents subsequent writes. An intervening commit
                // is the only reason to read and hash the unchanged source again.
                if (store.data_version() != sourceDataVersion && sha256(store.raw(sourceId)) != prepared.sourceRevision) {
                    if (mode == "edit") draft_conflict();
                    throw std::runtime_error("The source mail changed. Open it again before saving.");
                }
                if (mode == "edit") store.remember_draft_version(sourceId,prepared.sourceRevision);
            }
            const auto id = store.save_prepared(drafts,payload,false,false,{},mode == "edit" ? sourceId : 0);
            store.commit();
            if (includeDocument) output(std::to_string(id) + "\n" + saved,stdout,true);
            else if (includeRevision) output(std::to_string(id) + " " + revision + "\n");
            else print_id(id);
        } catch (...) { store.rollback(); throw; }
    } else if (command == "folders") { a.count(0, 0); array(store.folders(), json_string); }
    else if (command == "search-index") {
        a.count(0,0);
        const ConsoleCancellation cancellation;
        output(std::to_string(store.rebuild_search(cancellation.token)) + "\n");
    }
    else if (command == "contacts-scan") {
        a.count(0,1);
        if (a.size() && a[0] != "--batch") throw std::invalid_argument("Expected contacts-scan [--batch]");
        output(std::to_string(store.scan_contacts({}, {}, a.size() != 0)) + "\n");
    }
    else if (command == "mkdir") { a.count(1, 1); store.create_folder(a[0]); }
    else if (command == "mkdir-local") { a.count(1,1); store.create_local_folder(a[0]); }
    else if (command == "rename-local") {
        a.count(2,2);
        const ConsoleCancellation cancellation;
        store.rename_local_folder(a[0],a[1],cancellation.token);
    }
    else if (command == "create-folder" || command == "rename-folder" || command == "move-folder" || command == "delete-folder") {
        const size_t required = command == "rename-folder" || command == "move-folder" ? 2 : 1;
        a.count(required,required + 1);
        const bool includeDefaultFolders = a.size() > required;
        if (includeDefaultFolders && a[required] != "--include-default")
            throw std::invalid_argument("Expected --include-default");
        if (includeDefaultFolders && (file.empty() || same_store_path(fs::absolute(file),default_store_path())))
            throw std::runtime_error("The default mailbox's standard folders are protected");
        if (command == "create-folder") store.create_mailbox_folder(a[0],includeDefaultFolders);
        else {
            const ConsoleCancellation cancellation;
            if (command == "rename-folder") store.rename_mailbox_folder(a[0],a[1],includeDefaultFolders,cancellation.token);
            else if (command == "move-folder")
                store.move_mailbox_folder(a[0],a[1] == "/" ? std::string_view{} : a[1],includeDefaultFolders,cancellation.token);
            else print_id(store.delete_mailbox_folder(a[0],includeDefaultFolders,cancellation.token));
        }
    }
    else if (command == "move-to") { a.count(3,3); store.move_between_folders(number(a[0]),a[1],a[2]); }
    else if (command == "restore") {
        a.count(1,2);
        store.restore(number(a[0]),optional(a,1));
    }
    else if (command == "empty-trash") {
        a.count(1,1);
        if (a[0] != "--confirm") throw std::invalid_argument("Expected empty-trash --confirm");
        const ConsoleCancellation cancellation;
        const auto result = store.empty_local_trash(cancellation.token);
        output("{\"deleted\":" + std::to_string(result.deleted) +
               ",\"removed_trash_copies\":" + std::to_string(result.removedCopies) +
               ",\"pending\":" + std::to_string(result.pending) + "}\n");
    }
    else if (command == "copy-local") { a.count(2,2); print_id(store.copy_to_local(number(a[0]),a[1])); }
    else if (command == "list" || command == "search" || command == "search-mailbox") {
        const bool wholeMailbox = command == "search-mailbox";
        size_t index = command == "search" ? 2 : 1;
        SearchField field{};
        if (command != "list" && a.size() > index && (a[index] == "--from" || a[index] == "--to")) {
            field = a[index++] == "--from" ? SearchField::sender : SearchField::recipients;
        }
        a.count(index, index + 2);
        const auto limit = a.size() > index ? number(a[index], 1, 10000) : 500;
        const auto offset = a.size() > index + 1 ? number(a[index + 1], 0, INT_MAX) : 0;
        array(store.list(wholeMailbox ? "" : a[0], wholeMailbox ? a[0] : command == "search" ? a[1] : "",
                         static_cast<int>(limit), static_cast<int>(offset), false, wholeMailbox, field), row_json);
    } else if (command == "extract-parts") {
        a.count(2,2);
        const auto directory = a.path(1);
        if (!fs::is_directory(directory)) throw std::invalid_argument("Attachment output directory does not exist");
        const auto id = number(a[0]);
        const auto input = read_body(L"-");
        const ConsoleCancellation cancellation;
        save_attachment_parts(store.raw(id),input,directory,cancellation.token);
    } else if (command == "extract-all") {
        a.count(2,2);
        const ConsoleCancellation cancellation;
        const auto saved = save_attachments(store.raw(number(a[0])),a.path(1),cancellation.token);
        if (cancellation.token.stop_requested())
            throw std::runtime_error("첨부 저장을 취소했습니다. 이미 저장한 파일 " + std::to_string(saved) + "개.");
        print_id(static_cast<Id>(saved));
    } else if (command == "extract") {
        a.count(3,3);
        const auto path = a.path(2);
        std::optional<ConsoleCancellation> cancellation;
        if (path != L"-") cancellation.emplace();
        const auto raw = store.raw(number(a[0]));
        const auto item = parse_attachment(raw,static_cast<size_t>(number(a[1],0)));
        if (cancellation) write_file(path,item.data,false,cancellation->token);
        else output(item.data,stdout,true);
    } else if (command == "show" || command == "attachments") {
        a.count(1,1);
        const auto id = number(a[0]);
        const auto m = parse_attachment_metadata(store.raw(id));
        if (command == "show") {
            const auto row = store.row(id);
            show_message(m, &row);
        } else array(m.attachments,attachment_json);
    } else if (command == "body") {
        a.count(1, 2);
        const auto format = a.size() == 2 ? a[1] : std::string("text");
        if (format != "text" && format != "html") throw std::invalid_argument("Body format must be text or html");
        const auto message = parse(store.raw(number(a[0])), false);
        output(format == "html" ? message.html : message.body);
    } else if (command == "raw") {
        a.count(1, 2);
        const auto bytes = store.raw(number(a[0]));
        if (a.size() == 2 && a.path(1) != L"-") write_file(a.path(1), bytes); else output(bytes, stdout, true);
    } else if (command == "import") {
        a.count(1, 2);
        const auto path = a.path(0);
        if (_wcsicmp(path.extension().c_str(), L".fw3mail") == 0) {
            if (a.size() == 2) throw std::invalid_argument("FW3 archives keep their original folders");
            const ConsoleCancellation cancellation;
            print_id(store.import_archive(path,cancellation.token));
        } else {
            const auto folder = a.size() == 2 ? a[1] : std::string(inbox);
            if (path == L"-") {
                const auto bytes = read_body(path);
                print_id(store.save(folder, bytes, folder != drafts, false, "eml:" + sha256(folder + '\n' + sha256(bytes))));
            } else print_id(store.import_message(path, folder));
        }
    } else if (command == "draft" || command == "draft-eml" || command == "reply-draft") {
        Message message;
        Id edited{};
        if (command == "draft-eml") {
            a.count(1, 2);
            const auto bytes = read_body(a.path(0));
            if (a.size() == 2) edited = number(a[1]);
            print_id(store.save(drafts, bytes, false, false, {}, edited));
            return 0;
        }
        size_t i = 0;
        std::vector<bool> quotedImages;
        std::string replyText;
        bool htmlOverride = false;
        if (command == "draft") {
            a.count(3, SIZE_MAX);
            message.to = a[0]; message.subject = a[1]; message.body = read_utf8(a.path(2));
            i = 3;
        } else {
            a.count(1, SIZE_MAX);
            const auto id = number(a[0]);
            std::string mode;
            i = 1;
            if (i < a.size() && !a[i].starts_with("--")) mode = a[i++];
            if (!mode.empty() && mode != "all" && mode != "forward") throw std::invalid_argument("Unknown reply mode");
            const auto raw = store.raw(id);
            message = reply_from_store(store,id,mode == "forward" ? parse(raw) : parse_for_reply(raw),
                mode == "all",mode == "forward");
            quotedImages = inline_image_parts(message);
        }
        while (i < a.size()) {
            const auto flag = a[i++];
            if (i >= a.size()) throw std::invalid_argument("Missing draft option value");
            if (flag == "--to" && command == "reply-draft") message.to = a[i];
            else if (flag == "--cc") message.cc = a[i];
            else if (flag == "--bcc") message.bcc = a[i];
            else if (flag == "--html") { message.html = read_utf8(a.path(i)); htmlOverride = true; }
            else if (flag == "--text" && command == "reply-draft") replyText.insert(0,read_utf8(a.path(i)));
            else if (flag == "--attach") message.attachments.push_back(attachment(a.path(i)));
            else if (flag == "--inline") {
                const auto cid = a[i++];
                for (const unsigned char ch : cid)
                    if (ch <= 32 || ch >= 127 || ch == '<' || ch == '>' || ch == '"' || ch == ',')
                        throw std::invalid_argument("Invalid Content-ID");
                if (i >= a.size() || cid.find('@') == cid.npos) throw std::invalid_argument("Expected Content-ID and image file");
                auto image = attachment(a.path(i));
                image.contentId = cid;
                image.inlinePart = true;
                message.attachments.push_back(std::move(image));
            } else if (flag == "--id" && command == "draft") edited = number(a[i]);
            else throw std::invalid_argument("Unknown draft option");
            ++i;
        }
        if (!replyText.empty()) {
            message.body.insert(0,replyText);
            if (!htmlOverride) prepend_html_text(message.html,replyText);
        }
        if (!quotedImages.empty() && htmlOverride) {
            const auto referenced = referenced_image_parts(message);
            for (size_t part = 0; part < quotedImages.size(); ++part) {
                if (quotedImages[part] && !referenced[part]) message.attachments[part] = {.derived=true};
                else if (message.html.empty()) message.attachments[part].inlinePart = false;
            }
        }
        if (std::ranges::any_of(message.attachments, [](const auto& item) { return item.inlinePart && !item.derived; }) &&
            message.html.empty())
            throw std::invalid_argument("Inline attachments require an HTML body");
        if (command == "draft") {
            if (!message.to.empty()) recipients(message.to);
            if (!message.cc.empty()) recipients(message.cc);
            if (!message.bcc.empty()) recipients(message.bcc);
        }
        if (edited) message.messageId = parse(store.raw(edited), false).messageId;
        print_id(store.save(drafts, compose(message, true), false, false, {}, edited));
    } else if (command == "read-folder") {
        a.count(1,1);
        const ConsoleCancellation cancellation;
        output(std::to_string(mark_mail_folder_read(store,a[0],cancellation.token)) + "\n");
    } else if (command == "mail-batch") {
        a.count(1,4);
        constexpr std::array names{std::string_view("read"),std::string_view("unread"),std::string_view("archive"),
            std::string_view("trash"),std::string_view("restore"),std::string_view("move"),std::string_view("restore-inbox")};
        const auto change = std::ranges::find(names,a[0]);
        if (change == names.end() && !copyBatch && !transferBatch)
            throw std::invalid_argument("Expected read, unread, archive, trash, restore, move, restore-inbox, copy or move-to");
        if (transferBatch) a.count(3,4);
        else if (copyBatch || *change == "move") a.count(3,3);
        else if (*change == "restore-inbox") a.count(2,2);
        else a.count(1,2);
        const auto input = read_body(L"-");
        std::vector<Id> ids;
        for (auto lines = std::string_view(input); !lines.empty();) {
            const auto end = lines.find('\n');
            auto line = lines.substr(0,end);
            if (line.ends_with('\r')) line.remove_suffix(1);
            if (!line.empty()) ids.push_back(number(line));
            lines.remove_prefix(end == lines.npos ? lines.size() : end + 1);
        }
        if (ids.empty()) throw std::invalid_argument("Provide at least one message ID on stdin");
        std::ranges::sort(ids);
        ids.erase(std::unique(ids.begin(),ids.end()),ids.end());
        if (transferBatch) {
            const ConsoleCancellation cancellation;
            Store source(a.path(1),true);
            const auto result = move_to_mailbox(source,store,ids,optional(a,3),a[2],false,{},cancellation.token);
            output("{\"saved\":" + std::to_string(ids.size()) + ",\"changed\":" + std::to_string(result.changed) + "}\n");
            if (!result.error.empty()) output(result.error + "\n",stderr);
            return result.changed == ids.size() && !result.cancelled && result.error.empty() ? 0 : 1;
        }
        if (copyBatch) {
            const ConsoleCancellation cancellation;
            const Store source(a.path(1),true,5000,Store::CacheUse::normal,Store::OpenMode::readOnly);
            store.copy_from_mailbox(source,ids,a[2],{},cancellation.token);
            output("{\"changed\":" + std::to_string(ids.size()) + "}\n");
            return 0;
        }
        const auto action = static_cast<MailChange>(change - names.begin());
        const auto option = optional(a,1);
        const auto source = action == MailChange::restore ? trash : option;
        const auto destination = action == MailChange::restore ? option : optional(a,2);
        const auto result = change_mail_batch(store,ids,action,source,false,{}, {}, {},destination);
        output("{\"changed\":" + std::to_string(result.changed) + "}\n");
        if (!result.error.empty()) { output(result.error + "\n",stderr); return 1; }
    } else if (command == "read" || command == "unread" || command == "flag" || command == "unflag" ||
               command == "archive" || command == "trash" || command == "restore-inbox") {
        a.count(1, 2);
        const std::string operation = command == "read" ? "unread" : command == "unflag" ? "flag" : command;
        change_mail(store,number(a[0]),operation,command != "read" && command != "unflag",{},optional(a,1));
    } else if (command == "move") { a.count(2, 2); store.move(number(a[0]), a[1]); }
    else if (command == "copy-google-mailbox") {
        a.count(2,2);
        if (file.empty()) throw std::invalid_argument("Specify a destination with --store");
        print_id(store.copy_google_mailbox(a.path(1),a[0]));
    } else if (command == "send-status") {
        a.count(1,1);
        const auto id = number(a[0]);
        const auto row = store.row(id);
        if (!row.account.empty() || (row.folder != drafts && row.folder != sent))
            throw std::runtime_error("Select a draft or sent message");
        const auto attempt = store.pending_send(id);
        const std::string status = row.folder == sent ? "sent" : !attempt ? "draft" :
            store.has_accepted_send(id) ? "acknowledged" : "pending";
        output("{\"status\":" + json_string(status) + ",\"sender\":" + json_string(attempt ? attempt->sender : "") +
               ",\"sent_date\":" + json_string(attempt ? attempt->date : "") +
               ",\"message_id\":" + json_string(attempt ? attempt->messageId : "") +
               ",\"attempt_token\":" + json_string(attempt ? attempt->token : "") + "}\n");
    } else if (command == "send-verify") {
        a.count(1,1);
        const auto result = verify_send(store,number(a[0]));
        output(result == SendVerification::recovered ? "{\"status\":\"recovered\"}\n" :
            result == SendVerification::notFound ? "{\"status\":\"not-found\"}\n" : "{\"status\":\"unavailable\"}\n");
    } else if (command == "send-resolve") {
        a.count(3,3);
        if (a[2] != "--confirmed-sent" && a[2] != "--confirmed-not-sent")
            throw std::invalid_argument("Expected --confirmed-sent or --confirmed-not-sent");
        resolve_send(store,number(a[0]),a[2] == "--confirmed-sent",optional(a,1));
    } else if (command == "send-recover") {
        a.count(1,1);
        const auto id = number(a[0]);
        if (!store.recover_accepted_send(id))
            throw std::runtime_error("확인된 발송 기록이 없습니다. 서버의 보낸 편지함을 확인하세요.");
        print_id(id);
    } else if (command == "send") {
        a.count(1,4);
        const size_t next = a.size() > 1 && a[1] != "--revision" ? 2 : 1;
        std::string revision;
        if (a.size() > next) {
            if (a.size() != next + 2 || a[next] != "--revision")
                throw std::invalid_argument("Invalid draft revision");
            revision = a[next+1];
            if (revision.size() != 64 || revision.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
                throw std::invalid_argument("Invalid draft revision");
        }
        send_mail(store,next == 2 ? a[1] : std::string_view{},number(a[0]),{},revision);
    } else throw std::invalid_argument("Unknown command. Run fw3mail --help.");
    return 0;
}
}

int wmain(int argc, wchar_t** argv) {
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stdin), _O_BINARY);
    try { return run({std::span(argv + 1, static_cast<size_t>(argc - 1))}); }
    catch (const std::invalid_argument& error) { output(std::string(error.what()) + '\n', stderr); return 2; }
    catch (const std::exception& error) { output(std::string(error.what()) + '\n', stderr); return 1; }
}
