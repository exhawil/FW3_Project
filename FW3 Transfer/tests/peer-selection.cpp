#include "../peer_selection.hpp"
#include "../../FW3 UI_Core/Fw3Ui.hpp"
#include <oleacc.h>
#include <cstdio>
#include <stdexcept>
using namespace fw3::transfer;
#define require(x) do{if(!(x)){std::fprintf(stderr,"failed line %d\n",__LINE__);return 1;}}while(false)

int entered{};
LRESULT CALLBACK owner_proc(HWND w,UINT m,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){
    if(m==WM_NOTIFY && reinterpret_cast<NMHDR*>(lp)->code==NM_RETURN)++entered;
    return DefSubclassProc(w,m,wp,lp);
}

std::wstring read_name(HWND hwnd){
    IAccessible* obj{};
    if(FAILED(AccessibleObjectFromWindow(hwnd,OBJID_CLIENT,IID_PPV_ARGS(&obj))))return {};
    VARIANT self{};
    self.vt=VT_I4;
    self.lVal=CHILDID_SELF;
    BSTR name{};
    obj->get_accName(self,&name);
    std::wstring text(name?name:L"");
    SysFreeString(name);
    obj->Release();
    return text;
}

int main(){
    PresenceSessions sessions;
    std::vector<Peer> peers;
    Peer a{L"Alpha",L"192.0.2.10","a",true,"first"};
    Peer b{L"Beta",L"192.0.2.10","b",true,"second"};
    require(sessions.merge(peers,a).accepted && sessions.merge(peers,b).accepted);
    PeerDropSelection drop;
    require(drop.hover({50,100},a.deviceId) && drop.matches(a));
    require(!drop.hover({50,100},b.deviceId) && !drop.matches(b));
    require(!drop.hover({50,100},{}) && !drop.hover({50,100},b.deviceId));
    require(drop.hover({51,100},b.deviceId) && drop.matches(b) && !drop.matches(a));
    require(!drop.hover({200,300},{}) && !drop.matches(b));
    std::puts("PASS stationary drag, reorder, retarget on movement and drag exit");
    auto selected=peers[0].deviceId;
    require(restore_peer_row(peers,selected)==0 && restore_peer_row(peers,{})==-1);
    std::swap(peers[0],peers[1]);
    a.address=L"192.0.2.11";
    a.presenceRevision++;
    require(sessions.merge(peers,a).changed && restore_peer_row(peers,selected)==1);
    b.online=false;
    require(sessions.merge(peers,b).changed && restore_peer_row(peers,{})==1);
    peers.pop_back();
    b.online=true;
    require(sessions.merge(peers,b).changed && restore_peer_row(peers,selected)==-1 && peer_row(peers,selected)==-1);
    std::puts("PASS shared IP, address change, sort, offline favorite and removed recipient");
    require(SUCCEEDED(OleInitialize(nullptr)));
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_LISTVIEW_CLASSES};
    require(InitCommonControlsEx(&controls));
    fw3::ui::Context ui;
    require(ui.update_resources(96,fw3::ui::Theme::dark));
    auto owner=CreateWindowExW(WS_EX_CONTROLPARENT,L"STATIC",L"test",WS_POPUP,0,0,640,400,nullptr,nullptr,nullptr,nullptr);
    require(owner && SetWindowSubclass(owner,owner_proc,1,0));
    auto list=CreateWindowExW(WS_EX_CONTROLPARENT,WC_LISTVIEWW,L"기기",WS_VISIBLE|WS_CHILD|WS_TABSTOP|LVS_SINGLESEL|LVS_REPORT,0,0,600,300,owner,nullptr,nullptr,nullptr);
    require(list);
    auto button=CreateWindowExW(0,L"BUTTON",L"자동 승인",WS_CHILD|WS_TABSTOP|BS_AUTOCHECKBOX,0,0,140,24,list,nullptr,nullptr,nullptr);
    require(button && fw3::ui::style_device_tile_toggle(button,ui));
    for(auto name:{L"Alpha · 파일 수신 자동 승인",L"Beta · 파일 수신 자동 승인"}){
        require(fw3::ui::set_accessible_name(button,name));
        require(read_name(button)==name);
        wchar_t text[32]{};
        GetWindowTextW(button,text,32);
        require(std::wstring_view(text)==L"자동 승인");
    }
    std::puts("PASS native MSAA checkbox names, rename, unchanged visual caption");
    for(int i=0;i<2;++i){
        LVITEMW item{};item.mask=LVIF_TEXT;item.iItem=i;
        item.pszText=i?a.name.data():b.name.data();
        require(ListView_InsertItem(list,&item)==i);
    }
    for(auto view:{LV_VIEW_ICON,LV_VIEW_DETAILS}){
        ListView_SetView(list,view);
        ListView_SetItemState(list,-1,0,LVIS_SELECTED|LVIS_FOCUSED);
        MSG key{button,WM_KEYDOWN,VK_F6,1};
        require(handle_peer_key(owner,list,key));
        require(GetFocus()==list && ListView_GetNextItem(list,-1,LVNI_SELECTED)==0);
        ListView_SetItemState(list,1,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
        require(handle_peer_key(owner,list,key) && ListView_GetNextItem(list,-1,LVNI_SELECTED)==1);
        key.hwnd=list;key.wParam=VK_RETURN;
        const int before=entered;
        require(handle_peer_key(owner,list,key) && entered==before+1);
        key.lParam|=1L<<30;
        require(handle_peer_key(owner,list,key) && entered==before+1);
    }
    DestroyWindow(owner);
    OleUninitialize();
    std::puts("PASS F6, selection, Return and repeat suppression in icon and details view");
}
