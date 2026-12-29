#define NOMINMAX
#include <windows.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <shellapi.h>
#include <new>
#include <string>
#include <atomic>
#include <algorithm>
#include <vector>
#include "volumes.h"
#include <ocidl.h>

// {E19EC7A7-A99C-45F9-989B-61EC58D86AD3}
static const CLSID CLSID_FW3 = {0xe19ec7a7,0xa99c,0x45f9,{0x98,0x9b,0x61,0xec,0x58,0xd8,0x6a,0xd3}};
static std::atomic<long> objects{0};
static HRESULT string_out(const wchar_t* s, PWSTR* out){return SHStrDupW(s,out);}
static HRESULT selected(IShellItemArray* items,std::vector<std::wstring>& paths){if(!items)return E_INVALIDARG;DWORD n=0;if(FAILED(items->GetCount(&n))||n==0)return E_INVALIDARG;for(DWORD i=0;i<n;i++){IShellItem* item=nullptr;HRESULT hr=items->GetItemAt(i,&item);if(FAILED(hr))return hr;PWSTR text=nullptr;hr=item->GetDisplayName(SIGDN_FILESYSPATH,&text);item->Release();if(FAILED(hr))return hr;paths.emplace_back(text);CoTaskMemFree(text);}return S_OK;}
#include "command_line.h"
static std::wstring executable(){wchar_t buf[32768];DWORD bytes=sizeof(buf);if(RegGetValueW(HKEY_CURRENT_USER,L"Software\\FW3Compress",L"InstallDir",RRF_RT_REG_SZ,nullptr,buf,&bytes)!=ERROR_SUCCESS)return {};return std::wstring(buf)+L"\\FW3Compress.exe";}
class Command;
class CommandEnum final: public IEnumExplorerCommand {
 std::atomic<ULONG> refs{1};ULONG pos=0;
 public: CommandEnum(){++objects;} ~CommandEnum(){--objects;}
 HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** p) override {if(!p)return E_POINTER;*p=nullptr;if(id==IID_IUnknown||id==IID_IEnumExplorerCommand){*p=static_cast<IEnumExplorerCommand*>(this);AddRef();return S_OK;}return E_NOINTERFACE;}
 ULONG STDMETHODCALLTYPE AddRef() override{return ++refs;} ULONG STDMETHODCALLTYPE Release() override{auto n=--refs;if(!n)delete this;return n;}
 HRESULT STDMETHODCALLTYPE Next(ULONG count,IExplorerCommand** out,ULONG* fetched) override;
 HRESULT STDMETHODCALLTYPE Skip(ULONG n) override{ULONG remaining=3-pos;pos+=std::min(n,remaining);return n<=remaining?S_OK:S_FALSE;}
 HRESULT STDMETHODCALLTYPE Reset() override{pos=0;return S_OK;}
 HRESULT STDMETHODCALLTYPE Clone(IEnumExplorerCommand** out) override{if(!out)return E_POINTER;auto p=new(std::nothrow) CommandEnum;if(!p)return E_OUTOFMEMORY;p->pos=pos;*out=p;return S_OK;}
};
class Command final: public IExplorerCommand, public IObjectWithSite {
 std::atomic<ULONG> refs{1};int kind;IUnknown* site=nullptr;
 public: explicit Command(int k):kind(k){++objects;} ~Command(){if(site)site->Release();--objects;}
 HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** p) override{if(!p)return E_POINTER;*p=nullptr;if(id==IID_IUnknown||id==IID_IExplorerCommand)*p=static_cast<IExplorerCommand*>(this);else if(id==IID_IObjectWithSite)*p=static_cast<IObjectWithSite*>(this);else return E_NOINTERFACE;AddRef();return S_OK;}
 HRESULT STDMETHODCALLTYPE SetSite(IUnknown* value) override{if(value)value->AddRef();if(site)site->Release();site=value;return S_OK;}
 HRESULT STDMETHODCALLTYPE GetSite(REFIID id,void** p) override{if(!p)return E_POINTER;*p=nullptr;return site?site->QueryInterface(id,p):E_FAIL;}
 ULONG STDMETHODCALLTYPE AddRef() override{return ++refs;} ULONG STDMETHODCALLTYPE Release() override{auto n=--refs;if(!n)delete this;return n;}
 HRESULT STDMETHODCALLTYPE GetTitle(IShellItemArray*,PWSTR* s) override{return string_out(kind==0?L"FW3 Compress":kind==1?L"압축하기":kind==3?L"FW3 AST로 압축하기":L"압축풀기",s);}
 HRESULT STDMETHODCALLTYPE GetIcon(IShellItemArray*,PWSTR* s) override{auto path=executable();if(path.empty()){*s=nullptr;return E_NOTIMPL;}auto slash=path.find_last_of(L"\\/");path=path.substr(0,slash+1)+L"zip.ico";return string_out(path.c_str(),s);}
 HRESULT STDMETHODCALLTYPE GetToolTip(IShellItemArray*,PWSTR* s) override{*s=nullptr;return E_NOTIMPL;}
 HRESULT STDMETHODCALLTYPE GetCanonicalName(GUID* g) override{if(!g)return E_POINTER;*g=CLSID_FW3;if(kind)g->Data1+=(unsigned long)kind;return S_OK;}
 HRESULT STDMETHODCALLTYPE GetState(IShellItemArray* items,BOOL,EXPCMDSTATE* state) override{if(!items){*state=ECS_ENABLED;return S_OK;}std::vector<std::wstring> paths;if(FAILED(selected(items,paths))){*state=ECS_HIDDEN;return S_OK;}bool allZip=true;if(kind==2)for(auto& p:paths){DWORD a=GetFileAttributesW(p.c_str());if(!volumes::supported(p)||a==INVALID_FILE_ATTRIBUTES||(a&FILE_ATTRIBUTE_DIRECTORY)){allZip=false;break;}}*state=(kind==2&&!allZip)?ECS_HIDDEN:ECS_ENABLED;return S_OK;}
 HRESULT STDMETHODCALLTYPE Invoke(IShellItemArray* items,IBindCtx*) override{if(kind==0)return E_NOTIMPL;std::vector<std::wstring> paths;if(FAILED(selected(items,paths)))return E_INVALIDARG;auto exe=executable();if(exe.empty())return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);auto command=quote_argument(exe)+L" "+(kind==1?L"compress":kind==3?L"compress-ast":L"extract");for(auto& path:paths)command+=L" "+quote_argument(path);if(command.size()>=32700)return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};if(!CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi))return HRESULT_FROM_WIN32(GetLastError());CloseHandle(pi.hThread);CloseHandle(pi.hProcess);return S_OK;}
 HRESULT STDMETHODCALLTYPE GetFlags(EXPCMDFLAGS* f) override{*f=kind==0?ECF_HASSUBCOMMANDS:ECF_DEFAULT;return S_OK;}
 HRESULT STDMETHODCALLTYPE EnumSubCommands(IEnumExplorerCommand** p) override{if(!p)return E_POINTER;*p=nullptr;if(kind!=0)return E_NOTIMPL;*p=new(std::nothrow) CommandEnum;return *p?S_OK:E_OUTOFMEMORY;}
};
HRESULT CommandEnum::Next(ULONG count,IExplorerCommand** out,ULONG* fetched){if(!out||(!fetched&&count!=1))return E_POINTER;ULONG n=0;while(n<count&&pos<3){auto p=new(std::nothrow) Command((int)++pos);if(!p)return E_OUTOFMEMORY;out[n++]=p;}if(fetched)*fetched=n;return n==count?S_OK:S_FALSE;}
class Factory final: public IClassFactory{std::atomic<ULONG> refs{1};public:Factory(){++objects;}~Factory(){--objects;}HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** p) override{if(!p)return E_POINTER;*p=nullptr;if(id==IID_IUnknown||id==IID_IClassFactory){*p=static_cast<IClassFactory*>(this);AddRef();return S_OK;}return E_NOINTERFACE;}ULONG STDMETHODCALLTYPE AddRef()override{return ++refs;}ULONG STDMETHODCALLTYPE Release()override{auto n=--refs;if(!n)delete this;return n;}HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer,REFIID id,void** p)override{if(outer)return CLASS_E_NOAGGREGATION;auto c=new(std::nothrow) Command(0);if(!c)return E_OUTOFMEMORY;auto hr=c->QueryInterface(id,p);c->Release();return hr;}HRESULT STDMETHODCALLTYPE LockServer(BOOL lock)override{if(lock)++objects;else --objects;return S_OK;}};
HRESULT __stdcall DllGetClassObject(REFCLSID cls,REFIID id,void** p){if(cls!=CLSID_FW3)return CLASS_E_CLASSNOTAVAILABLE;auto f=new(std::nothrow) Factory;if(!f)return E_OUTOFMEMORY;auto hr=f->QueryInterface(id,p);f->Release();return hr;}
HRESULT __stdcall DllCanUnloadNow(){return objects==0?S_OK:S_FALSE;}
