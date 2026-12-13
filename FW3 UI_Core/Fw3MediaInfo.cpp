#include "Fw3MediaInfo.hpp"
#include <algorithm>

namespace fw3::ui {
bool MediaInfoOverlay::show(HWND video,const Context& ui,MediaInfo info) {
    ui_=&ui;
    if (!window_) {
        window_=CreateWindowExW(WS_EX_LAYERED|WS_EX_NOACTIVATE|WS_EX_TRANSPARENT,
            WC_STATICW,L"재생 정보",WS_CHILD|WS_CLIPSIBLINGS,0,0,0,0,video,nullptr,nullptr,nullptr);
        if (!window_ || !SetWindowSubclass(window_,proc,1,reinterpret_cast<DWORD_PTR>(this))) {
            hide();
            return false;
        }
    }
    if (info_==info && IsWindowVisible(window_)) return true;
    const bool resize=info_.rows.size()!=info.rows.size() || !IsWindowVisible(window_);
    info_=std::move(info);
    if (!resize) return present();
    layout();
    return window_!=nullptr;
}

void MediaInfoOverlay::hide() {
    if (window_) DestroyWindow(window_);
    release_buffer();
    window_=nullptr;
    info_={};
    page_=0;
}

void MediaInfoOverlay::layout() {
    if (!window_) return;
    RECT box{};
    GetClientRect(GetParent(window_),&box);
    const auto& ui=*ui_;
    const int margin=ui.px(12);
    const int maxWidth=box.right-2*margin, maxHeight=box.bottom-2*margin;
    if (maxWidth<ui.px(160) || maxHeight<ui.px(52)) {
        ShowWindow(window_,SW_HIDE);
        return;
    }
    pad_=ui.px(14);
    header_=ui.px(65);
    footer_=maxHeight>=ui.px(121)?ui.px(36):0;
    const int available=maxHeight-footer_;
    const int count=int(info_.rows.size());
    const bool compact=available<header_+ui.px(23)*count+pad_;
    step_=ui.px(compact?19:23);
    columns_=maxWidth>=ui.px(660) && available<header_+step_*count+pad_ ? 2:1;
    lines_=std::min((count+columns_-1)/columns_,std::max(0,(available-header_-pad_)/step_));
    const int capacity=std::max(1,lines_*columns_);
    pages_=std::max(1,(count+capacity-1)/capacity);
    page_=std::min(page_,pages_-1);
    const int width=std::min(maxWidth,ui.px(columns_==1?444:856));
    const int height=std::min(maxHeight,header_+step_*lines_+pad_+footer_);
    const int y=height-footer_;
    measure_={pad_,y,pad_+ui.px(108),height};
    copy_={width-pad_-ui.px(94),y,width-pad_,height};
    next_={width/2-ui.px(39),y,width/2+ui.px(39),height};
    if (size_.cx!=width || size_.cy!=height) {
        release_buffer();
        BITMAPINFO bmi{};
        bmi.bmiHeader={sizeof(BITMAPINFOHEADER),width,-height,1,32,BI_RGB};
        void* bits{};
        memory_=CreateCompatibleDC(nullptr);
        bitmap_=CreateDIBSection(memory_,&bmi,DIB_RGB_COLORS,&bits,nullptr,0);
        if (!memory_ || !bitmap_ || !SelectObject(memory_,bitmap_)) { hide(); return; }
        size_={width,height};
    }
    // Publish the complete surface before exposing the child, including on resize.
    if (!present()) { hide(); return; }
    SetWindowPos(window_,HWND_TOP,margin,margin,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);
}

void MediaInfoOverlay::release_buffer() {
    if (memory_) DeleteDC(memory_);
    if (bitmap_) DeleteObject(bitmap_);
    memory_=nullptr;
    bitmap_=nullptr;
    size_={};
}

bool MediaInfoOverlay::present() {
    if (!memory_) return false;
    paint(memory_);
    POINT origin{};
    BLENDFUNCTION blend{AC_SRC_OVER,0,static_cast<BYTE>(ui_->high_contrast()?255:232),0};
    return UpdateLayeredWindow(window_,nullptr,nullptr,&size_,memory_,&origin,0,&blend,ULW_ALPHA)!=FALSE;
}

void MediaInfoOverlay::paint(HDC dc) {
    const RECT box{0,0,size_.cx,size_.cy};
    const auto& ui=*ui_;
    const auto& c=ui.colors();
    const auto fg=ui.high_contrast()?c.text:RGB(242,248,251);
    const auto hint=ui.high_contrast()?c.muted:RGB(168,190,202);
    const auto mint=ui.high_contrast()?c.text:RGB(111,231,206);
    const auto line=ui.high_contrast()?c.border:RGB(56,78,92);
    fill(dc,box,ui.high_contrast()?c.surface:RGB(12,25,35));
    const int right=box.right-pad_;
    const int split=right-ui.px(152);
    ui.text(dc,{pad_,ui.px(6),split,ui.px(28)},info_.state.c_str(),Type::caption,mint);
    ui.text(dc,{split,ui.px(6),right,ui.px(28)},info_.clock.c_str(),Type::caption,fg,
            DT_RIGHT|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
    ui.text(dc,{pad_,ui.px(27),right,ui.px(52)},info_.title.c_str(),Type::strong,fg);
    RECT meter{pad_,ui.px(56),right,ui.px(58)};
    fill(dc,meter,line);
    meter.right=pad_+int((right-pad_)*std::clamp(info_.progress,0.,1.));
    fill(dc,meter,mint);
    const int colWidth=(box.right-pad_)/columns_;
    const int first=page_*lines_*columns_;
    for (int i=0;i<lines_*columns_ && first+i<int(info_.rows.size());++i) {
        const auto& [key,value]=info_.rows[first+i];
        const int left=pad_+i/lines_*colWidth, y=header_+(i%lines_)*step_;
        const int x=left+ui.px(86);
        ui.text(dc,{left,y,x-ui.px(4),y+step_},key.c_str(),Type::smallCaption,hint);
        ui.text(dc,{x,y,left+colWidth-pad_,y+step_},value.c_str(),Type::caption,fg);
    }
    if(!footer_)return;
    fill(dc,{pad_,copy_.top,right,copy_.top+1},line);
    const auto button=[&](RECT r,ToolIcon icon,const wchar_t* label){
        draw_tool_icon(dc,ui,icon,{r.left,r.top+(footer_-ui.px(16))/2},mint);
        r.left+=ui.px(21);
        ui.text(dc,r,label,Type::caption,mint,DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
    };
    if(info_.canMeasure)button(measure_,info_.measuring?ToolIcon::stop:ToolIcon::clock,
        info_.measuring?L"측정 종료":L"구간 측정");
    button(copy_,ToolIcon::files,L"정보 복사");
    if(pages_>1)button(next_,ToolIcon::next,(std::to_wstring(page_+1)+L" / "+std::to_wstring(pages_)).c_str());
}

MediaInfoOverlay::Action MediaInfoOverlay::action_at(POINT point) const {
    if(!window_||!IsWindowVisible(window_)||!footer_)return Action::none;
    MapWindowPoints(GetParent(window_),window_,&point,1);
    if(info_.canMeasure&&PtInRect(&measure_,point))return Action::measure;
    if(PtInRect(&copy_,point))return Action::copy;
    if(pages_>1&&PtInRect(&next_,point))return Action::next;
    return Action::none;
}
void MediaInfoOverlay::next_page(){
    if(window_&&pages_>1){page_=(page_+1)%pages_;present();}
}
std::wstring MediaInfoOverlay::text() const {
    std::wstring value=info_.title+L"\r\n"+info_.state+L"  "+info_.clock;
    for(const auto& [key,row]:info_.rows)value+=L"\r\n"+key+L"  "+row;
    return value;
}

LRESULT CALLBACK MediaInfoOverlay::proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR ref) {
    auto& self=*reinterpret_cast<MediaInfoOverlay*>(ref);
    switch (msg) {
    case WM_NCHITTEST: return HTTRANSPARENT;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd,&ps);
        EndPaint(hwnd,&ps);
        return 0;
    }
    case WM_NCDESTROY:
        self.release_buffer();
        self.window_=nullptr;
        RemoveWindowSubclass(hwnd,proc,id);
        break;
    }
    return DefSubclassProc(hwnd,msg,wp,lp);
}
}
