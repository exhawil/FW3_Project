#pragma once
struct Host {
    HWND screen{},tools{},extra{};
    LONG_PTR style{};
    RECT before{};
    DWORD pid{};
    bool resizePending{};
    HWINEVENTHOOK locationHook{};
    static constexpr UINT locationChanged=WM_APP+25;
    static constexpr UINT_PTR revealTimer=3;
    HWND cover{};
    HBITMAP frame{};
    SIZE frameSize{};
    static LRESULT CALLBACK paintFrame(HWND w,UINT msg,WPARAM wp,LPARAM lp){
        auto self=reinterpret_cast<Host*>(GetWindowLongPtrW(w,GWLP_USERDATA));
        if(msg==WM_NCCREATE){
            self=static_cast<Host*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if(msg==WM_NCHITTEST)return HTTRANSPARENT;
        if(msg==WM_ERASEBKGND)return 1;
        if(msg==WM_PAINT){
            PAINTSTRUCT paint{};
            HDC dc=BeginPaint(w,&paint);
            HDC source=CreateCompatibleDC(dc);
            if(source&&self&&self->frame){
                RECT rc{};
                GetClientRect(w,&rc);
                HGDIOBJ previous=SelectObject(source,self->frame);
                SetStretchBltMode(dc,COLORONCOLOR);
                StretchBlt(dc,0,0,rc.right,rc.bottom,source,0,0,self->frameSize.cx,self->frameSize.cy,SRCCOPY);
                SelectObject(source,previous);
            }
            if(source)DeleteDC(source);
            EndPaint(w,&paint);
            return 0;
        }
        return DefWindowProcW(w,msg,wp,lp);
    }
    void beginTransition(HWND parent){
        if(cover||!attached()||IsIconic(parent)||!IsWindowVisible(screen))return;
        RECT rc{};
        if(!GetClientRect(screen,&rc)||rc.right<2||rc.bottom<2)return;
        HDC window=GetDC(screen);
        if(!window)return;
        HDC destination=CreateCompatibleDC(window);
        HBITMAP bitmap=destination?CreateCompatibleBitmap(window,rc.right,rc.bottom):nullptr;
        ReleaseDC(screen,window);
        if(!bitmap){if(destination)DeleteDC(destination);return;}
        HGDIOBJ previous=SelectObject(destination,bitmap);
        const bool captured=PrintWindow(screen,destination,2)!=FALSE;
        SelectObject(destination,previous);
        DeleteDC(destination);
        if(!captured){DeleteObject(bitmap);return;}
        static constexpr wchar_t name[]=L"FW3AppPlayerResizeFrame";
        static const ATOM registered=[]{
            WNDCLASSW wc{};
            wc.lpfnWndProc=paintFrame;
            wc.hInstance=GetModuleHandleW(nullptr);
            wc.lpszClassName=name;
            return RegisterClassW(&wc);
        }();
        frame=bitmap;
        frameSize={rc.right,rc.bottom};
        cover=registered?CreateWindowExW(WS_EX_NOACTIVATE,name,L"",WS_CHILD,0,0,0,0,
            parent,nullptr,GetModuleHandleW(nullptr),this):nullptr;
        if(!cover){DeleteObject(frame);frame=nullptr;return;}
        RECT bounds{};
        GetWindowRect(screen,&bounds);
        MapWindowPoints(nullptr,parent,reinterpret_cast<POINT*>(&bounds),2);
        SetWindowPos(cover,HWND_TOP,bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top,
            SWP_NOACTIVATE|SWP_SHOWWINDOW);
        RedrawWindow(cover,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);
        if(!SetTimer(parent,revealTimer,95,nullptr))endTransition();
    }
    void endTransition(){
        if(cover){
            KillTimer(GetParent(cover),revealTimer);
            DestroyWindow(cover);
            cover=nullptr;
        }
        if(frame){DeleteObject(frame);frame=nullptr;}
    }
    void placeFrame(RECT r){
        if(!cover||r.right<2||r.bottom<=r.top)return;
        const int available=r.bottom-r.top;
        const int width=std::min<int>(r.right,MulDiv(available,frameSize.cx,frameSize.cy));
        const int height=std::min(available,MulDiv(r.right,frameSize.cy,frameSize.cx));
        SetWindowPos(cover,HWND_TOP,(r.right-width)/2,r.top+(available-height)/2,width,height,SWP_NOACTIVATE);
        InvalidateRect(cover,nullptr,FALSE);
    }
    bool attached() const {
        DWORD current{};
        return screen&&GetWindowThreadProcessId(screen,&current)&&current==pid;
    }
    static BOOL CALLBACK find(HWND h,LPARAM arg){
        auto& s=*reinterpret_cast<Host*>(arg);
        wchar_t name[128]{};
        GetWindowTextW(h,name,128);
        DWORD id{};GetWindowThreadProcessId(h,&id);
        if(!s.screen){
            if(wcscmp(name,emulatorTitle()))return TRUE;
            HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,id);
            if(!p)return TRUE;
            wchar_t path[32768];DWORD count=32768;
            bool match=QueryFullProcessImageNameW(p,0,path,&count)&&
                !_wcsicmp(path,(root/L"sdk/emulator/qemu/windows-x86_64/qemu-system-x86_64.exe").make_preferred().c_str());
            CloseHandle(p);
            if(match){s.screen=h;s.pid=id;return FALSE;}
        }else if(s.pid==id&&IsWindowVisible(h)){
            if(!wcscmp(name,L"Emulator"))s.tools=h;
            if(!wcscmp(name,lab?L"Extended Controls - FW3Lab:5578":L"Extended Controls - FW3:5576"))s.extra=h;
        }
        return TRUE;
    }
    void hideTools(){
        EnumWindows(find,reinterpret_cast<LPARAM>(this));
        for(HWND h:{tools,extra})if(h&&IsWindowVisible(h))ShowWindowAsync(h,SW_HIDE);
    }
    static void CALLBACK moved(HWINEVENTHOOK,DWORD,HWND child,LONG object,LONG item,DWORD,DWORD){
        if(object!=OBJID_WINDOW||item!=CHILDID_SELF||!child)return;
        HWND parent=GetParent(child);
        if(!parent)return;
        wchar_t name[32]{};
        if(GetClassNameW(parent,name,32)&&!wcscmp(name,playerClass()))
            SendMessageW(parent,locationChanged,reinterpret_cast<WPARAM>(child),0);
    }
    void unwatch(){
        if(locationHook){UnhookWinEvent(locationHook);locationHook=nullptr;}
    }
    void attach(HWND w){
        if(attached())return;
        endTransition();
        unwatch();
        *this={};
        EnumWindows(find,reinterpret_cast<LPARAM>(this));
        if(!screen)return;
        if(IsIconic(screen))ShowWindow(screen,SW_RESTORE);
        style=GetWindowLongPtrW(screen,GWL_STYLE);
        GetWindowRect(screen,&before);
        SetWindowLongPtrW(screen,GWL_STYLE,(style&~(WS_POPUP|WS_OVERLAPPEDWINDOW))|WS_CHILD);
        SetLastError(0);
        if(!SetParent(screen,w)&&GetLastError()){
            SetWindowLongPtrW(screen,GWL_STYLE,style);screen=nullptr;return;
        }
        SetWindowPos(screen,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);
        locationHook=SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE,EVENT_OBJECT_LOCATIONCHANGE,
            nullptr,moved,pid,GetWindowThreadProcessId(screen,nullptr),WINEVENT_OUTOFCONTEXT);
        hideTools();
    }
    void finishResize(){
        if(!resizePending||!attached())return;
        RECT bounds{};
        if(!GetWindowRect(screen,&bounds))return;
        // On Windows the Qt emulator commits a pending resize on a non-client
        // mouse release. Otherwise it waits for its resize timer.
        if(PostMessageW(screen,WM_NCLBUTTONUP,HTBOTTOMRIGHT,MAKELPARAM(bounds.right-1,bounds.bottom-1)))
            resizePending=false;
    }
    void fit(HWND parent,RECT r,bool behindSplash=false,bool dragging=false){
        if(!attached()||r.right<2||r.bottom<=r.top)return;
        placeFrame(r);
        int x=r.right,y=r.bottom-r.top;
        RECT current{};
        if(!GetWindowRect(screen,&current))return;
        int width=current.right-current.left,height=current.bottom-current.top;
        if(width<=0||height<=0)return;
        int fitX=std::min(x,MulDiv(y,width,height)),fitY=std::min(y,MulDiv(x,height,width));
        const int childX=behindSplash?-fitX:(x-fitX)/2;
        const int childY=r.top+(y-fitY)/2;
        MapWindowPoints(nullptr,parent,reinterpret_cast<POINT*>(&current),2);
        UINT flags=SWP_NOZORDER|SWP_NOACTIVATE;
        if(!IsWindowVisible(screen))flags|=SWP_SHOWWINDOW;
        if(childX==current.left&&childY==current.top)flags|=SWP_NOMOVE;
        if(fitX==width&&fitY==height)flags|=SWP_NOSIZE;
        const bool changeSize=(flags&SWP_NOSIZE)==0;
        if((changeSize||!(flags&SWP_NOMOVE)||(flags&SWP_SHOWWINDOW))&&
           SetWindowPos(screen,nullptr,childX,childY,fitX,fitY,flags)&&changeSize)
            resizePending=true;
        if(!behindSplash&&!dragging)finishResize();
    }
    void center(HWND w,int inset){
        RECT r{},client{};
        if(!attached()||IsIconic(w)||!GetWindowRect(screen,&r)||!GetClientRect(w,&client))return;
        MapWindowPoints(nullptr,w,reinterpret_cast<POINT*>(&r),2);
        int x=(client.right-r.right+r.left)/2,y=(client.bottom-inset-r.bottom+r.top)/2;
        if(x < -3 || y < -3 || (x>14 && y>14)){
            client.top=inset;fit(w,client);
        }else if(abs(r.left-x)>2||abs(r.top-inset-y)>2){
            SetWindowPos(screen,nullptr,x,inset+y,0,0,SWP_NOZORDER|SWP_NOSIZE|SWP_NOACTIVATE);
        }
    }
    void detach(){
        endTransition();
        unwatch();
        if(!attached())return;
        SetParent(screen,nullptr);
        SetWindowLongPtrW(screen,GWL_STYLE,style);
        SetWindowPos(screen,nullptr,before.left,before.top,before.right-before.left,before.bottom-before.top,SWP_NOZORDER|SWP_FRAMECHANGED|SWP_NOACTIVATE);
        PostMessageW(screen,WM_EXITSIZEMOVE,0,0);
        for(HWND h:{tools,extra})if(IsWindow(h))ShowWindowAsync(h,SW_SHOWNOACTIVATE);
        *this={};
    }
} host;
