#include "Fw3ColorPicker.hpp"
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cwchar>

namespace fw3::ui {
namespace {
constexpr wchar_t colorClass[]=L"FW3.Core.ColorPicker";
constexpr int hueId=11,alphaId=12,hexId=13;
constexpr int slotId=14;
constexpr int quickColorId=20;
struct QuickColor { const wchar_t* label; std::uint32_t argb; };
constexpr QuickColor quickPalette[]{
    {L"검은색",0xff000000}, {L"빨간색",0xffff0000}, {L"파란색",0xff0000ff},
    {L"녹색",0xff008000}, {L"노란색",0xffffff00}, {L"자주색",0xff800080}, {L"흰색",0xffffffff}
};
constexpr int resolution=128;

std::uint32_t hsv(int hue,int saturation,int value) {
    const double h=(hue%360)/60.0,s=saturation/100.0,v=value/100.0;
    const double c=v*s,x=c*(1.0-std::abs(std::fmod(h,2.0)-1.0)),m=v-c;
    const auto color=[&](double r,double g,double b) {
        return std::uint32_t(std::lround((r+m)*255))<<16 |
               std::uint32_t(std::lround((g+m)*255))<<8 | std::uint32_t(std::lround((b+m)*255));
    };
    switch(int(h)) {
    case 0:return color(c,x,0);
    case 1:return color(x,c,0);
    case 2:return color(0,c,x);
    case 3:return color(0,x,c);
    case 4:return color(x,0,c);
    default:return color(c,0,x);
    }
}

std::uint32_t blend(std::uint32_t color,unsigned alpha,unsigned gray) {
    std::uint32_t result{};
    for(unsigned bit=0;bit<24;bit+=8) result|=((((color>>bit)&255)*alpha+gray*(255-alpha)+127)/255)<<bit;
    return result;
}

void bitmap(HDC dc,RECT rc,int width,int height,const std::uint32_t* data) {
    BITMAPINFO info{};
    info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=width;
    info.bmiHeader.biHeight=-height;
    info.bmiHeader.biPlanes=1;
    info.bmiHeader.biBitCount=32;
    info.bmiHeader.biCompression=BI_RGB;
    SetStretchBltMode(dc,COLORONCOLOR);
    StretchDIBits(dc,rc.left,rc.top,rc.right-rc.left,rc.bottom-rc.top,0,0,width,height,data,&info,DIB_RGB_COLORS,SRCCOPY);
}

void marker(HDC dc,const Context& ui,int x,int y,int radius) {
    const auto brush=SelectObject(dc,GetStockObject(NULL_BRUSH));
    const auto pen=SelectObject(dc,GetStockObject(DC_PEN));
    const int stroke=ui.px(1);
    const auto outline=[&](int r) { Ellipse(dc,x-r,y-r,x+r+1,y+r+1); };
    const auto old=SetDCPenColor(dc,RGB(8,10,16));
    for(int i=0;i<stroke;++i) outline(radius+stroke-i);
    SetDCPenColor(dc,RGB(255,255,255));
    for(int i=0;i<stroke;++i) outline(radius-i);
    SetDCPenColor(dc,old);SelectObject(dc,pen);SelectObject(dc,brush);
}

template<class Draw>
void buffered(HDC dc,RECT dirty,Draw draw) {
    if(IsRectEmpty(&dirty)) return;
    const int width=dirty.right-dirty.left,height=dirty.bottom-dirty.top;
    const auto surface=CreateCompatibleDC(dc);
    const auto bitmap=surface?CreateCompatibleBitmap(dc,width,height):nullptr;
    if(!bitmap) draw(dc);
    else {
        const auto old=SelectObject(surface,bitmap);
        SetViewportOrgEx(surface,-dirty.left,-dirty.top,nullptr);
        draw(surface);
        SetViewportOrgEx(surface,0,0,nullptr);
        BitBlt(dc,dirty.left,dirty.top,width,height,surface,0,0,SRCCOPY);
        SelectObject(surface,old);
        DeleteObject(bitmap);
    }
    if(surface) DeleteDC(surface);
}
}

ColorPicker::~ColorPicker() { if(window_) DestroyWindow(window_); }

bool ColorPicker::create(HWND parent,HWND target,const Context& ui,int id,
                         const wchar_t* primary,const wchar_t* secondary,bool slotMenus,bool withAlpha) {
    WNDCLASSW cls{};
    cls.lpfnWndProc=procedure;cls.hInstance=GetModuleHandleW(nullptr);
    cls.lpszClassName=colorClass;cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    if(!RegisterClassW(&cls) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return false;
    notification_=target;ui_=&ui;id_=id;slotMenus_=slotMenus;
    window_=CreateWindowExW(WS_EX_CONTROLPARENT,colorClass,L"채도 및 명도",
        WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_CLIPCHILDREN|WS_CLIPSIBLINGS,0,0,0,0,parent,
        reinterpret_cast<HMENU>(INT_PTR(id)),cls.hInstance,this);
    if(!window_) return false;
    if(primary && secondary) {
        const wchar_t* captions[]{primary,secondary};
        for(unsigned i=0;i<swatches_.size();++i) {
            swatches_[i]=CreateWindowExW(0,L"BUTTON",captions[i],WS_CHILD|WS_VISIBLE|WS_TABSTOP|
                WS_CLIPSIBLINGS|BS_RADIOBUTTON,0,0,0,0,window_,reinterpret_cast<HMENU>(INT_PTR(slotId+i)),
                cls.hInstance,nullptr);
            if(!swatches_[i]) return false;
            (void)style_tool_button(swatches_[i],ui,ToolIcon::palette,
                slotMenus_?ToolLabel::colorMenu:ToolLabel::colorSegment);
            add_tooltip(swatches_[i],captions[i]);
        }
        sync_swatches();
    }
    const auto slider=[&](int id,const wchar_t* name,int max) {
        const auto c=CreateWindowExW(0,TRACKBAR_CLASSW,name,WS_CHILD|WS_VISIBLE|WS_TABSTOP|
            TBS_NOTICKS,0,0,0,0,window_,reinterpret_cast<HMENU>(INT_PTR(id)),cls.hInstance,nullptr);
        SendMessageW(c,TBM_SETRANGE,TRUE,MAKELPARAM(0,max));
        SetWindowSubclass(c,slider_proc,1,reinterpret_cast<DWORD_PTR>(this));
        return c;
    };
    hue_=slider(hueId,L"색조",359);
    if(withAlpha) alpha_=slider(alphaId,L"알파",255);
    hex_=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL,0,0,0,0,window_,
                         reinterpret_cast<HMENU>(INT_PTR(hexId)),cls.hInstance,nullptr);
    if(!hue_ || (withAlpha && !alpha_) || !hex_) return false;
    SendMessageW(hex_,EM_SETLIMITTEXT,withAlpha?9:7,0);
    style_dialog_field(hex_,ui);
    SetWindowSubclass(hex_,hex_proc,1,reinterpret_cast<DWORD_PTR>(this));
    add_tooltip(hex_,withAlpha?L"HEX 색상 · #RRGGBB 또는 #AARRGGBB":L"HEX 색상 · #RRGGBB");
    for(int i=0;i<int(hues_.size());++i) hues_[i]=hsv(i*360/(int(hues_.size())-1),100,100);
    load_color(colors_[unsigned(active_)]);
    return true;
}

namespace {
constexpr std::uint32_t palette_tone(std::uint32_t color,bool light) noexcept {
    const auto toward = light ? 255u : 0u;
    const auto channel = [=](unsigned shift) {
        return ((((color >> shift)&255u)*55 + toward*45 + 50)/100) << shift;
    };
    return 0xff000000u | channel(16) | channel(8) | channel(0);
}

struct PaletteMenu {
    static constexpr UINT automatic = 1, custom = 2, firstColor = 3;
    HMENU menu = CreatePopupMenu();
    std::array<MenuSwatch,3*std::size(quickPalette)+9> swatches{};
    size_t count{};
    ~PaletteMenu() { if (menu) DestroyMenu(menu); }

    bool contains(std::uint32_t argb) const noexcept {
        return std::ranges::find(std::span(swatches).first(count),argb,&MenuSwatch::argb) !=
            std::span(swatches).first(count).end();
    }
    void add(HMENU target,const wchar_t* label,std::uint32_t argb,std::optional<std::uint32_t> current) noexcept {
        if (count == swatches.size()) return;
        const auto command = firstColor+static_cast<UINT>(count);
        if (AppendMenuW(target,MF_STRING | (current == argb ? MF_CHECKED : 0),command,label))
            swatches[count++] = {command,argb};
    }
    void add_tones(bool light,std::optional<std::uint32_t> current) noexcept {
        const auto popup = CreatePopupMenu();
        if (!popup) return;
        if (!AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(popup),light ? L"밝은 색상" : L"어두운 색상")) {
            DestroyMenu(popup);
            return;
        }
        const auto add_tone = [&](const wchar_t* label,std::uint32_t base) {
            const auto argb = palette_tone(base,light);
            if (argb == base || contains(argb)) return;
            wchar_t caption[48]{};
            swprintf_s(caption,L"%ls  #%06X",label,argb&0xffffff);
            add(popup,caption,argb,current);
        };
        for (const auto& item : quickPalette) add_tone(item.label,item.argb);
        if (current && (*current >> 24) == 255 &&
            std::ranges::none_of(quickPalette,[&](const auto& color) { return color.argb == *current; }))
            add_tone(L"현재 색상",*current);
    }
    void build(const wchar_t* automaticLabel,std::optional<std::uint32_t> current,
               std::span<const std::uint32_t> recent) noexcept {
        AppendMenuW(menu,MF_STRING | (current == 0u ? MF_CHECKED : 0),automatic,automaticLabel);
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        for (const auto& item : quickPalette) add(menu,item.label,item.argb,current);
        add_tones(true,current);
        add_tones(false,current);
        const auto recentStart = count;
        bool separated{};
        for (const auto argb : recent.first(std::min<size_t>(recent.size(),7))) {
            const auto added = std::span(swatches).subspan(recentStart,count-recentStart);
            if ((argb >> 24) != 255 || std::ranges::find(quickPalette,argb,&QuickColor::argb) != std::end(quickPalette) ||
                std::ranges::find(added,argb,&MenuSwatch::argb) != added.end()) continue;
            if (!separated) {
                AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
                separated = true;
            }
            wchar_t label[24]{};
            swprintf_s(label,L"최근 색상 #%06X",argb&0xffffff);
            add(menu,label,argb,current);
        }
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING,custom,L"다른 색상…");
    }
    PaletteChoice choice(UINT command) const noexcept {
        if (command == automatic) return {PaletteAction::automatic};
        if (command == custom) return {PaletteAction::custom};
        if (command >= firstColor && command-firstColor < count)
            return {PaletteAction::color,swatches[command-firstColor].argb};
        return {};
    }
};
}

PaletteChoice choose_palette(HWND owner,HWND anchor,const Context& ui,const wchar_t* automaticLabel,
                             std::optional<std::uint32_t> current,std::span<const std::uint32_t> recent) noexcept {
    PaletteMenu palette;
    if (!palette.menu) return {};
    palette.build(automaticLabel,current,recent);
    RECT bounds{};
    GetWindowRect(anchor,&bounds);
    const auto command = track_popup_menu_swatches(ui,palette.menu,TPM_LEFTALIGN | TPM_TOPALIGN,
        bounds.left,bounds.bottom,owner,std::span(palette.swatches).first(palette.count),anchor);
    return palette.choice(command);
}

void ColorPicker::place(RECT area) { ui::place(window_,area); }

void ColorPicker::add_quick_colors(std::span<const std::uint32_t> recent) {
    if(!window_ || quickColors_[0]) return;
    const auto count=std::size(quickPalette)+std::min(recent.size(),quickColors_.size()-std::size(quickPalette));
    for(size_t i=0;i<count;++i) {
        QuickColor preset{};
        if(i<std::size(quickPalette)) preset=quickPalette[i];
        else {
            preset.argb=recent[i-std::size(quickPalette)];
            if(!preset.argb) break;
            auto& label=recentLabels_[i-std::size(quickPalette)];
            swprintf_s(label.data(),label.size(),L"최근 색상 #%06X",preset.argb&0xffffff);
            preset.label=label.data();
        }
        const auto button=CreateWindowExW(0,L"BUTTON",preset.label,WS_CHILD|WS_VISIBLE|WS_TABSTOP,
            0,0,0,0,window_,reinterpret_cast<HMENU>(INT_PTR(quickColorId+i)),GetModuleHandleW(nullptr),nullptr);
        if(!button) continue;
        quickColors_[i]=button;
        quickValues_[i]=preset.argb;
        (void)style_tool_button(button,*ui_,ToolIcon::none,ToolLabel::colorChip);
        set_tool_button_swatch(button,preset.argb);
        set_tool_button_active(button,preset.argb==color());
        add_tooltip(button,preset.label);
    }
    layout();
}

void ColorPicker::refresh_style() {
    if(!window_) return;
    ui_->set_font(hex_);
    for(const auto swatch:swatches_) if(swatch) ui_->set_font(swatch);
    layout();
    RedrawWindow(window_,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}

std::uint32_t ColorPicker::color() const { return color(active_); }

void ColorPicker::set_color(std::uint32_t argb) {
    if(!alpha_) argb|=0xff000000u;
    if(color()==argb) return;
    load_color(argb);
    publish();
}

void ColorPicker::select_slot(ColorSlot slot) {
    if(!swatches_[0] || slot==active_) return;
    active_=slot;
    h_=slotHues_[unsigned(slot)];
    load_color(color());
    sync_swatches();
}

void ColorPicker::swap_colors() {
    if(!swatches_[0]) return;
    std::swap(colors_[0],colors_[1]);
    std::swap(slotHues_[0],slotHues_[1]);
    h_=slotHues_[unsigned(active_)];
    load_color(color());
    sync_swatches();
    SendMessageW(notification_,color_picker_changed,WPARAM(id_),LPARAM(color()));
}

void ColorPicker::sync_swatches() {
    for(unsigned i=0;i<swatches_.size();++i) if(const auto control=swatches_[i]) {
        const auto check=i==unsigned(active_)?BST_CHECKED:BST_UNCHECKED;
        if(SendMessageW(control,BM_GETCHECK,0,0)!=check) SendMessageW(control,BM_SETCHECK,check,0);
        set_tool_button_swatch(control,colors_[i]);
    }
}

void ColorPicker::load_color(std::uint32_t argb) {
    if(!IsRectEmpty(&square_)) invalidate_marker(marker_position());
    a_=int(argb>>24);rgb_=argb&0xffffffu;
    const int r=int(rgb_>>16),g=(rgb_>>8)&255,b=rgb_&255;
    const auto hi=std::max({r,g,b}),lo=std::min({r,g,b}),d=hi-lo;
    v_=(hi*100+127)/255;
    s_=hi?(d*100+hi/2)/hi:0;
    if(d) {
        const double raw=hi==r?60.0*(g-b)/d:hi==g?120.0+60.0*(b-r)/d:240.0+60.0*(r-g)/d;
        h_=(int(std::lround(raw))+360)%360;
    }
    if(hue_) SendMessageW(hue_,TBM_SETPOS,TRUE,h_);
    if(alpha_) SendMessageW(alpha_,TBM_SETPOS,TRUE,a_);
    write_hex();
    if(window_) {
        InvalidateRect(window_,&square_,FALSE);
        if(!IsRectEmpty(&square_)) invalidate_marker(marker_position());
        if(!swatches_[0]) InvalidateRect(window_,&swatch_,FALSE);
    }
    if(alpha_) InvalidateRect(alpha_,nullptr,FALSE);
    if(hue_) InvalidateRect(hue_,nullptr,FALSE);
}

void ColorPicker::write_hex() {
    if(!hex_||writing_) return;
    wchar_t value[12]{};
    if(a_==255) swprintf_s(value,L"#%06X",rgb_);
    else swprintf_s(value,L"#%08X",(std::uint32_t(a_)<<24)|rgb_);
    wchar_t current[12]{};
    GetWindowTextW(hex_,current,int(std::size(current)));
    if(lstrcmpW(current,value)==0) return;
    writing_=true;
    const bool quiet=GetFocus()!=hex_ && (GetWindowLongPtrW(hex_,GWL_STYLE)&WS_VISIBLE);
    if(quiet) SendMessageW(hex_,WM_SETREDRAW,FALSE,0);
    SetWindowTextW(hex_,value);
    if(quiet) {
        SendMessageW(hex_,WM_SETREDRAW,TRUE,0);
        InvalidateRect(hex_,nullptr,FALSE);
    }
    writing_=false;
}

bool ColorPicker::has_valid_hex() const {
    return parse_hex().has_value();
}

std::optional<std::uint32_t> ColorPicker::parse_hex() const {
    wchar_t text[11]{};
    const int count=GetWindowTextW(hex_,text,int(std::size(text)));
    const int start=text[0]==L'#'?1:0,length=count-start;
    if(length!=6 && (length!=8 || !alpha_)) return {};
    std::uint32_t value{};
    for(int i=start;i<count;++i) {
        const auto c=text[i];
        const int digit=c>=L'0'&&c<=L'9'?c-L'0':c>=L'a'&&c<=L'f'?c-L'a'+10:c>=L'A'&&c<=L'F'?c-L'A'+10:-1;
        if(digit<0) return {};
        value=(value<<4)|unsigned(digit);
    }
    if(length==6) value|=std::uint32_t(a_)<<24;
    return value;
}

bool ColorPicker::read_hex(bool normalize) {
    const auto parsed=parse_hex();
    if(!parsed) return false;
    const auto value=*parsed;
    if(normalize) {
        if(value==color()) write_hex();
        else set_color(value);
    } else if(value!=color()) {
        writing_=true;
        load_color(value);
        writing_=false;
        publish();
    } else {
        SendMessageW(notification_,color_picker_changed,WPARAM(id_),LPARAM(value));
    }
    return true;
}

void ColorPicker::publish() {
    auto& saved=colors_[unsigned(active_)];
    slotHues_[unsigned(active_)]=h_;
    const auto value=(std::uint32_t(a_)<<24)|rgb_;
    if(saved==value) return;
    saved=value;
    sync_swatches();
    for(unsigned i=0;i<quickColors_.size();++i)
        if(quickColors_[i]) set_tool_button_active(quickColors_[i],quickValues_[i]==value);
    SendMessageW(notification_,color_picker_changed,WPARAM(id_),LPARAM(value));
}

void ColorPicker::changed() {
    const auto rgb=hsv(h_,s_,v_);
    if(rgb_!=rgb) {
        rgb_=rgb;
        write_hex();
        if(alpha_) InvalidateRect(alpha_,nullptr,FALSE);
        if(!swatches_[0]) InvalidateRect(window_,&swatch_,FALSE);
    }
    publish();
}

void ColorPicker::render_square() {
    if(renderedHue_==h_) return;
    const auto hue=hsv(h_,100,100);
    for(unsigned y=0;y<resolution;++y) {
        const unsigned value=resolution-1-y;
        for(unsigned x=0;x<resolution;++x) {
            std::uint32_t p{};
            for(unsigned bit=0;bit<24;bit+=8)
                p|=((value*((resolution-1-x)*255+x*((hue>>bit)&255))+8064)/16129)<<bit;
            pixels_[y*resolution+x]=p;
        }
    }
    renderedHue_=h_;
}

void ColorPicker::set_compact(bool enabled) {
    compact_=enabled;
    layout();
}

void ColorPicker::layout() {
    if(!hex_) return;
    RECT area{};
    GetClientRect(window_,&area);
    const auto px=[&](int n){return ui_->px(n);};
    const int left=px(compact_?8:12),right=std::max(left+1,int(area.right)-left);
    const bool dual=swatches_[0]!=nullptr;
    const int quickTop=left+(dual?px(36):0);
    const int squareTop=quickTop+(quickColors_[0]?px(compact_?26:30):0)+
        (quickColors_[std::size(quickPalette)]?px(26):0);
    for(unsigned i=0;i<quickColors_.size();++i) if(quickColors_[i]) {
        const auto x=left+px(static_cast<int>(i%std::size(quickPalette))*26);
        const auto y=quickTop+(i>=std::size(quickPalette)?px(26):0);
        ui::place(quickColors_[i],{x,y,x+px(22),y+px(22)});
    }
    if(dual) {
        const int middle=(left+right)/2,top=px(8),bottom=top+px(metrics::toolbarButton);
        ui::place(swatches_[0],{left,top,middle-px(2),bottom});
        ui::place(swatches_[1],{middle+px(2),top,right,bottom});
    }
    const int bottom=std::min(int(area.bottom),px(316)+(squareTop-left));
    const int row=px(compact_?22:26),gap=px(compact_?3:5),footerHeight=px(compact_?22:26);
    const int reserved=compact_?row+2*gap+footerHeight+px(6):px(alpha_?90:64);
    const int squareHeight=std::max(px(24),std::min({px(200),right-left,
        bottom-squareTop-reserved}));
    square_={left,squareTop,right,squareTop+squareHeight};
    const int y=square_.bottom+gap,labelWidth=px(compact_?30:35);
    const bool sharedRow=compact_&&alpha_;
    const int sliderWidth=std::max(0,right-left-2*labelWidth-px(6));
    const int hueRight=sharedRow?left+labelWidth+sliderWidth*2/3:right;
    const int alphaLeft=sharedRow?hueRight+px(6):left;
    const int alphaTop=sharedRow?y:y+row;
    hueLabel_={left,y,left+labelWidth,y+row};
    alphaLabel_={alphaLeft,alphaTop,alphaLeft+labelWidth,alphaTop+row};
    ui::place(hue_,{hueLabel_.right,y,std::max(int(hueLabel_.right),hueRight),y+row});
    if(alpha_) ui::place(alpha_,{alphaLabel_.right,alphaTop,std::max(int(alphaLabel_.right),right),alphaTop+row});
    const int footer=y+(alpha_&&!sharedRow?2:1)*row+gap;
    swatch_={left,footer,left+px(31),footer+footerHeight};
    ui::place(hex_,{left+px(43),footer,right,footer+footerHeight});
    InvalidateRect(window_,nullptr,FALSE);
}

void ColorPicker::paint(HDC dc,RECT dirty) {
    const auto& c=ui_->colors();
    fill(dc,dirty,c.surface);
    if(IsRectEmpty(&square_)) return;
    RECT intersection{};
    if(IntersectRect(&intersection,&dirty,&square_)) {
        render_square();
        bitmap(dc,square_,resolution,resolution,pixels_.data());
        frame(dc,square_,GetFocus()==window_?c.focus:c.border,ui_->px(1));
    }
    const auto point=marker_position();
    marker(dc,*ui_,point.x,point.y,ui_->px(5));
    if(IntersectRect(&intersection,&dirty,&hueLabel_))
        ui_->text(dc,hueLabel_,L"색조",Type::caption,c.muted);
    if(alpha_ && IntersectRect(&intersection,&dirty,&alphaLabel_))
        ui_->text(dc,alphaLabel_,L"알파",Type::caption,c.muted);
    if(IntersectRect(&intersection,&dirty,&swatch_)) {
        if(swatches_[0]) ui_->text(dc,swatch_,L"HEX",Type::caption,c.muted);
        else paint_color_swatch(dc,swatch_,*ui_,color());
    }
}

void ColorPicker::paint_slider(HWND control,HDC dc) {
    RECT area{};
    GetClientRect(control,&area);
    fill(dc,area,ui_->colors().surface);
    RECT thumb{},track{};
    SendMessageW(control,TBM_GETTHUMBRECT,0,reinterpret_cast<LPARAM>(&thumb));
    SendMessageW(control,TBM_GETCHANNELRECT,0,reinterpret_cast<LPARAM>(&track));
    const int mid=(thumb.top+thumb.bottom)/2;
    track.top=mid-ui_->px(4);track.bottom=mid+ui_->px(4);
    if(control==hue_) bitmap(dc,track,int(hues_.size()),1,hues_.data());
    else {
        std::array<std::uint32_t,192> stops{};
        for(unsigned x=0;x<96;++x) for(unsigned y=0;y<2;++y)
            stops[y*96+x]=blend(rgb_,x*255/95,((x/6+y)&1)?151:230);
        bitmap(dc,track,96,2,stops.data());
    }
    frame(dc,track,ui_->colors().border,ui_->px(1));
    marker(dc,*ui_,(thumb.left+thumb.right)/2,mid,ui_->px(GetFocus()==control?6:5));
}

POINT ColorPicker::marker_position() const {
    return {square_.left+MulDiv(square_.right-square_.left-1,s_,100),
        square_.top+MulDiv(square_.bottom-square_.top-1,100-v_,100)};
}

void ColorPicker::invalidate_marker(POINT point) {
    const int radius=ui_->px(5)+ui_->px(1)+1;
    const RECT dirty{point.x-radius,point.y-radius,point.x+radius+1,point.y+radius+1};
    InvalidateRect(window_,&dirty,FALSE);
}

void ColorPicker::set_sv(int saturation,int value,bool hueChanged) {
    if(s_==saturation && v_==value && !hueChanged) return;
    invalidate_marker(marker_position());
    s_=saturation;
    v_=value;
    invalidate_marker(marker_position());
    changed();
}

void ColorPicker::choose(POINT p,bool hueChanged) {
    const auto s=std::clamp(MulDiv(p.x-square_.left,100,std::max(1L,square_.right-square_.left-1)),0,100);
    const auto v=100-std::clamp(MulDiv(p.y-square_.top,100,std::max(1L,square_.bottom-square_.top-1)),0,100);
    set_sv(s,v,hueChanged);
}

LRESULT ColorPicker::message(UINT msg,WPARAM wp,LPARAM lp) {
    switch(msg) {
    case WM_SIZE:layout();return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        const auto dc=BeginPaint(window_,&ps);
        buffered(dc,ps.rcPaint,[&](HDC target) { paint(target,ps.rcPaint); });
        EndPaint(window_,&ps);
        return 0;
    }
    case WM_PRINTCLIENT: {
        RECT area{};
        GetClientRect(window_,&area);
        paint(reinterpret_cast<HDC>(wp),area);
        return 0;
    }
    case WM_ERASEBKGND:return 1;
    case WM_CTLCOLOREDIT:case WM_CTLCOLORSTATIC: {
        const auto dc=reinterpret_cast<HDC>(wp);
        SetTextColor(dc,ui_->colors().text);SetBkColor(dc,ui_->colors().surface);
        return reinterpret_cast<LRESULT>(ui_->surface_brush());
    }
    case WM_HSCROLL:
        if(reinterpret_cast<HWND>(lp)==hue_) {
            const int hue=int(SendMessageW(hue_,TBM_GETPOS,0,0));
            if(h_!=hue) {
                h_=hue;
                InvalidateRect(window_,&square_,FALSE);
                changed();
            }
        } else if(reinterpret_cast<HWND>(lp)==alpha_) {
            const int alpha=int(SendMessageW(alpha_,TBM_GETPOS,0,0));
            if(a_!=alpha) {
                a_=alpha;
                write_hex();
                if(!swatches_[0]) InvalidateRect(window_,&swatch_,FALSE);
                publish();
            }
        }
        return 0;
    case WM_COMMAND:
        if(HIWORD(wp)==BN_CLICKED && LOWORD(wp)>=quickColorId && LOWORD(wp)<quickColorId+quickColors_.size()) {
            const auto value=quickValues_[LOWORD(wp)-quickColorId];
            if(liveInput_ && color()==value)
                SendMessageW(notification_,color_picker_changed,WPARAM(id_),LPARAM(value));
            else set_color(value);
            return 0;
        }
        if(HIWORD(wp)==BN_CLICKED && LOWORD(wp)>=slotId && LOWORD(wp)<slotId+swatches_.size()) {
            const auto index=LOWORD(wp)-slotId;
            select_slot(ColorSlot(index));
            if(slotMenus_) SendMessageW(notification_,color_picker_slot_menu,index,reinterpret_cast<LPARAM>(swatches_[index]));
            return 0;
        }
        if(LOWORD(wp)==hexId && !writing_) {
            if(HIWORD(wp)==EN_KILLFOCUS && !read_hex() && !liveInput_) write_hex();
            if(liveInput_ && HIWORD(wp)==EN_CHANGE) read_hex(false);
        }
        return 0;
    case WM_RBUTTONDOWN:case WM_LBUTTONDOWN: {
        const POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        if(!dragButton_ && PtInRect(&square_,p) && (msg==WM_LBUTTONDOWN || swatches_[0])) {
            SetFocus(window_);
            bool restoreHue=false;
            if(msg==WM_RBUTTONDOWN) {
                const int hue=h_;
                select_slot(ColorSlot::secondary);
                restoreHue=h_!=hue;
                if(restoreHue) {
                    h_=hue;
                    SendMessageW(hue_,TBM_SETPOS,TRUE,h_);
                    InvalidateRect(window_,&square_,FALSE);
                }
            }
            SetCapture(window_);
            dragButton_=msg==WM_LBUTTONDOWN?WM_LBUTTONUP:WM_RBUTTONUP;
            choose(p,restoreHue);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if(dragButton_) choose({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
        return 0;
    case WM_LBUTTONUP:case WM_RBUTTONUP:
        if(dragButton_==msg) {choose({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});dragButton_=0;ReleaseCapture();}
        return 0;
    case WM_CAPTURECHANGED:dragButton_=0;return 0;
    case WM_SETFOCUS:case WM_KILLFOCUS:InvalidateRect(window_,&square_,FALSE);break;
    case WM_GETDLGCODE:return DLGC_WANTARROWS;
    case WM_KEYDOWN:
        if(wp>=VK_LEFT && wp<=VK_DOWN) {
            const int step=(GetKeyState(VK_SHIFT)&0x8000)?10:1;
            set_sv(std::clamp(s_+(wp==VK_LEFT?-step:wp==VK_RIGHT?step:0),0,100),
                std::clamp(v_+(wp==VK_DOWN?-step:wp==VK_UP?step:0),0,100));
            return 0;
        }
        break;
    }
    return DefWindowProcW(window_,msg,wp,lp);
}

LRESULT CALLBACK ColorPicker::procedure(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    auto* self=reinterpret_cast<ColorPicker*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if(msg==WM_NCCREATE) {
        self=static_cast<ColorPicker*>(reinterpret_cast<const CREATESTRUCTW*>(lp)->lpCreateParams);
        self->window_=hwnd;
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
    }
    if(!self) return DefWindowProcW(hwnd,msg,wp,lp);
    const auto result=self->message(msg,wp,lp);
    if(msg==WM_NCDESTROY) {
        self->window_=self->hex_=self->hue_=self->alpha_=nullptr;
        self->quickColors_={};
    }
    return result;
}

LRESULT CALLBACK ColorPicker::hex_proc(HWND edit,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR ref){
    auto* self=reinterpret_cast<ColorPicker*>(ref);
    if(msg==WM_PAINT && GetFocus()!=edit) {
        PAINTSTRUCT ps{};
        const auto dc=BeginPaint(edit,&ps);
        RECT area{};
        GetClientRect(edit,&area);
        wchar_t value[12]{};
        GetWindowTextW(edit,value,int(std::size(value)));
        const auto& ui=*self->ui_;
        buffered(dc,ps.rcPaint,[&](HDC target) {
            fill(target,area,ui.colors().surface);
            ui.text(target,area,value,Type::body,ui.colors().text,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
        });
        EndPaint(edit,&ps);
        return 0;
    }
    if(msg==WM_ERASEBKGND && GetFocus()!=edit) return 1;
    if(msg==WM_KEYDOWN && wp==VK_RETURN) {
        if(!self->read_hex()) MessageBeep(MB_ICONWARNING);
        return 0;
    }
    if(msg==WM_NCDESTROY) RemoveWindowSubclass(edit,hex_proc,id);
    return DefSubclassProc(edit,msg,wp,lp);
}

LRESULT CALLBACK ColorPicker::slider_proc(HWND slider,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR ref) {
    auto* self=reinterpret_cast<ColorPicker*>(ref);
    switch(msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        const auto dc=BeginPaint(slider,&ps);
        buffered(dc,ps.rcPaint,[&](HDC target){self->paint_slider(slider,target);});
        EndPaint(slider,&ps);
        return 0;
    }
    case WM_PRINTCLIENT:
        self->paint_slider(slider,reinterpret_cast<HDC>(wp));
        return 0;
    case WM_ERASEBKGND:return 1;
    case WM_SETFOCUS:case WM_KILLFOCUS:InvalidateRect(slider,nullptr,FALSE);break;
    case WM_NCDESTROY:RemoveWindowSubclass(slider,slider_proc,id);break;
    }
    return DefSubclassProc(slider,msg,wp,lp);
}
}
