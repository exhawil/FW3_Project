#pragma once
#include "lab/wheel_data.hpp"
// Qt turns wheel events into touch swipes. By default send one Android
// ACTION_SCROLL per notch instead. Retain swipes for touch-only apps.
struct LauncherWheel {
    inline static bool discrete=true;
    inline static HWND target{};
    inline static int width{},height{},pendingWrites{};
    inline static bool inputReady=false;
    static constexpr UINT scroll=WM_APP+18, geometry=WM_APP+19, ack=WM_APP+20;
    HANDLE input{};
    inline static bool homeActive=false;
    inline static int speed=10,remainder=0;
    static constexpr UINT ready=WM_APP+23,overview=WM_APP+21,request=WM_APP+22;
    static constexpr UINT changed=WM_APP+17;
    static constexpr UINT pipeStatus=WM_APP+24;
    HHOOK hook{};
    HANDLE monitor{};
    UINT_PTR generation{};
    ULONGLONG retry{};

    static LRESULT CALLBACK mouse(int code,WPARAM msg,LPARAM data){
        if(code==HC_ACTION&&full&&msg==WM_MOUSEMOVE)
            fullscreenBar.moved(reinterpret_cast<const MSLLHOOKSTRUCT*>(data)->pt);
        const bool side=msg==WM_XBUTTONDOWN||msg==WM_XBUTTONUP;
        if(code==HC_ACTION&&(side||msg==WM_MOUSEWHEEL||msg==WM_MOUSEHWHEEL)&&host.attached()){
            auto& event=*reinterpret_cast<MSLLHOOKSTRUCT*>(data);
            if(side&&HIWORD(event.mouseData)!=XBUTTON1)
                return CallNextHookEx(nullptr,code,msg,data);
            POINT point=event.pt;
            RECT bounds{};
            if(!GetWindowRect(host.screen,&bounds)||!PtInRect(&bounds,point))
                return CallNextHookEx(nullptr,code,msg,data);
            HWND hit=WindowFromPoint(point);
            if(hit==host.screen||IsChild(host.screen,hit)){
                if(side){
                    HWND player=GetAncestor(host.screen,GA_ROOT);
                    if(player==GetForegroundWindow()&&IsWindowEnabled(player)){
                        if(msg==WM_XBUTTONDOWN)PostMessageW(player,WM_COMMAND,5,0);
                        return 1;
                    }
                    return CallNextHookEx(nullptr,code,msg,data);
                }
                // Until Android can receive our input, leave the emulator's
                // own wheel handling in place.
                if(!inputReady||!target||width<=0||height<=0)
                    return CallNextHookEx(nullptr,code,msg,data);
                if(homeActive)return 1;
                if(msg==WM_MOUSEWHEEL && (discrete||speed<100) && !(GetAsyncKeyState(VK_CONTROL)&0x8000)){
                    int delta=GET_WHEEL_DELTA_WPARAM(event.mouseData);
                    if((delta<0)!=(remainder<0))remainder=0;
                    if(discrete){
                        if(pendingWrites>=8)return CallNextHookEx(nullptr,code,msg,data);
                        remainder+=delta;
                        int ticks=remainder/WHEEL_DELTA;
                        remainder%=WHEEL_DELTA;
                        if(!ticks||PostMessageW(target,scroll,WPARAM(ticks),MAKELPARAM(point.x,point.y)))
                            return 1;
                        remainder=0;
                        return CallNextHookEx(nullptr,code,msg,data);
                    }
                    int scaled=delta*speed+remainder;
                    remainder=scaled%100;
                    int keys=0;
                    if(GetAsyncKeyState(VK_SHIFT)&0x8000)keys|=MK_SHIFT;
                    if(GetAsyncKeyState(VK_LBUTTON)&0x8000)keys|=MK_LBUTTON;
                    if(GetAsyncKeyState(VK_RBUTTON)&0x8000)keys|=MK_RBUTTON;
                    if(scaled/100==0 || PostMessageW(host.screen,WM_MOUSEWHEEL,
                        MAKEWPARAM(keys,scaled/100),MAKELPARAM(point.x,point.y)))return 1;
                }
            }
        }
        return CallNextHookEx(nullptr,code,msg,data);
    }
    void send(int ticks,LPARAM point){
        RECT r{};
        if(!inputReady||!input||!discrete||homeActive||pendingWrites>=8||!host.attached()||
           !GetWindowRect(host.screen,&r))return;
        POINT p{short(LOWORD(point)),short(HIWORD(point))};
        if(!PtInRect(&r,p))return;
        int w=width,h=height;
        int dx=r.right-r.left,dy=r.bottom-r.top;
        if((dx>dy)!=(w>h))std::swap(w,h);
        if(w<=0||h<=0)return;
        int x=std::min(w-1,MulDiv(p.x-r.left,w,dx));
        int y=std::min(h-1,MulDiv(p.y-r.top,h,dy));
        // 10% (the existing default) represents one native unit.
        std::string line=std::to_string(x)+" "+std::to_string(y)+" "+
            std::to_string(ticks*speed/10.0)+"\n";
        if(lab&&channel.write(line.substr(0,line.size()-1)))return;
        DWORD written{};
        if(WriteFile(input,line.data(),DWORD(line.size()),&written,nullptr))++pendingWrites;
    }
    void filter(bool home){
        homeActive=home;
        remainder=0;
        bool on=host.attached();
        if(on&&!hook)hook=SetWindowsHookExW(WH_MOUSE_LL,mouse,GetModuleHandleW(nullptr),0);
        if(!on&&hook){UnhookWindowsHookEx(hook);hook=nullptr;}
    }
    void stop(){
        channel.close();
        ++generation;
        inputReady=false;
        homeActive=false;remainder=0;
        width=height=pendingWrites=0;target=nullptr;
        if(input){CloseHandle(input);input=nullptr;}
        if(hook){UnhookWindowsHookEx(hook);hook=nullptr;}
        if(monitor){
            if(WaitForSingleObject(monitor,80)==WAIT_TIMEOUT)TerminateProcess(monitor,0);
            CloseHandle(monitor);monitor=nullptr;
        }
        retry=0;
    }
    static void readEvents(HWND owner,UINT_PTR token,HANDLE pipe){
        std::string pending;
        std::string component;
        for(auto ch:appPackage)component+=static_cast<char>(ch);
        component+='/';
        DWORD count{};
        char bytes[1024];
        while(ReadFile(pipe,bytes,sizeof(bytes),&count,nullptr)&&count){
            pending.append(bytes,count);
            for(auto n=pending.find('\n');n!=std::string::npos;n=pending.find('\n')){
                auto line=pending.substr(0,n);
                pending.erase(0,n+1);
                int w{},h{};
                if(sscanf_s(line.c_str(),"Physical size: %dx%d",&w,&h)==2||
                   sscanf_s(line.c_str(),"Override size: %dx%d",&w,&h)==2){
                    PostMessageW(owner,geometry,token,MAKELPARAM(w,h));continue;
                }
                if(line.starts_with("wheel-ready")){PostMessageW(owner,ready,token,0);continue;}
                if(line.starts_with("wheel-pipe-ready")){PostMessageW(owner,pipeStatus,token,TRUE);continue;}
                if(line.starts_with("ack")){PostMessageW(owner,ack,token,0);continue;}
                if(!line.empty()&&line.back()=='\r')line.pop_back();
                if(line.starts_with("fw3-close ")||line.starts_with("fw3-focus ")){
                    auto end=line.find(' ',10);
                    if(end==line.npos||end<=10||end>19)continue;
                    auto id=line.substr(10,end-10),pkg=line.substr(end+1);
                    if(id.find_first_not_of("0123456789")!=id.npos||pkg.empty()||
                       pkg.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._")!=pkg.npos)continue;
                    auto cmd=new S(line.starts_with("fw3-close ")?L"close-task --picker ":L"focus-task --id ");
                    *cmd+=S(id.begin(),id.end())+L" "+S(pkg.begin(),pkg.end());
                    if(!PostMessageW(owner,request,token,reinterpret_cast<LPARAM>(cmd)))delete cmd;
                    continue;
                }
                if(line.find("/com.android.quickstep.RecentsActivity")!=line.npos)
                    PostMessageW(owner,overview,token,0);
                if(line.find("topResumedActivity=")==std::string::npos&&!line.starts_with("[0,"))continue;
                if(!appPackage.empty()&&line.find(component)!=line.npos)
                    PostMessageW(owner,appVisible,token,0);
                bool home=line.find("com.google.android.apps.nexuslauncher/")!=std::string::npos||
                          line.find("com.fw3.home/android.app.NativeActivity")!=std::string::npos;
                PostMessageW(owner,changed,token,home);
            }
            if(pending.size()>8192)pending.clear();
        }
        CloseHandle(pipe);
        PostMessageW(owner,pipeStatus,token,FALSE);
        PostMessageW(owner,changed,token,FALSE);
    }
    void watch(HWND owner){
        if(!hook)filter(homeActive);
        if(monitor){
            if(WaitForSingleObject(monitor,0)==WAIT_TIMEOUT)return;
            stop();
            retry=GetTickCount64()+2000;
        }
        if(GetTickCount64()<retry)return;
        retry=GetTickCount64()+3000;
        // Snapshot once, then stream only activity transitions from the same
        // timestamp. Reuse the same shell for scroll events.
        auto adb=root/L"sdk/platform-tools/adb.exe";
        S cmd=L"\""+adb.native()+L"\" -P 5047 -s "+serial()+L" shell -T \""
            L"until wm size | grep size:; do sleep 1; done; "
            L"t=$(date +%s.%3N); dumpsys activity activities | grep topResumedActivity; "
            L"logcat -b events -v raw -T $t wm_set_resumed_activity:I '*:S' </dev/null & pid=$!; "
            L"uid=$(cmd package list packages -U com.fw3.home | sed -n 's/^package:com.fw3.home uid://p'); "
            L"if [ -n $uid ] && [ $uid -ge 10000 ]; then logcat -b main --uid=$uid -v raw -T $t FW3Task:I '*:S' </dev/null & helper=$!; fi; "
            L"trap 'kill $pid $helper' EXIT HUP; ";
        if(lab)cmd+=L"if sha256sum /data/local/tmp/fw3-wheel.jar | grep -q ^" FW3_WHEEL_HASH L"; then "
            L"CLASSPATH=/data/local/tmp/fw3-wheel.jar app_process /system/bin com.fw3.lab.Wheel; fi; ";
        cmd+=L"echo wheel-pipe-ready; while read x y z; do cmd input mouse scroll $x $y --axis VSCROLL,$z; echo ack; done\"";
        SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
        HANDLE rd{},wr{},commands{};
        if(!CreatePipe(&rd,&wr,&sa,0))return;
        if(!CreatePipe(&commands,&input,&sa,4096)){CloseHandle(rd);CloseHandle(wr);return;}
        STARTUPINFOW si{sizeof(si)};
        si.hStdInput=commands;
        si.dwFlags=STARTF_USESTDHANDLES;si.hStdOutput=si.hStdError=wr;
        PROCESS_INFORMATION pi{};
        bool ok=SetHandleInformation(rd,HANDLE_FLAG_INHERIT,0)&&SetHandleInformation(input,HANDLE_FLAG_INHERIT,0)&&
            CreateProcessW(adb.c_str(),cmd.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,root.c_str(),&si,&pi);
        CloseHandle(wr);CloseHandle(commands);
        if(!ok){CloseHandle(rd);CloseHandle(input);input=nullptr;return;}
        target=owner;
        CloseHandle(pi.hThread);
        monitor=pi.hProcess;
        std::thread(readEvents,owner,++generation,rd).detach();
    }
} wheel;
