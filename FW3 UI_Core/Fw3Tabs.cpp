// Size tuning stays inside the statically linked UI translation unit.
#if defined(_MSC_VER) && !defined(_DEBUG)
#pragma optimize("s", on)
#endif

#include "Fw3Tabs.hpp"
#include "Fw3Paint.hpp"

#include <algorithm>
#include <cwchar>
#include <oleacc.h>
#include <new>
#include <memory>
#pragma comment(lib,"oleaut32.lib")
#include <uxtheme.h>
#include <windowsx.h>

namespace fw3::ui {
namespace {
constexpr int tabWidth = 156;
constexpr int closeInset = 10;
constexpr int statusSide = 7;
constexpr UINT_PTR tabSubclass = 1;
thread_local HWND selectingTab{};

struct Caption {
    wchar_t local[260];
    std::unique_ptr<wchar_t[]> buffer;
    const wchar_t* value=L"";
    bool complete{};

    bool read(HWND w,int index,TCITEMW& item,const wchar_t* expected=nullptr) noexcept {
        int size=static_cast<int>(std::size(local));
        auto* target=local;
        for (;;) {
            target[0]=0;
            item.pszText=target;
            item.cchTextMax=size;
            if (!TabCtrl_GetItem(w,index,&item)) return false;
            if (item.pszText!=target) return true;
            target[size-1]=0;
            value=target;
            // A full buffer is ambiguous. Leave room for a distinguishing
            // character after the expected title, as well as the terminator.
            const auto used=static_cast<int>(std::wcslen(target));
            if (used<size-1) {
                complete=true;
                return true;
            }
            constexpr int maxSize=32770;
            if (size==maxSize) return true;
            if (expected) {
                if (std::wcsncmp(target,expected,used)!=0) return true;
                size=2+static_cast<int>(wcsnlen_s(expected,maxSize-2));
                if (size<=item.cchTextMax) return true;
            } else size=std::min(maxSize,size*4);
            auto next=std::unique_ptr<wchar_t[]>(new(std::nothrow) wchar_t[size]);
            if (!next) return true;
            buffer=std::move(next);
            value=L"";
            target=buffer.get();
        }
    }
};

// DrawText's path shortening repeatedly measures the entire remaining string.
// Bound that work to the visible prefix and the last component of long paths.
void compact_path(HDC dc,HFONT font,LONG width,const wchar_t*& title,wchar_t (&out)[132]) noexcept {
    const auto slash=std::wcsrchr(title,L'\\');
    if (width<=0 || (!slash && !std::wcschr(title,L'.'))) return;
    const auto old=SelectObject(dc,font);
    const auto* tail=slash;
    const auto* head=title;
    SIZE suffix{},dots{};
    GetTextExtentPoint32W(dc,L"…",1,&dots);
    const auto fits=[&] {
        const auto len=wcsnlen_s(tail,65);
        return len<=64 && GetTextExtentPoint32W(dc,tail,static_cast<int>(len),&suffix) &&
               suffix.cx+dots.cx<width;
    };
    if (!slash || !fits()) {
        head=slash ? slash+1 : title;
        const auto* dot=std::wcsrchr(head,L'.');
        tail=dot ? dot : head+std::wcslen(head);
        if (!fits()) {
            // An oversized extension cannot fit even without the basename.
            // Fall back to an end ellipsis on just the last component.
            SelectObject(dc,old);
            title=head;
            return;
        }
    }
    int count{};
    SIZE extent{};
    const int limit=static_cast<int>(std::min<ptrdiff_t>(64,tail-head));
    if (limit>0) GetTextExtentExPointW(dc,head,limit,width-suffix.cx-dots.cx,&count,nullptr,&extent);
    SelectObject(dc,old);
    if (head!=title && count==tail-head) {
        title=head;
        return;
    }
    if (count && IS_HIGH_SURROGATE(head[count-1])) --count;
    std::wmemcpy(out,head,count);
    out[count++]=L'…';
    wcscpy_s(out+count,std::size(out)-count,tail);
    title=out;
}

// Read the current native item on demand. Child IDs shift after insertion
// and removal, so a cached description per index could name the wrong file.
class TabDescriptions final : public IAccPropServer {
    LONG refs_=1;
    IAccPropServices* service_;
    HWND owner_;
public:
    TabDescriptions(IAccPropServices* service,HWND w) : service_(service),owner_(w) { service_->AddRef(); }
    ~TabDescriptions() { service_->Release(); }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** out) override {
        if (!out) return E_POINTER;
        *out=nullptr;
        if (iid!=IID_IUnknown && iid!=__uuidof(IAccPropServer)) return E_NOINTERFACE;
        *out=static_cast<IAccPropServer*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs_); }
    ULONG STDMETHODCALLTYPE Release() override {
        const auto left=InterlockedDecrement(&refs_);
        if (!left) delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE GetPropValue(const BYTE* key,DWORD length,MSAAPROPID prop,
                                            VARIANT* value,BOOL* present) override {
        VariantInit(value);
        *present=FALSE;
        HWND w{};
        DWORD object{},child{};
        if (prop!=PROPID_ACC_DESCRIPTION ||
            FAILED(service_->DecomposeHwndIdentityString(key,length,&w,&object,&child)) ||
            w!=owner_ || object!=static_cast<DWORD>(OBJID_CLIENT) || !child || child>INT_MAX) return S_OK;
        TCITEMW item{};
        item.mask=TCIF_PARAM;
        if (!TabCtrl_GetItem(w,child-1,&item)) return S_OK;
        const auto status=static_cast<TabStatus>(item.lParam);
        if (status!=TabStatus::saved && status!=TabStatus::modified) return S_OK;
        value->bstrVal=SysAllocString(status==TabStatus::saved ? L"저장됨" : L"저장하지 않은 변경 사항");
        if (!value->bstrVal) return E_OUTOFMEMORY;
        value->vt=VT_BSTR;
        *present=TRUE;
        return S_OK;
    }
};

bool tab_descriptions(HWND w,bool enable) noexcept {
    const auto apartment=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    IAccPropServices* service{};
    HRESULT hr=CoCreateInstance(CLSID_AccPropServices,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&service));
    if (SUCCEEDED(hr)) {
        constexpr auto client=static_cast<DWORD>(OBJID_CLIENT);
        if (!enable) hr=service->ClearHwndProps(w,client,CHILDID_SELF,&PROPID_ACC_DESCRIPTION,1);
        else if (auto* server=new(std::nothrow) TabDescriptions(service,w)) {
            hr=service->SetHwndPropServer(w,client,CHILDID_SELF,&PROPID_ACC_DESCRIPTION,1,server,ANNO_CONTAINER);
            server->Release();
        } else hr=E_OUTOFMEMORY;
        service->Release();
    }
    if (SUCCEEDED(apartment)) CoUninitialize();
    return SUCCEEDED(hr);
}

// Keep just the two common document faces per UI thread. Text, focus, status
// and close buttons remain live. Limit storage even for oversized custom tabs.
struct DocumentFace {
    HDC source{};
    HBITMAP bitmap{};
    LONG width{}, height{};
    UINT dpi{};
    COLORREF canvas{}, face{}, edge{};

    ~DocumentFace() {
        if (source) DeleteDC(source);
        if (bitmap) DeleteObject(bitmap);
    }

    template<class Draw>
    bool paint(HDC dc, RECT r, UINT scale, COLORREF base, COLORREF bg, COLORREF line, Draw draw) noexcept {
        const LONG w = r.right-r.left, h = r.bottom-r.top;
        if (w<=0 || h<=0 || w>512 || h>96) return false;
        if (!source) source = CreateCompatibleDC(dc);
        if (!source) return false;
        if (width!=w || height!=h) {
            const auto next = CreateCompatibleBitmap(dc,w,h);
            if (!next) return false;
            const auto old = SelectObject(source,next);
            if (!old || old==HGDI_ERROR) {
                DeleteObject(next);
                return false;
            }
            if (bitmap) DeleteObject(bitmap);
            bitmap = next;
            width = w;
            height = h;
            dpi = 0;
        }
        if (!dpi || dpi!=scale || canvas!=base || face!=bg || edge!=line) {
            const RECT local{0,0,w,h};
            fill(source,local,base);
            draw(source,local);
            dpi = scale;
            canvas = base;
            face = bg;
            edge = line;
        }
        return BitBlt(dc,r.left,r.top,w,h,source,0,0,SRCCOPY) != FALSE;
    }
};
}

bool Tabs::create(HWND owner, HINSTANCE instance, UINT id, const Context& ui, TabKind kind) noexcept {
    ui_ = &ui;
    kind_ = kind;
    const DWORD sectionStyle = kind_ == TabKind::sections ? TCS_MULTILINE | TCS_RAGGEDRIGHT : 0;
    window_ = CreateWindowExW(0, WC_TABCONTROLW, kind_ == TabKind::sections ? L"작업 탭" : L"문서 탭",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS | WS_CLIPCHILDREN | TCS_FIXEDWIDTH | TCS_BUTTONS | sectionStyle,
        0, 0, 0, 0, owner, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), instance, nullptr);
    if (!window_) return false;
    if (!SetWindowSubclass(window_, procedure, tabSubclass, reinterpret_cast<DWORD_PTR>(this))) {
        DestroyWindow(window_);
        window_ = nullptr;
        return false;
    }
    appearance();
    return true;
}

void Tabs::appearance() noexcept {
    if (!window_) return;
    bar_ = {};
    barIndex_ = -1;
    (void)SetWindowTheme(window_, ui_->high_contrast() ? nullptr : L"", nullptr);
    ui_->set_font(window_);
    const int height=kind_==TabKind::sections?tab_strip_height:tab_strip_height-space::xs;
    TabCtrl_SetItemSize(window_, ui_->px(kind_ == TabKind::sections ? 132 : tabWidth),ui_->px(height));
    InvalidateRect(window_, nullptr, TRUE);
}

bool Tabs::insert(int index, const wchar_t* title, ToolIcon icon) noexcept {
    TCITEMW item{};
    item.mask = TCIF_TEXT;
    if(kind_==TabKind::sections){
        item.mask|=TCIF_PARAM;
        item.lParam=static_cast<LPARAM>(icon);
    }
    item.pszText = const_cast<wchar_t*>(title);
    const bool inserted = TabCtrl_InsertItem(window_, index, &item) >= 0;
    if (inserted && window_) InvalidateRect(window_, nullptr, FALSE);
    return inserted;
}

void Tabs::update(int index, const wchar_t* title, TabStatus status) noexcept {
    TCITEMW item{};
    item.mask = TCIF_TEXT | (kind_==TabKind::documents?TCIF_PARAM:0);
    // Editing often updates the toolbar without changing the document caption.
    // Compare against the native item so insertion and deletion need no shadow state.
    Caption current;
    if (!window_ || !current.read(window_,index,item,title)) return;
    const bool changed=kind_==TabKind::documents && item.lParam!=static_cast<LPARAM>(status);
    const bool sameTitle=title && current.complete && !std::wcscmp(current.value,title);
    if (sameTitle && !changed) return;
    if (sameTitle) item.mask=TCIF_PARAM;
    item.lParam = static_cast<LPARAM>(status);
    item.pszText = const_cast<wchar_t*>(title);
    if (!TabCtrl_SetItem(window_,index,&item) || !window_) return;
    RECT bounds{};
    if (tab_rect(index,bounds)) {
        if (sameTitle) {
            // Include both normal and focused outline widths.
            const int corner=ui_->px(statusSide)+ui_->px(2);
            bounds.left=bounds.right-corner;
            bounds.bottom=bounds.top+corner;
        }
        InvalidateRect(window_,&bounds,FALSE);
    }
    if (!sameTitle && index==hoverTab_ && tooltip_ && IsWindowVisible(tooltip_))
        SendMessageW(tooltip_,TTM_UPDATE,0,0);
    if (changed && descriptions_) NotifyWinEvent(EVENT_OBJECT_DESCRIPTIONCHANGE,window_,OBJID_CLIENT,index+1);
}

void Tabs::reset_pointer() noexcept {
    clear_tip();
    const bool captured = pressedClose_ >= 0 && GetCapture() == window_;
    releasingClose_ = false;
    hoverTab_ = hoverClose_ = pressedClose_ = -1;
    if (captured) ReleaseCapture();
}

void Tabs::erase(int index) noexcept {
    if (window_ && TabCtrl_DeleteItem(window_,index) && window_) InvalidateRect(window_,nullptr,FALSE);
}

void Tabs::select(int index) noexcept {
    if (selected() != index) TabCtrl_SetCurSel(window_, index);
}

int Tabs::selected() const noexcept {
    return TabCtrl_GetCurSel(window_);
}

int Tabs::face_height() const noexcept {
    RECT bounds{};
    if (!window_ || !tab_rect(0,bounds)) return 0;
    const auto face = detail::tab_face(*ui_,bounds);
    return face.bottom - face.top;
}

int Tabs::height() const noexcept {
    int height = ui_->px(tab_strip_height);
    // Document tabs occupy a single fixed-height row, even when scrolled.
    if (kind_ == TabKind::documents) return height;
    const int count = TabCtrl_GetItemCount(window_);
    for (int index = 0; index < count; ++index) {
        RECT bounds{};
        if (tab_rect(index, bounds)) height = std::max(height, int(bounds.bottom) + ui_->px(space::xs));
    }
    return height;
}

bool Tabs::tab_rect(int index, RECT& bounds) const noexcept {
    if (!TabCtrl_GetItemRect(window_, index, &bounds)) return false;
    if (kind_ == TabKind::documents) {
        bounds.top = ui_->px(space::xs / 2);
        bounds.bottom = ui_->px(tab_strip_height);
    }
    return true;
}

RECT Tabs::close_rect(RECT tab) const noexcept {
    tab = detail::tab_face(*ui_,tab);
    const int extent = ui_->px(20);
    const LONG top = tab.top + (tab.bottom - tab.top - extent) / 2;
    const LONG right = tab.right - ui_->px(closeInset);
    return {right - extent, top, right, top + extent};
}

// Resolve the final selection after the owner has handled TCN_SELCHANGE.
void Tabs::sync_bar() noexcept {
    const int index = selected();
    RECT bounds{};
    if (index < 0 || !tab_rect(index,bounds)) {
        barIndex_ = -1;
        bar_ = {};
        return;
    }
    const auto dest = detail::active_bar(*ui_,bounds);
    if (index == barIndex_ && EqualRect(&dest,&bar_.to)) return;
    const int previous = barIndex_;
    const auto oldLine = bar_.current;
    barIndex_ = index;
    // A scroll, wrap or DPI change invalidates the old coordinate space.
    if (previous >= 0 && previous != index && dest.top == bar_.to.top &&
        tab_rect(previous,bounds) && bounds.left == bar_.to.left &&
        IsWindowVisible(window_) && !ui_->high_contrast() && detail::BarSlide::enabled()) {
        if (bar_.start(window_,oldLine,dest)) return;
    }
    bar_.frameToken = 0;
    bar_.current = bar_.to = dest;
    // Native clicks invalidate the faces but may miss the underline. After
    // scrolling, copied pixels can survive even if both lines share an x.
    if (kind_==TabKind::documents) {
        RECT strip{};
        GetClientRect(window_,&strip);
        strip.top=dest.top;
        strip.bottom=dest.bottom;
        InvalidateRect(window_,&strip,FALSE);
    } else {
        if (!IsRectEmpty(&oldLine)) InvalidateRect(window_,&oldLine,FALSE);
        InvalidateRect(window_,&dest,FALSE);
    }
}

void Tabs::paint(HDC dc, const RECT& dirty, HDC output) const noexcept {
    RECT client{}, clip{};
    GetClientRect(window_, &client);
    // The reusable bitmap can be much larger than this update.
    if (!IntersectRect(&clip, &client, &dirty)) return;
    fill(dc, clip, ui_->colors().*background_);
    const int active = selected();
    const bool enabled = IsWindowEnabled(window_) != FALSE;
    // The underline has its own row. Never touch captions or icons for a slide frame.
    const auto barTop = ui_->px(tab_strip_height) - ui_->px(metrics::activeBarHeight);
    if (kind_ != TabKind::documents || clip.top < barTop) {
        const int count = TabCtrl_GetItemCount(window_);
        const int focused = enabled && GetFocus() == window_ &&
            !(SendMessageW(window_,WM_QUERYUISTATE,0,0) & UISF_HIDEFOCUS) ? TabCtrl_GetCurFocus(window_) : -1;
        const bool ordered = kind_ == TabKind::documents &&
            !(GetWindowLongPtrW(window_,GWL_EXSTYLE) & WS_EX_LAYOUTRTL);
        // Only single-row documents have monotone bounds. Ask the native control
        // for actual positions so scrolling, DPI and item spacing need no cache.
        int first = 0;
        if (ordered && count > 12) {
            RECT item{};
            if (tab_rect(0,item) && item.right <= clip.left) {
                int end = count;
                while (first < end) {
                    const int mid = first + (end-first)/2;
                    if (!tab_rect(mid,item)) break;
                    if (item.right <= clip.left) first = mid+1;
                    else end = mid;
                }
            }
        }
        for (int index = first; index < count; ++index) {
            RECT bounds{}, visible{};
            if (!tab_rect(index,bounds)) continue;
            if (ordered && bounds.left >= clip.right) break;
            const auto face = detail::tab_face(*ui_,bounds);
            // The buffered DC covers the bounding box. Only the destination
            // knows the exact update region between non-adjacent tabs.
            if (IntersectRect(&visible,&face,&clip) && RectVisible(output,&visible))
                paint_tab(dc,index,bounds,visible,index == active,index == focused,enabled);
        }
    }
    RECT bar{};
    if (active >= 0 && tab_rect(active,bar)) {
        bar = bar_.frameToken && active == barIndex_ ? bar_.current : detail::active_bar(*ui_,bar);
        RECT visible{};
        if (IntersectRect(&visible,&bar,&clip))
            fill(dc,visible,enabled ? ui_->colors().accent : ui_->colors().disabledText);
    }
}

void Tabs::paint_tab(HDC dc, int index, RECT bounds, RECT visible, bool active, bool focused, bool enabled) const noexcept {
    const auto& c = ui_->colors();
    const bool contrast = ui_->high_contrast();
    const bool over = enabled && index == hoverTab_;
    const bool section = kind_==TabKind::sections;
    const auto background = active && enabled ? (contrast ? c.accent : c.pressed) : over ? c.hover :
        section ? c.surface : c.subtle;
    const auto foreground = !enabled ? c.disabledText : active && contrast ? c.onAccent : active || over ? c.text : c.muted;
    const auto face = detail::tab_face(*ui_,bounds);
    const auto edge = focused ? c.focus : active && enabled && !contrast ? c.accent :
                      section || over ? c.line : background;
    const int radius = ui_->px(metrics::controlCorner + 1);
    const int stroke = ui_->px(focused ? 2 : 1);
    const auto draw = [&](HDC target,RECT r) {
        const auto outline = detail::rounded_face(target,r,*ui_,background,edge,radius,stroke);
        if (!section && !contrast) {
            // The document status flag shares a square corner with the top and right edges.
            fill(target,{r.right-radius,r.top,r.right,r.top+radius},outline);
            if (outline != background)
                fill(target,{r.right-radius,r.top+stroke,r.right-stroke,r.top+radius},background);
        }
    };
    thread_local DocumentFace faces[2];
    if (section || contrast || focused || over || !enabled ||
        !faces[active].paint(dc,face,ui_->dpi(),c.*background_,background,edge,draw)) draw(dc,face);
    const bool closable = !section && active;
    const auto close = close_rect(bounds);
    auto label = face;
    label.left += ui_->px(space::sm);
    label.right = closable ? close.left-ui_->px(space::xs) : bounds.right-ui_->px(space::md);
    const bool captionVisible=section || visible.left<label.right+ui_->px(2);
    const int side=ui_->px(statusSide);
    const bool flagVisible=!section && visible.right>bounds.right-stroke-side &&
        visible.top<bounds.top+stroke+side;
    TCITEMW text{};
    Caption title;
    if (captionVisible) {
        text.mask=TCIF_TEXT | TCIF_PARAM;
        title.read(window_,index,text);
    } else if (flagVisible) {
        text.mask=TCIF_PARAM;
        TabCtrl_GetItem(window_,index,&text);
    }
    const auto status = kind_==TabKind::documents ? static_cast<TabStatus>(text.lParam) : TabStatus::none;
    if (status == TabStatus::modified || status == TabStatus::saved) {
        const bool modified = status == TabStatus::modified;
        const auto color = !enabled ? c.disabledText : contrast ? foreground
                                                               : (modified ? c.error : c.positive);
        const LONG right = bounds.right - stroke, top = bounds.top + stroke;
        const auto diagonal = ((color & 0xfefefe) >> 1) + ((background & 0xfefefe) >> 1);
        for (int row = 0; row < side; ++row) {
            const LONG left = right-side+row;
            fill(dc,{left,top+row,right,top+row+1},color);
            if (!contrast) fill(dc,{left,top+row,left+1,top+row+1},diagonal);
        }
        if (contrast && !modified)
            for (int row = 0; row < side-3; ++row)
                fill(dc,{right-side+row+2,top+row+1,right-1,top+row+2},background);
    }
    if(kind_==TabKind::sections && static_cast<ToolIcon>(text.lParam)!=ToolIcon::none){
        const int size=ui_->px(metrics::commandIcon);
        draw_tool_icon(dc,*ui_,static_cast<ToolIcon>(text.lParam),
                       {label.left, (face.top+face.bottom-size)/2},foreground);
        label.left+=size+ui_->px(space::xs);
    }
    const auto type=active ? Type::strong : Type::body;
    const auto* caption=title.value;
    wchar_t shortened[132];
    if (captionVisible && !section && wcsnlen_s(caption,65)>64)
        compact_path(dc,ui_->font(type),label.right-label.left,caption,shortened);
    if (captionVisible) ui_->text(dc, label, caption, type, foreground,
        DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX |
        (std::wcschr(caption, L'\\') ? DT_PATH_ELLIPSIS : DT_END_ELLIPSIS));
    if (captionVisible && focused && !section) {
        auto focus = label;
        InflateRect(&focus,ui_->px(2),-ui_->px(2));
        // Anchor the dotted focus pattern to the control on partial paints.
        POINT viewport{},brush{};
        const bool anchored=GetViewportOrgEx(dc,&viewport) &&
            SetBrushOrgEx(dc,viewport.x,viewport.y,&brush);
        DrawFocusRect(dc,&focus);
        if (anchored) SetBrushOrgEx(dc,brush.x,brush.y,nullptr);
    }
    RECT intersection{};
    if (!closable || !IntersectRect(&intersection,&visible,&close)) return;

    const bool hot = enabled && index == hoverClose_;
    const bool pressed = hot && index == pressedClose_;
    const auto closeColor = !enabled ? c.disabledText : contrast ? c.onAccent
        : pressed ? c.accentPressed : hot ? c.error : c.muted;
    const int size = ui_->px(metrics::commandIcon);
    draw_tool_icon(dc,*ui_,ToolIcon::close,
        {close.left+(close.right-close.left-size)/2,close.top+(close.bottom-close.top-size)/2},closeColor);
}

int Tabs::hit_close(POINT point) const noexcept {
    if (kind_ != TabKind::documents || !IsWindowEnabled(window_)) return -1;
    const auto index = selected();
    RECT bounds{};
    if (index < 0 || !tab_rect(index, bounds) || !PtInRect(&bounds, point)) return -1;
    const auto close = close_rect(bounds);
    return PtInRect(&close,point) ? index : -1;
}

void Tabs::clear_tip() noexcept {
    if (!tooltip_) return;
    TTTOOLINFOW tool{sizeof(tool)};
    tool.hwnd=window_;
    tool.uId=1;
    const auto tip=tooltip_;
    tooltip_=nullptr;
    SendMessageW(tip,TTM_DELTOOLW,0,reinterpret_cast<LPARAM>(&tool));
}

void Tabs::start_tip(POINT point) noexcept {
    clear_tip();
    if (hoverTab_<0 || pressedClose_>=0 || !IsWindowEnabled(window_)) return;
    TTTOOLINFOW tool{sizeof(tool)};
    if (!tab_rect(hoverTab_,tool.rect)) return;
    if (hoverClose_>=0) tool.rect=close_rect(tool.rect);
    const auto root=GetAncestor(window_,GA_ROOT);
    if (!root || GetWindowThreadProcessId(root,nullptr)!=GetCurrentThreadId()) return;
    tooltip_=detail::shared_tooltip(root);
    if (!tooltip_) return;
    tool.hwnd=window_;
    tool.uId=1;
    tool.uFlags=TTF_SUBCLASS | TTF_TRANSPARENT;
    tool.lpszText=LPSTR_TEXTCALLBACKW;
    if (!SendMessageW(tooltip_,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool))) {
        tooltip_=nullptr;
        return;
    }
    // The subclass was attached after this first movement had arrived.
    MSG move{window_,WM_MOUSEMOVE,0,MAKELPARAM(point.x,point.y)};
    SendMessageW(tooltip_,TTM_RELAYEVENT,0,reinterpret_cast<LPARAM>(&move));
}

void Tabs::describe_tip(NMTTDISPINFOW& tip) noexcept {
    tip.lpszText=tip.szText;
    tip.szText[0]=0;
    if (hoverTab_<0 || pressedClose_>=0 || !IsWindowEnabled(window_)) return;
    if (hoverClose_>=0) {
        wcscpy_s(tip.szText,L"탭 닫기 (Ctrl+W)");
        return;
    }
    Caption title;
    TCITEMW item{};
    item.mask=TCIF_TEXT | TCIF_PARAM;
    RECT bounds{};
    if (!tab_rect(hoverTab_,bounds) || !title.read(window_,hoverTab_,item) || !*title.value) return;
    const bool active=selected()==hoverTab_;
    const bool section=kind_==TabKind::sections;
    const auto right=!section && active ? close_rect(bounds).left-ui_->px(space::xs)
                                         : bounds.right-ui_->px(space::md);
    const auto available=right-bounds.left-ui_->px(space::sm)-
        (section && item.lParam ? ui_->px(metrics::commandIcon)+ui_->px(space::xs) : 0);
    const auto len=std::wcslen(title.value);
    if (len<=128) {
        const auto dc=GetDC(window_);
        if (!dc) return;
        const auto old=SelectObject(dc,ui_->font(active ? Type::strong : Type::body));
        SIZE extent{};
        const bool fits=GetTextExtentPoint32W(dc,title.value,static_cast<int>(len),&extent) && extent.cx<=available;
        SelectObject(dc,old);
        ReleaseDC(window_,dc);
        if (fits) return;
    }
    try {
        // Keep even extended-length paths within a readable popup. The
        // complete title stays on the native tab for accessibility clients.
        constexpr size_t half=240;
        if (len<=2*half) tipText_=title.value;
        else {
            const auto* tail=title.value+len-half;
            if (IS_LOW_SURROGATE(*tail)) ++tail;
            tipText_.assign(title.value,half-IS_HIGH_SURROGATE(title.value[half-1]));
            tipText_+=L"…";
            tipText_+=tail;
        }
        tip.lpszText=tipText_.data();
    } catch (...) {}
}

void Tabs::set_tab_hover(int index) noexcept {
    if (hoverTab_ == index) return;
    const bool entering = hoverTab_ < 0 && index >= 0;
    for (const auto item : {hoverTab_,index}) {
        RECT bounds{};
        if (item >= 0 && item != selected() && tab_rect(item,bounds)) InvalidateRect(window_,&bounds,FALSE);
    }
    hoverTab_ = index;
    if (entering) {
        TRACKMOUSEEVENT event{sizeof(event),TME_LEAVE,window_,0};
        TrackMouseEvent(&event);
    }
}

void Tabs::invalidate_close(int index) const noexcept {
    RECT bounds{};
    if (index < 0 || !tab_rect(index,bounds)) return;
    const auto close = close_rect(bounds);
    InvalidateRect(window_,&close,FALSE);
}

void Tabs::set_close_hover(int index) noexcept {
    if (hoverClose_ == index) return;
    invalidate_close(hoverClose_);
    hoverClose_ = index;
    invalidate_close(hoverClose_);
}

void Tabs::request_close(int index) const noexcept {
    auto owner = GetParent(window_);
    TabCloseNotification notice{{window_, static_cast<UINT_PTR>(GetDlgCtrlID(window_)), tab_close_requested}, index};
    SendMessageW(owner, WM_NOTIFY, notice.header.idFrom, reinterpret_cast<LPARAM>(&notice));
}

LRESULT CALLBACK Tabs::procedure(HWND hwnd, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR reference) noexcept {
    auto& tabs = *reinterpret_cast<Tabs*>(reference);
    const auto attached=[&] {
        DWORD_PTR current{};
        return GetWindowSubclass(hwnd,procedure,id,&current) && current==reference;
    };
    if (message >= 0xc000 && message == detail::BarSlide::message()) {
        auto& bar = tabs.bar_;
        if (wp && wp == bar.frameToken) {
            const auto old = bar.current;
            bar.advance(hwnd,lp);
            if (!EqualRect(&old,&bar.current)) {
                RECT dirty{};
                UnionRect(&dirty,&old,&bar.current);
                InvalidateRect(hwnd,&dirty,FALSE);
            }
        }
        return 0;
    }
    switch (message) {
    case WM_GETOBJECT:
        if (tabs.kind_==TabKind::documents && !tabs.descriptions_) {
            tabs.descriptions_=true;
            const bool ok=tab_descriptions(hwnd,true);
            if (!attached()) {
                if (ok) tab_descriptions(hwnd,false);
                return 0;
            }
            tabs.descriptions_=ok;
        }
        break;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        // The native tab control forces a synchronous paint inside
        // TCM_SETCURSEL, before it has finished the selection change.
        // Repaint the final selection after the native control returns.
        if (selectingTab==hwnd && !wp) {
            ValidateRect(hwnd,nullptr);
            return 0;
        }
        tabs.sync_bar();
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(hwnd, &paint);
        thread_local detail::PaintBuffer buffer;
        buffer.draw(dc,paint.rcPaint,[&](HDC target) { tabs.paint(target,paint.rcPaint,dc); });
        EndPaint(hwnd, &paint);
        return 0;
    }
    case WM_PRINTCLIENT: {
        RECT clip{};
        const auto dc = reinterpret_cast<HDC>(wp);
        if (GetClipBox(dc,&clip) > NULLREGION) tabs.paint(dc,clip,dc);
        return 0;
    }
    case WM_WINDOWPOSCHANGED:
        if (!(reinterpret_cast<const WINDOWPOS*>(lp)->flags&SWP_HIDEWINDOW)) break;
        [[fallthrough]];
    case TCM_INSERTITEMW: case TCM_INSERTITEMA: case TCM_DELETEITEM: case TCM_DELETEALLITEMS:
    case WM_HSCROLL: case WM_SIZE: case WM_THEMECHANGED: case WM_SHOWWINDOW:
        tabs.bar_ = {};
        tabs.barIndex_ = -1;
        [[fallthrough]];
    case TCM_SETCURFOCUS: {
        if (message==TCM_SETCURFOCUS) {
            tabs.set_tab_hover(-1);
            tabs.set_close_hover(-1);
        }
        const bool pressed=tabs.pressedClose_>=0;
        tabs.reset_pointer();
        if (pressed && !attached()) return 0;
        break;
    }
    case WM_MOUSEMOVE: {
        TCHITTESTINFO hit{{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)},0};
        const int close = tabs.hit_close(hit.pt);
        const int index=close>=0 ? close : TabCtrl_HitTest(hwnd,&hit);
        const bool changed=index!=tabs.hoverTab_ || close!=tabs.hoverClose_;
        tabs.set_tab_hover(index);
        tabs.set_close_hover(close);
        if (wp&MK_LBUTTON) tabs.clear_tip();
        else if (changed || (!tabs.tooltip_ && index>=0)) tabs.start_tip(hit.pt);
        break;
    }
    case WM_NOTIFY:
        if (lp && tabs.tooltip_ && reinterpret_cast<NMHDR*>(lp)->hwndFrom==tabs.tooltip_ &&
            reinterpret_cast<NMHDR*>(lp)->code==TTN_GETDISPINFOW) {
            tabs.describe_tip(*reinterpret_cast<NMTTDISPINFOW*>(lp));
            return 0;
        }
        break;
    case WM_MOUSELEAVE:
        tabs.clear_tip();
        tabs.set_tab_hover(-1);
        tabs.set_close_hover(-1);
        break;
    case WM_ENABLE:
        if (!wp) {
            tabs.set_tab_hover(-1);
            tabs.set_close_hover(-1);
            tabs.reset_pointer();
            if (!attached()) return 0;
        }
        break;
    case WM_LBUTTONDOWN:
        tabs.clear_tip();
        if (tabs.pressedClose_>=0 || tabs.releasingClose_) return 0;
        tabs.pressedClose_ = tabs.hit_close({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
        if (tabs.pressedClose_ >= 0) {
            SetCapture(hwnd);
            if (!attached() || tabs.pressedClose_<0) return 0;
            if (GetCapture() != hwnd) tabs.pressedClose_ = -1;
            else {
                tabs.set_tab_hover(tabs.pressedClose_);
                tabs.set_close_hover(tabs.pressedClose_);
                tabs.invalidate_close(tabs.pressedClose_);
            }
            return 0;
        }
        break;
    case WM_LBUTTONUP:
        if (tabs.pressedClose_ >= 0) {
            const auto pressed = tabs.pressedClose_;
            tabs.pressedClose_ = -1;
            // Capture loss is synchronous. A host can remove a document
            // and select a different one at exactly the same index.
            tabs.releasingClose_=GetCapture()==hwnd;
            const bool released=tabs.releasingClose_ && ReleaseCapture();
            if (!attached()) return 0;
            const bool valid=released && tabs.releasingClose_;
            tabs.releasingClose_=false;
            tabs.invalidate_close(pressed);
            if (valid && pressed == tabs.hit_close({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)})) tabs.request_close(pressed);
            return 0;
        }
        break;
    case WM_CANCELMODE:
        tabs.releasingClose_=false;
        [[fallthrough]];
    case WM_CAPTURECHANGED:
        if (tabs.pressedClose_ >= 0) {
            tabs.set_tab_hover(-1);
            tabs.invalidate_close(tabs.pressedClose_);
            tabs.reset_pointer();
        }
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, procedure, id);
        tabs.reset_pointer();
        tabs.bar_ = {};
        tabs.barIndex_ = -1;
        tabs.window_ = nullptr;
        if (tabs.descriptions_) {
            tabs.descriptions_=false;
            tab_descriptions(hwnd,false);
        }
        break;
    }
    if (message==TCM_SETCURSEL) {
        const auto hover=tabs.hoverTab_;
        const bool pressed=tabs.pressedClose_>=0;
        tabs.reset_pointer();
        if (pressed && !attached()) return -1;
        const auto previous=selectingTab;
        const bool local=!previous && tabs.kind_==TabKind::documents && tabs.barIndex_>=0 &&
            !GetUpdateRect(hwnd,nullptr,FALSE) &&
            (GetFocus()!=hwnd || TabCtrl_GetCurFocus(hwnd)==tabs.barIndex_);
        selectingTab=hwnd;
        const auto value=DefSubclassProc(hwnd,message,wp,lp);
        selectingTab=previous;
        if (!attached()) return value;
        // Fixed-width documents stay put unless the native strip scrolls.
        // Preserve outstanding damage and row changes via a full paint.
        RECT old{},next{},over{};
        if (local && value>=0 && value==tabs.barIndex_ && tabs.tab_rect(tabs.barIndex_,old) &&
            old.left==tabs.bar_.to.left && tabs.tab_rect(tabs.selected(),next)) {
            InvalidateRect(hwnd,&old,FALSE);
            InvalidateRect(hwnd,&next,FALSE);
            if (hover>=0 && hover!=value && tabs.tab_rect(hover,over)) InvalidateRect(hwnd,&over,FALSE);
            if (tabs.bar_.frameToken) InvalidateRect(hwnd,&tabs.bar_.current,FALSE);
        } else InvalidateRect(hwnd,nullptr,FALSE);
        return value;
    }
    if (message==WM_UPDATEUISTATE) {
        // The native tab renderer invalidates every title for mnemonic changes.
        // Core paints literal titles. Let USER update and propagate the cue state.
        const auto result=DefWindowProcW(hwnd,message,wp,lp);
        if ((HIWORD(wp)&UISF_HIDEFOCUS || LOWORD(wp)==UIS_INITIALIZE) && GetFocus()==hwnd && attached()) {
            RECT rect{};
            const auto index=TabCtrl_GetCurFocus(hwnd);
            if (index>=0 && tabs.tab_rect(index,rect)) InvalidateRect(hwnd,&rect,FALSE);
        }
        return result;
    }
    if (message==WM_KEYDOWN || message==TCM_SETCURFOCUS || message==WM_SETFOCUS ||
        message==WM_KILLFOCUS) {
        // TCS_BUTTONS can move keyboard focus without changing selection.
        // The native focus damage does not cover our custom outline.
        const int before=TabCtrl_GetCurFocus(hwnd);
        RECT old{},now{};
        const bool hadFocus=before>=0 && tabs.tab_rect(before,old);
        const auto result=DefSubclassProc(hwnd,message,wp,lp);
        if (!attached()) return result;
        const int after=TabCtrl_GetCurFocus(hwnd);
        if (hadFocus && (!tabs.tab_rect(before,now) || !EqualRect(&old,&now))) {
            InvalidateRect(hwnd,nullptr,FALSE);
        } else if (before!=after || message!=WM_KEYDOWN) {
            if (hadFocus) InvalidateRect(hwnd,&old,FALSE);
            if (after>=0 && after!=before && tabs.tab_rect(after,now)) InvalidateRect(hwnd,&now,FALSE);
        }
        return result;
    }
    const auto result = DefSubclassProc(hwnd, message, wp, lp);
    switch (message) {
    case WM_HSCROLL: case WM_SIZE: case WM_ENABLE:
        InvalidateRect(hwnd, nullptr, FALSE);
        break;
    }
    return result;
}

} // namespace fw3::ui
