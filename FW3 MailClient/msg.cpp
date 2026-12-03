#include "mail.hpp"
#include <windows.h>
#include <objbase.h>
#include <cstring>
#include <memory>
#include <stdexcept>

namespace mail {
namespace {
template<class T> struct Release {
    void operator()(T* p) const { if (p) p->Release(); }
};
template<class T> using Com = std::unique_ptr<T, Release<T>>;
constexpr DWORD readMode = STGM_READ | STGM_SHARE_EXCLUSIVE;

std::string stream(IStorage* storage, const wchar_t* name) {
    IStream* raw{};
    const auto status = storage->OpenStream(name, nullptr, readMode, 0, &raw);
    if (status == STG_E_FILENOTFOUND) return {};
    if (FAILED(status)) throw std::runtime_error("Could not open MSG property");
    const Com<IStream> input(raw);
    STATSTG stat{};
    if (FAILED(input->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.QuadPart > maxMessageBytes)
        throw std::runtime_error("MSG property exceeds size limit");
    std::string out(static_cast<size_t>(stat.cbSize.QuadPart), '\0');
    ULONG count{};
    if (FAILED(input->Read(out.data(), static_cast<ULONG>(out.size()), &count)) || count != out.size())
        throw std::runtime_error("Could not read MSG property");
    return out;
}
Com<IStorage> storage(IStorage* parent, const wchar_t* name) {
    IStorage* raw{};
    if (FAILED(parent->OpenStorage(name, nullptr, readMode, nullptr, 0, &raw)))
        throw std::runtime_error("Could not open MSG substorage");
    return Com<IStorage>(raw);
}
std::string property(IStorage* item, unsigned tag) {
    wchar_t name[32]{};
    swprintf_s(name, L"__substg1.0_%08X", tag);
    return stream(item, name);
}
std::uint64_t fixed(std::string_view properties, size_t header, unsigned tag) {
    for (size_t i = header; i + 16 <= properties.size(); i += 16) {
        unsigned current{};
        memcpy(&current, properties.data() + i, sizeof(current));
        if (current != tag) continue;
        std::uint64_t value{};
        memcpy(&value, properties.data() + i + 8, (tag & 0xffff) == 0x0040 ? 8 : 4);
        return value;
    }
    return 0;
}
std::string decode(std::string bytes, UINT cp) {
    if (bytes.starts_with("\xef\xbb\xbf")) { bytes.erase(0, 3); cp = CP_UTF8; }
    if (bytes.starts_with("\xff\xfe")) { bytes.erase(0, 2); cp = 1200; }
    if (bytes.starts_with("\xfe\xff")) { bytes.erase(0, 2); cp = 1201; }
    if (cp == 1200 || cp == 1201) {
        std::wstring chars;
        chars.reserve(bytes.size() / 2);
        const bool big = cp == 1201;
        for (size_t i = 0; i + 1 < bytes.size(); i += 2) {
            const auto c = static_cast<wchar_t>(static_cast<unsigned char>(bytes[i + big]) |
                                               (static_cast<unsigned char>(bytes[i + !big]) << 8));
            if (!c) break;
            chars += c;
        }
        return utf8(chars);
    }
    while (bytes.ends_with('\0')) bytes.pop_back();
    if (bytes.empty()) return {};
    if (!IsValidCodePage(cp)) cp = 1252;
    const auto length = static_cast<int>(bytes.size());
    const auto count = MultiByteToWideChar(cp, 0, bytes.data(), length, nullptr, 0);
    std::wstring out(count, L'\0');
    if (count) MultiByteToWideChar(cp, 0, bytes.data(), length, out.data(), count);
    return utf8(out);
}
std::string text(IStorage* item, unsigned id, UINT cp) {
    auto value = property(item, id << 16 | 0x001f);
    if (!value.empty()) return decode(std::move(value), 1200);
    return decode(property(item, id << 16 | 0x001e), cp);
}
std::string address(std::string_view name, std::string_view email) {
    if (email.find('@') == email.npos) return std::string(name.empty() ? email : name);
    if (name.empty() || email == name) return std::string(email);
    std::string out = "\"";
    for (const char c : name) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\" <" + std::string(email) + '>';
}
void append(std::string& field, const std::string& value) {
    if (value.empty()) return;
    if (!field.empty()) field += ", ";
    field += value;
}
Message read_storage(IStorage* root, unsigned depth, UINT cp, bool& unread) {
    if (depth > 12) throw std::runtime_error("MSG attachment nesting exceeds limit");
    const auto properties = stream(root, L"__properties_version1.0");
    const size_t header = depth ? 24 : 32;
    if (properties.size() < header) throw std::runtime_error("Invalid MSG properties");
    if (const auto codepage = fixed(properties, header, 0x3ffd0003)) cp = static_cast<UINT>(codepage);
    auto message = parse(text(root, 0x007d, cp) + "\r\n\r\n", false);
    if (auto subject = text(root, 0x0037, cp); !subject.empty()) message.subject = std::move(subject);
    auto date = fixed(properties, header, 0x00390040);
    if (!date) date = fixed(properties, header, 0x0e060040);
    if (message.date.empty()) message.date = filetime_date(date);
    if (message.messageId.empty()) message.messageId = text(root, 0x1035, cp);
    auto sender = text(root, 0x5d01, cp);
    if (sender.empty()) sender = text(root, 0x0c1f, cp);
    if (message.from.empty()) message.from = address(text(root, 0x0c1a, cp), sender);
    message.body = text(root, 0x1000, cp);
    const auto htmlCp = static_cast<UINT>(fixed(properties, header, 0x3fde0003));
    message.html = decode(property(root, 0x10130102), htmlCp ? htmlCp : cp);
    if (message.html.empty()) message.html = text(root, 0x1013, cp);
    unread = !(fixed(properties, header, 0x0e070003) & 1);
    IEnumSTATSTG* raw{};
    if (FAILED(root->EnumElements(0, nullptr, 0, &raw))) throw std::runtime_error("Could not enumerate MSG parts");
    const Com<IEnumSTATSTG> children(raw);
    std::string to, cc, bcc;
    size_t budget = maxMessageBytes;
    STATSTG stat{};
    HRESULT next{};
    while ((next = children->Next(1, &stat, nullptr)) == S_OK) {
        const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> name(stat.pwcsName, CoTaskMemFree);
        if (!name || stat.type != STGTY_STORAGE) continue;
        const std::wstring_view key(name.get());
        if (key.starts_with(L"__recip_version1.0_#")) {
            const auto part = storage(root, name.get());
            const auto role = fixed(stream(part.get(), L"__properties_version1.0"), 8, 0x0c150003);
            auto email = text(part.get(), 0x39fe, cp);
            if (email.empty()) email = text(part.get(), 0x3003, cp);
            append(role == 3 ? bcc : role == 2 ? cc : to, address(text(part.get(), 0x3001, cp), email));
        } else if (key.starts_with(L"__attach_version1.0_#")) {
            const auto part = storage(root, name.get());
            const auto method = fixed(stream(part.get(), L"__properties_version1.0"), 8, 0x37050003);
            auto filename = text(part.get(), 0x3707, cp);
            if (filename.empty()) filename = text(part.get(), 0x3704, cp);
            auto type = text(part.get(), 0x370e, cp);
            auto bytes = property(part.get(), 0x37010102);
            if (method == 5) {
                auto embedded = storage(part.get(), L"__substg1.0_3701000D");
                bool embeddedUnread{};
                bytes = compose(read_storage(embedded.get(), depth + 1, cp, embeddedUnread), true);
                if (filename.empty()) filename = "message.eml";
                if (filename.ends_with(".msg")) filename.replace(filename.size() - 4, 4, ".eml");
                type = "message/rfc822";
            } else if (method > 1 && bytes.empty()) {
                throw std::runtime_error("MSG attachment does not contain embedded file data");
            }
            if (bytes.size() > budget) throw std::runtime_error("MSG attachments exceed message size limit");
            budget -= bytes.size();
            auto contentId = text(part.get(), 0x3712, cp);
            auto location = text(part.get(), 0x3713, cp);
            const bool inlinePart = !contentId.empty() || !location.empty();
            message.attachments.push_back({filename.empty() ? "attachment" : filename, std::move(type),
                                           std::move(bytes), std::move(contentId), std::move(location), inlinePart});
        }
    }
    if (FAILED(next)) throw std::runtime_error("Could not enumerate MSG parts");
    if (message.to.empty()) message.to = to.empty() ? text(root, 0x0e04, cp) : std::move(to);
    if (message.cc.empty()) message.cc = cc.empty() ? text(root, 0x0e03, cp) : std::move(cc);
    if (message.bcc.empty()) message.bcc = bcc.empty() ? text(root, 0x0e02, cp) : std::move(bcc);
    if (message.body.empty() && message.html.empty()) {
        auto rtf = property(root, 0x10090102);
        if (!rtf.empty()) {
            try {
                message.attachments.push_back({"body.rtf", "application/rtf", decompress_rtf(rtf), {}, {}, false});
            } catch (const std::runtime_error&) {
                message.attachments.push_back({"body.rtf-compressed", "application/octet-stream", std::move(rtf), {}, {}, false});
            }
        }
    }
    return message;
}
}
std::string read_msg(const fs::path& path, bool& unread) {
    const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(init) && init != RPC_E_CHANGED_MODE) throw std::runtime_error("Could not initialize MSG reader");
    struct Cleanup {
        bool active;
        ~Cleanup() { if (active) CoUninitialize(); }
    } cleanup{SUCCEEDED(init)};
    IStorage* raw{};
    if (FAILED(StgOpenStorage(path.c_str(), nullptr, STGM_READ | STGM_SHARE_DENY_WRITE, nullptr, 0, &raw)))
        throw std::runtime_error("Could not open Outlook MSG file");
    const Com<IStorage> root(raw);
    return compose(read_storage(root.get(), 0, 1252, unread), true);
}
}
