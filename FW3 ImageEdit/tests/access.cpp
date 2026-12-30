#include <windows.h>
#include <ole2.h>
#include <uiautomation.h>
#include <wrl/client.h>
#include <cstdio>
#include <cwchar>

using Microsoft::WRL::ComPtr;

static bool check_edit(HWND handle,const wchar_t* label,const wchar_t* expected) {
    ComPtr<IUIAutomation> api;
    ComPtr<IUIAutomationElement> edit;
    ComPtr<IUIAutomationValuePattern> field;
    if(FAILED(CoCreateInstance(__uuidof(CUIAutomation),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&api)))||
       FAILED(api->ElementFromHandle(handle,&edit))||!edit||
       FAILED(edit->GetCurrentPatternAs(UIA_ValuePatternId,IID_PPV_ARGS(&field)))||!field) return false;

    BSTR name{},value{};
    CONTROLTYPEID type{};
    BOOL readOnly=TRUE,enabled=FALSE;
    const bool ok=SUCCEEDED(edit->get_CurrentControlType(&type))&&type==UIA_EditControlTypeId&&
        SUCCEEDED(edit->get_CurrentName(&name))&&name&&!std::wcscmp(name,label)&&
        SUCCEEDED(edit->get_CurrentIsEnabled(&enabled))&&enabled&&
        SUCCEEDED(field->get_CurrentValue(&value))&&value&&!std::wcscmp(value,expected)&&
        SUCCEEDED(field->get_CurrentIsReadOnly(&readOnly))&&!readOnly;
    SysFreeString(name);
    SysFreeString(value);
    return ok;
}

int wmain(int argc,wchar_t** argv) {
    if(argc!=4||FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 2;
    const bool ok=check_edit(reinterpret_cast<HWND>(_wcstoui64(argv[1],nullptr,10)),argv[2],argv[3]);
    CoUninitialize();
    if(!ok) std::fputs("Expected an enabled, named UI Automation edit with a writable value.\n",stderr);
    return ok?0:1;
}
