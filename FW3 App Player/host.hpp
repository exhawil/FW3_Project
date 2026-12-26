#pragma once
struct Host {
    HWND screen{},tools{},extra{};
    LONG_PTR style{};
    RECT before{};
    DWORD pid{};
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
            if(wcscmp(name,L"Android Emulator - FW3:5576"))return TRUE;
            HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,id);
            if(!p)return TRUE;
            wchar_t path[32768];DWORD count=32768;
            bool match=QueryFullProcessImageNameW(p,0,path,&count)&&
                !_wcsicmp(path,(root/L"sdk/emulator/qemu/windows-x86_64/qemu-system-x86_64.exe").make_preferred().c_str());
            CloseHandle(p);
            if(match){s.screen=h;s.pid=id;return FALSE;}
        }else if(s.pid==id&&IsWindowVisible(h)){
            if(!wcscmp(name,L"Emulator"))s.tools=h;
            if(!wcscmp(name,L"Extended Controls - FW3:5576"))s.extra=h;
        }
        return TRUE;
    }
    void hideTools(){
        EnumWindows(find,reinterpret_cast<LPARAM>(this));
        for(HWND h:{tools,extra})if(h&&IsWindowVisible(h))ShowWindowAsync(h,SW_HIDE);
    }
    void attach(HWND w){
        if(attached())return;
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
        hideTools();
    }
    void fit(RECT r){
        if(!attached()||r.right<2||r.bottom<=r.top)return;
        int x=r.right,y=r.bottom-r.top;
        RECT current{};GetWindowRect(screen,&current);
        int width=current.right-current.left,height=current.bottom-current.top;
        if(width<=0||height<=0)return;
        int fitX=std::min(x,MulDiv(y,width,height)),fitY=std::min(y,MulDiv(x,height,width));
        SetWindowPos(screen,HWND_TOP,(x-fitX)/2,r.top+(y-fitY)/2,fitX,fitY,SWP_FRAMECHANGED|SWP_NOACTIVATE|SWP_SHOWWINDOW);
        PostMessageW(screen,WM_EXITSIZEMOVE,0,0);
        hideTools();
    }
    void center(HWND w,int inset){
        RECT r{},client{};
        if(!attached()||IsIconic(w)||!GetWindowRect(screen,&r)||!GetClientRect(w,&client))return;
        MapWindowPoints(nullptr,w,reinterpret_cast<POINT*>(&r),2);
        int x=(client.right-r.right+r.left)/2,y=(client.bottom-inset-r.bottom+r.top)/2;
        if(x < -3 || y < -3 || (x>14 && y>14)){
            client.top=inset;fit(client);
        }else if(abs(r.left-x)>2||abs(r.top-inset-y)>2){
            SetWindowPos(screen,nullptr,x,inset+y,0,0,SWP_NOZORDER|SWP_NOSIZE|SWP_NOACTIVATE);
        }
    }
    void detach(){
        if(!attached())return;
        SetParent(screen,nullptr);
        SetWindowLongPtrW(screen,GWL_STYLE,style);
        SetWindowPos(screen,nullptr,before.left,before.top,before.right-before.left,before.bottom-before.top,SWP_NOZORDER|SWP_FRAMECHANGED|SWP_NOACTIVATE);
        PostMessageW(screen,WM_EXITSIZEMOVE,0,0);
        for(HWND h:{tools,extra})if(IsWindow(h))ShowWindowAsync(h,SW_SHOWNOACTIVATE);
        *this={};
    }
} host;
