#pragma once

#include <span>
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
std::vector<Contact> read();
void learn(std::span<const Contact> contacts);
bool edit(std::wstring_view original,const Contact* replacement);
void remove_photo(std::wstring_view key) noexcept;
bool valid_photo_key(std::wstring_view key) noexcept;
}
