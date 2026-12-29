#include "Fw3ColorPicker.hpp"
#include "Fw3Paint.hpp"
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cwchar>

namespace fw3::ui {
namespace {
constexpr wchar_t colorClass[]=L"FW3.Core.ColorPicker";
constexpr int hueId=11,alphaId=12,hexId=13;
constexpr int slotId=14;
constexpr int alphaButtonId=16,channelId=40;
constexpr unsigned shifts[]{16,8,0,24};
constexpr const wchar_t* channelNames[]{L"Red",L"Green",L"Blue",L"Alpha"};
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
    const int oldMode=SetStretchBltMode(dc,COLORONCOLOR);
    StretchDIBits(dc,rc.left,rc.top,rc.right-rc.left,rc.bottom-rc.top,0,0,width,height,data,&info,DIB_RGB_COLORS,SRCCOPY);
    if(oldMode && oldMode!=COLORONCOLOR) SetStretchBltMode(dc,oldMode);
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

thread_local detail::PaintBuffer colorBuffer;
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
            if(withAlpha) {
                const auto label=i?L"오른쪽 색상 알파":L"왼쪽 색상 알파";
                auto& button=alphaButtons_[i];
                button=CreateWindowExW(0,L"BUTTON",label,WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_CLIPSIBLINGS,
                    0,0,0,0,window_,reinterpret_cast<HMENU>(INT_PTR(alphaButtonId+i)),cls.hInstance,nullptr);
                if(!button) return false;
                (void)style_tool_button(button,ui,ToolIcon::opacity,ToolLabel::outlinedIcon);
                add_tooltip(button,label);
            }
        }
        sync_swatches();
    }
    const auto slider=[&](int id,const wchar_t* name,int max) {
        const bool vertical=id==alphaId&&alphaButtons_[0];
        const auto c=CreateWindowExW(0,TRACKBAR_CLASSW,name,WS_CHILD|(vertical?TBS_VERT:WS_VISIBLE)|WS_TABSTOP|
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
    style_dialog_field(hex_,ui,nullptr,L"HEX 색상");
    SetWindowSubclass(hex_,hex_proc,1,reinterpret_cast<DWORD_PTR>(this));
    add_tooltip(hex_,withAlpha?L"HEX 색상 · #RRGGBB 또는 #AARRGGBB":L"HEX 색상 · #RRGGBB");
    if(alphaButtons_[0]) {
        constexpr const wchar_t* names[]{L"빨강",L"초록",L"파랑",L"알파"};
        constexpr const wchar_t* tips[]{L"R · 빨강 (0–255)",L"G · 초록 (0–255)",L"B · 파랑 (0–255)",L"A · 알파 (0–255)"};
        for(unsigned i=0;i<channels_.size();++i) {
            auto& edit=channels_[i];
            edit=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_NUMBER|ES_CENTER,
                0,0,0,0,window_,reinterpret_cast<HMENU>(INT_PTR(channelId+i)),cls.hInstance,nullptr);
            if(!edit) return false;
            SendMessageW(edit,EM_SETLIMITTEXT,3,0);
            style_dialog_number(edit,ui,nullptr,0,255,names[i]);
            SetWindowSubclass(edit,hex_proc,1,reinterpret_cast<DWORD_PTR>(this));
            add_tooltip(edit,tips[i]);
        }
    }
    for(int i=0;i<int(hues_.size());++i) hues_[i]=hsv(i*360/(int(hues_.size())-1),100,100);
    load_color(colors_[unsigned(active_)],slotHues_[unsigned(active_)]);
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
    for(auto edit:channels_) if(edit) ui_->set_font(edit);
    for(auto button:alphaButtons_) if(button) ui_->set_font(button);
    for(const auto swatch:swatches_) if(swatch) ui_->set_font(swatch);
    layout();
    RedrawWindow(window_,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}

std::uint32_t ColorPicker::color() const { return color(active_); }

bool ColorPicker::is_text_field(HWND target) const {
    return target&&(target==hex_||std::find(channels_.begin(),channels_.end(),target)!=channels_.end());
}

void ColorPicker::set_color(std::uint32_t argb) {
    if(!alpha_) argb|=0xff000000u;
    if(color()==argb) return;
    load_color(argb);
    publish();
}

void ColorPicker::select_slot(ColorSlot slot) {
    if(!swatches_[0] || slot==active_) return;
    if(openAlpha_>=0&&openAlpha_!=int(slot)) toggle_alpha(-1);
    active_=slot;
    load_color(color(),slotHues_[unsigned(slot)]);
    sync_swatches();
}

void ColorPicker::swap_colors() {
    if(!swatches_[0]) return;
    std::swap(colors_[0],colors_[1]);
    std::swap(slotHues_[0],slotHues_[1]);
    load_color(color(),slotHues_[unsigned(active_)]);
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

void ColorPicker::load_color(std::uint32_t argb,int slotHue) {
    const auto oldMarker=marker_position();
    const int oldHue=h_,oldAlpha=a_;
    const bool rgbChanged=rgb_!=(argb&0xffffffu);
    a_=int(argb>>24);
    // An alpha-only edit must not quantize the chosen HSV coordinates through RGB.
    if(rgbChanged || slotHue>=0) {
        rgb_=argb&0xffffffu;
        const int r=int(rgb_>>16),g=(rgb_>>8)&255,b=rgb_&255;
        const auto hi=std::max({r,g,b}),lo=std::min({r,g,b}),d=hi-lo;
        v_=(hi*100+127)/255;
        s_=hi?(d*100+hi/2)/hi:0;
        if(d) {
            const double raw=hi==r?60.0*(g-b)/d:hi==g?120.0+60.0*(b-r)/d:240.0+60.0*(r-g)/d;
            h_=(int(std::lround(raw))+360)%360;
        } else if(slotHue>=0) h_=slotHue;
    }
    if(hue_ && (oldHue!=h_ || SendMessageW(hue_,TBM_GETPOS,0,0)!=h_)) {
        SendMessageW(hue_,TBM_SETPOS,FALSE,h_);
        InvalidateRect(hue_,nullptr,FALSE);
    }
    if(alpha_) {
        const int position=alphaButtons_[0]?255-a_:a_;
        if(oldAlpha!=a_ || SendMessageW(alpha_,TBM_GETPOS,0,0)!=position)
            SendMessageW(alpha_,TBM_SETPOS,FALSE,position);
        if(rgbChanged || oldAlpha!=a_) InvalidateRect(alpha_,nullptr,FALSE);
    }
    write_hex();
    if(window_) {
        if(!IsRectEmpty(&square_)) {
            if(oldHue!=h_) InvalidateRect(window_,&square_,FALSE);
            const auto point=marker_position();
            if(oldMarker.x!=point.x || oldMarker.y!=point.y) {
                invalidate_marker(oldMarker);
                invalidate_marker(point);
            }
        }
        if(!swatches_[0]) InvalidateRect(window_,&swatch_,FALSE);
    }
}

void ColorPicker::write_hex() {
    if(!hex_||writing_) return;
    sync_channels(GetFocus());
    wchar_t value[12]{};
    if(a_==255) swprintf_s(value,L"#%06X",rgb_);
    else swprintf_s(value,L"#%08X",(std::uint32_t(a_)<<24)|rgb_);
    wchar_t current[12]{};
    GetWindowTextW(hex_,current,int(std::size(current)));
    if(std::wcscmp(current,value)==0) return;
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

void ColorPicker::sync_channels(HWND skip) {
    if(!channels_[0]) return;
    const auto value=(std::uint32_t(a_)<<24)|rgb_;
    writing_=true;
    for(unsigned i=0;i<channels_.size();++i) {
        if(channels_[i]==skip) continue;
        wchar_t text[4]{},current[4]{};
        swprintf_s(text,L"%u",(value>>shifts[i])&255u);
        GetWindowTextW(channels_[i],current,4);
        if(std::wcscmp(text,current)) SetWindowTextW(channels_[i],text);
    }
    writing_=false;
}

void ColorPicker::read_channel(unsigned index,bool commit) {
    BOOL valid{};
    const auto number=GetDlgItemInt(window_,channelId+index,&valid,FALSE);
    if(valid&&(commit||number<=255)) {
        const auto shift=shifts[index];
        set_color((color()&~(255u<<shift))|(std::min(number,255u)<<shift));
    }
    if(commit) sync_channels();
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
        sync_channels();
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
    const int left=px(compact_||channels_[0]?8:12),right=std::max(left+1,int(area.right)-left);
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
        for(unsigned i=0;i<2;++i) {
            const int start=i?middle+px(4):left,end=i?right:middle-px(4);
            const int buttonWidth=alphaButtons_[i]?px(metrics::toolbarButton):0;
            const int gap=alphaButtons_[i]?px(space::xs):0;
            ui::place(swatches_[i],{start,top,end-buttonWidth-gap,bottom});
            if(alphaButtons_[i]) ui::place(alphaButtons_[i],{end-buttonWidth,top,end,bottom});
        }
    }
    if(channels_[0]) {
        const int gap=px(4),width=right-left;
        const int bottom=area.bottom-px(8),footer=bottom-px(26),labels=footer-px(19);
        const int hueBottom=labels-px(2),hueTop=hueBottom-px(24);
        square_={left,squareTop,right,std::max(squareTop+px(12),hueTop-gap)};
        hueLabel_={left,hueTop,left+px(30),hueBottom};
        ui::place(hue_,{hueLabel_.right,hueTop,right,hueBottom});
        // Allow nine HEX characters plus four three-digit decimal values.
        const int hexWidth=std::max(px(88),width*36/100);
        swatch_={left,labels,left+hexWidth,footer};
        ui::place(hex_,{left,footer,swatch_.right,bottom});
        for(int i=0;i<4;++i) {
            const int x=swatch_.right+MulDiv(i,width-hexWidth,4)+gap;
            const int end=swatch_.right+MulDiv(i+1,width-hexWidth,4);
            channelLabels_[i]={x-gap/2,labels,end+gap/2,footer};
            ui::place(channels_[i],{x,footer,end,bottom});
        }
        if(openAlpha_>=0) {
            const int edge=openAlpha_?right:(left+right)/2-px(4);
            const int height=std::min(px(192),int(square_.bottom)-squareTop);
            SetWindowPos(alpha_,HWND_TOP,edge-px(28),squareTop,px(28),height,SWP_NOACTIVATE|SWP_SHOWWINDOW);
        }
        InvalidateRect(window_,nullptr,FALSE);
        return;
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
    if(channels_[0]) for(unsigned i=0;i<channels_.size();++i)
        if(IntersectRect(&intersection,&dirty,&channelLabels_[i]))
            ui_->text(dc,channelLabels_[i],channelNames[i],Type::caption,c.muted,DT_SINGLELINE|DT_VCENTER|DT_CENTER);
}

void ColorPicker::toggle_alpha(int index) {
    if(openAlpha_>=0) {
        set_tool_button_active(alphaButtons_[openAlpha_],false);
        if(openAlpha_==index) index=-1;
    }
    openAlpha_=index;
    if(index<0) {
        ShowWindow(alpha_,SW_HIDE);
        return;
    }
    select_slot(ColorSlot(index));
    set_tool_button_active(alphaButtons_[index],true);
    layout();
    SetFocus(alpha_);
}

void ColorPicker::paint_slider(HWND control,HDC dc) {
    RECT area{};
    GetClientRect(control,&area);
    fill(dc,area,ui_->colors().surface);
    if(control==alpha_&&alphaButtons_[0]) {
        const int mid=area.right/2,pad=ui_->px(9);
        const RECT bar{mid-ui_->px(6),pad,mid+ui_->px(6),std::max<LONG>(pad+1,area.bottom-pad)};
        std::array<std::uint32_t,192> stops{};
        for(unsigned y=0;y<96;++y) for(unsigned x=0;x<2;++x)
            stops[y*2+x]=blend(rgb_,255-y*255/95,((y/3+x)&1)?151:230);
        bitmap(dc,bar,2,96,stops.data());
        frame(dc,bar,ui_->colors().border,ui_->px(1));
        marker(dc,*ui_,mid,bar.top+MulDiv(255-a_,bar.bottom-bar.top-1,255),ui_->px(6));
        frame(dc,area,ui_->colors().focus,ui_->px(1));
        return;
    }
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
    case WM_SHOWWINDOW:
        if(!wp&&openAlpha_>=0) toggle_alpha(-1);
        break;
    case WM_SIZE:layout();return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        const auto dc=BeginPaint(window_,&ps);
        colorBuffer.draw(dc,ps.rcPaint,[&](HDC target) { paint(target,ps.rcPaint); });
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
    case WM_NOTIFY: {
        const auto header=reinterpret_cast<NMHDR*>(lp);
        if(header && sliderTip_ && header->hwndFrom==sliderTip_ && header->code==TTN_GETDISPINFOW) {
            auto& info=*reinterpret_cast<NMTTDISPINFOW*>(lp);
            swprintf_s(info.szText,tipAlpha_?L"%d":L"%d°",tipValue_);
            return 0;
        }
        break;
    }
    case WM_VSCROLL:case WM_HSCROLL:
        if(reinterpret_cast<HWND>(lp)==hue_) {
            const int hue=int(SendMessageW(hue_,TBM_GETPOS,0,0));
            if(h_!=hue) {
                h_=hue;
                InvalidateRect(hue_,nullptr,FALSE);
                InvalidateRect(window_,&square_,FALSE);
                changed();
            }
        } else if(reinterpret_cast<HWND>(lp)==alpha_) {
            const int position=int(SendMessageW(alpha_,TBM_GETPOS,0,0));
            const int alpha=alphaButtons_[0]?255-position:position;
            if(a_!=alpha) {
                a_=alpha;
                // Custom markers extend past the native thumb's dirty rectangle.
                InvalidateRect(alpha_,nullptr,FALSE);
                write_hex();
                if(!swatches_[0]) InvalidateRect(window_,&swatch_,FALSE);
                publish();
            }
        }
        return 0;
    case WM_COMMAND:
        if(HIWORD(wp)==BN_CLICKED&&LOWORD(wp)>=alphaButtonId&&LOWORD(wp)<alphaButtonId+2) {
            toggle_alpha(LOWORD(wp)-alphaButtonId);
            return 0;
        }
        if(!writing_&&LOWORD(wp)>=channelId&&LOWORD(wp)<channelId+channels_.size()) {
            if(HIWORD(wp)==EN_CHANGE||HIWORD(wp)==EN_KILLFOCUS)
                read_channel(LOWORD(wp)-channelId,HIWORD(wp)==EN_KILLFOCUS);
            return 0;
        }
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
            const HWND picker=window_;
            SetFocus(picker);
            if(GetWindowLongPtrW(picker,GWLP_USERDATA)!=reinterpret_cast<LONG_PTR>(this)) return 0;
            bool restoreHue=false;
            if(swatches_[0]) {
                const int hue=h_;
                select_slot(msg==WM_RBUTTONDOWN?ColorSlot::secondary:ColorSlot::primary);
                restoreHue=h_!=hue;
                if(restoreHue) {
                    h_=hue;
                    SendMessageW(hue_,TBM_SETPOS,FALSE,h_);
                    InvalidateRect(hue_,nullptr,FALSE);
                    InvalidateRect(window_,&square_,FALSE);
                }
            }
            SetCapture(picker);
            if(GetCapture()!=picker) return 0;
            dragButton_=msg==WM_LBUTTONDOWN?WM_LBUTTONUP:WM_RBUTTONUP;
            choose(p,restoreHue);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if(dragButton_ && GetCapture()==window_) choose({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
        return 0;
    case WM_LBUTTONUP:case WM_RBUTTONUP:
        if(dragButton_==msg && GetCapture()==window_) {
            const HWND picker=window_;
            choose({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
            // A synchronous colour notification can transfer capture to another control.
            if(GetCapture()==picker) ReleaseCapture();
        }
        return 0;
    case WM_CAPTURECHANGED:
        if(dragButton_) {
            dragButton_=0;
            if(swatches_[0]) SendMessageW(notification_,color_picker_drag_end,id_,0);
        }
        return 0;
    case WM_SETFOCUS:case WM_KILLFOCUS:
        InvalidateRect(window_,&square_,FALSE);
        if(msg==WM_KILLFOCUS && dragButton_ && GetCapture()==window_) {
            ReleaseCapture();
            return 0;
        }
        break;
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
        self->sliderTip_=nullptr;
        self->window_=self->hex_=self->hue_=self->alpha_=nullptr;
        self->quickColors_={};
    }
    return result;
}

LRESULT CALLBACK ColorPicker::hex_proc(HWND edit,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR ref){
    auto* self=reinterpret_cast<ColorPicker*>(ref);
    if(msg==WM_NCCALCSIZE&&self->alphaButtons_[0]) {
        auto& area=wp?reinterpret_cast<NCCALCSIZE_PARAMS*>(lp)->rgrc[0]:*reinterpret_cast<RECT*>(lp);
        const auto outer=area;
        const auto result=DefSubclassProc(edit,msg,wp,lp);
        const int pad=self->ui_->px(4);
        area.left=outer.left+pad;
        area.right=std::max(area.left,outer.right-pad);
        return result;
    }
    if(msg==WM_PAINT && edit==self->hex_ && GetFocus()!=edit) {
        PAINTSTRUCT ps{};
        const auto dc=BeginPaint(edit,&ps);
        RECT area{};
        GetClientRect(edit,&area);
        wchar_t value[12]{};
        GetWindowTextW(edit,value,int(std::size(value)));
        const auto& ui=*self->ui_;
        colorBuffer.draw(dc,ps.rcPaint,[&](HDC target) {
            fill(target,area,ui.colors().surface);
            ui.text(target,area,value,Type::body,ui.colors().text,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
        });
        EndPaint(edit,&ps);
        return 0;
    }
    if(msg==WM_ERASEBKGND && edit==self->hex_ && GetFocus()!=edit) return 1;
    if(msg==WM_KEYDOWN && wp==VK_RETURN) {
        if(edit!=self->hex_) self->read_channel(GetDlgCtrlID(edit)-channelId,true);
        else if(!self->read_hex()) MessageBeep(MB_ICONWARNING);
        return 0;
    }
    if(msg==WM_NCDESTROY) RemoveWindowSubclass(edit,hex_proc,id);
    return DefSubclassProc(edit,msg,wp,lp);
}

void ColorPicker::slider_tip(HWND slider,POINT point,int value) {
    TTTOOLINFOW info{sizeof(info)};
    info.hwnd=window_;
    info.uId=1;
    info.uFlags=TTF_TRACK|TTF_ABSOLUTE|TTF_TRANSPARENT;
    const auto tool=reinterpret_cast<LPARAM>(&info);
    if(value<0) {
        if(sliderTip_) SendMessageW(sliderTip_,TTM_TRACKACTIVATE,FALSE,tool);
        tipValue_=-1;
        return;
    }
    if(!sliderTip_) {
        sliderTip_=CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOACTIVATE,TOOLTIPS_CLASSW,nullptr,
            WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX|TTS_NOANIMATE|TTS_NOFADE,
            0,0,0,0,window_,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!sliderTip_) return;
        // Tracking re-queries the callback text. Updating it separately would paint twice.
        info.lpszText=LPSTR_TEXTCALLBACKW;
        if(!SendMessageW(sliderTip_,TTM_ADDTOOLW,0,tool)) {
            DestroyWindow(sliderTip_);
            sliderTip_=nullptr;
            return;
        }
    }
    const int previous=tipValue_;
    tipValue_=value;
    tipAlpha_=slider==alpha_;
    ClientToScreen(slider,&point);
    const int gap=ui_->px(18);
    int x=point.x+gap,y=point.y-ui_->px(slider==hue_?36:12);
    MONITORINFO monitor{sizeof(monitor)};
    if(GetMonitorInfoW(MonitorFromPoint(point,MONITOR_DEFAULTTONEAREST),&monitor)) {
        const auto& work=monitor.rcWork;
        if(x+ui_->px(48)>work.right) x=point.x-gap-ui_->px(48);
        if(y<work.top&&slider==hue_) y=point.y+gap;
        y=std::clamp(y,int(work.top),int(work.bottom)-ui_->px(28));
    }
    if(previous<0 || tipPosition_.x!=x || tipPosition_.y!=y) {
        tipPosition_={x,y};
        SendMessageW(sliderTip_,TTM_TRACKPOSITION,0,MAKELPARAM(x,y));
    } else if(previous!=value) SendMessageW(sliderTip_,TTM_UPDATE,0,0);
    if(previous<0) SendMessageW(sliderTip_,TTM_TRACKACTIVATE,TRUE,tool);
}

void ColorPicker::slide(HWND slider,POINT point) {
    const bool vertical=slider==alpha_;
    RECT track{};
    if(vertical) {
        GetClientRect(slider,&track);
        track.top=ui_->px(9);
        track.bottom-=track.top;
    } else SendMessageW(slider,TBM_GETCHANNELRECT,0,reinterpret_cast<LPARAM>(&track));
    const int span=std::max(1L,vertical?track.bottom-track.top-1:track.right-track.left-1);
    const int offset=vertical?point.y-track.top:point.x-track.left;
    const int pos=MulDiv(std::clamp(offset,0,span),vertical?255:359,span);
    if(pos!=(vertical?255-a_:h_)) {
        // The scroll handler invalidates the whole custom marker after updating the colour.
        SendMessageW(slider,TBM_SETPOS,FALSE,pos);
        SendMessageW(window_,vertical?WM_VSCROLL:WM_HSCROLL,TB_THUMBTRACK,reinterpret_cast<LPARAM>(slider));
    }
    if(GetCapture()==slider) slider_tip(slider,point,vertical?a_:h_);
}

LRESULT CALLBACK ColorPicker::slider_proc(HWND slider,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR ref) {
    auto* self=reinterpret_cast<ColorPicker*>(ref);
    if(self->alphaButtons_[0]) {
        const auto attached=[&] {
            DWORD_PTR current{};
            return GetWindowSubclass(slider,slider_proc,id,&current) && current==ref;
        };
        switch(msg) {
        case WM_LBUTTONDOWN:case WM_RBUTTONDOWN:
            if(self->sliderRelease_) return 0;
            SetFocus(slider);
            if(!attached()) return 0;
            if(slider==self->hue_)
                self->select_slot(msg==WM_RBUTTONDOWN?ColorSlot::secondary:ColorSlot::primary);
            SetCapture(slider);
            if(GetCapture()!=slider) return 0;
            self->sliderRelease_=msg==WM_RBUTTONDOWN?WM_RBUTTONUP:WM_LBUTTONUP;
            self->slide(slider,{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
            return 0;
        case WM_MOUSEMOVE:
            if(self->sliderRelease_&&GetCapture()==slider)
                self->slide(slider,{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
            return 0;
        case WM_LBUTTONUP:case WM_RBUTTONUP:
            if(self->sliderRelease_==msg&&GetCapture()==slider) {
                self->slide(slider,{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
                if(GetCapture()==slider) ReleaseCapture();
            }
            return 0;
        case WM_CAPTURECHANGED:
            if(self->sliderRelease_) {
                self->sliderRelease_=0;
                self->slider_tip(slider,{},-1);
                SendMessageW(self->notification_,color_picker_drag_end,self->id_,0);
            }
            break;
        case WM_KILLFOCUS:
            if(GetCapture()==slider) {
                ReleaseCapture();
                if(!attached()) return 0;
            }
            if(slider==self->alpha_&&self->openAlpha_>=0&&
               reinterpret_cast<HWND>(wp)!=self->alphaButtons_[self->openAlpha_])
                self->toggle_alpha(-1);
            break;
        case WM_KEYDOWN:
            if(slider==self->alpha_&&(wp==VK_ESCAPE||wp==VK_RETURN)) {
                SetFocus(self->window_);
                return 0;
            }
            break;
        }
    }
    switch(msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        const auto dc=BeginPaint(slider,&ps);
        colorBuffer.draw(dc,ps.rcPaint,[&](HDC target){self->paint_slider(slider,target);});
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
