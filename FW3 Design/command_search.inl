namespace {
struct CommandSearch {
    struct Entry { WORD id; std::wstring name,key,search; bool enabled; };
    ui::DialogAppearance appearance;
    std::vector<Entry> items;
    void filter(HWND dlg) {
        auto list=GetDlgItem(dlg,IDC_COMMAND_RESULTS);
        const auto query=control_text(dlg,IDC_COMMAND_QUERY);
        std::vector<std::wstring> words;
        std::wistringstream input(query);
        for (std::wstring word;input>>word;) words.push_back(std::move(word));
        SendMessageW(list,WM_SETREDRAW,FALSE,0);
        SendMessageW(list,LB_RESETCONTENT,0,0);
        struct Match { const Entry* entry; int rank; };
        std::vector<Match> matches;
        for (const auto& item:items) {
            if (!std::ranges::all_of(words,[&](const auto& word){
                return FindNLSStringEx(LOCALE_NAME_USER_DEFAULT,FIND_FROMSTART|NORM_IGNORECASE,
                    item.search.c_str(),-1,word.c_str(),-1,nullptr,nullptr,nullptr,0)>=0;
            })) continue;
            const auto pos=words.empty()?0:FindNLSStringEx(LOCALE_NAME_USER_DEFAULT,FIND_FROMSTART|NORM_IGNORECASE,
                item.name.c_str(),-1,words.front().c_str(),-1,nullptr,nullptr,nullptr,0);
            int rank=pos<0?3:pos==0?0:1;
            if (words.empty()) {
                rank=4;
                if (item.id==designTools || item.id==newDoc || item.id==designLibrary ||
                    item.id==open || item.id==copyPrompt || item.id==savePdf) rank=0;
            } else if (item.id==handoffMenu) rank+=3;
            matches.push_back({&item,rank+(item.enabled?0:10)});
        }
        std::stable_sort(matches.begin(),matches.end(),[](auto a,auto b){return a.rank<b.rank;});
        for (auto match:matches) {
            const auto& item=*match.entry;
            const auto label=item.name+(!item.enabled?L"   (사용 불가)":item.key.empty()?L"":L"\t"+item.key);
            const auto index=SendMessageW(list,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
            if (index>=0) SendMessageW(list,LB_SETITEMDATA,index,item.enabled?item.id:0);
        }
        const auto count=SendMessageW(list,LB_GETCOUNT,0,0);
        if (count>0) SendMessageW(list,LB_SETCURSEL,0,0);
        SendMessageW(list,WM_SETREDRAW,TRUE,0);
        InvalidateRect(list,nullptr,TRUE);
        EnableWindow(GetDlgItem(dlg,IDOK),count>0 && matches.front().entry->enabled);
        SetDlgItemTextW(dlg,IDC_COMMAND_COUNT,count>0?(std::to_wstring(count)+L"개 명령").c_str():L"일치하는 명령이 없습니다.");
    }
    static LRESULT CALLBACK query_proc(HWND edit,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR) {
        if (msg==WM_GETDLGCODE) return DefSubclassProc(edit,msg,wp,lp)|DLGC_WANTARROWS;
        if (msg==WM_KEYDOWN && (wp==VK_DOWN || wp==VK_UP || wp==VK_NEXT || wp==VK_PRIOR)) {
            SendDlgItemMessageW(GetParent(edit),IDC_COMMAND_RESULTS,msg,wp,lp);
            return 0;
        }
        if (msg==WM_NCDESTROY) RemoveWindowSubclass(edit,query_proc,id);
        return DefSubclassProc(edit,msg,wp,lp);
    }
    static INT_PTR CALLBACK dialog(HWND dlg,UINT msg,WPARAM wp,LPARAM lp) {
        auto state=reinterpret_cast<CommandSearch*>(GetWindowLongPtrW(dlg,DWLP_USER));
        if (msg==WM_INITDIALOG) {
            state=reinterpret_cast<CommandSearch*>(lp);
            SetWindowLongPtrW(dlg,DWLP_USER,lp);
            state->appearance.apply(dlg,GetDpiForWindow(dlg));
            const auto edit=GetDlgItem(dlg,IDC_COMMAND_QUERY);
            SetWindowSubclass(edit,query_proc,1,0);
            SendMessageW(edit,EM_SETLIMITTEXT,100,0);
            SendMessageW(edit,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"명령 이름 또는 단축키"));
            ui::add_tooltip(edit,L"단어를 띄어 검색 · ↑↓ 선택 · Enter 실행 · Esc 닫기");
            int tab=208;
            SendDlgItemMessageW(dlg,IDC_COMMAND_RESULTS,LB_SETTABSTOPS,1,reinterpret_cast<LPARAM>(&tab));
            state->filter(dlg);
            SetFocus(edit);
            return FALSE;
        }
        if (!state || msg!=WM_COMMAND) return FALSE;
        if (LOWORD(wp)==IDCANCEL) {EndDialog(dlg,0);return TRUE;}
        if (LOWORD(wp)==IDC_COMMAND_QUERY && HIWORD(wp)==EN_CHANGE) {state->filter(dlg);return TRUE;}
        if (LOWORD(wp)==IDC_COMMAND_RESULTS && HIWORD(wp)==LBN_SELCHANGE) {
            const auto row=SendDlgItemMessageW(dlg,IDC_COMMAND_RESULTS,LB_GETCURSEL,0,0);
            EnableWindow(GetDlgItem(dlg,IDOK),row>=0 && SendDlgItemMessageW(dlg,IDC_COMMAND_RESULTS,LB_GETITEMDATA,row,0)>0);
            return TRUE;
        }
        if (LOWORD(wp)==IDOK || (LOWORD(wp)==IDC_COMMAND_RESULTS && HIWORD(wp)==LBN_DBLCLK)) {
            auto row=SendDlgItemMessageW(dlg,IDC_COMMAND_RESULTS,LB_GETCURSEL,0,0);
            if (row>=0) {
                const auto id=SendDlgItemMessageW(dlg,IDC_COMMAND_RESULTS,LB_GETITEMDATA,row,0);
                if (id>0) EndDialog(dlg,id);
            }
            return TRUE;
        }
        return FALSE;
    }
};
}
void Window::choose_command() {
    CommandSearch search{ui::DialogAppearance(theme)};
    for (const auto& entry:commands_catalog()) {
        const auto id=static_cast<Command>(entry.id);
        if (id==findCommand || id==dismissFloating) continue;
        auto key=shortcuts.label(id);
        auto terms=entry.label+L" "+key;
        if (id==insertSquare) terms+=L" 네모 사각형";
        if (id==insertCircle) terms+=L" 원형 타원 동그라미";
        if (id==insertTriangle) terms+=L" 세모";
        if (id==toggleInspector) terms+=L" 크기 좌표 위치 넓이 높이 사이드바";
        if (id==designTools) terms+=L" 속성 치수 배열 노드 반복 배치";
        if (id==flipVertical || id==flipHorizontal) terms+=L" 반전";
        if (id==insertConnector) terms+=L" 연결선";
        if (id==selectStroke) terms+=L" 테두리";
        bool enabled=true;
        if (std::ranges::find(tools,id,&Tool::command)!=std::end(tools)) enabled=IsWindowEnabled(button(id))!=FALSE;
        if (id==undo) enabled=history.can_undo();
        if (id==redo) enabled=history.can_redo();
        if (id==designTools || id==erase || id==copyShape || id==cutShape || id==duplicateSelection ||
            id==toggleObjectLock || id==patternFill || id==arrangeNotches || id==arrangeTread ||
            (id>=nudgeLeft && id<=nudgeDownFast) || (id>=taller && id<=wider) ||
            (id>=rotateRight && id<=rotateLeft) || (id>=freeRotate && id<=flipVertical) ||
            (id>=stackFront && id<=stackBack)) enabled=selected>=0 && (id==toggleObjectLock || id==copyShape || !selected_locked());
        if (id>=alignLeft && id<=alignBottom) enabled=!additional.empty() && !selected_locked();
        if (id==distributeX || id==distributeY) enabled=additional.size()>=2 && !selected_locked();
        if (id>=boardLeft && id<=boardBottom) enabled=doc.artboard && selected>=0 && !selected_locked();
        if (id==printBoard) enabled=doc.artboard.has_value();
        if (id==printObjects || id==selectAll) enabled=!doc.shapes.empty();
        search.items.push_back({entry.id,entry.label,key,std::move(terms),enabled});
    }
    const auto result=DialogBoxParamW(instance,MAKEINTRESOURCEW(IDD_COMMANDS),hwnd,CommandSearch::dialog,
        reinterpret_cast<LPARAM>(&search));
    if (result<=0) return;
    const auto action=static_cast<Command>(result);
    if (std::ranges::find(tools,action,&Tool::command)!=std::end(tools) && !IsWindowEnabled(button(action))) {
        set_status(L"현재 문서와 선택 상태에서 사용할 수 없는 명령입니다.");
        return;
    }
    SetFocus(canvas);
    command(action);
}
