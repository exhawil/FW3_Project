#pragma once
#include "Fw3Ui.hpp"
#include "Fw3Data.hpp"
#include <vector>

namespace fw3::ui {
class MediaTools {
public:
    struct Tool {
        UINT id;
        ToolIcon icon;
        const wchar_t* name;
        bool enabled=true,active=false;
    };
    using Group=std::initializer_list<Tool>;
    bool create(HWND parent,const Context& ui){
        if(window_)return true;
        ui_=&ui;
        window_=CreateWindowExW(0,WC_STATICW,L"편집 도구",WS_CHILD|WS_CLIPSIBLINGS|WS_CLIPCHILDREN,
            0,0,0,0,parent,nullptr,nullptr,nullptr);
        if(!window_||!SetWindowSubclass(window_,proc,1,reinterpret_cast<DWORD_PTR>(this)))return false;
        auto root=fw3::data::directory(L"FW3 MediaPlay");
        if(!root.empty())file_=(root/L"MediaTools.bin").wstring();
        groups_.attach_file(window_,ui,file_.c_str());
        groups_.set_flat_groups(true);
        return true;
    }
    void hide(){if(window_)ShowWindow(window_,SW_HIDE);}
    LONG arrange(LONG width,LONG bottom,Group left,std::initializer_list<Group> sections,Tool close){
        const int button=metrics::toolbarButton,unit=ui_->px(button),row=ui_->px(metrics::toolbarRow);
        const int edge=(row-unit)/2;
        for(auto& c:controls_)c.used=false;
        LONG start=edge;
        for(auto tool:left)if(tool.id){
            place(control(tool),{start,edge,start+unit,edge+unit});
            start+=unit+ui_->px(2);
        }
        place(control(close),{width-edge-unit,edge,width-edge,edge+unit});
        ToolbarLayout::Button buttons[8][8]{};
        std::span<const ToolbarLayout::Button> views[8];
        size_t count=0;
        for(auto section:sections){
            if(count==8)break;
            size_t n=0;
            for(auto tool:section)if(tool.id&&n<8)buttons[count][n++]={control(tool),button};
            if(n){views[count]={buttons[count],n};++count;}
        }
        for(auto& c:controls_)if(!c.used)ShowWindow(c.h,SW_HIDE);
        groups_.place_dynamic({start+edge,0,width-unit-2*edge,row},{views,count},edge,width-edge);
        const LONG top=bottom-LONG(groups_.rows())*row;
        SetWindowPos(window_,HWND_TOP,0,top,width,bottom-top,SWP_SHOWWINDOW|SWP_NOACTIVATE);
        RedrawWindow(window_,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
        return top;
    }
private:
    struct Entry { HWND h;UINT id;ToolIcon icon;bool used; };
    HWND control(Tool t){
        for(auto& c:controls_)if(c.id==t.id&&c.icon==t.icon){
            c.used=true;
            set_tool_button_enabled(c.h,t.enabled);
            set_tool_button_active(c.h,t.active);
            ShowWindow(c.h,SW_SHOWNA);
            return c.h;
        }
        HWND h=CreateWindowExW(0,WC_BUTTONW,t.name,WS_TABSTOP|WS_CHILD|WS_VISIBLE|WS_CLIPSIBLINGS,
            0,0,0,0,window_,reinterpret_cast<HMENU>(UINT_PTR(t.id)),nullptr,nullptr);
        if(!h||!style_tool_button(h,*ui_,t.icon,ToolLabel::iconOnly))return nullptr;
        add_tooltip(h,t.name);
        set_tool_button_enabled(h,t.enabled);
        set_tool_button_active(h,t.active);
        controls_.push_back({h,t.id,t.icon,true});
        return h;
    }
    static LRESULT CALLBACK proc(HWND window,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR data){
        auto& self=*reinterpret_cast<MediaTools*>(data);
        if(msg==WM_COMMAND)return SendMessageW(GetParent(window),msg,w,l);
        if(msg==WM_ERASEBKGND)return 1;
        if(msg==WM_PAINT){
            PAINTSTRUCT p{};HDC dc=BeginPaint(window,&p);RECT r{};GetClientRect(window,&r);
            paint_toolbar(dc,r,*self.ui_,{});
            self.groups_.paint(dc);
            EndPaint(window,&p);return 0;
        }
        return DefSubclassProc(window,msg,w,l);
    }
    HWND window_{};
    const Context* ui_{};
    std::wstring file_;
    ToolbarLayout groups_;
    std::vector<Entry> controls_;
};
}
