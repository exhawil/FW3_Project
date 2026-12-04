#define UNICODE
#define _UNICODE
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <string>
#include <vector>
#include <set>
#include <algorithm>
#include <cwctype>
#include "ui.h"
#include "Fw3Data.hpp"
#include "volumes.h"
#include <uxtheme.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <fstream>
#include <memory>
#include <atomic>
#include <thread>
#include <cstring>
#include "archive_paths.h"
#include "selection_manifest.h"
#include "zip_revision.h"
#pragma comment(lib,"shlwapi.lib")
#include <map>
#include <objidl.h>
#pragma comment(lib,"uxtheme.lib")
static std::wstring archiveName;
#include <commdlg.h>
#include <ctime>
#include <cstdint>
#pragma comment(lib,"comdlg32.lib")
#pragma comment(lib,"msimg32.lib")

struct Row {
    std::wstring path, name;
    bool directory = false;
    uint64_t size = 0, packed = UINT64_MAX;
    int64_t modified = 0;
    int parent = 0;
    std::vector<int> children;
    HTREEITEM node = nullptr;
};
static auto rowStorage=std::make_shared<std::vector<Row>>(1);
static auto& rows=*rowStorage;
static std::wstring archivePath, guiExe;
static std::wstring archiveRevision;
struct ListingJob {
    HANDLE file=INVALID_HANDLE_VALUE, process=nullptr;
    HANDLE source=INVALID_HANDLE_VALUE;
    std::atomic<bool> cancelled=false, finished=false;
    DWORD result=1;
    size_t folders=0;
    std::vector<Row> rows{1};
    std::wstring error;
    ~ListingJob() {
        if(process)CloseHandle(process);
        if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);
        if(source!=INVALID_HANDLE_VALUE)CloseHandle(source);
    }
};
static std::shared_ptr<ListingJob> listing;
static HWND list, tree, status, searchBox, buttons[11];
static ui::Context viewUi;
static ui::ToolbarLayout toolbarLayout;
static ui::DetailImages detailIcons;
static UINT imageDpi=0;
static constexpr wchar_t folderWidthSetting[]=L"FolderPaneWidthDip";
static constexpr int splitterWidth=7, minimumFolderWidth=88, minimumListWidth=220;
static DWORD preferredFolderWidth=0, widthBeforeDrag=0;
static RECT splitter{};
static int splitterOffset=0, splitterStart=0;
static bool splitterDragging=false, splitterHot=false;

static int current = 0;
static HANDLE extraction = nullptr;
static bool loaded = false;
static bool folderSelected = false;
static std::vector<std::wstring> zipChanges;
static bool refreshAfterMutation=false;
static constexpr int searchId=9;
static constexpr int previewChangesId=10;
static constexpr int editZipId=11,saveZipId=12;
static constexpr UINT_PTR viewTimer=4;
static std::wstring listingSummary,searchText;
static int sortColumn=0;
static bool sortAscending=true,customRows=false,viewPending=false;
static std::vector<int> displayed;
struct ViewJob {
    std::atomic<bool> cancelled=false,finished=false;
    bool failed=false;
    std::vector<int> matches;
};
static std::shared_ptr<ViewJob> viewJob;
static std::map<std::wstring,int> iconCache;
#include "command_line.h"
static std::wstring fold(std::wstring s){for(auto& c:s)c=(wchar_t)towlower(c);return s;}
static std::wstring_view extensionView(const Row& row) {
    auto dot=row.path.find_last_of(L'.');
    auto slash=row.path.find_last_of(L'/');
    if(row.directory || dot==std::wstring::npos || (slash!=std::wstring::npos && dot<slash)) return {};
    return std::wstring_view(row.path).substr(dot+1);
}
static std::wstring extension(const Row& row) {return std::wstring(extensionView(row));}
static int shellIcon(bool directory,const std::wstring& ext) {
    auto key=directory?L"/":fold(ext);
    auto found=iconCache.find(key);
    if(found!=iconCache.end()) return found->second;
    std::wstring sample=directory || ext.empty()?L"item":L"item."+ext;
    SHFILEINFOW info{};
    const auto size=viewUi.dpi()>ui::baseDpi?SHGFI_LARGEICON:SHGFI_SMALLICON;
    int index=I_IMAGENONE;
    if(SHGetFileInfoW(sample.c_str(),directory?FILE_ATTRIBUTE_DIRECTORY:FILE_ATTRIBUTE_NORMAL,
                     &info,sizeof(info),SHGFI_USEFILEATTRIBUTES|SHGFI_ICON|size)) {
        const auto image=detailIcons.add(info.hIcon);
        if(image>=0) index=image;
        DestroyIcon(info.hIcon);
    }
    return iconCache[key]=index;
}

static void updateDetailIcons() {
    if(imageDpi==viewUi.dpi()) return;
    auto previous=TreeView_SetImageList(tree,nullptr,TVSIL_NORMAL);
    if(!detailIcons.reset(list,viewUi.dpi())) {
        TreeView_SetImageList(tree,previous,TVSIL_NORMAL);
        return;
    }
    imageDpi=viewUi.dpi();
    iconCache.clear();
    TreeView_SetImageList(tree,detailIcons.get(),TVSIL_NORMAL);
    for(size_t i=0;i<rows.size();++i) {
        if(!rows[i].node) continue;
        TVITEMW item{};
        item.mask=TVIF_IMAGE|TVIF_SELECTEDIMAGE;
        item.hItem=rows[i].node;
        item.iImage=item.iSelectedImage=i?shellIcon(true,L""):shellIcon(false,extension({archiveName}));
        TreeView_SetItem(tree,&item);
    }
}

struct ListingBytes {
    const unsigned char* next;
    size_t remaining;
    bool read(void* out,size_t size) {
        if(size>remaining)return false;
        std::memcpy(out,next,size);
        next+=size;
        remaining-=size;
        return true;
    }
};

static bool loadRows(ListingJob& job,ListingBytes data) {
    DWORD count;
    if(!data.read(&count,4) || count>1000000 || count>data.remaining/32)return false;
    auto& rows=job.rows;
    rows.reserve(static_cast<size_t>(count)+1);
    using FolderKey=std::pair<int,std::wstring>;
    const auto byFolder=[](const FolderKey& a,const FolderKey& b) {
        return a.first!=b.first?a.first<b.first:volumes::compare_paths(a.second,b.second)<0;
    };
    std::map<FolderKey,int,decltype(byFolder)> folders(byFolder);
    for (DWORD i=0;i<count;++i) {
        DWORD length, directory;
        uint64_t size, packed;
        int64_t modified;
        if(job.cancelled || !data.read(&length,4) || !length || length>32767)return false;
        std::wstring path(length,L'\0');
        if(!data.read(path.data(),length*2) || !data.read(&size,8) || !data.read(&directory,4)
            || !data.read(&packed,8) || !data.read(&modified,8))return false;
        std::replace(path.begin(),path.end(),L'\\',L'/');
        while (!path.empty() && path.back()==L'/') path.pop_back();
        int parent=0;
        for (size_t pos=0;pos<path.size();) {
            size_t end=path.find(L'/',pos);
            bool last=end==std::wstring::npos;
            auto name=path.substr(pos,end-pos);
            bool folder=!last || directory;
            int index=static_cast<int>(rows.size());
            bool insert=true;
            if (folder) {
                auto result=folders.emplace(std::make_pair(parent,name),index);
                index=result.first->second;
                insert=result.second;
            }
            if (insert) {
                if(folder)++job.folders;
                rows[parent].children.push_back(index);
                Row row;
                row.path=path.substr(0,end);
                row.name=name;
                row.directory=folder;
                row.parent=parent;
                rows.push_back(std::move(row));
            }
            if (last) {
                rows[index].size=size;
                rows[index].packed=packed;
                rows[index].modified=modified;
                break;
            }
            parent=index;
            pos=end+1;
        }
    }
    for(auto& row:rows) {
        if(job.cancelled)return false;
        if(row.children.size()<2)continue;
        std::stable_sort(row.children.begin(),row.children.end(),[&rows](int a,int b){
            if(rows[a].directory!=rows[b].directory)return rows[a].directory;
            return CompareStringOrdinal(rows[a].name.c_str(),-1,rows[b].name.c_str(),-1,TRUE)==CSTR_LESS_THAN;
        });
    }
    return true;
}

static void readListing(ListingJob& job) {
    DWORD code=1;
    if(WaitForSingleObject(job.process,INFINITE)!=WAIT_OBJECT_0 ||
       !GetExitCodeProcess(job.process,&code) || job.cancelled)return;
    if(code==2){job.result=2;return;}
    LARGE_INTEGER size{};
    if(!GetFileSizeEx(job.file,&size) || size.QuadPart<4 || uint64_t(size.QuadPart)>SIZE_MAX)return;
    HANDLE mapping=CreateFileMappingW(job.file,nullptr,PAGE_READONLY,0,0,nullptr);
    if(!mapping)return;
    const auto* bytes=static_cast<const unsigned char*>(MapViewOfFile(mapping,FILE_MAP_READ,0,0,0));
    CloseHandle(mapping);
    if(!bytes)return;
    struct Unmap {const void* bytes;~Unmap(){UnmapViewOfFile(bytes);}} unmap{bytes};
    ListingBytes data{bytes,static_cast<size_t>(size.QuadPart)};
    if(code==0) {
        if(loadRows(job,data))job.result=0;
    }else {
        DWORD length=0;
        if(data.read(&length,4) && length && length<=4096) {
            std::wstring message(length,L'\0');
            if(data.read(message.data(),length*2))job.error=std::move(message);
        }
    }
}

static int rowAt(int item) {
    const auto& visible=customRows?displayed:rows[current].children;
    int offset=item-(current!=0 && searchText.empty());
    if(offset<0 || static_cast<size_t>(offset)>=visible.size())return -1;
    return visible[offset];
}

static void updateActions() {
    int first=ListView_GetNextItem(list,-1,LVNI_SELECTED);
    bool selected=first>=0 && (rowAt(first)>=0 || ListView_GetNextItem(list,first,LVNI_SELECTED)>=0);
    EnableWindow(buttons[1],loaded && !extraction && (selected || first<0));
    EnableWindow(buttons[3],loaded && !extraction && (selected || folderSelected));
    EnableWindow(buttons[4],current!=0);
    EnableWindow(buttons[7],loaded && !extraction);
    EnableWindow(buttons[8],loaded && !extraction);
    const bool zip=loaded && !extraction && !archiveRevision.empty();
    EnableWindow(buttons[9],zip);
    EnableWindow(buttons[10],zip && !zipChanges.empty());
    EnableWindow(searchBox,loaded);
}

static void showDisplayedRows() {
    ListView_SetItemState(list,-1,0,LVIS_SELECTED|LVIS_FOCUSED);
    const auto count=static_cast<int>(customRows?displayed.size():rows[current].children.size())+(current!=0 && searchText.empty());
    ListView_SetItemCountEx(list,count,0);
    if(count)ListView_EnsureVisible(list,0,FALSE);
    InvalidateRect(list,nullptr,TRUE);
    updateActions();
}

static void startViewJob() {
    viewPending=false;
    auto job=std::make_shared<ViewJob>();
    const auto query=searchText;
    const auto folder=current;
    const auto column=sortColumn;
    const auto ascending=sortAscending;
    viewJob=job;
    try {
        std::thread([job,source=rowStorage,query,folder,column,ascending] {
            try {
                const auto& rows=*source;
                auto& selection=job->matches;
                if(query.empty())selection=rows[folder].children;
                else for(size_t i=1;i<rows.size() && !job->cancelled;++i) {
                    const auto& path=rows[i].path;
                    if(FindStringOrdinal(FIND_FROMSTART,path.data(),static_cast<int>(path.size()),
                        query.data(),static_cast<int>(query.size()),TRUE)>=0)selection.push_back(static_cast<int>(i));
                }
                if(!job->cancelled && selection.size()>1) {
                    auto textOrder=[](std::wstring_view a,std::wstring_view b) {
                        if(a.empty() || b.empty())return int(!a.empty())-int(!b.empty());
                        return CompareStringOrdinal(a.data(),static_cast<int>(a.size()),b.data(),static_cast<int>(b.size()),TRUE)-CSTR_EQUAL;
                    };
                    auto numberOrder=[](auto a,auto b){return int(a>b)-int(a<b);};
                    std::stable_sort(selection.begin(),selection.end(),[&](int left,int right) {
                        const auto& a=rows[left];
                        const auto& b=rows[right];
                        if(a.directory!=b.directory)return a.directory;
                        int order=0;
                        switch(column) {
                        case 1:order=numberOrder(a.packed,b.packed);break;
                        case 2:order=numberOrder(a.size,b.size);break;
                        case 3:order=textOrder(extensionView(a),extensionView(b));break;
                        case 4:order=numberOrder(a.modified,b.modified);break;
                        }
                        if(!order)order=query.empty()?textOrder(a.name,b.name):textOrder(a.path,b.path);
                        return ascending?order<0:order>0;
                    });
                }
            }catch(const std::exception&){job->failed=true;}
            job->finished.store(true,std::memory_order_release);
        }).detach();
    }catch(const std::system_error&) {
        job->failed=true;
        job->finished=true;
    }
}

static void refreshView(HWND w,bool debounce=false) {
    KillTimer(w,viewTimer);
    if(viewJob)viewJob->cancelled=true;
    viewJob.reset();
    viewPending=false;
    displayed.clear();
    customRows=!searchText.empty() || sortColumn!=0 || !sortAscending;
    showDisplayedRows();
    if(customRows) {
        SetWindowTextW(status,searchText.empty()?L"목록 정렬 중…":L"검색 중…");
        if(debounce)viewPending=true;
        else startViewJob();
        SetTimer(w,viewTimer,debounce?120:20,nullptr);
    }else if(!listingSummary.empty())SetWindowTextW(status,listingSummary.c_str());
}

static void showFolder(int index) {
    current=index;
    folderSelected=index!=0;
    if(!searchText.empty())SetWindowTextW(searchBox,L"");
    else refreshView(GetParent(list));
}

static void insertNode(int index,HTREEITEM parent) {
    auto& row=rows[index];
    TVINSERTSTRUCTW insert{};
    insert.hParent=parent;
    insert.hInsertAfter=TVI_FIRST;
    insert.item.mask=TVIF_TEXT|TVIF_PARAM|TVIF_IMAGE|TVIF_SELECTEDIMAGE|TVIF_CHILDREN;
    insert.item.pszText=index?row.name.data():archiveName.data();
    insert.item.lParam=index;
    insert.item.iImage=insert.item.iSelectedImage=index?shellIcon(true,L""):shellIcon(false,extension({archiveName}));
    insert.item.cChildren=!row.children.empty() && rows[row.children.front()].directory;
    row.node=TreeView_InsertItem(tree,&insert);
}

static void populateTree(int index) {
    const auto& row=rows[index];
    if(TreeView_GetChild(tree,row.node)) return;
    auto end=std::find_if(row.children.begin(),row.children.end(),[](int i){return !rows[i].directory;});
    while(end!=row.children.begin()) insertNode(*--end,row.node);
}

static void navigate(int index) {
    std::vector<int> parents;
    for(int item=index;item;item=rows[item].parent)parents.push_back(rows[item].parent);
    for(auto it=parents.rbegin();it!=parents.rend();++it)TreeView_Expand(tree,rows[*it].node,TVE_EXPAND);
    TreeView_SelectItem(tree,rows[index].node);
    TreeView_EnsureVisible(tree,rows[index].node);
}

static std::wstring sizeText(uint64_t bytes) {
    wchar_t buffer[64];
    if(bytes<1024) return std::to_wstring(bytes)+L" B";
    double amount=static_cast<double>(bytes);
    const wchar_t* units[]={L"KB",L"MB",L"GB",L"TB",L"PB",L"EB"};
    for(auto unit:units) {
        amount/=1024;
        if(amount<1024) {
            swprintf_s(buffer,L"%.1f %s",amount,unit);
            return buffer;
        }
    }
    return {};
}

static void fillList(size_t folders) {
    loaded=true;
    shellIcon(true,L"");
    insertNode(0,TVI_ROOT);
    TreeView_Expand(tree,rows[0].node,TVE_EXPAND);
    const auto& top=rows[0].children;
    int initial=top.size()==1 && rows[top.front()].directory?top.front():0;
    navigate(initial);
    folderSelected=false;
    TreeView_Expand(tree,rows[initial].node,TVE_EXPAND);
    std::wstring summary=L"파일: "+std::to_wstring(rows.size()-1-folders)+L", 폴더: "+std::to_wstring(folders);
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if(GetFileAttributesExW(archivePath.c_str(),GetFileExInfoStandard,&info))
        summary+=(volumes::parse(archivePath).numbered || volumes::parse(archivePath).classic?L", 현재 조각 크기: ":L", 압축 파일 크기: ")+sizeText((uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow);
    summary+=L"  ";
    listingSummary=std::move(summary);
    SetWindowTextW(status,listingSummary.c_str());
    updateActions();
}

static bool launch(HWND w,const std::wstring& args,bool closeAfterExtraction=false,bool inheritSelection=false) {
    auto command=quote_argument(guiExe)+L" "+args;
    if(command.size()>32000) {
        MessageBoxW(w,L"선택 항목의 경로가 너무 깁니다. 나누어 선택하세요.",L"FW3 Compress",MB_ICONERROR);
        return false;
    }
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if(CreateProcessW(guiExe.c_str(),command.data(),nullptr,nullptr,inheritSelection,0,nullptr,nullptr,&si,&pi)) {
        CloseHandle(pi.hThread);
        if(closeAfterExtraction) {
            extraction=pi.hProcess;
            updateActions();
            SetTimer(w,2,100,nullptr);
        } else CloseHandle(pi.hProcess);
        return true;
    }
    MessageBoxW(w,L"작업을 시작할 수 없습니다.",L"FW3 Compress",MB_ICONERROR);
    return false;
}

static bool launchSelected(HWND w,const std::wstring& args,const std::vector<std::wstring>& paths,
                           const wchar_t* flag=L" --include-handle ") {
    wchar_t directory[MAX_PATH],name[MAX_PATH];
    if(!GetTempPathW(MAX_PATH,directory) || !GetTempFileNameW(directory,L"fw3",0,name))return false;
    SECURITY_ATTRIBUTES attributes{sizeof(attributes),nullptr,TRUE};
    HANDLE manifest=CreateFileW(name,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_DELETE,&attributes,
        OPEN_EXISTING,FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
    if(manifest==INVALID_HANDLE_VALUE){DeleteFileW(name);return false;}
    struct CloseManifest {HANDLE file;~CloseManifest(){CloseHandle(file);}} close{manifest};
    try {
        if(!write_selection_manifest(manifest,paths))return false;
        return launch(w,args+flag+std::to_wstring(reinterpret_cast<uintptr_t>(manifest)),true,true);
    }catch(const std::exception&){return false;}
}

static bool startListing(const std::wstring& path) {
    auto job=std::make_shared<ListingJob>();
    std::wstring revision;
    if(volumes::lower(std::filesystem::path(path).extension().wstring())==L".zip") {
        job->source=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(job->source!=INVALID_HANDLE_VALUE)revision=zip_revision(job->source);
    }
    auto cli=guiExe.substr(0,guiExe.find_last_of(L"\\/")+1)+L"fw3.exe";
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    wchar_t tmpDir[MAX_PATH],tmpName[MAX_PATH];
    if(!GetTempPathW(MAX_PATH,tmpDir) || !GetTempFileNameW(tmpDir,L"fw3",0,tmpName))return false;
    job->file=CreateFileW(tmpName,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        &sa,OPEN_EXISTING,FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
    if(job->file==INVALID_HANDLE_VALUE){DeleteFileW(tmpName);return false;}
    auto command=quote_argument(cli)+L" list-details "+quote_argument(path)+L" --result-handle "+
        std::to_wstring(reinterpret_cast<uintptr_t>(job->file));
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if(!CreateProcessW(cli.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi)) {
        MessageBoxW(nullptr,L"fw3.exe를 실행할 수 없습니다.",L"FW3 Compress",MB_OK|MB_ICONERROR);
        return false;
    }
    CloseHandle(pi.hThread);
    job->process=pi.hProcess;
    try {
        std::thread([job] {
            try {readListing(*job);}catch(const std::exception&){}
            job->finished.store(true,std::memory_order_release);
        }).detach();
    }catch(const std::system_error&) {
        TerminateProcess(job->process,2);
        return false;
    }
    listing=std::move(job);
    archivePath=path;
    archiveRevision=std::move(revision);
    archiveName=std::filesystem::path(path).filename().wstring();
    return true;
}
static void watchListing(HWND w){
    if(listing->finished.load(std::memory_order_acquire))PostMessageW(w,WM_TIMER,1,0);
    else SetTimer(w,1,20,nullptr);
}

static void cancelListing() {
    if(!listing)return;
    listing->cancelled=true;
    if(WaitForSingleObject(listing->process,0)==WAIT_TIMEOUT)TerminateProcess(listing->process,2);
    listing.reset();
}
bool showSplitSettings(HWND owner);
static void chooseFile(HWND w,bool compress,bool split=false) {
    wchar_t path[32768]{};
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner=w;
    dialog.lpstrFile=path;
    dialog.nMaxFile=32768;
    dialog.lpstrFilter=compress?L"모든 파일\0*.*\0":L"압축 파일\0*.zip;*.7z;*.rar;*.zip.???;*.7z.???;*.z??;*.z???;*.fw3rec\0모든 파일\0*.*\0";
    dialog.lpstrTitle=compress?L"압축할 파일 선택":L"압축 파일 열기";
    dialog.Flags=OFN_FILEMUSTEXIST|OFN_NOCHANGEDIR|OFN_EXPLORER;
    if(!GetOpenFileNameW(&dialog))return;
    if(!compress && volumes::lower(std::filesystem::path(path).extension().wstring())==L".fw3rec"){launch(w,L"repair "+quote_argument(path));return;}
    if(!compress && archivePath.empty()){
        if(startListing(path)){
            SetWindowTextW(w,(archiveName+L"  ·  FW3 Compress").c_str());
            SetWindowTextW(status,L"목록 읽는 중...");
            watchListing(w);
        }
        return;
    }
    launch(w,(split?L"split ":compress?L"choose-format ":L"view ")+quote_argument(path));
}

static const wchar_t* columns[]={L"이름",L"압축 크기",L"원본 크기",L"파일 종류",L"수정한 날짜"};
static int widths[]={0,92,92,106,169};
static bool visible[]={true,true,true,true,true};
static const wchar_t* labels[]={L"열기",L"풀기",L"새로 압축",L"선택 항목 풀기",L"상위 폴더",L"칼럼 설정",L"옵션",L"무결성 검사"};
static constexpr ui::ToolIcon toolIcons[]{ui::ToolIcon::folder,ui::ToolIcon::extract,ui::ToolIcon::archive,
    ui::ToolIcon::extractSelection,ui::ToolIcon::up,ui::ToolIcon::columns,ui::ToolIcon::settings,ui::ToolIcon::apply};
static constexpr int toolWidths[]{28,54,96,112,28,34,34,28};
static constexpr int toolbarInset=8;
static int clampFolderWidth(int width,int wanted) {
    const int maximum=std::max(0,width-viewUi.px(splitterWidth)-viewUi.px(minimumListWidth));
    return std::clamp(wanted,std::min(viewUi.px(minimumFolderWidth),maximum),maximum);
}

static void layoutPanes(HWND w,const RECT& client) {
    const int width=client.right, top=viewUi.px(ui::metrics::toolbarRow*static_cast<int>(toolbarLayout.rows()));
    const int bottom=std::max(top,static_cast<int>(client.bottom)-viewUi.px(26));
    const auto maxDip=static_cast<DWORD>(std::max(0,viewUi.dip(width)));
    const int preferred=preferredFolderWidth ? viewUi.px(static_cast<int>(std::min(preferredFolderWidth,maxDip)))
                                             : std::min(viewUi.px(200),width/4);
    const int side=clampFolderWidth(width,preferred);
    const int right=std::min(width,side+viewUi.px(splitterWidth));
    const auto old=splitter;
    splitter={side,top,right,bottom};
    ui::place(tree,{0,top,side,bottom});
    ui::place(list,{right,top,width,bottom});
    if(!EqualRect(&old,&splitter)) {
        InvalidateRect(w,&old,FALSE);
        InvalidateRect(w,&splitter,FALSE);
    }
    RECT listClient{};
    GetClientRect(list,&listClient);
    int nameWidth=listClient.right;
    for(int i=1;i<5;i++) {
        int size=visible[i]?viewUi.px(widths[i]):0;
        if(ListView_GetColumnWidth(list,i)!=size) ListView_SetColumnWidth(list,i,size);
        nameWidth-=size;
    }
    nameWidth=widths[0]?viewUi.px(widths[0]):std::max(viewUi.px(110),nameWidth);
    if(ListView_GetColumnWidth(list,0)!=nameWidth) ListView_SetColumnWidth(list,0,nameWidth);
}

static void layout(HWND w,bool placeToolbar=true) {
    RECT r{};
    GetClientRect(w,&r);
    const auto rows=toolbarLayout.rows();
    constexpr int top=(ui::metrics::toolbarRow-ui::metrics::toolbarButton)/2;
    constexpr int bottom=top+ui::metrics::toolbarButton;
    const int right=viewUi.dip(r.right)-toolbarInset;
    ui::place(buttons[0],viewUi.rect(toolbarInset,top,toolbarInset+toolWidths[0],bottom));
    constexpr int saveLeft=toolbarInset+toolWidths[0]+4;
    ui::place(buttons[10],viewUi.rect(saveLeft,top,saveLeft+28,bottom));
    ui::place(buttons[6],viewUi.rect(right-toolWidths[6],top,right,bottom));
    if(placeToolbar) toolbarLayout.place(viewUi.rect(saveLeft+32,top,right-toolWidths[6]-4,bottom),
                        {{{buttons[1],toolWidths[1]},{buttons[3],toolWidths[3]}},
                         {{buttons[2],toolWidths[2]}},
                         {{buttons[4],toolWidths[4]},{buttons[5],toolWidths[5]}},
                         {{buttons[7],toolWidths[7]},{buttons[8],28}},
                         {{buttons[9],34}},
                         {{searchBox,198}}},
                        viewUi.px(toolbarInset),viewUi.px(right));
    layoutPanes(w,r);
    ui::place(status,{0,splitter.bottom,r.right,r.bottom});
    if(!placeToolbar || rows!=toolbarLayout.rows()) InvalidateRect(w,nullptr,FALSE);
}

static void pointSplitter(HWND w,POINT point) {
    const bool hot=PtInRect(&splitter,point)!=FALSE;
    if(hot==splitterHot) return;
    splitterHot=hot;
    if(hot) {
        TRACKMOUSEEVENT event{sizeof(event),TME_LEAVE,w,0};
        TrackMouseEvent(&event);
    }
    InvalidateRect(w,&splitter,FALSE);
}

static void moveSplitter(HWND w,int x) {
    RECT client{};
    GetClientRect(w,&client);
    const int width=clampFolderWidth(client.right,x-splitterOffset);
    const DWORD desired=width==splitterStart?widthBeforeDrag:static_cast<DWORD>(viewUi.dip(width));
    if(preferredFolderWidth==desired) return;
    preferredFolderWidth=desired;
    layoutPanes(w,client);
}

static void finishSplitter(HWND w,bool commit) {
    if(!splitterDragging) return;
    splitterDragging=false;
    if(GetCapture()==w) ReleaseCapture();
    if(preferredFolderWidth!=widthBeforeDrag) {
        if(commit) {
            if(!ui::write_setting(compress_ui::settingsKey,folderWidthSetting,preferredFolderWidth))
                MessageBoxW(w,L"폴더 영역 너비를 저장할 수 없습니다.",L"FW3 Compress",MB_OK|MB_ICONWARNING);
        } else {
            preferredFolderWidth=widthBeforeDrag;
            RECT client{};
            GetClientRect(w,&client);
            layoutPanes(w,client);
        }
    }
    InvalidateRect(w,&splitter,FALSE);
}

static bool styleViewer(HWND w,UINT dpi) {
    if(!viewUi.update_resources(dpi,compress_ui::saved_theme())) return false;
    viewUi.apply_window_theme(w);
    (void)ui::style_list(viewUi,list);
    updateDetailIcons();
    ui::style_tree(viewUi,tree);
    viewUi.set_font(status,ui::Type::caption);
    viewUi.set_font(searchBox);
    ui::style_toolbar_edit(searchBox,viewUi,L"찾기");
    for(const auto button:buttons) viewUi.set_font(button);
    viewUi.release_previous_fonts();
    RedrawWindow(w,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
    return true;
}

#include "viewer_drag.h"

static void showCell(NMLVDISPINFOW& info) {
    auto& cell=info.item;
    int index=rowAt(cell.iItem);
    std::wstring value;
    if(index<0) {
        if(!cell.iSubItem) value=L"..";
        if(cell.mask&LVIF_IMAGE) cell.iImage=shellIcon(true,L"");
    } else {
        const auto& row=rows[index];
        if(cell.mask&LVIF_IMAGE) cell.iImage=shellIcon(row.directory,extension(row));
        if(cell.mask&LVIF_TEXT) switch(cell.iSubItem) {
        case 0: value=searchText.empty()?row.name:row.path;break;
        case 1: if(!row.directory && row.packed!=UINT64_MAX) value=sizeText(row.packed);break;
        case 2: if(!row.directory) value=sizeText(row.size);break;
        case 3: if(!row.directory) {
            value=extension(row);
            value+=value.empty()?L"파일":L" 파일";
        } break;
        case 4: if(row.modified) {
            std::tm local{};
            if(!_localtime64_s(&local,&row.modified)) {
                wchar_t date[64];
                swprintf_s(date,L"%04d-%02d-%02d %s %d:%02d:%02d",local.tm_year+1900,local.tm_mon+1,
                    local.tm_mday,local.tm_hour<12?L"오전":L"오후",(local.tm_hour+11)%12+1,local.tm_min,local.tm_sec);
                value=date;
            }
        } break;
        }
    }
    if(cell.mask&LVIF_TEXT) lstrcpynW(cell.pszText,value.c_str(),cell.cchTextMax);
}

struct Preview {
    archive_drag::Staging stage;
    std::filesystem::path member;
    HANDLE worker=nullptr, application=nullptr;
    ~Preview(){
        if(worker)CloseHandle(worker);
        if(application)CloseHandle(application);
    }
};
static std::vector<std::unique_ptr<Preview>> previews;
static bool closingViewer=false,pollingPreviews=false;
static constexpr UINT_PTR previewTimer=3;

static bool startPreview(HWND w,const Row& row) {
    const auto count=previews.size();
    try {
        const auto storage=fw3::data::directory(compress_ui::settingsKey);
        if(storage.empty())return false;
        const auto folder=storage/L"Preview";
        std::filesystem::create_directories(folder);
        if(GetFileAttributesW(folder.c_str())&FILE_ATTRIBUTE_REPARSE_POINT)return false;
        if(previews.empty()) {
            std::error_code error;
            for(std::filesystem::directory_iterator it(folder,error),end;!error && it!=end;it.increment(error))
                if(it->path().filename().wstring().starts_with(L"FW3-drag-{"))
                    archive_drag::Staging::clean_preview(it->path());
        }
        auto job=std::make_unique<Preview>();
        job->member=checked_archive_path(row.path);
        if(!SetTimer(w,previewTimer,100,nullptr))return false;
        previews.push_back(std::move(job));
        auto& preview=*previews.back();
        if(SUCCEEDED(preview.stage.start(archivePath,{preview.member.generic_wstring()},preview.worker,&folder)))return true;
    }catch(const std::exception&){}
    if(previews.size()>count)previews.pop_back();
    return false;
}

static void pollPreviews(HWND w) {
    if(pollingPreviews)return;
    pollingPreviews=true;
    KillTimer(w,previewTimer);
    for(auto it=previews.begin();it!=previews.end();) {
        auto& preview=**it;
        bool discard=closingViewer;
        if(preview.worker) {
            if(WaitForSingleObject(preview.worker,0)==WAIT_TIMEOUT){++it;continue;}
            DWORD code=1;
            GetExitCodeProcess(preview.worker,&code);
            CloseHandle(preview.worker);
            preview.worker=nullptr;
            discard=discard || code!=0;
            if(!discard) {
                const auto target=preview.stage.root/L"files"/preview.member;
                const auto parent=target.parent_path();
                const DWORD attributes=GetFileAttributesW(target.c_str());
                SHELLEXECUTEINFOW open{sizeof(open)};
                open.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC;
                open.hwnd=w;
                open.lpFile=target.c_str();
                open.lpDirectory=parent.c_str();
                open.nShow=SW_SHOWNORMAL;
                if(attributes==INVALID_FILE_ATTRIBUTES ||
                   (attributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) ||
                   !ShellExecuteExW(&open)) {
                    MessageBoxW(w,L"압축 파일에서 꺼낸 항목을 열 수 없습니다.",L"FW3 Compress",MB_ICONERROR);
                    discard=true;
                }else preview.application=open.hProcess;
            }
        }else if(preview.application && WaitForSingleObject(preview.application,0)==WAIT_OBJECT_0)
            discard=true;
        if(discard || closingViewer)it=previews.erase(it);
        else ++it;
    }
    pollingPreviews=false;
    if(closingViewer && previews.empty())DestroyWindow(w);
    else if(closingViewer || std::any_of(previews.begin(),previews.end(),[](const auto& preview){
        return preview->worker || preview->application;
    }))SetTimer(w,previewTimer,100,nullptr);
}

static void activate(HWND w,int item) {
    if(item<0) return;
    int index=rowAt(item);
    if(index<0 && current) navigate(rows[current].parent);
    else if(index>=0 && rows[index].directory) {
        if(!searchText.empty())SetWindowTextW(searchBox,L"");
        navigate(index);
    }
    else if(index>=0 && !closingViewer && !pollingPreviews && !extraction && !startPreview(w,rows[index]))
        MessageBoxW(w,L"임시 파일을 준비할 수 없습니다.",L"FW3 Compress",MB_ICONERROR);
}

static void stage_zip_inputs(HWND owner,bool folders) {
    Microsoft::WRL::ComPtr<IFileOpenDialog> picker;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(picker.GetAddressOf()))))return;
    FILEOPENDIALOGOPTIONS flags{};
    if(FAILED(picker->GetOptions(&flags)) ||
        FAILED(picker->SetOptions(flags|FOS_FORCEFILESYSTEM|FOS_ALLOWMULTISELECT|(folders?FOS_PICKFOLDERS:0))) ||
        FAILED(picker->Show(owner)))return;
    Microsoft::WRL::ComPtr<IShellItemArray> items;
    if(FAILED(picker->GetResults(items.GetAddressOf())))return;
    DWORD count=0;
    if(FAILED(items->GetCount(&count)))return;
    const auto prefix=L"A\t"+(current?rows[current].path:std::wstring{})+L"\t";
    for(DWORD i=0;i<count;++i) {
        Microsoft::WRL::ComPtr<IShellItem> item;
        PWSTR path=nullptr;
        if(SUCCEEDED(items->GetItemAt(i,item.GetAddressOf())) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))) {
            auto change=prefix+path;
            if(std::find(zipChanges.begin(),zipChanges.end(),change)==zipChanges.end())zipChanges.push_back(std::move(change));
        }
        CoTaskMemFree(path);
    }
}

static void edit_zip_menu(HWND w) {
    constexpr UINT addFiles=1,addFolders=2,remove=3,discard=4,protect=5;
    const bool hasSelection=ListView_GetSelectedCount(list)>0 || (folderSelected && current);
    HMENU menu=CreatePopupMenu();
    if(!menu)return;
    AppendMenuW(menu,MF_STRING,addFiles,L"파일 추가 또는 교체");
    AppendMenuW(menu,MF_STRING,addFolders,L"폴더 추가");
    AppendMenuW(menu,MF_STRING|(hasSelection?MF_ENABLED:MF_GRAYED),remove,L"선택 항목 삭제");
    AppendMenuW(menu,MF_STRING|(zipChanges.empty()?MF_GRAYED:MF_ENABLED),discard,L"대기 중인 변경 취소");
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,MF_STRING|(zipChanges.empty()?MF_ENABLED:MF_GRAYED),protect,L"비밀번호 추가");
    RECT bounds{};
    GetWindowRect(buttons[9],&bounds);
    const int choice=ui::track_popup_menu(viewUi,menu,0,bounds.left,bounds.bottom,w);
    DestroyMenu(menu);
    if(choice==addFiles || choice==addFolders)stage_zip_inputs(w,choice==addFolders);
    else if(choice==remove) {
        auto stage=[](int index) {
            if(index<=0)return;
            auto change=L"D\t"+rows[index].path;
            if(std::find(zipChanges.begin(),zipChanges.end(),change)==zipChanges.end())zipChanges.push_back(std::move(change));
        };
        if(folderSelected && current && !ListView_GetSelectedCount(list))stage(current);
        else for(int i=-1;(i=ListView_GetNextItem(list,i,LVNI_SELECTED))>=0;)stage(rowAt(i));
    }else if(choice==discard)zipChanges.clear();
    else if(choice==protect && zipChanges.empty()) {
        refreshAfterMutation=launch(w,L"protect "+quote_argument(archivePath)+L" --update-revision "+quote_argument(archiveRevision),true);
        return;
    }else return;
    const auto text=zipChanges.empty()?listingSummary:
        L"저장할 변경 "+std::to_wstring(zipChanges.size())+L"개 · 저장 버튼으로 적용";
    SetWindowTextW(status,text.c_str());
    updateActions();
}

static void command(HWND w,int id) {
    switch(id) {
    case 1: chooseFile(w,false);break;

    case 3: {
        HMENU menu=CreatePopupMenu();AppendMenuW(menu,MF_STRING,1,L"일반 압축 (ZIP / 7z)");AppendMenuW(menu,MF_STRING,2,L"나눠 압축하기");
        RECT r;GetWindowRect(buttons[2],&r);int choice=ui::track_popup_menu(viewUi,menu,0,r.left,r.bottom,w);DestroyMenu(menu);
        if(choice)chooseFile(w,true,choice==2);break;
    }
    case 2:
    case 4: {
        if(!loaded || extraction) break;
        const auto args=L"extract "+quote_argument(archivePath);
        std::vector<std::wstring> selected;
        for(int item=-1;(item=ListView_GetNextItem(list,item,LVNI_SELECTED))>=0;) {
            int index=rowAt(item);
            if(index>=0)selected.push_back(rows[index].path);
        }
        if(selected.empty() && folderSelected)selected.push_back(rows[current].path);
        if(!selected.empty()) {
            if(!launchSelected(w,args,selected))MessageBoxW(w,L"선택 항목 목록을 준비할 수 없습니다.",L"FW3 Compress",MB_ICONERROR);
        }else if(id==2 && ListView_GetSelectedCount(list)==0) {
            launch(w,args,true);
        }
        break;
    }
    case 5: if(current) navigate(rows[current].parent);break;
    case 7: if(showSplitSettings(w)) styleViewer(w,GetDpiForWindow(w));break;
    case 8: if(loaded && !extraction)launch(w,L"test "+quote_argument(archivePath));break;
    case previewChangesId:
        if(loaded && !extraction)launch(w,L"extract "+quote_argument(archivePath)+L" --preview-changes",true);
        break;
    case editZipId:
        if(IsWindowEnabled(buttons[9]))edit_zip_menu(w);
        break;
    case saveZipId:
        if(IsWindowEnabled(buttons[10]) && !zipChanges.empty()) {
            const auto args=L"update "+quote_argument(archivePath)+L" --update-revision "+quote_argument(archiveRevision);
            refreshAfterMutation=launchSelected(w,args,zipChanges,L" --update-handle ");
            if(!refreshAfterMutation)MessageBoxW(w,L"ZIP 변경 목록을 전달할 수 없습니다.",L"FW3 Compress",MB_ICONERROR);
        }
        break;
    case 6: {
        HMENU menu=CreatePopupMenu();
        for(int i=1;i<5;i++) AppendMenuW(menu,MF_STRING|(visible[i]?MF_CHECKED:0),i,columns[i]);
        RECT rect;
        GetWindowRect(buttons[5],&rect);
        int choice=ui::track_popup_menu(viewUi,menu,0,rect.left,rect.bottom,w);
        DestroyMenu(menu);
        if(choice) {
            visible[choice]=!visible[choice];
            DWORD mask=0;
            for(int i=1;i<5;i++) if(visible[i]) mask|=1u<<i;
            ui::write_setting(compress_ui::settingsKey,L"VisibleColumns",mask);
            layout(w);
        }
        break;
    }
    }
}

static LRESULT CALLBACK viewerProc(HWND w,UINT m,WPARAM a,LPARAM b) {
    switch(m) {
    case WM_CREATE: {
        preferredFolderWidth=compress_ui::setting(folderWidthSetting);
        const auto visibleColumns=compress_ui::setting(L"VisibleColumns",0x1e);
        for(int i=1;i<5;i++) visible[i]=(visibleColumns & (1u<<i))!=0;
        int savedWidths[5]{};
        if(ui::read_setting_data(compress_ui::settingsKey,L"ColumnWidths",savedWidths,sizeof(savedWidths))) {
            for(int i=0;i<5;i++) if(savedWidths[i]>=24 && savedWidths[i]<=10000) widths[i]=savedWidths[i];
        }
        DWORD base=WS_CHILD|WS_VISIBLE;
        tree=CreateWindowW(WC_TREEVIEWW,L"",base|WS_TABSTOP|TVS_HASBUTTONS|TVS_SHOWSELALWAYS|TVS_LINESATROOT,
            0,0,0,0,w,nullptr,nullptr,nullptr);
        list=CreateWindowW(WC_LISTVIEWW,L"",base|WS_TABSTOP|LVS_REPORT|LVS_OWNERDATA|LVS_SHAREIMAGELISTS|LVS_SHOWSELALWAYS,
            0,0,0,0,w,nullptr,nullptr,nullptr);
        if(!tree || !list) return -1;
        ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER);
        for(int i=0;i<5;i++) {
            LVCOLUMNW col{};
            col.mask=LVCF_TEXT|LVCF_FMT|LVCF_SUBITEM;
            col.pszText=const_cast<wchar_t*>(columns[i]);
            col.fmt=i==1||i==2?LVCFMT_RIGHT:LVCFMT_LEFT;
            col.iSubItem=i;
            ListView_InsertColumn(list,i,&col);
        }
        status=CreateWindowW(WC_STATICW,archivePath.empty()?L"압축 파일을 열어 주세요.":L"목록 읽는 중...",base|SS_RIGHT|SS_CENTERIMAGE|SS_NOPREFIX|SS_ENDELLIPSIS,
            0,0,0,0,w,nullptr,nullptr,nullptr);
        searchBox=CreateWindowW(WC_EDITW,L"",base|WS_TABSTOP|ES_AUTOHSCROLL,0,0,0,0,w,
            reinterpret_cast<HMENU>(INT_PTR(searchId)),nullptr,nullptr);
        for(int i=0;i<8;i++) buttons[i]=CreateWindowW(L"BUTTON",labels[i],base|WS_TABSTOP,
            0,0,0,0,w,reinterpret_cast<HMENU>(INT_PTR(i+1)),nullptr,nullptr);
        buttons[8]=CreateWindowW(WC_BUTTONW,L"변경 미리보기",base|WS_TABSTOP,0,0,0,0,w,
            reinterpret_cast<HMENU>(INT_PTR(previewChangesId)),nullptr,nullptr);
        buttons[9]=CreateWindowW(WC_BUTTONW,L"ZIP 편집",base|WS_TABSTOP,0,0,0,0,w,
            reinterpret_cast<HMENU>(INT_PTR(editZipId)),nullptr,nullptr);
        buttons[10]=CreateWindowW(WC_BUTTONW,L"ZIP 변경 저장",base|WS_TABSTOP,0,0,0,0,w,
            reinterpret_cast<HMENU>(INT_PTR(saveZipId)),nullptr,nullptr);
        if(!status || !searchBox)return -1;
        SendMessageW(searchBox,EM_SETLIMITTEXT,256,0);
        ui::add_tooltip(searchBox,L"압축 파일 전체 검색 (Ctrl+F)");
        for(int i=0;i<8;i++) {
            const auto layout=i==5 ? ui::ToolLabel::iconMenu : i==0 || i==4 || i==6 || i==7 ? ui::ToolLabel::iconOnly :
                i==2 ? ui::ToolLabel::menu : ui::ToolLabel::besideIcon;
            if(!buttons[i] || !ui::style_tool_button(buttons[i],viewUi,toolIcons[i],layout)) return -1;
        }
        ui::add_tooltip(buttons[0],L"압축 파일 열기");
        ui::add_tooltip(buttons[4],labels[4]);
        ui::add_tooltip(buttons[5],labels[5]);
        ui::add_tooltip(buttons[6],labels[6]);
        ui::add_tooltip(buttons[7],labels[7]);
        if(!buttons[8] || !ui::style_tool_button(buttons[8],viewUi,ui::ToolIcon::preview,ui::ToolLabel::iconOnly))return -1;
        if(!buttons[9] || !ui::style_tool_button(buttons[9],viewUi,ui::ToolIcon::edit,ui::ToolLabel::iconMenu))return -1;
        if(!buttons[10] || !ui::style_tool_button(buttons[10],viewUi,ui::ToolIcon::save,ui::ToolLabel::iconOnly))return -1;
        ui::add_tooltip(buttons[8],L"변경 미리보기");
        ui::add_tooltip(buttons[9],L"ZIP 편집 또는 비밀번호 추가");
        ui::add_tooltip(buttons[10],L"ZIP 변경 저장");
        if(!styleViewer(w,GetDpiForWindow(w))) return -1;
        toolbarLayout.attach(w,viewUi,compress_ui::settingsKey);
        updateActions();
        if(listing)watchListing(w);
        return 0;
    }
    case WM_NOTIFY: {
        auto hdr=reinterpret_cast<NMHDR*>(b);
        if(hdr->hwndFrom==ListView_GetHeader(list) && hdr->code==HDN_ENDTRACKW) {
            const auto& change=*reinterpret_cast<const NMHEADERW*>(b);
            if(change.iItem>=0 && change.iItem<5 && visible[change.iItem] &&
               change.pitem && (change.pitem->mask & HDI_WIDTH)) {
                widths[change.iItem]=std::max(24,viewUi.dip(change.pitem->cxy));
                ui::write_setting_data(compress_ui::settingsKey,L"ColumnWidths",widths,sizeof(widths));
            }
        }
        if(hdr->hwndFrom==tree) {
            auto event=reinterpret_cast<NMTREEVIEWW*>(b);
            if(hdr->code==NM_CLICK || hdr->code==NM_SETFOCUS) {
                bool selectCurrent=hdr->code==NM_SETFOCUS;
                if(hdr->code==NM_CLICK) {
                    TVHITTESTINFO hit{};
                    GetCursorPos(&hit.pt);
                    ScreenToClient(tree,&hit.pt);
                    selectCurrent=TreeView_HitTest(tree,&hit)==TreeView_GetSelection(tree) && (hit.flags&TVHT_ONITEM);
                }
                if(selectCurrent && current) {
                    ListView_SetItemState(list,-1,0,LVIS_SELECTED);
                    folderSelected=true;
                    updateActions();
                }
            }
            if(hdr->code==TVN_BEGINDRAGW){int index=int(event->itemNew.lParam);if(index>0)beginArchiveDrag(w,{index});return 0;}
            if(hdr->code==TVN_ITEMEXPANDINGW && event->action==TVE_EXPAND) populateTree(int(event->itemNew.lParam));
            if(hdr->code==TVN_SELCHANGEDW) showFolder(int(event->itemNew.lParam));
        }
        if(hdr->hwndFrom==list) switch(hdr->code) {
        case LVN_COLUMNCLICK: {
            if(!loaded)return 0;
            const int column=reinterpret_cast<NMLISTVIEW*>(b)->iSubItem;
            if(column<0 || column>=5)return 0;
            const auto header=ListView_GetHeader(list);
            HDITEMW item{};
            item.mask=HDI_FORMAT;
            if(Header_GetItem(header,sortColumn,&item)) {
                item.fmt&=~(HDF_SORTUP|HDF_SORTDOWN);
                Header_SetItem(header,sortColumn,&item);
            }
            sortAscending=column==sortColumn?!sortAscending:true;
            sortColumn=column;
            if(Header_GetItem(header,sortColumn,&item)) {
                item.fmt|=sortAscending?HDF_SORTUP:HDF_SORTDOWN;
                Header_SetItem(header,sortColumn,&item);
            }
            refreshView(w);
            return 0;
        }
        case LVN_BEGINDRAG: {
            int hit=reinterpret_cast<NMLISTVIEW*>(b)->iItem;
            if(hit<0 || rowAt(hit)<0)return 0;
            std::vector<int> selected;
            if(ListView_GetItemState(list,hit,LVIS_SELECTED)) {
                for(int i=-1;(i=ListView_GetNextItem(list,i,LVNI_SELECTED))>=0;)if(rowAt(i)>=0)selected.push_back(rowAt(i));
            }else selected.push_back(rowAt(hit));
            beginArchiveDrag(w,selected);return 0;
        }
        case LVN_GETDISPINFOW: showCell(*reinterpret_cast<NMLVDISPINFOW*>(b));return 0;
        case LVN_ITEMACTIVATE: activate(w,reinterpret_cast<NMITEMACTIVATE*>(b)->iItem);return 0;
        case LVN_KEYDOWN:
            if(reinterpret_cast<NMLVKEYDOWN*>(b)->wVKey==VK_BACK && current) navigate(rows[current].parent);
            if(reinterpret_cast<NMLVKEYDOWN*>(b)->wVKey=='A' && GetKeyState(VK_CONTROL)<0) {
                ListView_SetItemState(list,-1,LVIS_SELECTED,LVIS_SELECTED);
                if(current && searchText.empty())ListView_SetItemState(list,0,0,LVIS_SELECTED);
            }
            break;
        case LVN_ODSTATECHANGED: case LVN_ITEMCHANGED:
            if(ListView_GetSelectedCount(list)>0) folderSelected=false;
            updateActions();
            break;
        }
        break;
    }
    case WM_SETCURSOR: {
        POINT point{};
        const bool overSplitter=reinterpret_cast<HWND>(a)==w && LOWORD(b)==HTCLIENT &&
            GetCursorPos(&point) && ScreenToClient(w,&point) && PtInRect(&splitter,point);
        if(splitterDragging || overSplitter) {
            SetCursor(LoadCursorW(nullptr,IDC_SIZEWE));
            return TRUE;
        }
        break;
    }
    case WM_LBUTTONDOWN: {
        const POINT point{GET_X_LPARAM(b),GET_Y_LPARAM(b)};
        if(!PtInRect(&splitter,point)) break;
        SetCapture(w);
        if(GetCapture()!=w) return 0;
        splitterDragging=true;
        splitterStart=splitter.left;
        splitterOffset=point.x-splitter.left;
        widthBeforeDrag=preferredFolderWidth;
        SetCursor(LoadCursorW(nullptr,IDC_SIZEWE));
        InvalidateRect(w,&splitter,FALSE);
        return 0;
    }
    case WM_MOUSEMOVE:
        if(splitterDragging) moveSplitter(w,GET_X_LPARAM(b));
        pointSplitter(w,{GET_X_LPARAM(b),GET_Y_LPARAM(b)});
        if(splitterHot) SetCursor(LoadCursorW(nullptr,IDC_SIZEWE));
        return 0;
    case WM_MOUSELEAVE:
        pointSplitter(w,{-1,-1});
        return 0;
    case WM_LBUTTONUP:
        if(splitterDragging) {
            moveSplitter(w,GET_X_LPARAM(b));
            finishSplitter(w,true);
            pointSplitter(w,{GET_X_LPARAM(b),GET_Y_LPARAM(b)});
            return 0;
        }
        break;
    case WM_CANCELMODE: case WM_CAPTURECHANGED:
        finishSplitter(w,false);
        break;
    case WM_ERASEBKGND: return 1;
    case WM_CTLCOLORSTATIC: {
        const auto dc=reinterpret_cast<HDC>(a);
        const auto& c=viewUi.colors();
        SetTextColor(dc,c.muted);
        SetBkColor(dc,c.canvas);
        SetDCBrushColor(dc,c.canvas);
        return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        auto dc=BeginPaint(w,&ps);
        RECT r;
        GetClientRect(w,&r);
        const auto& c=viewUi.colors();
        ui::fill(dc,ps.rcPaint,c.canvas);
        const int stroke=viewUi.px(splitterDragging || splitterHot?2:1);
        const int x=splitter.left+(splitter.right-splitter.left-stroke)/2;
        ui::fill(dc,{x,splitter.top,x+stroke,splitter.bottom},splitterDragging?c.focus:splitterHot?c.border:c.line);
        r.bottom=viewUi.px(ui::metrics::toolbarRow*static_cast<int>(toolbarLayout.rows()));
        ui::paint_toolbar(dc,r,viewUi,{});
        toolbarLayout.paint(dc);
        EndPaint(w,&ps);
        return 0;
    }
    case WM_COMMAND:
        if(LOWORD(a)==searchId) {
            if(HIWORD(a)==EN_CHANGE && loaded) {
                wchar_t text[257]{};
                const auto length=GetWindowTextW(searchBox,text,static_cast<int>(std::size(text)));
                searchText.assign(text,length);
                if(!searchText.empty())folderSelected=false;
                refreshView(w,true);
            }
        }else command(w,LOWORD(a));
        return 0;
    case WM_SIZE: if(list && a!=SIZE_MINIMIZED) layout(w);return 0;
    case ui::toolbar_rows_changed: layout(w,false);return 0;
    case WM_DPICHANGED: {
        finishSplitter(w,false);
        styleViewer(w,HIWORD(a));
        ui::apply_dpi_rect(w,*reinterpret_cast<const RECT*>(b));
        layout(w);
        return 0;
    }
    case WM_SETTINGCHANGE: case WM_SYSCOLORCHANGE:
        if(status) styleViewer(w,GetDpiForWindow(w));
        break;
    case WM_GETMINMAXINFO: {
        const auto dpi=GetDpiForWindow(w);
        reinterpret_cast<MINMAXINFO*>(b)->ptMinTrackSize={ui::scale(350,dpi?dpi:ui::baseDpi),ui::scale(300,dpi?dpi:ui::baseDpi)};
        return 0;
    }
    case WM_TIMER: {
        if(a==previewTimer){pollPreviews(w);return 0;}
        if(a==viewTimer) {
            if(viewPending) {
                startViewJob();
                SetTimer(w,viewTimer,20,nullptr);
            }else if(viewJob && viewJob->finished.load(std::memory_order_acquire)) {
                KillTimer(w,viewTimer);
                auto job=std::move(viewJob);
                if(job->failed)SetWindowTextW(status,L"목록을 갱신할 수 없습니다.");
                else {
                    displayed=std::move(job->matches);
                    showDisplayedRows();
                    SetWindowTextW(status,searchText.empty()?listingSummary.c_str():
                        (L"검색 결과: "+std::to_wstring(displayed.size())+L"개").c_str());
                }
            }
            return 0;
        }
        if(a==2) {
            if(extraction && WaitForSingleObject(extraction,0)==WAIT_OBJECT_0) {
                DWORD result=1;
                GetExitCodeProcess(extraction,&result);
                CloseHandle(extraction);
                extraction=nullptr;
                KillTimer(w,2);
                const bool refresh=refreshAfterMutation;
                refreshAfterMutation=false;
                if(result==0) {
                    if(refresh) {
                        zipChanges.clear();
                        ui::save_window_placement(w,compress_ui::settingsKey);
                        if(!launch(w,L"view "+quote_argument(archivePath))){updateActions();return 0;}
                    }
                    PostMessageW(w,WM_CLOSE,0,0);
                }else updateActions();
            }
            return 0;
        }
        if(a==1 && listing && listing->finished.load(std::memory_order_acquire)) {
            KillTimer(w,1);
            auto job=std::move(listing);
            if(job->result==2){DestroyWindow(w);return 0;}
            if(job->result==0) {
                rows=std::move(job->rows);
                fillList(job->folders);
            }
            else {
                SetWindowTextW(status,L"목록을 읽지 못했습니다.");
                MessageBoxW(w,job->error.empty()?L"압축 파일을 읽을 수 없습니다.":job->error.c_str(),L"FW3 Compress",MB_ICONERROR);
            }
        }
        return 0;
    }
    case WM_CLOSE:
        if(closingViewer)return 0;
        if(!zipChanges.empty() && !extraction &&
            MessageBoxW(w,L"저장하지 않은 ZIP 변경을 취소하고 닫을까요?",L"FW3 Compress",MB_OKCANCEL|MB_DEFBUTTON2|MB_ICONQUESTION)!=IDOK)
            return 0;
        closingViewer=true;
        finishSplitter(w,false);
        cancelListing();
        KillTimer(w,viewTimer);
        if(viewJob)viewJob->cancelled=true;
        pollPreviews(w);
        return 0;
    case WM_DESTROY:
        if(status) ui::save_window_placement(w,compress_ui::settingsKey);
        if(extraction) CloseHandle(extraction);

        cancelListing();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w,m,a,b);
}
int run_viewer(HINSTANCE instance,int show,const std::wstring& path) {
    const HRESULT ole=OleInitialize(nullptr);
    struct OleScope { HRESULT result; ~OleScope(){if(SUCCEEDED(result)) OleUninitialize();} } oleScope{ole};
    archivePath=path;
    archiveName=path.substr(path.find_last_of(L"\\/")+1);
    wchar_t module[32768]{};
    GetModuleFileNameW(nullptr,module,32768);
    guiExe=module;
    if(!path.empty() && !startListing(path)) return 1;
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_LISTVIEW_CLASSES|ICC_TREEVIEW_CLASSES|ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    WNDCLASSW wc{};
    wc.hInstance=instance;
    wc.lpfnWndProc=viewerProc;
    wc.lpszClassName=L"FW3ArchiveViewer";
    wc.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(101));
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    RegisterClassW(&wc);
    const auto title=path.empty()?L"FW3 Compress":archiveName+L"  ·  FW3 Compress";
    const auto w=CreateWindowExW(WS_EX_CONTROLPARENT,wc.lpszClassName,title.c_str(),
        WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,
        ui::scale(1024,GetDpiForSystem()),ui::scale(600,GetDpiForSystem()),nullptr,nullptr,instance,nullptr);
    if(!w){cancelListing();return 1;}
    ShowWindow(w,ui::restore_window_placement(w,compress_ui::settingsKey,show));
    MSG msg{};
    while(GetMessageW(&msg,nullptr,0,0)>0) {
        if(splitterDragging && msg.message==WM_KEYDOWN && msg.wParam==VK_ESCAPE) {
            finishSplitter(w,false);
            continue;
        }
        if(loaded && msg.message==WM_KEYDOWN && msg.wParam=='F' && GetKeyState(VK_CONTROL)<0) {
            SetFocus(searchBox);
            SendMessageW(searchBox,EM_SETSEL,0,-1);
            continue;
        }
        if(msg.message==WM_KEYDOWN && msg.wParam==VK_ESCAPE && GetFocus()==searchBox) {
            SetWindowTextW(searchBox,L"");
            SetFocus(list);
            continue;
        }
        if(msg.message==WM_KEYDOWN && msg.wParam==VK_TAB) {
            SetFocus(GetNextDlgTabItem(w,GetFocus(),GetKeyState(VK_SHIFT)<0));
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

