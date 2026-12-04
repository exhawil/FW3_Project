#include "gmail.hpp"
#include "Fw3Ui.hpp"
#include "server_dialog.h"
#include <shellapi.h>
#include <optional>
#include <stdexcept>

namespace mail {
namespace {
namespace ui = fw3::ui;
struct Form {
    ui::DialogAppearance appearance;
    std::optional<ServerAccount> result;
    bool naver;
    const ServerAccount* existing;
};

void items(HWND dialog, int id, std::initializer_list<const wchar_t*> values) {
    const auto combo = GetDlgItem(dialog,id);
    for (const auto value : values) SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(value));
}
int selected(HWND dialog,int id) { return static_cast<int>(SendDlgItemMessageW(dialog,id,CB_GETCURSEL,0,0)); }
void select(HWND dialog,int id,int choice) { SendDlgItemMessageW(dialog,id,CB_SETCURSEL,choice,0); }
void port(HWND dialog, int id, unsigned number) { SetDlgItemInt(dialog,id,number,FALSE); }
void incoming_port(HWND dialog) {
    const bool imap = selected(dialog,IDC_SERVER_RECEIVE) == 0;
    const bool starttls = selected(dialog,IDC_SERVER_INCOMING_TLS) == 1;
    port(dialog,IDC_SERVER_INCOMING_PORT,imap ? (starttls ? 143 : 993) : (starttls ? 110 : 995));
}
void password_help(HWND dialog,bool naver,bool editing) {
    SetDlgItemTextW(dialog,IDC_SERVER_PASSWORD_LABEL,naver ? L"앱 비밀번호" : L"비밀번호");
    SendDlgItemMessageW(dialog,IDC_SERVER_PASSWORD,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(
        naver ? L"네이버에서 발급한 애플리케이션 비밀번호" : L""));
    ShowWindow(GetDlgItem(dialog,IDC_SERVER_APP_PASSWORD_HELP),naver ? SW_SHOW : SW_HIDE);
    SetDlgItemTextW(dialog,IDC_SERVER_HINT,naver
        ? (editing ? L"새 앱 비밀번호로 바꾸려면 입력하세요. 비워 두면 기존 비밀번호를 사용합니다."
                   : L"네이버 메일에서 IMAP 또는 POP3를 켜고, 2단계 인증에서 발급한 앱 비밀번호를 입력하세요.")
        : (editing ? L"비밀번호를 비워 두면 저장된 비밀번호를 사용합니다."
                   : L"로그인 이름을 비우면 메일 주소를 사용합니다."));
}
void preset(HWND dialog) {
    const auto profile = selected(dialog,IDC_SERVER_PRESET);
    const bool naver = profile == 1 || profile == 2;
    const bool pop3 = profile == 2;
    select(dialog,IDC_SERVER_RECEIVE,pop3 ? 1 : 0);
    select(dialog,IDC_SERVER_INCOMING_TLS,0);
    select(dialog,IDC_SERVER_SMTP_TLS,pop3 ? 0 : 1);
    incoming_port(dialog);
    port(dialog,IDC_SERVER_SMTP_PORT,pop3 ? 465 : 587);
    SetDlgItemTextW(dialog,IDC_SERVER_INCOMING_HOST,naver ? (pop3 ? L"pop.naver.com" : L"imap.naver.com") : L"");
    SetDlgItemTextW(dialog,IDC_SERVER_SMTP_HOST,naver ? L"smtp.naver.com" : L"");
    password_help(dialog,naver,false);
}
std::string read_field(HWND dialog,int id,bool trim = true) {
    const auto field = GetDlgItem(dialog,id);
    std::wstring value(GetWindowTextLengthW(field)+size_t(1),L'\0');
    value.resize(GetWindowTextW(field,value.data(),static_cast<int>(value.size())));
    if (trim) {
        const auto first = value.find_first_not_of(L" \t");
        if (first == value.npos) return {};
        value = value.substr(first,value.find_last_not_of(L" \t")-first+1);
    }
    return utf8(value);
}
unsigned read_port(HWND dialog,int id) {
    BOOL ok{};
    const auto value = GetDlgItemInt(dialog,id,&ok,FALSE);
    if (!ok || !value || value > 65535) throw std::runtime_error("서버 포트는 1~65535 범위로 입력하세요.");
    return value;
}
ServerAccount read_form(HWND dialog,bool editing) {
    ServerAccount account;
    account.address = read_field(dialog,IDC_SERVER_ADDRESS);
    const auto profile = selected(dialog,IDC_SERVER_PRESET);
    if (profile && !account.address.empty() && account.address.find('@') == account.address.npos)
        account.address += "@naver.com";
    const auto addresses = recipients(account.address);
    if (addresses.size() != 1 || addresses.front() != account.address)
        throw std::runtime_error("메일 주소를 입력하세요.");
    account.username = read_field(dialog,IDC_SERVER_USERNAME);
    account.password = read_field(dialog,IDC_SERVER_PASSWORD,false);
    account.incomingHost = read_field(dialog,IDC_SERVER_INCOMING_HOST);
    account.smtpHost = read_field(dialog,IDC_SERVER_SMTP_HOST);
    if (account.username.empty()) account.username = profile == 2 ? account.address.substr(0,account.address.find('@')) : account.address;
    if (account.incomingHost.empty() || account.smtpHost.empty())
        throw std::runtime_error("수신·발신 서버 주소를 입력하세요.");
    if (!editing && account.password.empty())
        throw std::runtime_error(profile ? "네이버에서 발급한 앱 비밀번호를 입력하세요." : "비밀번호를 입력하세요.");
    account.protocol = selected(dialog,IDC_SERVER_RECEIVE) == 1 ? ReceiveProtocol::pop3 : ReceiveProtocol::imap;
    account.incomingStartTls = selected(dialog,IDC_SERVER_INCOMING_TLS) == 1;
    account.smtpStartTls = selected(dialog,IDC_SERVER_SMTP_TLS) == 1;
    account.incomingPort = read_port(dialog,IDC_SERVER_INCOMING_PORT);
    account.smtpPort = read_port(dialog,IDC_SERVER_SMTP_PORT);
    return account;
}
INT_PTR CALLBACK procedure(HWND dialog, UINT event, WPARAM wp, LPARAM lp) {
    auto* form = reinterpret_cast<Form*>(GetWindowLongPtrW(dialog,DWLP_USER));
    if (event == WM_INITDIALOG) {
        form = reinterpret_cast<Form*>(lp);
        SetWindowLongPtrW(dialog,DWLP_USER,reinterpret_cast<LONG_PTR>(form));
        form->appearance.apply(dialog,GetDpiForWindow(dialog));
        (void)ui::style_button(GetDlgItem(dialog,IDC_SERVER_APP_PASSWORD_HELP),ui::Button::secondary);
        if (form->existing) items(dialog,IDC_SERVER_PRESET,{L"기존 서버 설정"});
        else items(dialog,IDC_SERVER_PRESET,{L"직접 설정",L"네이버 메일 (IMAP)",L"네이버 메일 (POP3)"});
        items(dialog,IDC_SERVER_RECEIVE,{L"IMAP",L"POP3"});
        items(dialog,IDC_SERVER_INCOMING_TLS,{L"SSL/TLS",L"STARTTLS"});
        items(dialog,IDC_SERVER_SMTP_TLS,{L"SSL/TLS",L"STARTTLS"});
        select(dialog,IDC_SERVER_PRESET,form->naver ? 1 : 0);
        for (const auto id : {IDC_SERVER_ADDRESS,IDC_SERVER_USERNAME,IDC_SERVER_PASSWORD,IDC_SERVER_INCOMING_HOST,IDC_SERVER_SMTP_HOST})
            SendDlgItemMessageW(dialog,id,EM_SETLIMITTEXT,id==IDC_SERVER_PASSWORD ? 4096 : 512,0);
        if (const auto* account = form->existing) {
            SetWindowTextW(dialog,L"연결된 서버 계정 수정");
            SetDlgItemTextW(dialog,IDOK,L"검증 후 저장");
            SetDlgItemTextW(dialog,IDC_SERVER_ADDRESS,wide(account->address).c_str());
            SendDlgItemMessageW(dialog,IDC_SERVER_ADDRESS,EM_SETREADONLY,TRUE,0);
            EnableWindow(GetDlgItem(dialog,IDC_SERVER_PRESET),FALSE);
            SetDlgItemTextW(dialog,IDC_SERVER_USERNAME,wide(account->username).c_str());
            SetDlgItemTextW(dialog,IDC_SERVER_INCOMING_HOST,wide(account->incomingHost).c_str());
            SetDlgItemTextW(dialog,IDC_SERVER_SMTP_HOST,wide(account->smtpHost).c_str());
            select(dialog,IDC_SERVER_RECEIVE,account->protocol == ReceiveProtocol::pop3 ? 1 : 0);
            select(dialog,IDC_SERVER_INCOMING_TLS,account->incomingStartTls ? 1 : 0);
            select(dialog,IDC_SERVER_SMTP_TLS,account->smtpStartTls ? 1 : 0);
            port(dialog,IDC_SERVER_INCOMING_PORT,account->incomingPort);
            port(dialog,IDC_SERVER_SMTP_PORT,account->smtpPort);
            const auto host = wide(account->incomingHost);
            password_help(dialog,_wcsicmp(host.c_str(),L"imap.naver.com") == 0 ||
                                  _wcsicmp(host.c_str(),L"pop.naver.com") == 0,true);
        } else preset(dialog);
        return TRUE;
    }
    if (!form) return FALSE;
    if (event == WM_COMMAND) {
        const auto id = LOWORD(wp);
        if (id == IDC_SERVER_APP_PASSWORD_HELP) {
            constexpr auto help = L"https://help.naver.com/service/5640/contents/8584?lang=ko";
            if (reinterpret_cast<INT_PTR>(ShellExecuteW(dialog,L"open",help,nullptr,nullptr,SW_SHOWNORMAL)) <= 32)
                MessageBoxW(dialog,L"네이버 앱 비밀번호 발급 안내를 열지 못했습니다.",L"메일 계정 연결",MB_OK|MB_ICONINFORMATION);
            return TRUE;
        }
        if (id == IDCANCEL) { EndDialog(dialog,IDCANCEL); return TRUE; }
        if (id == IDOK) {
            try {
                form->result = read_form(dialog,form->existing != nullptr);
                EndDialog(dialog,IDOK);
            } catch (const std::exception& error) {
                MessageBoxW(dialog,wide(error.what()).c_str(),L"메일 계정 연결",MB_OK|MB_ICONINFORMATION);
            }
            return TRUE;
        }
        if (HIWORD(wp) == CBN_SELCHANGE) {
            if (id == IDC_SERVER_PRESET) preset(dialog);
            if (id == IDC_SERVER_RECEIVE || id == IDC_SERVER_INCOMING_TLS) incoming_port(dialog);
            if (id == IDC_SERVER_SMTP_TLS) port(dialog,IDC_SERVER_SMTP_PORT,selected(dialog,id)==1 ? 587 : 465);
            return TRUE;
        }
    }
    return FALSE;
}
}

std::optional<ServerAccount> choose_server_account(HWND owner,ui::Theme theme,bool naver,const ServerAccount* existing) {
    Form form{ui::DialogAppearance(theme),std::nullopt,naver,existing};
    const auto result = DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_SERVER_ACCOUNT),
                                      owner,procedure,reinterpret_cast<LPARAM>(&form));
    if (result == -1) throw std::runtime_error("메일 계정 설정 창을 열 수 없습니다.");
    return std::move(form.result);
}
}
