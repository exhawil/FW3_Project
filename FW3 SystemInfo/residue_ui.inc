// Included in program_ui.cpp to share the themed details dialog.
namespace {
constexpr UINT residueReady=WM_APP+47;
constexpr int labelId=1160, nameId=1161, historyId=1162, listId=1163, summaryId=1164, detailsId=1165, actionId=1166, purgeId=1167;
struct ResidueDialog {
    ui::DialogAppearance appearance;
    HWND list{};
    Text query, error;
    Residues data;
    bool history=false, closing=false;
    std::jthread worker;
    explicit ResidueDialog(ui::Theme theme):appearance(theme) {}

    void layout(HWND w) {
        RECT area{};
        GetClientRect(w,&area);
        auto& c=appearance.core;
        const int g=c.px(ui::space::sm),h=c.px(ui::metrics::toolbarButton),x=area.right-g,y=area.bottom-g;
        auto put=[&](int id,int l,int t,int r,int b){ui::place(GetDlgItem(w,id),{l,t,r,b});};
        put(labelId,g,g+c.px(5),g+c.px(108),g+h);
        put(nameId,g+c.px(110),g,x-c.px(206)-2*g,g+h);
        put(IDOK,x-c.px(206)-g,g,x-c.px(120)-g,g+h);
        put(historyId,x-c.px(120),g,x,g+h);
        put(listId,g,h+2*g,x,y-2*h-2*g);
        put(summaryId,g,y-2*h-g,x,y-h);
        put(detailsId,g,y-h,g+c.px(108),y);
        put(purgeId,g*2+c.px(108),y-h,g*2+c.px(220),y);
        put(actionId,x-c.px(208)-g,y-h,x-c.px(84)-g,y);
        put(IDCANCEL,x-c.px(84),y-h,x,y);
        int widths[]={100,100,110,std::max(310,c.dpi()?MulDiv(x-g,96,c.dpi())-610:310),270};
        for (int i=0;i<5;++i) ListView_SetColumnWidth(list,i,c.px(widths[i]));
    }
    void update(HWND w) {
        if (worker.joinable()) return;
        int selected=0,eligible=0;
        ULONGLONG bytes=0;
        for (int i=-1;(i=ListView_GetNextItem(list,i,LVNI_SELECTED))>=0;) {
            ++selected;
            if (data.items[i].eligible) {++eligible;bytes+=data.items[i].bytes;}
        }
        EnableWindow(GetDlgItem(w,purgeId),history && selected>0);
        EnableWindow(GetDlgItem(w,actionId),selected>0 && eligible==selected);
        Text s=(history?L"격리 기록 ":L"검색 결과 ")+std::to_wstring(data.items.size())+L"건";
        if (selected) s+=L"   ·   선택 "+std::to_wstring(selected)+L"건"+
            (eligible!=selected?Text(L"   ·   확인 전용 항목 포함"):history?Text():L"   ·   "+display_bytes(bytes));
        if (!data.warnings.empty()) s+=L"   ·   검사 참고 "+std::to_wstring(data.warnings.size())+L"건 (상세 정보)";
        SetDlgItemTextW(w,summaryId,s.c_str());
    }
    void start(HWND w,std::vector<Text> ids={},bool purge=false) {
        ShowWindow(GetDlgItem(w,purgeId),history?SW_SHOWNA:SW_HIDE);
        ListView_DeleteAllItems(list);
        for (int id:{nameId,IDOK,historyId,detailsId,actionId,purgeId}) EnableWindow(GetDlgItem(w,id),FALSE);
        SetDlgItemTextW(w,summaryId,ids.empty()?L"검사 중…":L"선택 항목 처리 중…");
        error.clear();
        data={};
        worker=std::jthread([this,w,purge,ids=std::move(ids)] {
            try {
                Com com;
                if (!ids.empty()) {
                    if (history) for (auto& id:ids) { if (purge) purge_residue(id); else restore_residue(id); }
                    else isolate_residues(query,ids);
                }
                data=history?residue_history():find_residues(query);
            } catch (const Failure& e) {error=e.message+L" ("+std::to_wstring(e.code)+L")";}
              catch (...) {error=L"처리 중 오류가 발생했습니다.";}
            PostMessageW(w,residueReady,0,0);
        });
    }
    void fill(HWND w) {
        SetDlgItemTextW(w,actionId,history?L"선택 복원…":L"선택 격리…");
        SetDlgItemTextW(w,historyId,history?L"검색으로 돌아가기":L"격리 기록");
        for (int id:{nameId,IDOK,detailsId,historyId}) EnableWindow(GetDlgItem(w,id),TRUE);
        SendMessageW(list,WM_SETREDRAW,FALSE,0);
        int i=0;
        for (auto& r:data.items) {
            Text status=history?L"격리됨":r.eligible?L"격리 가능":L"확인 전용";
            Text size=history || r.kind!=L"폴더"?L"—":display_bytes(r.bytes);
            LVITEMW item{};
            item.mask=LVIF_TEXT;item.iItem=i;item.pszText=status.data();
            ListView_InsertItem(list,&item);
            ListView_SetItemText(list,i,1,r.kind.data());
            ListView_SetItemText(list,i,2,size.data());
            ListView_SetItemText(list,i,3,r.path.data());
            ListView_SetItemText(list,i,4,r.evidence.data());
            ++i;
        }
        SendMessageW(list,WM_SETREDRAW,TRUE,0);
        InvalidateRect(list,nullptr,TRUE);
        update(w);
        if (!error.empty()) {
            SetDlgItemTextW(w,summaryId,L"처리 실패 · 다시 검색하거나 격리 기록을 확인하세요.");
            show_text_details(w,appearance.theme,L"잔여물 처리 오류",error+L"\r\n이미 처리된 항목은 격리 기록에서 확인하세요.");
        }
    }
};
INT_PTR CALLBACK residue_proc(HWND w,UINT msg,WPARAM wp,LPARAM lp) {
    auto d=reinterpret_cast<ResidueDialog*>(GetWindowLongPtrW(w,DWLP_USER));
    if (msg==WM_INITDIALOG) {
        d=reinterpret_cast<ResidueDialog*>(lp);
        SetWindowLongPtrW(w,DWLP_USER,lp);
        d->appearance.apply(w,GetDpiForWindow(w));
        d->list=GetDlgItem(w,listId);
        (void)ui::style_list(d->appearance.core,d->list);
        for (int id:{IDOK,historyId,actionId,purgeId,detailsId,IDCANCEL})
            (void)ui::style_button(GetDlgItem(w,id),id==IDOK?ui::Button::primary:ui::Button::secondary);
        ListView_SetExtendedListViewStyle(d->list,LVS_EX_DOUBLEBUFFER|LVS_EX_FULLROWSELECT|LVS_EX_LABELTIP);
        int i=0;
        for (auto title:{L"상태",L"유형",L"크기",L"원래 위치",L"판단 근거"}) {
            LVCOLUMNW col{};col.mask=LVCF_TEXT;col.pszText=const_cast<LPWSTR>(title);
            ListView_InsertColumn(d->list,i++,&col);
        }
        SendDlgItemMessageW(w,nameId,EM_SETLIMITTEXT,240,0);
        SendDlgItemMessageW(w,nameId,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"비우면 자동 탐색 · 예: AdGuard"));
        d->layout(w);
        d->start(w);
        return TRUE;
    }
    if (!d) return FALSE;
    if (msg==WM_SIZE) {d->layout(w);return TRUE;}
    if (msg==WM_GETMINMAXINFO) {
        auto& c=d->appearance.core;
        reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize={c.px(620),c.px(320)};
        return TRUE;
    }
    if (msg==WM_DPICHANGED) {
        d->appearance.apply(w,HIWORD(wp));
        (void)ui::style_list(d->appearance.core,d->list);
        auto r=reinterpret_cast<RECT*>(lp);
        SetWindowPos(w,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);
        d->layout(w);
        return TRUE;
    }
    if (msg==residueReady) {
        d->worker.join();
        if (d->closing) EndDialog(w,0);
        else d->fill(w);
        return TRUE;
    }
    if (msg==WM_CLOSE || (msg==WM_COMMAND && LOWORD(wp)==IDCANCEL)) {
        if (d->worker.joinable()) d->closing=true;
        else EndDialog(w,0);
        return TRUE;
    }
    if (d->worker.joinable()) return FALSE;
    if (msg==WM_NOTIFY && reinterpret_cast<NMHDR*>(lp)->code==LVN_ITEMCHANGED) d->update(w);
    if (msg==WM_COMMAND) {
        const int id=LOWORD(wp);
        if (id==IDOK || id==historyId) {
            wchar_t buf[241]{};
            GetDlgItemTextW(w,nameId,buf,241);
            d->query=buf;
            d->history=id==historyId && !d->history;
            d->start(w);
            return TRUE;
        }
        if (id==detailsId || id==actionId || (d->history && id==purgeId)) {
            Text detail;
            std::vector<Text> ids;
            for (int i=-1;(i=ListView_GetNextItem(d->list,i,LVNI_SELECTED))>=0;) {
                auto& r=d->data.items[i];
                detail+=r.path+L"\r\n"+r.evidence+L"\r\n";
                if (!d->history && r.kind==L"폴더") detail+=std::to_wstring(r.files)+L"개 파일 · "+display_bytes(r.bytes)+L"\r\n";
                detail+=L"\r\n";
                if (r.eligible) ids.push_back(r.id);
                else if (id==actionId) return TRUE;
            }
            if (id==detailsId) {
                if (detail.empty()) detail=L"목록에서 항목을 선택하면 경로와 판단 근거를 확인할 수 있습니다.\r\n";
                for (auto& s:d->data.warnings) detail+=s+L"\r\n";
                show_text_details(w,d->appearance.theme,L"잔여물 상세 정보",detail);
            } else if (!ids.empty()) {
                Text prompt=id==purgeId?L"선택한 격리본을 영구 삭제할까요? 복원할 수 없으며 실패 시 일부만 삭제될 수 있습니다.":d->history?L"선택한 항목을 원래 위치로 복원할까요?":
                    L"선택한 항목을 격리할까요? 앱 설정과 로그인 데이터가 포함될 수 있습니다.\r\n격리 기록에서 복원할 수 있으며 디스크 공간은 유지됩니다.";
                prompt+=L"\r\n\r\n선택 "+std::to_wstring(ids.size())+L"건\r\n"+detail.substr(0,680);
                if (detail.size()>680) prompt+=L"…";
                if (MessageBoxW(w,prompt.c_str(),L"프로그램 잔여물 정리",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)==IDYES)
                    d->start(w,std::move(ids),id==purgeId);
            }
            return TRUE;
        }
    }
    return FALSE;
}
}
void show_residue_cleanup(HWND owner,ui::Theme theme) {
    ResidueDialog d(theme);
    DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(116),owner,residue_proc,reinterpret_cast<LPARAM>(&d));
}
