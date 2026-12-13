#pragma once
#include "gpu_protocol.hpp"
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <string>
#include <vector>

namespace fw3::media::gpu {
// Use only on the presenter's D3D11 thread. Views are borrowed until submit().
class Client final {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    struct Surface {
        Ptr<ID3D11Texture2D> texture;
        Ptr<ID3D11RenderTargetView> target;
        Ptr<ID3D11ShaderResourceView> view;
        Ptr<IDXGIKeyedMutex> lock;
    } surfaces[3];
    Handles h{};
    HANDLE process{};
    bool pending{},starting=true,failed{};
    ULONGLONG since{};
    unsigned slot{};
public:
    Client()=default;
    Client(const Client&)=delete;
    Client& operator=(const Client&)=delete;
    ~Client(){
        if(process){SetEvent(h[stop]);CloseHandle(process);}
        for(auto handle:h)if(handle)CloseHandle(handle);
    }
    bool open(ID3D11Device& device,UINT width,UINT height,const std::wstring& exe){
        if(process||h[0]||exe.empty())return false;
        SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
        D3D11_TEXTURE2D_DESC desc{width,height,1,1,DXGI_FORMAT_B8G8R8A8_UNORM,{1,0},D3D11_USAGE_DEFAULT,
            D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE,0,
            D3D11_RESOURCE_MISC_SHARED_NTHANDLE|D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX};
        for(int i=0;i<3;++i){
            auto& s=surfaces[i];
            Ptr<IDXGIResource1> resource;
            if(FAILED(device.CreateTexture2D(&desc,nullptr,&s.texture))||
               FAILED(s.texture.As(&resource))||FAILED(s.texture.As(&s.lock))||
               FAILED(resource->CreateSharedHandle(&sa,DXGI_SHARED_RESOURCE_READ|DXGI_SHARED_RESOURCE_WRITE,nullptr,&h[i]))||
               FAILED(device.CreateRenderTargetView(s.texture.Get(),nullptr,&s.target))||
               FAILED(device.CreateShaderResourceView(s.texture.Get(),nullptr,&s.view))||
               s.lock->AcquireSync(0,0)!=S_OK)return false;
        }
        for(int i=done;i<count;++i){
            if(i==parent){
                if(!DuplicateHandle(GetCurrentProcess(),GetCurrentProcess(),GetCurrentProcess(),&h[parent],SYNCHRONIZE,TRUE,0))return false;
            }else if(!(h[i]=CreateEventW(&sa,FALSE,FALSE,nullptr)))return false;
        }
        std::wstring args=L"\""+exe+L"\" "+command;
        for(auto handle:h)args+=L" "+std::to_wstring(reinterpret_cast<ULONG_PTR>(handle));
        STARTUPINFOEXW info{};
        info.StartupInfo.cb=sizeof(info);
        SIZE_T bytes{};
        InitializeProcThreadAttributeList(nullptr,1,0,&bytes);
        std::vector<BYTE> storage(bytes);
        info.lpAttributeList=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if(!InitializeProcThreadAttributeList(info.lpAttributeList,1,0,&bytes))return false;
        PROCESS_INFORMATION pi{};
        const bool ok=UpdateProcThreadAttribute(info.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
            h.data(),sizeof(h),nullptr,nullptr)&&CreateProcessW(exe.c_str(),args.data(),nullptr,nullptr,TRUE,
            CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,nullptr,nullptr,&info.StartupInfo,&pi);
        DeleteProcThreadAttributeList(info.lpAttributeList);
        for(auto handle:h)SetHandleInformation(handle,HANDLE_FLAG_INHERIT,0);
        if(!ok)return false;
        CloseHandle(pi.hThread);
        process=pi.hProcess;
        since=GetTickCount64();
        return true;
    }
    enum class Status { busy, ready, failed };
    Status poll(DWORD budget=0){
        if(!process||failed||WaitForSingleObject(process,0)!=WAIT_TIMEOUT)return Status::failed;
        if(!starting&&!pending)return Status::ready;
        const HANDLE signals[]{process,h[done]};
        const auto result=WaitForMultipleObjects(2,signals,FALSE,budget);
        if(result==WAIT_TIMEOUT&&GetTickCount64()-since<(starting?5000u:500u))return Status::busy;
        if(result!=WAIT_OBJECT_0+1){failed=true;return Status::failed;}
        if(pending){
            for(auto& s:surfaces)if(s.lock->AcquireSync(0,0)!=S_OK){failed=true;return Status::failed;}
        }
        starting=pending=false;
        return Status::ready;
    }
    ID3D11RenderTargetView* next(){
        slot^=1;
        return surfaces[slot].target.Get();
    }
    ID3D11ShaderResourceView* picture(bool intermediate)const{
        return surfaces[intermediate?unsigned(output):slot].view.Get();
    }
    Status submit(bool discontinuity,DWORD budget){
        if(starting||pending||failed||!process)return Status::failed;
        failed=true;
        for(auto& s:surfaces)if(s.lock->ReleaseSync(1)!=S_OK)return Status::failed;
        if((discontinuity&&!SetEvent(h[reset]))||!SetEvent(h[request0+slot]))return Status::failed;
        since=GetTickCount64();
        pending=true;failed=false;
        return poll(budget);
    }
};
}
