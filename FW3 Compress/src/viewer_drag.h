#pragma once

namespace archive_drag {
namespace fs=std::filesystem;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Make;
template<class Interface>
using ComObject=Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,Interface>;

struct Staging {
    fs::path root;
    HANDLE lease=INVALID_HANDLE_VALUE;
    HANDLE previewJob=nullptr;
    ~Staging(){
        if(previewJob)CloseHandle(previewJob);
        if(lease!=INVALID_HANDLE_VALUE)CloseHandle(lease);
        if(!root.empty()){
            std::error_code ec;
            if(lease==INVALID_HANDLE_VALUE)fs::remove_all(root,ec);
            else clean_preview(root);
        }
    }
    static void clean_preview(const fs::path& path) {
        const DWORD attributes=GetFileAttributesW(path.c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES || !(attributes&FILE_ATTRIBUTE_DIRECTORY) ||
           (attributes&FILE_ATTRIBUTE_REPARSE_POINT))return;
        const auto marker=path/L".active";
        HANDLE guard=CreateFileW(marker.c_str(),GENERIC_WRITE|DELETE,FILE_SHARE_DELETE,nullptr,
            OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(guard==INVALID_HANDLE_VALUE)return;
        std::error_code error;
        fs::remove_all(path/L"files",error);
        if(!error)fs::remove(path/L"selection",error);
        if(!error)DeleteFileW(marker.c_str());
        CloseHandle(guard);
        if(!error)fs::remove(path,error);
    }
    HRESULT start(const std::wstring& archive,const std::vector<std::wstring>& selected,
                  HANDLE& worker,const fs::path* preview=nullptr) {
        GUID id{};wchar_t guid[40]{};
        if(FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id,guid,40))return E_FAIL;
        auto unique=(preview?*preview:fs::temp_directory_path())/(std::wstring(L"FW3-drag-")+guid);
        if(!CreateDirectoryW(unique.c_str(),nullptr))return HRESULT_FROM_WIN32(GetLastError());
        root=unique;
        if(preview) {
            previewJob=CreateJobObjectW(nullptr,nullptr);
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if(!previewJob || !SetInformationJobObject(previewJob,JobObjectExtendedLimitInformation,&limits,sizeof(limits)))
                return HRESULT_FROM_WIN32(GetLastError());
            lease=CreateFileW((root/L".active").c_str(),GENERIC_WRITE,0,nullptr,
                CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(lease==INVALID_HANDLE_VALUE)return HRESULT_FROM_WIN32(GetLastError());
        }
        const auto data=root/L"files",manifest=root/L"selection";
        if(!CreateDirectoryW(data.c_str(),nullptr))return HRESULT_FROM_WIN32(GetLastError());
        HANDLE selection=CreateFileW(manifest.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(selection==INVALID_HANDLE_VALUE)return HRESULT_FROM_WIN32(GetLastError());
        struct CloseSelection {HANDLE file;~CloseSelection(){if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);}} close{selection};
        if(!write_selection_manifest(selection,selected))return STG_E_WRITEFAULT;
        CloseHandle(selection);
        close.file=INVALID_HANDLE_VALUE;
        auto command=quote_argument(guiExe)+L" extract "+quote_argument(archive)+L" --output "+
            quote_argument(data.wstring())+L" --drag-selection "+quote_argument(manifest.wstring());
        PROCESS_INFORMATION pi{};
        if(!fw3::app::launch_process_command(guiExe,std::move(command),pi,0,{},previewJob))
            return HRESULT_FROM_WIN32(GetLastError());
        CloseHandle(pi.hThread);
        worker=pi.hProcess;
        return S_OK;
    }
    HRESULT prepare(const std::wstring& archive,const std::vector<std::wstring>& selected) {
        HANDLE worker=nullptr;
        const HRESULT started=start(archive,selected,worker);
        if(FAILED(started))return started;
        DWORD code=1;
        if(WaitForSingleObject(worker,INFINITE)==WAIT_OBJECT_0)GetExitCodeProcess(worker,&code);
        CloseHandle(worker);
        return code==0?S_OK:code==2?HRESULT_FROM_WIN32(ERROR_CANCELLED):E_FAIL;
    }
};

// Streams can outlive the drag loop (including shell-created clones).
class DragStream final:public ComObject<IStream> {
    std::shared_ptr<Staging> stage;
    ComPtr<IStream> inner; // Closed before the last staging reference is released.
public:
    DragStream(std::shared_ptr<Staging> owner,ComPtr<IStream> stream):stage(std::move(owner)),inner(std::move(stream)){}
    STDMETHOD(Read)(void* p,ULONG n,ULONG* actual)override{return inner->Read(p,n,actual);}
    STDMETHOD(Write)(const void*,ULONG,ULONG*)override{return STG_E_ACCESSDENIED;}
    STDMETHOD(Seek)(LARGE_INTEGER p,DWORD origin,ULARGE_INTEGER* actual)override{return inner->Seek(p,origin,actual);}
    STDMETHOD(SetSize)(ULARGE_INTEGER)override{return STG_E_ACCESSDENIED;}
    STDMETHOD(CopyTo)(IStream* to,ULARGE_INTEGER n,ULARGE_INTEGER* read,ULARGE_INTEGER* written)override{return inner->CopyTo(to,n,read,written);}
    STDMETHOD(Commit)(DWORD)override{return S_OK;}
    STDMETHOD(Revert)()override{return E_NOTIMPL;}
    STDMETHOD(LockRegion)(ULARGE_INTEGER,ULARGE_INTEGER,DWORD)override{return STG_E_INVALIDFUNCTION;}
    STDMETHOD(UnlockRegion)(ULARGE_INTEGER,ULARGE_INTEGER,DWORD)override{return STG_E_INVALIDFUNCTION;}
    STDMETHOD(Stat)(STATSTG* st,DWORD flags)override{return inner->Stat(st,flags);}
    STDMETHOD(Clone)(IStream** result)override {
        if(!result)return E_POINTER;*result=nullptr;
        ComPtr<IStream> copy;auto hr=inner->Clone(&copy);
        if(FAILED(hr))return hr;
        auto stream=Make<DragStream>(stage,copy);
        return stream?stream.CopyTo(result):E_OUTOFMEMORY;
    }
};

class DragData final:public ComObject<IDataObject> {
    struct Item {FILEDESCRIPTORW descriptor{};fs::path path;};
    std::wstring archive;
    std::vector<std::wstring> selected;
    std::vector<Item> items;
    std::shared_ptr<Staging> stage;
    HRESULT stageResult=E_PENDING;
    CLIPFORMAT names=static_cast<CLIPFORMAT>(RegisterClipboardFormatW(CFSTR_FILEDESCRIPTORW));
    CLIPFORMAT contents=static_cast<CLIPFORMAT>(RegisterClipboardFormatW(CFSTR_FILECONTENTS));
public:
    void select(const std::vector<int>& indices) {
        archive=archivePath;
        for(auto top:indices) {
            const auto root=checked_archive_path(std::wstring(rows.at(top).path));
            selected.push_back(root.generic_wstring());
            const auto parent=root.parent_path();
            std::vector<int> pending{top};
            while(!pending.empty()) {
                const auto& row=rows.at(pending.back());pending.pop_back();
                Item item;item.path=checked_archive_path(std::wstring(row.path));
                auto relative=item.path.lexically_relative(parent).wstring();
                if(relative.empty() || relative.size()>=MAX_PATH)throw std::length_error("Shell relative path too long");
                auto& fd=item.descriptor;
                wcscpy_s(fd.cFileName,relative.c_str());
                fd.dwFlags=FD_ATTRIBUTES|FD_PROGRESSUI|FD_UNICODE;
                fd.dwFileAttributes=row.directory?FILE_ATTRIBUTE_DIRECTORY:FILE_ATTRIBUTE_NORMAL;
                if(!row.directory){fd.dwFlags|=FD_FILESIZE;fd.nFileSizeLow=DWORD(row.size);fd.nFileSizeHigh=DWORD(row.size>>32);}
                items.push_back(std::move(item));
                const auto& children=row.children();
                const auto firstChild=pending.size();
                pending.insert(pending.end(),children.rbegin(),children.rend());
                if(!row.childrenSorted)
                    std::stable_sort(pending.rbegin(),pending.rend()-firstChild,
                        [](int a,int b){return childBefore(rows,a,b);});
            }
        }
    }
    STDMETHOD(QueryGetData)(FORMATETC* f)override {
        if(!f)return E_POINTER;
        if(f->dwAspect!=DVASPECT_CONTENT)return DV_E_DVASPECT;
        if(f->cfFormat==names)return (f->tymed&TYMED_HGLOBAL)?S_OK:DV_E_TYMED;
        if(f->cfFormat!=contents)return DV_E_FORMATETC;
        if(!(f->tymed&TYMED_ISTREAM))return DV_E_TYMED;
        return f->lindex>=-1 && (f->lindex==-1 || size_t(f->lindex)<items.size())?S_OK:DV_E_LINDEX;
    }
    STDMETHOD(GetData)(FORMATETC* f,STGMEDIUM* medium)override {
        if(!medium)return E_POINTER;*medium={};
        auto hr=QueryGetData(f);if(FAILED(hr))return hr;
        try {
            if(f->cfFormat==names) {
                auto memory=GlobalAlloc(GMEM_MOVEABLE,offsetof(FILEGROUPDESCRIPTORW,fgd)+items.size()*sizeof(FILEDESCRIPTORW));
                if(!memory)return E_OUTOFMEMORY;
                auto group=static_cast<FILEGROUPDESCRIPTORW*>(GlobalLock(memory));
                if(!group){GlobalFree(memory);return E_OUTOFMEMORY;}
                group->cItems=static_cast<UINT>(items.size());
                for(size_t i=0;i<items.size();i++)group->fgd[i]=items[i].descriptor;
                GlobalUnlock(memory);medium->tymed=TYMED_HGLOBAL;medium->hGlobal=memory;return S_OK;
            }
            if(f->lindex<0)return DV_E_LINDEX;
            const auto& item=items[f->lindex];
            if(item.descriptor.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) {
                medium->pstm=SHCreateMemStream(nullptr,0);
                if(!medium->pstm)return E_OUTOFMEMORY;
            }else{
                if(!stage){stage=std::make_shared<Staging>();stageResult=stage->prepare(archive,selected);}
                if(FAILED(stageResult))return stageResult;
                auto path=stage->root/L"files"/item.path;
                ComPtr<IStream> file;
                hr=SHCreateStreamOnFileEx(path.c_str(),STGM_READ|STGM_SHARE_DENY_WRITE,FILE_ATTRIBUTE_NORMAL,FALSE,nullptr,&file);
                if(FAILED(hr))return hr;
                auto stream=Make<DragStream>(stage,file);
                if(!stream)return E_OUTOFMEMORY;
                medium->pstm=stream.Detach();
            }
            medium->tymed=TYMED_ISTREAM;return S_OK;
        }catch(...){return E_FAIL;}
    }
    STDMETHOD(EnumFormatEtc)(DWORD direction,IEnumFORMATETC** result)override {
        if(direction!=DATADIR_GET)return E_NOTIMPL;
        FORMATETC formats[]={{names,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL},{contents,nullptr,DVASPECT_CONTENT,-1,TYMED_ISTREAM}};
        return SHCreateStdEnumFmtEtc(2,formats,result);
    }
    STDMETHOD(GetDataHere)(FORMATETC*,STGMEDIUM*)override{return E_NOTIMPL;}
    STDMETHOD(GetCanonicalFormatEtc)(FORMATETC*,FORMATETC* out)override{if(out)out->ptd=nullptr;return E_NOTIMPL;}
    STDMETHOD(SetData)(FORMATETC*,STGMEDIUM*,BOOL)override{return E_NOTIMPL;}
    STDMETHOD(DAdvise)(FORMATETC*,DWORD,IAdviseSink*,DWORD*)override{return OLE_E_ADVISENOTSUPPORTED;}
    STDMETHOD(DUnadvise)(DWORD)override{return OLE_E_ADVISENOTSUPPORTED;}
    STDMETHOD(EnumDAdvise)(IEnumSTATDATA**)override{return OLE_E_ADVISENOTSUPPORTED;}
};
}

static void beginArchiveDrag(HWND owner,const std::vector<int>& indices) {
    if(!loaded || extraction || indices.empty())return;
    try {
        auto data=Microsoft::WRL::Make<archive_drag::DragData>();
        if(!data)throw std::bad_alloc();
        data->select(indices);
        DWORD effect=0;
        const HRESULT hr=SHDoDragDrop(owner,data.Get(),nullptr,DROPEFFECT_COPY,&effect);
        if(FAILED(hr) && hr!=HRESULT_FROM_WIN32(ERROR_CANCELLED))throw std::runtime_error("Drop failed");
    }catch(const std::length_error&) {
        MessageBoxW(owner,L"선택한 폴더 내부 경로가 Windows 드래그 경로 한도를 넘습니다. ‘선택 항목 풀기’를 사용하세요.",L"FW3 Compress",MB_ICONINFORMATION);
    }catch(...) {
        MessageBoxW(owner,L"선택 항목을 드래그할 수 없습니다.",L"FW3 Compress",MB_ICONERROR);
    }
}
