// Read only the installer database. Never execute a custom action for comparison.
using Rows=std::map<std::wstring,std::wstring>;
Rows records(Database& db,const wchar_t* table) {
    if(MsiDatabaseIsTablePersistentW(db.db,table)==MSICONDITION_NONE) return {};
    const auto sql=std::wstring(L"SELECT * FROM \x60")+table+L"\x60";
    PMSIHANDLE view;
    require(MsiDatabaseOpenViewW(db.db,sql.c_str(),&view)==ERROR_SUCCESS && MsiViewExecute(view,0)==ERROR_SUCCESS,"table");
    Rows rows;
    for(;;) {
        PMSIHANDLE row;
        const auto rc=MsiViewFetch(view,&row);
        if(rc==ERROR_NO_MORE_ITEMS) return rows;
        require(rc==ERROR_SUCCESS,"row");
        std::wstring id,text;
        for(unsigned i=1;i<=MsiRecordGetFieldCount(row);++i) {
            DWORD n{};
            wchar_t dummy{};
            const auto result=MsiRecordGetStringW(row,i,&dummy,&n);
            require(result==ERROR_SUCCESS || result==ERROR_MORE_DATA,"field");
            std::wstring value(++n,0);
            require(MsiRecordGetStringW(row,i,value.data(),&n)==ERROR_SUCCESS,"field");
            value.resize(n);
            if(i==1) id=value;
            else text+=value+L"\n";
        }
        rows[id]=text;
    }
}
Report compare(const Catalog& catalog,const Selection& local) {
    Report result;
    for(auto& [id,item]:local) {
        const auto& r=item.release;
        const auto& base=catalog.find(*r.app);
        if(item.conflict || version(r.number)<=version(base.number)) continue;
        auto bytes=Client{}.get(L"/"+wide(base.digest)+L".msi",base.bytes,0,{},true);
        verify(base,bytes);
        GUID guid{};
        wchar_t unique[40]{};
        require(SUCCEEDED(CoCreateGuid(&guid)) && StringFromGUID2(guid,unique,40),"temp");
        struct Temp {
            fs::path path;
            ~Temp(){std::error_code ec;fs::remove(path,ec);}
        } temp{fs::temp_directory_path()/(std::wstring(unique)+L".msi")};
        save(temp.path,bytes);
        Image locked(item.path),prior(temp.path);
        require(locked.digest()==r.digest && prior.digest()==base.digest,"changed");
        Database before(temp.path),after(item.path);
        before.validate(base);
        after.validate(r);
        auto files=[](Database& db) {
            auto list=records(db,L"File");
            for(const auto& [key,value]:records(db,L"MsiFileHash")) list[key]+=value;
            return list;
        };
        auto a=files(before),b=files(after);
        int added{},changed{},removed{};
        for(auto& [key,value]:a) {
            if(!b.contains(key)) ++removed;
            else if(b[key]!=value) ++changed;
        }
        for(auto& [key,value]:b) if(!a.contains(key)) ++added;
        result.rows.push_back({r.app->name,wide(r.number),wide(base.number),
            L"+"+std::to_wstring(added)+L"  −"+std::to_wstring(removed)+L"  Δ"+std::to_wstring(changed)});
        for(auto name:{L"ServiceInstall",L"ServiceControl",L"Wix4FirewallException",L"WixFirewallException",
                       L"CustomAction",L"Registry",L"Directory"}) {
            auto oldRows=records(before,name),newRows=records(after,name);
            if(oldRows!=newRows) result.rows.push_back({name,std::to_wstring(newRows.size()),std::to_wstring(oldRows.size()),L"설정 변경"});
        }
        result.rows.push_back({L"MSI 크기",std::to_wstring(r.bytes),std::to_wstring(base.bytes),L"바이트"});
    }
    result.message=result.rows.empty()?L"비교할 상위 버전이 없습니다.":L"MSI 파일 항목 기준 · 추가(+) / 삭제(−) / 메타데이터 변경(Δ)";
    result.ok=true;
    return result;
}
