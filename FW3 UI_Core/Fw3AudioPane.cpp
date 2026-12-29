#include "Fw3AudioPane.hpp"
#include <limits>
#include <windowsx.h>
#include <cmath>

namespace fw3::ui {
bool AudioPane::create(HWND owner, const Context& ui, Commands ids) {
    ui_ = &ui;
    ids_ = ids;
    window = CreateWindowExW(WS_EX_CONTROLPARENT, WC_STATICW, L"오디오 분석 및 편집",
        WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS | SS_NOTIFY, 0,0,0,0,owner,nullptr,nullptr,nullptr);
    if (!window || !SetWindowSubclass(window, procedure, 1, reinterpret_cast<DWORD_PTR>(this))) return false;
    panelDivider_=create_pane_divider(window,ui,DividerDirection::horizontal);
    if(!panelDivider_)return false;
    const auto add = [&](UINT id, ToolIcon icon, const wchar_t* label, bool text = false) -> HWND {
        const auto button = CreateWindowExW(0, WC_BUTTONW, label, WS_TABSTOP | WS_CHILD | WS_VISIBLE,
            0,0,0,0,window,reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)),nullptr,nullptr);
        if (!button || !style_tool_button(button, ui, icon, text ? ToolLabel::besideIcon : ToolLabel::iconOnly))
            return nullptr;
        add_tooltip(button, label);
        return button;
    };
    wave_=add(ids.wave,ToolIcon::toneCurve,L"단일 파형");
    spectrum_=add(ids.spectrum,ToolIcon::histogram,L"스펙트로그램");
    tracks_=add(ids.tracks,ToolIcon::playlist,L"멀티트랙");
    play_=add(ids.audition,ToolIcon::play,L"선택 구간 듣기");
    edit=add(ids.edit,ToolIcon::scissors,L"구간 편집 및 효과");
    save_=add(ids.save,ToolIcon::exportFile,L"오디오 내보내기");
    close_=add(ids.close,ToolIcon::mailReply,L"돌아가기 (F7)");
    addTrack_=add(ids.add,ToolIcon::layerAdd,L"빈 트랙 추가");
    undo_=add(ids.undo,ToolIcon::restore,L"실행 취소 (Ctrl+Z)");
    redo_=add(ids.redo,ToolIcon::redo,L"다시 실행 (Ctrl+Y)");
    properties_=add(ids.properties,ToolIcon::sparkles,L"클립 속성 및 효과");
    openProject_=add(ids.loadProject,ToolIcon::archive,L"멀티트랙 작업 열기…");
    saveProject_=add(ids.saveProject,ToolIcon::save,L"멀티트랙 작업 저장…");
    newProject_=add(ids.newProject,ToolIcon::newFile,L"현재 파일로 새 믹스");
    return tracks_&&wave_&&spectrum_&&play_&&edit&&save_&&close_&&addTrack_&&undo_&&redo_&&
           properties_&&openProject_&&saveProject_&&newProject_;
}

void AudioPane::place_panel(RECT area,bool visible,State state) {
    state_=state;
    if (!window) return;
    if (visible) {
        place(window, area);
        arrange();
    } else {
        request({});
        base_.clear();
        frame_.clear();
        rebuild_ = true;
    }
    ShowWindow(window, visible ? SW_SHOWNA : SW_HIDE);
}

void AudioPane::arrange() {
    rebuild_ = true;
    RECT area{};
    GetClientRect(window, &area);
    const auto& ui = *ui_;
    const int size = ui.px(metrics::toolbarButton), inset = ui.px(4);
    bar_={};
    const bool mix=!rows_.empty();
    const int step=size+ui.px(2),top=ui.px(metrics::paneDivider);
    place(panelDivider_,{0,0,area.right,mix?top:0});
    const int footer=state_.inspector?area.bottom:area.bottom-ui.px(32);
    const int right=area.right-size-inset;
    const auto button=[&](HWND h,int x,int y,bool visible,bool enabled){
        if(visible){
            place(h,{x,y,x+size,y+size});
            set_tool_button_enabled(h,enabled);
        }
        ShowWindow(h,visible?SW_SHOWNA:SW_HIDE);
    };
    const bool enable=state_.enabled;
    const bool local=mix&&!state_.inspector;
    const int y=mix?footer+ui.px(2):inset;
    button(close_,right,mix?y:inset,!state_.inspector,true);
    button(addTrack_,inset,top,mix,enable&&track_count()<8);
    button(undo_,inset+step,top,mix,enable&&state_.undo);
    button(redo_,inset+step*2,top,mix,enable&&state_.redo);
    button(properties_,inset,y,local,enable&&mix&&rows_[lane_].length>0);
    button(wave_,inset+(mix?step:0),y,!mix||local,enable&&!state_.video);
    button(spectrum_,inset+(mix?step*2:0),mix?y:y+step,!mix||local,enable&&!state_.video);
    button(openProject_,inset+(mix?step*3:0),mix?y:y+3*step,!mix||local,enable);
    button(saveProject_,inset+step*4,y,local,enable);
    button(newProject_,inset+step*5,y,local,enable);
    button(tracks_,inset,inset+step*2,!mix,enable);
    button(edit,right,inset+step,!mix,enable);
    button(play_,right,inset+step*2,!mix,enable&&selected());
    button(save_,right,inset+step*3,!mix,enable);
    footerLeft_=local?inset+step*6+ui.px(6):ui.px(8);
    plot_={ui.px(!mix?86:area.right<ui.px(520)?132:156),mix?top+size+inset:ui.px(9),
           area.right-ui.px(36),mix?footer:area.bottom-ui.px(26)};
    track_buttons();
    InvalidateRect(window,nullptr,FALSE);
}

void AudioPane::reset(double from, double to, bool spectrum, int rate, std::wstring text) {
    rebuild_ = true;
    if (!rows_.empty()) {
        if(scrubbing_&&GetCapture()==window)ReleaseCapture();
        rangeDrag_=false;
        rows_.clear();trackCount_=0;compact_.fill(false);
        request({});
        dragging_=false;
        arrange();
    }
    set_tool_button_active(tracks_,false);
    pixels_.clear();
    start_ = anchor_ = cursor_ = from;
    limit_ = to;
    frequency_ = spectrum;
    rate_ = rate;
    hover_ = -1;
    set_tool_button_active(wave_, !frequency_);
    set_tool_button_active(spectrum_, frequency_);
    status(std::move(text));
}

void AudioPane::status(std::wstring text) {
    status_ = std::move(text);
    if(!IsRectEmpty(&inspector_))InvalidateRect(GetParent(window),&inspector_,FALSE);
    if (window) InvalidateRect(window, nullptr, FALSE);
}

void AudioPane::select(double a, double b) {
    anchor_ = a;
    cursor_ = b;
    if(rows_.empty())set_tool_button_enabled(play_,state_.enabled&&selected());
    InvalidateRect(window, nullptr, FALSE);
}

void AudioPane::display(std::vector<DWORD> pixels, int width, int height) {
    rebuild_ = true;
    width_ = width;
    height_ = height;
    pixels_ = std::move(pixels);
    status({});
}

int AudioPane::x(double seconds) const {
    if (limit_ <= start_) return plot_.left;
    return plot_.left + int(std::clamp((seconds-start_)/(limit_-start_),0.,1.)*(plot_.right-plot_.left-1));
}
double AudioPane::time(int pos) const {
    const int width = std::max(1L,plot_.right-plot_.left-1);
    return start_ + std::clamp(double(pos-plot_.left)/width,0.,1.)*(limit_-start_);
}

void AudioPane::invalidate_marker(double t) {
    if (t < start_ || t > limit_) return;
    const int pos = x(t);
    RECT dirty{pos-ui_->px(6),plot_.top-ui_->px(7),pos+ui_->px(6),plot_.bottom};
    InvalidateRect(window,&dirty,FALSE);
}

void AudioPane::set_position(double position) {
    if(scrubbing_)position=scrubTime_;
    const double before = position_;
    position_ = position;
    if(before!=position&&!IsRectEmpty(&transport_)){
        RECT dirty=transport_;
        dirty.left+=ui_->px(150);
        dirty.right=std::min<LONG>(dirty.right,dirty.left+ui_->px(110));
        InvalidateRect(GetParent(window),&dirty,FALSE);
    }
    if (x(before) == x(position) && (before >= start_ && before <= limit_) ==
                                    (position >= start_ && position <= limit_)) return;
    invalidate_marker(before);
    invalidate_marker(position);
}

void AudioPane::pointer(double hover, int y, bool drag, double cursor) {
    const bool moved = hover != hover_;
    const bool selecting = drag && cursor != cursor_;
    if (!moved && !selecting && !(frequency_ && hover >= 0 && y != hoverY_)) return;
    if (moved) {
        invalidate_marker(hover_);
        invalidate_marker(hover);
    }
    hover_ = hover;
    hoverY_ = y;
    if (selecting) {
        const int pad = ui_->px(2);
        RECT change{std::min(x(cursor_),x(cursor))-pad,plot_.top,
                    std::max(x(cursor_),x(cursor))+pad+1,plot_.bottom};
        const bool wasSelected = selected();
        cursor_ = cursor;
        if (wasSelected != selected()) {
            if(rows_.empty())set_tool_button_enabled(play_,state_.enabled&&selected());
            change.left = std::min<LONG>(change.left,x(anchor_)-pad);
            change.right = std::max<LONG>(change.right,x(anchor_)+pad+1);
        }
        InvalidateRect(window,&change,FALSE);
    }
    if (status_.empty()) {
        RECT footer{};
        GetClientRect(window,&footer);
        footer.top = plot_.bottom;
        if (!selecting) footer.left = footer.right-ui_->px(172);
        InvalidateRect(window,&footer,FALSE);
    }
}

void AudioPane::Surface::clear() {
    if (dc) DeleteDC(dc);
    if (bitmap) DeleteObject(bitmap);
    dc = nullptr;
    bitmap = nullptr;
    size = {};
}

bool AudioPane::Surface::resize(HDC target, SIZE extent) {
    if (dc && size.cx == extent.cx && size.cy == extent.cy) return true;
    clear();
    dc = CreateCompatibleDC(target);
    bitmap = CreateCompatibleBitmap(target,extent.cx,extent.cy);
    if (!dc || !bitmap || !SelectObject(dc,bitmap)) {
        clear();
        return false;
    }
    size = extent;
    return true;
}

void AudioPane::paint(HDC dc, HRGN update) {
    RECT area{}, dirty{};
    GetClientRect(window,&area);
    if (IsRectEmpty(&area) || GetClipBox(dc,&dirty) == NULLREGION) return;
    const SIZE size{area.right,area.bottom};
    if (size.cx != base_.size.cx || size.cy != base_.size.cy || RectVisible(dc,&bar_))
        rebuild_ = true;
    if (!base_.resize(dc,size) || !frame_.resize(dc,size)) {
        rebuild_ = true;
        paint_base(dc);
        paint_overlay(dc);
        return;
    }
    if (rebuild_) {
        paint_base(base_.dc);
        rebuild_ = false;
    }
    const int width = dirty.right-dirty.left, height = dirty.bottom-dirty.top;
    // The marker and the readout are often at opposite ends of the panel.
    // Keep their disjoint update region when compositing off-screen.
    SelectClipRgn(frame_.dc,update);
    BitBlt(frame_.dc,dirty.left,dirty.top,width,height,base_.dc,dirty.left,dirty.top,SRCCOPY);
    paint_overlay(frame_.dc);
    BitBlt(dc,dirty.left,dirty.top,width,height,frame_.dc,dirty.left,dirty.top,SRCCOPY);
}

void AudioPane::lanes(std::vector<Lane> rows, size_t selected, std::wstring hint,bool keepPoints) {
    if(editing_clip()&&GetCapture()==window)ReleaseCapture();
    if (rows_.empty()) {
        scale_=1;
        start_=0;
    }
    const int prior=track_count();
    expandedRows_=0;
    rows_=std::move(rows);
    trackCount_=0;compact_.fill(false);
    for(const auto& r:rows_){
        trackCount_=std::max(trackCount_,int(r.track)+1);
        compact_.at(r.track)=r.folded;
    }
    lane_=rows_.empty()?0:std::min(selected,rows_.size()-1);
    if(track_count()!=prior)equalize();
    boundaries_.clear();
    grip_=-1;resize_=0;
    rangeDrag_=dragging_=false;
    if (rows_.empty()) return;
    if(!keepPoints){
        anchor_=cursor_=0;
        if(marked())update_range();
    }
    extent_=.01;
    for (const auto& r:rows_) extent_=std::max(extent_,(r.offset+r.length)*1.12);
    extent_=std::max({extent_,marks_[0],marks_[1]});
    const auto span=extent_/scale_;
    start_=std::clamp(start_,0.,extent_-span);
    limit_=start_+span;
    frequency_=false;
    hover_=-1;
    pixels_.clear();
    set_tool_button_active(tracks_,true);
    set_tool_button_active(wave_,false);
    set_tool_button_active(spectrum_,false);
    status(std::move(hint));
    arrange();
}

bool AudioPane::wheel(POINT screen,int delta,bool pan) {
    RECT box{};
    if(editing_clip())return true;
    if (rows_.empty() || !GetWindowRect(window,&box) || !PtInRect(&box,screen)) return false;
    ScreenToClient(window,&screen);
    if (pan) {
        const auto span=limit_-start_;
        start_=std::clamp(start_-delta*span/(5.*WHEEL_DELTA),0.,std::max(0.,extent_-span));
        limit_=start_+span;
        rebuild_=true;
        InvalidateRect(window,nullptr,FALSE);
    } else zoom(delta>0?1:-1,time(screen.x));
    return true;
}

void AudioPane::zoom(int direction,double anchor) {
    if (rows_.empty() || dragging_ || rangeDrag_) return;
    if (anchor<0) anchor=position_>=start_ && position_<=limit_?position_:(start_+limit_)/2;
    const double ratio=(anchor-start_)/(limit_-start_);
    scale_=direction==0 ? 1 : std::clamp(scale_*std::exp2(direction*.5),1.,std::max(1.,extent_/.1));
    const double span=extent_/scale_;
    start_=std::clamp(anchor-ratio*span,0.,extent_-span);
    limit_=start_+span;
    rebuild_=true;
    InvalidateRect(window,nullptr,FALSE);
}


void AudioPane::fit_selection(){
    if(rows_.empty()||!selected()||editing_clip())return;
    const double span=std::min(extent_,std::max(.1,(end()-begin())*1.14));
    scale_=extent_/span;
    start_=std::clamp((begin()+end()-span)/2,0.,extent_-span);
    limit_=start_+span;
    rebuild_=true;
    InvalidateRect(window,nullptr,FALSE);
}

int AudioPane::trim_hit(POINT pt)const{
    if(rows_.empty()||!state_.enabled||!PtInRect(&plot_,pt))return 0;
    const auto& c=rows_[lane_];
    const int center=(edge(c.track)+edge(c.track+1))/2;
    if(!c.length||std::abs(pt.y-center)>ui_->px(14))return 0;
    const auto start=c.offset,end=start+c.length;
    if(x(end)-x(start)<ui_->px(22))return 0;
    if(start>=start_&&pt.x>=x(start)&&pt.x<=x(start)+ui_->px(9))return -1;
    if(end<=limit_&&pt.x<=x(end)&&pt.x>=x(end)-ui_->px(9))return 1;
    return 0;
}

// A click fills the adjacent gap. Timeline padding and track order do not
// contribute to the project end, and overlapping material blocks extension.
void AudioPane::extend_edge(){
    const auto& clip=rows_[lane_];
    const double start=clip.offset,end=start+clip.length;
    double before=0,after=std::numeric_limits<double>::infinity(),last=end;
    for(const auto& other:rows_){
        if(&other==&clip||other.length<=0)continue;
        const double a=other.offset,b=a+other.length;
        last=std::max(last,b);
        if(other.track!=clip.track)continue;
        if(a<start)before=std::max(before,std::min(start,b));
        if(b>end)after=std::min(after,std::max(end,a));
    }
    const double speed=(clip.to-clip.from)*clip.duration/clip.length;
    if(!(speed>0))return;
    const double room=std::max(0.,clip.duration/speed-clip.length);
    if(trimSide_<0){
        const double head=clip.titleOnly?room:(clip.reverse?1-clip.to:clip.from)*clip.duration/speed;
        dragStart_=std::clamp(before,start-std::max(0.,head),start);
    }else{
        const double tail=clip.titleOnly?room:(clip.reverse?clip.from:1-clip.to)*clip.duration/speed;
        dragEnd_=std::clamp(std::min(after,last),end,end+std::max(0.,tail));
    }
}

void AudioPane::refresh_drag(double oldGuide){
    const auto track=rows_[lane_].track;
    RECT band{plot_.left,edge(track),plot_.right,edge(track+1)};
    InvalidateRect(window,&band,FALSE);
    if(oldGuide!=guide_){
        invalidate_marker(oldGuide);
        invalidate_marker(guide_);
    }
    if(state_.inspector){
        RECT r=inspector_;r.bottom=transport_.top;r.top=r.bottom-ui_->px(28);
        InvalidateRect(GetParent(window),&r,FALSE);
    }else{
        RECT r{footerLeft_,plot_.bottom,plot_.right,plot_.bottom+ui_->px(32)};
        InvalidateRect(window,&r,FALSE);
    }
}

void AudioPane::drag_clip(int px,bool free){
    if(!movedClip_&&std::abs(px-dragX_)<ui_->px(trimSide_?1:4))return;
    movedClip_=true;
    const auto& c=rows_[lane_];
    const double step=(limit_-start_)/std::max(1L,plot_.right-plot_.left-1);
    const double start=c.offset,end=start+c.length;
    const double speed=(c.to-c.from)*c.duration/c.length;
    double low=-start,high=86400.-start;
    if(trimSide_&&speed>0){
        const double head=c.titleOnly?std::max(0.,c.duration/speed-c.length):(c.reverse?1-c.to:c.from)*c.duration/speed;
        const double tail=c.titleOnly?std::max(0.,c.duration/speed-c.length):(c.reverse?c.from:1-c.to)*c.duration/speed;
        const auto minimum=std::min(c.length,std::max(.005,c.fps>0?1./(c.fps*speed):.005));
        if(trimSide_<0){low=std::max(low,-head);high=std::min(high,c.length-minimum);}
        else {low=minimum-c.length;high=std::max(0.,tail);}
    }
    if(high<low)return;
    const double raw=std::clamp((px-dragX_)*step,low,high);
    double delta=raw,distance=step*ui_->px(6);
    const auto previous=guide_;
    guide_=-1;
    if(!free){
        const auto align=[&](double anchor,double edgeTime){
            const double d=anchor-edgeTime;
            if(anchor<start_||anchor>limit_||d<low||d>high||std::abs(d-raw)>distance)return;
            distance=std::abs(d-raw);
            delta=d;
            guide_=anchor;
        };
        const auto match=[&](double t){
            if(trimSide_<=0)align(t,start);
            if(trimSide_>=0)align(t,end);
        };
        match(0);match(position_);
        for(double t:marks_)if(t>=0)match(t);
        for(const auto& other:rows_)if(&other!=&c&&other.length){
            match(other.offset);match(other.offset+other.length);
        }
        if(trimSide_&&c.video){
            for(const auto& b:boundaries_)if(b.track==c.track)match(b.at);
            if(guide_<0&&c.fps>0&&speed>0){
                const double fps=c.fps*speed;
                delta=std::clamp(std::round(raw*fps)/fps,low,high);
            }
        }
    }
    dragStart_=trimSide_>0?start:std::max(0.,start+delta);
    dragEnd_=trimSide_<0?end:end+delta;
    refresh_drag(previous);
}

void AudioPane::drag_feedback(HDC dc)const{
    const auto& r=rows_[lane_];
    if(!r.length)return;
    const auto& ui=*ui_;
    const auto& c=ui.colors();
    const bool moving=dragging_&&movedClip_;
    const double a=moving?dragStart_:r.offset,b=moving?dragEnd_:r.offset+r.length;
    const int left=x(a),right=x(b),top=edge(r.track)+1,bottom=edge(r.track+1)-1;
    const int mid=(top+bottom)/2;
    if(moving&&RectVisible(dc,&plot_)){
        const int before=x(r.offset),after=x(r.offset+r.length);
        const int shift=trimSide_?0:int(std::round((a-r.offset)*(plot_.right-plot_.left-1)/(limit_-start_)));
        // Keep the expensive base immutable until the edit is committed.
        fill(dc,{before,top,after,bottom},c.canvas);
        fill(dc,{left,top,right,bottom},c.subtle);
        const int from=std::max(left,before+shift),to=std::min(right,after+shift);
        if(to>from&&base_.dc)BitBlt(dc,from,top,to-from,bottom-top,base_.dc,from-shift,top,SRCCOPY);
        frame(dc,{left,top,right,bottom},c.accent,ui.px(2));
        if(guide_>=0)fill(dc,{x(guide_),plot_.top,x(guide_)+ui.px(1),plot_.bottom},RGB(255,197,88));
    }
    if(right-left<ui.px(22)||bottom-top<ui.px(22))return;
    const int half=std::min(ui.px(13),(bottom-top)/2);
    const auto grip=[&](int px){
        fill(dc,{px-ui.px(4),mid-half,px+ui.px(4),mid+half},c.accent);
        fill(dc,{px,mid-half/2,px+ui.px(1),mid+half/2},c.onAccent);
    };
    if(a>=start_)grip(left+ui.px(4));
    if(b<=limit_)grip(right-ui.px(4));
}

void AudioPane::equalize(){
    const int count=track_count();
    for(int i=0;i<=count;++i)edges_[i]=double(i)/std::max(1,count);
    rebuild_=true;
    track_buttons();
    InvalidateRect(window,nullptr,FALSE);
}
bool AudioPane::folded(int track)const{
    return track>=0&&track<trackCount_&&compact_[track];
}
// Sum the original pixel spans, so folding never redistributes a row's
// height to its neighbours, even with unequal dividers or fractional DPI.
int AudioPane::visible_rows(int height,int count)const{
    const int compact=ui_->px(32);
    int end=0,removed=0;
    for(int k=0;k<count;++k){
        const int start=end;
        end=int(std::round(height*edges_[k+1]));
        if(folded(k))removed+=std::max(0,end-start-compact);
    }
    return end-removed;
}
int AudioPane::edge(int i)const{
    const int n=track_count(),height=std::max(0L,plot_.bottom-plot_.top);
    if(!n||i<=0)return plot_.top;
    return plot_.top+std::min(height,visible_rows(std::max(height,expandedRows_),std::min(i,n)));
}
int AudioPane::divider(POINT pt)const{
    if(pt.x<0||pt.x>plot_.right)return 0;
    for(int i=1;i<=track_count();++i)if(!folded(i-1)&&!folded(i)&&std::abs(pt.y-edge(i))<=ui_->px(3))return i;
    return 0;
}
int AudioPane::handle(POINT pt)const{
    if(rows_.empty())return -1;
    if(!PtInRect(&plot_,pt))return -1;
    int best=-1,distance=ui_->px(6);
    for(int k=0;k<2;++k)if(marks_[k]>=start_&&marks_[k]<=limit_){
        const int d=std::abs(int(pt.x)-x(marks_[k]));
        if(d<=distance){distance=d;best=k;}
    }
    return best;
}
void AudioPane::update_range(){
    if(marks_[0]>=0&&marks_[1]>=0){
        anchor_=marks_[0];cursor_=marks_[1];
    }else anchor_=cursor_=std::max(0.,click_);
    InvalidateRect(window,nullptr,FALSE);
    if(!IsRectEmpty(&inspector_))InvalidateRect(GetParent(window),&inspector_,FALSE);

}
void AudioPane::mark(int which){
    if(which<0)marks_[0]=marks_[1]=-1;
    else if(click_>=0&&which<2){
        marks_[which]=click_;
        if(marks_[0]>=0&&marks_[1]>=0&&marks_[0]>marks_[1])std::swap(marks_[0],marks_[1]);
    }
    update_range();
}
static constexpr UINT_PTR scrubTimer=29;
bool AudioPane::on_playhead(POINT p)const{
    return !rows_.empty()&&limit_>start_&&position_>=start_&&position_<=limit_&&
        p.y>=plot_.top-ui_->px(12)&&p.y<plot_.top&&std::abs(p.x-x(position_))<=ui_->px(8);
}
void AudioPane::move_playhead(int px,bool finish){
    const int pos=px-scrubGrab_;
    if(pos!=scrubOrigin_)scrubMoved_=true;
    if(!scrubMoved_)return;
    scrubTime_=pos==scrubOrigin_?scrubStart_:std::clamp(snapped(pos),0.,scrubEnd_);
    set_position(scrubTime_);
    // Keep the marker at pointer speed, coalescing expensive decoder seeks.
    const auto now=GetTickCount64();
    if(!finish&&now<nextScrub_&&SetTimer(window,scrubTimer,UINT(nextScrub_-now),nullptr))return;
    KillTimer(window,scrubTimer);
    nextScrub_=now+33;
    if(finish)click_=scrubTime_;
    SendMessageW(GetParent(window),WM_COMMAND,ids_.seek,0);
}
void AudioPane::clicked(double t){
    click_=anchor_=cursor_=t;
    SendMessageW(GetParent(window),WM_COMMAND,ids_.seek,0);
    if(marked())update_range();
    InvalidateRect(window,nullptr,FALSE);
}
bool AudioPane::hit(POINT point,bool wholeTrack) {
    if (point.y<plot_.top || point.y>=plot_.bottom || rows_.empty()) return false;
    unsigned track=0;
    while(track<unsigned(track_count())&&point.y>=edge(track+1))++track;
    if(track>=unsigned(track_count()))return false;
    const auto selectLane=[&](size_t index){
        if(lane_==index)return;
        if(!marked())anchor_=cursor_=0;
        lane_=index;
        rebuild_=true;
        InvalidateRect(window,nullptr,FALSE);
        if(ids_.changed)PostMessageW(GetParent(window),ids_.changed,0,0);
    };
    size_t fallback=rows_.size();
    for (size_t k=0;k<rows_.size();++k) {
        const auto index=(lane_+rows_.size()-k-(GetKeyState(VK_SHIFT)<0?1:0))%rows_.size();
        const auto& r=rows_[index];
        if (r.track!=track) continue;
        if (fallback==rows_.size()) fallback=index;
        if (point.x<plot_.left || (time(point.x)>=r.offset && time(point.x)<=r.offset+r.length)) {
            selectLane(index);
            return true;
        }
    }
    if(wholeTrack && fallback<rows_.size()){
        selectLane(fallback);
        return true;
    }
    return false;
}

namespace {
constexpr UINT stripReady=WM_APP+94;
constexpr int trackButtonBase=24500;
}

void AudioPane::request(std::vector<Tile> tiles) {
    std::lock_guard lock(mutex_);
    if(tiles==wanted_)return;
    wanted_=std::move(tiles);
    ++revision_;
    queue_.clear();
    if(wanted_.empty()){
        cache_.clear();timeCache_.clear();
        return;
    }
    auto find=[&](const Tile& key){
        return std::find_if(cache_.begin(),cache_.end(),[&](const auto& item){return item.key==key;});
    };
    std::vector<Tile> pending;
    for(const auto& key:wanted_){
        if(key.w==0){
            if(std::none_of(timeCache_.begin(),timeCache_.end(),[&](const auto& t){return t.key==key;}))
                queue_.push_back({{key},false});
            continue;
        }
        auto it=find(key);
        if(it!=cache_.end()&&it->exact)continue;
        if(key.preview&&it==cache_.end())queue_.push_back({{key},true});
        pending.push_back(key);
    }
    for(size_t i=0;i<pending.size();){
        const auto& key=pending[i];
        Batch batch{{key},false};
        long long delta=0;
        while(i+batch.keys.size()<pending.size()&&batch.keys.size()<24){
            const auto& next=pending[i+batch.keys.size()];
            const auto step=next.us-batch.keys.back().us;
            if(next.file!=key.file||next.w!=key.w||next.h!=key.h||!step||std::abs(step)>400000||
               (delta&&std::abs(delta-step)>2))break;
            delta=step;
            batch.keys.push_back(next);
        }
        i+=batch.keys.size();
        if(delta<0)std::reverse(batch.keys.begin(),batch.keys.end());
        queue_.push_back(std::move(batch));
    }
    for(size_t i=0;i<std::min(queue_.size(),workers_.size());++i){
        if(workers_[i].joinable())continue;
        workers_[i]=std::jthread([this,reader=decode,readTimes=timestamps,target=window](std::stop_token stop){
            std::unique_lock guard(mutex_);
            unsigned last=0;
            while(!stop.stop_requested()){
                wake_.wait(guard,stop,[&]{return !queue_.empty();});
                if(stop.stop_requested())break;
                const unsigned version=revision_;
                const auto cancel=[&]{return stop.stop_requested()||revision_!=version;};
                if(last!=version){
                    last=version;
                    if(wake_.wait_for(guard,stop,std::chrono::milliseconds(25),cancel)||cancel()||queue_.empty())continue;
                }
                auto batch=std::move(queue_.front());
                queue_.pop_front();
                const auto& keys=batch.keys;
                const auto& first=keys.front();
                const int n=int(keys.size());
                guard.unlock();
                if(!first.w){
                    std::vector<double> pts;
                    try{pts=readTimes(first.file,first.us/1e6,cancel);}catch(...){}
                    guard.lock();
                    if(!cancel()){
                        if(timeCache_.size()>=32)timeCache_.pop_front();
                        timeCache_.push_back({first,std::move(pts)});
                        PostMessageW(target,stripReady,0,0);
                    }
                    continue;
                }
                std::vector<DWORD> pixels;
                try{
                    pixels=reader(first.file,first.us/1e6,first.w,first.h,n,n>1?keys[1].us-first.us:0,batch.preview,cancel);
                }catch(...){}
                guard.lock();
                if(cancel())continue;
                if(pixels.empty()&&n>1){
                    for(auto& key:keys)queue_.push_back({{key},false});
                    wake_.notify_all();
                    continue;
                }
                const size_t length=size_t(first.w)*first.h;
                if(pixels.size()!=length*keys.size())continue;
                bool changed=false;
                for(size_t k=0;k<keys.size();++k){
                    auto it=std::find_if(cache_.begin(),cache_.end(),[&](const auto& item){return item.key==keys[k];});
                    if(it!=cache_.end()&&it->exact)continue;
                    auto data=std::make_shared<std::vector<DWORD>>(pixels.begin()+k*length,pixels.begin()+(k+1)*length);
                    if(it!=cache_.end())cache_.erase(it);
                    if(cache_.size()>=192)cache_.pop_front();
                    cache_.push_back({keys[k],std::move(data),!batch.preview});
                    changed=true;
                }
                if(changed)PostMessageW(target,stripReady,0,0);
            }
        });
    }
    wake_.notify_all();
}

double AudioPane::snapped(int p)const{
    double result=time(p);
    int best=ui_->px(5);
    bool own=false;
    for(const auto& b:boundaries_){
        const bool same=b.track==rows_[lane_].track;
        const int dx=std::abs(x(b.at)-p);
        if(dx<=ui_->px(5)&&((same&&!own)||(own==same&&dx<=best))){
            result=b.at;best=dx;own=same;
        }
    }
    return result;
}

void AudioPane::filmstrip(HDC dc,const Lane& r,RECT box,std::vector<Tile>& jobs){
    if(!decode||r.aspect<=0||box.bottom<=box.top||box.right<=box.left)return;
    const int height=box.bottom-box.top;
    const int tile=std::max(ui_->px(40),int(height*std::clamp(r.aspect,.5,2.5)+.5));
    const double step=(limit_-start_)/std::max(1L,plot_.right-plot_.left-1);
    const double origin=plot_.left+(r.offset-start_)/step;
    const int first=int(std::floor((box.left-origin)/tile));
    const int w=std::clamp(tile,32,256),h=std::clamp(int(w/r.aspect+.5),16,180);
    const int saved=SaveDC(dc);
    IntersectClipRect(dc,box.left,box.top,box.right,box.bottom);
    SetStretchBltMode(dc,COLORONCOLOR);
    const double speed=(r.to-r.from)*r.duration/r.length;
    const auto sourceAt=[&](double p){
        const double u=std::clamp((p-origin)*step/r.length,0.,1.);
        return std::lerp(r.from,r.to,r.reverse?1-u:u)*r.duration;
    };
    std::vector<double> pts;
    if(timestamps&&r.fps>0&&step*speed*r.fps*ui_->px(36)<=1){
        const double a=sourceAt(box.left),b=sourceAt(box.right);
        const int firstBlock=int(std::min(a,b)/8),lastBlock=int(std::max(a,b)/8);
        bool complete=true;
        std::lock_guard lock(mutex_);
        for(int block=firstBlock;block<=std::min(firstBlock+7,lastBlock);++block){
            Tile key{r.source,block*8000000LL,0,0};
            if(std::find(jobs.begin(),jobs.end(),key)==jobs.end())jobs.push_back(key);
            auto it=std::find_if(timeCache_.begin(),timeCache_.end(),[&](const auto& t){return t.key==key;});
            if(it==timeCache_.end()||it->pts.empty())complete=false;
            else pts.insert(pts.end(),it->pts.begin(),it->pts.end());
        }
        if(!complete||lastBlock-firstBlock>=8)pts.clear();
    }
    std::vector<int> cuts{int(box.left)};
    if(!pts.empty()){
        std::sort(pts.begin(),pts.end());
        pts.erase(std::unique(pts.begin(),pts.end()),pts.end());
        for(auto source:pts){
            const double at=r.offset+(r.reverse?r.to*r.duration-source:source-r.from*r.duration)/speed;
            if(at<r.offset||at>=r.offset+r.length||at<start_||at>limit_)continue;
            const int pos=x(at);
            boundaries_.push_back({r.track,at});
            if(pos>box.left&&pos<box.right)cuts.push_back(pos);
        }
        std::sort(cuts.begin(),cuts.end());
        cuts.erase(std::unique(cuts.begin(),cuts.end()),cuts.end());
    }else{
        for(int pos=int(std::round(origin+double(first)*tile))+tile;pos<box.right;pos+=tile)
            if(pos>box.left)cuts.push_back(pos);
    }
    cuts.push_back(box.right);
    for(size_t k=1;k<cuts.size();++k){
        const int pos=cuts[k-1],right=cuts[k];
        const double source=sourceAt(.5*(pos+right));
        auto timestamp=std::max(r.from*r.duration,std::min(source,r.to*r.duration-1/std::max(r.fps,24.)));
        const auto after=std::upper_bound(pts.begin(),pts.end(),source);
        if(after!=pts.begin())timestamp=std::max(0.,*std::prev(after)-.00001);
        Tile key{r.source,std::llround(timestamp*1e6),w,h,tile*step*(r.to-r.from)*r.duration/r.length>20};
        std::shared_ptr<std::vector<DWORD>> image;
        {
            std::lock_guard lock(mutex_);
            const auto it=std::find_if(cache_.begin(),cache_.end(),[&](const auto& item){return item.key==key;});
            if(it!=cache_.end())image=it->pixels;
        }
        if(jobs.size()<192)jobs.push_back(std::move(key));
        if(image&&image->size()==size_t(w)*h){
            BITMAPINFO info{};
            info.bmiHeader={sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB};
            const int width=std::max(1,right-std::max<int>(box.left,pos));
            const int dx=std::max<int>(box.left,pos);
            const int drawn=std::min(width,tile);
            const int sourceWidth=std::clamp(w*drawn/tile,1,w);
            StretchDIBits(dc,dx+(width-drawn)/2,box.top,drawn,height,(w-sourceWidth)/2,0,sourceWidth,h,
                image->data(),&info,DIB_RGB_COLORS,SRCCOPY);
        }
        if(pts.empty())fill(dc,{right-1,box.top,right,box.bottom},RGB(19,32,42));
        else fill(dc,{pos,box.top,pos+1,box.bottom},RGB(146,200,201));
    }
    RestoreDC(dc,saved);
}

void AudioPane::waveform(HDC dc,const Lane& r,RECT box,COLORREF color){
    if(!r.peaks||r.peaks->empty()||box.bottom<=box.top)return;
    const int mid=(box.top+box.bottom)/2,radius=std::max<int>(1,(box.bottom-box.top)/2-2);
    const auto bins=static_cast<long long>(r.peaks->size());
    long long stride=128;
    while(stride*bins<r.frames)stride*=2;
    const double framesPerPixel=(limit_-start_)/std::max(1L,plot_.right-plot_.left-1)*
        (r.to-r.from)*r.frames/r.length;
    const bool detail=r.stereo&&r.frames>0&&framesPerPixel<stride&&framesPerPixel<=1024;
    const auto sample=[&](int p){
        const double u=std::clamp((time(p)-r.offset)/r.length,0.,1.);
        return std::lerp(r.from,r.to,r.reverse?1-u:u)*r.frames;
    };
    const auto point=[&](float y){return mid-int(std::clamp(y,-1.f,1.f)*radius);};
    int previous=mid;
    for(int col=box.left;col<box.right;++col){
        const double a=sample(r.reverse?col+1:col),b=sample(r.reverse?col:col+1);
        float low=0,high=0;
        if(detail){
            const auto left=std::clamp(static_cast<long long>(a),0LL,r.frames-1);
            const auto right=std::clamp(static_cast<long long>(b),left+1,r.frames);
            const auto* pcm=r.stereo.get();
            if(framesPerPixel<2){
                const auto mono=[&](long long n){return .5f*(pcm[2*n]+pcm[2*n+1]);};
                const int y=point(std::lerp(mono(left),mono(std::min(left+1,r.frames-1)),float(a-left)));
                if(col==box.left)previous=y;
                fill(dc,{col,std::min(previous,y),col+1,std::max(previous,y)+1},color);
                previous=y;
                continue;
            }
            for(auto n=left*2;n<right*2;++n){
                low=std::min(low,pcm[n]);high=std::max(high,pcm[n]);
            }
        }else{
            const auto i=std::clamp(static_cast<long long>(a/stride),0LL,bins-1);
            const auto j=std::clamp(static_cast<long long>(std::ceil(b/stride)),i+1,bins);
            high=*std::max_element(r.peaks->begin()+i,r.peaks->begin()+j);
            low=-high;
        }
        fill(dc,{col,point(high),col+1,point(low)+1},color);
    }
}

int AudioPane::panel_height(int available,int normal,bool film,int width){
    if(rows_.empty())return normal;
    const int maximum=std::max(0,available-ui_->px(film?90:metrics::toolbarRow));
    const int full=panelDip_?std::clamp(ui_->px(panelDip_),std::min(maximum,ui_->px(96)),maximum)
                            :std::min(normal,std::max(0,available-ui_->px(metrics::toolbarRow)));
    const int ruler=ui_->px(metrics::paneDivider)+ui_->px(metrics::toolbarButton)+ui_->px(4);
    const auto measure=[&](bool inspector){
        panelChrome_=ruler+(inspector?0:ui_->px(32));
        expandedRows_=std::max(0,full-panelChrome_);
        return full-expandedRows_+visible_rows(expandedRows_,track_count());
    };
    const bool wide=film&&width>=ui_->px(540);
    const int height=measure(wide&&available-full>=ui_->px(78));
    if(wide&&available-full<ui_->px(78)&&available-height>=ui_->px(78))return measure(true);
    return height;
}

void AudioPane::track_buttons(){
    const auto& ui=*ui_;
    const int size=ui.px(metrics::toolbarButton);
    const int count=track_count();
    constexpr ToolIcon icons[]={ToolIcon::add,ToolIcon::exportFile,ToolIcon::more,ToolIcon::visible,
        ToolIcon::volumeMuted,ToolIcon::solo,ToolIcon::splitClip,ToolIcon::cloneStamp,ToolIcon::remove,ToolIcon::chevronDown,ToolIcon::textTool};
    constexpr const wchar_t* tips[]={L"끝에 클립 추가",L"내보내기",L"클립 및 트랙 메뉴",L"트랙 활성화",
        L"음소거",L"솔로",L"분할 (Ctrl+K)",L"클립 복제 (Ctrl+D)",L"클립 삭제 (Del)",L"트랙 접기",L"텍스트 추가"};
    static_assert(std::size(icons)==buttonCount&&std::size(tips)==buttonCount);
    for(int i=0;i<int(buttons_.size());++i){
        const auto row=std::find_if(rows_.begin(),rows_.end(),[&](const Lane& r){return int(r.track)==i;});
        const int top=edge(i),bottom=edge(i+1);
        const int lines=std::clamp((bottom-top-ui.px(2))/size,0,folded(i)?1:2);
        const bool empty=row==rows_.end()||!row->length;
        const bool audio=!empty&&row->stereo;
        const bool active=i<count&&int(rows_[lane_].track)==i;
        const int columns=std::min(5,int((plot_.left-ui.px(8))/size));
        const int n=empty?0:std::min(columns,(audio?2:0)+(active?3:0));
        const int origin=(top+bottom-(lines==2&&n?2:1)*size)/2;
        for(int k=0;k<buttonCount;++k){
            auto& button=buttons_[i][k];
            const int column=k-4-(audio?0:2);
            if(row==rows_.end()||(!lines&&k!=9)||bottom<=top||plot_.right<=plot_.left||
               (k==10&&(!empty||lines<2))||(k==0&&row->titleOnly)||
               (k==0&&!empty&&lines<2)||(k==1&&empty)||
               (k>=4&&k<9&&(lines<2||column<0||column>=n))){
                if(button)ShowWindow(button,SW_HIDE);
                continue;
            }
            const auto tip=k==9&&row->folded?L"트랙 펼치기":k==3&&!row->disabled?L"트랙 비활성화":tips[k];
            const auto caption=row->name+L" "+tip;
            const auto icon=k==9&&row->folded?ToolIcon::next:k==3&&row->disabled?ToolIcon::hide:icons[k];
            if(!button){
                button=CreateWindowExW(0,WC_BUTTONW,caption.c_str(),WS_CHILD|WS_TABSTOP,0,0,0,0,window,
                    reinterpret_cast<HMENU>(INT_PTR(trackButtonBase+buttonCount*i+k)),nullptr,nullptr);
                if(!button)continue;
                (void)style_tool_button(button,ui,icon,ToolLabel::iconOnly);
                add_tooltip(button,tip);
            }else{
                wchar_t previous[128]{};
                GetWindowTextW(button,previous,128);
                if(caption!=previous){
                    SetWindowTextW(button,caption.c_str());
                    update_tooltip(button,tip);
                    (void)style_tool_button(button,ui,icon,ToolLabel::iconOnly);
                }
            }
            int left=plot_.right+ui.px(4),y=origin;
            if(k==9)left=ui.px(3);
            else if(k==10)y=(top+bottom)/2;
            else if(k<2)y=(top+bottom-(empty||lines<2?1:2)*size)/2+(k==1&&lines==2?size:0);
            else if(k<4)left=plot_.left-size*(k-1)-ui.px(4);
            else{left=ui.px(6)+column*size;y+=size;}
            if(k==0&&empty&&lines==2)y=(top+bottom)/2-size;
            if(k==9&&!lines)y=top;
            place(button,{left,y,left+size,std::min(bottom,y+size)});
            set_tool_button_active(button,k==3?!row->disabled:k==4?row->mute:k==5&&row->solo);
            set_tool_button_enabled(button,state_.enabled);
            ShowWindow(button,SW_SHOWNA);
        }
    }
}

RECT AudioPane::preview(RECT area,bool film,bool editing){
    inspector_=transport_={};
    if(!editing||!film||rows_.empty()){
        for(HWND h:monitor_)if(h)ShowWindow(h,SW_HIDE);
        if(editing){
            transport_={0,area.bottom-ui_->px(metrics::toolbarRow),area.right,area.bottom};
            area.bottom=transport_.top;
        }
        return area;
    }
    const auto& ui=*ui_;
    const int size=ui.px(metrics::toolbarButton),row=ui.px(metrics::toolbarRow);
    const int split=state_.inspector?std::max(ui.px(236),int(area.right*0.34)):0;
    inspector_={0,0,split,area.bottom};
    transport_={split,area.bottom-row,area.right,area.bottom};
    const int center=(area.right+split)/2;
    constexpr ToolIcon icons[]={ToolIcon::previous,ToolIcon::next,ToolIcon::sparkles,ToolIcon::toneCurve,ToolIcon::histogram,ToolIcon::archive,ToolIcon::save,ToolIcon::newFile,ToolIcon::mailReply};
    constexpr const wchar_t* names[]={L"이전 프레임 ([)",L"다음 프레임 (])",L"클립 속성 및 효과",L"단일 파형",L"스펙트로그램",L"멀티트랙 작업 열기…",L"멀티트랙 작업 저장…",L"현재 파일로 새 믹스",L"돌아가기 (F7)"};
    const UINT ids[]={ids_.prev,ids_.next,ids_.properties,ids_.wave,ids_.spectrum,ids_.loadProject,ids_.saveProject,ids_.newProject,ids_.close};
    const int step=size+ui.px(2),first=ui.px(10);
    static_assert(std::size(ids)==std::size(icons)&&std::size(ids)==std::size(names));
    for(size_t i=0;i<monitor_.size();++i){
        auto& button=monitor_[i];
        if(i>=2&&!state_.inspector){
            if(button)ShowWindow(button,SW_HIDE);
            continue;
        }
        if(!button){
            button=CreateWindowExW(0,WC_BUTTONW,names[i],WS_TABSTOP|WS_CHILD,0,0,0,0,GetParent(window),
                reinterpret_cast<HMENU>(INT_PTR(ids[i])),nullptr,nullptr);
            if(!button)continue;
            (void)style_tool_button(button,ui,icons[i],ToolLabel::iconOnly);
            add_tooltip(button,names[i]);
        }
        set_tool_button_enabled(button,i==8||i<2||(state_.enabled&&i!=3&&i!=4&&(i!=2||rows_[lane_].length>0)));
        const int left=i==8?split-size-ui.px(6):i<2?center-size/2+(i?size:-size):first+(int(i)-2)*step;
        const int top=transport_.top+(row-size)/2;
        place(button,{left,top,left+size,top+size});
        ShowWindow(button,SW_SHOWNA);
    }
    return {split,0,area.right,transport_.top};
}

void AudioPane::paint_track_status(HDC dc,RECT bounds)const{
    const auto& ui=*ui_;
    wchar_t text[128]{};
    if(dragging_&&movedClip_)
        swprintf_s(text,L"시작 %.3f s   ·   끝 %.3f s",dragStart_,dragEnd_);
    else if(selected())
        swprintf_s(text,L"%.3f – %.3f s   ·   %.3f s",begin(),end(),end()-begin());
    else if(marked()&&(marks_[0]<0||marks_[1]<0))
        swprintf_s(text,marks_[0]>=0?L"시작 %.3f s":L"종료 %.3f s",std::max(marks_[0],marks_[1]));
    const bool message=!status_.empty()&&!rangeDrag_&&!dragging_&&grip_<0;
    if(message||text[0])ui.text(dc,bounds,message?status_.c_str():text,Type::caption,
        message?ui.colors().text:ui.colors().accent,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
}

void AudioPane::paint_preview(HDC dc)const{
    if(IsRectEmpty(&transport_))return;
    const auto& ui=*ui_;
    const auto& c=ui.colors();
    paint_toolbar(dc,transport_,ui,{},true);
    if(transport_.right-transport_.left>=ui.px(620)){
        wchar_t stamp[48];
        const auto ms=std::llround(std::max(0.,position_)*1000);
        swprintf_s(stamp,L"%02lld:%02lld:%02lld.%03lld",ms/3600000,ms/60000%60,ms/1000%60,ms%1000);
        ui.text(dc,{transport_.left+ui.px(150),transport_.top,transport_.left+ui.px(260),transport_.bottom},
            stamp,Type::smallCaption,c.accent);
    }
    if(IsRectEmpty(&inspector_)||!RectVisible(dc,&inspector_))return;
    fill(dc,inspector_,c.surface);
    const auto& r=rows_[lane_];
    const int x0=ui.px(16),right=inspector_.right-x0,icon=ui.px(metrics::commandIcon);
    const bool detail=!status_.empty()||selected()||marked()||(dragging_&&movedClip_);
    const int limit=transport_.top-(detail?ui.px(26):0);
    if(detail)paint_track_status(dc,{x0,limit,right,transport_.top});
    if(limit<ui.px(32))return;
    const COLORREF accent=r.disabled?c.muted:c.accent;
    draw_tool_icon(dc,ui,!r.length?ToolIcon::layerAdd:r.titleOnly?ToolIcon::textTool:r.video?ToolIcon::motionFrames:ToolIcon::volume,
        {x0,ui.px(13)},accent);
    ui.text(dc,{x0+icon+ui.px(7),ui.px(8),right,ui.px(32)},r.name.c_str(),Type::strong,accent);
    wchar_t detailText[128]{};
    if(r.disabled)swprintf_s(detailText,L"비활성");
    else if(r.muted)swprintf_s(detailText,L"음소거");
    else if(r.video)swprintf_s(detailText,L"%d × %d   ·   %.3g fps",r.width,r.height,r.fps);
    else if(r.stereo)swprintf_s(detailText,L"48 kHz   ·   스테레오 믹스");
    ui.text(dc,{x0+ui.px(82),ui.px(8),right,ui.px(32)},detailText,Type::smallCaption,c.muted,
        DT_SINGLELINE|DT_VCENTER|DT_RIGHT|DT_END_ELLIPSIS);
    if(limit<ui.px(62))return;
    const auto file=r.titleOnly?r.source:r.source.substr(r.source.find_last_of(L"\\/")+1);
    ui.text(dc,{x0,ui.px(33),right,ui.px(62)},r.length?file.c_str():L"＋ 버튼으로 클립 추가",Type::title,c.text);
    if(!r.length||limit<ui.px(130))return;
    const auto clock=[](double seconds){
        wchar_t value[40];const auto ms=std::llround(seconds*1000);
        swprintf_s(value,L"%02lld:%02lld.%03lld",ms/60000,ms/1000%60,ms%1000);
        return std::wstring(value);
    };
    const int width=right-x0;
    const int top=ui.px(74),bottom=ui.px(129);
    const int fields=width>=ui.px(280)?3:2;
    fill(dc,{x0,top,right,bottom},c.subtle);
    const wchar_t* titles[]={L"시작",L"종료",L"길이"};
    const double values[]={r.offset,r.offset+r.length,r.length};
    for(int i=0;i<fields;++i){
        const int left=x0+width*i/fields,end=x0+width*(i+1)/fields;
        if(i)fill(dc,{left,top+ui.px(10),left+1,bottom-ui.px(10)},c.line);
        const UINT style=DT_CENTER|DT_VCENTER|DT_SINGLELINE;
        ui.text(dc,{left,top+ui.px(4),end,top+ui.px(25)},titles[i],Type::smallCaption,c.muted,style);
        ui.text(dc,{left,top+ui.px(24),end,bottom-ui.px(4)},clock(values[i]).c_str(),Type::strong,i==2?accent:c.text,style);
    }
    if(limit<ui.px(194))return;
    ui.text(dc,{x0,ui.px(141),right,ui.px(167)},L"원본 사용 구간",Type::caption,c.muted);
    const auto sourceRange=clock(r.from*r.duration)+L"  –  "+clock(r.to*r.duration);
    ui.text(dc,{x0+ui.px(85),ui.px(141),right,ui.px(167)},sourceRange.c_str(),Type::smallCaption,c.text,
            DT_RIGHT|DT_VCENTER|DT_END_ELLIPSIS|DT_SINGLELINE);
    const int a=x0+int(width*r.from),b=x0+int(width*r.to);
    fill(dc,{x0,ui.px(173),right,ui.px(178)},c.border);
    fill(dc,{a,ui.px(173),std::max(a+1,b),ui.px(178)},accent);
    for(int p:{a,b})fill(dc,{p-ui.px(1),ui.px(170),p+ui.px(1),ui.px(181)},accent);
    int y=ui.px(193);
    const auto line=[&](const wchar_t* title,const std::wstring& value){
        const int next=y+ui.px(25);
        if(next>limit)return;
        ui.text(dc,{x0,y,right,next},title,Type::caption,c.muted);
        ui.text(dc,{x0+ui.px(83),y,right,next},value.c_str(),Type::caption,c.text,DT_SINGLELINE|DT_RIGHT|DT_VCENTER);
        y=next;
    };
    swprintf_s(detailText,L"%.3g×%s",r.tempo,r.reverse?L"  ·  역방향":L"");
    line(L"클립 속도",detailText);
    if(!r.effectSummary.empty())line(L"영상 합성",r.effectSummary);
    if(r.fadeIn||r.fadeOut)line(L"페이드",clock(r.fadeIn)+L"  /  "+clock(r.fadeOut));
    if(marks_[0]>=0)line(L"시작 포인트",clock(marks_[0]));
    if(marks_[1]>=0)line(L"종료 포인트",clock(marks_[1]));
}

void AudioPane::paint_lanes(HDC dc) {
    std::vector<Tile> jobs;
    boundaries_.clear();
    const auto& ui=*ui_;
    const auto& c=ui.colors();
    const int grip=ui.px(metrics::paneDivider);
    fill(dc,plot_,c.canvas);
    fill(dc,{plot_.left,plot_.top-ui.px(1),plot_.right,plot_.top},c.border);
    const int divisions=std::clamp(int((plot_.right-plot_.left)/std::max(1,ui.px(92))),1,10);
    wchar_t labelText[64]{};
    swprintf_s(labelText,L"%.1f×",scale_);
    if(plot_.left>=ui.px(155))ui.text(dc,{ui.px(95),bar_.bottom+grip,plot_.left,plot_.top},labelText,Type::smallCaption,c.muted,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS);
    for (int k=0;k<=divisions;++k) {
        const double t=start_+(limit_-start_)*k/divisions;
        const int pos=x(t);
        const auto ms=std::llround(t*1000);
        if(limit_-start_<60)swprintf_s(labelText,L"%02lld:%02lld.%03lld",ms/60000,ms/1000%60,ms%1000);
        else if(limit_>=3600)swprintf_s(labelText,L"%lld:%02lld:%02lld",ms/3600000,ms/60000%60,ms/1000%60);
        else swprintf_s(labelText,L"%02lld:%02lld",ms/60000,ms/1000%60);
        const int width=ui.px(82);
        const int left=k==0?pos:k==divisions?pos-width:pos-width/2;
        ui.text(dc,{left,bar_.bottom+grip,left+width,plot_.top},labelText,Type::smallCaption,c.muted,
                DT_SINGLELINE|DT_VCENTER|(k==0?DT_LEFT:k==divisions?DT_RIGHT:DT_CENTER));
        fill(dc,{pos,plot_.top-ui.px(6),pos+1,plot_.bottom},c.line);
        if(k<divisions)for(int j=1;j<5;++j){
            const int tick=x(t+(limit_-start_)*j/(divisions*5.));
            fill(dc,{tick,plot_.top-ui.px(3),tick+1,plot_.top},c.border);
        }
    }
    const int count=track_count();
    for (size_t order=1;order<=rows_.size();++order) {
        const size_t index=(lane_+order)%rows_.size();
        const auto& r=rows_[index];
        const int i=int(r.track);
        const int top=edge(i),bottom=edge(i+1);
        const bool current=lane_==index;
        const COLORREF color=r.disabled||r.muted ? RGB(132,144,156) : r.video?RGB(106,230,205):RGB(146,192,255);
        const bool active=rows_[lane_].track==r.track;
        fill(dc,{0,top,plot_.left,bottom-1},active?c.canvas:c.surface);
        if(active)fill(dc,{0,top,ui.px(2),bottom-1},c.accent);
        const int size=ui.px(metrics::toolbarButton);
        const bool second=!r.folded&&bottom-top>=2*size+ui.px(2)&&r.length&&(r.stereo||active);
        const int center=(top+bottom-(second?size:0))/2;
        RECT label{ui.px(32),std::max(top,center-ui.px(11)),plot_.left-size*2-ui.px(4),std::min(bottom,center+ui.px(11))};
        ui.text(dc,label,r.name.c_str(),Type::caption,r.disabled?c.muted:active?c.accent:c.text,
            DT_SINGLELINE|DT_END_ELLIPSIS|DT_VCENTER|DT_NOPREFIX);
        if(!r.length)ui.text(dc,{plot_.left+ui.px(12),top,plot_.right,bottom},L"빈 트랙   ·   클립 추가  +    텍스트 추가  T",Type::caption,c.muted);
        if (!r.length || r.offset+r.length<=start_ || r.offset>=limit_) continue;
        const int left=x(r.offset),right=std::max(left+1,x(r.offset+r.length));
        const int margin=ui.px(3);
        RECT clip{left,top+margin,right,bottom-margin};
        if(IsRectEmpty(&clip))continue;
        fill(dc,clip,r.video?RGB(17,52,56):RGB(23,43,67));
        const int border=ui.px(1);
        RECT content{left+border,clip.top+border,right-border,clip.bottom-border};
        if(IsRectEmpty(&content))continue;
        if(bottom-top>=ui.px(68)&&right-left>=ui.px(46)){
            const int y=content.top+ui.px(21);
            fill(dc,{content.left,content.top,content.right,y},r.video?RGB(24,71,72):RGB(33,56,89));
            const wchar_t* file=r.titleOnly?L"텍스트":r.source.c_str()+(r.source.find_last_of(L"\\/")+1);
            const int pad=ui.px(8);
            const bool showTime=right-left>=ui.px(202);
            const int endText=content.right-pad;
            const auto fx=r.effectSummary.empty()?0:ui.px(23);
            if(fx&&endText-content.left>fx+pad)ui.text(dc,{content.left+pad,content.top,content.left+pad+fx,y},L"FX",Type::smallCaption,c.accent);
            ui.text(dc,{content.left+pad+fx,content.top,endText-(showTime?ui.px(86):0),y},
                file,Type::smallCaption,color);
            if(showTime){
                const auto ms=std::llround(r.length*1000);
                swprintf_s(labelText,L"%02lld:%02lld.%03lld",ms/60000,ms/1000%60,ms%1000);
                ui.text(dc,{endText-ui.px(84),content.top,endText,y},labelText,Type::smallCaption,color,DT_RIGHT|DT_SINGLELINE|DT_VCENTER);
            }
            content.top=y;
        }
        if(r.titleOnly||r.folded){
            if(content.right-content.left>ui.px(16))ui.text(dc,{content.left+ui.px(6),content.top,content.right,content.bottom},
                r.titleOnly?r.source.c_str():r.name.c_str(),Type::caption,color,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
        }else if(r.video)filmstrip(dc,r,content,jobs);
        else waveform(dc,r,content,color);
        if(r.disabled){
            for(int y=clip.top;y<clip.bottom;y+=4)fill(dc,{left,y,right,y+1},c.canvas);
        }
        frame(dc,clip,current?c.accent:RGB(63,88,111),current?ui.px(1)+1:ui.px(1));
    }
    for(int i=1;i<=count;++i){
        const int y=edge(i);
        fill(dc,{0,y-1,plot_.right,y},c.border);
        fill(dc,{ui.px(40),y-ui.px(1),ui.px(66),y+ui.px(1)},c.muted);
    }
    if(!dragging_&&!resize_&&!sizingPanel_)request(std::move(jobs));
}

void AudioPane::paint_base(HDC dc) {
    RECT area{};
    GetClientRect(window,&area);
    const auto& ui = *ui_;
    const auto& c = ui.colors();
    fill(dc,area,c.surface);
    if (IsRectEmpty(&plot_)) return;
    const int w = plot_.right-plot_.left, h = plot_.bottom-plot_.top;
    if (!rows_.empty()) return paint_lanes(dc);
    if (pixels_.empty()) fill(dc,plot_,c.canvas);
    else {
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER),width_,-height_,1,32,BI_RGB};
        SetStretchBltMode(dc,COLORONCOLOR);
        StretchDIBits(dc,plot_.left,plot_.top,w,h,0,0,width_,height_,pixels_.data(),&info,DIB_RGB_COLORS,SRCCOPY);
    }
    wchar_t label[128]{};
    for (int i = 0; i <= 4; ++i) {
        const LONG y = plot_.top + h*i/4;
        if (frequency_) swprintf_s(label,L"%.1fk", rate_*(4-i)/8000.);
        else swprintf_s(label,L"%d%%",100-i*50);
        ui.text(dc,{ui.px(33),y-ui.px(9),plot_.left-ui.px(7),y+ui.px(9)},label,Type::smallCaption,c.muted,
                DT_SINGLELINE|DT_VCENTER|DT_RIGHT);
    }
}

void AudioPane::paint_overlay(HDC dc) {
    if (IsRectEmpty(&plot_)) return;
    RECT area{};
    GetClientRect(window,&area);
    const auto& ui = *ui_;
    const auto& c = ui.colors();
    const int h = plot_.bottom-plot_.top;
    wchar_t label[128]{};
    const auto marker = [&](double t, COLORREF color) {
        if (t >= start_ && t <= limit_)
            fill(dc,{x(t),plot_.top,x(t)+ui.px(1),plot_.bottom},color);
    };
    if(!rows_.empty())drag_feedback(dc);
    if (selected()&&!(dragging_&&movedClip_)) {
        RECT selection{x(begin()),plot_.top,x(end())+1,plot_.bottom};
        if (!rows_.empty()) {
            const int row=int(rows_[lane_].track);
            selection.top=edge(row);
            selection.bottom=edge(row+1);
        }
        if(end()>=start_ && begin()<=limit_){
            InvertRect(dc,&selection);
            frame(dc,selection,RGB(255,218,113),ui.px(1));
        }
    }
    if (rows_.empty() || position_>=0) marker(position_,RGB(255,255,255));
    if(!rows_.empty()&&position_>=start_&&position_<=limit_){
        const int p=x(position_);
        for(int k=0;k<ui.px(6);++k){
            const int span=ui.px(5)-k*2/3;
            fill(dc,{p-span,plot_.top-ui.px(6)+k,p+span+1,plot_.top-ui.px(6)+k+1},RGB(255,255,255));
        }
    }
    marker(hover_,RGB(255,210,105));
    if(!rows_.empty()&&marked()){
        for(int k=0;k<2;++k)if(marks_[k]>=start_&&marks_[k]<=limit_){
            const int pos=x(marks_[k]),top=plot_.top+ui.px(3),bottom=plot_.bottom-ui.px(3);
            const int side=k?-1:1;
            const auto ink=k?RGB(255,184,104):RGB(80,235,202);
            fill(dc,{pos-ui.px(1),top,pos+ui.px(1),bottom},ink);
            const int a=pos+side*ui.px(8);
            fill(dc,{std::min(a,pos),top,std::max(a,pos),top+ui.px(10)},ink);
        }
    }
    if(!rows_.empty()){
        if(!state_.inspector)paint_track_status(dc,{footerLeft_,plot_.bottom,area.right-ui.px(8),area.bottom});
        return;
    }
    if (!status_.empty()) {
        ui.text(dc,{footerLeft_,plot_.bottom,area.right-ui.px(8),area.bottom},status_.c_str(),Type::caption,c.text);
        return;
    }
    if (selected()) swprintf_s(label,L"%.3f – %.3f s   ·   %.3f s",begin(),end(),end()-begin());
    else swprintf_s(label,L"%.2f – %.2f s   ·   드래그로 구간 선택",start_,limit_);
    const LONG right = area.right-ui.px(12);
    ui.text(dc,{ui.px(10),plot_.bottom,right-ui.px(160),area.bottom},label,Type::caption,c.text);
    if (hover_ >= 0 && frequency_)
        swprintf_s(label,L"%.3f s   ·   %.0f Hz",hover_,rate_*0.5*(plot_.bottom-hoverY_)/h);
    else if (hover_ >= 0) swprintf_s(label,L"%.3f s",hover_);
    else if (frequency_) swprintf_s(label,L"FFT 1024   ·   −110 ~ 0 dB");
    else swprintf_s(label,L"%d Hz",rate_);
    ui.text(dc,{right-ui.px(160),plot_.bottom,right,area.bottom},label,Type::caption,c.accent,
            DT_SINGLELINE|DT_VCENTER|DT_RIGHT);
}

LRESULT CALLBACK AudioPane::procedure(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
    auto& pane = *reinterpret_cast<AudioPane*>(data);
    const auto owner = GetParent(hwnd);
    const POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
    switch (msg) {
    case WM_TIMER:
        if(wp!=scrubTimer)break;
        KillTimer(hwnd,scrubTimer);
        if(pane.scrubbing_&&GetCapture()==hwnd){
            pane.nextScrub_=GetTickCount64()+33;
            SendMessageW(owner,WM_COMMAND,pane.ids_.seek,0);
        }
        return 0;
    case stripReady:
        pane.rebuild_=true;
        InvalidateRect(hwnd,&pane.plot_,FALSE);
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        const HRGN update = CreateRectRgn(0,0,0,0);
        const bool valid = update && GetUpdateRgn(hwnd,update,FALSE) > NULLREGION;
        HDC dc = BeginPaint(hwnd,&ps);
        pane.paint(dc,valid ? update : nullptr);
        EndPaint(hwnd,&ps);
        if (update) DeleteObject(update);
        return 0;
    }
    case WM_NOTIFY: {
        const auto* header=reinterpret_cast<const NMHDR*>(lp);
        if(!header||header->hwndFrom!=pane.panelDivider_||header->code!=pane_resize)break;
        const auto& event=*reinterpret_cast<const PaneResize*>(lp);
        if(event.phase==PaneDrag::begin){
            RECT area{};GetClientRect(hwnd,&area);
            pane.originalHeight_=area.bottom;
            pane.originalDip_=pane.panelDip_;
            pane.sizingPanel_=true;
            return 0;
        }
        pane.sizingPanel_=event.phase==PaneDrag::move;
        int next=pane.originalDip_;
        if(event.delta){
            // Visible height excludes folded rows. Recover the expanded preference.
            const int target=pane.originalHeight_-pane.ui_->px(event.delta)-pane.panelChrome_;
            RECT client{};GetClientRect(owner,&client);
            int lo=0,hi=std::max<int>(pane.expandedRows_,client.bottom);
            const int count=pane.track_count();
            if(pane.visible_rows(hi,count)!=pane.visible_rows(pane.expandedRows_,count) ||
               !std::all_of(pane.compact_.begin(),pane.compact_.begin()+count,[](bool v){return v;})){
                while(lo<hi){
                    const int mid=(lo+hi)/2;
                    if(pane.visible_rows(mid,count)<target)lo=mid+1;
                    else hi=mid;
                }
                next=std::max(1,pane.ui_->dip(lo+pane.panelChrome_));
            }
        }
        if(next!=pane.panelDip_||!pane.sizingPanel_){
            pane.panelDip_=next;
            pane.rebuild_=true;
            if(pane.ids_.changed)SendMessageW(owner,pane.ids_.changed,0,0);
            InvalidateRect(hwnd,nullptr,FALSE);
        }
        return 0;
    }
    case WM_COMMAND:
        if(LOWORD(wp)>=trackButtonBase&&LOWORD(wp)<trackButtonBase+buttonCount*8){
            const unsigned buttonIndex=LOWORD(wp)-trackButtonBase;
            if(reinterpret_cast<HWND>(lp)!=pane.buttons_[buttonIndex/buttonCount][buttonIndex%buttonCount])return 0;

            const auto row=std::find_if(pane.rows_.begin(),pane.rows_.end(),[&](const Lane& r){return r.track==buttonIndex/buttonCount;});
            if(row==pane.rows_.end())return 0;
            if(pane.rows_[pane.lane_].track!=buttonIndex/buttonCount){
                pane.lane_=size_t(row-pane.rows_.begin());
                if(!pane.marked())pane.select(0,0);
                pane.rebuild_=true;
                InvalidateRect(hwnd,nullptr,FALSE);
                if(pane.ids_.changed)PostMessageW(owner,pane.ids_.changed,0,0);
            }
            SetFocus(owner);
            const auto& cmd=pane.ids_;
            const UINT actions[]={cmd.append,cmd.exports,cmd.more,cmd.toggle,cmd.mute,cmd.solo,cmd.split,cmd.clone,cmd.remove,cmd.fold,cmd.title};
            static_assert(std::size(actions)==buttonCount);
            const auto action=actions[buttonIndex%buttonCount];
            return SendMessageW(owner,msg,action,action==cmd.more||action==cmd.exports?lp:0);
        }
        if (!pane.rows_.empty() && LOWORD(wp)==pane.ids_.tracks)
            return SendMessageW(owner,msg,pane.ids_.add,0);
        return SendMessageW(owner,msg,wp,lp);
    case WM_CONTEXTMENU: {
        POINT local=point;
        if(!pane.rows_.empty() && pane.ids_.context){
            pane.contextTime_=-1;
            if(lp!=-1){
                if(!ScreenToClient(hwnd,&local))return 0;
                if(PtInRect(&pane.plot_,local))pane.contextTime_=pane.time(local.x);
                if(local.y>=pane.plot_.top&&!pane.hit(local,true))return 0;
                if(local.y<pane.bar_.bottom)return 0;
            }
            return SendMessageW(owner,WM_COMMAND,pane.ids_.context,reinterpret_cast<LPARAM>(hwnd));
        }
        return SendMessageW(owner,WM_COMMAND,pane.ids_.edit,reinterpret_cast<LPARAM>(hwnd));
    }
    case WM_SETCURSOR:
        if(!pane.rows_.empty()&&LOWORD(lp)==HTCLIENT){
            POINT pt{};GetCursorPos(&pt);ScreenToClient(hwnd,&pt);
            if(pane.resize_||pane.divider(pt)){SetCursor(LoadCursorW(nullptr,IDC_SIZENS));return TRUE;}
            if(pane.scrubbing_||pane.on_playhead(pt)||pane.grip_>=0||pane.handle(pt)>=0||pane.trim_hit(pt)){SetCursor(LoadCursorW(nullptr,IDC_SIZEWE));return TRUE;}
        }
        break;
    case WM_LBUTTONDOWN:
        if (!pane.rows_.empty()) {
            if(pane.on_playhead(point)){
                SetFocus(owner);
                SetCapture(hwnd);
                if(GetCapture()!=hwnd)return 0;
                pane.scrubbing_=true;pane.scrubMoved_=false;
                pane.scrubStart_=pane.scrubTime_=pane.position_;
                pane.scrubOrigin_=pane.x(pane.position_);
                pane.scrubGrab_=point.x-pane.scrubOrigin_;
                pane.nextScrub_=0;pane.scrubEnd_=0;
                for(const auto& r:pane.rows_)pane.scrubEnd_=std::max(pane.scrubEnd_,r.offset+r.length);
                SetCursor(LoadCursorW(nullptr,IDC_SIZEWE));
                return 0;
            }
            pane.resize_=pane.divider(point);
            pane.trimSide_=(wp&MK_CONTROL)||pane.resize_?0:pane.trim_hit(point);
            pane.grip_=pane.resize_||pane.trimSide_?-1:pane.handle(point);
            if(pane.resize_||pane.grip_>=0){SetFocus(owner);SetCapture(hwnd);return 0;}
            if(point.x>=pane.plot_.right)return 0;
            if (!pane.trimSide_&&!pane.hit(point)) {
                if (point.x>=pane.plot_.left && point.y>=pane.bar_.bottom && point.y<pane.plot_.bottom) {
                    pane.hit(point,true);
                    pane.clicked(pane.snapped(point.x));
                }
                return 0;
            }
            if(pane.rows_[pane.lane_].length<=0){
                if(point.x>=pane.plot_.left){
                    pane.clicked(pane.snapped(point.x));
                }
                return 0;
            }
            if(!pane.trimSide_&&point.x>=pane.plot_.left)pane.anchor_=pane.cursor_=pane.clip_time(point.x);
            if ((wp&MK_CONTROL) && point.x>=pane.plot_.left) {
                pane.rangeDrag_=true;
                SetFocus(owner);
                SetCapture(hwnd);
                return 0;
            }
            pane.movedClip_=false;
            pane.guide_=-1;
            pane.dragStart_=pane.rows_[pane.lane_].offset;
            pane.dragEnd_=pane.dragStart_+pane.rows_[pane.lane_].length;
            pane.dragX_=point.x;
            pane.dragging_=point.x>=pane.plot_.left;
            InvalidateRect(hwnd,nullptr,FALSE);
            SetFocus(owner);
            if (pane.dragging_) SetCapture(hwnd);
            else SendMessageW(owner,WM_COMMAND,pane.ids_.properties,0);
            return 0;
        }
        if (PtInRect(&pane.plot_,point) && pane.limit_ > pane.start_) {
            SetFocus(owner);
            SetCapture(hwnd);
            pane.select(pane.time(point.x),pane.time(point.x));
        }
        return 0;
    case WM_MOUSEMOVE: {
        if (!pane.rows_.empty()) {
            if(pane.scrubbing_&&GetCapture()==hwnd){
                pane.move_playhead(point.x,false);
                return 0;
            }
            if(pane.resize_&&GetCapture()==hwnd){
                const int i=pane.resize_,height=pane.plot_.bottom-pane.plot_.top;
                const int minimum=std::min(pane.ui_->px(34),height/std::max(1,pane.track_count()));
                const int low=pane.edge(i-1)+minimum,high=i==pane.track_count()?int(pane.plot_.bottom):pane.edge(i+1)-minimum;
                if(height>0&&low<=high){
                    const int pos=std::clamp<int>(point.y,low,high);
                    const bool last=i==pane.track_count();
                    const double base=pane.edges_[i-1],end=last?1.:pane.edges_[i+1];
                    const int first=pane.edge(i-1),bottom=last?pane.plot_.bottom:pane.edge(i+1);
                    pane.edges_[i]=base+(end-base)*(pos-first)/std::max(1,bottom-first);
                    pane.track_buttons();pane.rebuild_=true;
                    InvalidateRect(hwnd,nullptr,FALSE);
                }
                return 0;
            }
            if(pane.grip_>=0&&GetCapture()==hwnd){
                const int k=pane.grip_;
                auto t=pane.snapped(point.x);
                if(pane.marks_[1-k]>=0)t=k?std::max(t,pane.marks_[0]+.005):std::min(t,pane.marks_[1]-.005);
                pane.marks_[k]=std::clamp(t,0.,pane.extent_);
                pane.update_range();
                return 0;
            }
            if (pane.rangeDrag_ && GetCapture()==hwnd) {
                pane.cursor_=pane.clip_time(point.x);
                if(pane.state_.inspector)InvalidateRect(owner,&pane.inspector_,FALSE);
                InvalidateRect(hwnd,nullptr,FALSE);
                return 0;
            }
            if (pane.dragging_ && GetCapture()==hwnd) {
                pane.drag_clip(point.x,GetKeyState(VK_MENU)<0);
            }
            return 0;
        }
        if (pane.hover_ < 0) {
            TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,hwnd,0};
            TrackMouseEvent(&track);
        }
        const double t = pane.time(point.x);
        pane.pointer(PtInRect(&pane.plot_,point) ? t : -1,point.y,GetCapture() == hwnd,t);
        return 0;
    }
    case WM_MOUSELEAVE:
        pane.pointer(-1,0,false,0);
        return 0;
    case WM_CAPTURECHANGED:
        if(pane.scrubbing_){
            KillTimer(hwnd,scrubTimer);
            if(pane.scrubMoved_){
                pane.scrubTime_=pane.scrubStart_;
                pane.set_position(pane.scrubStart_);
                SendMessageW(owner,WM_COMMAND,pane.ids_.seek,0);
            }
            pane.scrubbing_=false;
            return 0;
        }
        if(pane.resize_||pane.grip_>=0){
            pane.resize_=0;pane.grip_=-1;pane.rebuild_=true;
            if(pane.ids_.changed)PostMessageW(owner,pane.ids_.changed,0,0);
            InvalidateRect(hwnd,nullptr,FALSE);
        }
        pane.rangeDrag_=false;
        if (pane.dragging_) {
            pane.dragging_=false;
            pane.guide_=-1;pane.trimSide_=0;pane.movedClip_=false;
            if(pane.state_.inspector)InvalidateRect(owner,&pane.inspector_,FALSE);
            pane.rebuild_=true;
            InvalidateRect(hwnd,nullptr,FALSE);
        }
        break;
    case WM_LBUTTONUP:
        if(pane.scrubbing_){
            pane.move_playhead(point.x,true);
            pane.scrubbing_=false;
            ReleaseCapture();
            return 0;
        }
        if(pane.resize_||pane.grip_>=0){ReleaseCapture();return 0;}
        if (pane.rangeDrag_) {
            pane.cursor_=pane.clip_time(point.x);
            pane.rangeDrag_=false;
            if(!pane.marked()&&pane.selected()){
                pane.marks_[0]=pane.begin();pane.marks_[1]=pane.end();
            }
            if(!pane.selected()||!pane.marked())pane.update_range();
            else if(pane.ids_.changed)PostMessageW(owner,pane.ids_.changed,0,0);
            ReleaseCapture();
            InvalidateRect(hwnd,nullptr,FALSE);
            return 0;
        }
        if (pane.dragging_) {
            pane.drag_clip(point.x,GetKeyState(VK_MENU)<0);
            const bool edgeClick=pane.trimSide_&&!pane.movedClip_;
            if(edgeClick)pane.extend_edge();
            const auto& original=pane.rows_[pane.lane_];
            const bool changed=std::abs(pane.dragStart_-original.offset)>1e-7||
                std::abs(pane.dragEnd_-original.offset-original.length)>1e-7;
            const auto command=pane.trimSide_?pane.ids_.trim:pane.ids_.move;
            pane.dragging_=false;
            pane.trimSide_=0;pane.guide_=-1;
            ReleaseCapture();
            if(!edgeClick&&!pane.movedClip_)pane.clicked(pane.anchor_);
            else if(changed)SendMessageW(owner,WM_COMMAND,command,0);
            else pane.rebuild_=true;
            if(pane.state_.inspector)InvalidateRect(owner,&pane.inspector_,FALSE);
            InvalidateRect(hwnd,nullptr,FALSE);
            return 0;
        }
        if (!pane.rows_.empty()) return 0;
        if (GetCapture() == hwnd) {
            ReleaseCapture();
            pane.pointer(pane.hover_,point.y,true,pane.time(point.x));
            if (!pane.selected()) SendMessageW(owner,WM_COMMAND,pane.ids_.seek,0);
        }
        return 0;
    case WM_NCDESTROY: for(auto& worker:pane.workers_)worker.request_stop(); RemoveWindowSubclass(hwnd,procedure,id); break;
    }
    return DefSubclassProc(hwnd,msg,wp,lp);
}
}
