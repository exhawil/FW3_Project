#pragma once

#include "Fw3Ui.hpp"
#include "Fw3MailContacts.hpp"
#include <richedit.h>
#include <array>
#include <span>
#include <string>

namespace fw3::ui {
std::wstring show_address_book(HWND owner, Theme theme, bool pickAddress, std::wstring_view initialAddress = {});
void open_address_book(HWND owner,Theme theme,HWND& window);
void update_address_book(HWND window,bool updating,bool changed = false);
using SelectedRecipients = std::array<std::vector<contacts::Contact>,3>;
SelectedRecipients pick_mail_recipients(HWND owner,Theme theme,size_t initialField);
inline constexpr char contactRtfFont[] = "{\\f1\\fnil\\fcharset129 Malgun Gothic;}";
int mail_address_line_height(const Context& context) noexcept;
void append_contact_rtf(std::string& rtf,const contacts::Contact& contact,std::wstring_view label);
struct MailAddressField { std::wstring_view prefix, addresses; };
void show_mail_addresses(HWND control,const Context& context,std::span<const MailAddressField> fields);
void show_mail_addresses(HWND control,const Context& context,std::wstring_view prefix,std::wstring_view header);
std::wstring mail_link_target(HWND control,CHARRANGE range);
std::wstring mail_contact_email(std::wstring_view target);
bool activate_mail_contact(HWND owner,Theme theme,std::wstring_view target);
}
