#include "session.hpp"
#include "Fw3Data.hpp"

#include <cstring>

namespace docedit {
namespace {

#ifdef FW3_INTERACTION_TEST
const auto sessionFile = test_session_name().c_str();
#else
constexpr auto sessionFile = L"OpenTabs";
#endif
constexpr uint32_t signature = 0x31535746; // FWS1
constexpr DWORD maxSessionBytes = 64 * 1024 * 1024;

class SessionReader {
public:
    explicit SessionReader(std::string_view bytes) : bytes_(bytes) {}

    uint32_t number() {
        if (bytes_.size() < sizeof(uint32_t)) throw Error(L"탭 세션을 읽을 수 없습니다.");
        uint32_t value{};
        std::memcpy(&value, bytes_.data(), sizeof(value));
        bytes_.remove_prefix(sizeof(value));
        return value;
    }

    std::wstring text() {
        const auto length = number();
        if (length > bytes_.size()) throw Error(L"탭 세션을 읽을 수 없습니다.");
        const auto data = bytes_.substr(0, length);
        if (data.find('\0') != data.npos) throw Error(L"탭 세션을 읽을 수 없습니다.");
        auto value = from_utf8(data);
        bytes_.remove_prefix(length);
        return value;
    }

    bool empty() const { return bytes_.empty(); }

private:
    std::string_view bytes_;
};

} // namespace

std::vector<SessionTab> read_session() {
    DWORD size{};
    if (!fw3::data::read(settings, sessionFile, nullptr, size)) return {};
    if (size < sizeof(uint32_t) * 2 || size > maxSessionBytes) throw Error(L"탭 세션을 읽을 수 없습니다.");
    std::string bytes(size, '\0');
    if (!fw3::data::read(settings, sessionFile, bytes.data(), size)) throw Error(L"탭 세션을 읽을 수 없습니다.");
    bytes.resize(size);
    SessionReader reader(bytes);
    if (reader.number() != signature) throw Error(L"탭 세션을 읽을 수 없습니다.");
    const auto count = reader.number();
    constexpr size_t minimumRecord = sizeof(uint32_t) * 7;
    if (count > bytes.size() / minimumRecord) throw Error(L"탭 세션을 읽을 수 없습니다.");
    std::vector<SessionTab> tabs;
    tabs.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        const auto flags = reader.number();
        SessionTab tab;
        tab.recovery = (flags & 1) != 0;
        tab.selected = (flags & 2) != 0;
        tab.noBackup = (flags & 4) != 0;
        tab.caret = reader.number();
        tab.anchor = reader.number();
        tab.firstLine = reader.number();
        tab.original = reader.text();
        tab.backup = reader.text();
        tab.name = reader.text();
        tabs.push_back(std::move(tab));
    }
    if (!reader.empty()) throw Error(L"탭 세션을 읽을 수 없습니다.");
    return tabs;
}

bool write_session(std::span<const SessionTab> tabs) {
    std::string bytes;
    const auto number = [&](uint32_t value) {
        bytes.append(reinterpret_cast<const char*>(&value), sizeof(value));
    };
    const auto text = [&](std::wstring_view value) {
        const auto utf8 = to_utf8(value);
        number(static_cast<uint32_t>(utf8.size()));
        bytes += utf8;
    };
    if (tabs.size() > MAXDWORD) return false;
    number(signature);
    number(static_cast<uint32_t>(tabs.size()));
    for (const auto& tab : tabs) {
        number((tab.recovery ? 1 : 0) | (tab.selected ? 2 : 0) | (tab.noBackup ? 4 : 0));
        number(tab.caret);
        number(tab.anchor);
        number(tab.firstLine);
        text(tab.original.native());
        text(tab.backup.native());
        text(tab.name);
        if (bytes.size() > maxSessionBytes) return false;
    }
    return fw3::data::write(settings, sessionFile, bytes.data(), static_cast<DWORD>(bytes.size()));
}

} // namespace docedit
