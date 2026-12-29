#pragma once

// A sibling of the embedded emulator. Sliding the strip never resizes Android.
struct FullscreenBar {
    static constexpr UINT reveal=WM_APP+43;
    static constexpr int duration=150,delay=550;
    HWND strip{},owner{},tools[7]{};
    ui::ToolbarLayout groups;
    RECT edge{};
    int width{},height{},elapsed{};
    bool queued=false,animating=true;
    ULONGLONG lastTick{},hideAt{};

    static LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
        auto self=reinterpret_cast<FullscreenBar*>(GetWindowLongPtrW(w,GWLP_USERDATA));
        if(msg==WM_NCCREATE){
            self=static_cast<FullscreenBar*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if(!self)return DefWindowProcW(w,msg,wp,lp);
        switch(msg){
        case reveal:
            self->queued=false;
            if(full&&self->active()){
                self->lastTick=GetTickCount64();
                self->hideAt=self->lastTick+delay;
                self->tick();
            }
            return 0;
        case WM_TIMER:if(wp==1){self->tick();return 0;}break;
        case WM_COMMAND:if(HIWORD(wp)==BN_CLICKED){
            HWND parent=self->owner;
            int id=LOWORD(wp);
            self->hide();
            if(id==15)ShowWindow(parent,SW_MINIMIZE);
            else if(id==16)PostMessageW(parent,WM_CLOSE,0,0);
            else if(id==13)PostMessageW(parent,WM_SYSCOMMAND,fullscreenMenu,0);
            else PostMessageW(parent,WM_COMMAND,id,0);
            return 0;
        }break;
        case WM_DRAWITEM:if(ui::draw_button(ctx,*reinterpret_cast<DRAWITEMSTRUCT*>(lp)))return TRUE;break;
        case WM_ERASEBKGND:return 1;
        case WM_PAINT:{
            PAINTSTRUCT ps{};auto dc=BeginPaint(w,&ps);
            RECT area{};GetClientRect(w,&area);
            ui::paint_toolbar(dc,area,ctx,{});
            self->groups.paint(dc);
            EndPaint(w,&ps);return 0;
        }
        }
        return DefWindowProcW(w,msg,wp,lp);
    }
    bool create(HWND parent){
        owner=parent;
        WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=proc;
        wc.lpszClassName=L"FW3PlayerFullscreenBar";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        RegisterClassW(&wc);
        strip=CreateWindowExW(WS_EX_CONTROLPARENT,wc.lpszClassName,L"전체 화면 도구",
            WS_CHILD|WS_CLIPCHILDREN|WS_CLIPSIBLINGS,0,0,0,0,parent,nullptr,wc.hInstance,this);
        if(!strip)return false;
        using I=ui::ToolIcon;
        const I icons[]={I::previous,I::home,I::tiles,I::grid,I::exitFullscreen,I::minimize,I::close};
        const wchar_t* names[]={L"뒤로",L"홈",L"최근 앱",L"앱 목록",L"전체 화면 종료",L"최소화",lab?L"창 닫기 및 AOSP 종료":L"창 닫기"};
        const int ids[]={5,6,7,8,13,15,16};
        for(int i=0;i<7;++i){
            auto b=tools[i]=CreateWindowW(L"BUTTON",names[i],WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_PUSHBUTTON,
                0,0,0,0,strip,reinterpret_cast<HMENU>(INT_PTR(ids[i])),wc.hInstance,nullptr);
            if(!b||!ui::style_tool_button(b,ctx,icons[i],ui::ToolLabel::iconOnly))return false;
            ui::add_tooltip(b,i==1?L"홈 (Alt + F10)":i==4?L"전체 화면 종료 (F11)":names[i]);
        }
        groups.attach_file(strip,ctx,(profile(root)/L"fullscreen-toolbar.dat").c_str(),0);
        return true;
    }
    bool active() const{
        return !IsIconic(owner)&&GetForegroundWindow()==owner&&IsWindowEnabled(owner);
    }
    void hide(){
        if(!strip)return;
        KillTimer(strip,1);elapsed=0;ShowWindow(strip,SW_HIDE);
    }
    void layout(HWND parent){
        if(!full||IsIconic(parent)){hide();return;}
        if(!strip&&!create(parent))return;
        hide();
        BOOL motion=TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&motion,0);
        animating=motion!=FALSE;
        GetClientRect(parent,&edge);
        MapWindowPoints(parent,nullptr,reinterpret_cast<POINT*>(&edge),2);
        edge.bottom=edge.top+ctx.px(ui::space::xs);
        using namespace ui::metrics;
        for(auto b:tools)ctx.set_font(b);
        constexpr int b=toolbarButton;
        const int pad=ctx.px(ui::space::xs),gap=ctx.px(floatingToolbarGap);
        height=ctx.px(toolbarRow);
        int x=pad+ui::ToolbarLayout::group_overhead(ctx,4)+4*ctx.px(b);
        groups.place({pad,0,x,height},{{{tools[0],b},{tools[1],b},{tools[2],b},{tools[3],b}}},pad,x);
        const int y=(height-ctx.px(b))/2;
        for(int i=4;i<7;i++){
            x+=gap;
            ui::place(tools[i],{x,y,x+ctx.px(b),y+ctx.px(b)});
            x+=ctx.px(b);
        }
        width=x+pad;
    }
    void moved(POINT point){
        if(strip&&!elapsed&&!queued&&PtInRect(&edge,point)&&active())
            queued=PostMessageW(strip,reveal,0,0)!=FALSE;
    }
    void tick(){
        if(!full||!active()){hide();return;}
        auto now=GetTickCount64();
        POINT pt{};RECT frame{};
        GetWindowRect(strip,&frame);
        if((GetCursorPos(&pt)&&(PtInRect(&edge,pt)||PtInRect(&frame,pt)))||
           GetCapture()==strip||IsChild(strip,GetCapture()))hideAt=now+delay;
        int delta=animating?int(std::clamp<ULONGLONG>(now-lastTick,1,duration)):duration;
        lastTick=now;
        const int before=elapsed;
        elapsed=std::clamp(elapsed+(now<hideAt?delta:-delta),0,duration);
        if(!elapsed){hide();return;}
        if(before!=elapsed){
            SetWindowPos(strip,HWND_TOP,(edge.right-edge.left-width)/2,MulDiv(height,elapsed,duration)-height,
                width,height,SWP_SHOWWINDOW|SWP_NOACTIVATE);
        }
        SetTimer(strip,1,elapsed==duration?72:16,nullptr);
    }
} fullscreenBar;
