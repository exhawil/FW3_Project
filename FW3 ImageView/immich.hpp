#pragma once
#include "image.hpp"
#include <functional>
#include <optional>
#include <span>

namespace imageview::immich {
struct Profile {
    std::wstring url;
    std::wstring key;
    bool session = false;
};
struct Credentials {
    std::wstring url, email, password;
    ~Credentials() { SecureZeroMemory(password.data(), password.size() * sizeof(wchar_t)); }
};
struct Asset {
    std::wstring id, name, date;
    bool favorite = false;
};
struct Album {
    std::wstring id, name, cover;
    size_t count = 0;
};
struct Query {
    std::wstring name, from, through, album, smart, city, person, personId;
    bool favorites = false;
};
struct Page {
    std::vector<Asset> items;
    unsigned next = 0;
    std::wstring cursor;
};
using Cancel = std::function<bool()>;
using Write = std::function<void(std::span<const unsigned char>)>;

std::optional<Profile> load_profile();
std::optional<Profile> active_profile();
std::wstring suggested_server();
std::wstring environment(const wchar_t* name);
void store_profile(const Profile& profile);
void forget_profile(const Profile& profile);
bool valid_id(std::wstring_view id);
bool valid_date(std::wstring_view date);
fs::path suggested_name(std::wstring_view name);

class Client {
    friend class Original;
    struct Connection;
    std::unique_ptr<Connection> connection;
public:
    explicit Client(const Profile& profile);
    ~Client();
    static Profile login(const Credentials& credentials, const Cancel& canceled = {});
    void logout(const Cancel& canceled = {});
    void check(const Cancel& canceled = {});
    std::vector<Album> albums(const Cancel& canceled = {});
    Page photos(const Query& query, unsigned page = 1, const Cancel& canceled = {}, std::wstring_view cursor = {});
    std::optional<std::wstring> find_person(std::wstring_view name, const Cancel& canceled = {});
    Asset info(std::wstring_view id, const Cancel& canceled = {});
    std::shared_ptr<Image> preview(Decoder& decoder, std::wstring_view id, SIZE bounds,
                                   DecodeOptions options, const Cancel& canceled);
    void original(std::wstring_view id, const Write& write, const Cancel& canceled = {});
    void download(std::wstring_view id, const fs::path& file, bool replace, const Cancel& canceled = {});
    void favorite(std::wstring_view id, bool enabled, const Cancel& canceled = {});
    void add_to_album(std::wstring_view id, std::wstring_view album, const Cancel& canceled = {});
    Asset upload(const fs::path& file, const Cancel& canceled = {});
};

// Owns the staged file until the decoder or encoder has finished.
class Original {
    fs::path path_;
    FileHandle cached_;
public:
    Original() = default;
    std::shared_ptr<Image> load(Client& client, const Asset& asset, Decoder& decoder, SIZE bounds,
                                DecodeOptions options, const Cancel& canceled);
    ~Original();
    Original(const Original&) = delete;
    Original& operator=(const Original&) = delete;
    const fs::path& path() const { return path_; }
};
}
