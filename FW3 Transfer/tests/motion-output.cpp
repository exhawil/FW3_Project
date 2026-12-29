// GPU worker IPC test. No installer, desktop capture or network.
#include "../../FW3 MediaPlay/gpu_client.hpp"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <vector>
using Microsoft::WRL::ComPtr;
using namespace std::chrono;
using Client=fw3::media::gpu::Client;
void require(bool ok){if(!ok)throw std::runtime_error("motion output mismatch");}
int wmain(int argc,wchar_t** argv)try{
    require(argc==2);
    constexpr UINT w=3840,h=2160;
    ComPtr<IDXGIFactory1> factory;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))));
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> dc;
    for(UINT i=0;!device;++i){
        ComPtr<IDXGIAdapter1> adapter; DXGI_ADAPTER_DESC1 info{};
        require(SUCCEEDED(factory->EnumAdapters1(i,&adapter)));
        require(SUCCEEDED(adapter->GetDesc1(&info)));
        if(info.VendorId==0x10de)
            require(SUCCEEDED(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,
                D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&dc)));
    }
    Client worker;
    require(worker.open(*device.Get(),w,h,argv[1]) && worker.poll(5000)==Client::Status::ready);
    D3D11_TEXTURE2D_DESC d{w,h,1,1,DXGI_FORMAT_B8G8R8A8_UNORM,{1,0},D3D11_USAGE_STAGING,0,D3D11_CPU_ACCESS_READ,0};
    ComPtr<ID3D11Texture2D> output;
    require(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&output)));
    std::vector<UINT> image(w*h,0xff222222);
    for(UINT y=0;y<128;++y)for(UINT x=0;x<w;++x)
        image[y*w+x]=((x^y)&1)?0xffffffff:0xff000000;
    auto value=[](UINT x,UINT y){
        UINT hash=(x/4)*2654435761u ^ (y/4)*2246822519u;
        return 0xff000000u|(((hash^(hash>>13))%192+64)*0x010101u);
    };
    std::vector<double> times;
    double error=0,endpoint=0;
    UINT changed=0;
    constexpr UINT count=32;
    for(UINT i=0;i<=count;++i){
        const UINT left=320+32*i;
        for(UINT y=512;y<1024;++y)
            for(UINT x=left-32;x<left+1024;++x)
                image[y*w+x]=x<left?0xff222222:value(x-left,y);
        ComPtr<ID3D11Resource> input;
        worker.next()->GetResource(&input);
        dc->UpdateSubresource(input.Get(),0,nullptr,image.data(),w*4,0);
        if(!i)continue;
        auto start=steady_clock::now();
        require(worker.submit(i==1,500)==Client::Status::ready);
        ComPtr<ID3D11Resource> result;
        worker.picture(true)->GetResource(&result);
        dc->CopyResource(output.Get(),result.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        require(SUCCEEDED(dc->Map(output.Get(),0,D3D11_MAP_READ,0,&map)));
        if(i>4)times.push_back(duration<double,std::milli>(steady_clock::now()-start).count());
        auto pixel=[&](UINT x,UINT y){return reinterpret_cast<const UINT*>(static_cast<const char*>(map.pData)+map.RowPitch*y)[x];};
        for(UINT y=0;y<128;++y)for(UINT x=0;x<w;++x)changed+=pixel(x,y)!=image[y*w+x];
        for(UINT y=544;y<992;y+=2)for(UINT x=32;x<992;x+=2){
            int expected=value(x,y)&255;
            error+=std::abs(int(pixel(left-16+x,y)&255)-expected);
            endpoint+=std::abs(int(pixel(left-16+x,y)&255)-int(value(x-16,y)&255));
        }
        dc->Unmap(output.Get(),0);
    }
    std::ranges::sort(times);
    double n=count*224.*480.;
    std::printf("4K readback p50 %.2f p95 %.2f ms static changed %u midpoint MAE %.3f endpoint MAE %.3f\n",
        times[times.size()/2],times[times.size()*95/100],changed,error/n,endpoint/n);
    require(!changed && error/n<6 && error<endpoint/8);
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
