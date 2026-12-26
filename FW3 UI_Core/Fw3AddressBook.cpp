#include "Fw3AddressBook.hpp"
#include "Fw3AddressBookIds.h"
#include "Fw3Data.hpp"
#include "Fw3DocumentUi.hpp"
#include "Fw3ListInputProfile.hpp"
#include <wincodec.h>
#include <map>
#include <richedit.h>
#include <richole.h>
#include <tom.h>
#include <wrl/client.h>
#include <cstring>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <iterator>
#include <memory>
#include <set>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace fw3::ui {
namespace {
using contacts::Contact;
constexpr std::wstring_view linkPrefix = L"fw3-contact:";
constexpr UINT contactsLoaded = WM_APP + 99;
constexpr UINT contactFilterReady = WM_APP + 100;
constexpr UINT contactPhotosRequested = WM_APP + 101;
constexpr UINT contactPhotosReady = WM_APP + 102;
constexpr UINT addressBookUpdated = WM_APP + 103;
constexpr UINT contactSelectionChanged = WM_APP + 104;
constexpr UINT_PTR contactSearchTimer = 1;
// Native accessibility clients can query every ListView item, even with LVS_OWNERDATA.
constexpr size_t contactsPerPage = 100;

void append_rtf_text(std::string& rtf,std::wstring_view text) {
    for (const auto ch : text) {
        if (ch >= 32 && ch < 127) {
            if (ch == L'\\' || ch == L'{' || ch == L'}') rtf += '\\';
            rtf += static_cast<char>(ch);
        } else {
            const auto code = ch <= 32767 ? static_cast<int>(ch) : static_cast<int>(ch) - 65536;
            rtf += "\\u" + std::to_string(code) + '?';
        }
    }
}

DWORD CALLBACK stream_addresses(DWORD_PTR cookie,LPBYTE buffer,LONG length,LONG* written) {
    auto& remaining = *reinterpret_cast<std::string_view*>(cookie);
    const auto count = std::min(remaining.size(),static_cast<size_t>(length));
    if (count) std::memcpy(buffer,remaining.data(),count);
    remaining.remove_prefix(count);
    *written = static_cast<LONG>(count);
    return 0;
}

std::wstring field(HWND dialog, int id) {
    wchar_t value[321]{};
    GetDlgItemTextW(dialog,id,value,static_cast<int>(std::size(value)));
    std::wstring result(value);
    for (auto& ch : result) if (ch == L'\t' || ch == L'\r' || ch == L'\n') ch = L' ';
    const auto start = result.find_first_not_of(L" \t");
    return start == result.npos ? L"" : result.substr(start,result.find_last_not_of(L" \t") - start + 1);
}

constexpr auto contactsGroup = L"FW3 MailClient";
constexpr UINT photoEdge = 160;
constexpr GUID photoDialog{0xdb1326bd,0x8dcf,0x4f3e,{0x9d,0xd7,0x8e,0x42,0x54,0x44,0x00,0x94}};
constexpr std::array contactFields{
    &Contact::name,&Contact::englishName,&Contact::organization,&Contact::company,
    &Contact::email,&Contact::address,&Contact::phone1,&Contact::phone2
};
constexpr int fieldIds[]{IDC_FW3_CONTACT_NAME,IDC_FW3_CONTACT_ENGLISH,IDC_FW3_CONTACT_ORG,IDC_FW3_CONTACT_COMPANY,
    IDC_FW3_CONTACT_EMAIL,IDC_FW3_CONTACT_ADDRESS,IDC_FW3_CONTACT_PHONE1,IDC_FW3_CONTACT_PHONE2};
constexpr MenuIcon fieldLabels[]{
    {IDC_FW3_CONTACT_NAME_LABEL,ToolIcon::mailAccount},{IDC_FW3_CONTACT_ENGLISH_LABEL,ToolIcon::mailAccount},
    {IDC_FW3_CONTACT_ORG_LABEL,ToolIcon::folder},{IDC_FW3_CONTACT_COMPANY_LABEL,ToolIcon::folder},
    {IDC_FW3_CONTACT_EMAIL_LABEL,ToolIcon::mailInbox},{IDC_FW3_CONTACT_ADDRESS_LABEL,ToolIcon::addressBook},
    {IDC_FW3_CONTACT_PHONE1_LABEL,ToolIcon::addressBook},{IDC_FW3_CONTACT_PHONE2_LABEL,ToolIcon::addressBook}
};

struct Picture {
    UINT width{}, height{};
    std::vector<BYTE> pixels;

    void paint(HDC dc, RECT area) const {
        if (pixels.empty() || IsRectEmpty(&area)) return;
        const auto availableWidth = area.right - area.left, availableHeight = area.bottom - area.top;
        const auto w = std::min<LONG>(availableWidth,MulDiv(availableHeight,width,height));
        const auto h = std::min<LONG>(availableHeight,MulDiv(availableWidth,height,width));
        BITMAPINFO format{};
        format.bmiHeader = {sizeof(BITMAPINFOHEADER),static_cast<LONG>(width),-static_cast<LONG>(height),1,32,BI_RGB};
        StretchDIBits(dc,area.left + (availableWidth - w) / 2,area.top + (availableHeight - h) / 2,
            w,h,0,0,width,height,pixels.data(),&format,DIB_RGB_COLORS,SRCCOPY);
    }
};

Picture stored_picture(std::wstring_view key) {
    if (!contacts::valid_photo_key(key)) return {};
    const std::wstring name(key);
    DWORD bytes{};
    if (!data::read(contactsGroup,name.c_str(),nullptr,bytes) || bytes < 8 || bytes > 8 + photoEdge * photoEdge * 4)
        return {};
    std::vector<BYTE> raw(bytes);
    if (!data::read(contactsGroup,name.c_str(),raw.data(),bytes) || bytes < 8) return {};
    Picture pic;
    std::memcpy(&pic.width,raw.data(),4);
    std::memcpy(&pic.height,raw.data() + 4,4);
    if (!pic.width || !pic.height || pic.width > photoEdge || pic.height > photoEdge ||
        8 + pic.width * pic.height * 4 != bytes) return {};
    pic.pixels.assign(raw.begin() + 8,raw.begin() + bytes);
    return pic;
}

Picture load_picture(const std::filesystem::path& path) {
    using Microsoft::WRL::ComPtr;
    std::error_code error;
    if (std::filesystem::file_size(path,error) > 25 * 1024 * 1024 || error)
        throw std::runtime_error("Invalid contact photo");
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    UINT width{}, height{};
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder)) ||
        FAILED(decoder->GetFrame(0,&frame)) || FAILED(frame->GetSize(&width,&height)) ||
        !width || !height || static_cast<std::uint64_t>(width) * height > 60000000)
        throw std::runtime_error("Invalid contact photo");
    const auto edge = std::min(photoEdge,std::max(width,height));
    Picture pic{static_cast<UINT>(std::max(1,MulDiv(width,edge,std::max(width,height)))),
                static_cast<UINT>(std::max(1,MulDiv(height,edge,std::max(width,height))))};
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateBitmapScaler(&scaler)) ||
        FAILED(scaler->Initialize(frame.Get(),pic.width,pic.height,WICBitmapInterpolationModeFant)) ||
        FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(scaler.Get(),GUID_WICPixelFormat32bppBGR,
            WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom)))
        throw std::runtime_error("Could not decode contact photo");
    pic.pixels.resize(pic.width * pic.height * 4);
    if (FAILED(converter->CopyPixels(nullptr,pic.width * 4,static_cast<UINT>(pic.pixels.size()),pic.pixels.data())))
        throw std::runtime_error("Could not decode contact photo");
    return pic;
}

std::wstring save_picture(const Picture& picture) {
    GUID guid{};
    wchar_t id[39]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid,id,static_cast<int>(std::size(id))))
        throw std::runtime_error("Could not create contact photo key");
    const auto key = std::wstring(L"ContactPhoto-") + id;
    std::vector<BYTE> raw(8 + picture.pixels.size());
    std::memcpy(raw.data(),&picture.width,4);
    std::memcpy(raw.data() + 4,&picture.height,4);
    std::ranges::copy(picture.pixels,raw.begin() + 8);
    if (!data::write(contactsGroup,key.c_str(),raw.data(),static_cast<DWORD>(raw.size())))
        throw std::runtime_error("Could not save contact photo");
    return key;
}

void show_book_error(HWND window) {
    MessageBoxW(window,L"연락처 또는 사진을 읽거나 저장할 수 없습니다.",L"주소록",MB_OK | MB_ICONERROR);
}

struct Details {
    DialogAppearance appearance;
    Contact contact;
    std::wstring original;
    Picture photo;
    bool photoChanged{};
};

INT_PTR CALLBACK details_procedure(HWND dialog,UINT message,WPARAM wp,LPARAM lp) {
    auto* form = reinterpret_cast<Details*>(GetWindowLongPtrW(dialog,DWLP_USER));
    try {
        if (message == WM_INITDIALOG) {
            form = reinterpret_cast<Details*>(lp);
            SetWindowLongPtrW(dialog,DWLP_USER,reinterpret_cast<LONG_PTR>(form));
            form->appearance.apply(dialog,GetDpiForWindow(dialog));
            const auto& core = form->appearance.core;
            for (const auto& [label,icon] : fieldLabels) style_dialog_label(GetDlgItem(dialog,label),core,icon);
            for (size_t i = 0; i < contactFields.size(); ++i) {
                const auto edit = GetDlgItem(dialog,fieldIds[i]);
                style_dialog_field(edit,core);
                SendMessageW(edit,EM_SETLIMITTEXT,320,0);
                SetWindowTextW(edit,(form->contact.*contactFields[i]).c_str());
            }
            for (const auto& [id,icon] : {MenuIcon{IDOK,ToolIcon::save},MenuIcon{IDCANCEL,ToolIcon::close},
                    MenuIcon{IDC_FW3_CONTACT_PHOTO_CHOOSE,ToolIcon::picture},MenuIcon{IDC_FW3_CONTACT_PHOTO_REMOVE,ToolIcon::remove}})
                (void)style_tool_button(GetDlgItem(dialog,id),core,icon);
            set_tool_button_enabled(GetDlgItem(dialog,IDC_FW3_CONTACT_PHOTO_REMOVE),!form->contact.photo.empty());
            return TRUE;
        }
        if (!form) return FALSE;
        if (message == WM_DRAWITEM && wp == IDC_FW3_CONTACT_PHOTO) {
            const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
            const auto& core = form->appearance.core;
            fill(item.hDC,item.rcItem,core.colors().surface);
            frame(item.hDC,item.rcItem,core.colors().line,core.px(1));
            if (form->photo.pixels.empty()) core.text(item.hDC,item.rcItem,L"사진 없음",Type::caption,core.colors().muted,
                DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
            else {
                auto inset = item.rcItem;
                InflateRect(&inset,-core.px(2),-core.px(2));
                form->photo.paint(item.hDC,inset);
            }
            return TRUE;
        }
        if (message != WM_COMMAND) return FALSE;
        const auto id = LOWORD(wp);
        if (id == IDCANCEL) { EndDialog(dialog,IDCANCEL); return TRUE; }
        if (id == IDC_FW3_CONTACT_PHOTO_CHOOSE || id == IDC_FW3_CONTACT_PHOTO_REMOVE) {
            if (id == IDC_FW3_CONTACT_PHOTO_CHOOSE) {
                std::filesystem::path source;
                if (choose_open_file(dialog,photoDialog,source,L"연락처 사진 선택",L"이미지",
                    L"*.jpg;*.jpeg;*.png;*.bmp;*.gif;*.tif;*.tiff") != S_OK) return TRUE;
                form->photo = load_picture(source);
            } else form->photo = {};
            form->photoChanged = true;
            set_tool_button_enabled(GetDlgItem(dialog,IDC_FW3_CONTACT_PHOTO_REMOVE),!form->photo.pixels.empty());
            InvalidateRect(GetDlgItem(dialog,IDC_FW3_CONTACT_PHOTO),nullptr,FALSE);
            return TRUE;
        }
        if (id != IDOK) return FALSE;
        auto edited = form->contact;
        for (size_t i = 0; i < contactFields.size(); ++i) edited.*contactFields[i] = field(dialog,fieldIds[i]);
        if (!contacts::valid_email(edited.email)) {
            MessageBoxW(dialog,L"올바른 메일 주소를 입력하세요.",L"상세 정보",MB_OK | MB_ICONWARNING);
            SetFocus(GetDlgItem(dialog,IDC_FW3_CONTACT_EMAIL));
            return TRUE;
        }
        std::wstring newPhoto;
        if (form->photoChanged) {
            if (!form->photo.pixels.empty()) newPhoto = save_picture(form->photo);
            edited.photo = newPhoto;
        }
        try {
            if (!contacts::edit(form->original,&edited)) {
                contacts::remove_photo(newPhoto);
                MessageBoxW(dialog,L"이미 등록된 메일 주소입니다.",L"상세 정보",MB_OK | MB_ICONWARNING);
                return TRUE;
            }
        } catch (...) { contacts::remove_photo(newPhoto); throw; }
        form->contact = std::move(edited);
        EndDialog(dialog,IDOK);
        return TRUE;
    } catch(const std::exception&) {
        show_book_error(dialog);
        if (message == WM_INITDIALOG) EndDialog(dialog,IDCANCEL);
        return TRUE;
    }
}

std::wstring show_details(HWND owner,Theme theme,Contact contact,std::wstring original) {
    Details details{DialogAppearance(theme),std::move(contact),std::move(original)};
    details.photo = stored_picture(details.contact.photo);
    const auto result = DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_FW3_CONTACT_DETAILS),owner,
        details_procedure,reinterpret_cast<LPARAM>(&details));
    if (result == -1) show_book_error(owner);
    return result == IDOK ? std::move(details.contact.email) : std::wstring{};
}

struct Form {
    DialogAppearance appearance;
    bool choose;
    std::vector<Contact> contacts;
    std::wstring result, initialAddress;
    HIMAGELIST images{};
    std::map<std::wstring,int,std::less<>> thumbnails;
    std::optional<SelectedRecipients> recipients;
    size_t initialField{};
    std::vector<Contact> loadedContacts;
    std::optional<size_t> pagedTotal, loadedTotal;
    size_t loadedStart{};
    std::wstring loadedFilter;
    std::shared_ptr<const std::vector<size_t>> visibleContacts;
    std::wstring appliedFilter;
    bool filtering{}, searchQueued{}, selectionUpdateQueued{};
    ReportSort order{static_cast<int>(contacts::ContactSort::name),true};
    size_t pageStart{};
    std::wstring reloadAddress;
    std::atomic_bool readFailed{};
    std::jthread readWorker;
    std::shared_ptr<const std::vector<size_t>> filteredContacts;
    std::wstring filterText, filterAddress;
    size_t filterRevision{};
    std::atomic_bool filterFailed{};
    bool acceptFilterResult{};
    std::jthread filterWorker;
    std::vector<std::wstring> requestedPhotos;
    std::vector<std::pair<std::wstring,Picture>> loadedPhotos;
    std::jthread photoWorker;
    bool modeless{};
    HWND* modelessSlot{};
    bool updating{}, reloadPending{}, refreshing{};
    std::wstring statusText, pendingReloadAddress;
    size_t visible_count() const {
        return visibleContacts ? visibleContacts->size() : contacts.size();
    }
    const Contact& visible_at(size_t index) const {
        return contacts[visibleContacts ? (*visibleContacts)[index] : index];
    }
    ~Form() {
        if (filterWorker.joinable()) { filterWorker.request_stop(); filterWorker.join(); }
        if (readWorker.joinable()) { readWorker.request_stop(); readWorker.join(); }
        if (photoWorker.joinable()) { photoWorker.request_stop(); photoWorker.join(); }
        if (images) ImageList_Destroy(images);
    }
};

void show_book_status(HWND dialog,Form& form) {
    std::wstring status;
    if (form.updating || form.refreshing) status = L"주소록을 갱신 중입니다";
    else if (form.readWorker.joinable()) status = L"주소록을 불러오는 중입니다";
    if (form.filtering) {
        if (!status.empty()) status += L" · ";
        status += L"주소록을 검색 중입니다";
    }
    if (status.empty() && form.readFailed) status = L"주소록을 불러오지 못했습니다";
    else if (status.empty() && form.filterFailed) status = L"주소록 검색을 완료하지 못했습니다";
    else if (status.empty() && form.photoWorker.joinable()) status = L"연락처 사진을 불러오는 중입니다";
    if (form.statusText == status) return;
    form.statusText = std::move(status);
    SetDlgItemTextW(dialog,IDC_FW3_CONTACT_STATUS,form.statusText.c_str());
}

const Contact* contact_at(const Form& form,int row) {
    if (row < 0 || static_cast<size_t>(row) >= contactsPerPage) return nullptr;
    const auto index = (form.pagedTotal ? 0 : form.pageStart) + static_cast<size_t>(row);
    return index < form.visible_count() ? &form.visible_at(index) : nullptr;
}

const Contact* selection(HWND dialog,const Form& form) {
    return contact_at(form,ListView_GetNextItem(GetDlgItem(dialog,IDC_FW3_CONTACTS),-1,LVNI_SELECTED));
}

std::wstring selected_address(HWND dialog,const Form& form) {
    if (ListView_GetSelectedCount(GetDlgItem(dialog,IDC_FW3_CONTACTS)) == 1)
        if (const auto* contact = selection(dialog,form)) return contact->email;
    return {};
}

void update_buttons(HWND dialog,const Form& form) {
    const auto count = ListView_GetSelectedCount(GetDlgItem(dialog,IDC_FW3_CONTACTS));
    const bool busy = form.readWorker.joinable() || form.filtering;
    const bool selected = !busy && count == 1 && selection(dialog,form);
    for (const auto id : {IDC_FW3_CONTACT_SAVE,IDC_FW3_CONTACT_DELETE}) set_tool_button_enabled(GetDlgItem(dialog,id),selected);
    if (!form.recipients) {
        set_tool_button_enabled(GetDlgItem(dialog,IDOK),selected && form.choose);
        return;
    }
    for (const auto id : {IDC_FW3_PICK_TO,IDC_FW3_PICK_CC,IDC_FW3_PICK_BCC,IDC_FW3_PICK_REMOVE})
        set_tool_button_enabled(GetDlgItem(dialog,id),!busy && count != 0);
    set_tool_button_enabled(GetDlgItem(dialog,IDOK),!busy && (count ||
        std::ranges::any_of(*form.recipients,[](const auto& group) { return !group.empty(); })));
}

void show_page(HWND dialog,Form& form,size_t start,std::optional<size_t> selectionIndex = {}) {
    const auto list = GetDlgItem(dialog,IDC_FW3_CONTACTS);
    ListView_SetItemState(list,-1,0,LVIS_SELECTED | LVIS_FOCUSED);
    const auto available = form.visible_count();
    const auto total = form.pagedTotal.value_or(available);
    form.pageStart = start;
    const auto pageRows = form.pagedTotal ? available : std::min(contactsPerPage,available-start);
    ListView_SetItemCountEx(list,static_cast<int>(pageRows),LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
    if (pageRows) ListView_EnsureVisible(list,0,FALSE);
    if (selectionIndex) {
        const auto row = static_cast<int>(*selectionIndex - start);
        ListView_SetItemState(list,row,LVIS_SELECTED | LVIS_FOCUSED,LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list,row,FALSE);
    }
    auto count = std::to_wstring(total) + L"명";
    if (total > contactsPerPage)
        count = std::to_wstring(start+1) + L"–" + std::to_wstring(start+pageRows) + L" / " + count;
    SetDlgItemTextW(dialog,IDC_FW3_CONTACT_COUNT,count.c_str());
    set_tool_button_enabled(GetDlgItem(dialog,IDC_FW3_CONTACT_PREVIOUS),start != 0);
    set_tool_button_enabled(GetDlgItem(dialog,IDC_FW3_CONTACT_NEXT),start+pageRows < total);
    InvalidateRect(list,nullptr,FALSE);
    update_buttons(dialog,form);
}

void select_filter_result(HWND dialog,Form& form,std::wstring_view select) {
    if (!select.empty()) {
        for (size_t index = 0, total = form.visible_count(); index < total; ++index) {
            if (contacts::same_address(form.visible_at(index).email,select)) {
                const auto start = form.pagedTotal ? form.pageStart : index / contactsPerPage * contactsPerPage;
                show_page(dialog,form,start,form.pagedTotal ? start+index : index);
                return;
            }
        }
    }
    show_page(dialog,form,form.pagedTotal ? form.pageStart : 0);
}

void start_contact_filter(HWND dialog,Form& form) {
    form.filterFailed = false;
    auto candidates = form.filterText.starts_with(form.appliedFilter) ? form.visibleContacts : nullptr;
    form.filterWorker = std::jthread([dialog,&form,text=form.filterText,revision=form.filterRevision,
                                     candidates=std::move(candidates)]
                                     (std::stop_token stop) {
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        try {
            const auto subset = candidates ? std::optional{std::span(*candidates)} : std::nullopt;
            auto matches = contacts::matching_indices(form.contacts,text,stop,subset);
            if (!stop.stop_requested()) form.filteredContacts = std::make_shared<const std::vector<size_t>>(std::move(matches));
        }
        catch (const std::exception&) { form.filterFailed = true; }
        PostMessageW(dialog,contactFilterReady,revision,0);
    });
}

void reload(HWND dialog,Form& form,std::wstring_view address = {},std::optional<size_t> pageStart = {});

std::wstring contact_filter(HWND dialog) {
    auto value = field(dialog,IDC_FW3_CONTACT_FILTER);
    if (value.find_first_not_of(L" \t\r\n\u00a0") == value.npos) value.clear();
    return value;
}

void apply_filter(HWND dialog,Form& form,std::wstring_view select = {}) {
    KillTimer(dialog,contactSearchTimer);
    form.searchQueued = false;
    form.filterText = contact_filter(dialog);
    form.filterAddress = select;
    form.acceptFilterResult = false;
    form.filterFailed = false;
    ++form.filterRevision;
    if (form.filterWorker.joinable()) form.filterWorker.request_stop();
    if (form.pagedTotal) {
        if (form.filterText != form.appliedFilter) {
            form.filtering = true;
            reload(dialog,form,select,0);
        } else {
            form.filtering = false;
            const auto address = form.filterAddress.empty() ? selected_address(dialog,form) : form.filterAddress;
            select_filter_result(dialog,form,address);
            EnableWindow(GetDlgItem(dialog,IDC_FW3_CONTACT_NEW),TRUE);
            show_book_status(dialog,form);
        }
        return;
    }
    if (form.filterText.empty()) {
        const auto address = form.filterAddress.empty() ? selected_address(dialog,form) : form.filterAddress;
        form.visibleContacts.reset();
        form.appliedFilter.clear();
        form.filtering = false;
        select_filter_result(dialog,form,address);
        if (!form.filterWorker.joinable()) EnableWindow(GetDlgItem(dialog,IDC_FW3_CONTACT_NEW),TRUE);
        show_book_status(dialog,form);
        return;
    }
    if (!form.filtering) {
        form.filtering = true;
        EnableWindow(GetDlgItem(dialog,IDC_FW3_CONTACT_NEW),FALSE);
        update_buttons(dialog,form);
    }
    if (!form.filterWorker.joinable()) start_contact_filter(dialog,form);
    show_book_status(dialog,form);
}

void reload_pending(HWND dialog,Form& form);

void finish_contact_filter(HWND dialog,Form& form,size_t revision) {
    if (!form.filterWorker.joinable()) return;
    form.filterWorker.join();
    if (revision != form.filterRevision) {
        form.filteredContacts.reset();
        form.filterFailed = false;
        if (form.searchQueued) return;
        if (form.filterText.empty()) {
            EnableWindow(GetDlgItem(dialog,IDC_FW3_CONTACT_NEW),TRUE);
            reload_pending(dialog,form);
        } else start_contact_filter(dialog,form);
        show_book_status(dialog,form);
        return;
    }
    EnableWindow(GetDlgItem(dialog,IDC_FW3_CONTACT_NEW),TRUE);
    if (form.filterFailed) {
        form.filtering = false;
        update_buttons(dialog,form);
        show_book_status(dialog,form);
        reload_pending(dialog,form);
        return;
    }
    const auto address = form.filterAddress.empty() ? selected_address(dialog,form) : form.filterAddress;
    form.visibleContacts = std::move(form.filteredContacts);
    form.appliedFilter = form.filterText;
    form.filtering = false;
    select_filter_result(dialog,form,address);
    show_book_status(dialog,form);
    if (std::exchange(form.acceptFilterResult,false) && form.visible_count() == 1) {
        SendMessageW(dialog,WM_COMMAND,MAKEWPARAM(IDOK,BN_CLICKED),0);
        return;
    }
    reload_pending(dialog,form);
}

void update_recipient_summary(HWND dialog,const SelectedRecipients& recipients) {
    const auto text = L"받는 사람 " + std::to_wstring(recipients[0].size()) + L"명   ·   참조 " +
        std::to_wstring(recipients[1].size()) + L"명   ·   숨은 참조 " +
        std::to_wstring(recipients[2].size()) + L"명";
    SetDlgItemTextW(dialog,IDC_FW3_PICK_SUMMARY,text.c_str());
}

void stage_recipients(HWND dialog,Form& form,std::optional<size_t> destination) {
    auto& recipients = *form.recipients;
    const auto list = GetDlgItem(dialog,IDC_FW3_CONTACTS);
    std::vector<const Contact*> picked;
    std::set<std::wstring,std::less<>> emails;
    const auto key = [](std::wstring_view email) {
        auto normalized = std::wstring(email);
        for (auto& letter : normalized)
            if (letter >= L'A' && letter <= L'Z') letter = static_cast<wchar_t>(letter+L'a'-L'A');
        return normalized;
    };
    for (int at=-1; (at=ListView_GetNextItem(list,at,LVNI_SELECTED)) >= 0;) {
        if (const auto* contact = contact_at(form,at); contact && emails.insert(key(contact->email)).second)
            picked.push_back(contact);
    }
    for (auto& group : recipients)
        std::erase_if(group,[&](const Contact& contact) { return emails.contains(key(contact.email)); });
    if (destination)
        for (const auto contact : picked) recipients[*destination].push_back(*contact);
    ListView_SetItemState(list,-1,0,LVIS_SELECTED);
    InvalidateRect(list,nullptr,FALSE);
    update_recipient_summary(dialog,recipients);
    update_buttons(dialog,form);
}

void reload(HWND dialog,Form& form,std::wstring_view address,std::optional<size_t> pageStart) {
    form.refreshing = (!form.contacts.empty() && !form.pagedTotal) || form.updating;
    form.reloadAddress = address;
    form.readFailed = false;
    form.loadedTotal.reset();
    form.loadedFilter = pageStart ? contact_filter(dialog) : std::wstring{};
    const contacts::ContactOrder order{static_cast<contacts::ContactSort>(form.order.column),form.order.ascending};
    form.readWorker = std::jthread([dialog,&form,pageStart,order](std::stop_token stop) {
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        try {
            if (pageStart) {
                auto page = contacts::read_page(*pageStart,contactsPerPage,stop,form.loadedFilter,order);
                form.loadedTotal = page.total;
                form.loadedStart = page.start;
                form.loadedContacts = std::move(page.entries);
            } else {
                form.loadedContacts = contacts::read(stop);
                if (stop.stop_requested()) return;
                unsigned comparisons{};
                std::ranges::sort(form.loadedContacts,[&](const Contact& a,const Contact& b) {
                    if ((++comparisons & 1023) == 0 && stop.stop_requested())
                        throw std::runtime_error("Contact list loading cancelled");
                    return contacts::contact_less(a,b,order);
                });
            }
        } catch (const std::exception&) { form.readFailed = true; }
        if (!stop.stop_requested()) PostMessageW(dialog,contactsLoaded,0,0);
    });
    EnableWindow(GetDlgItem(dialog,IDC_FW3_CONTACT_NEW),FALSE);
    set_tool_button_enabled(GetDlgItem(dialog,IDC_FW3_CONTACT_PREVIOUS),false);
    set_tool_button_enabled(GetDlgItem(dialog,IDC_FW3_CONTACT_NEXT),false);
    update_buttons(dialog,form);
    show_book_status(dialog,form);
}

void reload_pending(HWND dialog,Form& form) {
    if (!form.reloadPending || form.readWorker.joinable() || form.filterWorker.joinable() || form.searchQueued) return;
    form.reloadPending = false;
    auto address = std::exchange(form.pendingReloadAddress,{});
    const auto page = form.pagedTotal && address.empty() ? std::optional(form.pageStart) : std::nullopt;
    const auto* current = selection(dialog,form);
    if (address.empty() && current) address = current->email;
    reload(dialog,form,address,page);
    form.refreshing = true;
    show_book_status(dialog,form);
}

void CALLBACK release_contacts(PTP_CALLBACK_INSTANCE,void* value) {
    delete static_cast<std::vector<Contact>*>(value);
}

void finish_reload(HWND dialog,Form& form) {
    if (!form.readWorker.joinable()) return;
    form.readWorker.join();
    const bool refreshing = std::exchange(form.refreshing,false);
    EnableWindow(GetDlgItem(dialog,IDC_FW3_CONTACT_NEW),TRUE);
    if (form.readFailed) {
        form.filtering = false;
        const auto total = form.pagedTotal.value_or(form.visible_count());
        set_tool_button_enabled(GetDlgItem(dialog,IDC_FW3_CONTACT_PREVIOUS),form.pageStart != 0);
        set_tool_button_enabled(GetDlgItem(dialog,IDC_FW3_CONTACT_NEXT),form.pageStart + contactsPerPage < total);
        update_buttons(dialog,form);
        show_book_status(dialog,form);
        reload_pending(dialog,form);
        return;
    }
    if (form.loadedTotal && contact_filter(dialog) != form.loadedFilter) {
        form.filtering = true;
        reload(dialog,form,form.reloadAddress,0);
        return;
    }
    auto address = form.reloadAddress;
    if ((refreshing || form.filtering) && form.loadedTotal) {
        const auto current = selected_address(dialog,form);
        if (!current.empty()) address = current;
    }
    form.visibleContacts.reset();
    form.appliedFilter = form.loadedFilter;
    form.pagedTotal = form.loadedTotal &&
        (form.loadedStart || !form.loadedFilter.empty() ||
         *form.loadedTotal > form.loadedContacts.size()) ? form.loadedTotal : std::nullopt;
    form.pageStart = form.pagedTotal ? form.loadedStart : 0;
    if (form.contacts.size() > 4096) {
        auto* previous = new (std::nothrow) std::vector<Contact>(std::move(form.contacts));
        if (previous && !TrySubmitThreadpoolCallback(release_contacts,previous,nullptr)) delete previous;
    }
    form.contacts = std::move(form.loadedContacts);
    if (form.loadedTotal) {
        form.filtering = false;
        select_filter_result(dialog,form,address);
        show_book_status(dialog,form);
        if (std::exchange(form.acceptFilterResult,false) &&
            form.pagedTotal.value_or(form.visible_count()) == 1) {
            SendMessageW(dialog,WM_COMMAND,MAKEWPARAM(IDOK,BN_CLICKED),0);
            return;
        }
        reload_pending(dialog,form);
        return;
    }
    if (!field(dialog,IDC_FW3_CONTACT_FILTER).empty()) show_page(dialog,form,form.pageStart);
    apply_filter(dialog,form,form.reloadAddress);
    reload_pending(dialog,form);
}

int add_thumbnail(Form& form,HWND list,const Picture& image) {
    if (image.pixels.empty()) return 0;
    int width{}, height{};
    ImageList_GetIconSize(form.images,&width,&height);
    const auto dc = GetDC(list);
    if (!dc) return 0;
    BITMAPINFO format{};
    format.bmiHeader = {sizeof(BITMAPINFOHEADER),width,-height,1,32,BI_RGB};
    void* pixels{};
    const auto bitmap = CreateDIBSection(dc,&format,DIB_RGB_COLORS,&pixels,nullptr,0);
    const auto buffer = CreateCompatibleDC(dc);
    int index = 0;
    if (bitmap && buffer) {
        const auto previous = SelectObject(buffer,bitmap);
        fill(buffer,{0,0,width,height},form.appearance.core.colors().surface);
        image.paint(buffer,{0,0,width,height});
        GdiFlush();
        for (int i = 0; i < width * height; ++i) static_cast<DWORD*>(pixels)[i] |= 0xff000000;
        SelectObject(buffer,previous);
        index = std::max(0,ImageList_Add(form.images,bitmap,nullptr));
    }
    if (buffer) DeleteDC(buffer);
    if (bitmap) DeleteObject(bitmap);
    ReleaseDC(list,dc);
    return index;
}

int thumbnail(Form& form,HWND list,std::wstring_view key) {
    if (key.empty() || !form.images) return 0;
    if (const auto found = form.thumbnails.find(key); found != form.thumbnails.end()) return found->second;
    form.thumbnails.emplace(key,0);
    form.requestedPhotos.emplace_back(key);
    if (form.requestedPhotos.size() == 1 && !form.photoWorker.joinable())
        PostMessageW(GetParent(list),contactPhotosRequested,0,0);
    return 0;
}

void start_contact_photos(HWND dialog,Form& form) {
    if (form.photoWorker.joinable() || form.requestedPhotos.empty()) return;
    constexpr size_t batchSize = 4;
    const auto end = form.requestedPhotos.begin() + std::min(batchSize,form.requestedPhotos.size());
    std::vector<std::wstring> batch(std::make_move_iterator(form.requestedPhotos.begin()),std::make_move_iterator(end));
    form.requestedPhotos.erase(form.requestedPhotos.begin(),end);
    form.photoWorker = std::jthread([dialog,&form,batch=std::move(batch)](std::stop_token stop) {
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        try {
            for (const auto& key : batch) {
                if (stop.stop_requested()) return;
                auto image = stored_picture(key);
                if (!image.pixels.empty()) form.loadedPhotos.emplace_back(key,std::move(image));
            }
        } catch (const std::exception&) {}
        if (!stop.stop_requested()) PostMessageW(dialog,contactPhotosReady,0,0);
    });
    show_book_status(dialog,form);
}

void finish_contact_photos(HWND dialog,Form& form) {
    if (!form.photoWorker.joinable()) return;
    form.photoWorker.join();
    const auto list = GetDlgItem(dialog,IDC_FW3_CONTACTS);
    for (const auto& [key,image] : form.loadedPhotos)
        form.thumbnails.at(key) = add_thumbnail(form,list,image);
    if (!form.loadedPhotos.empty()) InvalidateRect(list,nullptr,FALSE);
    form.loadedPhotos.clear();
    start_contact_photos(dialog,form);
    show_book_status(dialog,form);
}

void display_contact(Form& form,NMLVDISPINFOW& notice) {
    auto& item = notice.item;
    const auto* hit = contact_at(form,item.iItem);
    if (!hit) return;
    const auto& c = *hit;
    if ((item.mask & LVIF_IMAGE) && item.iSubItem == 0) item.iImage = thumbnail(form,notice.hdr.hwndFrom,c.photo);
    if (!(item.mask & LVIF_TEXT) || item.cchTextMax <= 0 || !item.pszText) return;
    std::wstring_view value;
    std::wstring phones;
    switch(item.iSubItem) {
    case 1: value = c.name; break;
    case 2: value = c.email; break;
    case 3: value = c.organization.empty() ? c.company : c.organization; break;
    case 4:
        if (c.phone1.empty()) value = c.phone2;
        else if (c.phone2.empty()) value = c.phone1;
        else { phones = c.phone1 + L" / " + c.phone2; value = phones; }
        break;
    case 5:
        if (form.recipients) {
            constexpr const wchar_t* names[]{L"받는 사람",L"참조",L"숨은 참조"};
            for (size_t i=0; i<form.recipients->size(); ++i)
                if (std::ranges::any_of((*form.recipients)[i],[&](const Contact& candidate) {
                    return contacts::same_address(candidate.email,c.email);
                })) { value = names[i]; break; }
        }
        break;
    }
    const auto count = std::min(value.size(),static_cast<size_t>(item.cchTextMax-1));
    if (count) std::copy_n(value.data(),count,item.pszText);
    item.pszText[count] = L'\0';
}

INT_PTR CALLBACK procedure(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    auto* form = reinterpret_cast<Form*>(GetWindowLongPtrW(dialog,DWLP_USER));
    try {
        if (message == WM_INITDIALOG) {
            form = reinterpret_cast<Form*>(lp);
            SetWindowLongPtrW(dialog,DWLP_USER,reinterpret_cast<LONG_PTR>(form));
            form->appearance.apply(dialog,GetDpiForWindow(dialog));
            const auto& core = form->appearance.core;
            const auto filter = GetDlgItem(dialog,IDC_FW3_CONTACT_FILTER);
            SendMessageW(filter,EM_SETLIMITTEXT,320,0);
            SendMessageW(filter,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"이름, 메일 주소, 소속, 전화번호 검색"));
            style_dialog_field(filter,core);
            const auto list = GetDlgItem(dialog,IDC_FW3_CONTACTS);
            ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
            for (const auto& [index,label,width] : {std::tuple{0,L"사진",42},std::tuple{1,L"이름",126},
                    std::tuple{2,L"메일 주소",208},std::tuple{3,L"소속",103},std::tuple{4,L"전화번호",82}}) {
                LVCOLUMNW column{LVCF_TEXT | LVCF_WIDTH};
                column.pszText = const_cast<wchar_t*>(label);
                column.cx = core.px(width);
                ListView_InsertColumn(list,index,&column);
            }
            if (form->recipients) {
                LVCOLUMNW column{LVCF_TEXT | LVCF_WIDTH};
                column.pszText = const_cast<wchar_t*>(L"수신 구분");
                column.cx = core.px(94);
                ListView_InsertColumn(list,5,&column);
            }
            form->order.show(list);
            constexpr std::array icons{ToolIcon::mailAccount};
            form->images = make_tool_images(list,core,icons,32);
            if (form->images) ListView_SetImageList(list,form->images,LVSIL_SMALL);
            (void)style_list(core,list);
            const bool profiling = profile_list_input(list,"address_book");
            defer_list_keyboard_paint(list);
            for (const auto& [id,icon] : {MenuIcon{IDC_FW3_CONTACT_NEW,ToolIcon::add},
                    MenuIcon{IDC_FW3_CONTACT_SAVE,ToolIcon::edit},MenuIcon{IDC_FW3_CONTACT_DELETE,ToolIcon::remove},
                    MenuIcon{IDC_FW3_CONTACT_PREVIOUS,ToolIcon::previous},MenuIcon{IDC_FW3_CONTACT_NEXT,ToolIcon::next},
                    MenuIcon{IDOK,ToolIcon::apply},MenuIcon{IDCANCEL,ToolIcon::close}})
                (void)style_tool_button(GetDlgItem(dialog,id),core,icon);
            if (form->recipients) {
                for (const auto& [id,icon] : {MenuIcon{IDC_FW3_PICK_TO,ToolIcon::add},
                        MenuIcon{IDC_FW3_PICK_CC,ToolIcon::add},MenuIcon{IDC_FW3_PICK_BCC,ToolIcon::add},
                        MenuIcon{IDC_FW3_PICK_REMOVE,ToolIcon::remove}})
                    (void)style_tool_button(GetDlgItem(dialog,id),core,icon);
                update_recipient_summary(dialog,*form->recipients);
            }
            if (!form->choose) ShowWindow(GetDlgItem(dialog,IDOK),SW_HIDE);
            reload(dialog,*form,form->initialAddress,form->initialAddress.empty() ? std::optional<size_t>{0} : std::nullopt);
            if (profiling) {
                SetFocus(list);
                return FALSE;
            }
            return TRUE;
        }
        if (!form) return FALSE;
        if (form->modeless && message == WM_CLOSE) { DestroyWindow(dialog); return TRUE; }
        if (message == WM_NCDESTROY && form->modelessSlot) {
            SetWindowLongPtrW(dialog,DWLP_USER,0);
            *form->modelessSlot = nullptr;
            delete form;
            return FALSE;
        }
        if (message == contactsLoaded) { finish_reload(dialog,*form); return TRUE; }
        if (message == contactSelectionChanged) {
            form->selectionUpdateQueued = false;
            update_buttons(dialog,*form);
            return TRUE;
        }
        if (message == contactFilterReady) { finish_contact_filter(dialog,*form,wp); return TRUE; }
        if (message == contactPhotosRequested) { start_contact_photos(dialog,*form); return TRUE; }
        if (message == contactPhotosReady) { finish_contact_photos(dialog,*form); return TRUE; }
        if (message == WM_TIMER && wp == contactSearchTimer) {
            apply_filter(dialog,*form);
            reload_pending(dialog,*form);
            return TRUE;
        }
        if (message == addressBookUpdated) {
            form->updating = wp != 0;
            form->reloadPending |= lp != 0;
            reload_pending(dialog,*form);
            show_book_status(dialog,*form);
            return TRUE;
        }
        UINT id = LOWORD(wp);
        if (message == WM_NOTIFY) {
            const auto* header = reinterpret_cast<const NMHDR*>(lp);
            if (header->idFrom != IDC_FW3_CONTACTS) return FALSE;
            switch (header->code) {
            case LVN_COLUMNCLICK: {
                const auto& column = *reinterpret_cast<const NMLISTVIEW*>(header);
                if (column.iSubItem > static_cast<int>(contacts::ContactSort::phone) ||
                    form->readWorker.joinable() || form->filterWorker.joinable()) return TRUE;
                if (form->order.click(header->hwndFrom,*header)) {
                    KillTimer(dialog,contactSearchTimer);
                    form->searchQueued = false;
                    reload(dialog,*form,{},size_t{0});
                }
                return TRUE;
            }
            case LVN_GETDISPINFOW: display_contact(*form,*reinterpret_cast<NMLVDISPINFOW*>(lp)); return TRUE;
            case LVN_GETINFOTIPW: {
                const auto& tip = *reinterpret_cast<NMLVGETINFOTIPW*>(lp);
                if (const auto* contact = contact_at(*form,tip.iItem))
                    wcsncpy_s(tip.pszText,tip.cchTextMax,contact->email.c_str(),_TRUNCATE);
                return TRUE;
            }
            case LVN_ITEMCHANGED: case LVN_ODSTATECHANGED:
                if (!form->selectionUpdateQueued) {
                    form->selectionUpdateQueued = PostMessageW(dialog,contactSelectionChanged,0,0) != FALSE;
                    if (!form->selectionUpdateQueued) update_buttons(dialog,*form);
                }
                return TRUE;
            case NM_DBLCLK:
                id = form->recipients ? static_cast<UINT>(IDC_FW3_PICK_TO+form->initialField) :
                    form->choose ? IDOK : IDC_FW3_CONTACT_SAVE;
                break;
            default: return FALSE;
            }
        } else if (message != WM_COMMAND) return FALSE;
        if (id == IDC_FW3_CONTACT_FILTER) {
            if (!form->readWorker.joinable() && HIWORD(wp) == EN_CHANGE) {
                form->searchQueued = form->filtering = true;
                form->acceptFilterResult = false;
                ++form->filterRevision;
                if (form->filterWorker.joinable()) form->filterWorker.request_stop();
                EnableWindow(GetDlgItem(dialog,IDC_FW3_CONTACT_NEW),FALSE);
                update_buttons(dialog,*form);
                show_book_status(dialog,*form);
                if (!SetTimer(dialog,contactSearchTimer,120,nullptr)) apply_filter(dialog,*form);
            }
            return TRUE;
        }
        if (form->searchQueued && id == IDOK && form->choose &&
            GetFocus() == GetDlgItem(dialog,IDC_FW3_CONTACT_FILTER))
            apply_filter(dialog,*form);
        if ((form->filterWorker.joinable() || (form->filtering && form->readWorker.joinable())) &&
            id == IDOK && form->choose &&
            GetFocus() == GetDlgItem(dialog,IDC_FW3_CONTACT_FILTER)) {
            form->acceptFilterResult = true;
            return TRUE;
        }
        if ((form->filtering || form->readWorker.joinable() || form->filterWorker.joinable()) && id != IDCANCEL) return TRUE;
        if (id == IDC_FW3_CONTACT_PREVIOUS || id == IDC_FW3_CONTACT_NEXT) {
            const auto total = form->pagedTotal.value_or(form->visible_count());
            auto start = form->pageStart;
            if (id == IDC_FW3_CONTACT_PREVIOUS && start) start -= contactsPerPage;
            else if (id == IDC_FW3_CONTACT_NEXT && start+contactsPerPage < total) start += contactsPerPage;
            else return TRUE;
            if (form->pagedTotal) reload(dialog,*form,{},start);
            else show_page(dialog,*form,start);
            return TRUE;
        }
        const auto list = GetDlgItem(dialog,IDC_FW3_CONTACTS);
        if (id == IDOK && form->choose && GetFocus() == GetDlgItem(dialog,IDC_FW3_CONTACT_FILTER) &&
            form->pagedTotal.value_or(form->visible_count()) == 1)
            ListView_SetItemState(list,0,LVIS_SELECTED | LVIS_FOCUSED,LVIS_SELECTED | LVIS_FOCUSED);
        const auto* selected = ListView_GetSelectedCount(GetDlgItem(dialog,IDC_FW3_CONTACTS)) == 1 ?
            selection(dialog,*form) : nullptr;
        if (id == IDCANCEL) {
            if (form->modeless) DestroyWindow(dialog);
            else EndDialog(dialog,IDCANCEL);
        }
        else if (form->recipients && id >= IDC_FW3_PICK_TO && id <= IDC_FW3_PICK_REMOVE) {
            stage_recipients(dialog,*form,id == IDC_FW3_PICK_REMOVE ? std::nullopt : std::optional<size_t>(id-IDC_FW3_PICK_TO));
        } else if (id == IDOK && form->recipients) {
            if (std::ranges::all_of(*form->recipients,[](const auto& group) { return group.empty(); }))
                stage_recipients(dialog,*form,form->initialField);
            if (std::ranges::any_of(*form->recipients,[](const auto& group) { return !group.empty(); }))
                EndDialog(dialog,IDOK);
        }
        else if (id == IDC_FW3_CONTACT_NEW || (id == IDC_FW3_CONTACT_SAVE && selected)) {
            const auto email = show_details(dialog,form->appearance.core.theme(),
                id == IDC_FW3_CONTACT_NEW ? Contact{} : *selected,
                id == IDC_FW3_CONTACT_NEW ? std::wstring{} : selected->email);
            if (!email.empty()) {
                form->pendingReloadAddress = email;
                form->reloadPending = true;
                reload_pending(dialog,*form);
            }
        } else if (id == IDC_FW3_CONTACT_DELETE && selected) {
            const auto email = selected->email;
            if (MessageBoxW(dialog,L"선택한 연락처를 삭제할까요?",L"주소록",
                    MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDYES) {
                contacts::edit(email,nullptr);
                form->reloadPending = true;
                reload_pending(dialog,*form);
            }
        } else if (id == IDOK && form->choose && selected) {
            form->result = selected->email;
            EndDialog(dialog,IDOK);
        } else return FALSE;
        return TRUE;
    } catch (const std::exception&) {
        show_book_error(dialog);
        if (message == WM_INITDIALOG) {
            if (form && form->modeless) PostMessageW(dialog,WM_CLOSE,0,0);
            else EndDialog(dialog,IDCANCEL);
        }
        return TRUE;
    }
}
}

std::wstring show_address_book(HWND owner,Theme theme,bool pickAddress,std::wstring_view initialAddress) {
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&controls);
    Form form{DialogAppearance(theme),pickAddress,{},{},std::wstring(initialAddress)};
    if (DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_FW3_ADDRESS_BOOK),owner,
        procedure,reinterpret_cast<LPARAM>(&form)) == -1) show_book_error(owner);
    return std::move(form.result);
}

void open_address_book(HWND owner,Theme theme,HWND& window) {
    if (window) {
        if (IsIconic(window)) ShowWindow(window,SW_RESTORE);
        SetForegroundWindow(window);
        return;
    }
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&controls);
    auto form = std::unique_ptr<Form>(new Form{DialogAppearance(theme),false});
    form->modeless = true;
    window = CreateDialogParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_FW3_ADDRESS_BOOK),
        owner,procedure,reinterpret_cast<LPARAM>(form.get()));
    if (!window) { show_book_error(owner); return; }
    form.release()->modelessSlot = &window;
    ShowWindow(window,SW_SHOW);
}

void update_address_book(HWND window,bool updating,bool changed) {
    if (window) SendMessageW(window,addressBookUpdated,updating,changed);
}

SelectedRecipients pick_mail_recipients(HWND owner,Theme theme,size_t initialField) {
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&controls);
    Form form{DialogAppearance(theme),true};
    form.recipients.emplace();
    form.initialField = std::min(initialField,form.recipients->size()-1);
    const auto result = DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_FW3_RECIPIENT_PICKER),owner,
        procedure,reinterpret_cast<LPARAM>(&form));
    if (result == -1) show_book_error(owner);
    return result == IDOK ? std::move(*form.recipients) : SelectedRecipients{};
}

void append_contact_rtf(std::string& rtf,const Contact& contact,std::wstring_view label) {
    constexpr char digits[] = "0123456789abcdef";
    rtf += "{\\field{\\*\\fldinst HYPERLINK \"fw3-contact:";
    for (const auto c : contact.email) {
        rtf += digits[(c >> 4) & 15];
        rtf += digits[c & 15];
    }
    rtf += "\"}{\\fldrslt{\\f1\\ul ";
    append_rtf_text(rtf,label);
    rtf += "}}}";
}

int mail_address_line_height(const Context& context) noexcept {
    return context.px(context.body_text_size() + 10);
}

void show_mail_addresses(HWND control,const Context& context,std::span<const MailAddressField> fields) {
    const auto color = context.colors().accent;
    auto rtf = std::string("{\\rtf1\\ansi\\deff0\\uc1{\\fonttbl{\\f0\\fnil Segoe UI;}") +
        contactRtfFont + "}{\\colortbl;\\red" +
        std::to_string(GetRValue(color)) + "\\green" + std::to_string(GetGValue(color)) +
        "\\blue" + std::to_string(GetBValue(color)) + ";}\\f0\\fs" +
        std::to_string(MulDiv(context.body_text_size(),3,2));
    const auto line = "\\pard\\sl-" + std::to_string((context.body_text_size() + 10) * 15) + "\\slmult0\\li";
    for (const auto& field : fields) {
        if (&field != fields.data()) rtf += "\\par ";
        int indent = 0;
        if (const auto dc = GetDC(control)) {
            const auto previous = SelectObject(dc,context.font());
            SIZE label{};
            if (GetTextExtentPoint32W(dc,field.prefix.data(),static_cast<int>(field.prefix.size()),&label))
                indent = MulDiv(label.cx,1440,context.dpi());
            SelectObject(dc,previous);
            ReleaseDC(control,dc);
        }
        rtf += line + std::to_string(indent) + "\\fi-" + std::to_string(indent) + " ";
        append_rtf_text(rtf,field.prefix);
        const auto values = contacts::parse(field.addresses,true);
        if (values.empty()) append_rtf_text(rtf,field.addresses);
        for (size_t i = 0; i < values.size(); ++i) {
            if (i) rtf += ", ";
            if (values[i].email.empty()) {
                append_rtf_text(rtf,values[i].name);
                continue;
            }
            rtf += "{\\cf1 ";
            append_contact_rtf(rtf,values[i],contacts::label(values[i]));
            rtf += '}';
        }
    }
    rtf += '}';
    std::string_view remaining(rtf);
    EDITSTREAM stream{reinterpret_cast<DWORD_PTR>(&remaining),0,stream_addresses};
    SendMessageW(control,EM_STREAMIN,SF_RTF,reinterpret_cast<LPARAM>(&stream));
    if (stream.dwError) {
        std::wstring plain;
        for (const auto& field : fields) {
            if (!plain.empty()) plain += L"\r\n";
            plain += field.prefix;
            plain += field.addresses;
        }
        SetWindowTextW(control,plain.c_str());
    }
    SendMessageW(control,EM_SETSEL,0,0);
}

void show_mail_addresses(HWND control,const Context& context,std::wstring_view prefix,std::wstring_view header) {
    const MailAddressField field{prefix,header};
    show_mail_addresses(control,context,std::span(&field,1));
}

std::wstring mail_link_target(HWND control,CHARRANGE bounds) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IRichEditOle> ole;
    ComPtr<ITextDocument2> document;
    ComPtr<ITextRange2> range;
    if (!SendMessageW(control,EM_GETOLEINTERFACE,0,reinterpret_cast<LPARAM>(ole.GetAddressOf())) ||
        !ole || FAILED(ole.As(&document)) ||
        FAILED(document->Range2(bounds.cpMin,bounds.cpMax,range.GetAddressOf())) || !range) return {};
    BSTR raw{};
    if (FAILED(range->GetURL(&raw)) || !raw) return {};
    const std::wstring result(raw,SysStringLen(raw));
    SysFreeString(raw);
    return result;
}

std::wstring mail_contact_email(std::wstring_view target) {
    const auto pos = target.find(linkPrefix);
    if (pos == target.npos) return {};
    target.remove_prefix(pos + linkPrefix.size());
    target = target.substr(0,target.find_first_not_of(L"0123456789abcdef"));
    if (target.empty() || target.size() > 508 || target.size() % 2) return {};
    std::wstring email;
    for (size_t i = 0; i < target.size(); i += 2) {
        const auto hex = [](wchar_t c) { return c >= L'a' ? c - L'a' + 10 : c - L'0'; };
        email += static_cast<wchar_t>(16 * hex(target[i]) + hex(target[i + 1]));
    }
    if (!contacts::valid_email(email)) return {};
    return email;
}

bool activate_mail_contact(HWND owner,Theme theme,std::wstring_view target) {
    const auto email = mail_contact_email(target);
    if (email.empty()) return false;
    Contact contact;
    contact.email = email;
    if (auto found = contacts::find(email)) contact = std::move(*found);
    (void)show_details(owner,theme,std::move(contact),email);
    return true;
}
}
