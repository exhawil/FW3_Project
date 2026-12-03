#include "Fw3AddressBook.hpp"
#include "Fw3AddressBookIds.h"
#include "Fw3Data.hpp"
#include "Fw3DocumentUi.hpp"
#include <wincodec.h>
#include <map>
#include <richedit.h>
#include <richole.h>
#include <tom.h>
#include <wrl/client.h>
#include <cstring>

#include <algorithm>
#include <array>
#include <cstdint>
#include <set>
#include <stdexcept>
#include <tuple>
#include <vector>

namespace fw3::ui {
namespace {
using contacts::Contact;
constexpr std::wstring_view linkPrefix = L"fw3-contact:";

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
    std::map<std::wstring,int> thumbnails;
    std::optional<SelectedRecipients> recipients;
    size_t initialField{};
    ~Form() { if (images) ImageList_Destroy(images); }
};

const Contact* selection(HWND dialog,const Form& form) {
    const auto index = ListView_GetNextItem(GetDlgItem(dialog,IDC_FW3_CONTACTS),-1,LVNI_SELECTED);
    return index >= 0 && static_cast<size_t>(index) < form.contacts.size() ? &form.contacts[index] : nullptr;
}

void update_buttons(HWND dialog,const Form& form) {
    const auto count = ListView_GetSelectedCount(GetDlgItem(dialog,IDC_FW3_CONTACTS));
    const bool selected = count == 1 && selection(dialog,form);
    for (const auto id : {IDC_FW3_CONTACT_SAVE,IDC_FW3_CONTACT_DELETE}) set_tool_button_enabled(GetDlgItem(dialog,id),selected);
    if (!form.recipients) {
        set_tool_button_enabled(GetDlgItem(dialog,IDOK),selected && form.choose);
        return;
    }
    for (const auto id : {IDC_FW3_PICK_TO,IDC_FW3_PICK_CC,IDC_FW3_PICK_BCC,IDC_FW3_PICK_REMOVE})
        set_tool_button_enabled(GetDlgItem(dialog,id),count != 0);
    set_tool_button_enabled(GetDlgItem(dialog,IDOK),count ||
        std::ranges::any_of(*form.recipients,[](const auto& group) { return !group.empty(); }));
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
        if (static_cast<size_t>(at) >= form.contacts.size()) continue;
        const auto& contact = form.contacts[at];
        if (emails.insert(key(contact.email)).second) picked.push_back(&contact);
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

void reload(HWND dialog,Form& form,std::wstring_view address = {}) {
    const auto list = GetDlgItem(dialog,IDC_FW3_CONTACTS);
    ListView_SetItemState(list,-1,0,LVIS_SELECTED | LVIS_FOCUSED);
    form.contacts = contacts::read();
    std::ranges::sort(form.contacts,[](const Contact& a,const Contact& b) {
        const auto& first = a.name.empty() ? a.email : a.name;
        const auto& second = b.name.empty() ? b.email : b.name;
        return _wcsicmp(first.c_str(),second.c_str()) < 0;
    });
    ListView_SetItemCountEx(list,static_cast<int>(form.contacts.size()),0);
    const auto found = std::ranges::find_if(form.contacts,[&](const auto& c) {return contacts::same_address(c.email,address);});
    if (found != form.contacts.end()) {
        const auto index = static_cast<int>(found - form.contacts.begin());
        ListView_SetItemState(list,index,LVIS_SELECTED | LVIS_FOCUSED,LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list,index,FALSE);
    }
    InvalidateRect(list,nullptr,FALSE);
    update_buttons(dialog,form);
}

int thumbnail(Form& form,HWND list,std::wstring_view key) {
    if (key.empty() || !form.images) return 0;
    const auto [it,inserted] = form.thumbnails.try_emplace(std::wstring(key),0);
    if (!inserted) return it->second;
    const auto image = stored_picture(key);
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
    if (bitmap && buffer) {
        const auto previous = SelectObject(buffer,bitmap);
        fill(buffer,{0,0,width,height},form.appearance.core.colors().surface);
        image.paint(buffer,{0,0,width,height});
        GdiFlush();
        for (int i = 0; i < width * height; ++i) static_cast<DWORD*>(pixels)[i] |= 0xff000000;
        SelectObject(buffer,previous);
        it->second = std::max(0,ImageList_Add(form.images,bitmap,nullptr));
    }
    if (buffer) DeleteDC(buffer);
    if (bitmap) DeleteObject(bitmap);
    ReleaseDC(list,dc);
    return it->second;
}

void display_contact(Form& form,NMLVDISPINFOW& notice) {
    auto& item = notice.item;
    if (item.iItem < 0 || static_cast<size_t>(item.iItem) >= form.contacts.size()) return;
    const auto& c = form.contacts[item.iItem];
    if ((item.mask & LVIF_IMAGE) && item.iSubItem == 0) item.iImage = thumbnail(form,notice.hdr.hwndFrom,c.photo);
    if (!(item.mask & LVIF_TEXT) || item.cchTextMax <= 0 || !item.pszText) return;
    std::wstring value;
    switch(item.iSubItem) {
    case 1: value = c.name.empty() ? c.email : c.name; break;
    case 2: value = c.organization.empty() ? c.company : c.organization; break;
    case 3: value = c.phone1.empty() ? c.phone2 : c.phone2.empty() ? c.phone1 : c.phone1 + L" / " + c.phone2; break;
    case 4:
        if (form.recipients) {
            constexpr const wchar_t* names[]{L"받는 사람",L"참조",L"숨은 참조"};
            for (size_t i=0; i<form.recipients->size(); ++i)
                if (std::ranges::any_of((*form.recipients)[i],[&](const Contact& candidate) {
                    return contacts::same_address(candidate.email,c.email);
                })) { value = names[i]; break; }
        }
        break;
    }
    wcsncpy_s(item.pszText,item.cchTextMax,value.c_str(),_TRUNCATE);
}

INT_PTR CALLBACK procedure(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    auto* form = reinterpret_cast<Form*>(GetWindowLongPtrW(dialog,DWLP_USER));
    try {
        if (message == WM_INITDIALOG) {
            form = reinterpret_cast<Form*>(lp);
            SetWindowLongPtrW(dialog,DWLP_USER,reinterpret_cast<LONG_PTR>(form));
            form->appearance.apply(dialog,GetDpiForWindow(dialog));
            const auto& core = form->appearance.core;
            const auto list = GetDlgItem(dialog,IDC_FW3_CONTACTS);
            ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
            for (const auto& [index,label,width] : {std::tuple{0,L"사진",56},std::tuple{1,L"이름",125},
                    std::tuple{2,L"소속",162},std::tuple{3,L"전화번호",186}}) {
                LVCOLUMNW column{LVCF_TEXT | LVCF_WIDTH};
                column.pszText = const_cast<wchar_t*>(label);
                column.cx = core.px(width);
                ListView_InsertColumn(list,index,&column);
            }
            if (form->recipients) {
                LVCOLUMNW column{LVCF_TEXT | LVCF_WIDTH};
                column.pszText = const_cast<wchar_t*>(L"수신 구분");
                column.cx = core.px(100);
                ListView_InsertColumn(list,4,&column);
            }
            constexpr std::array icons{ToolIcon::mailAccount};
            form->images = make_tool_images(list,core,icons,32);
            if (form->images) ListView_SetImageList(list,form->images,LVSIL_SMALL);
            (void)style_list(core,list);
            for (const auto& [id,icon] : {MenuIcon{IDC_FW3_CONTACT_NEW,ToolIcon::add},
                    MenuIcon{IDC_FW3_CONTACT_SAVE,ToolIcon::edit},MenuIcon{IDC_FW3_CONTACT_DELETE,ToolIcon::remove},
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
            reload(dialog,*form,form->initialAddress);
            return TRUE;
        }
        if (!form) return FALSE;
        UINT id = LOWORD(wp);
        if (message == WM_NOTIFY) {
            const auto* header = reinterpret_cast<const NMHDR*>(lp);
            if (header->idFrom != IDC_FW3_CONTACTS) return FALSE;
            switch (header->code) {
            case LVN_GETDISPINFOW: display_contact(*form,*reinterpret_cast<NMLVDISPINFOW*>(lp)); return TRUE;
            case LVN_GETINFOTIPW: {
                const auto& tip = *reinterpret_cast<NMLVGETINFOTIPW*>(lp);
                if (tip.iItem >= 0 && static_cast<size_t>(tip.iItem) < form->contacts.size())
                    wcsncpy_s(tip.pszText,tip.cchTextMax,form->contacts[tip.iItem].email.c_str(),_TRUNCATE);
                return TRUE;
            }
            case LVN_ITEMCHANGED: case LVN_ODSTATECHANGED: update_buttons(dialog,*form); return TRUE;
            case NM_DBLCLK:
                id = form->recipients ? static_cast<UINT>(IDC_FW3_PICK_TO+form->initialField) :
                    form->choose ? IDOK : IDC_FW3_CONTACT_SAVE;
                break;
            default: return FALSE;
            }
        } else if (message != WM_COMMAND) return FALSE;
        const auto* selected = ListView_GetSelectedCount(GetDlgItem(dialog,IDC_FW3_CONTACTS)) == 1 ?
            selection(dialog,*form) : nullptr;
        if (id == IDCANCEL) EndDialog(dialog,IDCANCEL);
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
            if (!email.empty()) reload(dialog,*form,email);
        } else if (id == IDC_FW3_CONTACT_DELETE && selected) {
            if (MessageBoxW(dialog,L"선택한 연락처를 삭제할까요?",L"주소록",
                    MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDYES) {
                contacts::edit(selected->email,nullptr);
                reload(dialog,*form);
            }
        } else if (id == IDOK && form->choose && selected) {
            form->result = selected->email;
            EndDialog(dialog,IDOK);
        } else return FALSE;
        return TRUE;
    } catch (const std::exception&) {
        show_book_error(dialog);
        if (message == WM_INITDIALOG) EndDialog(dialog,IDCANCEL);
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

void show_mail_addresses(HWND control,const Context& context,std::wstring_view prefix,std::wstring_view header) {
    auto values = contacts::parse(header,true);
    int indent = 0;
    if (const auto dc = GetDC(control)) {
        const auto previous = SelectObject(dc,context.font());
        SIZE label{};
        if (GetTextExtentPoint32W(dc,prefix.data(),static_cast<int>(prefix.size()),&label))
            indent = MulDiv(label.cx,1440,context.dpi());
        SelectObject(dc,previous);
        ReleaseDC(control,dc);
    }
    const auto color = context.colors().accent;
    auto rtf = std::string("{\\rtf1\\ansi\\deff0\\uc1{\\fonttbl{\\f0\\fnil Segoe UI;}") +
        contactRtfFont + "}{\\colortbl;\\red" +
        std::to_string(GetRValue(color)) + "\\green" + std::to_string(GetGValue(color)) +
        "\\blue" + std::to_string(GetBValue(color)) + ";}\\f0\\fs" +
        std::to_string(MulDiv(context.body_text_size(),3,2)) + "\\sl-" +
        std::to_string((context.body_text_size() + 10) * 15) + "\\slmult0\\li" +
        std::to_string(indent) + "\\fi-" + std::to_string(indent) + " ";
    append_rtf_text(rtf,prefix);
    if (values.empty()) append_rtf_text(rtf,header);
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
    rtf += '}';
    std::string_view remaining(rtf);
    EDITSTREAM stream{reinterpret_cast<DWORD_PTR>(&remaining),0,stream_addresses};
    SendMessageW(control,EM_STREAMIN,SF_RTF,reinterpret_cast<LPARAM>(&stream));
    if (stream.dwError) SetWindowTextW(control,(std::wstring(prefix) + std::wstring(header)).c_str());
    SendMessageW(control,EM_SETSEL,0,0);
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

bool activate_mail_contact(HWND owner,Theme theme,std::wstring_view target) {
    const auto pos = target.find(linkPrefix);
    if (pos == target.npos) return false;
    target.remove_prefix(pos + linkPrefix.size());
    target = target.substr(0,target.find_first_not_of(L"0123456789abcdef"));
    if (target.empty() || target.size() > 508 || target.size() % 2) return false;
    std::wstring email;
    for (size_t i = 0; i < target.size(); i += 2) {
        const auto hex = [](wchar_t c) { return c >= L'a' ? c - L'a' + 10 : c - L'0'; };
        email += static_cast<wchar_t>(16 * hex(target[i]) + hex(target[i + 1]));
    }
    if (!contacts::valid_email(email)) return false;
    const auto entries = contacts::read();
    const auto found = std::ranges::find_if(entries,[&](const auto& contact) {
        return contacts::same_address(contact.email,email);
    });
    Contact contact;
    contact.email = email;
    if (found != entries.end()) contact = *found;
    (void)show_details(owner,theme,std::move(contact),email);
    return true;
}
}
