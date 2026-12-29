#include "motion.hpp"
#include "motion_shader.hpp"
#include "dependencies/render_d3d11.h"
#include "dependencies/nvOpticalFlowD3D11.h"
#include <wrl/client.h>
#include <dxgi1_3.h>
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <algorithm>
#include <thread>
#include <cmath>
#include <vector>

namespace fw3::media {
using Microsoft::WRL::ComPtr;
struct Motion::State {
    Motion& stats;
    HWND owner{},window{};
    unsigned initialExtent{};
    HMODULE driver{};
    HANDLE wake=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
    std::jthread thread;
    std::atomic<unsigned> epoch{},extent{};
    double interval{},tick{},transition{};
    mpv_handle* client{};
    mpv_render_context* render{};
    decltype(&mpv_render_context_update) update{};
    decltype(&mpv_render_context_render) draw{};
    decltype(&mpv_render_context_get_info) info{};
    decltype(&mpv_render_context_free) release{};
    decltype(&mpv_render_context_set_update_callback) callback{};
    decltype(&mpv_get_time_us) now{};
    NV_OF_D3D11_API_FUNCTION_LIST api{};
    NvOFHandle of{};
    NvOFGPUBufferHandle registered[6]{};
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> dc;
    ComPtr<IDXGISwapChain1> chain;
    ComPtr<ID3D11RenderTargetView> screen;
    ComPtr<ID3D11Texture2D> tex[6],shared[3];
    const gpu::Handles* ipc{};
    ComPtr<ID3D11ShaderResourceView> srv[7];
    ComPtr<ID3D11UnorderedAccessView> metric;
    ComPtr<ID3D11Buffer> sceneDelta,previousDelta;
    bool historyPending{},hintsSupported{true};
    ComPtr<ID3D11PixelShader> ps,reduce;
    ComPtr<ID3D11Texture2D> proxy[2];
    ComPtr<ID3D11RenderTargetView> proxyTarget[2];
    UINT fw{},fh{},flowPercent{};
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11ComputeShader> cs,field;
    ComPtr<ID3D11Buffer> constants;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11Query> clock,begin,end;
    bool timing{};
    UINT w{},h{},slot{};
    explicit State(Motion& s):stats(s){}
    void clear(){
        if(dc)dc->ClearState();
        screen.Reset();
        for(auto& target:proxyTarget)target.Reset();
        for(auto& b:registered)if(b){api.nvOFUnregisterResourceD3D11(b);b=nullptr;}
        for(auto& frame:proxy)frame.Reset();
        if(of){api.nvOFDestroy(of);of=nullptr;}
        for(int i=0;i<6;i++){srv[i+(i>=4)].Reset();tex[i].Reset();}
    }
    ~State(){
        if(thread.joinable()){
            thread.request_stop();SetEvent(wake);
            HANDLE handle=thread.native_handle();
            while(MsgWaitForMultipleObjects(1,&handle,FALSE,INFINITE,QS_SENDMESSAGE)==WAIT_OBJECT_0+1){
                MSG msg{};PeekMessageW(&msg,nullptr,0,0,PM_NOREMOVE);
            }
            thread.join();
        }
        if(render){callback(render,nullptr,nullptr);release(render);}
        clear();
        chain.Reset();
        if(window)DestroyWindow(window);
        if(driver)FreeLibrary(driver);
        if(wake)CloseHandle(wake);
        if(timer)CloseHandle(timer);
    }
    bool init(HMODULE module,mpv_handle* handle,HWND parent){
        client=handle;
#define BIND(var,name) if(!(var=reinterpret_cast<decltype(var)>(GetProcAddress(module,#name))))return false
#pragma warning(push)
#pragma warning(disable:4191)
        if(handle){
            BIND(update,mpv_render_context_update);BIND(draw,mpv_render_context_render);
            BIND(info,mpv_render_context_get_info);BIND(release,mpv_render_context_free);
            BIND(callback,mpv_render_context_set_update_callback);BIND(now,mpv_get_time_us);
        }
        driver=LoadLibraryExW(L"nvofapi64.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!driver||!wake||!timer)return false;
        auto create=reinterpret_cast<decltype(&NvOFAPICreateInstanceD3D11)>(GetProcAddress(driver,"NvOFAPICreateInstanceD3D11"));
        decltype(&mpv_render_context_create) make{};
        if(handle){BIND(make,mpv_render_context_create);}
#pragma warning(pop)
#undef BIND
        if(!create||create(NV_OF_API_VERSION,&api))return false;
        ComPtr<IDXGIFactory2> factory;
        if(FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))return false;
        for(UINT i=0;;i++){
            ComPtr<IDXGIAdapter1> adapter;
            if(FAILED(factory->EnumAdapters1(i,&adapter)))return false;
            DXGI_ADAPTER_DESC1 desc{};
            if(SUCCEEDED(adapter->GetDesc1(&desc))&&desc.VendorId==0x10de&&
                SUCCEEDED(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                    nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&dc))){
                if(!ipc)break;
                ComPtr<ID3D11Device1> d;
                if(SUCCEEDED(device.As(&d))&&SUCCEEDED(d->OpenSharedResource1((*ipc)[0],IID_PPV_ARGS(&shared[0])))){
                    D3D11_TEXTURE2D_DESC source{};
                    shared[0]->GetDesc(&source);
                    if(source.Width<160||source.Height<96||source.Width>8192||source.Height>8192||
                       ((source.Width|source.Height)&1))return false;
                    extent=MAKELONG(source.Width,source.Height);
                    for(int k=0;k<3;++k){
                        if(k&&!SUCCEEDED(d->OpenSharedResource1((*ipc)[k],IID_PPV_ARGS(&shared[k]))))return false;
                        D3D11_TEXTURE2D_DESC t{};
                        shared[k]->GetDesc(&t);
                        if(t.Width!=source.Width||t.Height!=source.Height||t.MipLevels!=1||t.ArraySize!=1||
                           t.SampleDesc.Count!=1||t.Format!=DXGI_FORMAT_B8G8R8A8_UNORM)return false;
                    }
                    break;
                }
                device.Reset();dc.Reset();
            }
        }
        if(parent){
            RECT rect{};GetClientRect(parent,&rect);
            window=CreateWindowExW(WS_EX_TRANSPARENT,L"STATIC",L"",WS_CHILD|WS_DISABLED,
                0,0,rect.right,rect.bottom,parent,nullptr,nullptr,nullptr);
            if(!window)return false;
            initialExtent=MAKELONG(rect.right,rect.bottom);
            extent=initialExtent;
            DXGI_SWAP_CHAIN_DESC1 desc{};
            desc.Width=desc.Height=16;desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.SampleDesc.Count=1;
            desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;desc.BufferCount=3;desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
            if(FAILED(factory->CreateSwapChainForHwnd(device.Get(),window,&desc,nullptr,nullptr,&chain)))return false;
            factory->MakeWindowAssociation(window,DXGI_MWA_NO_ALT_ENTER);
        }
        ComPtr<ID3DBlob> code;
        auto compile=[&](const char* entry,const char* profile){
            ComPtr<ID3DBlob> error;
            constexpr D3D_SHADER_MACRO desktop[]={{"REMOTE_DESKTOP","1"},{nullptr,nullptr}};
            const auto result=D3DCompile(motionShader,sizeof(motionShader)-1,nullptr,ipc?desktop:nullptr,nullptr,entry,profile,
                D3DCOMPILE_OPTIMIZATION_LEVEL3,0,code.ReleaseAndGetAddressOf(),&error);
            if(error)OutputDebugStringA(static_cast<char*>(error->GetBufferPointer()));
            return SUCCEEDED(result);
        };
        if(!compile("vertex","vs_5_0")||FAILED(device->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&vs))||
           !compile("downsample","ps_5_0")||FAILED(device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&reduce))||
           !compile("shade","ps_5_0")||FAILED(device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps))||
           !compile("midpoint","cs_5_0")||FAILED(device->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&field))||
           !compile("detect","cs_5_0")||FAILED(device->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&cs)))return false;
        D3D11_SAMPLER_DESC sd{};sd.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;sd.ComparisonFunc=D3D11_COMPARISON_NEVER;
        D3D11_BUFFER_DESC bd{32,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER,0,0,0};
        if(FAILED(device->CreateSamplerState(&sd,&sampler))||FAILED(device->CreateBuffer(&bd,nullptr,&constants)))return false;
        bd.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
        // Only the scalar scene metric crosses to the CPU, never a frame or a flow field.
        D3D11_BUFFER_DESC staging{sizeof(float),D3D11_USAGE_STAGING,0,D3D11_CPU_ACCESS_READ,0,0};
        hintsSupported=SUCCEEDED(device->CreateBuffer(&staging,nullptr,&previousDelta));
        constexpr UINT elements=260+64*32*2; // scene, tiles, pan and midpoint vectors
        bd.ByteWidth=elements*sizeof(float);
        D3D11_SHADER_RESOURCE_VIEW_DESC sr{};sr.Format=DXGI_FORMAT_R32_FLOAT;sr.ViewDimension=D3D11_SRV_DIMENSION_BUFFER;sr.Buffer.NumElements=elements;
        D3D11_UNORDERED_ACCESS_VIEW_DESC ua{};ua.Format=sr.Format;ua.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;ua.Buffer.NumElements=elements;
        if(FAILED(device->CreateBuffer(&bd,nullptr,&sceneDelta))||FAILED(device->CreateShaderResourceView(sceneDelta.Get(),&sr,&srv[4]))||
           FAILED(device->CreateUnorderedAccessView(sceneDelta.Get(),&ua,&metric)))return false;
        D3D11_QUERY_DESC q{D3D11_QUERY_TIMESTAMP_DISJOINT,0};
        if(FAILED(device->CreateQuery(&q,&clock)))return false;
        q.Query=D3D11_QUERY_TIMESTAMP;
        if(FAILED(device->CreateQuery(&q,&begin))||FAILED(device->CreateQuery(&q,&end))||!resize(extent))return false;
        if(!handle)return true;
        mpv_d3d11_init_params init{device.Get()};
        mpv_render_param args[]={{MPV_RENDER_PARAM_API_TYPE,const_cast<char*>("d3d11")},
            {MPV_RENDER_PARAM_D3D11_INIT_PARAMS,&init},{}};
        if(make(&render,client,args)<0)return false;
        callback(render,[](void* opaque){SetEvent(static_cast<State*>(opaque)->wake);},this);
        return true;
    }
    bool resize(unsigned size){
        return setup(size,true)||setup(size,false);
    }
    bool setup(unsigned size,bool cost){
        historyPending=false;
        clear();
        w=std::max(160u,(LOWORD(size)+1u)&~1u);h=std::max(96u,(HIWORD(size)+1u)&~1u);
        ComPtr<ID3D11Texture2D> buffer;
        if(ipc)buffer=shared[2];
        else if(chain){
            if(FAILED(chain->ResizeBuffers(0,w,h,DXGI_FORMAT_UNKNOWN,0))||
               FAILED(chain->GetBuffer(0,IID_PPV_ARGS(&buffer))))return false;
        }else{
            D3D11_TEXTURE2D_DESC target{w,h,1,1,DXGI_FORMAT_B8G8R8A8_UNORM,{1,0},D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET,0,0};
            if(FAILED(device->CreateTexture2D(&target,nullptr,&buffer)))return false;
        }
        if(FAILED(device->CreateRenderTargetView(buffer.Get(),nullptr,&screen)))return false;
        if(api.nvCreateOpticalFlowD3D11(device.Get(),dc.Get(),&of))return false;
        NV_OF_INIT_PARAMS p{};
        // Keep full-resolution colour. Only motion estimation uses a smaller pair.
        // Auto keeps roughly a 1080p motion budget, even for ultrawide windows.
        // Remote pairs have one source interval to finish. Keep the endpoint
        // and composition surfaces native and bound only the vector search.
        const double scale=ipc?std::min({1.,std::sqrt(2560.*1440./w/h),4096./std::max(w,h)}):
            flowPercent?flowPercent*.01:
            std::clamp(std::sqrt(1920.*1080./w/h),.5,1.);
        fw=std::max(160u,2u*UINT(w*scale*.5+.5));
        fh=std::max(96u,2u*UINT(h*scale*.5+.5));
        const bool reduced=fw!=w||fh!=h;
        p.width=fw;p.height=fh;p.mode=NV_OF_MODE_OPTICALFLOW;
        p.outGridSize=NV_OF_OUTPUT_VECTOR_GRID_SIZE_2;p.perfLevel=reduced&&!ipc?NV_OF_PERF_LEVEL_MEDIUM:NV_OF_PERF_LEVEL_FAST;
        p.predDirection=NV_OF_PRED_DIRECTION_BOTH;p.inputBufferFormat=NV_OF_BUFFER_FORMAT_ABGR8;
        p.enableOutputCost=cost?NV_OF_TRUE:NV_OF_FALSE;
        if(api.nvOFInit(of,&p))return false;
        for(int i=0;i<(cost?6:4);i++){
            D3D11_TEXTURE2D_DESC t{w,h,1,1,DXGI_FORMAT_B8G8R8A8_UNORM,{1,0},D3D11_USAGE_DEFAULT,
                D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET,0,0};
            if(i>=2){t.Width=fw/2;t.Height=fh/2;t.Format=i<4?DXGI_FORMAT_R16G16_SINT:DXGI_FORMAT_R8_UINT;}
            if(ipc&&i<2)tex[i]=shared[i];
            else if(FAILED(device->CreateTexture2D(&t,nullptr,&tex[i])))return false;
            if(FAILED(device->CreateShaderResourceView(tex[i].Get(),nullptr,&srv[i+(i>=4)])))return false;
            auto input=tex[i].Get();
            if(i<2&&reduced){
                t.Width=fw;t.Height=fh;
                if(FAILED(device->CreateTexture2D(&t,nullptr,&proxy[i]))||
                   FAILED(device->CreateRenderTargetView(proxy[i].Get(),nullptr,&proxyTarget[i])))return false;
                input=proxy[i].Get();
            }
            if(api.nvOFRegisterResourceD3D11(of,input,&registered[i]))return false;
        }
        stats.costActive=cost;
        stats.analysisSize=MAKELONG(fw,fh);
        return true;
    }
    void update_proxy(){
        if(!proxyTarget[slot])return;
        D3D11_VIEWPORT viewport{0,0,float(fw),float(fh),0,1};
        dc->RSSetViewports(1,&viewport);
        dc->OMSetRenderTargets(1,proxyTarget[slot].GetAddressOf(),nullptr);
        dc->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        dc->VSSetShader(vs.Get(),nullptr,0);dc->PSSetShader(reduce.Get(),nullptr,0);
        dc->PSSetShaderResources(0,1,srv[slot].GetAddressOf());
        dc->PSSetSamplers(0,1,sampler.GetAddressOf());
        float data[8]={1.f/fw,1.f/fh,0,0};
        dc->UpdateSubresource(constants.Get(),0,nullptr,data,0,0);
        dc->PSSetConstantBuffers(0,1,constants.GetAddressOf());
        dc->Draw(3,0);dc->ClearState();
    }
    bool continuous(bool& priorStill){
        if(!historyPending)return false;
        historyPending=false;
        D3D11_MAPPED_SUBRESOURCE map{};
        if(FAILED(dc->Map(previousDelta.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&map)))return false;
        const float difference=*static_cast<const float*>(map.pData);
        dc->Unmap(previousDelta.Get(),0);
        if(difference<0){++stats.protectedPairs;return false;}
        priorStill=difference<.009f;
        return difference<=.19f;
    }
    bool flow(){
        NV_OF_EXECUTE_INPUT_PARAMS in{};in.inputFrame=registered[slot^1];in.referenceFrame=registered[slot];
        bool priorStill=false;
        in.disableTemporalHints=continuous(priorStill)?NV_OF_FALSE:NV_OF_TRUE;
        NV_OF_EXECUTE_OUTPUT_PARAMS out{};out.outputBuffer=registered[2];out.bwdOutputBuffer=registered[3];
        out.outputCostBuffer=registered[4];out.bwdOutputCostBuffer=registered[5];
        auto status=api.nvOFExecute(of,&in,&out);
        if(status&&in.disableTemporalHints==NV_OF_FALSE){
            in.disableTemporalHints=NV_OF_TRUE;
            status=api.nvOFExecute(of,&in,&out);
            if(!status)hintsSupported=false;
        }
        if(status){
            // Some drivers accept the cost surfaces but reject bidirectional execution.
            if(!registered[4]||!setup(extent.load(),false))return false;
            ++epoch;
            return true;
        }
        if(in.disableTemporalHints==NV_OF_FALSE)++stats.hintPairs;
        ID3D11ShaderResourceView* frames[]={srv[slot^1].Get(),srv[slot].Get(),srv[2].Get(),srv[3].Get()};
        float data[8]={1.f/w,1.f/h,0,priorStill?1.f:0.f,float(fw),float(fh)};
        dc->UpdateSubresource(constants.Get(),0,nullptr,data,0,0);
        dc->CSSetConstantBuffers(0,1,constants.GetAddressOf());
        dc->CSSetShader(cs.Get(),nullptr,0);dc->CSSetShaderResources(0,4,frames);
        dc->CSSetSamplers(0,1,sampler.GetAddressOf());
        dc->CSSetUnorderedAccessViews(0,1,metric.GetAddressOf(),nullptr);
        dc->Dispatch(1,1,1);
        dc->CSSetShader(field.Get(),nullptr,0);
        dc->Dispatch(8,4,1);
        dc->ClearState();
        if(hintsSupported&&interval<=Motion::maxTransitionSeconds*1e6){
            D3D11_BOX decision{0,0,0,sizeof(float),1,1};
            dc->CopySubresourceRegion(previousDelta.Get(),0,0,0,0,sceneDelta.Get(),0,&decision);
            historyPending=true;
        }
        return true;
    }
    void compose(float t,bool query){
        float data[]={1.f/w,1.f/h,t,0,float(fw),float(fh),0,0};
        dc->UpdateSubresource(constants.Get(),0,nullptr,data,0,0);
        ID3D11ShaderResourceView* views[]={srv[slot^1].Get(),srv[slot].Get(),srv[2].Get(),srv[3].Get(),srv[4].Get(),srv[5].Get(),srv[6].Get()};
        D3D11_VIEWPORT viewport{0,0,float(w),float(h),0,1};
        dc->RSSetViewports(1,&viewport);dc->OMSetRenderTargets(1,screen.GetAddressOf(),nullptr);
        dc->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        dc->VSSetShader(vs.Get(),nullptr,0);dc->PSSetShader(ps.Get(),nullptr,0);
        dc->PSSetShaderResources(0,7,views);dc->PSSetSamplers(0,1,sampler.GetAddressOf());
        dc->PSSetConstantBuffers(0,1,constants.GetAddressOf());dc->Draw(3,0);dc->ClearState();
        if(query){dc->End(end.Get());dc->End(clock.Get());timing=true;}
    }
    bool present(float t){
        if(FAILED(chain->Present(0,0)))return false;
        ++stats.presented;
        if(t>0&&t<1)++stats.generated;
        return true;
    }
    void sample(){
        if(!timing)return;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT q{};
        UINT64 a{},b{};
        if(dc->GetData(clock.Get(),&q,sizeof(q),D3D11_ASYNC_GETDATA_DONOTFLUSH)!=S_OK||
            dc->GetData(begin.Get(),&a,sizeof(a),D3D11_ASYNC_GETDATA_DONOTFLUSH)!=S_OK||
            dc->GetData(end.Get(),&b,sizeof(b),D3D11_ASYNC_GETDATA_DONOTFLUSH)!=S_OK)return;
        if(!q.Disjoint&&q.Frequency&&b>=a)stats.gpuUs=unsigned((b-a)*1000000/q.Frequency);
        timing=false;
    }
    bool run(std::stop_token stop){
        bool first=true;
        unsigned version=epoch,size=initialExtent,frames=0;
        double next=0,origin=0,last=0,stamp=double(now(client));
        while(!stop.stop_requested()){
            WaitForSingleObject(wake,INFINITE);
            if(stop.stop_requested())break;
            const unsigned current=extent;
            const bool changed=current!=size;
            if(changed&&!resize(current))return false;
            size=current;
            if(!(update(render)&MPV_RENDER_UPDATE_FRAME)&&!changed)continue;
            mpv_render_frame_info fi{};
            info(render,{MPV_RENDER_PARAM_NEXT_FRAME_INFO,&fi});
            const unsigned token=epoch.load();
            slot^=1;
            mpv_d3d11_fbo target{tex[slot].Get()};
            mpv_render_param args[]={{MPV_RENDER_PARAM_D3D11_FBO,&target},{}};
            if(draw(render,args)<0)return false;
            dc->ClearState();
            const double time=double(now(client));
            const bool redraw=changed||(fi.flags&(MPV_RENDER_FRAME_INFO_REDRAW|MPV_RENDER_FRAME_INFO_REPEAT));
            const bool fresh=redraw||version!=token||!last||time-last>interval*1.7||time-last<interval*.35;
            version=token;last=redraw?0:time;
            if(version!=epoch){last=0;continue;}
            if(fresh){
                historyPending=false;
                origin=time;
                next=time+interval;
                update_proxy();
                compose(1,false);
                if(!present(1))return false;
                // force-window can issue an empty redraw before the paused
                // video frame. Wait for actual video or a subsequent redraw.
                if(first&&(fi.flags&MPV_RENDER_FRAME_INFO_PRESENT)&&
                   (!(fi.flags&MPV_RENDER_FRAME_INFO_REDRAW)||stats.presented.load()>1)){
                    first=false;
                    PostMessageW(owner,motionReady,0,reinterpret_cast<LPARAM>(window));
                }
                continue;
            }
            sample();
            // Advance the source clock separately from the output clock. At 24/60
            // the phases alternate between 0, .4, .8 and .2, .6.
            origin+=interval;
            const bool sparse=transition<interval;
            if(sparse||std::abs(origin-time)>tick*.85)next=origin=time;
            // End a short transition on the actual frame before the long hold.
            const double duration=sparse?std::max(tick,std::floor(transition/tick)*tick):interval;
            bool measure=!timing;
            if(measure){dc->Begin(clock.Get());dc->End(begin.Get());}
            update_proxy();
            if(!flow())return false;
            if(version!=epoch){
                if(measure){dc->End(end.Get());dc->End(clock.Get());}
                last=0;continue;
            }
            do{
                const bool late=double(now(client))-next>tick;
                const bool finish=sparse&&next>=origin+duration-1;
                const float phase=late||finish?1.f:float(std::clamp((next-origin)/duration,0.,1.));
                compose(phase,measure);
                measure=false;
                dc->Flush();
                double wait=next-double(now(client));
                if(wait>500){
                    LARGE_INTEGER due{};due.QuadPart=-LONGLONG(wait*10);
                    if(SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE))WaitForSingleObject(timer,100);
                }
                if(version!=epoch||stop.stop_requested())break;
                if(!present(phase))return false;
                ++frames;next+=tick;
                if(late){++stats.missed;next=time+interval;last=0;break;}
            }while(next<origin+duration+(sparse?1.0:-1.0));
            if(time-stamp>=1000000){
                stats.fps10=unsigned(frames*1e7/(time-stamp)+.5);frames=0;stamp=time;
            }
        }
        return true;
    }
};
Motion::Motion()=default;
Motion::~Motion()=default;
#ifndef FW3_MEDIA_GUI
bool Motion::serve(const gpu::Handles& h){
    State s(*this);
    s.ipc=&h;
    if(!s.init(nullptr,nullptr,nullptr))return false;
    ComPtr<IDXGIKeyedMutex> locks[3];
    for(int i=0;i<3;i++)if(FAILED(s.shared[i].As(&locks[i])))return false;
    unsigned last=2;
    for(;;){
        if(!SetEvent(h[gpu::done]))return false;
        const DWORD signal=WaitForMultipleObjects(4,&h[gpu::stop],FALSE,INFINITE);
        if(signal==WAIT_OBJECT_0||signal==WAIT_OBJECT_0+1)return true;
        if(signal!=WAIT_OBJECT_0+2&&signal!=WAIT_OBJECT_0+3)return false;
        for(auto& lock:locks)if(lock->AcquireSync(1,500)!=S_OK)return false;
        s.slot=signal-WAIT_OBJECT_0-2;
        const bool discontinuity=WaitForSingleObject(h[gpu::reset],0)==WAIT_OBJECT_0||last!=(s.slot^1u);
        auto prepare=[&](bool restart){
            if(restart){
                s.historyPending=false;
                s.slot^=1;s.update_proxy();s.slot^=1;
            }
            s.update_proxy();
            return s.flow();
        };
        const unsigned version=s.epoch;
        if(!prepare(discontinuity)||(version!=s.epoch&&!prepare(true)))return false;
        s.compose(.5f,false);
        last=s.slot;
        for(auto& lock:locks)if(lock->ReleaseSync(0)!=S_OK)return false;
    }
}
Motion::Result Motion::interpolate(UINT width,UINT height,UINT factor,UINT percent,HANDLE input,HANDLE output){
    if(width<160||height<96||width>4096||height>4096||((width|height)&1)||factor<2||factor>4)return Result::input;
    State s(*this);
    s.extent=MAKELONG(width,height);
    s.flowPercent=percent;
    if(!s.init(nullptr,nullptr,nullptr))return Result::gpu;
    D3D11_TEXTURE2D_DESC desc{};
    s.tex[0]->GetDesc(&desc);
    desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    if(FAILED(s.device->CreateTexture2D(&desc,nullptr,&staging)))return Result::gpu;
    const DWORD pitch=width*4,bytes=pitch*height;
    std::vector<BYTE> current(bytes),previous(bytes);
    auto write=[&](const BYTE* data,DWORD length){
        while(length){
            DWORD n{};
            if(!WriteFile(output,data,length,&n,nullptr)||!n)return false;
            data+=n;length-=n;
        }
        return true;
    };
    bool first=true;
    for(;;){
        for(DWORD offset=0;offset<bytes;){
            DWORD n{};
            if(!ReadFile(input,current.data()+offset,bytes-offset,&n,nullptr)&&GetLastError()!=ERROR_BROKEN_PIPE)return Result::input;
            if(!n)return !offset&&!first?Result::ok:Result::input;
            offset+=n;
        }
        auto upload=[&](const BYTE* data){
            s.dc->UpdateSubresource(s.tex[s.slot].Get(),0,nullptr,data,pitch,0);
            s.update_proxy();
        };
        s.slot^=1;
        upload(current.data());
        if(!first){
            unsigned version=s.epoch;
            if(!s.flow())return Result::gpu;
            if(version!=s.epoch){
                // Driver fallback rebuilt all surfaces. Restore both endpoints.
                s.slot^=1;upload(previous.data());
                s.slot^=1;upload(current.data());
                if(!s.flow())return Result::gpu;
            }
            ComPtr<ID3D11Resource> target;
            s.screen->GetResource(&target);
            for(UINT k=1;k<factor;k++){
                s.compose(float(k)/factor,false);
                s.dc->CopyResource(staging.Get(),target.Get());
                D3D11_MAPPED_SUBRESOURCE mapped{};
                if(FAILED(s.dc->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)))return Result::gpu;
                for(UINT y=0;y<height;y++)
                    memcpy(previous.data()+y*pitch,static_cast<BYTE*>(mapped.pData)+y*mapped.RowPitch,pitch);
                s.dc->Unmap(staging.Get(),0);
                if(!write(previous.data(),bytes))return Result::output;
            }
        }
        if(!write(current.data(),bytes))return Result::output;
        current.swap(previous);
        first=false;
    }
}
#else
bool Motion::start(MpvEngine& player,HWND owner,HWND parent,double fps,double hz,unsigned flowPercent){
    if(!std::isfinite(fps)||!std::isfinite(hz)||fps<=0||hz<=fps)return false;
    auto s=std::make_unique<State>(*this);
    s->flowPercent=flowPercent;
    s->owner=owner;s->interval=1e6/fps;s->tick=1e6/hz;
    s->transition=std::min(s->interval,1e6*maxTransitionSeconds);
    if(!s->init(player.module_,player.handle_,parent))return false;
    protectedPairs=hintPairs=generated=presented=gpuUs=missed=fps10=0;
    s->thread=std::jthread([p=s.get()](std::stop_token token){
        if(!p->run(token))PostMessageW(p->owner,motionFailed,0,reinterpret_cast<LPARAM>(p->window));
    });
    if(!player.set("vo","libmpv"))return false;
    SetWindowPos(s->window,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);
    state_=std::move(s);
    return true;
}
void Motion::stop(){state_.reset();}
bool Motion::owns(HWND h)const{return state_&&state_->window==h;}
void Motion::reset(){if(state_)++state_->epoch;}
void Motion::resize(int w,int h){
    if(!state_||w<=0||h<=0)return;
    if(state_->extent.exchange(MAKELONG(w,h))!=DWORD(MAKELONG(w,h))){
        reset();
        SetWindowPos(state_->window,HWND_TOP,0,0,w,h,SWP_NOACTIVATE);
        SetEvent(state_->wake);
    }
}
#endif
} // namespace fw3::media
