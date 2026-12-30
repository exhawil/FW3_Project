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
#include "Fw3Save.hpp"
#include "Fw3AppLaunch.hpp"
#include "volumes.h"
#include <uxtheme.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <fstream>
#include <memory>
#include <optional>
#include <atomic>
#include <thread>
#include <cstring>
#include <array>
#include <bit>
#include <functional>
#include <span>
#include <type_traits>
#include <utility>
#include "archive_paths.h"
#include "listing_protocol.h"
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
    std::wstring_view path;
    int parent = 0;
    uint16_t nameOffset = 0;
    bool directory = false;
    bool childrenSorted = true;
    uint64_t size = 0, packed = UINT64_MAX;
    int64_t modified = 0;
    std::unique_ptr<std::vector<int>> childIndices;
    HTREEITEM node = nullptr;
    std::wstring_view basename() const noexcept {return path.substr(nameOffset);}
    const std::vector<int>& children() const noexcept {
        static const std::vector<int> empty;
        return childIndices?*childIndices:empty;
    }
};
struct RowStorage {
    std::vector<std::unique_ptr<wchar_t[]>> pathBlocks;
    std::vector<Row> rows{1};
    wchar_t* nextPath=nullptr;
    size_t remaining=0;

    std::wstring_view storePath(std::wstring_view path) {
        const size_t needed=path.size()+1;
        if(needed>remaining) {
            remaining=std::max<size_t>(needed,pathBlocks.empty()?4096:32768);
            pathBlocks.push_back(std::make_unique_for_overwrite<wchar_t[]>(remaining));
            nextPath=pathBlocks.back().get();
        }
        auto* start=nextPath;
        std::copy(path.begin(),path.end(),start);
        start[path.size()]=L'\0';
        nextPath+=needed;
        remaining-=needed;
        return {start,path.size()};
    }
};
static auto rowStorage=std::make_shared<RowStorage>();
static auto& rows=rowStorage->rows;
static std::wstring archivePath, guiExe;
static std::wstring archiveRevision;
struct ListingJob {
    HANDLE file=INVALID_HANDLE_VALUE, process=nullptr;
    HANDLE source=INVALID_HANDLE_VALUE;
    HANDLE childJob=nullptr;
    const HANDLE ready=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    std::atomic<bool> cancelled=false, finished=false;
    DWORD result=1;
    size_t folders=0;
    RowStorage storage;
    std::wstring error;
    ~ListingJob() {
        if(process)CloseHandle(process);
        if(childJob)CloseHandle(childJob);
        if(ready)CloseHandle(ready);
        if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);
        if(source!=INVALID_HANDLE_VALUE)CloseHandle(source);
    }
};
static std::shared_ptr<ListingJob> listing;
static HWND list, tree, status, searchBox, buttons[12];
static ui::Context viewUi;
static ui::ToolbarLayout toolbarLayout;
static ui::DetailImages detailIcons;
static UINT imageDpi=0;
static constexpr wchar_t folderWidthSetting[]=L"FolderPaneWidthDip";
static constexpr int splitterWidth=ui::metrics::paneDivider, minimumFolderWidth=88, minimumListWidth=220;
static DWORD preferredFolderWidth=0, widthBeforeDrag=0;
static RECT splitter{};
static HWND divider{};
static int splitterStart=0;

static int current = 0;
static HANDLE extraction = nullptr;
static bool loaded = false;
static bool closingViewer=false;
static bool folderSelected = false;
static std::vector<std::wstring> zipChanges;
static bool refreshAfterMutation=false;
static constexpr int searchId=9;
static constexpr int previewChangesId=10;
static constexpr int editZipId=11,saveZipId=12;
static constexpr int extractToId=13;
static constexpr UINT_PTR viewTimer=4;
static constexpr UINT_PTR selectionTimer=5;
static constexpr UINT viewDebounce=56;
static std::wstring listingSummary,searchText;
static const wchar_t* columns[]={L"이름",L"압축 크기",L"원본 크기",L"파일 종류",L"수정한 날짜"};
static bool visible[]={true,true,true,true,true};
static int sortColumn=0;
static bool sortAscending=true,customRows=false,viewPending=false,announceSort=false;
static ULONGLONG viewReadyAt=0;
struct SortSelection {
    static constexpr int missing=-2;
    std::vector<uint64_t> selectedRows;
    size_t selectedCount=0;
    int focus=missing, anchor=missing;
    int capturedThrough=-1;
    bool selectedParent=false, allRows=false;
    bool verifyingRuns=false;
    size_t verifiedCount=0;
    bool contains(int id) const {
        return (selectedRows[static_cast<size_t>(id)/64]>>(id%64))&1;
    }
};
static std::optional<SortSelection> selectionBeforeSort;
static bool capturingSelection=false,captureDirty=false;
struct SelectionRestore {
    size_t next=0;
    size_t first=0,end=0,remaining=0;
    int parentOffset=0,focus=-1,anchor=-1;
};
static std::optional<SelectionRestore> selectionRestore;
static bool restoringSelection=false;
class ListSelectionHints {
    std::vector<uint64_t> selected;
    int count=0;
public:
    void reset(int itemCount) {
        // Selection is still available from the control if the hint cannot be stored.
        try {
            selected.assign((static_cast<size_t>(itemCount)+63)/64,0);
            count=itemCount;
        }catch(const std::bad_alloc&) {
            selected.clear();
            count=0;
        }
    }
    void set(int first,int last,bool select) {
        first=std::max(0,first);
        last=std::min(count-1,last);
        if(first>last)return;
        const size_t low=static_cast<size_t>(first)/64,high=static_cast<size_t>(last)/64;
        const auto left=UINT64_MAX<<(first%64);
        const auto right=UINT64_MAX>>(63-last%64);
        const auto apply=[&](size_t word,uint64_t mask){
            if(select)selected[word]|=mask;
            else selected[word]&=~mask;
        };
        if(low==high)apply(low,left&right);
        else {
            apply(low,left);
            std::fill(selected.begin()+low+1,selected.begin()+high,select?UINT64_MAX:0);
            apply(high,right);
        }
    }
    void setAll(bool select){set(0,count-1,select);}
    int find(int first,bool select) const {
        if(first>=count)return count;
        auto word=static_cast<size_t>(first)/64;
        auto bits=(select?selected[word]:~selected[word])&(UINT64_MAX<<(first%64));
        while(!bits) {
            if(++word==selected.size())return count;
            bits=select?selected[word]:~selected[word];
        }
        return static_cast<int>(std::min(static_cast<size_t>(count),word*64+std::countr_zero(bits)));
    }
    int size() const{return count;}
};
static ListSelectionHints selectionHints;
struct ViewJob {
    const HANDLE ready=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    std::atomic<bool> cancelled=false,finished=false;
    std::wstring query;
    int column{};
    int folder{};
    bool ascending{};
    bool failed=false;
    std::vector<int> matches;

    ~ViewJob(){if(ready)CloseHandle(ready);}
    void complete() noexcept {
        finished.store(true,std::memory_order_release);
        SetEvent(ready);
    }
};
struct ViewCancelled {};
static std::shared_ptr<ViewJob> viewJob,displayedView,searchBase;
static std::map<std::wstring,int> iconCache;
#include "command_line.h"
static std::wstring fold(std::wstring s){for(auto& c:s)c=(wchar_t)towlower(c);return s;}
static std::wstring_view extensionView(const Row& row) {
    if(row.directory)return {};
    const auto name=row.basename();
    const auto dot=name.find_last_of(L'.');
    return dot==std::wstring_view::npos?std::wstring_view{}:name.substr(dot+1);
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
    HANDLE file;
    std::array<unsigned char,listing_protocol::bufferSize> buffer;
    size_t next=0, end=0;

    ~ListingBytes() {CloseHandle(file);}

    bool read(void* out,size_t size) {
        auto* destination=static_cast<unsigned char*>(out);
        while(size) {
            if(next==end) {
                DWORD bytes=0;
                if(!ReadFile(file,buffer.data(),static_cast<DWORD>(buffer.size()),&bytes,nullptr) || !bytes)return false;
                next=0;
                end=bytes;
            }
            const auto count=std::min(size,end-next);
            std::memcpy(destination,buffer.data()+next,count);
            destination+=count;
            next+=count;
            size-=count;
        }
        return true;
    }

    bool finished() const {
        if(next!=end)return false;
        unsigned char extra;
        DWORD bytes=0;
        return !ReadFile(file,&extra,1,&bytes,nullptr) && GetLastError()==ERROR_BROKEN_PIPE;
    }

    bool read_length(DWORD& length,std::wstring& error) {
        if(!read(&length,sizeof(length)))return false;
        if(length!=listing_protocol::error)return true;
        if(read(&length,sizeof(length)) && length && length<=listing_protocol::maxError) {
            std::wstring message(length,L'\0');
            if(read(message.data(),length*sizeof(wchar_t)))error=std::move(message);
        }
        return false;
    }
};

using FolderKey=std::pair<int,std::wstring_view>;
struct FolderOrder {
    using is_transparent=void;
    const std::vector<Row>& rows;

    FolderKey key(int index) const noexcept {
        const auto& row=rows[index];
        return {row.parent,row.basename()};
    }
    bool operator()(FolderKey a,FolderKey b) const noexcept {
        return a.first!=b.first?a.first<b.first:volumes::compare_paths(a.second,b.second)<0;
    }
    bool operator()(int a,int b) const noexcept {return (*this)(key(a),key(b));}
    bool operator()(int a,FolderKey b) const noexcept {return (*this)(key(a),b);}
    bool operator()(FolderKey a,int b) const noexcept {return (*this)(a,key(b));}
};

static bool childBefore(const std::vector<Row>& rows,int left,int right) noexcept {
    const auto& a=rows[left];
    const auto& b=rows[right];
    if(a.directory!=b.directory)return a.directory;
    return volumes::compare_paths(a.basename(),b.basename())<0;
}

static bool loadRows(ListingJob& job,ListingBytes& data) {
    DWORD count;
    if(!data.read_length(count,job.error) || count>listing_protocol::maxEntries)return false;
    auto& rows=job.storage.rows;
    // Implicit directories are missing from the record count. Leave room for common ZIP layouts.
    rows.reserve(static_cast<size_t>(count)+count/64+16);
    const FolderOrder byFolder{rows};
    // Folder names live in the rows. Indices stay valid if the row vector grows.
    std::set<int,FolderOrder> folders(byFolder);
    std::vector<int> recentParents;
    int lastFolder=0;
    std::wstring path;
    for (DWORD i=0;i<count;++i) {
        DWORD length, directory;
        uint64_t size, packed;
        int64_t modified;
        if(job.cancelled || !data.read_length(length,job.error) || !length || length>listing_protocol::maxPath)return false;
        path.resize(length);
        if(!data.read(path.data(),length*2) || !data.read(&size,8) || !data.read(&directory,4)
            || !data.read(&packed,8) || !data.read(&modified,8))return false;
        std::replace(path.begin(),path.end(),L'\\',L'/');
        while (!path.empty() && path.back()==L'/') path.pop_back();
        int parent=0;
        size_t pos=0;
        std::wstring_view parentPath;
        int* cacheSlot=nullptr;
        if(lastFolder) {
            const auto& prefix=rows[lastFolder].path;
            if(path.size()>prefix.size() && path[prefix.size()]==L'/' && path.starts_with(prefix)) {
                parent=lastFolder;
                pos=prefix.size()+1;
            }else {
                const auto slash=path.rfind(L'/');
                if(slash!=std::wstring::npos) {
                    parentPath=std::wstring_view(path).substr(0,slash);
                    if(recentParents.empty())recentParents.resize(std::bit_ceil(std::min<DWORD>(count,32768)));
                    auto& cached=recentParents[std::hash<std::wstring_view>{}(parentPath)&(recentParents.size()-1)];
                    cacheSlot=&cached;
                    if(cached && rows[cached].path==parentPath) {
                        parent=cached;
                        pos=slash+1;
                    }
                }
                if(!parent && slash!=std::wstring::npos) {
                    const auto shared=static_cast<size_t>(std::mismatch(prefix.begin(),prefix.end(),path.begin(),path.end()).first-prefix.begin());
                    for(int ancestor=rows[lastFolder].parent;ancestor;ancestor=rows[ancestor].parent) {
                        const auto& candidate=rows[ancestor].path;
                        if(candidate.size()<=shared && candidate.size()<path.size() &&
                           path[candidate.size()]==L'/' && path.starts_with(candidate)) {
                            parent=ancestor;
                            pos=candidate.size()+1;
                            break;
                        }
                    }
                }
            }
        }
        while(pos<path.size()) {
            if(rows.size()>=INT_MAX)return false;
            size_t end=path.find(L'/',pos);
            bool last=end==std::wstring::npos;
            bool folder=!last || directory;
            if(last && cacheSlot && parent && rows[parent].path==parentPath)*cacheSlot=parent;
            const int next=static_cast<int>(rows.size());
            int index=next;
            auto hint=folders.end();
            if (folder) {
                const FolderKey key{parent,std::wstring_view(path).substr(pos,end-pos)};
                hint=folders.lower_bound(key);
                if(hint!=folders.end() && !byFolder(key,*hint))index=*hint;
            }
            if (index==next) {
                if(folder)++job.folders;
                auto& children=rows[parent].childIndices;
                if(!children)children=std::make_unique<std::vector<int>>();
                children->push_back(index);
                Row row;
                row.path=job.storage.storePath(std::wstring_view(path).substr(0,end));
                row.nameOffset=static_cast<uint16_t>(pos);
                row.directory=folder;
                row.parent=parent;
                rows.push_back(std::move(row));
                if(folder)folders.emplace_hint(hint,index);
            }
            if (last) {
                lastFolder=folder?index:parent;
                rows[index].size=size;
                rows[index].packed=packed;
                rows[index].modified=modified;
                break;
            }
            parent=index;
            pos=end+1;
        }
    }
    unsigned comparisons=0;
    const auto before=[&](int a,int b) {
        if((++comparisons&255)==0 && job.cancelled.load(std::memory_order_relaxed))throw ViewCancelled{};
        return childBefore(rows,a,b);
    };
    const auto& top=rows[0].children();
    const int firstFolder=top.size()==1 && rows[top.front()].directory?top.front():0;
    constexpr size_t deferSortAt=4096;
    for(size_t index=0;index<rows.size();++index) {
        if(job.cancelled)return false;
        auto& row=rows[index];
        if(!row.childIndices)continue;
        auto& children=*row.childIndices;
        auto end=children.end();
        if(index && index!=static_cast<size_t>(firstFolder) && children.size()>=deferSortAt) {
            // The tree needs its directory prefix now. Sort the remaining files when opened.
            end=std::stable_partition(children.begin(),end,[&rows](int child){return rows[child].directory;});
            row.childrenSorted=std::is_sorted(end,children.end(),before);
        }
        if(!std::is_sorted(children.begin(),end,before))
            std::stable_sort(children.begin(),end,before);
    }
    return true;
}

static void readListing(ListingJob& job) {
    bool loadedRows=false;
    {
        ListingBytes data{std::exchange(job.file,INVALID_HANDLE_VALUE)};
        try{loadedRows=loadRows(job,data) && data.finished();}
        catch(const ViewCancelled&){}
    } // Close the pipe before joining even if the child sent incomplete or invalid data.
    DWORD code=1;
    if(WaitForSingleObject(job.process,INFINITE)!=WAIT_OBJECT_0 ||
       !GetExitCodeProcess(job.process,&code) || job.cancelled)return;
    if(code==2 || (code==0 && loadedRows))job.result=code;
}

static const std::vector<int>& visibleRows() noexcept {
    static const std::vector<int> empty;
    if(!customRows)return rows[current].children();
    return displayedView?displayedView->matches:empty;
}

static int rowAt(int item) {
    const auto& visible=visibleRows();
    int offset=item-(current!=0 && searchText.empty());
    if(offset<0 || static_cast<size_t>(offset)>=visible.size())return -1;
    return visible[offset];
}

static void updateActions() {
    int first=ListView_GetNextItem(list,-1,LVNI_SELECTED);
    bool selected=first>=0 && (rowAt(first)>=0 || ListView_GetNextItem(list,first,LVNI_SELECTED)>=0);
    const bool selectionReady=loaded && !extraction && !selectionBeforeSort;
    const bool canExtract=selectionReady && (selected || first<0);
    EnableWindow(buttons[1],canExtract);
    EnableWindow(buttons[11],canExtract);
    EnableWindow(buttons[3],selectionReady && (selected || folderSelected));
    EnableWindow(buttons[4],current!=0);
    EnableWindow(buttons[7],loaded && !extraction);
    EnableWindow(buttons[8],loaded && !extraction && volumes::lower(std::filesystem::path(archivePath).extension().wstring())!=L".ast");
    const bool zip=loaded && !extraction && !archiveRevision.empty();
    EnableWindow(buttons[9],zip && !selectionBeforeSort);
    EnableWindow(buttons[10],zip && !zipChanges.empty());
    EnableWindow(searchBox,loaded);
}

static void copySelectionRun(SortSelection& saved,const std::vector<int>& order,size_t first,size_t end) {
    for(size_t i=first;i<end;++i) {
        const int id=order[i];
        saved.selectedRows[static_cast<size_t>(id)/64]|=uint64_t{1}<<(id%64);
    }
}

static SortSelection captureSortSelection() {
    SortSelection saved;
    const int parentOffset=current!=0 && searchText.empty();
    const auto identity=[&](int item){
        return item<0 || item>=ListView_GetItemCount(list)?SortSelection::missing:rowAt(item);
    };
    saved.focus=identity(ListView_GetNextItem(list,-1,LVNI_FOCUSED));
    saved.anchor=identity(ListView_GetSelectionMark(list));
    saved.selectedParent=parentOffset && ListView_GetItemCount(list)>0 &&
        (ListView_GetItemState(list,0,LVIS_SELECTED)&LVIS_SELECTED);
    saved.selectedCount=ListView_GetSelectedCount(list)-saved.selectedParent;
    saved.allRows=saved.selectedCount && saved.selectedCount==visibleRows().size();
    if(saved.selectedCount && !saved.allRows) {
        saved.selectedRows.resize((rows.size()+63)/64);
        const int first=ListView_GetNextItem(list,parentOffset-1,LVNI_SELECTED);
        const auto end=static_cast<size_t>(first)+saved.selectedCount;
        const auto& order=visibleRows();
        // The count and the absence of a later selection prove that this range has no holes.
        if(first>=parentOffset && end<=order.size()+parentOffset &&
           ListView_GetNextItem(list,static_cast<int>(end-1),LVNI_SELECTED)<0) {
            copySelectionRun(saved,order,first-parentOffset,end-parentOffset);
            saved.capturedThrough=static_cast<int>(end-1);
        }else if(saved.selectedCount>2048 && selectionHints.size()==static_cast<int>(order.size())+parentOffset) {
            saved.verifyingRuns=true;
            saved.capturedThrough=parentOffset-1;
        }
    }
    return saved;
}

class SelectionSlice {
    LARGE_INTEGER start{},frequency{};
    unsigned operations=0;
public:
    explicit SelectionSlice(bool timed) {
        if(!timed)return;
        QueryPerformanceFrequency(&frequency);
        QueryPerformanceCounter(&start);
    }
    bool expired() {
        if(!frequency.QuadPart || (++operations&31))return false;
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        return now.QuadPart-start.QuadPart>=frequency.QuadPart/125;
    }
};

static bool readSortSelection(SortSelection& saved,bool timed) {
    if(saved.selectedRows.empty())return true;
    SelectionSlice slice(timed);
    if(saved.verifyingRuns) {
        const auto& order=visibleRows();
        const int parentOffset=current!=0 && searchText.empty();
        const int count=selectionHints.size();
        for(;;) {
            // An exact total and an empty gap after each run prove that the
            // control's selection occupies every row in the proposed runs.
            const int first=selectionHints.find(saved.capturedThrough+1,true);
            const int native=ListView_GetNextItem(list,saved.capturedThrough,LVNI_SELECTED);
            if(first==count) {
                if(native<0 && saved.verifiedCount==saved.selectedCount)return true;
                break;
            }
            if(first!=native)break;
            const int end=selectionHints.find(first,false);
            const auto length=static_cast<size_t>(end-first);
            if(length>saved.selectedCount-saved.verifiedCount)break;
            copySelectionRun(saved,order,first-parentOffset,end-parentOffset);
            saved.capturedThrough=end-1;
            saved.verifiedCount+=length;
            if(slice.expired())return false;
        }
        // A missed notification can only cost another read from the control.
        std::fill(saved.selectedRows.begin(),saved.selectedRows.end(),0);
        saved.verifyingRuns=false;
        saved.capturedThrough=parentOffset-1;
    }
    while((saved.capturedThrough=ListView_GetNextItem(list,saved.capturedThrough,LVNI_SELECTED))>=0) {
        const auto id=rowAt(saved.capturedThrough);
        if(id>=0)saved.selectedRows[static_cast<size_t>(id)/64]|=uint64_t{1}<<(id%64);
        if(slice.expired())return false;
    }
    return true;
}

static void announceViewStatus();

static bool selectNativeRange(int first,int last) {
    BYTE original[256]{},shifted[256]{};
    if(!GetKeyboardState(original))return false;
    std::copy_n(original,std::size(original),shifted);
    // The owner-data list handles Shift+Down as a single range change. Change only
    // this UI thread's input state while calling the control, without moving HWND focus.
    shifted[VK_SHIFT]=shifted[VK_LSHIFT]=0x80;
    for(auto key:{VK_RSHIFT,VK_CONTROL,VK_LCONTROL,VK_RCONTROL,VK_MENU,VK_LMENU,VK_RMENU})
        shifted[key]=0;
    if(!SetKeyboardState(shifted))return false;
    ListView_SetItemState(list,last-1,LVIS_FOCUSED,LVIS_FOCUSED);
    ListView_SetSelectionMark(list,first);
    SendMessageW(list,WM_KEYDOWN,VK_DOWN,1);
    SetKeyboardState(original);
    const bool applied=ListView_GetSelectedCount(list)==static_cast<UINT>(last-first+1) &&
        ListView_GetNextItem(list,-1,LVNI_SELECTED)==first &&
        ListView_GetNextItem(list,last,LVNI_SELECTED)<0;
    const auto focused=ListView_GetNextItem(list,-1,LVNI_FOCUSED);
    if(focused>=0)ListView_SetItemState(list,focused,0,LVIS_FOCUSED);
    if(!applied)ListView_SetItemState(list,-1,0,LVIS_SELECTED);
    return applied;
}

static SelectionRestore beginSortSelection(const SortSelection& saved) {
    const auto& visible=visibleRows();
    const int parentOffset=current!=0 && searchText.empty();
    const bool selectAll=saved.allRows || saved.selectedCount>visible.size()/2;
    SelectionRestore restore;
    restore.parentOffset=parentOffset;
    if(parentOffset && saved.focus==-1)restore.focus=0;
    if(parentOffset && saved.anchor==-1)restore.anchor=0;
    if(selectAll)restore.end=visible.size();
    restore.remaining=selectAll?visible.size()-saved.selectedCount:saved.selectedCount;
    // For a large selection, find the span that saves the most individual updates.
    // Each selected row saves one update and each hole adds one update.
    if(saved.selectedCount>2048 && !saved.selectedRows.empty()) {
        size_t start=0,first=0,end=0;
        int score=0,best=0;
        for(size_t i=0;i<visible.size();++i) {
            score+=saved.contains(visible[i])?1:-1;
            if(score>best) {
                best=score;
                first=start;
                end=i+1;
            }else if(score<0) {
                score=0;
                start=i+1;
            }
        }
        if(saved.selectedCount-static_cast<size_t>(best)+2048<restore.remaining &&
           selectNativeRange(static_cast<int>(first)+parentOffset,static_cast<int>(end)+parentOffset-1)) {
            restore.first=first;
            restore.end=end;
            restore.remaining=saved.selectedCount-best;
            if(saved.selectedParent)ListView_SetItemState(list,0,LVIS_SELECTED,LVIS_SELECTED);
            return restore;
        }
    }
    if(selectAll)ListView_SetItemState(list,-1,LVIS_SELECTED,LVIS_SELECTED);
    if(parentOffset && saved.selectedParent!=selectAll)
        ListView_SetItemState(list,0,saved.selectedParent?LVIS_SELECTED:0,LVIS_SELECTED);
    return restore;
}

static bool restoreSortSelection(const SortSelection& saved,SelectionRestore& restore,bool timed) {
    SelectionSlice slice(timed);
    const auto& visible=visibleRows();
    while(restore.next<visible.size()) {
        if(!restore.remaining && (saved.focus<0 || restore.focus>=0) &&
           (saved.anchor<0 || restore.anchor>=0))break;
        const auto i=restore.next++;
        const int id=visible[i],item=static_cast<int>(i)+restore.parentOffset;
        if(restore.remaining) {
            const bool selected=saved.contains(id);
            if(selected!=(i>=restore.first && i<restore.end)) {
                ListView_SetItemState(list,item,selected?LVIS_SELECTED:0,LVIS_SELECTED);
                --restore.remaining;
            }
        }
        if(id==saved.focus)restore.focus=item;
        if(id==saved.anchor)restore.anchor=item;
        if(slice.expired())return false;
    }
    if(restore.focus>=0)ListView_SetItemState(list,restore.focus,LVIS_FOCUSED,LVIS_FOCUSED);
    ListView_SetSelectionMark(list,restore.anchor);
    return true;
}

static void stopSelectionRestore(HWND w) {
    if(!selectionRestore && !capturingSelection)return;
    KillTimer(w,selectionTimer);
    selectionRestore.reset();
    capturingSelection=false;
    captureDirty=false;
}

static void continueSelectionRestore(HWND w) {
    if(!selectionRestore || !selectionBeforeSort)return;
    restoringSelection=true;
    const bool done=restoreSortSelection(*selectionBeforeSort,*selectionRestore,true);
    restoringSelection=false;
    if(!done)return;
    const int focus=selectionRestore->focus;
    stopSelectionRestore(w);
    selectionBeforeSort.reset();
    if(ListView_GetSelectedCount(list)>0)folderSelected=false;
    if(ListView_GetItemCount(list))ListView_EnsureVisible(list,std::max(0,focus),FALSE);
    updateActions();
    announceViewStatus();
}

static void discardSelectionRestore(HWND w) {
    if(!selectionRestore)return;
    stopSelectionRestore(w);
    selectionBeforeSort.reset();
    restoringSelection=true;
    ListView_SetItemState(list,-1,0,LVIS_SELECTED|LVIS_FOCUSED);
    ListView_SetSelectionMark(list,-1);
    restoringSelection=false;
    updateActions();
    announceViewStatus();
}

static void showDisplayedRows(bool sortFinished=false) {
    restoringSelection=true;
    ListView_SetItemState(list,-1,0,LVIS_SELECTED|LVIS_FOCUSED);
    ListView_SetSelectionMark(list,-1);
    const auto count=static_cast<int>(visibleRows().size())+(current!=0 && searchText.empty());
    ListView_SetItemCountEx(list,count,0);
    selectionHints.reset(count);
    int focus=-1;
    if(sortFinished && selectionBeforeSort) {
        auto restore=beginSortSelection(*selectionBeforeSort);
        if(restore.remaining>2048 && SetTimer(GetParent(list),selectionTimer,USER_TIMER_MINIMUM,nullptr)) {
            selectionRestore=restore;
            SetWindowTextW(status,L"선택 항목을 복원하는 중…");
        }else {
            restoreSortSelection(*selectionBeforeSort,restore,false);
            focus=restore.focus;
            selectionBeforeSort.reset();
        }
    }
    restoringSelection=false;
    if(!selectionRestore) {
        if(ListView_GetSelectedCount(list)>0)folderSelected=false;
        if(count)ListView_EnsureVisible(list,std::max(0,focus),FALSE);
    }
    InvalidateRect(list,nullptr,TRUE);
    updateActions();
}

static void reportViewFailure() {
    SetWindowTextW(status,L"목록을 갱신할 수 없습니다.");
    NotifyWinEvent(EVENT_OBJECT_NAMECHANGE,status,OBJID_CLIENT,CHILDID_SELF);
}

static bool canNarrow(const ViewJob& base) {
    // Filtering the previous result preserves its order for the same sort settings.
    return !base.query.empty() && searchText.starts_with(base.query) &&
        base.column==sortColumn && base.ascending==sortAscending &&
        std::all_of(searchText.begin(),searchText.end(),[](wchar_t c){return c<128;});
}

static bool sameSearch(const ViewJob& base) {
    return !searchText.empty() && searchText==base.query;
}

class PathSearch {
    std::wstring_view query;
    std::wstring ascii;
    std::array<size_t,128> skip;

    static wchar_t lowerAscii(wchar_t ch) noexcept {
        return ch>=L'A' && ch<=L'Z'?ch+(L'a'-L'A'):ch;
    }

    static bool isAscii(std::wstring_view path) noexcept {
        static_assert(sizeof(wchar_t)==2);
        constexpr size_t unitsPerWord=sizeof(uint64_t)/sizeof(wchar_t);
        uint64_t bits=0;
        while(path.size()>=unitsPerWord) {
            uint64_t word;
            std::memcpy(&word,path.data(),sizeof(word));
            bits|=word;
            path.remove_prefix(unitsPerWord);
        }
        if(bits&0xff80ff80ff80ff80ull)return false;
        return std::all_of(path.begin(),path.end(),[](wchar_t ch){return ch<128;});
    }

public:
    explicit PathSearch(std::wstring_view text):query(text) {
        if(text.empty() || !std::all_of(text.begin(),text.end(),[](wchar_t ch){return ch<128;}))return;
        ascii.resize(text.size());
        std::transform(text.begin(),text.end(),ascii.begin(),lowerAscii);
        skip.fill(ascii.size());
        const auto last=ascii.size()-1;
        for(size_t i=0;i<last;++i)skip[ascii[i]]=last-i;
    }

    bool matches(const Row& row) const noexcept {
        const auto path=row.path;
        // Windows ordinal casing can match a non-ASCII code unit to an ASCII letter.
        if(ascii.empty() || !isAscii(path))
            return FindStringOrdinal(FIND_FROMSTART,path.data(),static_cast<int>(path.size()),
                query.data(),static_cast<int>(query.size()),TRUE)>=0;
        if(path.size()<ascii.size())return false;
        const auto last=ascii.size()-1;
        const auto limit=path.size()-ascii.size();
        for(size_t start=0;start<=limit;) {
            const auto tail=lowerAscii(path[start+last]);
            if(tail==ascii[last]) {
                size_t i=last;
                while(i && lowerAscii(path[start+i-1])==ascii[i-1])--i;
                if(!i)return true;
            }
            start+=skip[tail];
        }
        return false;
    }
};

static void restoreArchiveOrder(ViewJob& job,size_t rowCount) {
    auto& selection=job.matches;
    if(std::is_sorted(selection.begin(),selection.end()))return;
    if(selection.size()<rowCount/64) {
        std::sort(selection.begin(),selection.end());
        return;
    }
    // Row numbers are unique and dense enough to recover archive order
    // without comparison-sorting a large result set.
    std::vector<uint64_t> membership((rowCount+63)/64);
    size_t checked=0;
    for(const auto i:selection) {
        if((++checked&4095)==0 && job.cancelled.load(std::memory_order_relaxed))throw ViewCancelled{};
        membership[static_cast<size_t>(i)/64]|=uint64_t{1}<<(i%64);
    }
    auto result=selection.begin();
    for(size_t block=0;block<membership.size();++block) {
        if((block&255)==0 && job.cancelled.load(std::memory_order_relaxed))throw ViewCancelled{};
        for(auto bits=membership[block];bits;bits&=bits-1)
            *result++=static_cast<int>(block*64+std::countr_zero(bits));
    }
}

static void reverseFolderNames(const std::vector<Row>& rows,ViewJob& job) {
    auto& selection=job.matches;
    const auto files=std::partition_point(selection.begin(),selection.end(),
        [&rows](int i){return rows[i].directory;});
    unsigned checked=0;
    const auto reverseNames=[&](auto first,auto last) {
        // Reverse the order of names while keeping case-equivalent entries stable.
        for(auto group=first;group!=last;) {
            const auto name=rows[*group].basename();
            auto next=group+1;
            for(;next!=last;++next) {
                if((++checked&255)==0 && job.cancelled.load(std::memory_order_relaxed))throw ViewCancelled{};
                if(volumes::compare_paths(name,rows[*next].basename())!=0)break;
            }
            std::reverse(group,next);
            group=next;
        }
        std::reverse(first,last);
    };
    reverseNames(selection.begin(),files);
    reverseNames(files,selection.end());
}

template<class Number>
static void sortViewNumbers(const std::vector<Row>& rows,ViewJob& job,Number Row::* field) {
    const auto key=[&](int index) {
        auto value=static_cast<uint64_t>(rows[index].*field);
        if constexpr(std::is_signed_v<Number>)value^=uint64_t{1}<<63;
        return job.ascending?value:~value;
    };
    const auto check=[&](size_t i) {
        if((i&1023)==0 && job.cancelled.load(std::memory_order_relaxed))throw ViewCancelled{};
    };
    std::unique_ptr<int[]> buffer;
    const auto order=[&](std::span<int> entries) {
        if(entries.size()<2)return;
        const auto first=key(entries.front());
        uint64_t differences=0;
        for(size_t i=1;i<entries.size();++i) {
            check(i);
            differences|=key(entries[i])^first;
        }
        if(!differences)return;
        if(!buffer)buffer=std::make_unique_for_overwrite<int[]>(job.matches.size());
        auto source=entries;
        std::span<int> target(buffer.get(),entries.size());
        // The input already has the required name order for equal values.
        for(unsigned shift=0;differences;shift+=8,differences>>=8) {
            if(!(differences&255))continue;
            const auto digit=[&](int index){return static_cast<unsigned>((key(index)>>shift)&255);};
            std::array<size_t,256> positions{};
            for(size_t i=0;i<source.size();++i) {
                check(i);
                ++positions[digit(source[i])];
            }
            size_t offset=0;
            for(auto& position:positions) {
                const auto count=position;
                position=offset;
                offset+=count;
            }
            for(size_t i=0;i<source.size();++i) {
                check(i);
                target[positions[digit(source[i])]++]=source[i];
            }
            std::swap(source,target);
        }
        if(source.data()!=entries.data())std::copy(source.begin(),source.end(),entries.begin());
    };
    const auto folders=std::partition_point(job.matches.begin(),job.matches.end(),
        [&rows](int index){return rows[index].directory;});
    const auto count=static_cast<size_t>(folders-job.matches.begin());
    const std::span<int> all(job.matches);
    order(all.first(count));
    order(all.subspan(count));
}

static void startViewJob() {
    viewPending=false;
    try {
        auto job=std::make_shared<ViewJob>();
        if(!job->ready){reportViewFailure();return;}
        job->query=searchText;
        job->column=sortColumn;
        job->ascending=sortAscending;
        job->folder=current;
        const auto base=searchBase && (sameSearch(*searchBase) || canNarrow(*searchBase))?searchBase:nullptr;
        viewJob=job;
        std::thread([job,source=rowStorage,base] {
            try {
                const auto& rows=source->rows;
                const auto& query=job->query;
                auto& selection=job->matches;
                const bool reuseMatches=base && query==base->query;
                const bool orderedSearch=base && base->column==job->column && base->ascending==job->ascending;
                const auto& folder=rows[job->folder];
                const bool orderedNames=query.empty() && folder.childrenSorted;
                const bool namesBreakTies=orderedNames ||
                    (reuseMatches && base->column==0 && base->ascending==job->ascending);
                if(query.empty())selection=folder.children();
                else if(reuseMatches)selection=base->matches;
                else {
                    const PathSearch matcher(query);
                    const auto match=[&](int i) {
                        if(matcher.matches(rows[i]))selection.push_back(i);
                    };
                    if(base) {
                        for(const auto i:base->matches) {
                            if(job->cancelled.load(std::memory_order_relaxed))break;
                            match(i);
                        }
                    }else {
                        for(size_t i=1;i<rows.size() && !job->cancelled.load(std::memory_order_relaxed);++i)
                            match(static_cast<int>(i));
                    }
                }
                if(orderedNames && !job->ascending && !job->cancelled)
                    reverseFolderNames(rows,*job);
                if(!orderedSearch && (!orderedNames || job->column!=0) && !job->cancelled && selection.size()>1) {
                    if(reuseMatches && !namesBreakTies)restoreArchiveOrder(*job,rows.size());
                    const auto textOrder=volumes::compare_paths;
                    auto numberOrder=[](auto a,auto b){return int(a>b)-int(a<b);};
                    unsigned comparisons=0;
                    const auto before=[&](int left,int right) {
                        if((++comparisons&255)==0 && job->cancelled.load(std::memory_order_relaxed))throw ViewCancelled{};
                        const auto& a=rows[left];
                        const auto& b=rows[right];
                        if(a.directory!=b.directory)return a.directory;
                        int order=0;
                        switch(job->column) {
                        case 1:order=numberOrder(a.packed,b.packed);break;
                        case 2:order=numberOrder(a.size,b.size);break;
                        case 3:order=textOrder(extensionView(a),extensionView(b));break;
                        case 4:order=numberOrder(a.modified,b.modified);break;
                        }
                        if(!order && !namesBreakTies)
                            order=query.empty()?textOrder(a.basename(),b.basename()):textOrder(a.path,b.path);
                        return job->ascending?order<0:order>0;
                    };
                    if(!std::is_sorted(selection.begin(),selection.end(),before)) {
                        const bool useNumericSort=namesBreakTies && selection.size()>=16384;
                        switch(useNumericSort?job->column:0) {
                        case 1: sortViewNumbers(rows,*job,&Row::packed); break;
                        case 2: sortViewNumbers(rows,*job,&Row::size); break;
                        case 4: sortViewNumbers(rows,*job,&Row::modified); break;
                        default: std::stable_sort(selection.begin(),selection.end(),before); break;
                        }
                    }
                }
            }catch(const ViewCancelled&) {
            }catch(const std::exception&){job->failed=true;}
            job->complete();
        }).detach();
    }catch(const std::exception&) {
        viewJob.reset();
        reportViewFailure();
    }
}

static void scheduleView(HWND w) {
    KillTimer(w,viewTimer);
    if(viewJob || !viewPending)return;
    const auto now=GetTickCount64();
    if(now>=viewReadyAt || !SetTimer(w,viewTimer,static_cast<UINT>(viewReadyAt-now),nullptr))startViewJob();
}

static void announceViewStatus() {
    std::wstring text=searchText.empty()?listingSummary:
        L"검색 결과: "+std::to_wstring(displayedView->matches.size())+L"개";
    if(std::exchange(announceSort,false))
        text+=std::wstring(L" · ")+columns[sortColumn]+(sortAscending?L" 오름차순":L" 내림차순");
    SetWindowTextW(status,text.c_str());
    NotifyWinEvent(EVENT_OBJECT_NAMECHANGE,status,OBJID_CLIENT,CHILDID_SELF);
}

static void finishViewJob(HWND w) {
    if(!viewJob || !viewJob->finished.load(std::memory_order_acquire))return;
    auto job=std::move(viewJob);
    if(!closingViewer && !job->cancelled) {
        if(job->failed)reportViewFailure();
        else {
            if(searchBase && searchBase->matches.size()>rows.size()/4)searchBase.reset();
            if(job->query.empty() && job->column==0 && job->ascending && job->folder==current &&
               !rows[current].childrenSorted) {
                // The completed job owns the sorted order. Reuse it on subsequent visits.
                rows[current].childIndices->swap(job->matches);
                rows[current].childrenSorted=true;
                customRows=false;
            }else displayedView=std::move(job);
            showDisplayedRows(true);
            if(!selectionRestore)announceViewStatus();
        }
    }
    if(!closingViewer)scheduleView(w);
}

static void refreshView(HWND w,bool debounce=false,bool sorting=false) {
    if(viewJob)viewJob->cancelled=true;
    stopSelectionRestore(w);
    announceSort=sorting;
    if(!sorting)selectionBeforeSort.reset();
    viewPending=false;
    if(searchBase && !sameSearch(*searchBase) && !canNarrow(*searchBase))searchBase.reset();
    if(displayedView && (sameSearch(*displayedView) ||
       (displayedView->matches.size()<=rows.size()/4 && canNarrow(*displayedView))))
        searchBase=displayedView;
    displayedView.reset();
    customRows=!searchText.empty() || sortColumn!=0 || !sortAscending || !rows[current].childrenSorted;
    if(customRows && !searchText.empty() && ListView_GetItemCount(list)==0)updateActions();
    else showDisplayedRows(sorting && !customRows);
    if(customRows) {
        SetWindowTextW(status,searchText.empty()?L"목록 정렬 중…":L"검색 중…");
        viewPending=true;
        viewReadyAt=GetTickCount64()+(debounce?viewDebounce:0);
    }else if(sorting) {
        if(!selectionRestore)announceViewStatus();
    }
    else if(!listingSummary.empty())SetWindowTextW(status,listingSummary.c_str());
    scheduleView(w);
}

static void showFolder(int index) {
    current=index;
    folderSelected=index!=0;
    if(!searchText.empty())SetWindowTextW(searchBox,L"");
    else refreshView(GetParent(list));
}

static void sortView(HWND w,int column) {
    if(!loaded || column<0 || column>=5 || !visible[column])return;
    const bool capture=!selectionBeforeSort;
    if(capture)selectionBeforeSort=captureSortSelection();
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
    if(capturingSelection)return;
    if(capture && !readSortSelection(*selectionBeforeSort,true)) {
        if(SetTimer(w,selectionTimer,USER_TIMER_MINIMUM,nullptr)) {
            capturingSelection=true;
            SetWindowTextW(status,L"선택 항목을 확인하는 중…");
            updateActions();
            return;
        }
        readSortSelection(*selectionBeforeSort,false);
    }
    refreshView(w,false,true);
}

static void focusNextPane(bool reverse) {
    if(!loaded){SetFocus(buttons[0]);return;}
    const auto focus=GetFocus();
    if(focus==tree)SetFocus(reverse?searchBox:list);
    else if(focus==list)SetFocus(reverse?tree:searchBox);
    else SetFocus(reverse?list:tree);
}

static void insertNode(int index,HTREEITEM parent) {
    auto& row=rows[index];
    TVINSERTSTRUCTW insert{};
    insert.hParent=parent;
    insert.hInsertAfter=TVI_FIRST;
    insert.item.mask=TVIF_TEXT|TVIF_PARAM|TVIF_IMAGE|TVIF_SELECTEDIMAGE|TVIF_CHILDREN;
    insert.item.pszText=index?const_cast<wchar_t*>(row.basename().data()):archiveName.data();
    insert.item.lParam=index;
    insert.item.iImage=insert.item.iSelectedImage=index?shellIcon(true,L""):shellIcon(false,extension({archiveName}));
    const auto& children=row.children();
    insert.item.cChildren=!children.empty() && rows[children.front()].directory;
    row.node=TreeView_InsertItem(tree,&insert);
}

static void populateTree(int index) {
    const auto& row=rows[index];
    if(TreeView_GetChild(tree,row.node)) return;
    const auto& children=row.children();
    auto end=std::find_if(children.begin(),children.end(),[](int i){return !rows[i].directory;});
    while(end!=children.begin()) insertNode(*--end,row.node);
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
    const auto& top=rows[0].children();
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
    NotifyWinEvent(EVENT_OBJECT_NAMECHANGE,status,OBJID_CLIENT,CHILDID_SELF);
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
    job->childJob=CreateJobObjectW(nullptr,nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if(!job->ready || !job->childJob ||
       !SetInformationJobObject(job->childJob,JobObjectExtendedLimitInformation,&limits,sizeof(limits)))return false;
    std::wstring revision;
    if(volumes::lower(std::filesystem::path(path).extension().wstring())==L".zip") {
        job->source=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(job->source!=INVALID_HANDLE_VALUE)revision=zip_revision(job->source);
    }
    auto cli=guiExe.substr(0,guiExe.find_last_of(L"\\/")+1)+L"fw3.exe";
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    HANDLE pipeWrite{};
    if(!CreatePipe(&job->file,&pipeWrite,&sa,listing_protocol::bufferSize))return false;
    struct WriterHandle { HANDLE value; ~WriterHandle(){if(value)CloseHandle(value);} } writer{pipeWrite};
    if(!SetHandleInformation(job->file,HANDLE_FLAG_INHERIT,0))return false;
    const std::wstring args[]{L"list-details",path,L"--result-handle",
        std::to_wstring(reinterpret_cast<uintptr_t>(writer.value))};
    if(!fw3::app::launch(cli,args,writer.value,&job->process,CREATE_NO_WINDOW,job->childJob)) {
        MessageBoxW(nullptr,L"fw3.exe를 실행할 수 없습니다.",L"FW3 Compress",MB_OK|MB_ICONERROR);
        return false;
    }
    CloseHandle(std::exchange(writer.value,nullptr));
    try {
        std::thread([job] {
            try {readListing(*job);}catch(const std::exception&){}
            job->finished.store(true,std::memory_order_release);
            SetEvent(job->ready);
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
static void finishListing(HWND w) {
    if(!listing || !listing->finished.load(std::memory_order_acquire))return;
    auto job=std::move(listing);
    if(job->result==2){DestroyWindow(w);return;}
    if(job->result==0) {
        *rowStorage=std::move(job->storage);
        fillList(job->folders);
        return;
    }
    SetWindowTextW(status,L"목록을 읽지 못했습니다.");
    MessageBoxW(w,job->error.empty()?L"압축 파일을 읽을 수 없습니다.":job->error.c_str(),L"FW3 Compress",MB_ICONERROR);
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
    dialog.lpstrFilter=compress?L"모든 파일\0*.*\0":L"압축 파일\0*.zip;*.ast;*.7z;*.rar;*.zip.???;*.7z.???;*.z??;*.z???;*.fw3rec\0모든 파일\0*.*\0";
    dialog.lpstrTitle=compress?L"압축할 파일 선택":L"압축 파일 열기";
    dialog.Flags=OFN_FILEMUSTEXIST|OFN_NOCHANGEDIR|OFN_EXPLORER;
    if(!GetOpenFileNameW(&dialog))return;
    if(!compress && volumes::lower(std::filesystem::path(path).extension().wstring())==L".fw3rec"){launch(w,L"repair "+quote_argument(path));return;}
    if(!compress && archivePath.empty()){
        if(startListing(path)){
            SetWindowTextW(w,(archiveName+L"  ·  FW3 Compress").c_str());
            SetWindowTextW(status,L"목록 읽는 중...");
        }
        return;
    }
    launch(w,(split?L"split ":compress?L"choose-format ":L"view ")+quote_argument(path));
}

static int widths[]={0,92,92,106,169};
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
    const ui::WindowPlacement panes[]{{tree,{0,top,side,bottom}}, {divider,splitter}, {list,{right,top,width,bottom}}};
    ui::place_windows(panes);
    if(!EqualRect(&old,&splitter)) {
        InvalidateRect(w,&old,FALSE);
        InvalidateRect(w,&splitter,FALSE);
    }
    int nameWidth=ui::report_width(viewUi,list);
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
                        {{{buttons[1],toolWidths[1]},{buttons[3],toolWidths[3]},{buttons[11],100}},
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

static void resizeFolder(HWND w,const ui::PaneResize& event) {
    if(event.phase==ui::PaneDrag::begin) {
        splitterStart=splitter.left;
        widthBeforeDrag=preferredFolderWidth;
        return;
    }
    RECT client{};
    GetClientRect(w,&client);
    const int width=clampFolderWidth(client.right,splitterStart+viewUi.px(event.delta));
    const DWORD desired=width==splitterStart?widthBeforeDrag:static_cast<DWORD>(viewUi.dip(width));
    if(preferredFolderWidth!=desired) {
        preferredFolderWidth=desired;
        const ui::PaneLayoutPaint paint(tree);
        layoutPanes(w,client);
        paint.repaint({0,splitter.top,client.right,splitter.bottom});
    }
    if(event.phase==ui::PaneDrag::commit && desired!=widthBeforeDrag &&
       !ui::write_setting(compress_ui::settingsKey,folderWidthSetting,preferredFolderWidth))
        MessageBoxW(w,L"폴더 영역 너비를 저장할 수 없습니다.",L"FW3 Compress",MB_OK|MB_ICONWARNING);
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
        case 0: value=searchText.empty()?row.basename():std::wstring_view(row.path);break;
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
    PTP_WAIT wait=nullptr;
    void stopWatching() {
        SetThreadpoolWait(wait,nullptr,nullptr);
        WaitForThreadpoolWaitCallbacks(wait,TRUE);
    }
    ~Preview(){
        if(wait) {
            stopWatching();
            CloseThreadpoolWait(wait);
        }
        if(worker)CloseHandle(worker);
        if(application)CloseHandle(application);
    }
};
static std::vector<std::unique_ptr<Preview>> previews;
static bool pollingPreviews=false,previewPollPending=false;
static constexpr UINT previewReadyMessage=WM_APP+1;

static void CALLBACK previewReady(PTP_CALLBACK_INSTANCE,void* window,PTP_WAIT,TP_WAIT_RESULT) {
    PostMessageW(static_cast<HWND>(window),previewReadyMessage,0,0);
}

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
        job->member=checked_archive_path(std::wstring(row.path));
        job->wait=CreateThreadpoolWait(previewReady,w,nullptr);
        if(!job->wait)return false;
        previews.push_back(std::move(job));
        auto& preview=*previews.back();
        if(SUCCEEDED(preview.stage.start(archivePath,{preview.member.generic_wstring()},preview.worker,&folder))) {
            SetThreadpoolWait(preview.wait,preview.worker,nullptr);
            return true;
        }
    }catch(const std::exception&){}
    if(previews.size()>count)previews.pop_back();
    return false;
}

static void pollPreviews(HWND w) {
    if(pollingPreviews){previewPollPending=true;return;}
    pollingPreviews=true;
    for(auto it=previews.begin();it!=previews.end();) {
        auto& preview=**it;
        bool discard=closingViewer;
        if(preview.worker) {
            if(WaitForSingleObject(preview.worker,0)==WAIT_TIMEOUT){++it;continue;}
            DWORD code=1;
            GetExitCodeProcess(preview.worker,&code);
            preview.stopWatching();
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
                }else if((preview.application=open.hProcess)) {
                    SetThreadpoolWait(preview.wait,preview.application,nullptr);
                }
            }
        }else if(preview.application && WaitForSingleObject(preview.application,0)==WAIT_OBJECT_0)
            discard=true;
        if(discard || closingViewer)it=previews.erase(it);
        else ++it;
    }
    pollingPreviews=false;
    if(closingViewer && previews.empty())DestroyWindow(w);
    else if(std::exchange(previewPollPending,false))PostMessageW(w,previewReadyMessage,0,0);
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
    std::wstring prefix=L"A\t";
    if(current)prefix.append(rows[current].path);
    prefix.push_back(L'\t');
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
            auto change=std::wstring(L"D\t");
            change.append(rows[index].path);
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
    case extractToId:
    case 4: {
        if(!loaded || extraction || selectionBeforeSort) break;
        auto args=L"extract "+quote_argument(archivePath);
        std::vector<std::wstring> selected;
        for(int item=-1;(item=ListView_GetNextItem(list,item,LVNI_SELECTED))>=0;) {
            int index=rowAt(item);
            if(index>=0)selected.emplace_back(rows[index].path);
        }
        if(selected.empty() && folderSelected)selected.emplace_back(rows[current].path);
        if(id==extractToId) {
            if(!IsWindowEnabled(buttons[11]))break;
            std::filesystem::path destination;
            const auto hr=ui::choose_folder(w,L"압축을 풀 폴더 선택",
                std::filesystem::path(archivePath).parent_path(),destination);
            if(hr==S_FALSE)break;
            if(FAILED(hr) || destination.empty()) {
                MessageBoxW(w,L"압축을 풀 폴더를 선택할 수 없습니다.",L"FW3 Compress",MB_ICONERROR);
                break;
            }
            args+=L" --archive-folder "+quote_argument(destination.native());
        }
        if(!selected.empty()) {
            if(!launchSelected(w,args,selected))MessageBoxW(w,L"선택 항목 목록을 준비할 수 없습니다.",L"FW3 Compress",MB_ICONERROR);
        }else if(id!=4 && ListView_GetSelectedCount(list)==0) {
            launch(w,args,true);
        }
        break;
    }
    case 5: if(current) navigate(rows[current].parent);break;
    case 7: if(showSplitSettings(w)) styleViewer(w,GetDpiForWindow(w));break;
    case 8: if(loaded && !extraction)launch(w,L"test "+quote_argument(archivePath));break;
    case previewChangesId:
        if(IsWindowEnabled(buttons[8]))launch(w,L"extract "+quote_argument(archivePath)+L" --preview-changes",true);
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

static LRESULT CALLBACK selectionListProc(HWND control,UINT message,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR) {
    // Fresh input in the list supersedes the selection from before the sort.
    if(selectionRestore && (message==WM_LBUTTONDOWN || message==WM_RBUTTONDOWN || message==WM_KEYDOWN))
        discardSelectionRestore(GetParent(control));
    return DefSubclassProc(control,message,a,b);
}

static LRESULT CALLBACK viewerProc(HWND w,UINT m,WPARAM a,LPARAM b) {
    switch(m) {
    case WM_CREATE: {
        divider=ui::create_pane_divider(w,viewUi,ui::DividerDirection::vertical);
        if(!divider) return -1;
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
        if(!SetWindowSubclass(list,selectionListProc,1,0))return -1;
        (void)ui::set_accessible_name(tree,L"압축 파일 폴더");
        (void)ui::set_accessible_name(list,L"압축 파일 목록");
        ui::add_tooltip(ListView_GetHeader(list),L"열 정렬 (Ctrl+1~5)");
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
        buttons[11]=CreateWindowW(WC_BUTTONW,L"폴더로 풀기",base|WS_TABSTOP,0,0,0,0,w,
            reinterpret_cast<HMENU>(INT_PTR(extractToId)),nullptr,nullptr);
        if(!status || !searchBox)return -1;
        SendMessageW(searchBox,EM_SETLIMITTEXT,256,0);
        ui::add_tooltip(searchBox,L"압축 파일 전체 검색 (Ctrl+F) · 영역 이동 (F6 / Shift+F6)");
        for(int i=0;i<8;i++) {
            const auto layout=i==5 ? ui::ToolLabel::iconMenu : i==0 || i==4 || i==6 || i==7 ? ui::ToolLabel::iconOnly :
                i==2 ? ui::ToolLabel::menu : ui::ToolLabel::besideIcon;
            if(!buttons[i] || !ui::style_tool_button(buttons[i],viewUi,toolIcons[i],layout)) return -1;
        }
        ui::add_tooltip(buttons[0],L"압축 파일 열기 (Ctrl+O)");
        ui::add_tooltip(buttons[4],labels[4]);
        ui::add_tooltip(buttons[5],labels[5]);
        ui::add_tooltip(buttons[6],labels[6]);
        ui::add_tooltip(buttons[7],labels[7]);
        if(!buttons[8] || !ui::style_tool_button(buttons[8],viewUi,ui::ToolIcon::preview,ui::ToolLabel::iconOnly))return -1;
        if(!buttons[9] || !ui::style_tool_button(buttons[9],viewUi,ui::ToolIcon::edit,ui::ToolLabel::iconMenu))return -1;
        if(!buttons[10] || !ui::style_tool_button(buttons[10],viewUi,ui::ToolIcon::save,ui::ToolLabel::iconOnly))return -1;
        if(!buttons[11] || !ui::style_tool_button(buttons[11],viewUi,ui::ToolIcon::folder,ui::ToolLabel::besideIcon))return -1;
        ui::add_tooltip(buttons[11],L"지정한 위치에 압축 파일 이름으로 폴더를 만들어 선택 항목 또는 전체를 풉니다.");
        ui::add_tooltip(buttons[8],L"변경 미리보기");
        ui::add_tooltip(buttons[9],L"ZIP 편집 또는 비밀번호 추가");
        ui::add_tooltip(buttons[10],L"ZIP 변경 저장");
        if(!styleViewer(w,GetDpiForWindow(w))) return -1;
        toolbarLayout.attach(w,viewUi,compress_ui::settingsKey);
        updateActions();
        return 0;
    }
    case WM_NOTIFY: {
        auto hdr=reinterpret_cast<NMHDR*>(b);
        if(hdr->hwndFrom==divider && hdr->code==ui::pane_resize) {
            resizeFolder(w,*reinterpret_cast<const ui::PaneResize*>(b));
            return 0;
        }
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
                    discardSelectionRestore(w);
                    if(selectionBeforeSort)selectionBeforeSort.emplace();
                    ListView_SetItemState(list,-1,0,LVIS_SELECTED);
                    if(capturingSelection)captureDirty=true;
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
            sortView(w,reinterpret_cast<NMLISTVIEW*>(b)->iSubItem);
            return 0;
        }
        case LVN_BEGINDRAG: {
            if(selectionBeforeSort)return 0;
            int hit=reinterpret_cast<NMLISTVIEW*>(b)->iItem;
            if(hit<0 || rowAt(hit)<0)return 0;
            std::vector<int> selected;
            if(ListView_GetItemState(list,hit,LVIS_SELECTED)) {
                for(int i=-1;(i=ListView_GetNextItem(list,i,LVNI_SELECTED))>=0;)if(rowAt(i)>=0)selected.push_back(rowAt(i));
            }else selected.push_back(rowAt(hit));
            beginArchiveDrag(w,selected);return 0;
        }
        case LVN_GETDISPINFOW: showCell(*reinterpret_cast<NMLVDISPINFOW*>(b));return 0;
        case LVN_ITEMACTIVATE:
            if(!selectionBeforeSort)activate(w,reinterpret_cast<NMITEMACTIVATE*>(b)->iItem);
            return 0;
        case LVN_KEYDOWN:
            if(reinterpret_cast<NMLVKEYDOWN*>(b)->wVKey==VK_BACK && current) navigate(rows[current].parent);
            if(reinterpret_cast<NMLVKEYDOWN*>(b)->wVKey=='A' && GetKeyState(VK_CONTROL)<0) {
                ListView_SetItemState(list,-1,LVIS_SELECTED,LVIS_SELECTED);
                if(current && searchText.empty())ListView_SetItemState(list,0,0,LVIS_SELECTED);
            }
            break;
        case LVN_ODSTATECHANGED: case LVN_ITEMCHANGED: {
            if(hdr->code==LVN_ODSTATECHANGED) {
                const auto& change=*reinterpret_cast<NMLVODSTATECHANGE*>(b);
                if((change.uOldState^change.uNewState)&LVIS_SELECTED)
                    selectionHints.set(change.iFrom,change.iTo,(change.uNewState&LVIS_SELECTED)!=0);
            }else {
                const auto& change=*reinterpret_cast<NMLISTVIEW*>(b);
                if((change.uChanged&LVIF_STATE) && ((change.uOldState^change.uNewState)&LVIS_SELECTED)) {
                    const bool selected=(change.uNewState&LVIS_SELECTED)!=0;
                    if(change.iItem==-1)selectionHints.setAll(selected);
                    else selectionHints.set(change.iItem,change.iItem,selected);
                }
            }
            if(restoringSelection)return 0;
            if(capturingSelection)captureDirty=true;
            if(ListView_GetSelectedCount(list)>0) folderSelected=false;
            updateActions();
            break;
        }
        }
        break;
    }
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
        SendMessageW(divider,WM_CANCELMODE,0,0);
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
    case previewReadyMessage:pollPreviews(w);return 0;
    case WM_TIMER: {
        if(a==selectionTimer) {
            if(capturingSelection) {
                if(std::exchange(captureDirty,false))selectionBeforeSort=captureSortSelection();
                if(readSortSelection(*selectionBeforeSort,true))refreshView(w,false,true);
            }else continueSelectionRestore(w);
            return 0;
        }
        if(a==viewTimer) {
            scheduleView(w);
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
                        ui::flush_window_placement(w);
                        if(!launch(w,L"view "+quote_argument(archivePath))){updateActions();return 0;}
                    }
                    PostMessageW(w,WM_CLOSE,0,0);
                }else updateActions();
            }
            return 0;
        }
        return 0;
    }
    case WM_CLOSE:
        if(closingViewer)return 0;
        if(!zipChanges.empty() && !extraction &&
            MessageBoxW(w,L"저장하지 않은 ZIP 변경을 취소하고 닫을까요?",L"FW3 Compress",MB_OKCANCEL|MB_DEFBUTTON2|MB_ICONQUESTION)!=IDOK)
            return 0;
        closingViewer=true;
        stopSelectionRestore(w);
        SendMessageW(divider,WM_CANCELMODE,0,0);
        cancelListing();
        KillTimer(w,viewTimer);
        viewPending=false;
        if(viewJob)viewJob->cancelled=true;
        for(const auto& preview:previews)
            if(preview->worker)TerminateJobObject(preview->stage.previewJob,2);
        pollPreviews(w);
        return 0;
    case WM_DESTROY:
        if(extraction) CloseHandle(extraction);
        (void)ui::set_accessible_name(tree,nullptr);
        (void)ui::set_accessible_name(list,nullptr);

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
    ui::show_window(w, compress_ui::settingsKey, show);
    MSG msg{};
    for(;;) {
        HANDLE completions[2];
        DWORD count=0;
        const bool waitingForListing=bool(listing);
        if(waitingForListing)completions[count++]=listing->ready;
        if(viewJob)completions[count++]=viewJob->ready;
        const auto wake=MsgWaitForMultipleObjectsEx(count,completions,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if(wake==WAIT_FAILED)return 1;
        if(wake<WAIT_OBJECT_0+count) {
            if(waitingForListing && wake==WAIT_OBJECT_0) {
                // Honor a queued close before populating the native tree.
                if(PeekMessageW(&msg,w,WM_CLOSE,WM_CLOSE,PM_REMOVE)) {
                    DispatchMessageW(&msg);
                    continue;
                }
                finishListing(w);
            }else finishViewJob(w);
        }
        // PeekMessage also dispatches sent messages, which can start a view job.
        if(!PeekMessageW(&msg,nullptr,0,0,PM_REMOVE))continue;
        if(msg.message==WM_QUIT)break;
        if(GetCapture()==divider && msg.message==WM_KEYDOWN && msg.wParam==VK_ESCAPE) {
            SendMessageW(divider,WM_CANCELMODE,0,0);
            continue;
        }
        if(msg.message==WM_KEYDOWN && msg.wParam==VK_F6) {
            focusNextPane(GetKeyState(VK_SHIFT)<0);
            continue;
        }
        const bool controlShortcut=msg.message==WM_KEYDOWN && GetKeyState(VK_CONTROL)<0 &&
            GetKeyState(VK_MENU)>=0 && GetKeyState(VK_SHIFT)>=0;
        if(controlShortcut && msg.wParam=='O') {
            command(w,1);
            continue;
        }
        if(loaded && controlShortcut && msg.wParam>='1' && msg.wParam<='5') {
            sortView(w,static_cast<int>(msg.wParam-'1'));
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

