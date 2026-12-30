#include "deployment.hpp"
#include "Fw3Save.hpp"
#include "Fw3Ui.hpp"
#include <commctrl.h>
#include <shellapi.h>
#include <thread>

namespace fw3::deploy {
namespace {
constexpr int automatic=4958,diff=4959,devices=4960,operate=4961;
constexpr UINT done=WM_APP+201;
constexpr int pathLabel=4950, open=4951, table=4952, status=4953, info=4954, choose=4955, upload=4956, refresh=4957;
struct State {
    ui::DialogAppearance appearance;
    fs::path data;
    std::jthread worker;
    Report result;
    bool dashboard{};
    int selected(HWND dlg) {
        return ListView_GetNextItem(GetDlgItem(dlg,table),-1,LVNI_SELECTED);
    }
    void selection(HWND dlg) {
        const int i=selected(dlg);
        const auto label=dashboard && i>=0 && i<int(result.rows.size())?result.rows[i].status:L"";
        const auto action=label==L"회수 가능"?L"권한 회수":label==L"취소 가능"?L"시험 취소":
            label==L"시험 PC 선택"?L"시험 배포":L"선택 작업";
        SetDlgItemTextW(dlg,operate,action);
        EnableWindow(GetDlgItem(dlg,operate),!worker.joinable() && std::wstring_view(action)!=L"선택 작업");
    }
    void controls(HWND dlg,bool busy) {
        const auto enabled=has_key(data);
        for (int id:{automatic,diff,devices}) EnableWindow(GetDlgItem(dlg,id),!busy && (enabled || id==diff));
        CheckDlgButton(dlg,automatic,watching(data)?BST_CHECKED:BST_UNCHECKED);
        SetDlgItemTextW(dlg,devices,dashboard?L"앱 목록":L"기기 및 권한");
        EnableWindow(GetDlgItem(dlg,operate),FALSE);
        EnableWindow(GetDlgItem(dlg,choose),!busy && enabled);
        EnableWindow(GetDlgItem(dlg,upload),!busy && enabled);
        EnableWindow(GetDlgItem(dlg,refresh),!busy);
        EnableWindow(GetDlgItem(dlg,IDCANCEL),!busy);
        SetDlgItemTextW(dlg,info,dashboard?L"기기 행은 마지막 보고 시각입니다. 시험 배포는 설치 버전 확인 후 전체 공개됩니다.":enabled?
            L"배포키 보유 · 선택한 폴더의 상위 버전은 다른 PC에 자동 배포됩니다. 신뢰하는 폴더만 선택하세요.":
            L"배포키 없음 · 키를 보유한 PC에서 이 기기를 우클릭해 ‘FW3 배포키 보내기’를 선택하세요.");
    }
    void start(HWND dlg,Action action,const fs::path& source={}) {
        if (worker.joinable()) return;
        dashboard=action==Action::dashboard || action==Action::revoke || action==Action::cancel;
        controls(dlg,true);
        SetDlgItemTextW(dlg,status,action==Action::inspect?L"폴더와 서버 버전 확인 중…":L"요청 처리 중…");
        try {
            worker=std::jthread([this,dlg,action,source] {
                result=run(data,action,source);
                PostMessageW(dlg,done,0,0);
            });
        } catch (const std::exception&) {
            controls(dlg,false);
            SetDlgItemTextW(dlg,status,L"배포 작업을 시작하지 못했습니다.");
        }
    }
};
void fit(HWND list,const ui::Context& core,bool dashboard) {
    const int available=ui::report_width(core,list);
    int x=0,i=0;
    const int regular[]{36,54,72,100}, summary[]{24,51,79,100};
    for (int percent : (dashboard ? summary : regular)) {
        const int right=available*percent/100;
        ListView_SetColumnWidth(list,i++,right-x);
        x=right;
    }
}
INT_PTR CALLBACK proc(HWND dlg,UINT msg,WPARAM wp,LPARAM lp) {
    auto* state=reinterpret_cast<State*>(GetWindowLongPtrW(dlg,DWLP_USER));
    if (msg==WM_INITDIALOG) {
        state=reinterpret_cast<State*>(lp);
        SetWindowLongPtrW(dlg,DWLP_USER,lp);
        state->appearance.apply(dlg,GetDpiForWindow(dlg));
        SetDlgItemTextW(dlg,pathLabel,(state->data/L"배포").c_str());
        auto list=GetDlgItem(dlg,table);
        (void)ui::style_list(state->appearance.core,list);
        ListView_SetExtendedListViewStyle(list,LVS_EX_DOUBLEBUFFER|LVS_EX_FULLROWSELECT);
        int index=0;
        for (auto caption:{L"FW3 앱",L"배포 폴더",L"서버 버전",L"상태"}) {
            LVCOLUMNW col{};
            col.mask=LVCF_TEXT|LVCF_FMT;
            col.pszText=const_cast<wchar_t*>(caption);
            col.fmt=index?LVCFMT_CENTER:LVCFMT_LEFT;
            ListView_InsertColumn(list,index++,&col);
        }
        (void)ui::style_button(GetDlgItem(dlg,choose),ui::Button::primary,ui::ToolIcon::folder,ui::ButtonIconPlacement::leading);
        (void)ui::style_button(GetDlgItem(dlg,refresh),ui::Button::secondary,ui::ToolIcon::refresh,ui::ButtonIconPlacement::leading);
        (void)ui::style_tool_button(GetDlgItem(dlg,automatic),state->appearance.core,ui::ToolIcon::none,ui::ToolLabel::toggle);
        for (int id:{open,upload,diff,devices,operate,IDCANCEL}) (void)ui::style_button(GetDlgItem(dlg,id),ui::Button::secondary);
        (void)ui::prepare_window(dlg,nullptr,SW_SHOWNORMAL);
        fit(list,state->appearance.core,state->dashboard);
        state->start(dlg,Action::inspect);
        return TRUE;
    }
    if (!state) return FALSE;
    if (msg==WM_DRAWITEM) return ui::draw_button(state->appearance.core,*reinterpret_cast<DRAWITEMSTRUCT*>(lp));
    if (msg==WM_DPICHANGED) {PostMessageW(dlg,WM_APP+202,0,0);return FALSE;}
    if (msg==WM_APP+202) {fit(GetDlgItem(dlg,table),state->appearance.core,state->dashboard);return TRUE;}
    if(msg==WM_NOTIFY && reinterpret_cast<NMHDR*>(lp)->idFrom==table &&
        reinterpret_cast<NMHDR*>(lp)->code==LVN_ITEMCHANGED && !state->worker.joinable()) state->selection(dlg);
    if (msg==done && state->worker.joinable()) {
        state->worker.join();
        auto list=GetDlgItem(dlg,table);
        ListView_DeleteAllItems(list);
        int colIndex=0;
        const wchar_t* headers[]={L"기기 / 권한",L"앱 / 식별자",L"버전 / 대상",L"상태",L"FW3 앱",L"배포 폴더",L"서버 버전",L"상태"};
        for(int j=state->dashboard?0:4;colIndex<4;++j) {
            LVCOLUMNW col{};
            col.mask=LVCF_TEXT;
            col.pszText=const_cast<wchar_t*>(headers[j]);
            ListView_SetColumn(list,colIndex++,&col);
        }
        int i=0;
        for (auto& row:state->result.rows) {
            LVITEMW item{};
            item.mask=LVIF_TEXT;
            item.iItem=i;
            item.pszText=row.app.data();
            ListView_InsertItem(list,&item);
            ListView_SetItemText(list,i,1,row.local.data());
            ListView_SetItemText(list,i,2,row.server.data());
            ListView_SetItemText(list,i,3,row.status.data());
            ++i;
        }
        fit(list,state->appearance.core,state->dashboard);
        SetDlgItemTextW(dlg,status,state->result.message.c_str());
        state->controls(dlg,false);
        return TRUE;
    }
    if (msg==WM_CLOSE && state->worker.joinable()) return TRUE;
    if (msg!=WM_COMMAND) return FALSE;
    const auto folder=state->data/L"배포";
    switch (LOWORD(wp)) {
    case IDCANCEL:
        if (!state->worker.joinable()) EndDialog(dlg,IDCANCEL);
        return TRUE;
    case open:
        ShellExecuteW(dlg,L"open",folder.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
        return TRUE;
    case automatic: {
        const bool on=!watching(state->data);
        if(on && MessageBoxW(dlg,L"배포 폴더의 MSI가 바뀌면 상위 버전을 전체 PC에 즉시 배포합니다. 신뢰하는 빌드만 넣으세요. 시험 배포 시에는 꺼 두세요.",L"폴더 자동 배포",MB_YESNO|MB_DEFBUTTON2|MB_ICONWARNING)!=IDYES) return TRUE;
        try { watch(state->data,on); } catch(...) {SetDlgItemTextW(dlg,status,L"폴더 감지 설정 실패");}
        state->controls(dlg,false);
        return TRUE;
    }
    case operate: {
        int i=state->selected(dlg);
        if(!state->dashboard || i<0 || i>=int(state->result.rows.size())) return TRUE;
        const auto& row=state->result.rows[i];
        auto action=row.status==L"회수 가능"?Action::revoke:row.status==L"취소 가능"?Action::cancel:Action::pilot;
        auto text=action==Action::revoke?L"이 기기의 배포 권한을 회수할까요?":action==Action::cancel?
            L"시험 배포를 취소할까요? 이미 설치한 버전은 유지됩니다.":L"이 기기에서 먼저 설치하고 버전 확인이 끝나면 전체 배포할까요?";
        if(MessageBoxW(dlg,(row.app+L"\n"+row.local+L"\n"+row.server+L"\n\n"+text).c_str(),L"FW3 배포",MB_YESNO|MB_DEFBUTTON2|MB_ICONWARNING)==IDYES)
            state->start(dlg,action,row.local);
        return TRUE;
    }
    case devices: state->start(dlg,state->dashboard?Action::inspect:Action::dashboard); return TRUE;
    case diff: state->start(dlg,Action::compare); return TRUE;
    case refresh: state->start(dlg,state->dashboard?Action::dashboard:Action::inspect); return TRUE;
    case upload: state->start(dlg,Action::publish); return TRUE;
    case choose: {
        fs::path selected;
        if (ui::choose_folder(dlg,L"새 MSI를 자동 배포할 폴더 선택",folder,selected)==S_OK && !selected.empty())
            state->start(dlg,Action::importFolder,selected);
        return TRUE;
    }
    }
    return FALSE;
}
}
void show(HWND owner,ui::Theme theme,const fs::path& data) {
    State state{ui::DialogAppearance(theme),data};
    DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(115),owner,proc,reinterpret_cast<LPARAM>(&state));
}
}
