#include "gmail.hpp"
#include "Fw3Ui.hpp"
#include "server_dialog.h"
#include <optional>
#include <stdexcept>

namespace mail {
namespace {
namespace ui = fw3::ui;
struct Form {
    ui::DialogAppearance appearance;
    std::optional<ServerAccount> result;
    bool naver;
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
    SetDlgItemTextW(dialog,312,naver ? L"네이버 메일에서 외부 접속을 켜고 애플리케이션 비밀번호를 입력하세요."
        : L"로그인 이름을 비우면 메일 주소를 사용합니다.");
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
ServerAccount read_form(HWND dialog) {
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
    if (account.password.empty() || account.incomingHost.empty() || account.smtpHost.empty())
        throw std::runtime_error("비밀번호와 수신·발신 서버 주소를 입력하세요.");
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
        items(dialog,IDC_SERVER_PRESET,{L"직접 설정",L"네이버 메일 (IMAP)",L"네이버 메일 (POP3)"});
        items(dialog,IDC_SERVER_RECEIVE,{L"IMAP",L"POP3"});
        items(dialog,IDC_SERVER_INCOMING_TLS,{L"SSL/TLS",L"STARTTLS"});
        items(dialog,IDC_SERVER_SMTP_TLS,{L"SSL/TLS",L"STARTTLS"});
        select(dialog,IDC_SERVER_PRESET,form->naver ? 1 : 0);
        for (const auto id : {IDC_SERVER_ADDRESS,IDC_SERVER_USERNAME,IDC_SERVER_PASSWORD,IDC_SERVER_INCOMING_HOST,IDC_SERVER_SMTP_HOST})
            SendDlgItemMessageW(dialog,id,EM_SETLIMITTEXT,id==IDC_SERVER_PASSWORD ? 4096 : 512,0);
        preset(dialog);
        return TRUE;
    }
    if (!form) return FALSE;
    if (event == WM_COMMAND) {
        const auto id = LOWORD(wp);
        if (id == IDCANCEL) { EndDialog(dialog,IDCANCEL); return TRUE; }
        if (id == IDOK) {
            try {
                form->result = read_form(dialog);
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

std::optional<ServerAccount> choose_server_account(HWND owner, ui::Theme theme, bool naver) {
    Form form{ui::DialogAppearance(theme),std::nullopt,naver};
    const auto result = DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_SERVER_ACCOUNT),
                                      owner,procedure,reinterpret_cast<LPARAM>(&form));
    if (result == -1) throw std::runtime_error("메일 계정 설정 창을 열 수 없습니다.");
    return std::move(form.result);
}
}
