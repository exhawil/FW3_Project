#include "../mail.hpp"
#include <windows.h>
#include <bcrypt.h>
#include <libpff.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <memory>
#include <stdexcept>

namespace {
using namespace mail;
std::atomic_bool cancelRequested{};

BOOL WINAPI conversion_control(DWORD event) {
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT) return FALSE;
    cancelRequested.store(true,std::memory_order_relaxed);
    return TRUE;
}

class ConversionCancelled {};

void check_cancelled() {
    if (cancelRequested.load(std::memory_order_relaxed)) throw ConversionCancelled{};
}

struct Progress {
    bool enabled{};
    ULONGLONG next{};

    bool due() {
        if (!enabled) return false;
        const auto now = GetTickCount64();
        if (now < next) return false;
        next = now+1000;
        return true;
    }
};

class PstReadError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};
class Error {
public:
    ~Error() { libpff_error_free(&error); }
    libpff_error_t** out() { return &error; }
    int checked(int result, const char* operation) const {
        if (result >= 0) return result;
        char detail[4096]{};
        if (error && libpff_error_backtrace_sprint(error, detail, sizeof(detail)) < 0)
            libpff_error_sprint(error, detail, sizeof(detail));
        throw PstReadError(std::string(operation) + (detail[0] ? ": " : "") + detail);
    }
private:
    libpff_error_t* error{};
};
struct FreeItem {
    void operator()(libpff_item_t* item) const { libpff_item_free(&item, nullptr); }
};
using Item = std::unique_ptr<libpff_item_t, FreeItem>;
struct FreeFile {
    void operator()(libpff_file_t* file) const { libpff_file_free(&file, nullptr); }
};
using File = std::unique_ptr<libpff_file_t, FreeFile>;

template<class Size, class Read>
std::string string_value(Size size, Read read) {
    Error error;
    size_t count{};
    if (!error.checked(size(&count, error.out()), "Could not determine PST property size") || !count) return {};
    if (count > maxMessageBytes) throw std::runtime_error("PST property exceeds message size limit");
    std::string out(count, '\0');
    if (!error.checked(read(reinterpret_cast<uint8_t*>(out.data()), out.size(), error.out()), "Could not read PST property"))
        return {};
    while (out.ends_with('\0')) out.pop_back();
    return out;
}
std::string item_field(libpff_item_t* item, int index, uint32_t tag) {
    return string_value(
        [&](auto* size, auto* error) { return libpff_item_get_entry_value_utf8_string_size(item, index, tag, size, 0, error); },
        [&](auto* bytes, auto size, auto* error) {
            return libpff_item_get_entry_value_utf8_string(item, index, tag, bytes, size, 0, error);
        });
}
std::string recover_unicode_field(libpff_item_t* item, uint32_t tag) {
    Error error;
    libpff_record_set_t* rawSet{};
    if (!error.checked(libpff_item_get_record_set_by_index(item, 0, &rawSet, error.out()),
                       "Could not read PST property record")) return {};
    const auto freeSet = [](libpff_record_set_t* set) { libpff_record_set_free(&set, nullptr); };
    const std::unique_ptr<libpff_record_set_t, decltype(freeSet)> set(rawSet, freeSet);
    libpff_record_entry_t* rawEntry{};
    if (!error.checked(libpff_record_set_get_entry_by_type(set.get(), tag, LIBPFF_VALUE_TYPE_STRING_UNICODE,
                                                         &rawEntry, 0, error.out()),
                       "Could not find PST Unicode property")) return {};
    const auto freeEntry = [](libpff_record_entry_t* entry) { libpff_record_entry_free(&entry, nullptr); };
    const std::unique_ptr<libpff_record_entry_t, decltype(freeEntry)> entry(rawEntry, freeEntry);
    size_t bytes{};
    error.checked(libpff_record_entry_get_data_size(entry.get(), &bytes, error.out()),
                  "Could not determine PST Unicode property size");
    if (!bytes) return {};
    if (bytes > maxMessageBytes) throw std::runtime_error("PST property exceeds message size limit");

    // Windows stores wchar_t in UTF-16LE, matching the PST Unicode property.
    std::wstring value((bytes + 1) / 2, L'\0');
    error.checked(libpff_record_entry_get_data(entry.get(), reinterpret_cast<uint8_t*>(value.data()), bytes, error.out()),
                  "Could not read PST Unicode property");
    if (bytes % 2) value.back() = L'\ufffd';
    while (value.ends_with(L'\0')) value.pop_back();
    std::wstring_view decoded = value;
    if (decoded.starts_with(L'\ufeff')) decoded.remove_prefix(1);
    // mail::utf8 uses WideCharToMultiByte without WC_ERR_INVALID_CHARS on Windows.
    auto result = utf8(decoded);
    if (result.size() > maxMessageBytes) throw std::runtime_error("PST property exceeds message size limit");
    return result;
}
void warn_field(uint32_t messageId, uint32_t tag, int record, const char* outcome, const PstReadError& error) {
    std::string_view cause = error.what();
    cause = cause.substr(0, cause.find_first_of("\r\n"));
    fprintf(stderr, "Warning: PST message 0x%08x, property 0x%04x, record %d: %s. %.*s\n",
            messageId, tag, record, outcome, static_cast<int>(cause.size()), cause.data());
}
std::string optional_item_field(libpff_item_t* item, int index, uint32_t tag, uint32_t messageId) {
    try {
        return item_field(item, index, tag);
    } catch (const PstReadError& error) {
        warn_field(messageId, tag, index, "unreadable property omitted", error);
        return {};
    }
}
std::string message_field(libpff_item_t* item, uint32_t tag, uint32_t messageId, std::string_view headerFallback = {}) {
    try {
        return string_value(
            [&](auto* size, auto* error) { return libpff_message_get_entry_value_utf8_string_size(item, tag, size, error); },
            [&](auto* bytes, auto size, auto* error) {
                return libpff_message_get_entry_value_utf8_string(item, tag, bytes, size, error);
            });
    } catch (const PstReadError& messageError) {
        // The item accessor uses the PST's default code page instead of the message's code page.
        try {
            auto value = item_field(item, 0, tag);
            if (!value.empty()) {
                warn_field(messageId, tag, 0, "property read using the PST default code page", messageError);
                return value;
            }
        } catch (const PstReadError&) {
            // Try the transport header or raw Unicode property below.
        }
        if (!headerFallback.empty()) {
            warn_field(messageId, tag, 0, "property recovered from the mail header", messageError);
            return std::string(headerFallback);
        }
        try {
            auto value = recover_unicode_field(item, tag);
            if (!value.empty()) {
                warn_field(messageId, tag, 0, "property recovered with replacement for invalid UTF-16", messageError);
                return value;
            }
        } catch (const PstReadError&) {
            // Report the failure from the original message accessor.
        }
        warn_field(messageId, tag, 0, "unreadable property omitted", messageError);
        return {};
    }
}
template<class Size, class Read>
std::string item_text(libpff_item_t* item, Size size, Read read) {
    return string_value(
        [&](auto* count, auto* error) { return size(item, count, error); },
        [&](auto* bytes, auto count, auto* error) { return read(item, bytes, count, error); });
}
std::string address(std::string_view label, std::string_view email) {
    if (email.find('@') == email.npos) return std::string(label.empty() ? email : label);
    if (label.empty() || label == email) return std::string(email);
    std::string out = "\"";
    for (const auto c : label) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\" <" + std::string(email) + '>';
}
void add(std::string& addresses, const std::string& value) {
    if (value.empty()) return;
    if (!addresses.empty()) addresses += ", ";
    addresses += value;
}

Message read_message(libpff_item_t* item, uint32_t messageId, unsigned depth, int& references) {
    check_cancelled();
    if (depth > 12) throw std::runtime_error("PST embedded message nesting exceeds limit");
    Error error;
    const auto field = [&](uint32_t tag) { return message_field(item, tag, messageId); };
    auto result = parse(field(LIBPFF_ENTRY_TYPE_MESSAGE_TRANSPORT_HEADERS) + "\r\n\r\n", false);
    if (auto subject = message_field(item, LIBPFF_ENTRY_TYPE_MESSAGE_SUBJECT, messageId, result.subject); !subject.empty())
        result.subject = std::move(subject);
    if (result.messageId.empty()) result.messageId = field(0x1035);
    if (result.from.empty()) {
        auto sender = field(0x5d01);
        if (sender.empty()) sender = field(LIBPFF_ENTRY_TYPE_MESSAGE_SENDER_EMAIL_ADDRESS);
        result.from = address(field(LIBPFF_ENTRY_TYPE_MESSAGE_SENDER_NAME), sender);
    }
    if (result.date.empty()) {
        uint64_t date{};
        error.checked(libpff_message_get_client_submit_time(item, &date, error.out()), "Could not read PST submission time");
        if (!date) error.checked(libpff_message_get_delivery_time(item, &date, error.out()), "Could not read PST delivery time");
        result.date = filetime_date(date);
    }
    result.body = item_text(item, libpff_message_get_plain_text_body_size, libpff_message_get_plain_text_body);
    result.html = item_text(item, libpff_message_get_html_body_size, libpff_message_get_html_body);
    if (result.body.empty() && result.html.empty()) {
        auto rtf = item_text(item, libpff_message_get_rtf_body_size, libpff_message_get_rtf_body);
        if (!rtf.empty()) result.attachments.push_back({"body.rtf", "text/rtf", std::move(rtf)});
    }
    libpff_item_t* raw{};
    if (error.checked(libpff_message_get_recipients(item, &raw, error.out()), "Could not read PST recipients")) {
        const Item recipients(raw);
        int count{};
        error.checked(libpff_item_get_number_of_record_sets(recipients.get(), &count, error.out()), "Could not enumerate PST recipients");
        std::string to, cc, bcc;
        for (int i = 0; i < count; ++i) {
            check_cancelled();
            uint32_t role{};
            error.checked(libpff_recipients_get_type(recipients.get(), i, &role, error.out()), "Could not read PST recipient type");
            auto email = optional_item_field(recipients.get(), i, 0x39fe, messageId);
            if (email.empty()) email = optional_item_field(recipients.get(), i, LIBPFF_ENTRY_TYPE_EMAIL_ADDRESS, messageId);
            add(role == 3 ? bcc : role == 2 ? cc : to,
                address(optional_item_field(recipients.get(), i, LIBPFF_ENTRY_TYPE_DISPLAY_NAME, messageId), email));
        }
        if (result.to.empty()) result.to = std::move(to);
        if (result.cc.empty()) result.cc = std::move(cc);
        if (result.bcc.empty()) result.bcc = std::move(bcc);
    }
    if (result.to.empty()) result.to = field(0x0e04);
    if (result.cc.empty()) result.cc = field(0x0e03);
    if (result.bcc.empty()) result.bcc = field(0x0e02);
    int count{};
    error.checked(libpff_message_get_number_of_attachments(item, &count, error.out()), "Could not count PST attachments");
    size_t budget = maxMessageBytes;
    for (int i = 0; i < count; ++i) {
        check_cancelled();
        raw = nullptr;
        error.checked(libpff_message_get_attachment(item, i, &raw, error.out()), "Could not read PST attachment");
        const Item part(raw);
        const auto part_field = [&](uint32_t tag) { return optional_item_field(part.get(), 0, tag, messageId); };
        auto name = part_field(0x3707);
        if (name.empty()) name = part_field(0x3704);
        auto type = part_field(0x370e);
        int method{};
        error.checked(libpff_attachment_get_type(part.get(), &method, error.out()), "Could not read PST attachment type");
        std::string bytes;
        if (method == LIBPFF_ATTACHMENT_TYPE_ITEM) {
            raw = nullptr;
            error.checked(libpff_attachment_get_item(part.get(), &raw, error.out()), "Could not read embedded PST mail");
            if (!raw) throw std::runtime_error("Embedded PST mail is unavailable");
            const Item embedded(raw);
            bytes = compose(read_message(embedded.get(), messageId, depth + 1, references), true);
            if (name.empty()) name = "message.eml";
            if (name.ends_with(".msg")) name.replace(name.size() - 4, 4, ".eml");
            type = "message/rfc822";
        } else if (method == LIBPFF_ATTACHMENT_TYPE_DATA) {
            size64_t length{};
            error.checked(libpff_attachment_get_data_size(part.get(), &length, error.out()), "Could not read PST attachment size");
            if (length > budget) throw std::runtime_error("PST attachment exceeds message size limit");
            bytes.resize(static_cast<size_t>(length));
            for (size_t pos = 0; pos < bytes.size();) {
                check_cancelled();
                const auto got = libpff_attachment_data_read_buffer(part.get(), reinterpret_cast<uint8_t*>(bytes.data() + pos),
                    std::min<size_t>(bytes.size() - pos, 1024 * 1024), error.out());
                if (got <= 0) throw std::runtime_error("Could not read complete PST attachment");
                pos += static_cast<size_t>(got);
            }
        } else {
            ++references;
            bytes = "PST attachment reference only.\r\n" + name + "\r\n";
            for (const auto tag : {0x370du, 0x3708u}) {
                if (const auto path = part_field(tag); !path.empty()) bytes += path + "\r\n";
            }
            name += ".reference.txt";
            type = "text/plain";
        }
        if (bytes.size() > budget) throw std::runtime_error("PST attachments exceed message size limit");
        budget -= bytes.size();
        auto contentId = part_field(0x3712);
        auto location = part_field(0x3713);
        const bool inlinePart = !contentId.empty() || !location.empty();
        result.attachments.push_back({name.empty() ? "attachment" : name, type, std::move(bytes),
                                      std::move(contentId), std::move(location), inlinePart});
    }
    return result;
}
struct Counts { int messages{}, folders{}, skipped{}, references{}; };

uint32_t ipm_root_id(libpff_file_t* file) {
    Error error;
    libpff_item_t* raw{};
    if (libpff_file_get_message_store(file,&raw,error.out()) != 1) return 0;
    const Item messageStore(raw);
    libpff_record_set_t* rawSet{};
    if (libpff_item_get_record_set_by_index(messageStore.get(),0,&rawSet,error.out()) != 1) return 0;
    const auto freeSet = [](libpff_record_set_t* set) { libpff_record_set_free(&set,nullptr); };
    const std::unique_ptr<libpff_record_set_t,decltype(freeSet)> set(rawSet,freeSet);
    libpff_record_entry_t* rawEntry{};
    constexpr uint32_t ipmSubtreeEntryId = 0x35e0;
    if (libpff_record_set_get_entry_by_type(set.get(),ipmSubtreeEntryId,LIBPFF_VALUE_TYPE_BINARY_DATA,
                                           &rawEntry,0,error.out()) != 1) return 0;
    const auto freeEntry = [](libpff_record_entry_t* entry) { libpff_record_entry_free(&entry,nullptr); };
    const std::unique_ptr<libpff_record_entry_t,decltype(freeEntry)> entry(rawEntry,freeEntry);
    size_t length{};
    std::array<uint8_t,24> entryId{};
    if (libpff_record_entry_get_data_size(entry.get(),&length,error.out()) != 1 || length != entryId.size() ||
        libpff_record_entry_get_data(entry.get(),entryId.data(),entryId.size(),error.out()) != 1) return 0;
    // MS-PST 2.4.3.2: the folder NID is the final four little-endian bytes.
    const auto nid = uint32_t(entryId[20]) | (uint32_t(entryId[21]) << 8) |
        (uint32_t(entryId[22]) << 16) | (uint32_t(entryId[23]) << 24);
    return (nid & 0x1f) == 2 ? nid : 0;
}

struct Subfolder { Item item; std::string name; };

std::vector<Subfolder> subfolders(libpff_item_t* folder) {
    Error error;
    int count{};
    error.checked(libpff_folder_get_number_of_sub_folders(folder,&count,error.out()),"Could not enumerate PST folders");
    std::vector<Subfolder> result;
    for (int i = 0; i < count; ++i) {
        check_cancelled();
        libpff_item_t* raw{};
        error.checked(libpff_folder_get_sub_folder(folder,i,&raw,error.out()),"Could not open PST folder");
        Item child(raw);
        auto name = item_text(child.get(),libpff_folder_get_utf8_name_size,libpff_folder_get_utf8_name);
        if (name.empty()) name = "[Folder " + std::to_string(i + 1) + "]";
        result.push_back({std::move(child),std::move(name)});
    }
    return result;
}

libpff_item_t* promotable_subtree(const std::vector<Subfolder>& siblings,uint32_t ipmRoot) {
    if (!ipmRoot) return nullptr;
    Error error;
    for (const auto& subfolder : siblings) {
        uint32_t id{};
        error.checked(libpff_item_get_identifier(subfolder.item.get(),&id,error.out()),"Could not identify PST folder");
        if (id != ipmRoot) continue;
        // Keep the original nesting if moving a folder would merge it with another branch.
        for (const auto& child : subfolders(subfolder.item.get())) {
            if (std::ranges::any_of(siblings,[&](const auto& sibling) {
                return _stricmp(sibling.name.c_str(),child.name.c_str()) == 0 ||
                    sibling.name.starts_with(child.name + '/') || child.name.starts_with(sibling.name + '/');
            })) return nullptr;
        }
        return subfolder.item.get();
    }
    return nullptr;
}

void visit(Store& store, libpff_item_t* folder, const std::string& path, const std::string& fingerprint,
           unsigned depth, Counts& counts,Progress& progress,uint32_t ipmRoot = 0,const std::string& promoteTo = {}) {
    check_cancelled();
    if (depth > 100) throw std::runtime_error("PST folder nesting exceeds limit");
    Error error;
    bool storedFolder = promoteTo.empty();
    if (storedFolder) {
        store.create_folder(path);
        ++counts.folders;
    }
    int count{};
    error.checked(libpff_folder_get_number_of_sub_messages(folder, &count, error.out()), "Could not enumerate PST messages");
    for (int i = 0; i < count; ++i) {
        check_cancelled();
        libpff_item_t* raw{};
        error.checked(libpff_folder_get_sub_message(folder, i, &raw, error.out()), "Could not open PST message");
        const Item item(raw);
        uint8_t type{};
        error.checked(libpff_item_get_type(item.get(), &type, error.out()), "Could not identify PST item");
        if (type != LIBPFF_ITEM_TYPE_EMAIL && type != LIBPFF_ITEM_TYPE_EMAIL_SMIME) { ++counts.skipped; continue; }
        uint32_t id{}, flags{}, followUp{};
        error.checked(libpff_item_get_identifier(item.get(), &id, error.out()), "Could not identify PST message");
        error.checked(libpff_item_get_entry_value_32bit(item.get(), 0, 0x0e07, &flags, 0, error.out()), "Could not read PST status");
        error.checked(libpff_item_get_entry_value_32bit(item.get(), 0, 0x1090, &followUp, 0, error.out()), "Could not read PST flag");
        const auto rawMessage = compose(read_message(item.get(), id, 0, counts.references), true);
        store.save(path, rawMessage, !(flags & 1), followUp == 2, "pst:" + fingerprint + ":" + std::to_string(id));
        if (!storedFolder) {
            ++counts.folders;
            storedFolder = true;
        }
        ++counts.messages;
        if (progress.due()) {
            fprintf(stderr,"Converting PST: %d messages, %d folders\n",counts.messages,counts.folders);
            fflush(stderr);
        }
    }
    const auto children = subfolders(folder);
    const auto promote = promotable_subtree(children,ipmRoot);
    const auto& childParent = promoteTo.empty() ? path : promoteTo;
    for (const auto& child : children) {
        visit(store,child.item.get(),childParent + '/' + child.name,fingerprint,depth + 1,counts,progress,0,
            child.item.get() == promote ? path : std::string{});
    }
}
std::string identity(const fs::path& input,Progress& progress) {
    BCRYPT_HASH_HANDLE raw{};
    std::array<unsigned char, 32> digest{};
    if (BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &raw, nullptr, 0, nullptr, 0, 0) < 0)
        throw std::runtime_error("Could not initialize PST fingerprint");
    const std::unique_ptr<void, decltype(&BCryptDestroyHash)> hash(raw, BCryptDestroyHash);
    std::ifstream file(input, std::ios::binary);
    if (!file) throw std::runtime_error("Could not open PST file");
    std::vector<unsigned char> chunk(1024 * 1024);
    unsigned long long read{};
    while (file) {
        check_cancelled();
        file.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(chunk.size()));
        if (BCryptHashData(hash.get(), chunk.data(), static_cast<ULONG>(file.gcount()), 0) < 0)
            throw std::runtime_error("Could not fingerprint PST file");
        read += static_cast<unsigned long long>(file.gcount());
        if (progress.due()) {
            fprintf(stderr,"Checking PST: %llu bytes read\n",read);
            fflush(stderr);
        }
    }
    if (!file.eof() || file.bad() || BCryptFinishHash(hash.get(), digest.data(), static_cast<ULONG>(digest.size()), 0) < 0)
        throw std::runtime_error("Could not finish PST fingerprint");
    return base64({reinterpret_cast<const char*>(digest.data()), digest.size()});
}
void convert(const fs::path& source, const fs::path& output,Progress& progress) {
    if (_wcsicmp(output.extension().c_str(), L".fw3mail") != 0) throw std::runtime_error("Output must end in .fw3mail");
    if (fs::exists(output)) throw std::runtime_error("Output already exists");
    const auto fingerprint = identity(source,progress);
    check_cancelled();
    Error error;
    libpff_file_t* rawFile{};
    error.checked(libpff_file_initialize(&rawFile, error.out()), "Could not initialize PST");
    const File file(rawFile);
    error.checked(libpff_file_open_wide(file.get(), source.c_str(), LIBPFF_OPEN_READ, error.out()), "Could not open PST");
    uint8_t type{};
    error.checked(libpff_file_get_content_type(file.get(), &type, error.out()), "Could not identify PST file type");
    if (type != LIBPFF_FILE_CONTENT_TYPE_PST) throw std::runtime_error("Input must be a PST file");
    libpff_item_t* raw{};
    error.checked(libpff_file_get_root_folder(file.get(), &raw, error.out()), "Could not read PST root folder");
    if (!raw) throw std::runtime_error("PST has no root folder");
    const Item root(raw);
    auto temporary = output;
    temporary += L"." + wide(random_hex(12)) + L".tmp";
    write_file(temporary, "");
    Counts counts;
    try {
        {
            Store store(temporary,false,5000,Store::CacheUse::normal,Store::OpenMode::newStagingArchive);
            store.begin();
            if (progress.enabled) {
                fputs("Converting PST: folders and messages\n",stderr);
                fflush(stderr);
            }
            visit(store,root.get(),"PST/" + utf8(source.stem().wstring()),fingerprint,0,counts,progress,ipm_root_id(file.get()));
            check_cancelled();
            store.normalize_pst_folders();
            check_cancelled();
            store.commit();
        }
        if (fs::exists(temporary.wstring() + L"-wal"))
            throw std::runtime_error("Could not finish the converted archive");
        const HANDLE staged = CreateFileW(temporary.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,
                                          OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (staged == INVALID_HANDLE_VALUE) throw std::runtime_error("Could not open the converted archive for flushing");
        const auto flushed = FlushFileBuffers(staged);
        CloseHandle(staged);
        if (!flushed) throw std::runtime_error("Could not flush the converted archive to disk");
        check_cancelled();
        if (!MoveFileExW(temporary.c_str(), output.c_str(), MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("Could not publish converted archive (check whether it already exists)");
    } catch (...) {
        DeleteFileW(temporary.c_str());
        DeleteFileW((temporary.wstring() + L"-wal").c_str());
        DeleteFileW((temporary.wstring() + L"-shm").c_str());
        throw;
    }
    printf("{\"messages\":%d,\"folders\":%d,\"nonMailItemsSkipped\":%d,\"referenceAttachments\":%d}\n",
           counts.messages, counts.folders, counts.skipped, counts.references);
}
}

int wmain(int argc, wchar_t** argv) {
    constexpr auto usage = "Usage: fw3pstconvert [--progress] <source.pst> <output.fw3mail>\n";
    if (argc == 2 && (std::wstring_view(argv[1]) == L"--help" || std::wstring_view(argv[1]) == L"-h")) {
        fputs(usage,stdout);
        puts("--progress displays progress on stderr. Ctrl+C cancels conversion.");
        return 0;
    }
    Progress progress{argc > 1 && std::wstring_view(argv[1]) == L"--progress"};
    const int input = progress.enabled ? 2 : 1;
    if (argc != input + 2) { fputs(usage,stderr); return 2; }
    SetConsoleCtrlHandler(nullptr,FALSE);
    SetConsoleCtrlHandler(conversion_control,TRUE);
    try { convert(fs::absolute(argv[input]),fs::absolute(argv[input+1]),progress); return 0; }
    catch (const ConversionCancelled&) { fputs("PST conversion cancelled.\n",stderr); return 130; }
    catch (const std::exception& error) { fprintf(stderr, "%s\n", error.what()); return 1; }
}
