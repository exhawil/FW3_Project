#pragma once
#include <commctrl.h>
#pragma comment(lib,"comctl32.lib")

enum class PreviewState { added,replaced,identical,blocked };
struct PreviewStamp {
    DWORD volume=0,indexHigh=0,indexLow=0,attributes=0;
    uint64_t size=0;
    LONGLONG changed=0,written=0;
    bool operator==(const PreviewStamp&) const=default;
};
struct PreviewItem {fs::path path;PreviewState state;PreviewStamp stamp;};
static bool previewChanges=false;
static map<fs::path,PreviewStamp> previewTargets;

static pair<PreviewState,PreviewStamp> preview_file(const fs::path& path) {
    Handle file;
    file.h=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if(file.h==INVALID_HANDLE_VALUE) {
        const auto error=GetLastError();
        return {error==ERROR_FILE_NOT_FOUND || error==ERROR_PATH_NOT_FOUND?PreviewState::added:PreviewState::blocked,{}};
    }
    BY_HANDLE_FILE_INFORMATION info{};
    FILE_BASIC_INFO times{};
    if(!GetFileInformationByHandle(file.h,&info) ||
        (info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DEVICE)) ||
        !GetFileInformationByHandleEx(file.h,FileBasicInfo,&times,sizeof(times)))return {PreviewState::blocked,{}};
    return {PreviewState::replaced,{info.dwVolumeSerialNumber,info.nFileIndexHigh,info.nFileIndexLow,info.dwFileAttributes,
        (uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow,times.ChangeTime.QuadPart,times.LastWriteTime.QuadPart}};
}

enum class PreviewDirectory { present,missing,blocked };

static PreviewDirectory inspect_preview_directory(const fs::path& path) {
    const DWORD attr=GetFileAttributesW(path.c_str());
    if(attr==INVALID_FILE_ATTRIBUTES) {
        const auto code=GetLastError();
        return code==ERROR_FILE_NOT_FOUND || code==ERROR_PATH_NOT_FOUND?PreviewDirectory::missing:PreviewDirectory::blocked;
    }
    return (attr&FILE_ATTRIBUTE_DIRECTORY) && !(attr&FILE_ATTRIBUTE_REPARSE_POINT)?
        PreviewDirectory::present:PreviewDirectory::blocked;
}

static pair<PreviewState,PreviewStamp> preview_destination(const fs::path& path) {
    for(auto parent=path.parent_path();parent.has_relative_path();parent=parent.parent_path())
        if(inspect_preview_directory(parent)==PreviewDirectory::blocked)return {PreviewState::blocked,{}};
    return preview_file(path);
}

// Cache ancestor status within one read-only preview. Applying changes uses fresh checks.
class PreviewDirectories {
    map<fs::path,PreviewDirectory> directories;

    PreviewDirectory directory_status(fs::path path) {
        vector<fs::path> pending;
        auto status=PreviewDirectory::present;
        while(path.has_relative_path()) {
            const auto found=directories.find(path);
            if(found!=directories.end()){status=found->second;break;}
            auto parent=path.parent_path();
            pending.push_back(move(path));
            path=move(parent);
        }
        for(auto it=pending.rbegin();it!=pending.rend();++it) {
            if(status==PreviewDirectory::present)status=inspect_preview_directory(*it);
            directories.emplace(move(*it),status);
        }
        return status;
    }
public:
    pair<PreviewState,PreviewStamp> destination(const fs::path& path) {
        switch(directory_status(path.parent_path())) {
        case PreviewDirectory::missing:return {PreviewState::added,{}};
        case PreviewDirectory::blocked:return {PreviewState::blocked,{}};
        default:return preview_file(path);
        }
    }
};

static void verify_preview_target(const fs::path& path) {
    if(previewTargets.empty())return;
    const auto found=previewTargets.find(path);
    if(found==previewTargets.end())return;
    const auto [state,stamp]=preview_destination(path);
    if(state==PreviewState::blocked || stamp!=found->second || (state==PreviewState::added)!=(found->second.attributes==0))
        throw PathError("Destination changed after preview",L"미리보기 이후 대상이 바뀌었습니다. 변경 미리보기를 다시 열어 주세요.",path);
}

static constexpr const wchar_t* previewLabels[]{L"추가",L"교체",L"동일",L"충돌"};
static constexpr const char* previewStates[]{"add","replace","identical","conflict"};
struct PreviewDialog {
    const fs::path& output;
    const vector<PreviewItem>& rows;
    vector<size_t> selected;
    ui::DialogAppearance appearance{compress_ui::saved_theme()};
};

static INT_PTR CALLBACK preview_dialog(HWND window,UINT message,WPARAM key,LPARAM data) {
    auto* dialog=reinterpret_cast<PreviewDialog*>(GetWindowLongPtrW(window,DWLP_USER));
    switch(message) {
    case WM_INITDIALOG: {
        dialog=reinterpret_cast<PreviewDialog*>(data);
        SetWindowLongPtrW(window,DWLP_USER,data);
        dialog->appearance.apply(window,GetDpiForWindow(window));
        SetDlgItemTextW(window,401,dialog->output.c_str());
        const auto list=GetDlgItem(window,402);
        (void)ui::style_list(dialog->appearance.core,list);
        ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER);
        LVCOLUMNW column{};
        column.mask=LVCF_TEXT|LVCF_WIDTH;
        column.pszText=const_cast<wchar_t*>(L"변경");
        column.cx=dialog->appearance.core.px(66);
        ListView_InsertColumn(list,0,&column);
        column.pszText=const_cast<wchar_t*>(L"경로");
        column.cx=dialog->appearance.core.px(400);
        ListView_InsertColumn(list,1,&column);
        ListView_SetItemCount(list,static_cast<int>(dialog->rows.size()));
        for(const auto id:{IDOK,IDCANCEL})
            (void)ui::style_button(GetDlgItem(window,id),id==IDOK?ui::Button::primary:ui::Button::secondary);
        EnableWindow(GetDlgItem(window,IDOK),FALSE);
        SetTimer(window,1,100,nullptr);
        return TRUE;
    }
    case WM_DRAWITEM:
        if(dialog && ui::draw_button(dialog->appearance.core,*reinterpret_cast<DRAWITEMSTRUCT*>(data)))return TRUE;
        break;
    case WM_NOTIFY: {
        if(!dialog)break;
        const auto* header=reinterpret_cast<const NMHDR*>(data);
        if(header->idFrom!=402)break;
        if(header->code==LVN_GETDISPINFOW) {
            const auto& info=reinterpret_cast<NMLVDISPINFOW*>(data)->item;
            if((info.mask&LVIF_TEXT) && info.iItem>=0 && size_t(info.iItem)<dialog->rows.size()) {
                const auto& row=dialog->rows[info.iItem];
                wcsncpy_s(info.pszText,info.cchTextMax,info.iSubItem?row.path.c_str():previewLabels[static_cast<unsigned>(row.state)],_TRUNCATE);
            }
            return TRUE;
        }
        if(header->code==LVN_ODSTATECHANGED || header->code==LVN_ITEMCHANGED)
            EnableWindow(GetDlgItem(window,IDOK),ListView_GetSelectedCount(header->hwndFrom)>0);
        break;
    }
    case WM_TIMER:if(cancelled())EndDialog(window,IDCANCEL);return TRUE;
    case WM_COMMAND:
        if(LOWORD(key)==IDOK && dialog) {
            const auto list=GetDlgItem(window,402);
            for(int i=-1;(i=ListView_GetNextItem(list,i,LVNI_SELECTED))>=0;) {
                const auto state=dialog->rows[i].state;
                if(state==PreviewState::added || state==PreviewState::replaced)dialog->selected.push_back(i);
            }
            if(!dialog->selected.empty())EndDialog(window,IDOK);
            else MessageBeep(MB_OK);
            return TRUE;
        }
        if(LOWORD(key)==IDCANCEL){EndDialog(window,IDCANCEL);return TRUE;}
        break;
    case WM_CLOSE:EndDialog(window,IDCANCEL);return TRUE;
    }
    if(dialog)compress_ui::apply_dialog_dpi(dialog->appearance,window,message,key);
    return FALSE;
}

static bool apply_extraction_preview(const fs::path& output,const vector<PreviewItem>& rows) {
    if(!progress) {
        cout<<"output\t"<<utf8(output.wstring())<<"\n";
        for(const auto& row:rows)cout<<previewStates[static_cast<unsigned>(row.state)]<<"\t"<<utf8(row.path.generic_wstring())<<"\n";
        return false;
    }
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&controls);
    PreviewDialog dialog{output,rows};
    const auto action=DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(202),nullptr,
        preview_dialog,reinterpret_cast<LPARAM>(&dialog));
    if(action==-1)fail("Cannot display extraction preview");
    if(action!=IDOK) {
        InterlockedExchange(&progress->cancelled,1);
        fail("Cancelled");
    }
    includePaths.clear();
    for(auto index:dialog.selected) {
        const auto& row=rows[index];
        includePaths.insert(row.path.generic_wstring());
        previewTargets.emplace(output/row.path,row.stamp);
    }
    for(const auto& [path,stamp]:previewTargets)verify_preview_target(path);
    conflictPolicy=Conflict::Overwrite;
    changedOnly=false;
    return true;
}
