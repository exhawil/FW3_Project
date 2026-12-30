#include "file_history.hpp"
#include "Fw3Cli.hpp"
#include "../FW3 Compress/src/image_protocol.h"
#include "file_history_match.hpp"
#include "mail_window_text.hpp"
#include "gmail.hpp"
#include "Fw3FileNameSearch.hpp"
#include "Fw3MailAttachment.hpp"
#include "Fw3MailDate.hpp"
#include "Fw3ListInputProfile.hpp"
#include <imm.h>
#include <shlobj.h>
#include <algorithm>
#include <array>
#include <limits>
#include <mutex>
#include <queue>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <utility>

namespace mail {
namespace {
namespace ui = fw3::ui;
constexpr UINT catalogReady = WM_APP+71, filterReady = WM_APP+72;
constexpr UINT_PTR criteriaTimer = 1;
constexpr UINT criteriaDelay = 220;
// Keep the native and accessibility list bounded even for very large catalogs.
constexpr size_t pageSize = 100;
enum Control { nameField=101, extensions, direction, searchFiles, refreshFiles, fileList, openFile, saveFile,
    openMail, fileType, previousPage, nextPage, hideHistory, historyStatus, historyAttachmentStatus };

struct Entry {
    size_t store;
    HistoryFile file;
    std::wstring name, size, subject, date;

    Entry(size_t mailbox,HistoryFile&& value) : store(mailbox), file(std::move(value)),
        name(wide(file.name)), size(ui::attachment_size(file.bytes)), subject(wide(file.subject)),
        date(fw3::maildate::korean(file.date)) {
        if (date.empty()) date = wide(file.date);
    }
};
struct CatalogEntry { size_t store; const HistoryFileName* file; };
struct FileSelection {
    fs::path mailbox;
    HistoryFileKey key;
    std::wstring name;
    std::uint64_t bytes;
    std::optional<ArchiveIdentity> archive;

    bool matches(Id id,unsigned part,std::wstring_view filename,std::uint64_t size) const {
        return id == key.id && part == key.part && size == bytes && filename == name;
    }
};
using MailboxFiles = std::vector<HistoryFileName>;
struct MailboxRevision {
    ArchiveIdentity archive;
    Id revision{};
    bool catalogOnly{};
    bool operator==(const MailboxRevision&) const = default;
};
using Revisions = std::vector<std::optional<MailboxRevision>>;

std::optional<MailboxRevision> ready_revision(const Store& store,const fs::path& path,
    const std::optional<ArchiveIdentity>& opened) {
    if (!opened || archive_identity(path) != opened) return {};
    try {
        if (store.file_history_needs_scan()) return {};
        if (const auto revision = store.try_file_history_revision()) return MailboxRevision{*opened,*revision,true};
        if (const auto revision = store.try_view_revision()) return MailboxRevision{*opened,*revision,false};
    } catch (const std::exception&) {
        // Older archives and temporarily unavailable revisions use the full query.
    }
    return {};
}

struct Catalog {
    std::vector<FileHistoryMailbox> mailboxes;
    std::vector<std::optional<ArchiveIdentity>> identities;
    std::vector<std::shared_ptr<const MailboxFiles>> filesByMailbox;
    std::vector<CatalogEntry> entries;
    std::optional<size_t> singleMailbox;

    size_t size() const { return singleMailbox ? filesByMailbox[*singleMailbox]->size() : entries.size(); }
    CatalogEntry operator[](size_t index) const {
        return singleMailbox ? CatalogEntry{*singleMailbox,&(*filesByMailbox[*singleMailbox])[index]} : entries[index];
    }
};

bool newer_catalog_file(const HistoryFileName& a,const HistoryFileName& b) {
    if (a.sortDate != b.sortDate) return a.sortDate > b.sortDate;
    if (a.key.id != b.key.id) return a.key.id > b.key.id;
    return a.key.part < b.key.part;
}

void CALLBACK release_catalog(PTP_CALLBACK_INSTANCE,void* value) {
    delete static_cast<Catalog*>(value);
}

std::shared_ptr<const Catalog> merge_catalog(const std::vector<FileHistoryMailbox>& mailboxes,
    const std::vector<std::optional<ArchiveIdentity>>& identities,
    const std::vector<std::shared_ptr<const MailboxFiles>>& filesByMailbox,std::stop_token stop) {
    auto result = std::shared_ptr<Catalog>(new Catalog,[](Catalog* expired) {
        if (expired->size() <= 4096 || !TrySubmitThreadpoolCallback(release_catalog,expired,nullptr)) delete expired;
    });
    result->mailboxes = mailboxes;
    result->identities = identities;
    result->filesByMailbox = filesByMailbox;
    const auto later = [](const CatalogEntry& a,const CatalogEntry& b) {
        if (a.file->sortDate != b.file->sortDate) return a.file->sortDate < b.file->sortDate;
        if (a.store != b.store) return a.store > b.store;
        return newer_catalog_file(*b.file,*a.file);
    };
    std::priority_queue<CatalogEntry,std::vector<CatalogEntry>,decltype(later)> next(later);
    size_t count = 0;
    for (size_t i = 0; i < filesByMailbox.size(); ++i) {
        const auto& files = filesByMailbox[i];
        if (!files || files->empty()) continue;
        next.push({i,files->data()});
        count += files->size();
    }
    if (next.size() == 1) {
        result->singleMailbox = next.top().store;
        return result;
    }
    result->entries.reserve(count);
    while (!next.empty() && !stop.stop_requested()) {
        auto item = next.top();
        next.pop();
        result->entries.push_back(item);
        const auto& files = *filesByMailbox[item.store];
        if (++item.file != files.data()+files.size()) next.push(item);
    }
    return result;
}
struct Matches {
    std::vector<size_t> indices;
    std::optional<size_t> all;

    size_t size() const { return all.value_or(indices.size()); }
    size_t operator[](size_t index) const { return all ? index : indices[index]; }
};

namespace wire = fw3::image_pipe;
constexpr UINT galleryFailed = WM_APP+79;

bool supports_gallery(const fs::path& cli) {
    DWORD ignored{};
    const DWORD count = GetFileVersionInfoSizeW(cli.c_str(),&ignored);
    if (!count) return false;
    std::vector<BYTE> info(count);
    VS_FIXEDFILEINFO* version{};
    UINT bytes{};
    return GetFileVersionInfoW(cli.c_str(),0,count,info.data()) &&
        VerQueryValueW(info.data(),L"\\",reinterpret_cast<void**>(&version),&bytes) &&
        bytes >= sizeof(*version) && (version->dwFileVersionMS > MAKELONG(6,1) ||
        (version->dwFileVersionMS == MAKELONG(6,1) && HIWORD(version->dwFileVersionLS) >= 44));
}

struct GalleryHandle {
    HANDLE value{};
    ~GalleryHandle() { close(); }
    void close() {
        if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value);
        value = nullptr;
    }
};

// Retain the immutable result order, not the visible 100-row page. Only the
// requested attachment is decoded, and only its bytes leave the mail process.
bool serve_gallery(const fs::path& cli,const Catalog& catalog,const Matches& matches,
                   size_t selected,std::stop_token stop) {
    std::vector<size_t> images;
    uint32_t start = 0;
    for (size_t i=0; i<matches.size() && !stop.stop_requested(); ++i) {
        const auto index = matches[i];
        if (!catalog[index].file->image) continue;
        if (images.size() == wire::maxEntries) return false;
        images.push_back(index);
        if (i == selected) start = static_cast<uint32_t>(images.size());
    }
    if (!start || stop.stop_requested()) return false;
    SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE};
    GalleryHandle childIn, childOut, errors, writer, reader, viewer;
    errors.value = CreateFileW(L"NUL",GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&security,OPEN_EXISTING,0,nullptr);
    if (errors.value == INVALID_HANDLE_VALUE ||
        !CreatePipe(&childIn.value,&writer.value,&security,65536) ||
        !CreatePipe(&reader.value,&childOut.value,&security,4096) ||
        !SetHandleInformation(writer.value,HANDLE_FLAG_INHERIT,0) ||
        !SetHandleInformation(reader.value,HANDLE_FLAG_INHERIT,0)) return false;
    const std::wstring args[]{L"gallery",std::to_wstring(start)};
    if (!fw3::app::launch_cli(cli,args,childIn.value,childOut.value,errors.value,viewer.value)) return false;
    childIn.close();
    childOut.close();
    errors.close();
    wire::CatalogWriter output(writer.value);
    if (!output.put(wire::version) || !output.put(wire::Status::ok) ||
        !output.put(static_cast<uint32_t>(images.size()))) return false;
    for (auto index : images) {
        if (stop.stop_requested()) return false;
        const auto& file = *catalog[index].file;
        auto name = std::wstring_view(file.name);
        name.remove_prefix(name.find_last_of(L"/\\:")+1);
        if (name.empty() || name == L"." || name == L"..") name = L"image";
        name = name.substr(0,255);
        if (!output.put(static_cast<uint32_t>(name.size())) ||
            !output.put(name.data(),name.size()*sizeof(wchar_t)) ||
            !output.put(file.bytes) || !output.put(uint32_t{})) return false;
    }
    if (!output.flush()) return false;
    uint32_t index{};
    bool requested = false;
    while (!stop.stop_requested() && wire::receive(reader.value,index)) {
        if (index >= images.size()) return false;
        requested = true;
        const auto entry = catalog[images[index]];
        const auto& path = catalog.mailboxes[entry.store].path;
        const auto& file = *entry.file;
        const auto& identity = catalog.identities[entry.store];
        std::string bytes;
        try {
            if (!identity || archive_identity(path) != identity) throw std::runtime_error("mailbox changed");
            const auto raw = Store::read_raw(path,file.key.id);
            if (stop.stop_requested()) break;
            auto part = parse_attachment(raw,file.key.part);
            if ((part.name.empty() ? L"attachment" : wide(part.name)) != file.name || part.data.size() != file.bytes ||
                archive_identity(path) != identity) throw std::runtime_error("attachment changed");
            bytes = std::move(part.data);
        } catch (...) {
            if (!wire::send(writer.value,wire::Status::invalid)) break;
            continue;
        }
        if (bytes.empty() || bytes.size() > wire::maxEntryBytes) {
            if (!wire::send(writer.value,wire::Status::tooLarge)) break;
        } else if (!wire::send(writer.value,wire::Status::ok) ||
                   !wire::send(writer.value,static_cast<uint64_t>(bytes.size())) ||
                   !wire::send(writer.value,bytes.data(),bytes.size())) break;
    }
    return requested;
}

struct GallerySessions {
    std::vector<std::jthread> workers;
    ~GallerySessions() {
        for (auto& worker : workers) worker.request_stop();
        for (auto& worker : workers) {
            while (WaitForSingleObject(worker.native_handle(),10) == WAIT_TIMEOUT)
                CancelSynchronousIo(worker.native_handle());
        }
    }
    bool open(HWND window,std::shared_ptr<const Catalog> catalog,std::shared_ptr<const Matches> matches,size_t selected) {
        const auto cli = fw3::cli::companion(fw3::cli::imageView);
        if (cli.empty() || !supports_gallery(cli)) return false;
        std::erase_if(workers,[](auto& worker){ return WaitForSingleObject(worker.native_handle(),0) == WAIT_OBJECT_0; });
        workers.emplace_back([=](std::stop_token stop) {
            try {
                if (serve_gallery(cli,*catalog,*matches,selected,stop)) return;
            } catch (...) {}
            if (!stop.stop_requested()) PostMessageW(window,galleryFailed,0,0);
        });
        return true;
    }
};

struct HistoryCancelled {};

void sort_history(auto& values,auto less,std::stop_token stop) {
    unsigned comparisons = 0;
    std::ranges::sort(values,[&](const auto& left,const auto& right) {
        if ((comparisons++ & 255u) == 0 && stop.stop_requested()) throw HistoryCancelled{};
        return less(left,right);
    });
}

void CALLBACK release_worker(PTP_CALLBACK_INSTANCE,void* context) {
    delete static_cast<std::jthread*>(context);
}

void retire_worker(std::jthread& worker) {
    if (!worker.joinable()) return;
    auto* completed = new (std::nothrow) std::jthread(std::move(worker));
    if (!completed) worker.join();
    else if (!TrySubmitThreadpoolCallback(release_worker,completed,nullptr)) delete completed;
}
constexpr const wchar_t* titles[]{L"파일 이름",L"구분",L"파일 유형",L"크기",L"메일 제목",L"메일 날짜",L"메일함"};
constexpr std::array columns{230,65,95,75,235,166,100};
constexpr wchar_t historySettings[] = L"FW3 MailClient";
constexpr wchar_t historyWidthsSetting[] = L"FileHistoryColumnWidths";
constexpr wchar_t historySortSetting[] = L"FileHistorySort";
enum HistoryColumn { nameColumn, directionColumn, typeColumn, sizeColumn, subjectColumn, dateColumn, mailboxColumn };

const wchar_t* direction_label(bool outgoing) { return outgoing ? L"보낸 파일" : L"받은 파일"; }
const wchar_t* type_label(bool embedded,bool image) { return embedded ? L"본문 이미지" : image ? L"첨부 이미지" : L"첨부 파일"; }

int compare_label(const wchar_t* left,const wchar_t* right) {
    return CompareStringOrdinal(left,-1,right,-1,TRUE)-CSTR_EQUAL;
}

struct Criteria {
    std::wstring query;
    std::vector<std::wstring> extensions;
    int direction{};
    bool imagesOnly{};
    int sortColumn{dateColumn};
    bool ascending{};
    bool operator==(const Criteria&) const = default;

    bool refines(const Criteria& previous) const {
        if (sortColumn != previous.sortColumn || ascending != previous.ascending ||
            query.find(previous.query) == query.npos ||
            (previous.direction > 0 && direction != previous.direction) ||
            (previous.imagesOnly && !imagesOnly)) return false;
        if (previous.extensions.empty()) return true;
        return !extensions.empty() && std::ranges::all_of(extensions,[&](const auto& extension) {
            return std::ranges::find(previous.extensions,extension) != previous.extensions.end();
        });
    }
};

std::shared_ptr<const Matches> search_catalog(const Catalog& entries,const Criteria& criteria,const Matches* candidates,
                                              std::stop_token stop) {
    auto matches = std::make_shared<Matches>();
    const auto count = entries.size();
    if (criteria.sortColumn == dateColumn && !criteria.ascending &&
        criteria.query.empty() && criteria.extensions.empty() && criteria.direction <= 0 && !criteria.imagesOnly) {
        matches->all = count;
        return matches;
    }
    const auto candidatesCount = candidates ? candidates->size() : count;
    const bool matchName = !criteria.query.empty() || !criteria.extensions.empty();
    FileHistoryNameMatch<wchar_t> names;
    const auto matches_name = [&](std::wstring_view name) {
        return fw3::file_search::matches_extension(name,criteria.extensions) &&
            fw3::file_search::contains(name,criteria.query);
    };
    for (size_t position = 0; position < candidatesCount && !stop.stop_requested(); ++position) {
        const auto i = candidates ? (*candidates)[position] : position;
        const auto& file = *entries[i].file;
        if ((!criteria.imagesOnly || file.image) &&
            (criteria.direction <= 0 || (criteria.direction == 1) == file.outgoing) &&
            (!matchName || names(file.name,matches_name))) matches->indices.push_back(i);
    }
    if (candidates || stop.stop_requested()) return matches;
    if (criteria.sortColumn == dateColumn) {
        if (!criteria.ascending) return matches;
        // The catalog is already newest first. Reverse the date groups while
        // keeping their existing order for files with the same timestamp.
        auto& indices = matches->indices;
        for (auto first = indices.begin(); first != indices.end();) {
            if (stop.stop_requested()) return matches;
            const auto date = entries[*first].file->sortDate;
            const auto end = std::find_if(std::next(first),indices.end(),[&](size_t index) {
                return entries[index].file->sortDate != date;
            });
            std::reverse(first,end);
            first = end;
        }
        std::ranges::reverse(indices);
        return matches;
    }

    std::vector<std::unordered_map<Id,std::wstring>> subjects;
    if (criteria.sortColumn == subjectColumn) {
        subjects.resize(entries.mailboxes.size());
        std::vector<std::vector<Id>> ids(subjects.size());
        for (const auto index : matches->indices) {
            const auto entry = entries[index];
            ids[entry.store].push_back(entry.file->key.id);
        }
        for (size_t i=0; i<ids.size() && !stop.stop_requested(); ++i) {
            if (ids[i].empty()) continue;
            sort_history(ids[i],std::ranges::less{},stop);
            ids[i].erase(std::unique(ids[i].begin(),ids[i].end()),ids[i].end());
            subjects[i].reserve(ids[i].size());
            Store db(entries.mailboxes[i].path,true,250,Store::CacheUse::metadata,Store::OpenMode::readOnly);
            db.file_history_subjects(ids[i],[&](Id id,std::wstring subject) {
                subjects[i].emplace(id,std::move(subject));
            },stop);
        }
    }
    if (stop.stop_requested()) return matches;
    const auto subject = [&](const CatalogEntry& entry) {
        const auto& values = subjects[entry.store];
        const auto found = values.find(entry.file->key.id);
        return found == values.end() ? L"" : found->second.c_str();
    };
    const auto compare = [&](const CatalogEntry& a,const CatalogEntry& b) {
        const auto number = [](auto left,auto right) { return (right < left) - (left < right); };
        switch (criteria.sortColumn) {
        case nameColumn: return compare_label(a.file->name.c_str(),b.file->name.c_str());
        case directionColumn: return number(a.file->outgoing,b.file->outgoing);
        case typeColumn: return compare_label(type_label(a.file->embedded,a.file->image),type_label(b.file->embedded,b.file->image));
        case sizeColumn: return number(a.file->bytes,b.file->bytes);
        case subjectColumn: return compare_label(subject(a),subject(b));
        case mailboxColumn: return compare_label(entries.mailboxes[a.store].label.c_str(),entries.mailboxes[b.store].label.c_str());
        default: return 0;
        }
    };
    sort_history(matches->indices,[&](size_t left,size_t right) {
        const auto compared = compare(entries[left],entries[right]);
        return compared ? (criteria.ascending ? compared < 0 : compared > 0) : left < right;
    },stop);
    return matches;
}

struct Dialog {
    const ui::Theme selectedTheme;
    const std::vector<fs::path> stores;
    const HistoryActions actions;
    const bool includeConnected;
    HWND window{}, names{}, ext{}, kind{}, type{}, search{}, refresh{}, hide{}, list{}, status{}, fileStatus{}, previous{}, next{};
    ui::Context theme;
    ui::ToolbarLayout toolbar;
    ui::ReportSort order;
    std::array<int,columns.size()> columnWidths = columns;
    std::shared_ptr<const Catalog> catalog = std::make_shared<Catalog>();
    std::shared_ptr<const Catalog> displayedCatalog;
    std::shared_ptr<const Matches> visible;
    GallerySessions galleries;
    Criteria activeCriteria, displayedCriteria;
    std::vector<std::optional<Entry>> pageEntries;
    struct Snapshot {
        std::shared_ptr<const Catalog> entries;
        bool final;
        std::wstring error;
        Revisions revisions;
    };
    Revisions catalogRevisions;
    struct Search {
        std::shared_ptr<const Matches> matches;
        std::wstring error;
        std::shared_ptr<const Catalog> entries;
        Criteria criteria;
        size_t page{};
        std::vector<std::optional<Entry>> files;
    };
    std::mutex mutex;
    std::optional<Snapshot> nextCatalog;
    Search nextSearch;
    WPARAM catalogRun{};
    size_t page{}, requestedPage{};
    bool indexing{}, loadingCatalog{}, filterPending{}, keepSelection{true};
    bool sourcesChanging{}, refreshAfterIndex{};
    std::wstring catalogError, filterError, statusText;
    std::jthread indexer, filter;

    HWND control(const wchar_t* windowClass,const wchar_t* text,DWORD style,int id) const {
        return CreateWindowExW(0,windowClass,text,WS_CHILD|WS_VISIBLE|style,0,0,0,0,window,
            reinterpret_cast<HMENU>(INT_PTR(id)),GetModuleHandleW(nullptr),nullptr);
    }
    void remember_columns() {
        if (!list) return;
        auto current = columnWidths;
        for (int i=0; i<static_cast<int>(current.size()); ++i)
            current[i] = std::clamp(theme.dip(ListView_GetColumnWidth(list,i)),24,10000);
        if (current == columnWidths) return;
        columnWidths = current;
        ui::write_setting_data(historySettings,historyWidthsSetting,columnWidths.data(),sizeof(columnWidths));
    }
    void remember_sort() const {
        const std::array saved{order.column,order.ascending ? 1 : 0};
        ui::write_setting_data(historySettings,historySortSetting,saved.data(),sizeof(saved));
    }
    void layout() {
        RECT area{};
        GetClientRect(window,&area);
        const auto width = theme.dip(area.right), height = theme.dip(area.bottom);
        using ui::metrics::toolbarButton;
        constexpr int hideWidth = 64;
        const int hideLeft = width - 8 - hideWidth;
        const int groupRight = hideLeft - ui::space::sm;
        const int groupRoom = groupRight - 8;
        const int searchRoom = std::max(0,groupRoom - toolbarButton -
            theme.dip(ui::ToolbarLayout::group_overhead(theme,3)));
        const int nameWidth = std::min(210,(searchRoom*210+325)/326);
        const int extensionWidth = std::min(116,searchRoom-nameWidth);
        const int filterRoom = std::max(0,groupRoom - theme.dip(ui::ToolbarLayout::group_overhead(theme,2)));
        const int kindWidth = std::min(106,(filterRoom*106+217)/218);
        const int typeWidth = std::min(112,filterRoom-kindWidth);
        toolbar.place(theme.rect(8,3,groupRight,3+toolbarButton),
            {{{names,nameWidth,{3,3,3,3}},{ext,extensionWidth,{3,3,3,3}},{search,toolbarButton}},
             {{kind,kindWidth},{type,typeWidth}},
             {{refresh,toolbarButton}}},theme.px(8),theme.px(groupRight));
        const int hideTop = 3 + static_cast<int>(toolbar.rows()-1) * ui::metrics::toolbarRow;
        ui::place(hide,theme.rect(hideLeft,hideTop,width-8,hideTop+toolbarButton));
        const auto top = static_cast<int>(toolbar.rows())*ui::metrics::toolbarRow+4;
        ui::place(list,theme.rect(8,top,width-8,std::max(top+1,height-29)));
        constexpr int pageButton = ui::metrics::compactToolbarControl;
        const int nextLeft = width - 8 - pageButton;
        const int previousLeft = nextLeft - ui::space::xs - pageButton;
        const int statusRight = previousLeft-ui::space::sm;
        const int actionWidth = std::clamp(width / 4,125,220);
        ui::place(status,theme.rect(8,height-25,statusRight-actionWidth-ui::space::sm,height-4));
        ui::place(fileStatus,theme.rect(statusRight-actionWidth,height-25,statusRight,height-4));
        ui::place(previous,theme.rect(previousLeft,height-26,previousLeft+pageButton,height-3));
        ui::place(next,theme.rect(nextLeft,height-26,width-8,height-3));
        InvalidateRect(window,nullptr,FALSE);
    }
    void appearance(UINT dpi) {
        if (!theme.update_resources(dpi,selectedTheme)) return;
        theme.apply_window_theme(window);
        for (auto item : {names,ext,kind,type,status,fileStatus}) theme.set_font(item);
        ui::style_toolbar_edit(names,theme,L"파일 이름");
        ui::style_toolbar_edit(ext,theme,L"확장자");
        (void)ui::style_tool_button(search,theme,ui::ToolIcon::search,ui::ToolLabel::iconOnly);
        (void)ui::style_tool_button(refresh,theme,ui::ToolIcon::refresh,ui::ToolLabel::iconOnly);
        (void)ui::style_tool_button(hide,theme,ui::ToolIcon::hide,ui::ToolLabel::outlined);
        (void)ui::style_tool_button(previous,theme,ui::ToolIcon::previous,ui::ToolLabel::iconOnly);
        (void)ui::style_tool_button(next,theme,ui::ToolIcon::next,ui::ToolLabel::iconOnly);
        (void)ui::style_list(theme,list);
        for (int i=0; i<static_cast<int>(columnWidths.size()); ++i)
            ListView_SetColumnWidth(list,i,theme.px(columnWidths[i]));
        theme.release_previous_fonts();
        layout();
    }
    void initialize() {
        SetDialogDpiChangeBehavior(window,DDC_DISABLE_ALL,DDC_DISABLE_ALL);
        auto savedWidths = columns;
        if (ui::read_setting_data(historySettings,historyWidthsSetting,savedWidths.data(),sizeof(savedWidths))) {
            for (size_t i=0; i<savedWidths.size(); ++i)
                if (savedWidths[i] >= 24 && savedWidths[i] <= 10000) columnWidths[i] = savedWidths[i];
        }
        names=control(WC_EDITW,L"",WS_TABSTOP|ES_AUTOHSCROLL,nameField);
        ext=control(WC_EDITW,L"",WS_TABSTOP|ES_AUTOHSCROLL,extensions);
        SendMessageW(names,EM_SETLIMITTEXT,512,0);
        SendMessageW(ext,EM_SETLIMITTEXT,256,0);
        ui::add_tooltip(names,L"파일 이름");
        ui::add_tooltip(ext,L"확장자");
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
        hide=control(WC_BUTTONW,L"숨김",WS_TABSTOP,hideHistory);
        ui::add_tooltip(search,L"파일 이름과 확장자로 검색");
        ui::add_tooltip(refresh,L"파일 이력 새로 고침");
        ui::add_tooltip(hide,L"창을 숨깁니다. 메인 창의 파일 이력 버튼으로 다시 열 수 있습니다.");
        list=control(WC_LISTVIEWW,L"파일 이력",WS_BORDER|WS_TABSTOP|LVS_REPORT|LVS_OWNERDATA|
            LVS_SINGLESEL|LVS_SHOWSELALWAYS,fileList);
        ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);
        status=control(WC_STATICW,L"",SS_CENTERIMAGE|SS_NOPREFIX|SS_ENDELLIPSIS,historyStatus);
        fileStatus=control(WC_STATICW,L"",SS_RIGHT|SS_CENTERIMAGE|SS_NOPREFIX|SS_ENDELLIPSIS,historyAttachmentStatus);
        previous=control(WC_BUTTONW,L"이전 페이지",WS_TABSTOP,previousPage);
        next=control(WC_BUTTONW,L"다음 페이지",WS_TABSTOP,nextPage);
        ui::add_tooltip(previous,L"이전 페이지");
        ui::add_tooltip(next,L"다음 페이지");
        EnableWindow(previous,FALSE);
        EnableWindow(next,FALSE);
        for (int i=0; i<std::size(titles); ++i) {
            LVCOLUMNW column{LVCF_TEXT|LVCF_WIDTH|LVCF_FMT};
            column.pszText=const_cast<wchar_t*>(titles[i]);
            column.cx=columns[i];
            column.fmt=i == 3 ? LVCFMT_RIGHT : LVCFMT_LEFT;
            SendMessageW(list,LVM_INSERTCOLUMNW,i,reinterpret_cast<LPARAM>(&column));
        }
        order.column=dateColumn;
        order.ascending=false;
        std::array<int,2> savedSort{};
        if (ui::read_setting_data(historySettings,historySortSetting,savedSort.data(),sizeof(savedSort)) &&
            savedSort[0] >= 0 && savedSort[0] < static_cast<int>(columns.size()) &&
            (savedSort[1] == 0 || savedSort[1] == 1)) {
            order.column = savedSort[0];
            order.ascending = savedSort[1] == 1;
        }
        activeCriteria.sortColumn = order.column;
        activeCriteria.ascending = order.ascending;
        order.show(list);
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
        const bool profiling = ui::profile_list_input(list,"file_history");
        ui::defer_list_keyboard_paint(list);
        refresh_catalog();
        SetFocus(profiling ? list : names);
    }
    void sources_changed() {
        sourcesChanging = true;
        if (indexer.joinable()) {
            refreshAfterIndex = true;
            indexer.request_stop();
        }
        else refresh_catalog();
    }
    void refresh_catalog() {
        if (indexer.joinable()) return;
        indexing = true;
        loadingCatalog = true;
        catalogError.clear();
        show_count();
        EnableWindow(refresh,FALSE);
        indexer=std::jthread([this,run=++catalogRun,previous=catalog,revisions=catalogRevisions](std::stop_token stop) {
            struct OnCancel {
                HWND window;
                WPARAM run;
                std::stop_token stop;
                ~OnCancel() { if (stop.stop_requested()) PostMessageW(window,catalogReady,run,TRUE); }
            } onCancel{window,run,stop};
            if (!SetThreadPriority(GetCurrentThread(),THREAD_MODE_BACKGROUND_BEGIN))
                SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
            const auto publish = [&](std::optional<Snapshot> snapshot) {
                if (stop.stop_requested()) return;
                {
                    std::lock_guard lock(mutex);
                    nextCatalog.swap(snapshot);
                }
                PostMessageW(window,catalogReady,run,FALSE);
            };
            std::wstring errors;
            std::vector<FileHistoryMailbox> mailboxes;
            try {
                mailboxes = file_history_mailboxes(stores,includeConnected,[&](std::string_view error) {
                    if (errors.empty()) errors=wide(error);
                });
            } catch (const std::exception& error) { if (errors.empty()) errors=wide(error.what()); }
            std::vector<std::unique_ptr<Store>> connections(mailboxes.size());
            std::vector<std::optional<ArchiveIdentity>> identities(mailboxes.size());
            std::vector<std::shared_ptr<const MailboxFiles>> filesByMailbox(mailboxes.size());
            std::vector<Id> dataVersions(mailboxes.size());
            Revisions loadedRevisions(mailboxes.size());
            const auto record_error = [&](const std::exception& error) {
                if (errors.empty()) errors=wide(error.what());
            };
            const auto load = [&](size_t i) {
                const auto revision = connections[i]->data_version();
                const auto catalogRevision = ready_revision(*connections[i],mailboxes[i].path,identities[i]);
                auto files = std::make_shared<MailboxFiles>();
                connections[i]->file_history_names([&](HistoryFileName file) {
                    std::replace_if(file.name.begin(),file.name.end(),[](wchar_t ch) { return ch < 32; },L' ');
                    files->push_back(std::move(file));
                },stop,mailboxes[i].excludedAccounts);
                if (stop.stop_requested()) return;
                try { sort_history(*files,newer_catalog_file,stop); }
                catch (const HistoryCancelled&) { return; }
                filesByMailbox[i] = std::move(files);
                dataVersions[i] = revision;
                loadedRevisions[i] = connections[i]->data_version() == revision ? catalogRevision : std::nullopt;
            };
            const auto current = [&](size_t i) {
                if (!filesByMailbox[i]) return false;
                const auto& store = *connections[i];
                const auto version = store.data_version();
                if (version == dataVersions[i]) return true;
                // Read and flag changes advance SQLite's data version without changing the file catalog.
                if (!loadedRevisions[i] ||
                    ready_revision(store,mailboxes[i].path,identities[i]) != loadedRevisions[i] ||
                    store.data_version() != version) return false;
                dataVersions[i] = version;
                return true;
            };
            const auto reuse = [&](size_t index) {
                const auto& mailbox = mailboxes[index];
                const auto match = std::ranges::find_if(previous->mailboxes,[&](const FileHistoryMailbox& candidate) {
                    return same_store_path(candidate.path,mailbox.path) &&
                        candidate.excludedAccounts == mailbox.excludedAccounts;
                });
                if (match == previous->mailboxes.end()) return false;
                const auto old = static_cast<size_t>(match-previous->mailboxes.begin());
                if (old >= revisions.size() || !revisions[old]) return false;
                const auto& store = *connections[index];
                const auto version = store.data_version();
                if (ready_revision(store,mailbox.path,identities[index]) != revisions[old] ||
                    store.data_version() != version) return false;
                filesByMailbox[index] = previous->filesByMailbox[old];
                dataVersions[index] = version;
                loadedRevisions[index] = revisions[old];
                return true;
            };
            for (size_t i = 0; i < mailboxes.size() && !stop.stop_requested(); ++i) {
                try {
                    identities[i] = archive_identity(mailboxes[i].path);
                    connections[i] = std::make_unique<Store>(mailboxes[i].path,true,250,Store::CacheUse::metadata,
                        Store::OpenMode::readOnly);
                    if (!reuse(i)) load(i);
                } catch (const std::exception& error) { record_error(error); }
            }
            if (stop.stop_requested()) return;
            const bool sameCatalog = previous->identities == identities && previous->filesByMailbox == filesByMailbox &&
                std::ranges::equal(previous->mailboxes,mailboxes,[](const auto& a,const auto& b) {
                    return a.path == b.path && a.label == b.label && a.excludedAccounts == b.excludedAccounts;
                });
            auto cached = sameCatalog ? previous : merge_catalog(mailboxes,identities,filesByMailbox,stop);
            publish(Snapshot{cached,false,errors,loadedRevisions});
            for (size_t i = 0; i < mailboxes.size(); ++i) {
                if (stop.stop_requested()) return;
                if (!connections[i]) continue;
                bool changed = false;
                try {
                    const bool needsScan = connections[i]->file_history_needs_scan();
                    if (store_is_read_only(mailboxes[i].path)) {
                        if (needsScan && errors.empty())
                            errors = L"읽기 전용 사서함의 파일 이력은 캐시된 항목만 표시합니다.";
                        continue;
                    }
                    if (needsScan && !stop.stop_requested()) {
                        Store writer(mailboxes[i].path,true,250);
                        writer.scan_file_history(stop,[&] { changed = true; });
                    } else if (!connections[i]->try_file_history_revision() && !stop.stop_requested()) {
                        // Older read-only archives can continue to use the general view revision.
                        try {
                            Store writer(mailboxes[i].path,true,250);
                            writer.enable_file_history_revision();
                        } catch (const std::exception&) {}
                    }
                } catch (const std::exception& error) { record_error(error); }
                if (stop.stop_requested()) return;
                try {
                    if (!changed && current(i)) continue;
                    load(i);
                    if (stop.stop_requested()) return;
                    cached = merge_catalog(mailboxes,identities,filesByMailbox,stop);
                    publish(Snapshot{cached,false,errors,loadedRevisions});
                } catch (const std::exception& error) { record_error(error); }
            }
            bool changed = false;
            for (size_t i = 0; i < connections.size() && !stop.stop_requested(); ++i) {
                try {
                    if (!connections[i] || current(i)) continue;
                    load(i);
                    changed = true;
                } catch (const std::exception& error) { record_error(error); }
            }
            Revisions complete(mailboxes.size());
            for (size_t i = 0; i < mailboxes.size() && !stop.stop_requested(); ++i) {
                if (!connections[i] || !filesByMailbox[i]) continue;
                try {
                    const auto revision = ready_revision(*connections[i],mailboxes[i].path,identities[i]);
                    if (revision && connections[i]->data_version() == dataVersions[i]) complete[i] = revision;
                } catch (const std::exception& error) { record_error(error); }
            }
            if (!stop.stop_requested())
                publish(Snapshot{changed ? merge_catalog(mailboxes,identities,filesByMailbox,stop) : cached,
                    true,errors,std::move(complete)});
        });
    }
    void apply_filter(bool resetPage = true) {
        if (resetPage) {
            KillTimer(window,criteriaTimer);
            Criteria criteria{fw3::file_search::query_text(window_text(names)),fw3::file_search::extensions(window_text(ext)),
                static_cast<int>(SendMessageW(kind,CB_GETCURSEL,0,0)),SendMessageW(type,CB_GETCURSEL,0,0) == 1,
                order.column,order.ascending};
            requestedPage = 0;
            keepSelection = true;
            activeCriteria = std::move(criteria);
        }
        if (filter.joinable()) {
            filterPending = true;
            filter.request_stop();
            show_count();
            return;
        }
        filterPending = false;
        filterError.clear();
        auto criteria = activeCriteria;
        const bool sameCatalog = displayedCatalog == catalog;
        auto reusable = sameCatalog && displayedCriteria == criteria ? visible : nullptr;
        // Only narrow an earlier result if it describes this exact catalog and all previous filters still apply.
        auto candidates = sameCatalog && !reusable && visible && !visible->all && criteria.refines(displayedCriteria)
            ? visible : nullptr;
        const auto selected = keepSelection ? selected_file() : std::nullopt;
        const auto target = reusable && selected ? page : requestedPage;
        filter=std::jthread([this,source=catalog,criteria=std::move(criteria),reusable=std::move(reusable),
                            candidates=std::move(candidates),selected,target]
                           (std::stop_token stop) mutable {
            SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
            Search result;
            result.entries = source;
            result.criteria = criteria;
            try {
                const bool unchangedResults = static_cast<bool>(reusable);
                result.matches = reusable ? std::move(reusable) : search_catalog(*source,criteria,candidates.get(),stop);
                if (stop.stop_requested()) throw HistoryCancelled{};
                const auto total = result.matches->size();
                result.page = total ? std::min(target,(total-1)/pageSize) : 0;
                if (selected && !unchangedResults) {
                    const auto mailbox = std::ranges::find_if(source->mailboxes,[&](const auto& entry) {
                        return same_store_path(entry.path,selected->mailbox);
                    });
                    if (const auto index = static_cast<size_t>(mailbox-source->mailboxes.begin());
                        index < source->identities.size() && source->identities[index] == selected->archive) {
                        for (size_t i = 0; i < total && !stop.stop_requested(); ++i) {
                            const auto item = (*source)[(*result.matches)[i]];
                            const auto& file = *item.file;
                            if (item.store == index && selected->matches(file.key.id,file.key.part,file.name,file.bytes)) {
                                result.page = i/pageSize;
                                break;
                            }
                        }
                    }
                }
                const auto start = result.page * pageSize;
                result.files.resize(std::min(pageSize,total-start));
                struct Batch { std::vector<HistoryFileKey> keys; std::vector<size_t> slots; };
                std::vector<Batch> batches(source->mailboxes.size());
                for (size_t i = 0; i < result.files.size(); ++i) {
                    const auto item = (*source)[(*result.matches)[start+i]];
                    auto& batch = batches[item.store];
                    batch.keys.push_back(item.file->key);
                    batch.slots.push_back(i);
                }
                for (size_t i = 0; i < batches.size() && !stop.stop_requested(); ++i) {
                    const auto& batch = batches[i];
                    if (batch.keys.empty()) continue;
                    try {
                        Store db(source->mailboxes[i].path,true,250,Store::CacheUse::metadata,Store::OpenMode::readOnly);
                        auto files = db.file_history_page(batch.keys,stop);
                        for (size_t j = 0; j < files.size(); ++j)
                            if (files[j]) result.files[batch.slots[j]] = Entry{i,std::move(*files[j])};
                    } catch (const std::exception& error) {
                        if (result.error.empty()) result.error = wide(error.what());
                    }
                }
            }
            catch (const HistoryCancelled&) { result.matches.reset(); }
            catch (const std::exception& error) {
                result.error=wide(error.what());
            }
            {
                std::lock_guard lock(mutex);
                nextSearch=std::move(result);
            }
            PostMessageW(window,filterReady,0,0);
        });
        show_count();
    }
    void apply_typed_filter() {
        const auto input = GetFocus();
        if (input == names || input == ext) {
            if (const auto ime = ImmGetContext(input)) {
                const bool composing = ImmGetCompositionStringW(ime,GCS_COMPSTR,nullptr,0) > 0;
                ImmReleaseContext(input,ime);
                if (composing) return;
            }
        }
        apply_filter();
    }
    void set_count(bool preservePage,int oldSelection,int newSelection) {
        const auto count = pageEntries.size();
        if (!preservePage || oldSelection != newSelection)
            ListView_SetItemState(list,-1,0,LVIS_SELECTED | LVIS_FOCUSED);
        if (ListView_GetItemCount(list) != static_cast<int>(count))
            ListView_SetItemCountEx(list,static_cast<int>(count),LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
        if (newSelection >= 0 && (!preservePage || oldSelection != newSelection)) {
            ListView_SetItemState(list,newSelection,LVIS_SELECTED | LVIS_FOCUSED,LVIS_SELECTED | LVIS_FOCUSED);
            ListView_EnsureVisible(list,newSelection,FALSE);
        } else if (count && !preservePage) ListView_EnsureVisible(list,0,FALSE);
        InvalidateRect(list,nullptr,FALSE);
        ui::set_tool_button_enabled(previous,page != 0);
        ui::set_tool_button_enabled(next,visible && page*pageSize+count < visible->size());
    }
    void show_count() {
        const auto total = visible ? visible->size() : 0;
        auto message = std::to_wstring(total) + L"개 파일";
        if (total > pageSize) {
            const auto start = page*pageSize;
            message += L" · " + std::to_wstring(start+1) + L"–" +
                       std::to_wstring(std::min(start+pageSize,total));
        }
        if (loadingCatalog) message += L" · 파일 이력을 불러오는 중입니다";
        else if (indexing) message += L" · 파일 이력을 갱신 중입니다";
        if (filter.joinable()) {
            if (activeCriteria.sortColumn != displayedCriteria.sortColumn || activeCriteria.ascending != displayedCriteria.ascending)
                message += L" · 파일 이력을 정렬 중입니다";
            else message += activeCriteria == displayedCriteria ?
                L" · 파일 목록을 불러오는 중입니다" : L" · 파일 이력을 검색 중입니다";
        }
        if (!filterError.empty()) message += L" · " + filterError;
        else if (!indexing && !catalogError.empty()) message += L" · " + catalogError;
        if (statusText == message) return;
        statusText = std::move(message);
        SetWindowTextW(status,statusText.c_str());
    }
    void turn_page(bool forward) {
        if (forward && visible && (requestedPage+1)*pageSize < visible->size()) ++requestedPage;
        else if (!forward && requestedPage) --requestedPage;
        else return;
        keepSelection = false;
        apply_filter(false);
    }
    void catalog_ready(WPARAM run,bool cancelled) {
        if (run != catalogRun || !indexer.joinable()) return;
        std::optional<Snapshot> snapshot;
        {
            std::lock_guard lock(mutex);
            snapshot.swap(nextCatalog);
        }
        if (cancelled) {
            retire_worker(indexer);
            refreshAfterIndex=false;
            refresh_catalog();
            return;
        }
        if (!snapshot) return;
        loadingCatalog = false;
        catalogRevisions=std::move(snapshot->revisions);
        bool restart = false;
        if (snapshot->final) {
            retire_worker(indexer);
            restart=std::exchange(refreshAfterIndex,false);
            if (!restart) {
                indexing=false;
                sourcesChanging=false;
                EnableWindow(refresh,TRUE);
            }
        }
        catalogError=std::move(snapshot->error);
        if (catalog != snapshot->entries) {
            catalog=std::move(snapshot->entries);
            apply_filter(false);
        } else show_count();
        if (restart) refresh_catalog();
    }
    void filter_ready() {
        retire_worker(filter);
        if (filterPending) { apply_filter(false); return; }
        Search result;
        {
            std::lock_guard lock(mutex);
            result=std::move(nextSearch);
        }
        if (result.matches) {
            const bool preservePage = displayedCatalog && page == result.page && displayedCriteria == result.criteria;
            const int oldSelection = ListView_GetNextItem(list,-1,LVNI_SELECTED);
            int newSelection = -1;
            if (const auto selected = keepSelection ? selected_file() : std::nullopt) {
                for (size_t i = 0; i < result.files.size(); ++i) {
                    const auto& candidate = result.files[i];
                    if (candidate && selected->matches(candidate->file.id,candidate->file.part,candidate->name,candidate->file.bytes) &&
                        result.entries->identities[candidate->store] == selected->archive &&
                        same_store_path(result.entries->mailboxes[candidate->store].path,selected->mailbox)) {
                        newSelection = static_cast<int>(i);
                        break;
                    }
                }
            }
            visible=std::move(result.matches);
            displayedCatalog=std::move(result.entries);
            displayedCriteria=std::move(result.criteria);
            requestedPage=page=result.page;
            pageEntries=std::move(result.files);
            set_count(preservePage,oldSelection,newSelection);
        }
        keepSelection = true;
        filterError = std::move(result.error);
        show_count();
    }
    const Entry* entry_at(int row) const {
        if (row < 0 || static_cast<size_t>(row) >= pageEntries.size()) return nullptr;
        const auto& entry = pageEntries[static_cast<size_t>(row)];
        return entry ? &*entry : nullptr;
    }
    std::optional<FileSelection> selected_file() const {
        const auto* entry = entry_at(ListView_GetNextItem(list,-1,LVNI_SELECTED));
        if (!entry || !displayedCatalog) return {};
        return FileSelection{displayedCatalog->mailboxes[entry->store].path,{entry->file.id,entry->file.part},
            entry->name,entry->file.bytes,displayedCatalog->identities[entry->store]};
    }
    void display(NMLVDISPINFOW& request) const {
        auto& item = request.item;
        if (!(item.mask&LVIF_TEXT) || !item.pszText || item.cchTextMax <= 0) return;
        const auto* entry=entry_at(item.iItem);
        std::wstring_view value;
        if (entry) {
            const auto& file=entry->file;
            switch (item.iSubItem) {
            case 0: value=entry->name; break;
            case 1: value=direction_label(file.outgoing); break;
            case 2: value=type_label(file.embedded,file.image); break;
            case 3: value=entry->size; break;
            case 4: value=entry->subject; break;
            case 5: value=entry->date; break;
            case 6: value=displayedCatalog->mailboxes[entry->store].label; break;
            }
        }
        const auto count = std::min(value.size(),static_cast<size_t>(item.cchTextMax-1));
        if (count) std::copy_n(value.data(),count,item.pszText);
        item.pszText[count] = L'\0';
    }
    bool source_is_current(const std::shared_ptr<const Catalog>& shown,size_t source) {
        if (sourcesChanging || shown != catalog) {
            SetWindowTextW(fileStatus,L"파일 이력을 갱신하는 중입니다. 잠시 후 다시 선택하세요.");
            return false;
        }
        const auto& expected = shown->identities[source];
        if (expected && archive_identity(shown->mailboxes[source].path) != expected) {
            SetWindowTextW(fileStatus,L"사서함 파일이 변경되었습니다. 갱신된 목록에서 다시 선택하세요.");
            sources_changed();
            return false;
        }
        return true;
    }
    void act(int row,HistoryAction action) {
        if (const auto* entry=entry_at(row); entry && source_is_current(displayedCatalog,entry->store)) {
            if (entry->file.image && visible && (action == HistoryAction::openFileDirectly || action == HistoryAction::openFile) &&
                galleries.open(window,displayedCatalog,visible,page*pageSize+row)) return;
            actions(window,fileStatus,displayedCatalog->mailboxes[entry->store].path,entry->file,action,
                    displayedCatalog->identities[entry->store]);
        }
    }
    void menu(const NMITEMACTIVATE& item) {
        const auto* entry=entry_at(item.iItem);
        if (!entry) return;
        // Background updates can replace the visible page while the menu is open.
        const auto shown=displayedCatalog;
        const auto results=visible;
        const auto position=page*pageSize+item.iItem;
        const auto source=entry->store;
        const auto path=shown->mailboxes[source].path;
        const auto file=entry->file;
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
        if (!action || !source_is_current(shown,source)) return;
        if (action == openFile && file.image && results && galleries.open(window,shown,results,position)) return;
        actions(window,fileStatus,path,file,action == openFile ? HistoryAction::openFile :
            action == saveFile ? HistoryAction::saveFile : HistoryAction::openMail,shown->identities[source]);
    }
};

INT_PTR CALLBACK procedure(HWND window,UINT message,WPARAM wp,LPARAM lp) {
    auto* state=reinterpret_cast<Dialog*>(GetWindowLongPtrW(window,DWLP_USER));
    if (message == WM_INITDIALOG) {
        state=reinterpret_cast<Dialog*>(lp);
        state->window=window;
        SetWindowLongPtrW(window,DWLP_USER,reinterpret_cast<LONG_PTR>(state));
        const auto module = GetModuleHandleW(nullptr);
        SendMessageW(window,WM_SETICON,ICON_BIG,reinterpret_cast<LPARAM>(LoadIconW(module,MAKEINTRESOURCEW(101))));
        SendMessageW(window,WM_SETICON,ICON_SMALL,reinterpret_cast<LPARAM>(
            LoadImageW(module,MAKEINTRESOURCEW(101),IMAGE_ICON,GetSystemMetrics(SM_CXSMICON),
                GetSystemMetrics(SM_CYSMICON),LR_SHARED)));
    }
    if (!state) return FALSE;
    try {
        switch (message) {
        case fileHistorySourcesChanged: if (state->includeConnected) state->sources_changed(); return TRUE;
        case showFileHistory:
            state->refresh_catalog();
            if (IsIconic(window)) ShowWindow(window,SW_RESTORE);
            else if (!IsWindowVisible(window)) ShowWindow(window,SW_SHOW);
            SetForegroundWindow(window);
            return TRUE;
        case WM_INITDIALOG: state->initialize(); return FALSE;
        case WM_SIZE: case ui::toolbar_rows_changed: if (state->list) state->layout(); return TRUE;
        case WM_DPICHANGED:
            state->remember_columns();
            ui::apply_dpi_rect(window,*reinterpret_cast<const RECT*>(lp));
            state->appearance(HIWORD(wp));
            return TRUE;
        case WM_TIMER:
            if (wp == criteriaTimer) { state->apply_typed_filter(); return TRUE; }
            break;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
            case nameField: case extensions:
                if (HIWORD(wp) == EN_CHANGE && state->list && !SetTimer(window,criteriaTimer,criteriaDelay,nullptr))
                    state->apply_filter();
                return TRUE;
            case IDOK: case searchFiles: state->apply_filter(); return TRUE;
            case openFile: case openMail:
                state->act(ListView_GetNextItem(state->list,-1,LVNI_SELECTED),
                    LOWORD(wp) == openMail ? HistoryAction::openMail : HistoryAction::openFile);
                return TRUE;
            case refreshFiles: state->refresh_catalog(); return TRUE;
            case hideHistory: ShowWindow(window,SW_HIDE); return TRUE;
            case previousPage: case nextPage: state->turn_page(LOWORD(wp) == nextPage); return TRUE;
            case direction: case fileType: if (HIWORD(wp) == CBN_SELCHANGE) state->apply_filter(); return TRUE;
            case IDCANCEL: DestroyWindow(window); return TRUE;
            }
            break;
        case WM_NOTIFY: {
            const auto& header=*reinterpret_cast<const NMHDR*>(lp);
            if (state->list && ui::report_column_resize(state->theme,state->list,header,
                    state->columnWidths.data(),state->columnWidths.size())) {
                ui::write_setting_data(historySettings,historyWidthsSetting,state->columnWidths.data(),sizeof(state->columnWidths));
                return FALSE;
            }
            if (header.hwndFrom == state->list) {
                if (state->order.click(state->list,header)) {
                    state->remember_sort();
                    state->apply_filter();
                    return TRUE;
                }
                if (header.code == LVN_GETDISPINFOW) state->display(*reinterpret_cast<NMLVDISPINFOW*>(lp));
                if (header.code == NM_DBLCLK)
                    state->act(reinterpret_cast<const NMITEMACTIVATE*>(lp)->iItem,HistoryAction::openFileDirectly);
                if (header.code == NM_RCLICK) state->menu(*reinterpret_cast<NMITEMACTIVATE*>(lp));
            }
            break;
        }
        case galleryFailed:
            SetWindowTextW(state->fileStatus,L"ImageView에 이미지 목록을 전달하지 못했습니다.");
            return TRUE;
        case catalogReady: state->catalog_ready(wp,lp != FALSE); return TRUE;
        case filterReady: state->filter_ready(); return TRUE;
        case WM_CLOSE: DestroyWindow(window); return TRUE;
        case WM_DESTROY: state->remember_columns(); return FALSE;
        case WM_NCDESTROY:
            RemovePropW(window,fileHistoryWindowProperty);
            SetWindowLongPtrW(window,DWLP_USER,0);
            state->indexer.request_stop();
            state->filter.request_stop();
            PostQuitMessage(0);
            return FALSE;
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

void run_file_history(ui::Theme theme,std::vector<fs::path> stores,HistoryActions actions,bool includeConnected) {
    struct Template { DLGTEMPLATE dialog; WORD menu{},windowClass{}; wchar_t title[6]; };
    alignas(DWORD) Template setup{{WS_POPUP|WS_CAPTION|WS_SYSMENU|WS_THICKFRAME|WS_CLIPCHILDREN|DS_CENTER,
        0,0,0,0,500,250},0,0,L"파일 이력"};
    Dialog state{theme,std::move(stores),std::move(actions),includeConnected};
    const auto window = CreateDialogIndirectParamW(GetModuleHandleW(nullptr),&setup.dialog,nullptr,procedure,
        reinterpret_cast<LPARAM>(&state));
    if (!window) throw std::runtime_error("파일 이력 창을 열 수 없습니다.");
    if (!SetPropW(window,fileHistoryWindowProperty,window)) {
        DestroyWindow(window);
        throw std::runtime_error("파일 이력 창을 등록할 수 없습니다.");
    }
    ShowWindow(window,SW_SHOW);
    MSG message{};
    while (IsWindow(window) && GetMessageW(&message,nullptr,0,0) > 0) {
        const ui::ListInputPumpSample profile(message);
        if (message.hwnd == state.list && message.message == WM_KEYDOWN && message.wParam == VK_RETURN) {
            SendMessageW(window,WM_COMMAND,(GetKeyState(VK_CONTROL) & 0x8000) ? openMail : openFile,0);
            continue;
        }
        if (IsDialogMessageW(window,&message)) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (IsWindow(window)) DestroyWindow(window);
}
}
