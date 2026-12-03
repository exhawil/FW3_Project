#pragma once
#include "mail.hpp"
#include <stop_token>

namespace mail {

enum class ReceiveProtocol { imap, pop3 };
struct ServerAccount {
    std::string address, username, password, incomingHost, smtpHost;
    ReceiveProtocol protocol = ReceiveProtocol::imap;
    unsigned incomingPort = 993, smtpPort = 587;
    bool incomingStartTls = false, smtpStartTls = true;
};

std::vector<std::string> gmail_accounts();
std::vector<std::string> mail_accounts();
std::string mail_default_sender();
void mail_set_default_sender(std::string_view account);
void save_server_account(const ServerAccount&, std::stop_token stop = {});
bool gmail_has_login_client();
void gmail_save_login_client(const fs::path& credentials);
std::string gmail_login(const fs::path& credentials, std::stop_token stop = {});
int gmail_sync(Store& store, std::string_view account, std::string_view folder = {}, int limit = 100,
               std::stop_token stop = {});
int mail_sync(Store& store, std::string_view account, std::string_view folder = {}, int limit = 100,
              std::stop_token stop = {});
void change_mail(Store& store, Id id, std::string_view operation, bool value, std::stop_token stop = {});
void send_mail(Store& store, std::string_view account, Id draft, std::stop_token stop = {},
               std::string_view expectedRevision = {});
}
