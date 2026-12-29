#pragma once
#include "mail.hpp"
#include "connection_health.hpp"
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
std::vector<std::string> server_accounts();
std::vector<std::string> mail_accounts();
struct FileHistoryMailbox {
    fs::path path;
    std::wstring label;
    std::vector<std::string> excludedAccounts;
};
std::vector<FileHistoryMailbox> file_history_mailboxes(std::span<const fs::path> extra,bool includeConnected,
                                       const std::function<void(std::string_view)>& reportError = {});
std::string mail_default_sender();
void mail_set_default_sender(std::string_view account);
void save_server_account(const ServerAccount&, std::stop_token stop = {});
ServerAccount server_account_settings(std::string_view address);
void update_server_account(ServerAccount account,std::stop_token stop = {});
bool gmail_has_login_client();
enum class GmailLoginClientSource { unavailable, packaged, custom, connectedAccount };
GmailLoginClientSource gmail_login_client_source();
bool gmail_can_restore_login_client();
void gmail_restore_login_client();
void gmail_save_login_client(const fs::path& credentials);
enum class GmailLoginStage { awaitingConsent, checkingAccount, syncingMail };
std::string gmail_login(const fs::path& credentials,std::stop_token stop = {},
                        const std::function<void(GmailLoginStage)>& progress = {},std::string_view expectedAccount = {});
// Before the server supplies a message count, an empty folder denotes folder discovery.
using MailSyncProgress = std::function<void(std::string_view folder,size_t done,std::optional<size_t> total)>;
struct GmailCheck {
    size_t folders{}, messages{}, sampleBytes{}, attachments{};
    bool hasBody{};
};
GmailCheck gmail_check(std::string_view account,std::string_view folder,std::stop_token stop = {});
GmailCheck gmail_check_connection(std::string_view account,std::stop_token stop = {});
struct GmailIdleCheck {
    bool advertised{}, acknowledged{};
    std::int64_t connectionMs{}, idleMs{}, reconnectMs{};
};
GmailIdleCheck gmail_idle_check(std::string_view account,std::stop_token stop = {});
int gmail_sync(Store& store, std::string_view account, std::string_view folder = {}, int limit = 100,
               std::stop_token stop = {},const MailSyncProgress& progress = {},int* newMessages = nullptr);
struct GmailSyncResult {
    size_t folders{}, failed{};
    Id mailLocations{};
    std::string firstError;
};
GmailSyncResult gmail_sync_all(Store& store,std::string_view account,std::stop_token stop = {},
                             const std::function<void(size_t,size_t)>& folderProgress = {},
                             const MailSyncProgress& mailProgress = {},int* newMessages = nullptr);
int mail_sync(Store& store, std::string_view account, std::string_view folder = {}, int limit = 100,
              std::stop_token stop = {},const MailSyncProgress& progress = {},int* newMessages = nullptr);
int mail_receive(Store& store,std::string_view account,std::stop_token stop = {},
                 const MailSyncProgress& progress = {},int* newMessages = nullptr);
using GmailInboxNotice = std::function<void(int received,bool changed,std::string_view error)>;
void watch_gmail_inbox(const fs::path& database,std::string_view account,std::stop_token stop,
                      const GmailInboxNotice& notice,const MailSyncProgress& progress = {});
void change_mail(Store& store, Id id, std::string_view operation, bool value, std::stop_token stop = {},
                 std::string_view folder = {});
enum class MailChange { read, unread, archive, trash, restore, move, restoreInbox, moveRemote };
struct MailBatchResult {
    size_t changed{};
    bool cancelled{};
    std::string error;
    std::vector<Id> localTrash;
    std::optional<Id> trashRevision;
};
MailBatchResult change_mail_batch(Store& store,std::span<const Id> ids,MailChange change,
                                 std::string_view folder = {},bool wholeMailbox = false,
                                 std::optional<Id> expectedRevision = {},std::stop_token stop = {},
                                 const std::function<void(size_t,size_t)>& progress = {},
                                 std::string_view destination = {},bool captureUndo = false);
MailBatchResult move_to_mailbox(Store& source,Store& target,std::span<const Id> ids,std::string_view folder,
                               std::string_view destination,bool wholeMailbox,std::optional<Id> revision,
                               std::stop_token stop,const std::function<void(size_t,size_t)>& progress = {});
Id mark_mail_folder_read(Store& store, std::string_view path, std::stop_token stop = {});
ConnectionCheck check_mail_connection(std::string_view account,std::stop_token stop = {});
void smtp_check(std::string_view account,std::stop_token stop = {});
void send_mail(Store& store, std::string_view account, Id draft, std::stop_token stop = {},
               std::string_view expectedRevision = {});
void resolve_send(Store& store,Id draft,bool confirmedSent,std::string_view attemptToken);
enum class SendVerification { recovered, notFound, unavailable };
SendVerification verify_send(Store& store,Id draft,std::stop_token stop = {});
}
