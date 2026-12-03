#include "gmail.hpp"
#include "Fw3MailDocument.hpp"
#include "Fw3MailContacts.hpp"
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <span>
#include <stdexcept>

namespace {
using namespace mail;
constexpr std::string_view usage = R"(FW3 MailClient
Usage: fw3mail [--store <database.fw3mail>] <command>

  folders
  mkdir <folder>
  mkdir-local <Local/folder>
  rename-local <Local/old-name> <Local/new-name>
  copy-local <id> <Local/folder>
  list <folder> [limit] [offset]
  search <folder> <text> [limit] [offset]
  search-index                   Rebuild the local full-text search index
  compact <output.fw3mail>        Write a smaller copy of the current mailbox
  contacts-scan [--batch]         Resume learning contacts from the current mailbox
  contacts-find <name-or-id>       Find addresses in the shared address book (JSON)
  show <id>                       Decoded text, HTML and attachment metadata (JSON)
  inspect <file.eml|file.msg|->            Decode a message without importing it (JSON)
  body <id> [text|html]           Write the selected UTF-8 body
  raw <id> [file.eml]             Original RFC 5322/MIME bytes
  attachments <id>                Attachment names and sizes (JSON)
  file-history [--cached] [--images]  Sent and received file history (UTF-8 JSON Lines)
  extract <id> <zero-based-index> <output-file|->
  extract-parts <id> <directory>  Read one attachment index per line, write <index>.part per file
  import <file.eml|file.msg|archive.fw3mail> [folder-for-message]
  draft <to> <subject> <body.txt|-> [--html file] [--cc address] [--bcc address]
        [--attach file]... [--inline content-id file]... [--id draft-id]
  draft-eml <file.eml|-> [draft-id]
  reply-draft <id> [all|forward] [--text file] [--html file] [--to address]
  read <id> | unread <id> | flag <id> | unflag <id>
  move <id> <local-folder> | archive <id> | trash <id>
  accounts
  accounts --senders            Default sender on the first line, then one connected address per line
  default-sender [account]        Read or update the default mail sender
  document-open <id> <view|edit|copy|reply|all|forward> [--attachment-sizes|--inline-info]  Document Edit stream
  document-html-text             Read HTML from stdin and emit display text
  document-save <id|0> <edit|copy|reply|all|forward|new|recover> [--revision|--document]
     Read edited stream from stdin. --document returns an ID line followed by the saved document.
  gmail-login <desktop-client.json>   Opens the browser for Google sign-in
  gmail-sync [account|-] [folder|-] [limit|--all]
  server-account-add <imap|pop3> <email> <user> <receive-host> <port> <tls|starttls>
                     <smtp-host> <port> <tls|starttls>  Reads the password from stdin
  mail-sync [account|-] [folder|-] [limit|--all]
  send <draft-id> [account] [--revision <sha256>]
  send-recover <draft-id>        Finish a server-acknowledged send locally, without SMTP
  --help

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
    for (const unsigned char c : text) {
        if (c == '"' || c == '\\') { out += '\\'; out += static_cast<char>(c); }
        else if (c < 32) { out += "\\u00"; out += digits[c >> 4]; out += digits[c & 15]; }
        else out += static_cast<char>(c);
    }
    return out + '"';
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
    return "{\"name\":" + json_string(a.name) + ",\"type\":" + json_string(a.type) + ",\"bytes\":" + std::to_string(a.data.size()) +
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
    auto own = mail_accounts();
    auto receiving = store.row(id).account;
    const auto sender = std::ranges::find(own,receiving) != own.end() ? receiving : mail_default_sender();
    if (!all) return reply(original,sender,false,forward);
    if (!receiving.empty() && receiving != sender) own.push_back(std::move(receiving));
    return reply(original,sender,true,false,own);
}

Message editing_message(Store& store, Id id, std::string_view mode, std::string_view raw) {
    auto message = mode == "reply" || mode == "all" ? parse_for_reply(raw) : parse(raw);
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
    for (size_t i = 0; i < message.attachments.size(); ++i)
        if (readableAttachments ? !embedded[i] : !message.attachments[i].derived)
            result.attachments.push_back({static_cast<std::uint32_t>(i), message.attachments[i].name,
                static_cast<std::uint32_t>(std::min<size_t>(message.attachments[i].data.size(),UINT32_MAX - 1)),
                !embedded[i] ? std::string{} : message.attachments[i].contentId.empty() ?
                    message.attachments[i].contentLocation : message.attachments[i].contentId});
    return result;
}

Id save_document(Store& store, Id id, std::string_view mode, wire::Document document) {
    if ((id == 0) != (mode == "new") || mode == "view") throw std::invalid_argument("Invalid mail document target");
    Message message;
    if (id) {
        auto original = store.raw(id);
        const auto current = sha256(original);
        if (current != document.revision) {
            if (mode == "edit") throw std::runtime_error("FW3_DRAFT_CONFLICT: The source mail changed. Save a separate draft to keep these edits.");
            if (mode != "recover") throw std::runtime_error("The source mail changed. Open it again before saving.");
            original = store.draft_version(id,document.revision);
            if (original.empty()) throw std::runtime_error("이전 초안 원본을 찾지 못했습니다. 작성 내용은 열린 창에 남아 있습니다.");
        }
        message = editing_message(store,id,mode == "recover" ? "edit" : mode,original);
        if (mode == "edit") store.remember_draft_version(id,current,original);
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
    return store.save(drafts, compose(message, true), false, false, {}, mode == "edit" ? id : 0);
}

void print_id(Id id) { output(std::to_string(id) + '\n'); }
std::string optional(const Arguments& a, size_t i) {
    if (a.size() <= i || a[i] == "-") return {};
    return a[i];
}
int run(Arguments a) {
    fs::path file;
    if (a.size() >= 2 && a[0] == "--store") {
        file = a.path(1);
        a.args = a.args.subspan(2);
    }
    if (!a.size() || a[0] == "--help" || a[0] == "-h") { output(usage); return 0; }
    const auto command = a[0];
    a.args = a.args.subspan(1);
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
        a.count(9,9);
        const auto protocol = a[0];
        if (protocol != "imap" && protocol != "pop3") throw std::invalid_argument("Expected imap or pop3");
        const auto starttls = [](std::string_view mode) {
            if (mode == "starttls") return true;
            if (mode == "tls") return false;
            throw std::invalid_argument("Expected tls or starttls");
        };
        auto password = read_utf8(L"-");
        if (password.ends_with('\n')) password.pop_back();
        if (password.ends_with('\r')) password.pop_back();
        const ServerAccount server{a[1],a[2],std::move(password),a[3],a[6],
            protocol == "pop3" ? ReceiveProtocol::pop3 : ReceiveProtocol::imap,
            static_cast<unsigned>(number(a[4],1,65535)),static_cast<unsigned>(number(a[7],1,65535)),
            starttls(a[5]),starttls(a[8])};
        save_server_account(server);
        return 0;
    }
    if (command == "default-sender") {
        a.count(0, 1);
        if (a.size()) mail_set_default_sender(a[0]);
        output(json_string(mail_default_sender()) + '\n');
        return 0;
    }
    if (command == "gmail-login") { a.count(1, 1); output(json_string(gmail_login(a.path(0))) + '\n'); return 0; }
    if (command == "inspect") {
        a.count(1, 1);
        const auto path = a.path(0);
        bool unread{};
        const auto bytes = _wcsicmp(path.extension().c_str(), L".msg") == 0 ? read_msg(path, unread) : read_body(path);
        show_message(parse(bytes));
        return 0;
    }
    if (command == "contacts-find") {
        a.count(1,1);
        array(fw3::contacts::suggest(fw3::contacts::read(),wide(a[0])),[](const auto& contact) {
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
    if (command == "compact") {
        a.count(1,1);
        compact_store_file(file.empty() ? default_store_path() : file,a.path(0));
        return 0;
    }
    const bool existing = command == "document-open" ||
        (command == "document-save" && a.size() >= 2 && a[1] != "new");
    Store store(file, existing);
    if (command == "document-open") {
        a.count(2, 3);
        const bool attachmentSizes = a.size() == 3;
        const bool inlineInfo = attachmentSizes && a[2] == "--inline-info";
        if (attachmentSizes && !inlineInfo && a[2] != "--attachment-sizes")
            throw std::invalid_argument("Unknown mail document option");
        const auto id = number(a[0]);
        const auto raw = store.raw(id);
        output(wire::encode(document_view(editing_message(store,id,a[1],raw),sha256(raw),a[1] == "view"),
            attachmentSizes,inlineInfo),stdout,true);
    } else if (command == "document-save") {
        a.count(2, 3);
        const bool includeRevision = a.size() == 3 && a[2] == "--revision";
        const bool includeDocument = a.size() == 3 && a[2] == "--document";
        if (a.size() == 3 && !includeRevision && !includeDocument) throw std::invalid_argument("Unknown draft option");
        auto document = wire::decode(read_body(L"-"));
        store.begin();
        try {
            const auto id = save_document(store, number(a[0], 0), a[1], std::move(document));
            std::string saved;
            if (includeDocument) {
                const auto raw = store.raw(id);
                saved = wire::encode(document_view(editing_message(store,id,"edit",raw),sha256(raw),false),true,true);
            }
            const auto revision = includeRevision ? sha256(store.raw(id)) : std::string{};
            store.commit();
            if (includeDocument) output(std::to_string(id) + "\n" + saved,stdout,true);
            else if (includeRevision) output(std::to_string(id) + " " + revision + "\n");
            else print_id(id);
        } catch (...) { store.rollback(); throw; }
    } else if (command == "file-history") {
        a.count(0,2);
        bool cached = false, images = false;
        for (size_t i = 0; i < a.size(); ++i) {
            if (a[i] == "--cached" && !cached) cached = true;
            else if (a[i] == "--images" && !images) images = true;
            else throw std::invalid_argument("Use file-history [--cached] [--images]");
        }
        if (!cached) store.scan_file_history();
        store.file_history([](HistoryFile file) {
            output("{\"id\":" + std::to_string(file.id) + ",\"part\":" + std::to_string(file.part) +
                ",\"name\":" + json_string(file.name) + ",\"bytes\":" + std::to_string(file.bytes) +
                ",\"subject\":" + json_string(file.subject) + ",\"date\":" + json_string(file.date) +
                ",\"direction\":\"" + (file.outgoing ? "sent" : "received") + "\",\"embedded\":" +
                (file.embedded ? "true" : "false") + ",\"image\":" + (file.image ? "true" : "false") + "}\n");
        },{},images);
    } else if (command == "folders") { a.count(0, 0); array(store.folders(), json_string); }
    else if (command == "search-index") { a.count(0,0); output(std::to_string(store.rebuild_search({})) + "\n"); }
    else if (command == "contacts-scan") {
        a.count(0,1);
        if (a.size() && a[0] != "--batch") throw std::invalid_argument("Expected contacts-scan [--batch]");
        output(std::to_string(store.scan_contacts({}, {}, a.size() != 0)) + "\n");
    }
    else if (command == "mkdir") { a.count(1, 1); store.create_folder(a[0]); }
    else if (command == "mkdir-local") { a.count(1,1); store.create_local_folder(a[0]); }
    else if (command == "rename-local") { a.count(2,2); store.rename_local_folder(a[0],a[1]); }
    else if (command == "copy-local") { a.count(2,2); print_id(store.copy_to_local(number(a[0]),a[1])); }
    else if (command == "list" || command == "search") {
        const size_t index = command == "search" ? 2 : 1;
        a.count(index, index + 2);
        const auto limit = a.size() > index ? number(a[index], 1, 10000) : 500;
        const auto offset = a.size() > index + 1 ? number(a[index + 1], 0, INT_MAX) : 0;
        array(store.list(a[0], index == 2 ? a[1] : "", static_cast<int>(limit), static_cast<int>(offset)), row_json);
    } else if (command == "extract-parts") {
        a.count(2,2);
        const auto directory = a.path(1);
        if (!fs::is_directory(directory)) throw std::invalid_argument("Attachment output directory does not exist");
        const auto message = parse(store.raw(number(a[0])));
        const auto input = read_body(L"-");
        std::vector<std::pair<size_t,fs::path>> files;
        std::vector<bool> selected(message.attachments.size());
        for (std::string_view pending(input); !pending.empty();) {
            const auto end = pending.find('\n');
            auto line = pending.substr(0,end);
            if (line.ends_with('\r')) line.remove_suffix(1);
            const auto index = static_cast<size_t>(number(line,0));
            if (index >= message.attachments.size() || selected[index])
                throw std::invalid_argument("Invalid or duplicate attachment index");
            auto path = directory / (std::to_wstring(index) + L".part");
            if (fs::exists(path)) throw std::invalid_argument("Attachment output file already exists");
            selected[index] = true;
            files.emplace_back(index,std::move(path));
            if (end == pending.npos) break;
            pending.remove_prefix(end+1);
        }
        size_t written{};
        try {
            for (const auto& [index,path] : files) {
                write_file(path,message.attachments[index].data);
                ++written;
            }
        } catch (...) {
            for (size_t i=0; i<written; ++i) {
                std::error_code error;
                fs::remove(files[i].second,error);
            }
            throw;
        }
    } else if (command == "show" || command == "attachments" || command == "extract") {
        a.count(command == "extract" ? 3 : 1, command == "extract" ? 3 : 1);
        const auto id = number(a[0]);
        const auto m = parse(store.raw(id));
        if (command == "show") {
            const auto row = store.row(id);
            show_message(m, &row);
        } else if (command == "attachments") array(m.attachments, attachment_json);
        else {
            const auto index = number(a[1], 0);
            if (static_cast<std::uint64_t>(index) >= m.attachments.size()) throw std::invalid_argument("Attachment index does not exist");
            const auto& bytes = m.attachments[static_cast<size_t>(index)].data;
            if (a.path(2) == L"-") output(bytes, stdout, true);
            else write_file(a.path(2), bytes);
        }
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
            print_id(store.import_archive(path));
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
    } else if (command == "read" || command == "unread" || command == "flag" || command == "unflag" ||
               command == "archive" || command == "trash") {
        a.count(1, 1);
        const std::string operation = command == "read" ? "unread" : command == "unflag" ? "flag" : command;
        change_mail(store, number(a[0]), operation, command != "read" && command != "unflag");
    } else if (command == "move") { a.count(2, 2); store.move(number(a[0]), a[1]); }
    else if (command == "gmail-sync" || command == "mail-sync") {
        a.count(0, 3);
        const auto limit = a.size() < 3 ? 100 : a[2] == "--all" ? 0 : static_cast<int>(number(a[2], 1, 10000));
        const auto sync = command == "mail-sync" ? mail_sync : gmail_sync;
        print_id(sync(store, optional(a, 0), optional(a, 1), limit, {}));
    } else if (command == "send-recover") {
        a.count(1,1);
        const auto id = number(a[0]);
        if (!store.recover_accepted_send(id))
            throw std::runtime_error("확인된 발송 기록이 없습니다. 서버의 보낸 편지함을 확인하세요.");
        print_id(id);
    } else if (command == "send") {
        a.count(1,4);
        const size_t next = a.size() > 1 && a[1] != "--revision" ? 2 : 1;
        std::string_view revision;
        if (a.size() > next) {
            if (a.size() != next + 2 || a[next] != "--revision" || a[next+1].size() != 64 ||
                a[next+1].find_first_not_of("0123456789abcdefABCDEF") != std::string_view::npos)
                throw std::invalid_argument("Invalid draft revision");
            revision = a[next+1];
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
