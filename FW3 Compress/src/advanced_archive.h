#pragma once
#include "../vendor/7zip/CPP/Common/MyInitGuid.h"
#include "../vendor/7zip/CPP/7zip/Archive/IArchive.h"
#include "../vendor/7zip/CPP/7zip/IPassword.h"
#include "volumes.h"
#include <memory>
#include <wrl/client.h>
#pragma comment(lib,"oleaut32.lib")
#pragma comment(lib,"ole32.lib")

namespace advanced {
static fs::path helper(const wchar_t* name) {
    wchar_t path[32768];
    auto n=GetModuleFileNameW(nullptr,path,32768);
    if(!n || n>=32768) fail("Cannot locate archive engine");
    return fs::path(path).parent_path()/name;
}

struct Parts {
    volumes::Name name;
    vector<fs::path> paths;
    vector<uint64_t> ends;
    explicit Parts(const fs::path& input):name(volumes::parse(fs::absolute(input))) {
        if(!name.numbered && !name.classic && lower(name.base.extension().wstring())==L".zip") {
            for(unsigned width:{2u,3u}) {
                volumes::Name candidate{name.base,false,true,width};
                if(fs::exists(volumes::part(candidate,1))) {name=candidate;break;}
            }
        }
        if(name.numbered || name.classic) {
            // The minimum width is retained when a set crosses .999 or .z99.
            for(unsigned w=name.classic?2:3;w<name.width;w++) {
                auto candidate=name;candidate.width=w;
                if(fs::exists(volumes::part(candidate,1))) {name=candidate;break;}
            }
            for(unsigned i=1;;i++) {
                auto p=volumes::part(name,i);
                if(!fs::exists(p)) break;
                add(p);
                if(i==1000000) fail("Too many archive volumes");
            }
            if(paths.empty()) fail("First archive volume is missing");
            if(name.classic) add(name.base);
            if(find_if(paths.begin(),paths.end(),[&](const fs::path& p){return lower(p.wstring())==lower(fs::absolute(input).wstring());})==paths.end())
                fail("An earlier archive volume is missing");
        } else add(name.base);
    }
    void add(const fs::path& p) {
        if(!fs::is_regular_file(p)) throw PathError("Missing archive volume",L"분할 파일을 찾을 수 없습니다.",p);
        uint64_t prev=ends.empty()?0:ends.back(), size=fs::file_size(p);
        if(size>INT64_MAX-prev) fail("Archive too large");
        paths.push_back(p);ends.push_back(prev+size);
    }
};

#define FW3_REFCOUNT() \
    std::atomic<ULONG> refs{1}; \
    ULONG STDMETHODCALLTYPE AddRef() noexcept override{return ++refs;} \
    ULONG STDMETHODCALLTYPE Release() noexcept override{auto n=--refs;if(!n)delete this;return n;}
class Input final:public IInStream {
    vector<fs::path> paths;
    vector<uint64_t> ends;
    uint64_t pos=0;
    size_t active=SIZE_MAX;
    Handle handle;
public:
    Input(vector<fs::path> p,vector<uint64_t> e):paths(move(p)),ends(move(e)){}
    FW3_REFCOUNT()
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) noexcept override {
        *out=nullptr;
        if(id!=IID_IUnknown && id!=IID_IInStream && id!=IID_ISequentialInStream) return E_NOINTERFACE;
        *out=static_cast<IInStream*>(this);AddRef();return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Read(void* data,UInt32 size,UInt32* processed) noexcept override {
        if(processed)*processed=0;
        if(cancelled())return E_ABORT;
        if(!size || pos>=ends.back())return S_OK;
        size_t i=upper_bound(ends.begin(),ends.end(),pos)-ends.begin();
        if(active!=i) {
            if(handle.h!=INVALID_HANDLE_VALUE)CloseHandle(handle.h);
            handle.h=CreateFileW(paths[i].c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
            active=SIZE_MAX;
            if(handle.h==INVALID_HANDLE_VALUE)return HRESULT_FROM_WIN32(GetLastError());
            active=i;
        }
        LARGE_INTEGER offset;offset.QuadPart=pos-(i?ends[i-1]:0);
        DWORD got=0,amount=static_cast<DWORD>(min<uint64_t>(size,ends[i]-pos));
        if(!SetFilePointerEx(handle.h,offset,nullptr,FILE_BEGIN) || !ReadFile(handle.h,data,amount,&got,nullptr) || !got)return E_FAIL;
        pos+=got;if(processed)*processed=got;return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Seek(Int64 off,UInt32 origin,UInt64* result) noexcept override {
        if(origin>2)return E_INVALIDARG;
        uint64_t base=origin==0?0:origin==1?pos:ends.back();
        if((off<0 && uint64_t(-(off+1))+1>base) || (off>=0 && uint64_t(off)>INT64_MAX-base))return E_INVALIDARG;
        pos=base+off;if(result)*result=pos;return S_OK;
    }
};

struct UserCancelled {};
struct StdinPassword {
    wchar_t text[1024]{};
    bool valid=false;
    StdinPassword() {
        char input[4096]{};
        struct Clear {char (&bytes)[4096];~Clear(){SecureZeroMemory(bytes,sizeof(bytes));}} clear{input};
        if(!cin.getline(input,sizeof(input)))return;
        auto length=static_cast<size_t>(cin.gcount())-(cin.eof()?0:1);
        if(memchr(input,'\0',length))return;
        if(length && input[length-1]=='\r')--length;
        valid=!length || MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,input,static_cast<int>(length),
            text,static_cast<int>(size(text)-1))>0;
    }
    ~StdinPassword(){SecureZeroMemory(text,sizeof(text));}
};

struct Password {
    wchar_t text[1024]{};
    bool entered=false,aborted=false,interactive=true,fromStdin=false,requested=false,setting=false;
    ~Password(){SecureZeroMemory(text,sizeof(text));}
    void check_result() const {
        if(aborted)throw UserCancelled{};
        if(requested && !entered)fail("Cannot read a UTF-8 archive password from stdin");
    }
    struct Prompt {
        Password& password;
        ui::DialogAppearance appearance{compress_ui::saved_theme()};
    };
    static INT_PTR CALLBACK dialog(HWND w,UINT m,WPARAM a,LPARAM b) {
        if(m==WM_INITDIALOG) {
            SetWindowLongPtrW(w,DWLP_USER,b);
            auto& prompt=*reinterpret_cast<Prompt*>(b);
            prompt.appearance.apply(w,GetDpiForWindow(w));
            SendDlgItemMessageW(w,501,EM_SETLIMITTEXT,1023,0);
            if(prompt.password.setting)SendDlgItemMessageW(w,502,EM_SETLIMITTEXT,1023,0);
            return TRUE;
        }
        auto* prompt=reinterpret_cast<Prompt*>(GetWindowLongPtrW(w,DWLP_USER));
        if(m==WM_COMMAND && LOWORD(a)==IDOK) {
            GetDlgItemTextW(w,501,prompt->password.text,1024);
            if(prompt->password.setting) {
                wchar_t confirm[1024]{};
                GetDlgItemTextW(w,502,confirm,1024);
                const bool matches=prompt->password.text[0] && wcscmp(prompt->password.text,confirm)==0;
                SecureZeroMemory(confirm,sizeof(confirm));
                if(!matches){SetDlgItemTextW(w,503,L"비밀번호를 입력하고 두 칸을 일치시켜 주세요.");return TRUE;}
            }
            EndDialog(w,IDOK);return TRUE;
        }
        if(m==WM_CLOSE || (m==WM_COMMAND && LOWORD(a)==IDCANCEL)){EndDialog(w,IDCANCEL);return TRUE;}
        if(prompt) compress_ui::apply_dialog_dpi(prompt->appearance,w,m,a);
        return FALSE;
    }
    HRESULT get(BSTR* value) {
        *value=nullptr;
        requested=true;
        if(!entered) {
            if(fromStdin) {
                static const StdinPassword shared;
                if(!shared.valid)return E_FAIL;
                memcpy(text,shared.text,sizeof(text));
            }else {
                if(!interactive){aborted=true;return E_ABORT;}
                compress_ui::DialogDpi dpi;
                Prompt prompt{*this};
                if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(setting?501:500),nullptr,dialog,reinterpret_cast<LPARAM>(&prompt))!=IDOK) {
                    aborted=true;if(progress)InterlockedExchange(&progress->cancelled,1);return E_ABORT;
                }
            }
            entered=true;
        }
        *value=SysAllocString(text);return *value?S_OK:E_OUTOFMEMORY;
    }
};

class Open final:public IArchiveOpenCallback,public IArchiveOpenVolumeCallback,public ICryptoGetTextPassword {
    Parts& parts;
    Password& password;
public:
    Open(Parts& p,Password& pw):parts(p),password(pw){}
    FW3_REFCOUNT()
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) noexcept override {
        *out=nullptr;
        if(id==IID_IUnknown || id==IID_IArchiveOpenCallback)*out=static_cast<IArchiveOpenCallback*>(this);
        else if(id==IID_IArchiveOpenVolumeCallback)*out=static_cast<IArchiveOpenVolumeCallback*>(this);
        else if(id==IID_ICryptoGetTextPassword)*out=static_cast<ICryptoGetTextPassword*>(this);
        else return E_NOINTERFACE;
        AddRef();return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetTotal(const UInt64*,const UInt64*) noexcept override{return cancelled()?E_ABORT:S_OK;}
    HRESULT STDMETHODCALLTYPE SetCompleted(const UInt64*,const UInt64*) noexcept override{return cancelled()?E_ABORT:S_OK;}
    HRESULT STDMETHODCALLTYPE CryptoGetTextPassword(BSTR* out) noexcept override{return password.get(out);}
    HRESULT STDMETHODCALLTYPE GetProperty(PROPID id,PROPVARIANT* v) noexcept override {
        PropVariantInit(v);
        try{if(id==kpidName){v->vt=VT_BSTR;v->bstrVal=SysAllocString(parts.name.base.filename().c_str());if(!v->bstrVal)return E_OUTOFMEMORY;}}
        catch(...){return E_FAIL;}return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetStream(const wchar_t* name,IInStream** out) noexcept override {
        *out=nullptr;

        try {
            fs::path req(name);
            if(req.has_parent_path() || req.has_root_name() || req.filename()!=req)return S_FALSE;
            if(lower(parts.name.base.extension().wstring())==L".rar") {
                auto first=lower(parts.name.base.stem().wstring());
                auto next=lower(req.stem().wstring()),ext=lower(req.extension().wstring());
                const auto marker=first.rfind(L".part");
                bool numbered=marker!=wstring::npos && volumes::digits(first.substr(marker+5)) &&
                    ext==L".rar" && next.compare(0,marker+5,first,0,marker+5)==0 &&
                    volumes::digits(next.substr(marker+5));
                bool classic=next==first && ext.size()==4 && ext[1]>=L'r' && ext[1]<=L'z' &&
                    volumes::digits(ext.substr(2));
                if(!numbered && !classic)return S_FALSE;
                auto part=parts.name.base.parent_path()/req;
                DWORD attr=GetFileAttributesW(part.c_str());
                if(attr==INVALID_FILE_ATTRIBUTES || attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))return S_FALSE;
                if(find(parts.paths.begin(),parts.paths.end(),part)==parts.paths.end())parts.add(part);
                *out=new Input({part},{fs::file_size(part)});return S_OK;
            }
            if(!parts.name.classic)return S_FALSE;
            auto n=volumes::parse(req);
            if(lower(n.base.wstring())!=lower(parts.name.base.filename().wstring()))return S_FALSE;
            size_t idx=parts.paths.size()-1;
            if(n.classic) {
                auto number=stoul(req.extension().wstring().substr(2));
                if(!number || number>=parts.paths.size())return S_FALSE;
                idx=number-1;
            }
            *out=new Input({parts.paths[idx]},{parts.ends[idx]-(idx?parts.ends[idx-1]:0)});
            return S_OK;
        }catch(...){return E_FAIL;}
    }
};

struct Module {
    HMODULE dll;
    Module():dll(LoadLibraryExW(helper(L"7z.dll").c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        if(!dll)fail("Cannot load 7z.dll");
    }
    void create(BYTE handler,REFIID iid,void** result) {
        GUID format={0x23170f69,0x40c1,0x278a,{0x10,0,0,1,0x10,handler,0,0}};
        using Factory=HRESULT(WINAPI*)(const GUID*,const GUID*,void**);
        auto factory=reinterpret_cast<Factory>(GetProcAddress(dll,"CreateObject"));
        if(!factory || factory(&format,&iid,result)!=S_OK)fail("Archive handler unavailable");
    }
    ~Module(){FreeLibrary(dll);}
};

struct Reader {
    Parts parts;
    Module module;
    Password password;
    Microsoft::WRL::ComPtr<IInArchive> arc;
    vector<ListingRow> rows;
    Reader(const fs::path& path,bool interactive=true,bool passwordFromStdin=false):parts(path) {
        password.interactive=interactive;
        password.fromStdin=passwordFromStdin;
        auto ext=lower(parts.name.base.extension().wstring());
        BYTE handler=ext==L".7z"?7:1;
        if(ext==L".rar") {
            unsigned char sig[8]{};
            ifstream input(parts.name.base,ios::binary);
            input.read(reinterpret_cast<char*>(sig),sizeof(sig));
            if(input.gcount()!=8 || memcmp(sig,"Rar!\x1a\x07",6) ||
               (sig[6]!=0 && (sig[6]!=1 || sig[7]!=0)))fail("Invalid RAR signature");
            handler=sig[6]?0xcc:3;
        }
        module.create(handler,IID_IInArchive,reinterpret_cast<void**>(arc.GetAddressOf()));
        Microsoft::WRL::ComPtr<IInStream> stream;
        if(parts.name.classic)stream.Attach(new Input({parts.name.base},{fs::file_size(parts.name.base)}));
        else stream.Attach(new Input(parts.paths,parts.ends));
        Microsoft::WRL::ComPtr<IArchiveOpenCallback> callback;callback.Attach(new Open(parts,password));
        if(arc->Open(stream.Get(),nullptr,callback.Get())!=S_OK) {
            password.check_result();
            throw PathError("Cannot open archive",password.entered?L"비밀번호가 틀렸거나 파일이 손상되었습니다.":L"압축 파일을 열 수 없습니다. 분할 파일이 모두 있는지 확인하세요.",path);
        }
        Value flags;
        if(arc->GetArchiveProperty(kpidErrorFlags,&flags)!=S_OK || (flags.vt==VT_UI4 && flags.ulVal))
            throw PathError("Incomplete archive",L"분할 파일이 누락되었거나 압축 파일이 손상되었습니다.",path);
        UInt32 count=0;
        if(arc->GetNumberOfItems(&count)!=S_OK || count>1000000)fail("Invalid entry count");
        rows.reserve(count);
        for(UInt32 i=0;i<count;i++) {
            if(cancelled())fail("Cancelled");
            auto name=prop(i,kpidPath);
            if(name.vt!=VT_BSTR || !name.bstrVal || SysStringLen(name.bstrVal)!=wcslen(name.bstrVal))fail("Invalid archive path");
            auto date=prop(i,kpidMTime);
            const auto ticks=date.vt==VT_FILETIME?file_ticks(date.filetime):0;
            auto dir=prop(i,kpidIsDir);
            rows.push_back({name.bstrVal,number(i,kpidSize,0),dir.vt==VT_BOOL && dir.boolVal!=0,number(i,kpidPackSize,UINT64_MAX),ticks?unix_seconds(ticks):0,ticks});
        }
    }
    struct Value:PROPVARIANT {
        Value(){PropVariantInit(this);}
        Value(const Value&)=delete;
        Value(Value&& other) noexcept{*static_cast<PROPVARIANT*>(this)=other;PropVariantInit(&other);}
        ~Value(){PropVariantClear(this);}
    };
    Value prop(UInt32 index,PROPID id) {
        Value p;if(arc->GetProperty(index,id,&p)!=S_OK)fail("Cannot read archive metadata");return p;
    }
    uint64_t number(UInt32 i,PROPID id,uint64_t fallback) {
        auto v=prop(i,id);return v.vt==VT_UI8?v.uhVal.QuadPart:v.vt==VT_UI4?v.ulVal:fallback;
    }
};

struct Destination {
    fs::path path;
    bool overwrite=false;
};

class Output final:public ISequentialOutStream {
    HANDLE file;
    const fs::path& destination;
    uint64_t remaining;
    bool* equal;
public:
    Output(HANDLE f,const fs::path& dest,uint64_t size,bool* comparing=nullptr):file(f),destination(dest),remaining(size),equal(comparing){}
    FW3_REFCOUNT()
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) noexcept override {
        *out=nullptr;if(id!=IID_IUnknown && id!=IID_ISequentialOutStream)return E_NOINTERFACE;
        *out=static_cast<ISequentialOutStream*>(this);AddRef();return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Write(const void* data,UInt32 size,UInt32* processed) noexcept override {
        if(processed)*processed=0;
        if(cancelled())return E_ABORT;
        if(size>remaining)return E_FAIL;
        if(equal) {
            char buffer[32768];
            for(size_t i=0;*equal && i<size;) {
                DWORD take=static_cast<DWORD>(min<size_t>(size-i,sizeof(buffer))),got=0;
                *equal=ReadFile(file,buffer,take,&got,nullptr) && got==take && !memcmp(buffer,(const char*)data+i,take);
                i+=take;
            }
            remaining-=size;if(processed)*processed=size;return S_OK;
        }
        if(!write_output(file,data,size,&destination))return E_FAIL;
        remaining-=size;if(processed)*processed=size;advance(size);return S_OK;
    }
};

class Extract final:public IArchiveExtractCallback,public ICryptoGetTextPassword {
    Reader& reader;
    vector<Destination>& targets;
    UInt32 index=0;
    Handle handle;
    unique_ptr<TemporaryOutput> temp;
    bool testing;
public:
    bool compareOnly=false,equal=false;
    vector<unsigned char>* identical=nullptr;
    int failure=0;
    Extract(Reader& r,vector<Destination>& t,bool test=false):reader(r),targets(t),testing(test){}
    FW3_REFCOUNT()
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) noexcept override {
        *out=nullptr;
        if(id==IID_IUnknown || id==IID_IArchiveExtractCallback || id==IID_IProgress)*out=static_cast<IArchiveExtractCallback*>(this);
        else if(id==IID_ICryptoGetTextPassword)*out=static_cast<ICryptoGetTextPassword*>(this);
        else return E_NOINTERFACE;
        AddRef();return S_OK;
    }
    HRESULT STDMETHODCALLTYPE CryptoGetTextPassword(BSTR* out) noexcept override{return reader.password.get(out);}
    HRESULT STDMETHODCALLTYPE SetTotal(UInt64 total) noexcept override{if(testing)set_total(total);return cancelled()?E_ABORT:S_OK;}
    HRESULT STDMETHODCALLTYPE SetCompleted(const UInt64* done) noexcept override{
        if(testing && progress && done)InterlockedExchange64(&progress->done,static_cast<LONG64>(min<uint64_t>(*done,LLONG_MAX)));
        return cancelled()?E_ABORT:S_OK;
    }
    HRESULT STDMETHODCALLTYPE PrepareOperation(Int32) noexcept override{return cancelled()?E_ABORT:S_OK;}
    HRESULT STDMETHODCALLTYPE GetStream(UInt32 i,ISequentialOutStream** out,Int32 mode) noexcept override {
        *out=nullptr;
        if(cancelled())return E_ABORT;
        if(testing){index=i;return S_OK;}
        if(i>=targets.size())return E_FAIL;
        index=i;equal=false;
        if(mode!=NArchive::NExtract::NAskMode::kExtract || targets[i].path.empty())return S_OK;
        try {
            if(compareOnly) {
                handle.h=CreateFileW(targets[i].path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
                equal=handle.h!=INVALID_HANDLE_VALUE;
                *out=new Output(handle.h,targets[i].path,reader.rows[i].size,&equal);return S_OK;
            }
            temp=make_unique<TemporaryOutput>(targets[i].path,&handle);
            *out=new Output(handle.h,targets[i].path,reader.rows[i].size);return S_OK;
        }catch(...){return E_FAIL;}
    }
    HRESULT STDMETHODCALLTYPE SetOperationResult(Int32 result) noexcept override {
        failure=result;
        if(result!=NArchive::NExtract::NOperationResult::kOK)return E_FAIL;
        if(cancelled())return E_ABORT;
        if(compareOnly && handle.h!=INVALID_HANDLE_VALUE) {
            (*identical)[index]=equal;
            CloseHandle(handle.h);handle.h=INVALID_HANDLE_VALUE;
        }
        if(temp)try {
            LARGE_INTEGER size{};
            if(!GetFileSizeEx(handle.h,&size) || uint64_t(size.QuadPart)!=reader.rows[index].size)return E_FAIL;
            restore_modified(handle.h,reader.rows[index].modifiedTicks);
            verify_preview_target(targets[index].path);
            temp->commit(targets[index].path,targets[index].overwrite);
            temp.reset();
        }catch(...){return E_FAIL;}
        return S_OK;
    }
    UInt32 failed_index() const noexcept {return index;}
};
#include "seven_writer.h"
#undef FW3_REFCOUNT

static size_t verify(const fs::path& path,bool passwordFromStdin) try {
    Reader reader(path,progress!=nullptr,passwordFromStdin);
    if(reader.rows.empty())return 0;
    vector<Destination> noOutputs;
    Microsoft::WRL::ComPtr<Extract> callback;
    callback.Attach(new Extract(reader,noOutputs,true));
    set_phase(OperationPhase::processing);
    const auto result=reader.arc->Extract(nullptr,UInt32(-1),1,callback.Get());
    reader.password.check_result();
    if(cancelled())fail("Cancelled");
    if(result!=S_OK || callback->failure) {
        const auto index=callback->failed_index();
        const auto item=index<reader.rows.size()?fs::path(reader.rows[index].name):path;
        throw PathError("Archive integrity check failed",L"압축 데이터가 손상되었거나 비밀번호가 틀렸습니다.",item);
    }
    return reader.rows.size();
}catch(const UserCancelled&) {
    if(progress)throw;
    fail("Archive password required; use --password-stdin for CLI verification");
}

static void unpack(Reader& reader,fs::path output,ExtractionSources& sources,bool aggregate) {
    const auto& base=reader.parts.name.base;
    for(const auto& part:reader.parts.paths)sources.add(part);
    if(output.empty())output=base.parent_path();
    output=fs::absolute(output);
    vector<fs::path> paths;
    PathNames names,roots;
    bool rootFile=false;
    for(UInt32 i=0;i<reader.rows.size();++i) {
        const auto& row=reader.rows[i];
        auto path=checked_archive_path(row.name);
        if(!names.insert(path.generic_wstring()).second)fail("Duplicate archive path");
        auto root=path.begin();roots.insert(root->wstring());
        if(++root==path.end() && !row.directory)rootFile=true;
        auto mode=(reader.number(i,kpidPosixAttrib,0)>>12)&15;
        if((mode && mode!=4 && mode!=8) || (reader.number(i,kpidAttrib,0)&FILE_ATTRIBUTE_REPARSE_POINT)
            || reader.prop(i,kpidSymLink).vt!=VT_EMPTY || reader.prop(i,kpidHardLink).vt!=VT_EMPTY)
            fail("Archive links and special files are unsupported");
        paths.push_back(move(path));
    }
    output=extraction_root(output,base,rootFile,roots);
    ExtractionDirectories directories;
    map<fs::path,uint64_t> directoryTimes;
    vector<Destination> targets(paths.size());
    vector<UInt32> indices;
    vector<unsigned char> identical(paths.size());
    if(previewChanges) {
        PreviewDirectories destinations;
        vector<PreviewItem> planned;
        vector<pair<size_t,UInt32>> existing;
        vector<UInt32> compare;
        map<fs::path,PreviewStamp> parts;
        for(const auto& part:reader.parts.paths) {
            const auto [state,stamp]=preview_destination(part);
            if(state!=PreviewState::replaced)fail("Cannot inspect archive volume");
            parts.emplace(part,stamp);
        }
        for(UInt32 i=0;i<paths.size();++i) {
            if(cancelled())fail("Cancelled");
            if(reader.rows[i].directory || !included(paths[i]))continue;
            auto dest=output/paths[i];
            auto [state,stamp]=destinations.destination(dest);
            if(state==PreviewState::replaced && sources.contains(stamp))state=PreviewState::blocked;
            if(state==PreviewState::replaced && stamp.size==reader.rows[i].size) {
                targets[i]={dest,false};
                existing.emplace_back(planned.size(),i);
                compare.push_back(i);
            }
            planned.push_back({paths[i],state,stamp});
        }
        if(!compare.empty()) {
            Microsoft::WRL::ComPtr<Extract> check;check.Attach(new Extract(reader,targets));
            check->compareOnly=true;check->identical=&identical;
            const auto hr=reader.arc->Extract(compare.data(),static_cast<UInt32>(compare.size()),0,check.Get());
            reader.password.check_result();
            if(hr!=S_OK || check->failure)fail("Cannot compare archive members");
        }
        for(const auto& [index,member]:existing) {
            if(identical[member])planned[index].state=PreviewState::identical;
            targets[member]={};
        }
        for(const auto& part:reader.parts.paths)if(!parts.contains(part)) {
            sources.add(part);
            const auto [state,stamp]=preview_destination(part);
            if(state!=PreviewState::replaced)fail("Cannot inspect archive volume");
            parts.emplace(part,stamp);
        }
        if(!apply_extraction_preview(output,planned))return;
        for(const auto& part:reader.parts.paths) {
            const auto [state,stamp]=preview_destination(part);
            const auto found=parts.find(part);
            if(state!=PreviewState::replaced || found==parts.end() || found->second!=stamp)
                fail("Archive changed after preview");
        }
    }
    directories.ensure(output);
    if(changedOnly) {
        vector<UInt32> compare;
        for(UInt32 i=0;i<paths.size();++i) {
            const auto& row=reader.rows[i];if(row.directory || !included(paths[i]))continue;
            auto dest=output/paths[i];
            directories.ensure(dest.parent_path());
            DWORD attr=GetFileAttributesW(dest.c_str());
            if(attr==INVALID_FILE_ATTRIBUTES || attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))continue;
            if(fs::file_size(dest)==row.size){targets[i]={dest,false};compare.push_back(i);}
        }
        if(!compare.empty()) {
            Microsoft::WRL::ComPtr<Extract> check;check.Attach(new Extract(reader,targets));
            check->compareOnly=true;check->identical=&identical;
            auto hr=reader.arc->Extract(compare.data(),static_cast<UInt32>(compare.size()),0,check.Get());
            reader.password.check_result();
            if(hr!=S_OK || check->failure)fail("Cannot compare archive members");
            for(auto i:compare)targets[i]={};
        }
    }
    for(const auto& part:reader.parts.paths)sources.add(part);
    uint64_t total=0;
    size_t same=0,different=0;fs::path firstTarget;
    for(UInt32 i=0;i<paths.size();++i) {
        if(cancelled())fail("Cancelled");
        const auto& row=reader.rows[i];
        if(!included(paths[i])) {if(aggregate)advance(row.size);continue;}
        auto dest=output/paths[i];
        if(row.directory) {
            directories.ensure(dest);
            if(row.modifiedTicks && !changedOnly)directoryTimes.emplace(dest,row.modifiedTicks);
            if(firstTarget.empty())firstTarget=dest;
            continue;
        }
        directories.ensure(dest.parent_path());
        bool overwrite=false;
        const DWORD attributes=GetFileAttributesW(dest.c_str());
        if(attributes!=INVALID_FILE_ATTRIBUTES) {
            if(attributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))fail("Unsafe output conflict");
            if(sources.contains(dest))fail("Cannot overwrite a source archive");
            if(identical[i]){++same;if(aggregate)advance(row.size);continue;}
            overwrite=changedOnly || choose_overwrite(dest.wstring(),true);
            if(changedOnly)++different;
            if(!overwrite){if(aggregate)advance(row.size);continue;}
        }
        if(UINT64_MAX-total<row.size)fail("Archive size overflow");
        total+=row.size;
        indices.push_back(i);
        targets[i]={dest,overwrite};
    }
    if(changedOnly) {
        const auto summary=change_summary(indices.size()-different,different,same);
        indices.erase(remove_if(indices.begin(),indices.end(),[&](UInt32 i) {
            if(!targets[i].overwrite || choose_overwrite(summary+targets[i].path.wstring(),true))return false;
            targets[i]={};total-=reader.rows[i].size;if(aggregate)advance(reader.rows[i].size);return true;
        }),indices.end());
    }
    if(!aggregate)set_total(total);
    set_phase(OperationPhase::processing);
    if(!indices.empty()) {
        Microsoft::WRL::ComPtr<Extract> callback;callback.Attach(new Extract(reader,targets));
        auto hr=reader.arc->Extract(indices.data(),static_cast<UInt32>(indices.size()),0,callback.Get());
        reader.password.check_result();
        if(cancelled())fail("Cancelled");
        if(hr!=S_OK || callback->failure)throw PathError("Extraction failed",
            reader.password.entered?L"압축을 풀지 못했습니다. 비밀번호와 파일 상태를 확인하세요.":L"압축을 풀지 못했습니다. 분할 파일의 누락 또는 손상 여부를 확인하세요.",base);
    }
    if(!aggregate)set_phase(OperationPhase::finalizing);
    restore_directory_times(directoryTimes);
    if(includePaths.size()==1 && fs::is_directory(output/fs::path(*includePaths.begin())))results.emplace_back(output/fs::path(*includePaths.begin()),true);
    else if(indices.size()==1)results.emplace_back(targets[indices.front()].path,false);
    else if(!indices.empty() || !firstTarget.empty() || paths.empty())
        results.emplace_back(!rootFile && roots.size()==1?output/fs::path(*roots.begin()):output,true);
    wcout<<L"Extracted to: "<<output.wstring()<<L"\n";
}

static bool needed(const fs::path& p) {
    auto n=volumes::parse(p);
    const auto ext=lower(p.extension().wstring());
    if(n.classic || n.numbered || ext==L".7z" || ext==L".rar")return true;
    if(lower(p.extension().wstring())==L".zip")
        for(unsigned width:{2u,3u}) if(fs::exists(volumes::part({p,false,true,width},1)))return true;
    return false;
}
} // namespace advanced
