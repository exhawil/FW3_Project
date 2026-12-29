// Window's docked property controls share the commands, history and theme of the canvas.
namespace {
constexpr int fieldBase=1200;
constexpr int fieldOrder[]{0,1,2,3,4,6,5};
constexpr const wchar_t* fieldLabels[]{L"X",L"Y",L"너비",L"높이",L"회전 °",L"선 굵기",L"투명도"};
constexpr const wchar_t* fieldNames[]{L"가로 위치 X",L"세로 위치 Y",L"너비",L"높이",L"회전 각도",L"선 굵기",L"투명도 퍼센트"};
struct PanelAction {
    Command id; const wchar_t* label; Icon icon;
    int x,y,w; bool selection;
};
constexpr PanelAction panelActions[]{
    {toggleInspector,L"속성 패널 닫기",Icon::close,248,9,28,false},
    {editArtboard,L"아트보드",Icon::canvasResize,16,87,124,false},
    {editArtboardColor,L"배경색",Icon::palette,148,87,124,false},
    {insertSquare,L"사각형",Icon::shapeSquare,16,166,124,false},
    {insertCircle,L"원",Icon::shapeCircle,148,166,124,false},
    {insertTriangle,L"삼각형",Icon::shapeTriangle,16,205,124,false},
    {insertConnector,L"화살표",Icon::elbowArrow,148,205,124,false},
    {designLibrary,L"디자인 라이브러리",Icon::sparkles,16,246,256,false},
    {layerList,L"레이어",Icon::hierarchy,16,324,124,false},
    {fitView,L"전체 보기",Icon::fitPage,148,324,124,false},
    {copyPrompt,L"LLM 프롬프트 복사",Icon::clipboard,16,364,256,false},
    {savePreview,L"PNG 저장",Icon::picture,16,404,124,false},
    {savePdf,L"PDF 저장",Icon::exportFile,148,404,124,false},
    {toggleObjectLock,L"잠그기",Icon::lock,210,9,28,true},
    {editObject,L"객체 편집",Icon::edit,16,56,124,true},
    {designTools,L"설계 도구",Icon::dockPanel,148,56,124,true},
    {strokeWidth,L"선 종류",Icon::outlineWidth,148,234,124,true},
    {selectFill,L"채우기",Icon::fillBucket,16,278,124,true},
    {selectStroke,L"외곽선",Icon::palette,148,278,124,true},
    {roundCorners,L"둥글기",Icon::angleGuide,16,313,124,true},
    {neonEffect,L"네온",Icon::sparkles,148,313,124,true},
    {duplicateSelection,L"복제",Icon::files,16,440,80,true},
    {erase,L"삭제",Icon::remove,192,440,80,true},
    {arrangeMenu,L"배치",Icon::alignObjects,104,440,80,true},
    {rotateLeft,L"왼쪽 90°",Icon::none,16,405,124,true},
    {rotateRight,L"오른쪽 90°",Icon::none,148,405,124,true},
    {flipHorizontal,L"좌우 반전",Icon::none,16,370,124,true},
    {flipVertical,L"상하 반전",Icon::none,148,370,124,true},
    {alignLeft,L"왼쪽",Icon::none,16,370,80,true},
    {alignCenter,L"가로 중앙",Icon::none,104,370,80,true},
    {alignRight,L"오른쪽",Icon::none,192,370,80,true},
    {alignTop,L"위",Icon::none,16,405,80,true},
    {alignMiddle,L"세로 중앙",Icon::none,104,405,80,true},
    {alignBottom,L"아래",Icon::none,192,405,80,true}
};
bool panel_icon(Command id) {return id==toggleInspector || id==toggleObjectLock;}
}
void Window::setup_inspector() {
    const bool fresh=!inspector;
    if (fresh) {
        inspector=CreateWindowExW(WS_EX_CONTROLPARENT,L"STATIC",L"속성 패널",
            WS_CHILD|WS_CLIPCHILDREN,0,0,0,0,hwnd,nullptr,instance,nullptr);
        if (!inspector || !SetWindowSubclass(inspector,inspector_proc,1,reinterpret_cast<DWORD_PTR>(this))) {
            if (inspector) DestroyWindow(inspector);
            inspector=nullptr; return;
        }
    }
    auto place=[&](int id,const wchar_t* cls,const wchar_t* text,DWORD style,RECT r) {
        HWND child=GetDlgItem(inspector,id);
        if (!child) child=CreateWindowExW(0,cls,text,WS_CHILD|WS_TABSTOP|style,0,0,0,0,inspector,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),instance,nullptr);
        appearance.set_font(child);
        ui::place(child,r);
        return child;
    };
    for (int n=0;n<7;++n) {
        const int i=fieldOrder[n], x=16+n%2*132, y=105+n/2*43;
        auto edit=place(fieldBase+i,L"EDIT",L"",ES_AUTOHSCROLL,appearance.rect(x+48,y,x+124,y+30));
        SendMessageW(edit,EM_SETLIMITTEXT,18,0);
        ui::style_dialog_field(edit,appearance,i==6?L"%":nullptr);
        if (fresh && !panelLabels)
            CoCreateInstance(CLSID_AccPropServices,nullptr,CLSCTX_INPROC_SERVER,
                __uuidof(IAccPropServices),panelLabels.put_void());
        if (fresh && panelLabels)
            panelLabels->SetHwndPropStr(edit,static_cast<DWORD>(OBJID_CLIENT),CHILDID_SELF,PROPID_ACC_NAME,fieldNames[i]);
        if (fresh) ui::add_tooltip(edit,L"Enter 적용 · Esc 취소 · ↑↓ 1씩 조절 · Shift와 함께 10씩 조절");
    }
    for (const auto& a:panelActions) {
        const bool tool=panel_icon(a.id) || a.id==selectFill || a.id==selectStroke;
        auto ctrl=place(a.id,L"BUTTON",a.label,tool?BS_PUSHBUTTON:BS_OWNERDRAW,appearance.rect(a.x,a.y,a.x+a.w,a.y+(panel_icon(a.id)?28:31)));
        if (a.icon==Icon::none) (void)ui::style_button(ctrl,ui::Button::secondary);
        else if (panel_icon(a.id)) (void)ui::style_tool_button(ctrl,appearance,a.icon,ui::ToolLabel::iconOnly);
        else if (a.id==selectFill || a.id==selectStroke)
            (void)ui::style_tool_button(ctrl,appearance,a.icon,ui::ToolLabel::colorSegment);
        else (void)ui::style_button(ctrl,a.id==designLibrary?ui::Button::primary:ui::Button::secondary,a.icon);
        if (fresh) ui::add_tooltip(ctrl,shortcut_label(a.label,a.id).c_str());
    }
}
void Window::sync_inspector() {
    if (!inspectorVisible || !inspector || refreshingPanel || windowedPlacement) return;
    refreshingPanel=true;
    const bool has=selected>=0;
    const bool locked=has && selected_locked();
    const bool group=has && group_selected();
    const bool board=has && (additional.empty() || group);
    const bool routes=has && (doc.shapes[selected].connector ||
        std::ranges::any_of(additional,[&](int i){return bool(doc.shapes[i].connector);}));
    auto show=[&](HWND c,bool visible,bool enabled) {
        if (!!(GetWindowLongPtrW(c,GWL_STYLE)&WS_VISIBLE)!=visible) ShowWindow(c,visible?SW_SHOWNA:SW_HIDE);
        if (visible && !!IsWindowEnabled(c)!=enabled) EnableWindow(c,enabled);
    };
    panelTitle=has?(additional.empty()?design::layer_title(doc.shapes[selected]):std::to_wstring(additional.size()+1)+L"개 선택"):L"문서";
    panelDetail=has?(locked?L"잠김":routes?L"연결선 포함  ·  위치 및 크기 읽기 전용":
        group?L"묶음  ·  비율 유지":L"선택 속성  ·  DIP"):
        std::to_wstring(doc.shapes.size())+L"개 객체";
    for (const auto& a:panelActions) {
        auto c=GetDlgItem(inspector,a.id);
        const bool mirror=board && !doc.artboard;
        const bool visible=a.id==toggleInspector || (a.selection==has &&
            (a.id==flipHorizontal || a.id==flipVertical || a.id==rotateLeft || a.id==rotateRight ? mirror :
                a.id>=alignLeft && a.id<=alignBottom ? !mirror : true));
        bool enabled=!has || !locked || a.id==toggleObjectLock || a.id==toggleInspector;
        if (a.id>=alignLeft && a.id<=alignBottom) enabled=enabled && (!board || doc.artboard);
        else if (a.id==duplicateSelection) enabled=enabled && additional.size()+1<=design::maxShapes-doc.shapes.size();
        else if (a.id==copyPrompt || a.id==savePreview || a.id==savePdf) enabled=!doc.shapes.empty() || doc.artboard.has_value();
        else if (a.id==toggleObjectLock) {
            const auto label=locked?L"잠금 해제":L"잠그기";
            SetWindowTextW(c,label);ui::update_tooltip(c,label);
            ui::set_tool_button_active(c,locked);
        } else if (a.id!=toggleInspector && std::ranges::find(tools,a.id,&Tool::command)!=std::end(tools))
            enabled=enabled && IsWindowEnabled(button(a.id));
        show(c,visible,enabled);
    }
    if (has) {
        const auto& s=doc.shapes[selected];
        const auto b=status_bounds();
        const double values[]{b.left,b.top,b.right-b.left,b.bottom-b.top,additional.empty()?double(s.rotationDegrees):0.,
            s.strokeWidth.value_or(2),double(s.transparency)};
        for (int i=0;i<7;++i) {
            auto value=std::wstring(dip_text(values[i],true).c_str());
            if (value.ends_with(L".0")) value.resize(value.size()-2);
            if (i>=5 && std::ranges::any_of(additional,[&](int j){
                return i==5?doc.shapes[j].strokeWidth!=s.strokeWidth:doc.shapes[j].transparency!=s.transparency;
            })) value=L"-";
            auto c=GetDlgItem(inspector,fieldBase+i);
            if (panelValues[i]!=value || GetFocus()!=c) {
                if (control_text(inspector,fieldBase+i)!=value) SetWindowTextW(c,value.c_str());
                panelValues[i]=value;
            }
        }
        for (auto id:{selectFill,selectStroke}) {
            const auto pigment=[&](const Shape& item){return id==selectFill?item.fillColor:item.strokeColor;};
            auto c=GetDlgItem(inspector,id);
            const auto alpha=[&](const Shape& item){return id==selectFill?item.fillTransparency:item.strokeTransparency;};
            const bool mixed=std::ranges::any_of(additional,[&](int j){
                const auto& item=doc.shapes[j];
                return pigment(item)!=pigment(s) || alpha(item)!=alpha(s);
            });
            auto argb=pigment(s).value_or(opaque_argb(appearance.colors().text));
            if (!IsWindowEnabled(c) || mixed || alpha(s)==100) argb=0;
            const auto label=id==selectFill?(mixed?L"채우기 · 혼합":L"채우기"):
                (mixed?L"외곽선 · 혼합":lastIconSelection?L"아이콘 색":L"외곽선");
            wchar_t prior[32]{};GetWindowTextW(c,prior,ARRAYSIZE(prior));
            if (std::wstring_view(prior)!=label) SetWindowTextW(c,label);
            ui::set_tool_button_swatch(c,argb);
        }
    }
    for (int i=0;i<7;++i) show(GetDlgItem(inspector,fieldBase+i),has,has && !locked && (i>=5 || !routes));
    refreshingPanel=false;
    InvalidateRect(inspector,nullptr,FALSE);
}

void Window::paint_inspector(HDC dc) {
    RECT area{};GetClientRect(inspector,&area);
    auto& ui=appearance;
    const auto& p=ui.colors();
    ui::fill(dc,area,p.surface);
    ui::fill(dc,{0,0,1,area.bottom},p.line);
    auto label=[&](int x,int y,int w,int h,const wchar_t* text,ui::Type type,COLORREF color) {
        ui.text(dc,ui.rect(x,y,x+w,y+h),text,type,color);
    };
    label(16,6,190,23,panelTitle.c_str(),ui::Type::strong,p.text);
    label(16,27,190,19,panelDetail.c_str(),ui::Type::caption,p.muted);
    const auto rule=[&](int y){auto line=ui.rect(16,y,272,y);++line.bottom;ui::fill(dc,line,p.line);};
    if (selected<0) {
        const auto size=doc.artboard?std::wstring(dip_text(doc.artboard->right-doc.artboard->left).c_str())+L" × "+
            dip_text(doc.artboard->bottom-doc.artboard->top).c_str()+L" DIP":L"아트보드 없음";
        label(16,55,256,24,size.c_str(),ui::Type::body,p.text);
        rule(132);rule(293);
        label(16,137,256,24,L"삽입",ui::Type::strong,p.text);
        label(16,296,256,24,L"보기 및 내보내기",ui::Type::strong,p.text);
    } else {
        rule(96);rule(273);
        for(int n=0;n<7;++n) {
            const int x=16+n%2*132,y=105+n/2*43;
            label(x,y,48,30,n==4 && !additional.empty()?L"상대 °":fieldLabels[fieldOrder[n]],ui::Type::caption,p.muted);
        }
        label(16,345,256,23,additional.empty() || group_selected()?(doc.artboard?L"아트보드에 정렬":L"반전 및 회전"):L"선택 영역에 정렬",ui::Type::caption,p.muted);
    }
}
void Window::apply_inspector(int index) {
    if (refreshingPanel || selected<0 || selected_locked() || drag!=Drag::none) return;
    auto c=GetDlgItem(inspector,fieldBase+index);
    auto value=control_text(inspector,fieldBase+index);
    if (value==panelValues[index]) return;
    if (value.empty() || value==L"-") {
        SetWindowTextW(c,panelValues[index].c_str());
        return;
    }
    wchar_t* end{};
    const auto number=wcstod(value.c_str(),&end);
    if (*end || !std::isfinite(number) || std::abs(number)>1e6)
        set_status(L"숫자를 입력하세요. 입력 범위는 −1,000,000부터 1,000,000까지입니다.");
    else if ((index==2 || index==3) && number<=0) set_status(L"너비와 높이는 0보다 커야 합니다.");
    else if (index==4 && number!=std::floor(number)) set_status(L"회전 각도는 정수로 입력하세요.");
    else if (index==5 && (number<0 || number>design::maxStrokeWidth)) set_status(L"선 굵기는 0부터 64까지 입력하세요.");
    else if (index==6 && (number<0 || number>100 || number!=std::floor(number)))
        set_status(L"투명도는 0부터 100까지 정수로 입력하세요.");
    else if (value.find_first_not_of(L"+-.0123456789")==value.npos) {
        std::wstring cmd=L"prop";
        for (int j=0;j<7;++j) cmd+=L" "+(index==j?value:std::wstring(L"-"));
        run_console(cmd.c_str());
    } else if (!value.empty()) set_status(L"숫자를 입력하세요.");
    SetWindowTextW(c,panelValues[index].c_str());
}
LRESULT CALLBACK Window::inspector_proc(HWND pane,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR ref) {
    auto& self=*reinterpret_cast<Window*>(ref);
    switch(msg) {
    case WM_COMMAND: {
        const int code=LOWORD(wp);
        if (code>=fieldBase && code<fieldBase+7) {
            if (HIWORD(wp)==EN_SETFOCUS) {
                self.close_floating_option();
                self.layout_floating();
                PostMessageW(reinterpret_cast<HWND>(lp),EM_SETSEL,0,-1);
            } else if (HIWORD(wp)==EN_KILLFOCUS) self.apply_inspector(code-fieldBase);
            return 0;
        }
        if (HIWORD(wp)==BN_CLICKED) {
            SetFocus(self.canvas);
            auto action=static_cast<Command>(code);
            if (action>=alignLeft && action<=alignBottom && (self.additional.empty() || self.group_selected()))
                action=static_cast<Command>(boardLeft+code-alignLeft);
            self.command(action,reinterpret_cast<HWND>(lp));
        }
        return 0;
    }
    case WM_DRAWITEM:
        if (ui::draw_button(self.appearance,*reinterpret_cast<DRAWITEMSTRUCT*>(lp))) return TRUE;
        break;
    case WM_CTLCOLOREDIT: case WM_CTLCOLORSTATIC:
        SetBkColor(reinterpret_cast<HDC>(wp),self.appearance.colors().surface);
        SetTextColor(reinterpret_cast<HDC>(wp),self.appearance.colors().text);
        return reinterpret_cast<LRESULT>(self.appearance.surface_brush());
    case WM_ERASEBKGND:return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT ps{};auto dc=BeginPaint(pane,&ps);
        self.paint_inspector(dc);EndPaint(pane,&ps);return 0;
    }
    case WM_DESTROY:
        if (self.panelLabels) {
            const MSAAPROPID props[]{PROPID_ACC_NAME};
            for (int i=0;i<7;++i) self.panelLabels->ClearHwndProps(GetDlgItem(pane,fieldBase+i),
                static_cast<DWORD>(OBJID_CLIENT),CHILDID_SELF,props,1);
            self.panelLabels=nullptr;
        }
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(pane,inspector_proc,id);self.inspector=nullptr;break;
    }
    return DefSubclassProc(pane,msg,wp,lp);
}
bool Window::inspector_key(MSG& msg) {
    if (!inspectorVisible || !inspector || !IsChild(inspector,msg.hwnd) ||
        msg.message<WM_KEYFIRST || msg.message>WM_KEYLAST) return false;
    const auto key=msg.wParam;
    const int index=GetDlgCtrlID(msg.hwnd)-fieldBase;
    if (msg.message==WM_KEYDOWN) {
        if (key==VK_F6) return false;
        if (key==VK_F7 || key==VK_F8 || (GetKeyState(VK_CONTROL)<0 &&
              (key=='N' || key=='K' || key=='O' || key=='S' || key=='W' || key=='P' || key==VK_TAB))) {
            SetFocus(canvas);
            return false;
        }
        if (key==VK_TAB) {
            auto target=GetNextDlgTabItem(inspector,msg.hwnd,GetKeyState(VK_SHIFT)<0);
            if (target) SetFocus(target);
            return true;
        }
        if (key==VK_ESCAPE || key==VK_RETURN) {
            if (index>=0 && index<7 && key==VK_ESCAPE) SetWindowTextW(msg.hwnd,panelValues[index].c_str());
            if (index<0 && key==VK_RETURN) SendMessageW(msg.hwnd,BM_CLICK,0,0);
            else SetFocus(canvas);
            return true;
        }
        if (index<0 || index>=7) return false;
        if (GetKeyState(VK_CONTROL)<0 && key=='A') {SendMessageW(msg.hwnd,EM_SETSEL,0,-1);return true;}
        if (key==VK_UP || key==VK_DOWN) {
            const auto value=control_text(inspector,fieldBase+index);
            wchar_t* end{};
            auto number=wcstod(value.c_str(),&end);
            if (!*end && end!=value.c_str() && std::isfinite(number) && std::abs(number)<=1e6) {
                number+=(key==VK_UP?1:-1)*(GetKeyState(VK_SHIFT)<0?10:1);
                if (index==5) number=std::clamp(number,0.,double(design::maxStrokeWidth));
                if (index==6) number=std::clamp(number,0.,100.);
                SetWindowTextW(msg.hwnd,dip_text(number,true).c_str());
                apply_inspector(index);
                SendMessageW(msg.hwnd,EM_SETSEL,0,-1);
            }
            return true;
        }
    }
    if (index<0 || index>=7) return false;
    TranslateMessage(&msg);DispatchMessageW(&msg);return true;
}
