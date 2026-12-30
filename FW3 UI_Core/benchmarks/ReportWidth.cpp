#include "Fw3Ui.hpp"
#include <cstdio>
#include <cwchar>
namespace ui=fw3::ui;

static int run(bool owner,bool border,ui::Theme theme) {
    ui::Context core;
    const auto instance=GetModuleHandleW(nullptr);
    const auto host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        30,30,840,290,nullptr,nullptr,instance,nullptr);
    struct Cleanup { HWND w; ~Cleanup(){ if(w) DestroyWindow(w); } } cleanup{host};
    if(!host || !core.update_resources(GetDpiForWindow(host),theme)) return 1;
    const auto list=CreateWindowExW(border?WS_EX_CLIENTEDGE:0,WC_LISTVIEWW,L"",
        WS_CHILD|WS_VISIBLE|LVS_REPORT|LVS_SHOWSELALWAYS|(owner?LVS_OWNERDATA:0),
        5,5,740,240,host,nullptr,instance,nullptr);
    if(!list || !ui::style_list(core,list)) return 2;
    ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER);
    ShowWindow(host,SW_SHOWNOACTIVATE);
    RECT empty{};
    GetClientRect(list,&empty);
    LVCOLUMNW col{LVCF_TEXT|LVCF_WIDTH};
    const wchar_t* names[]{L"이름",L"압축 크기",L"원본 크기",L"파일 종류",L"수정한 날짜"};
    const int widths[]{int(empty.right)-459,92,92,106,169};
    for (int i=0;i<5;++i) {
        col.pszText=const_cast<wchar_t*>(names[i]);
        col.cx=widths[i];
        ListView_InsertColumn(list,i,&col);
    }
    const auto header=ListView_GetHeader(list);
    RedrawWindow(host,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW|RDW_ALLCHILDREN);
    bool valid=true;
    for (int count:{0,100,0,100}) {
        if(owner) ListView_SetItemCountEx(list,count,0);
        else if(count==0) ListView_DeleteAllItems(list);
        else for(int i=0;i<count;++i) {
            LVITEMW item{LVIF_TEXT};
            item.iItem=i;
            item.pszText=const_cast<wchar_t*>(L"Test");
            ListView_InsertItem(list,&item);
        }
        RedrawWindow(host,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN);
        RECT r{},h{},last{},row{};
        GetClientRect(list,&r);
        GetWindowRect(header,&h);
        MapWindowPoints(nullptr,list,reinterpret_cast<POINT*>(&h),2);
        Header_GetItemRect(header,4,&last);
        if (count) ListView_GetItemRect(list,0,&row,LVIR_BOUNDS);
        const auto dc=GetDC(list);
        const auto a=GetPixel(dc,r.right-2,h.bottom-1),b=GetPixel(dc,r.right-35,h.bottom-1);
        ReleaseDC(list,dc);
        const auto style=GetWindowLongPtrW(list,GWL_STYLE);
        std::printf("owner=%d edge=%d n=%d client=%ld,%ld header=%ld..%ld last=%ld row=%ld v=%d h=%d line=%06lx/%06lx\n",
            owner,border,count,r.right,r.bottom,h.left,h.right,last.right,row.right,!!(style&WS_VSCROLL),!!(style&WS_HSCROLL),a,b);
        if (!core.high_contrast()) {
            valid &= ui::report_width(core,list)==r.right-core.px(12) && h.right>=r.right && a==b && a==core.colors().line && EqualRect(&empty,&r) &&
                !(style&WS_HSCROLL) && bool(style&WS_VSCROLL)==(count>0);
            if (count) valid &= row.right==r.right && last.right==r.right;
        }
    }
    if (!core.high_contrast()) {
        for (const int extra:{100,1,250,0}) {
            ListView_SetColumnWidth(list,0,widths[0]+extra);
            RedrawWindow(host,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN);
            ListView_Scroll(list,1000,0);
            RedrawWindow(host,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN);
            RECT h{},last{},row{};
            GetWindowRect(header,&h);
            MapWindowPoints(nullptr,list,reinterpret_cast<POINT*>(&h),2);
            Header_GetItemRect(header,4,&last);
            ListView_GetItemRect(list,0,&row,LVIR_BOUNDS);
            SCROLLINFO si{sizeof(si),SIF_ALL};
            GetScrollInfo(list,SB_HORZ,&si);
            std::printf("extra=%d offset=%d page=%u head=%ld..%ld end=%ld row=%ld..%ld\n",
                extra,si.nPos,si.nPage,h.left,h.right,last.right+h.left,row.left,row.right);
            valid &= h.right>=empty.right && last.right+h.left==empty.right && row.right==empty.right &&
                si.nPos==extra && si.nPage==static_cast<UINT>(empty.right);
        }
        // Check whole rows with and without horizontal overflow.
        for(const int height:{238,240,251}) for(int extra:{0,100,0}) {
            ui::place(list,{5,5,745,5+height});
            ListView_SetColumnWidth(list,0,widths[0]+extra);
            if (owner) ListView_SetItemCountEx(list,100,0);
            ListView_EnsureVisible(list,0,FALSE);
            RedrawWindow(host,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN);
            RECT r{},h{},row{};
            GetClientRect(list,&r);
            GetWindowRect(header,&h);
            MapWindowPoints(nullptr,list,reinterpret_cast<POINT*>(&h),2);
            ListView_GetItemRect(list,0,&row,LVIR_BOUNDS);
            const auto pitch=row.bottom-row.top;
            if (pitch<1) return 5;
            const auto fit=(r.bottom-h.bottom)/pitch;
            SCROLLINFO si{sizeof(si),SIF_ALL};
            GetScrollInfo(list,SB_VERT,&si);
            const int per=ListView_GetCountPerPage(list);
            SendMessageW(list,WM_VSCROLL,SB_PAGEDOWN,0);
            const int step=ListView_GetTopIndex(list);
            ListView_EnsureVisible(list,99,FALSE);
            SendMessageW(list,WM_VSCROLL,SB_BOTTOM,0);
            ListView_GetItemRect(list,99,&row,LVIR_BOUNDS);
            const auto top=ListView_GetTopIndex(list);
            const auto gap=r.bottom-row.bottom;
            std::printf("owner=%d edge=%d h=%d extra=%d pitch=%ld fit=%ld per=%d page=%u step=%d top=%d gap=%ld\n",
                owner,border,height,extra,pitch,fit,per,si.nPage,step,top,gap);
            valid &= step==fit && per==fit && gap>=0 && gap<pitch && si.nPage==UINT(fit) && top==100-fit;
        }
        if (owner) {
            for(int height:{190,270,221,260}) {
                ui::place(list,{5,5,745,5+height});
                RedrawWindow(host,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN);
                const auto fit=ListView_GetCountPerPage(list);
                const auto top=ListView_GetTopIndex(list);
                std::printf("resize=%d top=%d fit=%d\n",height,top,fit);
                valid &= top<=100-fit;
                for(int n:{fit-1,fit,fit+1,100000,100}) {
                    ListView_SetItemCountEx(list,n,0);
                    ListView_EnsureVisible(list,n-1,FALSE);
                    RedrawWindow(host,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN);
                    const auto style=GetWindowLongPtrW(list,GWL_STYLE);
                    const auto first=ListView_GetTopIndex(list);
                    const bool ok=first==std::max(0,n-fit) && bool(style&WS_VSCROLL)==(n>fit) && !(style&WS_HSCROLL);
                    if(!ok) std::printf("bad n=%d fit=%d first=%d v=%d h=%d\n",n,fit,first,!!(style&WS_VSCROLL),!!(style&WS_HSCROLL));
                    valid &= ok;
                }
            }
        }
    }
    return valid?0:3;
}

int wmain(int argc,wchar_t** argv) {
    INITCOMMONCONTROLSEX init{sizeof(init),ICC_LISTVIEW_CLASSES};
    if(argc!=2 || wcscmp(argv[1],L"--window") || !InitCommonControlsEx(&init)) return 4;
    int result=0;
    for(auto theme:{ui::Theme::light,ui::Theme::dark})
        for(bool owner:{false,true}) for(bool edge:{false,true})
            if(auto rc=run(owner,edge,theme)) result=rc;
    return result;
}
