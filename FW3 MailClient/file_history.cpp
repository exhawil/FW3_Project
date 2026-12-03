#include "file_history.hpp"
#include "mail_images.hpp"
#include "Fw3AppLaunch.hpp"
#include "Fw3MailAttachment.hpp"
#include "Fw3MailDate.hpp"
#include <shlobj.h>
#include <algorithm>
#include <charconv>
#include <fstream>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace mail {
namespace {
namespace ui = fw3::ui;
constexpr UINT catalogReady = WM_APP+71, filterReady = WM_APP+72;
enum Control { nameField=101, extensions, direction, searchFiles, refreshFiles, fileList, openFile, saveFile, openMail, fileType };

struct Entry { size_t store; HistoryFile file; };
using Catalog = std::vector<Entry>;
constexpr const wchar_t* titles[]{L"파일 이름",L"구분",L"파일 유형",L"크기",L"메일 제목",L"보낸 사람",L"받는 사람",L"메일 날짜",L"메일함"};
constexpr int columns[]{230,65,95,75,235,120,120,166,100};

fs::path search_cli() {
    constexpr auto name = L"fw3search-cli.exe";
    if (auto cli = fw3::app::find(name); !cli.empty()) return cli;
    PWSTR raw{};
    if (FAILED(SHGetKnownFolderPath(FOLDERID_ProgramFilesX64,KF_FLAG_DONT_VERIFY,nullptr,&raw))) return {};
    const std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> folder(raw,CoTaskMemFree);
    const auto cli = fs::path(folder.get()) / L"FW3 Search" / name;
    std::error_code error;
    return fs::is_regular_file(cli,error) ? cli : fs::path{};
}

std::wstring field_text(HWND window) {
    std::wstring value(GetWindowTextLengthW(window)+1,L'\0');
    value.resize(GetWindowTextW(window,value.data(),static_cast<int>(value.size())));
    return value;
}

std::vector<size_t> search_catalog(const Catalog& entries,const std::wstring& query,const std::wstring& ext,
                                   int kind,bool imagesOnly,std::stop_token stop) {
    const auto accepts = [&](size_t i) {
        const auto& file = entries[i].file;
        return (!imagesOnly || file.image) && (kind <= 0 || (kind == 1) == file.outgoing);
    };
    std::vector<size_t> matches;
    if (query.empty() && ext.empty()) {
        for (size_t i=0; i<entries.size() && !stop.stop_requested(); ++i)
            if (accepts(i)) matches.push_back(i);
        return matches;
    }
    const auto cli = search_cli();
    if (cli.empty()) throw std::runtime_error("파일 검색을 사용하려면 최신 FW3 Search를 설치하세요.");
    const auto stem = fs::temp_directory_path() / (L"fw3-file-history-" + wide(random_hex(16)));
    struct Files {
        fs::path catalog, results;
        ~Files() { std::error_code error; fs::remove(catalog,error); fs::remove(results,error); }
    } files{stem.native()+L".tsv",stem.native()+L".txt"};
    {
        std::ofstream stream(files.catalog,std::ios::binary);
        for (size_t i=0; i<entries.size() && !stop.stop_requested(); ++i) {
            if (!accepts(i)) continue;
            auto name = entries[i].file.name;
            std::replace_if(name.begin(),name.end(),[](unsigned char ch) { return ch < 32; },' ');
            stream << i << '\t' << name << '\n';
        }
        stream.close();
        if (!stream) throw std::runtime_error("검색용 파일 목록을 준비할 수 없습니다.");
    }
    if (stop.stop_requested()) return {};
    const std::wstring args[]{L"catalog-filter",query,ext,files.catalog.native()};
    const auto result = capture_local_cli(cli,args,files.results,entries.size()*24+1,stop,30000);
    if (stop.stop_requested()) return {};
    if (!result) throw std::runtime_error("FW3 Search CLI가 목록을 필터링하지 못했습니다.");
    for (std::string_view line(*result); !line.empty();) {
        const auto end = line.find('\n');
        const auto token = line.substr(0,end);
        size_t index{};
        const auto read = std::from_chars(token.data(),token.data()+token.size(),index);
        if (read.ec != std::errc{} || read.ptr != token.data()+token.size() ||
            index >= entries.size() || (!matches.empty() && index <= matches.back()) || !accepts(index))
            throw std::runtime_error("FW3 Search CLI가 유효하지 않은 결과를 반환했습니다.");
        matches.push_back(index);
        if (end == line.npos) break;
        line.remove_prefix(end+1);
    }
    return matches;
}

struct Dialog {
    const ui::Theme selectedTheme;
    const std::vector<fs::path> stores;
    const HistoryActions actions;
    HWND window{}, names{}, ext{}, kind{}, type{}, search{}, refresh{}, list{}, status{};
    ui::Context theme;
    ui::ToolbarLayout toolbar;
    std::shared_ptr<const Catalog> catalog = std::make_shared<Catalog>();
    std::vector<size_t> visible;
    struct Snapshot { std::shared_ptr<const Catalog> entries; bool final; std::wstring error; };
    struct Search { std::vector<size_t> matches; std::wstring error; };
    std::mutex mutex;
    std::optional<Snapshot> nextCatalog;
    Search nextSearch;
    bool indexing{}, filterPending{};
    std::wstring catalogError;
    std::jthread indexer, filter;

    HWND control(const wchar_t* windowClass,const wchar_t* text,DWORD style,int id) const {
        return CreateWindowExW(0,windowClass,text,WS_CHILD|WS_VISIBLE|style,0,0,0,0,window,
            reinterpret_cast<HMENU>(INT_PTR(id)),GetModuleHandleW(nullptr),nullptr);
    }
    void layout() {
        RECT area{};
        GetClientRect(window,&area);
        const auto width = theme.dip(area.right), height = theme.dip(area.bottom);
        using ui::metrics::toolbarButton;
        toolbar.place(theme.rect(8,3,width-8,3+toolbarButton),
            {{{names,210,{3,3,3,3}},{ext,116,{3,3,3,3}},{search,toolbarButton}},
             {{kind,106},{type,112}},
             {{refresh,toolbarButton}}},theme.px(8),theme.px(width-8));
        const auto top = static_cast<int>(toolbar.rows())*ui::metrics::toolbarRow+4;
        ui::place(list,theme.rect(8,top,width-8,std::max(top+1,height-29)));
        ui::place(status,theme.rect(8,height-25,width-8,height-4));
        InvalidateRect(window,nullptr,FALSE);
    }
    void appearance(UINT dpi) {
        if (!theme.update_resources(dpi,selectedTheme)) return;
        theme.apply_window_theme(window);
        for (auto item : {names,ext,kind,type,status}) theme.set_font(item);
        ui::style_toolbar_edit(names,theme,L"파일 이름");
        ui::style_toolbar_edit(ext,theme,L"확장자");
        (void)ui::style_tool_button(search,theme,ui::ToolIcon::search,ui::ToolLabel::iconOnly);
        (void)ui::style_tool_button(refresh,theme,ui::ToolIcon::refresh,ui::ToolLabel::iconOnly);
        (void)ui::style_list(theme,list);
        for (int i=0; i<std::size(columns); ++i) ListView_SetColumnWidth(list,i,theme.px(columns[i]));
        theme.release_previous_fonts();
        layout();
    }
    void initialize() {
        SetDialogDpiChangeBehavior(window,DDC_DISABLE_ALL,DDC_DISABLE_ALL);
        names=control(WC_EDITW,L"",WS_TABSTOP|ES_AUTOHSCROLL,nameField);
        ext=control(WC_EDITW,L"",WS_TABSTOP|ES_AUTOHSCROLL,extensions);
        SendMessageW(names,EM_SETLIMITTEXT,512,0);
        SendMessageW(ext,EM_SETLIMITTEXT,256,0);
        SendMessageW(names,EM_SETCUEBANNER,0,reinterpret_cast<LPARAM>(L"파일 이름"));
        SendMessageW(ext,EM_SETCUEBANNER,0,reinterpret_cast<LPARAM>(L"확장자"));
        kind=control(WC_COMBOBOXW,L"송수신 구분",WS_TABSTOP|CBS_DROPDOWNLIST,direction);
        for (auto value : {L"전체 파일",L"보낸 파일",L"받은 파일"})
            SendMessageW(kind,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(value));
        SendMessageW(kind,CB_SETCURSEL,0,0);
        SendMessageW(kind,CB_SETMINVISIBLE,3,0);
        type=control(WC_COMBOBOXW,L"파일 유형",WS_TABSTOP|CBS_DROPDOWNLIST,fileType);
        for (auto value : {L"전체 유형",L"이미지만"})
            SendMessageW(type,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(value));
        SendMessageW(type,CB_SETCURSEL,0,0);
        search=control(WC_BUTTONW,L"검색",WS_TABSTOP|BS_DEFPUSHBUTTON,searchFiles);
        SendMessageW(window,DM_SETDEFID,searchFiles,0);
        refresh=control(WC_BUTTONW,L"새로 고침",WS_TABSTOP,refreshFiles);
        ui::add_tooltip(search,L"파일 이름과 확장자로 검색");
        ui::add_tooltip(refresh,L"파일 이력 새로 고침");
        list=control(WC_LISTVIEWW,L"파일 이력",WS_BORDER|WS_TABSTOP|LVS_REPORT|LVS_OWNERDATA|
            LVS_SINGLESEL|LVS_SHOWSELALWAYS,fileList);
        ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);
        status=control(WC_STATICW,L"",SS_CENTERIMAGE|SS_NOPREFIX|SS_ENDELLIPSIS,-1);
        for (int i=0; i<std::size(titles); ++i) {
            LVCOLUMNW column{LVCF_TEXT|LVCF_WIDTH|LVCF_FMT};
            column.pszText=const_cast<wchar_t*>(titles[i]);
            column.cx=columns[i];
            column.fmt=i == 3 ? LVCFMT_RIGHT : LVCFMT_LEFT;
            SendMessageW(list,LVM_INSERTCOLUMNW,i,reinterpret_cast<LPARAM>(&column));
        }
        toolbar.attach(window,theme,L"FW3 MailClient\\FileHistoryToolbar");
        const auto owner=GetWindow(window,GW_OWNER);
        const auto monitor=MonitorFromWindow(owner ? owner : window,MONITOR_DEFAULTTONEAREST);
        MONITORINFO work{sizeof(work)};
        if (GetMonitorInfoW(monitor,&work)) {
            const auto size=ui::window_size(window,GetDpiForWindow(window),1100,550);
            const LONG width=std::min(size.cx,work.rcWork.right-work.rcWork.left);
            const LONG height=std::min(size.cy,work.rcWork.bottom-work.rcWork.top);
            SetWindowPos(window,nullptr,work.rcWork.left+(work.rcWork.right-work.rcWork.left-width)/2,
                work.rcWork.top+(work.rcWork.bottom-work.rcWork.top-height)/2,width,height,
                SWP_NOZORDER|SWP_NOACTIVATE);
        }
        appearance(GetDpiForWindow(window));
        refresh_catalog();
        SetFocus(names);
    }
    void refresh_catalog() {
        if (indexer.joinable()) return;
        indexing = true;
        SetWindowTextW(status,L"파일 이력을 불러오는 중…");
        EnableWindow(refresh,FALSE);
        indexer=std::jthread([this](std::stop_token stop) {
            SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
            const auto publish = [&](Snapshot snapshot) {
                if (stop.stop_requested()) return;
                {
                    std::lock_guard lock(mutex);
                    nextCatalog = std::move(snapshot);
                }
                PostMessageW(window,catalogReady,0,0);
            };
            std::wstring errors;
            const auto load = [&] {
                auto snapshot = std::make_shared<Catalog>();
                for (size_t i=0; i<stores.size() && !stop.stop_requested(); ++i) {
                    try {
                        Store db(stores[i],true);
                        db.file_history([&](HistoryFile file) { snapshot->push_back({i,std::move(file)}); },stop);
                    } catch (const std::exception& error) { if (errors.empty()) errors=wide(error.what()); }
                }
                std::ranges::stable_sort(*snapshot,[](const Entry& a,const Entry& b) {
                    return a.file.sortDate > b.file.sortDate;
                });
                return snapshot;
            };
            publish({load(),false,errors});
            for (const auto& path : stores) {
                if (stop.stop_requested()) return;
                try { Store db(path,true); db.scan_file_history(stop); }
                catch (const std::exception& error) { if (errors.empty()) errors=wide(error.what()); }
            }
            if (!stop.stop_requested()) publish({load(),true,errors});
        });
    }
    void apply_filter() {
        if (filter.joinable()) {
            filterPending = true;
            filter.request_stop();
            return;
        }
        filterPending = false;
        auto name = field_text(names), extension = field_text(ext);
        const auto direction = static_cast<int>(SendMessageW(kind,CB_GETCURSEL,0,0));
        const bool imagesOnly = SendMessageW(type,CB_GETCURSEL,0,0) == 1;
        filter=std::jthread([this,source=catalog,name=std::move(name),extension=std::move(extension),direction,imagesOnly]
                           (std::stop_token stop) {
            Search result;
            try { result.matches=search_catalog(*source,name,extension,direction,imagesOnly,stop); }
            catch (const std::exception& error) {
                result.error=wide(error.what());
                result.matches=search_catalog(*source,{},{},direction,imagesOnly,stop);
            }
            nextSearch=std::move(result);
            PostMessageW(window,filterReady,0,0);
        });
    }
    void set_count() {
        ListView_SetItemCountEx(list,static_cast<int>(std::min(visible.size(),
            static_cast<size_t>(std::numeric_limits<int>::max()))),LVSICF_NOINVALIDATEALL);
        InvalidateRect(list,nullptr,FALSE);
    }
    void catalog_ready() {
        std::optional<Snapshot> snapshot;
        {
            std::lock_guard lock(mutex);
            snapshot.swap(nextCatalog);
        }
        if (!snapshot) return;
        if (snapshot->final) {
            indexer.join();
            indexing=false;
            EnableWindow(refresh,TRUE);
        }
        catalogError=std::move(snapshot->error);
        catalog=std::move(snapshot->entries);
        visible.clear();
        set_count();
        apply_filter();
    }
    void filter_ready() {
        if (filter.joinable()) filter.join();
        if (filterPending) { apply_filter(); return; }
        visible=std::move(nextSearch.matches);
        set_count();
        if (!nextSearch.error.empty()) {
            SetWindowTextW(status,nextSearch.error.c_str());
            return;
        }
        auto message=std::to_wstring(visible.size())+L"개 파일";
        if (indexing) message += L" · 파일 이력 구축 중…";
        else if (!catalogError.empty()) message += L" · " + catalogError;
        SetWindowTextW(status,message.c_str());
    }
    const Entry* entry_at(int row) const {
        return row >= 0 && static_cast<size_t>(row) < visible.size() ? &(*catalog)[visible[row]] : nullptr;
    }
    void display(NMLVDISPINFOW& request) const {
        auto& item = request.item;
        if (!(item.mask&LVIF_TEXT) || !item.pszText || item.cchTextMax <= 0) return;
        const auto* entry=entry_at(item.iItem);
        std::wstring value;
        if (entry) {
            const auto& file=entry->file;
            switch (item.iSubItem) {
            case 0: value=wide(file.name); break;
            case 1: value=file.outgoing ? L"보낸 파일" : L"받은 파일"; break;
            case 2: value=file.embedded ? L"본문 이미지" : file.image ? L"첨부 이미지" : L"첨부 파일"; break;
            case 3: value=ui::attachment_size(file.bytes); break;
            case 4: value=wide(file.subject); break;
            case 5: value=wide(file.sender); break;
            case 6: value=wide(file.recipients); break;
            case 7: value=fw3::maildate::korean(file.date); if (value.empty()) value=wide(file.date); break;
            case 8: value=stores[entry->store].stem().wstring(); break;
            }
        }
        wcsncpy_s(item.pszText,item.cchTextMax,value.c_str(),_TRUNCATE);
    }
    void act(HistoryAction action) const {
        if (const auto* entry=entry_at(ListView_GetNextItem(list,-1,LVNI_SELECTED)))
            actions(window,stores[entry->store],entry->file,action);
    }
    void menu(const NMITEMACTIVATE& item) const {
        if (!entry_at(item.iItem)) return;
        POINT at=item.ptAction;
        ClientToScreen(list,&at);
        const auto popup=CreatePopupMenu();
        if (!popup) return;
        AppendMenuW(popup,MF_STRING,openFile,L"파일 열기");
        AppendMenuW(popup,MF_STRING,saveFile,L"파일 저장…");
        AppendMenuW(popup,MF_STRING,openMail,L"원본 메일 열기");
        const auto action=ui::track_popup_menu(theme,popup,TPM_RIGHTBUTTON,at.x,at.y,window,
            {{openFile,ui::ToolIcon::folder},{saveFile,ui::ToolIcon::save},{openMail,ui::ToolIcon::mailRead}},list);
        DestroyMenu(popup);
        if (action) act(action == openFile ? HistoryAction::openFile :
            action == saveFile ? HistoryAction::saveFile : HistoryAction::openMail);
    }
};

INT_PTR CALLBACK procedure(HWND window,UINT message,WPARAM wp,LPARAM lp) {
    auto* state=reinterpret_cast<Dialog*>(GetWindowLongPtrW(window,DWLP_USER));
    if (message == WM_INITDIALOG) {
        state=reinterpret_cast<Dialog*>(lp);
        state->window=window;
        SetWindowLongPtrW(window,DWLP_USER,reinterpret_cast<LONG_PTR>(state));
    }
    if (!state) return FALSE;
    try {
        switch (message) {
        case WM_INITDIALOG: state->initialize(); return FALSE;
        case WM_SIZE: case ui::toolbar_rows_changed: if (state->list) state->layout(); return TRUE;
        case WM_DPICHANGED: ui::apply_dpi_rect(window,*reinterpret_cast<const RECT*>(lp)); state->appearance(HIWORD(wp)); return TRUE;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
            case IDOK: case searchFiles: state->apply_filter(); return TRUE;
            case refreshFiles: state->refresh_catalog(); return TRUE;
            case direction: case fileType: if (HIWORD(wp) == CBN_SELCHANGE) state->apply_filter(); return TRUE;
            case IDCANCEL: EndDialog(window,0); return TRUE;
            }
            break;
        case WM_NOTIFY:
            if (const auto& header=*reinterpret_cast<const NMHDR*>(lp); header.hwndFrom == state->list) {
                if (header.code == LVN_GETDISPINFOW) state->display(*reinterpret_cast<NMLVDISPINFOW*>(lp));
                if (header.code == NM_DBLCLK) state->act(HistoryAction::openFile);
                if (header.code == NM_RCLICK) state->menu(*reinterpret_cast<NMITEMACTIVATE*>(lp));
            }
            break;
        case catalogReady: state->catalog_ready(); return TRUE;
        case filterReady: state->filter_ready(); return TRUE;
        case WM_CLOSE: EndDialog(window,0); return TRUE;
        case WM_CTLCOLOREDIT: case WM_CTLCOLORSTATIC:
            return reinterpret_cast<INT_PTR>(ui::edit_colors(state->theme,reinterpret_cast<HDC>(wp)));
        case WM_ERASEBKGND: {
            RECT area{};
            GetClientRect(window,&area);
            ui::fill(reinterpret_cast<HDC>(wp),area,state->theme.colors().canvas);
            return TRUE;
        }
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            const auto dc=BeginPaint(window,&paint);
            RECT area{};
            GetClientRect(window,&area);
            area.bottom=state->theme.px(static_cast<int>(state->toolbar.rows())*ui::metrics::toolbarRow);
            ui::paint_toolbar(dc,area,state->theme,{});
            state->toolbar.paint(dc);
            EndPaint(window,&paint);
            return TRUE;
        }
        }
    } catch (const std::exception& error) {
        const auto details=wide(error.what());
        MessageBoxW(window,details.c_str(),L"파일 이력",MB_OK|MB_ICONERROR);
    }
    return FALSE;
}
}

void show_file_history(HWND owner,ui::Theme theme,std::vector<fs::path> stores,HistoryActions actions) {
    struct Template { DLGTEMPLATE dialog; WORD menu{},windowClass{}; wchar_t title[6]; };
    alignas(DWORD) Template setup{{WS_POPUP|WS_CAPTION|WS_SYSMENU|WS_THICKFRAME|WS_CLIPCHILDREN|DS_CENTER,
        0,0,0,0,500,250},0,0,L"파일 이력"};
    Dialog state{theme,std::move(stores),std::move(actions)};
    DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&setup.dialog,owner,procedure,reinterpret_cast<LPARAM>(&state));
    if (state.indexer.joinable()) state.indexer.request_stop();
    if (state.filter.joinable()) state.filter.request_stop();
}
}
