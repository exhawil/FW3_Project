#include "index.hpp"
#include "file_icons.hpp"
#include "panels.hpp"
#include "open_files.hpp"
#include "resource.h"
#include "Fw3Ui.hpp"
#include "Fw3Data.hpp"
#include "Fw3Tabs.hpp"
#include "preview.hpp"
#include <commctrl.h>
#include <shellapi.h>
#undef ShellExecute
#include <shlobj.h>
#include <exdisp.h>
#include <shldisp.h>
#include <shlguid.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <optional>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#pragma comment(lib, "oleaut32.lib")

using Microsoft::WRL::ComPtr;
namespace {
namespace ui = fw3::ui;
constexpr UINT doneMessage = WM_APP + 1;
constexpr UINT iconsMessage = WM_APP + 2;
constexpr UINT selectionMessage = WM_APP + 3;
constexpr UINT_PTR searchTimer = 1;
constexpr int buttonRowHeight = ui::metrics::toolbarRow;
constexpr int toolInset = (buttonRowHeight - ui::metrics::toolbarButton) / 2;
constexpr int toolBottom = toolInset + ui::metrics::toolbarButton;
constexpr int driveWidth = ui::metrics::toolbarButton + 2 * ui::space::sm;
constexpr int toolLeft = ui::space::lg + driveWidth + ui::space::xs;
constexpr unsigned fieldGroup = 3;
constexpr int minimumFieldWidth = 76, maximumFieldWidth = 10000;
constexpr int filterButtonWidth = 80;
constexpr const wchar_t* fieldWidthSettings[]{L"SearchFieldWidth", L"ExtensionFieldWidth"};
constexpr int minimumResultText = 10, maximumResultText = 24, resultTextStep = 2;
constexpr wchar_t defaultFolder[] = L"C:\\";
enum { chooseId = 101, recursiveId, refreshId, openId, listId, statusId, treeId,
    searchId, filterId, optionsId, focusSearchId, extensionId, openFilesId, previewId, fileModeId, driveId,
    smallerTextId, largerTextId, tabsId, newTabId, closeTabId, nextTabId, previousTabId };
constexpr const wchar_t* headers[] = {L"이름", L"확장자", L"크기", L"위치", L"생성 날짜", L"수정 날짜"};
constexpr const wchar_t* treeHeaders[] = {L"폴더", L"전체 크기", L"선택 폴더 대비"};
constexpr wchar_t settingsKey[] = L"FW3 Search";
constexpr wchar_t themeValueName[] = L"Theme";
constexpr wchar_t exclusionsSetting[] = L"ExcludedFolders";

std::vector<std::wstring> readExclusions() {
    DWORD size = 0;
    if (!fw3::data::read(settingsKey, exclusionsSetting, nullptr, size) ||
        size % sizeof(wchar_t) || size > 1024 * 1024) return {};
    std::wstring text(size / sizeof(wchar_t), L'\0');
    if (!fw3::data::read(settingsKey, exclusionsSetting, text.data(), size)) return {};
    text.resize(size / sizeof(wchar_t));
    std::vector<std::wstring> paths;
    for (size_t pos = 0; pos < text.size();) {
        const auto end = text.find(L'\0', pos);
        if (end == text.npos) break;
        if (end > pos) paths.push_back(text.substr(pos, end - pos));
        pos = end + 1;
    }
    return paths;
}

bool putFileClipboard(HWND owner, const std::vector<wchar_t>& paths, DWORD effect) {
    const UINT effectFormat = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
    if (!effectFormat || paths.size() > (SIZE_MAX - sizeof(DROPFILES)) / sizeof(wchar_t)) return false;
    using GlobalMemory = std::unique_ptr<std::remove_pointer_t<HGLOBAL>, decltype(&GlobalFree)>;
    GlobalMemory files(GlobalAlloc(GMEM_MOVEABLE, sizeof(DROPFILES) + paths.size() * sizeof(wchar_t)), GlobalFree);
    GlobalMemory preferred(GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD)), GlobalFree);
    if (!files || !preferred) return false;
    auto* header = static_cast<DROPFILES*>(GlobalLock(files.get()));
    if (!header) return false;
    *header = {sizeof(DROPFILES), {}, FALSE, TRUE};
    std::memcpy(header + 1, paths.data(), paths.size() * sizeof(wchar_t));
    GlobalUnlock(files.get());
    auto* operation = static_cast<DWORD*>(GlobalLock(preferred.get()));
    if (!operation) return false;
    *operation = effect;
    GlobalUnlock(preferred.get());
    if (!OpenClipboard(owner)) return false;
    bool transferred = false;
    if (EmptyClipboard() && SetClipboardData(effectFormat, preferred.get())) {
        preferred.release();
        if (SetClipboardData(CF_HDROP, files.get())) {
            files.release();
            transferred = true;
        } else EmptyClipboard();
    }
    CloseClipboard();
    return transferred;
}

bool executeFromDesktop(const wchar_t* path) {
    ComPtr<IShellWindows> windows;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&windows))))
        return false;
    VARIANT desktop{}, empty{};
    desktop.vt = VT_I4;
    desktop.lVal = CSIDL_DESKTOP;
    long handle{};
    ComPtr<IDispatch> window;
    if (windows->FindWindowSW(&desktop, &empty, SWC_DESKTOP, &handle, SWFO_NEEDDISPATCH, &window) != S_OK ||
        !window) return false;
    ComPtr<IServiceProvider> provider;
    ComPtr<IShellBrowser> browser;
    ComPtr<IShellView> view;
    ComPtr<IDispatch> automation, application;
    ComPtr<IShellFolderViewDual> folder;
    ComPtr<IShellDispatch2> shell;
    if (FAILED(window.As(&provider)) ||
        FAILED(provider->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser))) ||
        FAILED(browser->QueryActiveShellView(&view)) ||
        FAILED(view->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARGS(&automation))) ||
        FAILED(automation.As(&folder)) || FAILED(folder->get_Application(&application)) ||
        FAILED(application.As(&shell))) return false;
    const auto file = SysAllocString(path);
    if (!file) return false;
    VARIANT show{};
    show.vt = VT_I4;
    show.lVal = SW_SHOWNORMAL;
    const auto result = shell->ShellExecute(file, empty, empty, empty, show);
    SysFreeString(file);
    return SUCCEEDED(result);
}

ui::Theme loadTheme() noexcept {
    return ui::read_setting(settingsKey, themeValueName, 0) == 1 ? ui::Theme::dark : ui::Theme::light;
}

constexpr bool ViewOptions::* viewFlags[]{&ViewOptions::lines, &ViewOptions::stripes,
    &ViewOptions::guides, &ViewOptions::bars, &ViewOptions::sizeColors, &ViewOptions::compactSize};

DWORD viewBits(const ViewOptions& options) {
    DWORD bits = 0;
    for (unsigned i = 0; i < std::size(viewFlags); ++i)
        if (options.*viewFlags[i]) bits |= 1u << i;
    return bits;
}

struct StoredFilter {
    DWORD kind, dateField, period;
    SYSTEMTIME from, to;
    wchar_t minimum[25], maximum[25];
};

void saveFilter(const wchar_t* name, const FilterSettings& filter) {
    StoredFilter value{};
    value.kind = static_cast<DWORD>(filter.kind);
    value.dateField = static_cast<DWORD>(filter.dateField);
    value.period = static_cast<DWORD>(filter.period);
    if (filter.from) value.from = *filter.from;
    if (filter.to) value.to = *filter.to;
    wcsncpy_s(value.minimum, filter.minimum.c_str(), _TRUNCATE);
    wcsncpy_s(value.maximum, filter.maximum.c_str(), _TRUNCATE);
    ui::write_setting_data(settingsKey, name, &value, sizeof(value));
}

FilterSettings loadFilter(const wchar_t* name) {
    StoredFilter value{};
    if (!ui::read_setting_data(settingsKey, name, &value, sizeof(value)) ||
        value.kind > static_cast<DWORD>(ntfs::ItemKind::Folders) ||
        value.dateField > static_cast<DWORD>(ntfs::DateField::Created) ||
        value.period > static_cast<DWORD>(DatePeriod::Custom)) return {};
    FilterSettings result;
    result.kind = static_cast<ntfs::ItemKind>(value.kind);
    result.dateField = static_cast<ntfs::DateField>(value.dateField);
    result.period = static_cast<DatePeriod>(value.period);
    FILETIME date{};
    if (SystemTimeToFileTime(&value.from, &date)) result.from = value.from;
    if (SystemTimeToFileTime(&value.to, &date)) result.to = value.to;
    value.minimum[24] = value.maximum[24] = 0;
    result.minimum = value.minimum;
    result.maximum = value.maximum;
    return result;
}

struct SortOrder {
    int column;
    bool descending;
    bool operator==(const SortOrder&) const = default;
};

struct Job {
    size_t version;
    std::wstring path;
    int column;
    bool recursive, descending, refresh, treeMode;
    ntfs::Filter filter;
    std::vector<std::wstring> excluded;
};
struct Result {
    size_t version;
    std::shared_ptr<const ntfs::Listing> listing;
    std::wstring error;
    double milliseconds = 0;
    std::shared_ptr<const ntfs::TreeOrder> treeOrder;
    bool filtered = false;
    bool live = false;
    std::vector<int> liveRows;
};

class Worker {
    HWND window;
    std::mutex lock;
    std::condition_variable_any ready;
    std::optional<Job> pending;
    std::optional<Result> result;
    std::stop_source cancel;
    bool building = false;
    std::jthread thread;

    void run(std::stop_token shutdown) {
        std::shared_ptr<const ntfs::Index> index;
        std::optional<ntfs::CacheCheckpoint> cacheCheckpoint;
        std::optional<ntfs::CacheCheckpoint> journalCursor;
        std::optional<Job> activeJob;
        std::shared_ptr<const ntfs::Listing> displayedListing;
        int64_t diskCheckpoint = 0;
        std::wstring volume;
        std::optional<Job> previousJob;
        std::shared_ptr<const ntfs::Listing> previousListing;
        std::shared_ptr<const ntfs::Listing> baseListing;
        std::wstring basePath;
        bool baseRecursive = false;
        std::optional<SortOrder> baseOrder;
        std::shared_ptr<const ntfs::FolderTree> cachedTree;
        std::optional<ntfs::Folder> folder;
        std::vector<std::wstring> viewExclusions;
        auto nextPoll = std::chrono::steady_clock::now();
        const auto resetViews = [&] {
            previousListing.reset();
            previousJob.reset();
            cachedTree.reset();
            baseListing.reset();
            baseOrder.reset();
        };
        while (!shutdown.stop_requested()) {
            std::unique_lock guard(lock);
            const auto waiting = [&] { return pending.has_value(); };
            if (activeJob && journalCursor) ready.wait_until(guard, shutdown, nextPoll, waiting);
            else ready.wait(guard, shutdown, waiting);
            if (shutdown.stop_requested()) break;
            const bool live = !pending;
            auto job = live ? *activeJob : std::move(*pending);
            pending.reset();
            cancel = std::stop_source{};
            const auto stop = cancel.get_token();
            guard.unlock();

            Result output{job.version};
            output.filtered = job.filter.active();
            output.live = live;
            const auto start = std::chrono::steady_clock::now();
            nextPoll = start + std::chrono::milliseconds(900);
            try {
                if (viewExclusions != job.excluded) {
                    viewExclusions = job.excluded;
                    resetViews();
                }
                if (live) {
                    auto update = ntfs::pollIndex(volume, index, *journalCursor, stop);
                    if (update.cursor) journalCursor = std::move(update.cursor);
                    if (update.journalLost) job.refresh = true;
                    else if (!update.index) continue;
                    else {
                        index = update.index;
                        resetViews();
                        if (journalCursor->nextUsn - diskCheckpoint >= 8 * 1024 * 1024 && !journalCursor->file.empty())
                            cacheCheckpoint = journalCursor;
                        if (update.topologyChanged) folder = ntfs::identify(job.path);
                        if (!job.treeMode && !update.rebuildView && displayedListing) {
                            output.listing = std::make_shared<ntfs::Listing>(ntfs::updateListing(*displayedListing,
                                update, *folder, job.recursive, job.filter, job.column, job.descending, job.excluded, stop));
                        }
                    }
                }
                if (!folder || folder->displayPath != job.path || job.refresh)
                    folder = ntfs::identify(job.path);
                if (!index || folder->volume != volume || job.refresh) {
                    resetViews();
                    cacheCheckpoint.reset();
                    journalCursor.reset();
                    index.reset();
                    { std::lock_guard state(lock); building = true; }
                    const auto directory = fw3::data::directory(settingsKey);
                    const auto cacheFile = directory.empty() ? std::filesystem::path{} : directory / L"Index" /
                        (folder->volume.substr(folder->volume.find_last_of(L'\\') + 1) + L".bin");
                    auto loaded = ntfs::readCachedIndex(folder->volume, cacheFile, job.refresh, stop);
                    index = std::move(loaded.index);
                    cacheCheckpoint = std::move(loaded.checkpoint);
                    journalCursor = std::move(loaded.cursor);
                    diskCheckpoint = journalCursor ? journalCursor->nextUsn : 0;
                    volume = folder->volume;
                    {
                        std::lock_guard state(lock);
                        building = false;
                        if (pending) continue;
                    }
                }
                if (job.treeMode) {
                    if (!cachedTree || cachedTree->rootPath != job.path) {
                        cachedTree.reset();
                        cachedTree = std::make_shared<ntfs::FolderTree>(ntfs::collectTree(index, *folder, stop, job.excluded));
                    }
                    output.treeOrder = std::make_shared<ntfs::TreeOrder>(
                        ntfs::orderTree(cachedTree, job.column, job.descending, stop, job.filter));
                } else if (!output.listing) {
                    if (!baseListing || basePath != job.path || baseRecursive != job.recursive) {
                        baseListing.reset();
                        baseOrder.reset();
                        baseListing = std::make_shared<ntfs::Listing>(
                            ntfs::collect(index, *folder, job.recursive, stop, job.excluded));
                        basePath = job.path;
                        baseRecursive = job.recursive;
                    }
                    const SortOrder order{job.column, job.descending};
                    const auto applyOrder = [&](ntfs::Listing& listing, std::optional<SortOrder> current) {
                        if (current == order) return;
                        if (current && current->column == order.column)
                            ntfs::reverseSort(listing, order.column, stop);
                        else ntfs::sort(listing, order.column, order.descending, stop);
                    };
                    if (!output.filtered) {
                        if (baseOrder != order) {
                            auto listing = *baseListing;
                            applyOrder(listing, baseOrder);
                            baseListing = std::make_shared<ntfs::Listing>(std::move(listing));
                            baseOrder = order;
                        }
                        output.listing = baseListing;
                    } else {
                        const bool sameScope = previousJob && previousJob->path == job.path &&
                            previousJob->recursive == job.recursive;
                        const bool sameFilter = sameScope && previousJob->filter == job.filter;
                        const auto previousOrder = sameScope ?
                            std::optional<SortOrder>{{previousJob->column, previousJob->descending}} : std::nullopt;
                        if (sameFilter && previousOrder == order) {
                            output.listing = previousListing;
                        } else {
                            const bool narrows = sameScope && job.filter.narrows(previousJob->filter) &&
                                previousListing->rows.size() < baseListing->rows.size();
                            auto listing = sameFilter ? *previousListing :
                                ntfs::filterListing(narrows ? *previousListing : *baseListing, job.filter, stop);
                            applyOrder(listing, sameFilter || narrows ? previousOrder : baseOrder);
                            output.listing = std::make_shared<ntfs::Listing>(std::move(listing));
                        }
                        previousListing = output.listing;
                        previousJob = job;
                    }
                }
                if (live && output.listing) {
                    output.liveRows.assign(index->entries.size(), -1);
                    for (size_t i = 0; i < output.listing->rows.size(); ++i) {
                        if ((i & 8191) == 0 && stop.stop_requested()) throw ntfs::Cancelled{};
                        output.liveRows[output.listing->rows[i].entry] = static_cast<int>(i);
                    }
                }
            } catch (const ntfs::Cancelled&) {
                std::lock_guard state(lock);
                building = false;
                continue;
            } catch (const ntfs::Error& error) {
                output.error = error.text;
            } catch (const std::bad_alloc&) {
                output.error = L"이 볼륨을 인덱싱할 메모리가 부족합니다.";
            } catch (...) {
                output.error = L"목록을 만드는 중 오류가 발생했습니다.";
            }
            output.milliseconds = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - start).count();
            guard.lock();
            building = false;
            if (stop.stop_requested()) continue;
            job.refresh = false;
            if (output.listing || output.treeOrder) activeJob = job;
            else activeJob.reset();
            displayedListing = output.listing;
            nextPoll = std::chrono::steady_clock::now() + std::chrono::milliseconds(job.treeMode ? 1700 : 900);
            result = std::move(output);
            guard.unlock();
            PostMessageW(window, doneMessage, 0, 0);
            if (cacheCheckpoint && index && !stop.stop_requested()) {
                try {
                    const bool saved = ntfs::saveIndexCache(*index, *cacheCheckpoint, stop);
                    if (saved) diskCheckpoint = cacheCheckpoint->nextUsn;
                    if (saved || !stop.stop_requested())
                        cacheCheckpoint.reset();
                } catch (...) { cacheCheckpoint.reset(); }
            }
        }
    }
public:
    explicit Worker(HWND owner) : window(owner), thread([this](std::stop_token stop) { run(stop); }) {}
    ~Worker() {
        thread.request_stop();
        std::lock_guard guard(lock);
        cancel.request_stop();
    }
    void submit(Job job, bool cancelActive) {
        std::lock_guard guard(lock);
        if (cancelActive || !building) cancel.request_stop();
        if (pending && pending->path == job.path) job.refresh |= pending->refresh;
        pending = std::move(job);
        ready.notify_one();
    }
    std::optional<Result> take() {
        std::lock_guard guard(lock);
        return std::exchange(result, {});
    }
};

std::wstring grouped(uint64_t number) {
    auto text = std::to_wstring(number);
    for (int i = static_cast<int>(text.size()) - 3; i > 0; i -= 3) text.insert(i, 1, L',');
    return text;
}
unsigned sizeUnit(uint64_t bytes) {
    unsigned unit = 0;
    for (; bytes >= 1000; bytes /= 1000) ++unit;
    return unit;
}
std::wstring formatSize(uint64_t bytes, bool compact) {
    if (bytes < 1000) return grouped(bytes) + L" B";
    constexpr const wchar_t* units[] = {L"B", L"KB", L"MB", L"GB", L"TB", L"PB", L"EB"};
    const auto unit = sizeUnit(bytes);
    double scaled = static_cast<double>(bytes);
    for (unsigned i = 0; i < unit; ++i) scaled /= 1000;
    wchar_t human[64]{};
    swprintf_s(human, L"%.2f %s", scaled, units[unit]);
    if (compact) return human;
    return grouped(bytes) + L" B (" + human + L")";
}
std::wstring totalSize(const ntfs::FileTotal& total, bool compact) {
    auto label = formatSize(total.totalBytes, compact);
    if (total.sizeOverflow) label += L" 이상";
    if (total.unknownFileSizes)
        label += L"  ·  크기 미확인 " + grouped(total.unknownFileSizes) + L"개";
    return label;
}
std::wstring listingStatus(const ntfs::Listing& listing, bool filtered, bool compact) {
    return (filtered ? L"검색 결과 " : L"") + grouped(listing.rows.size()) +
        L"개 항목  ·  파일 크기 합계 " + totalSize(listing.total, compact) + L"  ·  ";
}
std::wstring treeStatus(const ntfs::TreeOrder& order, bool compact) {
    if (order.tree->nodes.empty()) return L"0개 폴더  ·  ";
    return grouped(order.matches) + (order.filter.active() ? L"개 일치 폴더" : L"개 폴더") +
        L"  ·  선택 폴더 전체 크기 " + totalSize(order.tree->nodes[0].total, compact) + L"  ·  ";
}
std::wstring date(uint64_t value) {
    FILETIME ft{static_cast<DWORD>(value), static_cast<DWORD>(value >> 32)};
    SYSTEMTIME utc{}, local{};
    if (!value || !FileTimeToSystemTime(&ft, &utc) ||
        !SystemTimeToTzSpecificLocalTimeEx(nullptr, &utc, &local)) return L"";
    wchar_t text[32]{};
    swprintf_s(text, L"%04u-%02u-%02u %02u:%02u:%02u", unsigned(local.wYear), unsigned(local.wMonth),
        unsigned(local.wDay), unsigned(local.wHour), unsigned(local.wMinute), unsigned(local.wSecond));
    return text;
}

class App {
    HWND window = nullptr, choose = nullptr, recursive = nullptr, refresh = nullptr, open = nullptr;
    HWND list = nullptr, status = nullptr, fileMode = nullptr, treeToggle = nullptr, newTabButton = nullptr;
    HWND search = nullptr, extension = nullptr, filterButton = nullptr, optionsButton = nullptr, openFiles = nullptr;
    HWND previewButton = nullptr, driveButton = nullptr;
    HWND smallerText = nullptr, largerText = nullptr;
    ui::Context appearance, resultAppearance;
    ui::ToolbarLayout toolbarLayout;
    ui::Tabs tabs;
    struct SearchTab {
        std::wstring path, fileQuery, folderQuery, extension;
        FilterSettings files, folders;
        bool treeMode = false, recursive = true;
    };
    std::vector<SearchTab> searchTabs;
    int activeTab = 0;
    ui::PreviewPane previewPane;
    std::unique_ptr<preview::Loader> previewLoader;
    std::filesystem::path previewPath;
    SIZE previewSize{};
    bool showPreview = false;
    std::unique_ptr<FileIcons> icons;
    std::unique_ptr<Worker> worker;
    std::shared_ptr<const ntfs::Listing> listing;
    std::shared_ptr<const ntfs::TreeOrder> treeOrder;
    std::vector<uint8_t> expanded;
    std::vector<uint32_t> visibleNodes;
    std::wstring path;
    std::wstring fileQuery, folderQuery;
    size_t version = 0;
    bool treeMode = false, listingFiltered = false, suppressSearch = false;
    bool selectionPending = false;
    int toolbarBottom = buttonRowHeight;
    double lastMilliseconds = 0;
    int indentStep = 16;
    int resultTextSize = ui::metrics::bodyText;
    std::vector<std::wstring> excludedFolders;
    int preferredFieldWidths[2]{}, displayedFieldWidths[2]{}, fieldBudget = 0;
    struct FieldResize { unsigned field; int startX, startWidth, originalWidth; };
    std::optional<FieldResize> fieldResize;
    ViewOptions viewOptions;
    FilterSettings filterSettings, treeFilterSettings;
    SortOrder fileSort{0, false}, treeSort{1, true};
    int fileWidths[ARRAYSIZE(headers)] = {230, 83, 110, 275, 155, 155};
    int treeWidths[ARRAYSIZE(treeHeaders)] = {420, 235, 168};

    void loadPreferences() {
        excludedFolders = readExclusions();
        viewOptions.theme = loadTheme();
        const auto bits = ui::read_setting(settingsKey, L"ViewOptions", viewBits(viewOptions));
        for (unsigned i = 0; i < std::size(viewFlags); ++i)
            viewOptions.*viewFlags[i] = (bits & (1u << i)) != 0;
        filterSettings = loadFilter(L"FileFilter");
        treeFilterSettings = loadFilter(L"TreeFilter");
        treeMode = ui::read_setting(settingsKey, L"TreeMode", 0) != 0;
        resultTextSize = static_cast<int>(std::clamp(ui::read_setting(settingsKey, L"ResultTextSize",
            ui::metrics::bodyText), DWORD{minimumResultText}, DWORD{maximumResultText}));
        for (unsigned i = 0; i < std::size(fieldWidthSettings); ++i) {
            const auto width = ui::read_setting(settingsKey, fieldWidthSettings[i], 0);
            if (width >= minimumFieldWidth && width <= maximumFieldWidth)
                preferredFieldWidths[i] = static_cast<int>(width);
        }
        for (const bool tree : {false, true}) {
            auto& sort = tree ? treeSort : fileSort;
            const DWORD stored = ui::read_setting(settingsKey, tree ? L"TreeSort" : L"FileSort",
                                                    sort.column | (sort.descending ? 0x100 : 0));
            const auto column = stored & 0xff;
            if (column < (tree ? 2u : std::size(headers))) sort = {static_cast<int>(column), (stored & 0x100) != 0};
            int loaded[std::size(headers)]{};
            auto* widths = tree ? treeWidths : fileWidths;
            const size_t count = tree ? std::size(treeWidths) : std::size(fileWidths);
            if (ui::read_setting_data(settingsKey, tree ? L"TreeWidths" : L"FileWidths",
                                      loaded, static_cast<DWORD>(count * sizeof(int))))
                for (size_t i = 0; i < count; ++i) if (loaded[i] >= 24 && loaded[i] <= 10000) widths[i] = loaded[i];
        }
    }
    void saveWidths() const {
        if (treeMode) ui::write_setting_data(settingsKey, L"TreeWidths", treeWidths, sizeof(treeWidths));
        else ui::write_setting_data(settingsKey, L"FileWidths", fileWidths, sizeof(fileWidths));
    }

    int scale(int dip) const { return appearance.px(dip); }
    HWND control(const wchar_t* type, const wchar_t* label, DWORD style, int id = 0, DWORD exStyle = 0) const {
        return CreateWindowExW(exStyle, type, label, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0,
            window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    }
    void placeToolbarGroups(int right) {
        const int margin = scale(ui::space::lg);
        const int available = scale(right) - margin - scale(filterButtonWidth) -
            ui::ToolbarLayout::group_overhead(appearance, treeMode ? 2 : 3) - (treeMode ? 0 : 1);
        fieldBudget = appearance.dip(available);
        if (scale(fieldBudget) > available) --fieldBudget;
        fieldBudget = std::max(fieldBudget, treeMode ? minimumFieldWidth : 2 * minimumFieldWidth);

        const int defaultExtension = treeMode ? 0 : std::clamp(right - 245, 90, 132);
        displayedFieldWidths[0] = preferredFieldWidths[0] ? preferredFieldWidths[0] :
            std::clamp(right - defaultExtension - 132, 92, 165);
        displayedFieldWidths[1] = treeMode ? 0 :
            (preferredFieldWidths[1] ? preferredFieldWidths[1] : defaultExtension);
        if (displayedFieldWidths[0] + displayedFieldWidths[1] > fieldBudget) {
            const unsigned smaller = displayedFieldWidths[0] <= displayedFieldWidths[1] ? 0 : 1;
            displayedFieldWidths[smaller] = std::min(displayedFieldWidths[smaller], fieldBudget / 2);
            displayedFieldWidths[1 - smaller] = fieldBudget - displayedFieldWidths[smaller];
        }

        constexpr int grip = ui::metrics::toolbarFieldResizeGrip;
        toolbarLayout.place(appearance.rect(toolLeft + 64, toolInset, right - 70, toolBottom),
                            {{{recursive, 122}, {previewButton, 96}}, {{fileMode, 68}, {treeToggle, 68}},
                             {{openFiles, 82}},
                             {{search, displayedFieldWidths[0], {28, 5, grip, 5}},
                              {extension, displayedFieldWidths[1], {7, 5, grip, 5}}, {filterButton, filterButtonWidth}},
                             {{smallerText, ui::metrics::toolbarButton}, {largerText, ui::metrics::toolbarButton}}},
                            margin, scale(right));
    }
    void layout(bool placeToolbar = true) {
        RECT bounds{};
        GetClientRect(window, &bounds);
        const int margin = scale(ui::space::lg);
        const int width = (std::max)(0L, bounds.right - 2 * margin);
        if (placeToolbar) {
            const int right = appearance.dip(bounds.right) - ui::space::lg;
            ui::place(driveButton, appearance.rect(ui::space::lg, toolInset, toolLeft - ui::space::xs, toolBottom));
            ui::place(choose, appearance.rect(toolLeft, toolInset, toolLeft + 28, toolBottom));
            ui::place(open, appearance.rect(toolLeft + 32, toolInset, toolLeft + 60, toolBottom));
            ui::place(refresh, appearance.rect(right - 66, toolInset, right - 38, toolBottom));
            ui::place(optionsButton, appearance.rect(right - 34, toolInset, right, toolBottom));
            placeToolbarGroups(right);
        }
        const int nextToolbarBottom = buttonRowHeight * static_cast<int>(toolbarLayout.rows());
        if (!placeToolbar && nextToolbarBottom == toolbarBottom) return;
        const int gap = scale(8);
        toolbarBottom = nextToolbarBottom;
        const int tabTop = toolbarBottom + ui::space::xs;
        const int tabBottom = tabTop + ui::tab_strip_height;
        const int addWidth = ui::metrics::toolbarButton;
        const int right = appearance.dip(bounds.right) - ui::space::lg;
        ui::place(tabs.window(), appearance.rect(ui::space::lg, tabTop,
                  right - addWidth - ui::space::xs, tabBottom));
        ui::place(newTabButton, appearance.rect(right - addWidth, tabTop, right, tabTop + addWidth));
        const int resultTop = tabBottom + ui::space::xs;
        const int top = scale(resultTop);
        const auto height = std::max(0L, bounds.bottom - scale(resultTop + 27));
        const int listWidth = showPreview ? (std::max)(0, width - gap) * 58 / 100 : width;
        MoveWindow(list, margin, top, listWidth, height, TRUE);
        if (showPreview && previewPane.window()) {
            previewSize = {std::max(1, width - listWidth - gap), height};
            MoveWindow(previewPane.window(), margin + listWidth + gap, top, previewSize.cx, previewSize.cy, TRUE);
        }
        MoveWindow(status, margin, (std::max)(0L, bounds.bottom - scale(22)), width, scale(18), TRUE);
    }
    RECT fieldGrip(unsigned field) const {
        return ui::toolbar_field_resize_grip(appearance, toolbarLayout.item(fieldGroup, field));
    }
    std::optional<unsigned> fieldGripAt(POINT point) const {
        for (unsigned field = 0; field < std::size(fieldWidthSettings); ++field) {
            const auto grip = fieldGrip(field);
            if (PtInRect(&grip, point)) return field;
        }
        return std::nullopt;
    }
    void setFieldWidth(unsigned field, int width) {
        if (preferredFieldWidths[field] == width) return;
        preferredFieldWidths[field] = width;
        RECT bounds{};
        GetClientRect(window, &bounds);
        placeToolbarGroups(appearance.dip(bounds.right) - ui::space::lg);
        layout(false);
    }
    void moveFieldResize(int x) {
        const auto resize = *fieldResize;
        const int limit = std::min(maximumFieldWidth, fieldBudget - displayedFieldWidths[1 - resize.field]);
        const int width = std::clamp(resize.startWidth + appearance.dip(x - resize.startX),
                                     minimumFieldWidth, limit);
        if (width != displayedFieldWidths[resize.field])
            setFieldWidth(resize.field, width);
    }
    void finishFieldResize(bool save) {
        const auto resize = *std::exchange(fieldResize, std::nullopt);
        if (GetCapture() == window) ReleaseCapture();
        if (!save) setFieldWidth(resize.field, resize.originalWidth);
        else if (preferredFieldWidths[resize.field] != resize.originalWidth)
            ui::write_setting(settingsKey, fieldWidthSettings[resize.field], preferredFieldWidths[resize.field]);
    }
    bool applyAppearance(UINT dpi) {
        if (!applyResultAppearance(dpi, resultTextSize) || !appearance.update_resources(dpi, viewOptions.theme))
            return false;
        appearance.apply_window_theme(window);
        for (auto control : {choose, recursive, refresh, open, fileMode, treeToggle, search, extension, filterButton,
            optionsButton, openFiles, previewButton, driveButton, smallerText, largerText, newTabButton})
            appearance.set_font(control);
        tabs.appearance();
        appearance.set_font(status, ui::Type::caption);
        previewPane.refresh();
        appearance.release_previous_fonts();
        RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
        return true;
    }
    bool applyResultAppearance(UINT dpi, int textSize) {
        if (!resultAppearance.update_resources(dpi, viewOptions.theme, textSize)) return false;
        (void)ui::style_list(resultAppearance, list);
        resultAppearance.release_previous_fonts();
        return true;
    }
    void updateTextButtons() const {
        ui::set_tool_button_enabled(smallerText, resultTextSize > minimumResultText);
        ui::set_tool_button_enabled(largerText, resultTextSize < maximumResultText);
    }
    void changeResultText(int step) {
        const int size = std::clamp(resultTextSize + step, minimumResultText, maximumResultText);
        if (size == resultTextSize || !applyResultAppearance(appearance.dpi(), size)) return;
        resultTextSize = size;
        updateTextButtons();
        ui::write_setting(settingsKey, L"ResultTextSize", size);
    }
    int columnCount() const { return treeMode ? (viewOptions.bars ? 3 : 2) : ARRAYSIZE(headers); }
    int* columnWidths() { return treeMode ? treeWidths : fileWidths; }
    SortOrder& activeSort() { return treeMode ? treeSort : fileSort; }
    void configureColumns() {
        auto header = ListView_GetHeader(list);
        for (int i = Header_GetItemCount(header) - 1; i >= 0; --i) ListView_DeleteColumn(list, i);
        const auto titles = treeMode ? treeHeaders : headers;
        for (int i = 0; i < columnCount(); ++i) {
            LVCOLUMNW field{};
            field.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
            field.pszText = const_cast<PWSTR>(titles[i]);
            field.cx = scale(columnWidths()[i]);
            field.fmt = (treeMode ? i > 0 : i == ntfs::sizeColumn) ? LVCFMT_RIGHT : LVCFMT_LEFT;
            ListView_InsertColumn(list, i, &field);
        }
        arrows();
    }
    void arrows() {
        auto header = ListView_GetHeader(list);
        const auto order = activeSort();
        for (int i = 0; i < columnCount(); ++i) {
            HDITEMW item{};
            item.mask = HDI_FORMAT;
            Header_GetItem(header, i, &item);
            item.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
            if (i == order.column) item.fmt |= order.descending ? HDF_SORTDOWN : HDF_SORTUP;
            Header_SetItem(header, i, &item);
        }
    }
    void clear() {
        ListView_SetItemCount(list, 0);
        listing.reset();
        treeOrder.reset();
        visibleNodes.clear();
        expanded.clear();
        scheduleSelection();
    }
    static std::wstring inputText(HWND control) {
        std::wstring text(static_cast<size_t>(GetWindowTextLengthW(control)) + 1, L'\0');
        text.resize(GetWindowTextW(control, text.data(), static_cast<int>(text.size())));
        return text;
    }
    ntfs::Filter currentFilter() const {
        return compileFilter(inputText(search), treeMode ? treeFilterSettings : filterSettings,
            treeMode ? std::wstring{} : inputText(extension));
    }
    void scheduleSearch() {
        if (suppressSearch || path.empty()) return;
        ++version;
        if (SetTimer(window, searchTimer, 75, nullptr))
            SetWindowTextW(status, L"검색 중…");
        else load(false, false, true);
    }
    void load(bool clearRows, bool rebuild, bool searching = false, bool cancelActive = false) {
        KillTimer(window, searchTimer);
        if (path.empty()) return;
        if (clearRows) clear();
        if (searching) SetWindowTextW(status, L"검색 중…");
        else if (listing) SetWindowTextW(status,
            (listingStatus(*listing, listingFiltered, viewOptions.compactSize) + L"정렬 중…").c_str());
        else if (treeOrder) SetWindowTextW(status, (treeStatus(*treeOrder, viewOptions.compactSize) + L"정렬 중…").c_str());
        else if (treeMode) SetWindowTextW(status, L"폴더 트리와 전체 크기를 계산하는 중…");
        else SetWindowTextW(status, L"NTFS 인덱스에서 목록을 준비하는 중…");
        const auto order = activeSort();
        worker->submit({++version, path, order.column, Button_GetCheck(recursive) == BST_CHECKED,
            order.descending, rebuild, treeMode, currentFilter(), excludedFolders}, rebuild || cancelActive);
    }
    void rebuildVisible() {
        visibleNodes.clear();
        const auto& nodes = treeOrder->tree->nodes;
        for (uint32_t node = treeOrder->matches ? 0 : UINT32_MAX; node != UINT32_MAX;) {
            visibleNodes.push_back(node);
            if (expanded[node] && treeOrder->firstVisibleChild[node] != UINT32_MAX) {
                node = treeOrder->firstVisibleChild[node];
                continue;
            }
            // The sibling traversal uses each node's slot in the sorted child list.
            while (node && treeOrder->nextSibling[node] == UINT32_MAX) node = nodes[node].parent;
            if (!node) break;
            node = treeOrder->nextSibling[node];
        }
        ListView_SetItemCountEx(list, static_cast<int>(visibleNodes.size()), LVSICF_NOSCROLL);
        InvalidateRect(list, nullptr, FALSE);
    }
    void receive() {
        auto output = worker->take();
        if (!output || output->version != version) return;
        if (!output->listing && !output->treeOrder) {
            clear();
            SetWindowTextW(status, output->error.c_str());
            return;
        }
        const auto oldListing = output->live ? listing : nullptr;
        const auto oldTree = output->live ? treeOrder : nullptr;
        std::vector<uint32_t> oldVisible;
        std::vector<int> oldSelection;
        std::unordered_set<uint64_t> oldExpanded;
        int oldTop = -1, oldFocus = -1, oldMark = -1;
        if (oldListing || oldTree) {
            oldTop = ListView_GetTopIndex(list);
            oldFocus = ListView_GetNextItem(list, -1, LVNI_FOCUSED);
            oldMark = ListView_GetSelectionMark(list);
            for (int row = -1; (row = ListView_GetNextItem(list, row, LVNI_SELECTED)) >= 0;)
                oldSelection.push_back(row);
            if (oldTree) {
                for (uint32_t node = 0; node < expanded.size(); ++node)
                    if (expanded[node]) oldExpanded.insert(treeRecord(*oldTree, node));
                oldVisible = std::move(visibleNodes);
            }
            SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        }
        ListView_SetItemState(list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_SetSelectionMark(list, -1);
        if (output->treeOrder) {
            if (!treeOrder || treeOrder->tree != output->treeOrder->tree ||
                treeOrder->filter != output->treeOrder->filter) {
                if (!output->treeOrder->filter.active()) {
                    expanded.assign(output->treeOrder->tree->nodes.size(), 0);
                    if (!expanded.empty()) expanded[0] = 1;
                } else expanded = output->treeOrder->searchExpanded;
                if (oldTree) {
                    for (uint32_t node = 0; node < expanded.size(); ++node)
                        if (oldExpanded.contains(treeRecord(*output->treeOrder, node))) expanded[node] = 1;
                }
            }
            treeOrder = std::move(output->treeOrder);
            rebuildVisible();
        } else {
            listing = std::move(output->listing);
            listingFiltered = output->filtered;
            ListView_SetItemCountEx(list, static_cast<int>(listing->rows.size()), output->live ? LVSICF_NOSCROLL : 0);
        }
        if (oldListing || oldTree) {
            std::unordered_map<uint64_t, int> treeRows;
            if (oldTree && treeOrder) {
                treeRows.reserve(visibleNodes.size());
                for (size_t row = 0; row < visibleNodes.size(); ++row)
                    treeRows.emplace(treeRecord(*treeOrder, visibleNodes[row]), static_cast<int>(row));
            }
            const auto find = [&](int previous) -> int {
                if (previous < 0) return -1;
                if (oldTree && static_cast<size_t>(previous) < oldVisible.size()) {
                    const auto found = treeRows.find(treeRecord(*oldTree, oldVisible[previous]));
                    return found == treeRows.end() ? -1 : found->second;
                }
                if (!oldListing || !listing || static_cast<size_t>(previous) >= oldListing->rows.size()) return -1;
                const auto& entry = oldListing->index->entries[oldListing->rows[previous].entry];
                const auto record = entry.record & ntfs::recordMask;
                if (record >= listing->index->records.size()) return -1;
                const auto firstOldLink = oldListing->index->records[record];
                const bool singleOldLink = firstOldLink != UINT32_MAX &&
                    oldListing->index->entries[firstOldLink].sameRecord == UINT32_MAX;
                int fallback = -1, candidates = 0;
                for (auto slot = listing->index->records[record]; slot != UINT32_MAX;
                     slot = listing->index->entries[slot].sameRecord) {
                    const auto& candidate = listing->index->entries[slot];
                    const int row = output->liveRows[slot];
                    if (row < 0 || candidate.record != entry.record) continue;
                    if (candidate.parent == entry.parent && candidate.name == entry.name) return row;
                    ++candidates;
                    fallback = row;
                }
                return singleOldLink && candidates == 1 ? fallback : -1;
            };
            for (const auto row : oldSelection)
                if (const int next = find(row); next >= 0) ListView_SetItemState(list, next, LVIS_SELECTED, LVIS_SELECTED);
            if (const int focus = find(oldFocus); focus >= 0) ListView_SetItemState(list, focus, LVIS_FOCUSED, LVIS_FOCUSED);
            ListView_SetSelectionMark(list, find(oldMark));
            int top = -1;
            for (int offset = 0; oldTop >= 0 && offset < 8 && top < 0; ++offset) top = find(oldTop + offset);
            if (top < 0) top = std::max(0, std::min(oldTop, ListView_GetItemCount(list) - 1));
            RECT row{};
            if (ListView_GetItemRect(list, 0, &row, LVIR_BOUNDS)) {
                const auto scroll = int64_t(top - ListView_GetTopIndex(list)) * (row.bottom - row.top);
                ListView_Scroll(list, 0, static_cast<int>(std::clamp(scroll, int64_t{INT_MIN}, int64_t{INT_MAX})));
            }
            SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        } else if (ListView_GetItemCount(list)) ListView_EnsureVisible(list, 0, FALSE);
        InvalidateRect(list, nullptr, FALSE);
        scheduleSelection();
        arrows();
        lastMilliseconds = output->milliseconds;
        updateStatus();
    }
    static uint64_t treeRecord(const ntfs::TreeOrder& tree, uint32_t node) {
        return node ? tree.tree->index->entries[tree.tree->nodes[node].entry].record : tree.tree->rootRecord;
    }
    void updateStatus() {
        if (!listing && !treeOrder) return;
        wchar_t elapsed[48]{};
        swprintf_s(elapsed, L"%.0f ms", lastMilliseconds);
        const auto message = (treeOrder ? treeStatus(*treeOrder, viewOptions.compactSize) :
            listingStatus(*listing, listingFiltered, viewOptions.compactSize)) + elapsed;
        SetWindowTextW(status, message.c_str());
    }
    wchar_t currentDrive() const {
        std::wstring_view root = path;
        if (root.starts_with(L"\\\\?\\")) root.remove_prefix(4);
        if (root.size() < 2 || root[1] != L':') return 0;
        const auto letter = root[0];
        return letter >= L'a' && letter <= L'z' ? wchar_t(letter - L'a' + L'A') : letter;
    }
    void chooseDrive() {
        const auto menu = CreatePopupMenu();
        if (!menu) return;
        const DWORD drives = GetLogicalDrives();
        const auto current = currentDrive();
        DWORD previousErrorMode{};
        const bool errorModeChanged = SetThreadErrorMode(GetThreadErrorMode() | SEM_FAILCRITICALERRORS,
                                                        &previousErrorMode) != FALSE;
        for (UINT index = 0; index < 26; ++index) {
            if (!(drives & (1u << index))) continue;
            const auto letter = static_cast<wchar_t>(L'A' + index);
            const wchar_t root[]{letter, L':', L'\\', L'\0'};
            const auto type = GetDriveTypeW(root);
            if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE) continue;
            wchar_t label[MAX_PATH + 1]{}, fileSystem[32]{};
            if (!GetVolumeInformationW(root, label, ARRAYSIZE(label), nullptr, nullptr, nullptr,
                                       fileSystem, ARRAYSIZE(fileSystem)) || _wcsicmp(fileSystem, L"NTFS") != 0)
                continue;
            std::wstring caption{letter, L':'};
            caption += L" · ";
            for (const wchar_t* name = *label ? label : type == DRIVE_REMOVABLE ? L"이동식 디스크" : L"로컬 디스크";
                 *name; ++name) {
                if (*name == L'&') caption += L'&';
                caption += *name;
            }
            AppendMenuW(menu, MF_STRING | (letter == current ? MF_CHECKED : MF_UNCHECKED), index + 1,
                        caption.c_str());
        }
        if (errorModeChanged) SetThreadErrorMode(previousErrorMode, nullptr);
        if (GetMenuItemCount(menu) == 0)
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"로컬 NTFS 드라이브 없음");
        RECT anchor{};
        GetWindowRect(driveButton, &anchor);
        const auto selected = ui::track_popup_menu(appearance, menu, TPM_NONOTIFY, anchor.left, anchor.bottom,
                                                   window, {}, driveButton);
        DestroyMenu(menu);
        if (selected)
            openFolder({static_cast<wchar_t>(L'A' + selected - 1), L':', L'\\'});
    }
    void chooseFolder() {
        ComPtr<IFileOpenDialog> dialog;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&dialog)))) return;
        FILEOPENDIALOGOPTIONS options{};
        if (FAILED(dialog->GetOptions(&options)) || FAILED(dialog->SetOptions(options |
            FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_DONTADDTORECENT))) return;
        dialog->SetTitle(L"목록을 표시할 폴더 선택");
        if (!path.empty()) {
            ComPtr<IShellItem> current;
            if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&current))))
                dialog->SetFolder(current.Get());
        }
        if (FAILED(dialog->Show(window))) return;
        ComPtr<IShellItem> selected;
        PWSTR name = nullptr;
        if (FAILED(dialog->GetResult(&selected)) || FAILED(selected->GetDisplayName(SIGDN_FILESYSPATH, &name))) return;
        std::wstring folder{name};
        CoTaskMemFree(name);
        openFolder(std::move(folder));
    }
    struct LocatedItem { std::filesystem::path path; bool directory = true; };
    LocatedItem itemAt(int row) const {
        if (row < 0) return {};
        if (treeOrder && static_cast<size_t>(row) < visibleNodes.size())
            return {treeOrder->tree->fullPath(visibleNodes[row]), true};
        if (listing && static_cast<size_t>(row) < listing->rows.size()) {
            const auto item = listing->rows[row];
            const auto& entry = listing->index->entries[item.entry];
            return {std::filesystem::path((*listing->locations)[item.location]) / entry.name, entry.directory};
        }
        return {};
    }
    int primarySelection() const {
        const int focused = ListView_GetNextItem(list, -1, LVNI_FOCUSED);
        if (focused >= 0 && ListView_GetItemState(list, focused, LVIS_SELECTED)) return focused;
        return ListView_GetNextItem(list, -1, LVNI_SELECTED);
    }
    void showInExplorer(const LocatedItem& item) const {
        if (item.path.empty()) return;
        bool success = false;
        if (item.directory) {
            success = reinterpret_cast<INT_PTR>(ShellExecuteW(window, L"explore", item.path.c_str(),
                nullptr, nullptr, SW_SHOWNORMAL)) > 32;
        } else {
            PIDLIST_ABSOLUTE id = nullptr;
            if (SUCCEEDED(SHParseDisplayName(item.path.c_str(), nullptr, &id, 0, nullptr))) {
                success = SUCCEEDED(SHOpenFolderAndSelectItems(id, 0, nullptr, 0));
                CoTaskMemFree(id);
            }
        }
        if (!success) MessageBoxW(window, L"선택 항목을 탐색기에서 열 수 없습니다. F5로 목록을 갱신하세요.",
            L"탐색기", MB_OK | MB_ICONWARNING);
    }
    void transferSelection(DWORD effect) {
        if (!ListView_GetSelectedCount(list)) return;
        try {
            std::vector<wchar_t> paths;
            unsigned count = 0;
            for (int row = -1; (row = ListView_GetNextItem(list, row, LVNI_SELECTED)) >= 0;) {
                auto item = itemAt(row);
                if (item.path.empty()) break;
                if (!item.path.is_absolute()) {
                    std::error_code error;
                    item.path = std::filesystem::absolute(item.path, error);
                    if (error) break;
                }
                const auto& text = item.path.native();
                paths.insert(paths.end(), text.c_str(), text.c_str() + text.size() + 1);
                ++count;
            }
            if (count == ListView_GetSelectedCount(list)) {
                paths.push_back(L'\0');
                if (putFileClipboard(window, paths, effect)) {
                    const auto message = std::to_wstring(count) +
                        (effect == DROPEFFECT_MOVE ? L"개 항목을 잘라냈습니다." : L"개 항목을 복사했습니다.");
                    SetWindowTextW(status, message.c_str());
                    return;
                }
            }
        } catch (const std::bad_alloc&) {}
        SetWindowTextW(status, L"선택 항목을 클립보드에 담을 수 없습니다.");
    }
    void showResultMenu(LPARAM location) {
        POINT screen{GET_X_LPARAM(location), GET_Y_LPARAM(location)};
        int row = -1;
        if (screen.x == -1 && screen.y == -1) {
            row = primarySelection();
            RECT bounds{};
            if (row < 0 || !ListView_GetItemRect(list, row, &bounds, LVIR_LABEL)) return;
            screen = {bounds.left, bounds.bottom};
            ClientToScreen(list, &screen);
        } else {
            LVHITTESTINFO hit{};
            hit.pt = screen;
            ScreenToClient(list, &hit.pt);
            row = ListView_SubItemHitTest(list, &hit);
            if (row < 0) return;
            if (!ListView_GetItemState(list, row, LVIS_SELECTED)) selectRow(row);
        }
        const auto item = itemAt(row);
        if (item.path.empty()) return;
        const auto menu = CreatePopupMenu();
        if (!menu) return;
        enum { runItem = 1, revealItem, copyItems, cutItems };
        AppendMenuW(menu, MF_STRING, runItem, L"실행");
        AppendMenuW(menu, MF_STRING, revealItem, L"폴더 열기");
        AppendMenuW(menu, MF_STRING, copyItems, L"복사\tCtrl+C");
        AppendMenuW(menu, MF_STRING, cutItems, L"잘라내기\tCtrl+X");
        using ui::ToolIcon;
        const auto command = ui::track_popup_menu(appearance, menu, TPM_RIGHTBUTTON | TPM_NONOTIFY, screen.x, screen.y, window,
            {{runItem, ToolIcon::play}, {revealItem, ToolIcon::folder}, {copyItems, ToolIcon::clipboard}, {cutItems, ToolIcon::scissors}});
        DestroyMenu(menu);
        switch (command) {
        case runItem: {
            std::error_code error;
            const auto fullPath = std::filesystem::absolute(item.path, error);
            if (error || !executeFromDesktop(fullPath.c_str()))
                SetWindowTextW(status, L"선택 항목을 실행할 수 없습니다.");
            break;
        }
        case revealItem: showInExplorer(item); break;
        case copyItems: transferSelection(DROPEFFECT_COPY); break;
        case cutItems: transferSelection(DROPEFFECT_MOVE); break;
        }
    }
    const ntfs::TreeNode* treeNode(int row) const {
        if (!treeOrder || row < 0 || static_cast<size_t>(row) >= visibleNodes.size()) return nullptr;
        return &treeOrder->tree->nodes[visibleNodes[row]];
    }
    bool hasVisibleChildren(int row) const {
        return treeNode(row) && treeOrder->firstVisibleChild[visibleNodes[row]] != UINT32_MAX;
    }
    std::filesystem::path selectedPreviewPath(int row) const {
        if (treeMode) return {};
        auto item = itemAt(row);
        return item.directory ? std::filesystem::path{} : std::move(item.path);
    }
    void updateSelection() {
        selectionPending = false;
        const int row = primarySelection();
        const bool wanted = row != -1;
        if (wanted != (IsWindowEnabled(open) != FALSE)) EnableWindow(open, wanted);
        if (!showPreview) return;
        auto selected = selectedPreviewPath(row);
        if (selected.empty()) {
            previewLoader->cancel();
            previewPath.clear();
            previewPane.message(L"미리 볼 파일을 선택하세요.");
        } else if (previewPath != selected) {
            previewPath = std::move(selected);
            previewPane.message(L"미리 보기 불러오는 중…");
            try { previewLoader->select(previewPath, previewSize); }
            catch (...) {
                previewPath.clear();
                previewPane.message(L"미리 보기를 시작할 수 없습니다.");
            }
        }
    }
    void togglePreview(bool save = true) {
        showPreview = Button_GetCheck(previewButton) == BST_CHECKED;
        if (showPreview) {
            if (!previewPane.window() && !previewPane.create(window, appearance, settingsKey)) {
                showPreview = false;
                Button_SetCheck(previewButton, BST_UNCHECKED);
                return;
            }
            if (!previewLoader) previewLoader = std::make_unique<preview::Loader>(window);
        } else {
            if (previewLoader) previewLoader->cancel();
            previewPath.clear();
            previewPane.message(L"");
        }
        if (previewPane.window()) ShowWindow(previewPane.window(), showPreview ? SW_SHOWNA : SW_HIDE);
        if (save) ui::write_setting(settingsKey, L"ShowPreview", showPreview);
        layout();
        updateSelection();
        InvalidateRect(window, nullptr, TRUE);
    }
    void applyPreview() {
        if (!showPreview || !previewLoader) return;
        if (previewPath != selectedPreviewPath(primarySelection())) return;
        auto result = previewLoader->take();
        if (!result) return;
        if (result->error) previewPane.message(result->error);
        else if (result->archive) previewPane.archive(std::move(result->entries), result->total);
        else previewPane.image(result->image);
    }
    void scheduleSelection() {
        if (!selectionPending) {
            selectionPending = PostMessageW(window, selectionMessage, 0, 0) != FALSE;
            if (!selectionPending) updateSelection();
        }
    }
    void updateImageIndent() {
        int height = 0;
        if (!ImageList_GetIconSize(ListView_GetImageList(list, LVSIL_SMALL), &indentStep, &height)) indentStep = scale(16);
        indentStep = std::max(1, indentStep);
    }
    int treeIndent(const ntfs::TreeNode& node) const {
        const auto available = std::max(0, ListView_GetColumnWidth(list, 0) - scale(118));
        return std::min(static_cast<int>(node.depth), available / indentStep);
    }
    double sizeShare(const ntfs::TreeNode& node) const {
        const auto& root = treeOrder->tree->nodes[0].total;
        if (!root.totalBytes || root.sizeOverflow) return -1;
        return static_cast<double>(node.total.totalBytes) / static_cast<double>(root.totalBytes);
    }
    void drawTreeRow(HDC dc, int row, const ntfs::TreeNode& node) const {
        RECT band{}, client{};
        if (!ListView_GetItemRect(list, row, &band, LVIR_BOUNDS)) return;
        GetClientRect(list, &client);
        const auto& c = appearance.colors();
        const auto stroke = appearance.px(1);
        if (viewOptions.lines)
            ui::fill(dc, {client.left, band.bottom - stroke, client.right, band.bottom}, c.line);
        const int levels = viewOptions.guides ? treeIndent(node) : 0;
        RECT icon{};
        if (levels && ListView_GetItemRect(list, row, &icon, LVIR_ICON)) {
            const auto color = c.border;
            const int middle = (band.top + band.bottom) / 2;
            const int edge = icon.left - scale(2);
            auto id = visibleNodes[row];
            for (int i = 0; i < levels; ++i) {
                const int x = icon.left - indentStep / 2 - i * indentStep;
                const bool sibling = treeOrder->nextSibling[id] != UINT32_MAX;
                if (i == 0 || sibling)
                    ui::fill(dc, {x, band.top, x + stroke, sibling ? band.bottom : middle + stroke}, color);
                if (i == 0) ui::fill(dc, {x, middle, edge, middle + stroke}, color);
                id = treeOrder->tree->nodes[id].parent;
            }
        }
        RECT ratio{};
        if (viewOptions.bars && ListView_GetSubItemRect(list, row, 2, LVIR_BOUNDS, &ratio)) {
            const auto share = sizeShare(node);
            const int left = ratio.left + scale(9), right = ratio.right - scale(65);
            if (share >= 0 && right > left) {
                const int middle = (ratio.top + ratio.bottom) / 2;
                const int half = std::max(1, scale(2));
                ui::fill(dc, {left, middle - half, right, middle + half}, c.line);
                if (share > 0) ui::fill(dc, {left, middle - half,
                    left + std::max(1, static_cast<int>((right - left) * share)), middle + half}, c.accent);
            }
        }
    }
    void colorSizeCell(NMLVCUSTOMDRAW& draw, int row, const ntfs::TreeNode* node) const {
        if (appearance.high_contrast() || !viewOptions.sizeColors) return;
        if (node ? draw.iSubItem != 1 :
            (draw.iSubItem != ntfs::sizeColumn && draw.iSubItem != ntfs::locationColumn)) return;
        uint64_t bytes;
        if (node) bytes = node->total.totalBytes;
        else {
            if (!listing || row < 0 || static_cast<size_t>(row) >= listing->rows.size()) return;
            const auto& entry = listing->index->entries[listing->rows[row].entry];
            if (entry.directory) return;
            bytes = listing->index->metadata[entry.record & ntfs::recordMask].size;
            if (bytes == UINT64_MAX) return;
        }
        constexpr COLORREF palette[] = {RGB(78, 89, 94), RGB(173, 60, 0), RGB(0, 72, 211),
            RGB(0, 115, 44), RGB(130, 35, 158), RGB(130, 35, 158), RGB(130, 35, 158)};
        constexpr COLORREF darkPalette[] = {RGB(178, 191, 213), RGB(255, 181, 133), RGB(168, 191, 255),
            RGB(142, 221, 202), RGB(221, 178, 255), RGB(221, 178, 255), RGB(221, 178, 255)};
        draw.clrText = (viewOptions.theme == ui::Theme::dark ? darkPalette : palette)[sizeUnit(bytes)];
    }
    LRESULT customDraw(NMLVCUSTOMDRAW& draw) {
        const auto stage = draw.nmcd.dwDrawStage;
        if (stage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
        const int row = static_cast<int>(draw.nmcd.dwItemSpec);
        const auto* node = treeNode(row);
        if (stage == CDDS_ITEMPOSTPAINT && node) {
            drawTreeRow(draw.nmcd.hdc, row, *node);
            return CDRF_DODEFAULT;
        }
        const auto& palette = appearance.colors();
        const bool selected = (ListView_GetItemState(list, row, LVIS_SELECTED) & LVIS_SELECTED) != 0;
        if (!selected && node && viewOptions.stripes && !appearance.high_contrast() && (row & 1))
            draw.clrTextBk = palette.subtle;
        if (stage == CDDS_ITEMPREPAINT) {
            return CDRF_NOTIFYSUBITEMDRAW | (node ? CDRF_NOTIFYPOSTPAINT : 0);
        }
        if (stage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
            if (!selected) {
                draw.clrText = palette.text;
                colorSizeCell(draw, row, node);
            }
            return CDRF_NEWFONT;
        }
        return CDRF_DODEFAULT;
    }
    void selectRow(int row) const {
        ListView_SetItemState(list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_SetItemState(list, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_SetSelectionMark(list, row);
        ListView_EnsureVisible(list, row, FALSE);
    }
    bool toggleBranch(int row) {
        if (!hasVisibleChildren(row)) return false;
        auto& state = expanded[visibleNodes[row]];
        state = !state;
        rebuildVisible();
        selectRow(row);
        return true;
    }
    bool caretHit(const NMITEMACTIVATE& click) const {
        if (!hasVisibleChildren(click.iItem) || click.iSubItem != 0) return false;
        RECT label{};
        if (!ListView_GetItemRect(list, click.iItem, &label, LVIR_LABEL)) return false;
        return click.ptAction.x >= label.left && click.ptAction.x < label.left + scale(20);
    }
    void displayTree(LVITEMW& cell, const ntfs::TreeNode& node) {
        const auto id = visibleNodes[cell.iItem];
        const auto& name = treeOrder->tree->name(id);
        if (cell.mask & LVIF_IMAGE) cell.iImage = icons ? icons->forEntry(name, true) : I_IMAGENONE;
        if (cell.mask & LVIF_INDENT) {
            cell.iIndent = treeIndent(node);
        }
        if (!(cell.mask & LVIF_TEXT) || !cell.pszText || cell.cchTextMax < 1) return;
        std::wstring value;
        if (cell.iSubItem == 0) {
            value = hasVisibleChildren(cell.iItem) ? (expanded[id] ? L"▾  " : L"▸  ") : L"    ";
            value += name;
        } else if (cell.iSubItem == 1) value = totalSize(node.total, viewOptions.compactSize);
        else if (cell.iSubItem == 2 && viewOptions.bars) {
            const auto share = sizeShare(node);
            if (share >= 0) {
                wchar_t percent[32]{};
                swprintf_s(percent, L"%.1f%%", share * 100);
                value = share > 0 && share < 0.0005 ? L"<0.1%" : percent;
            }
        }
        lstrcpynW(cell.pszText, value.c_str(), cell.cchTextMax);
    }
    void display(NMLVDISPINFOW& info) {
        auto& cell = info.item;
        if (const auto* node = treeNode(cell.iItem)) { displayTree(cell, *node); return; }
        if (!listing || cell.iItem < 0 || static_cast<size_t>(cell.iItem) >= listing->rows.size()) return;
        if (cell.mask & LVIF_INDENT) cell.iIndent = 0;
        const auto row = listing->rows[cell.iItem];
        const auto& entry = listing->index->entries[row.entry];
        const auto& meta = listing->index->metadata[entry.record & ntfs::recordMask];
        if (cell.mask & LVIF_IMAGE) cell.iImage = icons ? icons->forEntry(entry.name, entry.directory) : I_IMAGENONE;
        if (!(cell.mask & LVIF_TEXT) || !cell.pszText || cell.cchTextMax < 1) return;
        std::wstring formatted;
        const wchar_t* text = L"";
        switch (cell.iSubItem) {
        case ntfs::nameColumn: text = entry.name.c_str(); break;
        case ntfs::extensionColumn:
            if (!entry.directory) formatted = ntfs::extensionOf(entry.name);
            text = formatted.c_str();
            break;
        case ntfs::sizeColumn:
            if (!entry.directory && meta.size != UINT64_MAX) formatted = formatSize(meta.size, viewOptions.compactSize);
            text = formatted.c_str();
            break;
        case ntfs::locationColumn: text = (*listing->locations)[row.location].c_str(); break;
        case ntfs::createdColumn: formatted = date(meta.created); text = formatted.c_str(); break;
        case ntfs::modifiedColumn: formatted = date(meta.modified); text = formatted.c_str(); break;
        }
        lstrcpynW(cell.pszText, text, cell.cchTextMax);
    }
    LRESULT notifications(NMHDR* notice) {
        if (notice->hwndFrom == tabs.window()) {
            if (notice->code == TCN_SELCHANGE) activateTab(tabs.selected());
            if (notice->code == ui::tab_close_requested)
                closeTab(reinterpret_cast<const ui::TabCloseNotification*>(notice)->index);
            return 0;
        }
        if (notice->hwndFrom == ListView_GetHeader(list) && notice->code == HDN_ENDTRACKW) {
            const auto& change = *reinterpret_cast<const NMHEADERW*>(notice);
            if (change.iItem >= 0 && change.iItem < columnCount() && change.pitem && (change.pitem->mask & HDI_WIDTH)) {
                columnWidths()[change.iItem] = std::max(24, appearance.dip(change.pitem->cxy));
                saveWidths();
            }
            return 0;
        }
        if (notice->hwndFrom != list) return 0;
        switch (notice->code) {
        case NM_CUSTOMDRAW: return customDraw(*reinterpret_cast<NMLVCUSTOMDRAW*>(notice));
        case LVN_GETDISPINFOW:
            display(*reinterpret_cast<NMLVDISPINFOW*>(notice));
            break;
        case LVN_COLUMNCLICK: {
            int selected = reinterpret_cast<NMLISTVIEW*>(notice)->iSubItem;
            if (selected < 0 || selected >= columnCount()) break;
            if (treeMode && selected == 2) selected = 1;
            auto& order = activeSort();
            if (selected == order.column) order.descending = !order.descending;
            else { order.column = selected; order.descending = treeMode && selected == 1; }
            ui::write_setting(settingsKey, treeMode ? L"TreeSort" : L"FileSort",
                              order.column | (order.descending ? 0x100 : 0));
            if (path.empty()) arrows();
            load(false, false);
            break;
        }
        case NM_CLICK: {
            const auto& click = *reinterpret_cast<NMITEMACTIVATE*>(notice);
            if (!(click.uKeyFlags & (LVKF_SHIFT | LVKF_CONTROL)) && caretHit(click)) toggleBranch(click.iItem);
            break;
        }
        case NM_DBLCLK: {
            const auto& click = *reinterpret_cast<NMITEMACTIVATE*>(notice);
            if (!(click.uKeyFlags & (LVKF_SHIFT | LVKF_CONTROL)) &&
                !caretHit(click) && !toggleBranch(click.iItem)) showInExplorer(itemAt(click.iItem));
            break;
        }
        case LVN_KEYDOWN:
            if (reinterpret_cast<NMLVKEYDOWN*>(notice)->wVKey == VK_RETURN)
                showInExplorer(itemAt(primarySelection()));
            break;
        case LVN_ITEMCHANGED:
        case LVN_ODSTATECHANGED:
            scheduleSelection();
            break;
        }
        return 0;
    }
    void applyViewMode(bool tree) {
        if (treeMode == tree) return;
        for (int i = 0; i < columnCount(); ++i)
            columnWidths()[i] = appearance.dip(ListView_GetColumnWidth(list, i));
        saveWidths();
        treeMode = tree;
        icons->updateDpi(appearance.dpi(), treeMode);
        updateImageIndent();
        configureColumns();
        layout();
    }
    void syncSearchControls() {
        Button_SetCheck(treeToggle, treeMode ? BST_CHECKED : BST_UNCHECKED);
        Button_SetCheck(fileMode, treeMode ? BST_UNCHECKED : BST_CHECKED);
        EnableWindow(recursive, !treeMode);
        suppressSearch = true;
        SetWindowTextW(search, (treeMode ? folderQuery : fileQuery).c_str());
        Edit_SetCueBannerTextFocused(search, (treeMode ? L"폴더 이름·경로 검색" : L"이름·경로 검색"), TRUE);
        suppressSearch = false;
        ShowWindow(extension, treeMode ? SW_HIDE : SW_SHOWNA);
        EnableWindow(extension, filterSettings.kind != ntfs::ItemKind::Folders);
        updateFilterButton();
        InvalidateRect(window, nullptr, TRUE);
    }
    void changeMode(bool tree) {
        if (treeMode == tree) return;
        (treeMode ? folderQuery : fileQuery) = inputText(search);
        clear();
        applyViewMode(tree);
        syncSearchControls();
        ui::write_setting(settingsKey, L"TreeMode", treeMode);
        load(false, false);
    }
    void rememberTab() {
        (treeMode ? folderQuery : fileQuery) = inputText(search);
        searchTabs[activeTab] = {path, fileQuery, folderQuery, inputText(extension),
            filterSettings, treeFilterSettings, treeMode, Button_GetCheck(recursive) == BST_CHECKED};
    }
    void activateTab(int index) {
        if (index < 0 || index >= static_cast<int>(searchTabs.size()) || index == activeTab) return;
        if (fieldResize) finishFieldResize(false);
        if (activeTab >= 0) rememberTab();
        const auto previousDrive = currentDrive();
        clear();
        activeTab = index;
        tabs.select(index);
        const auto& tab = searchTabs[index];
        path = tab.path;
        fileQuery = tab.fileQuery;
        folderQuery = tab.folderQuery;
        filterSettings = tab.files;
        treeFilterSettings = tab.folders;
        suppressSearch = true;
        SetWindowTextW(extension, tab.extension.c_str());
        suppressSearch = false;
        Button_SetCheck(recursive, tab.recursive ? BST_CHECKED : BST_UNCHECKED);
        applyViewMode(tab.treeMode);
        syncSearchControls();
        updateDriveButton();
        load(false, false, false, previousDrive && previousDrive != currentDrive());
    }
    void createTab() {
        const int index = static_cast<int>(searchTabs.size());
        SearchTab tab;
        tab.path = path.empty() ? defaultFolder : path;
        tab.treeMode = treeMode;
        tab.recursive = Button_GetCheck(recursive) == BST_CHECKED;
        searchTabs.push_back(std::move(tab));
        if (!tabs.insert(index, searchTabs.back().path.c_str())) {
            searchTabs.pop_back();
            return;
        }
        activateTab(index);
        SetFocus(search);
    }
    void closeTab(int index) {
        const int count = static_cast<int>(searchTabs.size());
        if (index < 0 || index >= count) return;
        if (count == 1) {
            PostMessageW(window, WM_CLOSE, 0, 0);
            return;
        }
        tabs.erase(index);
        searchTabs.erase(searchTabs.begin() + index);
        if (activeTab == index) {
            activeTab = -1;
            activateTab(std::min(index, count - 2));
        } else {
            if (index < activeTab) --activeTab;
            tabs.select(activeTab);
        }
    }
    void updateDriveButton() const {
        const wchar_t letter = currentDrive();
        const wchar_t label[]{letter, L':', L'\0'};
        SetWindowTextW(driveButton, letter ? label : L"—");
        EnableWindow(refresh, !path.empty());
    }
    void updateFilterButton() {
        const auto count = compileFilter({}, treeMode ? treeFilterSettings : filterSettings).conditions();
        SetWindowTextW(filterButton, count ? (L"필터 · " + std::to_wstring(count)).c_str() : L"필터");
        ui::set_tool_button_active(filterButton, count != 0);
    }
    void showFilters() {
        if (!editFilters(window, treeMode ? treeFilterSettings : filterSettings, treeMode, viewOptions.theme)) return;
        saveFilter(treeMode ? L"TreeFilter" : L"FileFilter", treeMode ? treeFilterSettings : filterSettings);
        EnableWindow(extension, filterSettings.kind != ntfs::ItemKind::Folders);
        updateFilterButton();
        load(false, false, true);
    }
    void showOptions() {
        const bool hadBars = viewOptions.bars;
        const auto previousTheme = viewOptions.theme;
        if (treeMode) for (int i = 0; i < columnCount(); ++i)
            treeWidths[i] = MulDiv(ListView_GetColumnWidth(list, i), 96, GetDpiForWindow(window));
        const auto previousExclusions = excludedFolders;
        if (!editViewOptions(window, viewOptions, excludedFolders)) return;
        if (viewOptions.theme != previousTheme) {
            if (!applyAppearance(appearance.dpi())) {
                viewOptions.theme = previousTheme;
                MessageBoxW(window, L"테마를 적용할 수 없습니다.", L"FW3 Search", MB_OK | MB_ICONWARNING);
            } else if (!ui::write_setting(settingsKey, themeValueName, viewOptions.theme == ui::Theme::dark)) {
                MessageBoxW(window, L"테마를 저장하지 못했습니다.", L"FW3 Search", MB_OK | MB_ICONWARNING);
            }
        }
        ui::write_setting(settingsKey, L"ViewOptions", viewBits(viewOptions));
        if (treeMode && hadBars != viewOptions.bars) configureColumns();
        InvalidateRect(list, nullptr, FALSE);
        updateStatus();
        if (excludedFolders != previousExclusions) {
            std::wstring packed;
            for (const auto& excluded : excludedFolders) {
                packed += excluded;
                packed += L'\0';
            }
            packed += L'\0';
            if (packed.size() > (1024 * 1024) / sizeof(wchar_t) ||
                !fw3::data::write(settingsKey, exclusionsSetting, packed.data(),
                    static_cast<DWORD>(packed.size() * sizeof(wchar_t))))
                MessageBoxW(window, L"검색 제외 폴더를 저장할 수 없습니다.", L"FW3 Search", MB_OK | MB_ICONWARNING);
            load(false, false);
        }
    }
    LRESULT message(UINT msg, WPARAM wParam, LPARAM lParam) {
        switch (msg) {
        case WM_CREATE: {
            loadPreferences();
            driveButton = control(WC_BUTTONW, L"C:", WS_TABSTOP | BS_PUSHBUTTON, driveId);
            choose = control(WC_BUTTONW, L"폴더 선택", WS_TABSTOP | BS_PUSHBUTTON, chooseId);
            recursive = control(WC_BUTTONW, L"하위 폴더 포함", WS_TABSTOP | BS_AUTOCHECKBOX, recursiveId);
            refresh = control(WC_BUTTONW, L"새로 고침", WS_TABSTOP | BS_PUSHBUTTON, refreshId);
            open = control(WC_BUTTONW, L"탐색기에서 열기", WS_TABSTOP | BS_PUSHBUTTON, openId);
            fileMode = control(WC_BUTTONW, L"파일 목록", WS_GROUP | WS_TABSTOP | BS_AUTORADIOBUTTON, fileModeId);
            treeToggle = control(WC_BUTTONW, L"폴더 트리", WS_TABSTOP | BS_AUTORADIOBUTTON, treeId);
            search = control(WC_EDITW, L"", WS_GROUP | WS_TABSTOP | ES_AUTOHSCROLL, searchId);
            extension = control(WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL, extensionId);
            filterButton = control(WC_BUTTONW, L"필터", WS_TABSTOP | BS_PUSHBUTTON, filterId);
            optionsButton = control(WC_BUTTONW, L"옵션", WS_TABSTOP | BS_PUSHBUTTON, optionsId);
            openFiles = control(WC_BUTTONW, L"열린 파일", WS_TABSTOP | BS_PUSHBUTTON, openFilesId);
            previewButton = control(WC_BUTTONW, L"미리 보기", WS_TABSTOP | BS_AUTOCHECKBOX, previewId);
            smallerText = control(WC_BUTTONW, L"결과 글자 크기 줄이기", WS_TABSTOP | BS_PUSHBUTTON, smallerTextId);
            largerText = control(WC_BUTTONW, L"결과 글자 크기 키우기", WS_TABSTOP | BS_PUSHBUTTON, largerTextId);
            if (!tabs.create(window, GetModuleHandleW(nullptr), tabsId, appearance) ||
                !tabs.insert(0, defaultFolder)) return -1;
            tabs.select(0);
            SetWindowTextW(tabs.window(), L"검색 탭");
            searchTabs.emplace_back();
            newTabButton = control(WC_BUTTONW, L"새 탭", WS_TABSTOP | BS_PUSHBUTTON, newTabId);
            list = control(WC_LISTVIEWW, L"", WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_OWNERDATA |
                LVS_SHOWSELALWAYS | LVS_SHAREIMAGELISTS, listId);
            status = control(WC_STATICW, L"목록을 보려면 로컬 NTFS 폴더를 선택하세요.",
                SS_LEFTNOWORDWRAP | SS_NOPREFIX | SS_ENDELLIPSIS, statusId);
            if (!driveButton || !choose || !recursive || !refresh || !open || !fileMode || !treeToggle || !search || !extension || !filterButton || !optionsButton ||
                !openFiles || !previewButton || !smallerText || !largerText || !newTabButton || !list || !status) return -1;
            Edit_SetCueBannerTextFocused(search, (treeMode ? L"폴더 이름·경로 검색" : L"이름·경로 검색"), TRUE);
            Edit_SetCueBannerTextFocused(extension, L"확장자 (pdf, zip)", TRUE);
            Edit_LimitText(search, 32767);
            Edit_LimitText(extension, 2048);
            ListView_SetExtendedListViewStyle(list, LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT | LVS_EX_LABELTIP);
            if (!applyAppearance(GetDpiForWindow(window))) return -1;
            configureColumns();
            Button_SetCheck(recursive, ui::read_setting(settingsKey, L"Recursive", 1) ? BST_CHECKED : BST_UNCHECKED);
            Button_SetCheck(treeToggle, treeMode ? BST_CHECKED : BST_UNCHECKED);
            Button_SetCheck(fileMode, treeMode ? BST_UNCHECKED : BST_CHECKED);
            EnableWindow(recursive, !treeMode);
            ShowWindow(extension, treeMode ? SW_HIDE : SW_SHOWNA);
            EnableWindow(extension, filterSettings.kind != ntfs::ItemKind::Folders);
            wchar_t savedExtension[2049]{};
            if (ui::read_setting_text(settingsKey, L"ExtensionFilter", savedExtension, sizeof(savedExtension))) {
                suppressSearch = true;
                SetWindowTextW(extension, savedExtension);
                suppressSearch = false;
            }
            EnableWindow(refresh, FALSE);
            EnableWindow(open, FALSE);
            using ui::ToolIcon;
            using ui::ToolLabel;
            if (!ui::style_tool_button(driveButton, appearance, ToolIcon::none, ToolLabel::menu) ||
                !ui::style_tool_button(choose, appearance, ToolIcon::folder, ToolLabel::iconOnly) ||
                !ui::style_tool_button(recursive, appearance, ToolIcon::tree, ToolLabel::toggle) ||
                !ui::style_tool_button(refresh, appearance, ToolIcon::refresh, ToolLabel::iconOnly) ||
                !ui::style_tool_button(open, appearance, ToolIcon::explorer, ToolLabel::iconOnly) ||
                !ui::style_tool_button(fileMode, appearance, ToolIcon::files, ToolLabel::segment) ||
                !ui::style_tool_button(treeToggle, appearance, ToolIcon::hierarchy, ToolLabel::segment) ||
                !ui::style_tool_button(filterButton, appearance, ToolIcon::filter) ||
                !ui::style_tool_button(optionsButton, appearance, ToolIcon::settings, ToolLabel::iconOnly) ||
                !ui::style_tool_button(openFiles, appearance, ToolIcon::files) ||
                !ui::style_tool_button(smallerText, appearance, ToolIcon::zoomOut, ToolLabel::iconOnly) ||
                !ui::style_tool_button(largerText, appearance, ToolIcon::zoomIn, ToolLabel::iconOnly) ||
                !ui::style_tool_button(newTabButton, appearance, ToolIcon::add, ToolLabel::iconOnly) ||
                !ui::style_tool_button(previewButton, appearance, ToolIcon::preview, ToolLabel::toggle)) return -1;
            updateTextButtons();
            ui::add_tooltip(driveButton, L"드라이브 선택");
            ui::add_tooltip(choose, L"폴더 선택 (Ctrl+O)");
            ui::add_tooltip(refresh, L"새로 고침 (F5)");
            ui::add_tooltip(open, L"탐색기에서 열기");
            ui::add_tooltip(optionsButton, L"옵션");
            ui::add_tooltip(smallerText, L"결과 글자 크기 줄이기");
            ui::add_tooltip(largerText, L"결과 글자 크기 키우기");
            ui::add_tooltip(newTabButton, L"새 탭 (Ctrl+T)");
            toolbarLayout.attach(window, appearance, settingsKey);
            icons = std::make_unique<FileIcons>(window, list, iconsMessage);
            icons->updateDpi(appearance.dpi(), treeMode);
            updateImageIndent();
            worker = std::make_unique<Worker>(window);
            updateFilterButton();
            if (ui::read_setting(settingsKey, L"ShowPreview", 0)) {
                Button_SetCheck(previewButton, BST_CHECKED);
                togglePreview(false);
            }
            layout();
            return 0;
        }
        case WM_SIZE:
            layout(); InvalidateRect(window, nullptr, TRUE); return 0;
        case ui::toolbar_rows_changed:
            layout(false); InvalidateRect(window, nullptr, TRUE); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            const auto dc = BeginPaint(window, &paint);
            ui::fill(dc, paint.rcPaint, appearance.colors().canvas);
            RECT area{};
            GetClientRect(window, &area);
            area.bottom = scale(toolbarBottom);
            ui::paint_toolbar(dc, area, appearance, {});
            toolbarLayout.paint(dc);
            const auto focus = GetFocus();
            ui::paint_toolbar_field(dc, toolbarLayout.item(fieldGroup, 0), appearance, focus == search, true);
            ui::paint_toolbar_field(dc, toolbarLayout.item(fieldGroup, 1), appearance, focus == extension, false);
            for (unsigned field = 0; field < std::size(fieldWidthSettings); ++field)
                ui::paint_toolbar_field_resize_grip(dc, fieldGrip(field), appearance);
            EndPaint(window, &paint);
            return 0;
        }
        case WM_CTLCOLOREDIT:
            return reinterpret_cast<LRESULT>(ui::edit_colors(appearance, reinterpret_cast<HDC>(wParam)));
        case WM_CTLCOLORSTATIC: {
            const auto dc = reinterpret_cast<HDC>(wParam);
            const auto control = reinterpret_cast<HWND>(lParam);
            const auto& c = appearance.colors();
            if (control == extension) {
                SetTextColor(dc, c.disabledText);
                SetBkColor(dc, c.surface);
                return reinterpret_cast<LRESULT>(appearance.surface_brush());
            }
            SetTextColor(dc, control == status ? c.muted : c.text);
            SetBkColor(dc, c.canvas);
            SetDCBrushColor(dc, c.canvas);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        case WM_SETTINGCHANGE:
        case WM_SYSCOLORCHANGE:
            if (list) applyAppearance(appearance.dpi());
            break;
        case WM_DPICHANGED: {
            if (fieldResize) finishFieldResize(false);
            applyAppearance(HIWORD(wParam));
            ui::apply_dpi_rect(window, *reinterpret_cast<const RECT*>(lParam));
            if (icons) icons->updateDpi(appearance.dpi(), treeMode);
            updateImageIndent();
            for (int i = 0; i < columnCount(); ++i) ListView_SetColumnWidth(list, i, scale(columnWidths()[i]));
            layout();
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto bounds = reinterpret_cast<MINMAXINFO*>(lParam);
            const auto dpi = GetDpiForWindow(window);
            bounds->ptMinTrackSize = {ui::scale(366, dpi ? dpi : ui::baseDpi), ui::scale(325, dpi ? dpi : ui::baseDpi)};
            return 0;
        }
        case WM_SETCURSOR: {
            POINT point{};
            if (fieldResize || (LOWORD(lParam) == HTCLIENT && GetCursorPos(&point) &&
                ScreenToClient(window, &point) && fieldGripAt(point))) {
                SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                return TRUE;
            }
            break;
        }
        case WM_LBUTTONDOWN: {
            const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (const auto field = fieldGripAt(point)) {
                fieldResize = FieldResize{*field, point.x, displayedFieldWidths[*field], preferredFieldWidths[*field]};
                SetCapture(window);
                SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                return 0;
            }
            const auto searchFrame = toolbarLayout.item(fieldGroup, 0), extensionFrame = toolbarLayout.item(fieldGroup, 1);
            if (PtInRect(&searchFrame, point)) SetFocus(search);
            else if (PtInRect(&extensionFrame, point) && IsWindowEnabled(extension)) SetFocus(extension);
            return 0;
        }
        case WM_MOUSEMOVE:
            if (fieldResize) { moveFieldResize(GET_X_LPARAM(lParam)); return 0; }
            break;
        case WM_LBUTTONUP:
            if (fieldResize) {
                moveFieldResize(GET_X_LPARAM(lParam));
                finishFieldResize(true);
                return 0;
            }
            break;
        case WM_CANCELMODE: case WM_CAPTURECHANGED:
            if (fieldResize) finishFieldResize(false);
            break;
        case WM_CONTEXTMENU:
            if (reinterpret_cast<HWND>(wParam) == list) {
                showResultMenu(lParam);
                return 0;
            }
            break;
        case WM_COMMAND:
            switch (LOWORD(wParam)) {
            case driveId: chooseDrive(); break;
            case chooseId: chooseFolder(); break;
            case recursiveId:
                ui::write_setting(settingsKey, L"Recursive", Button_GetCheck(recursive) == BST_CHECKED);
                load(true, false); break;
            case refreshId: load(true, true); break;
            case openId: showInExplorer(itemAt(primarySelection())); break;
            case fileModeId: case treeId: changeMode(LOWORD(wParam) == treeId); break;
            case filterId: showFilters(); break;
            case optionsId: showOptions(); break;
            case openFilesId: openfiles::show(window, path, viewOptions.theme); break;
            case previewId: togglePreview(); break;
            case smallerTextId: changeResultText(-resultTextStep); break;
            case largerTextId: changeResultText(resultTextStep); break;
            case newTabId: createTab(); break;
            case closeTabId: closeTab(activeTab); break;
            case nextTabId: case previousTabId: {
                const int count = static_cast<int>(searchTabs.size());
                if (count > 1)
                    activateTab((activeTab + (LOWORD(wParam) == nextTabId ? 1 : count - 1)) % count);
                break;
            }
            case searchId: case extensionId:
                if (HIWORD(wParam) == EN_CHANGE) scheduleSearch();
                if (HIWORD(wParam) == EN_SETFOCUS || HIWORD(wParam) == EN_KILLFOCUS) {
                    const auto frame = toolbarLayout.item(fieldGroup, LOWORD(wParam) == searchId ? 0 : 1);
                    InvalidateRect(window, &frame, TRUE);
                }
                break;
            case focusSearchId:
                SetFocus(search);
                Edit_SetSel(search, 0, -1);
                break;
            }
            return 0;
        case WM_TIMER:
            if (wParam == searchTimer) load(false, false, true);
            return 0;
        case WM_NOTIFY: return notifications(reinterpret_cast<NMHDR*>(lParam));
        case doneMessage: receive(); return 0;
        case selectionMessage: updateSelection(); return 0;
        case preview::readyMessage: applyPreview(); return 0;
        case iconsMessage:
            if (icons) icons->applyUpdates();
            return 0;
        case WM_DESTROY:
            if (worker) {
                for (int i = 0; i < columnCount(); ++i) {
                    const int dip = appearance.dip(ListView_GetColumnWidth(list, i));
                    if (dip >= 24) columnWidths()[i] = dip;
                }
                saveWidths();
                const auto value = inputText(extension);
                ui::write_setting_text(settingsKey, L"ExtensionFilter", value.c_str());
            }
            KillTimer(window, searchTimer);
            worker.reset();
            previewLoader.reset();
            icons.reset();
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(window, msg, wParam, lParam);
    }
public:
    static LRESULT CALLBACK procedure(HWND window, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_NCCREATE) {
            auto app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
            app->window = window;
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        }
        auto app = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        return app ? app->message(msg, wParam, lParam) : DefWindowProcW(window, msg, wParam, lParam);
    }
    void openFolder(std::wstring name) {
        const wchar_t previousDrive = currentDrive();
        path = std::move(name);
        tabs.update(activeTab, path.c_str());
        updateDriveButton();
        load(true, false, false, previousDrive && previousDrive != currentDrive());
    }
    bool activateByKeyboard(const MSG& msg) {
        if (msg.message != WM_KEYDOWN) return false;
        if (fieldResize && msg.wParam == VK_ESCAPE) {
            finishFieldResize(false);
            return true;
        }
        if (msg.hwnd == driveButton && (msg.wParam == VK_DOWN || msg.wParam == VK_RETURN)) {
            SendMessageW(driveButton, BM_CLICK, 0, 0);
            return true;
        }
        if (msg.hwnd == search || msg.hwnd == extension) {
            if (msg.wParam == VK_ESCAPE && GetWindowTextLengthW(msg.hwnd)) {
                SetWindowTextW(msg.hwnd, L"");
                return true;
            }
            if (msg.wParam == VK_RETURN) { load(false, false, true); return true; }
        }
        if (msg.hwnd != list) return false;
        const bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
        if (ctrl && !shift && GetKeyState(VK_MENU) >= 0 && (msg.wParam == 'C' || msg.wParam == 'X')) {
            transferSelection(msg.wParam == 'X' ? DROPEFFECT_MOVE : DROPEFFECT_COPY);
            return true;
        }
        const int row = primarySelection();
        if (msg.wParam == VK_RETURN) { showInExplorer(itemAt(row)); return true; }
        if (ctrl || shift) return false;
        const auto* node = treeNode(row);
        if (!node || (msg.wParam != VK_LEFT && msg.wParam != VK_RIGHT)) return false;
        if (msg.wParam == VK_RIGHT && hasVisibleChildren(row)) {
            if (expanded[visibleNodes[row]]) selectRow(row + 1);
            else toggleBranch(row);
        } else if (msg.wParam == VK_LEFT) {
            if (expanded[visibleNodes[row]] && hasVisibleChildren(row)) toggleBranch(row);
            else for (int parent = row - 1; parent >= 0; --parent) {
                if (visibleNodes[parent] == node->parent) { selectRow(parent); break; }
            }
        }
        return true;
    }
};
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    int count = 0;
    auto arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    if (arguments && count == 3 && std::wstring_view(arguments[1]) == L"--open-files-worker") {
        const auto result = openfiles::runWorker(arguments[2]);
        LocalFree(arguments);
        return result;
    }
    std::wstring initial = arguments && count > 1 && arguments[1][0] ? arguments[1] : defaultFolder;
    LocalFree(arguments);
    (void)ui::enable_per_monitor_dpi();
    const auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES | ICC_DATE_CLASSES | ICC_TAB_CLASSES};
    InitCommonControlsEx(&controls);
    WNDCLASSEXW cls{sizeof(cls)};
    cls.lpfnWndProc = App::procedure;
    cls.hInstance = instance;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_FW3_SEARCH));
    cls.hIconSm = reinterpret_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_FW3_SEARCH), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
    cls.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    cls.lpszClassName = L"FW3SearchWindow";
    RegisterClassExW(&cls);
    App app;
    const auto dpi = GetDpiForSystem();
    HWND window = CreateWindowExW(WS_EX_CONTROLPARENT, cls.lpszClassName, L"FW3 Search",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, MulDiv(1180, dpi, 96),
        MulDiv(660, dpi, 96), nullptr, nullptr, instance, &app);
    if (window) {
        ACCEL shortcuts[] = {{FVIRTKEY, VK_F5, refreshId}, {FVIRTKEY | FCONTROL, 'O', chooseId},
            {FVIRTKEY | FCONTROL, 'F', focusSearchId}, {FVIRTKEY | FCONTROL, 'T', newTabId},
            {FVIRTKEY | FCONTROL, 'W', closeTabId}, {FVIRTKEY | FCONTROL, VK_TAB, nextTabId},
            {FVIRTKEY | FCONTROL | FSHIFT, VK_TAB, previousTabId}};
        auto accelerators = CreateAcceleratorTableW(shortcuts, ARRAYSIZE(shortcuts));
        app.openFolder(std::move(initial));
        ui::show_window(window, settingsKey, show);
        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (app.activateByKeyboard(msg) || TranslateAcceleratorW(window, accelerators, &msg) ||
                IsDialogMessageW(window, &msg)) continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        DestroyAcceleratorTable(accelerators);
    }
    if (SUCCEEDED(com)) CoUninitialize();
    return window ? 0 : 1;
}
