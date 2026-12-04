#pragma once

#include <span>
#include <stop_token>
#include <optional>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace fw3::contacts {
struct Contact {
    std::wstring name, email, englishName, organization;
    std::wstring photo, company, address, phone1, phone2;
};

bool valid_email(std::wstring_view email);
bool same_address(std::wstring_view a,std::wstring_view b);
std::vector<Contact> parse(std::wstring_view header,bool keepUnresolved = false);
std::wstring label(const Contact& contact);
std::wstring mailbox(const Contact& contact);
std::vector<Contact> suggest(std::span<const Contact> contacts,std::wstring_view query,size_t limit = 8,
                            std::span<const Contact> excluded = {});
std::vector<Contact> suggest(std::wstring_view query,size_t limit = 8,std::span<const Contact> excluded = {},
                            std::stop_token stop = {});
std::vector<size_t> matching_indices(std::span<const Contact> entries,std::wstring_view query,std::stop_token stop = {},
                                     std::optional<std::span<const size_t>> candidates = {});
std::vector<Contact> read(std::stop_token stop = {});
struct ContactPage {
    std::vector<Contact> entries;
    size_t total{}, start{};
};
enum class ContactSort { photo, name, email, organization, phone };
struct ContactOrder {
    ContactSort field{ContactSort::name};
    bool ascending{true};
};
ContactPage read_page(size_t start,size_t limit,std::stop_token stop = {},std::wstring_view filter = {},
                      ContactOrder order = {});
bool contact_less(const Contact& left,const Contact& right,ContactOrder order) noexcept;
bool display_less(const Contact& left,const Contact& right) noexcept;
std::optional<Contact> find(std::wstring_view email);
void learn(std::span<const Contact> contacts);
using ContactBatch = std::function<void(std::span<const Contact>)>;
std::size_t rebuild(const std::function<void(const ContactBatch&)>& collect,std::span<const std::wstring> excluded = {},
                    std::stop_token stop = {});
bool edit(std::wstring_view original,const Contact* replacement);
void remove_photo(std::wstring_view key) noexcept;
bool valid_photo_key(std::wstring_view key) noexcept;
}
