#include "gpu_reader.hpp"
namespace fw3::media {
namespace {
using Microsoft::WRL::ComPtr;
void check(HRESULT hr){if(FAILED(hr))throw hr;}
struct Runtime{
    Runtime(){check(MFStartup(MF_VERSION));}
    ~Runtime(){MFShutdown();}
};
struct Source final:GpuSource{
    Runtime runtime;
    ComPtr<IMFDXGIDeviceManager> manager;
    ComPtr<IMFSourceReader> reader;
    ComPtr<ID3D11VideoDevice> device;
    ComPtr<ID3D11VideoContext> context;
    ComPtr<ID3D11VideoProcessorEnumerator> caps;
    ComPtr<ID3D11VideoProcessor> processor;
    ComPtr<ID3D11VideoProcessorOutputView> output;
    ComPtr<IDXGISurface> rgba;
    ComPtr<IMFSample> next;
    LONGLONG pts{};
    bool ended{},ready{};
    IDXGISurface* surface()const override{return rgba.Get();}
    Source(ID3D11Device* gpu,const Layer& l,int w,int h){
        if(l.reverse)throw E_NOTIMPL;
        UINT token{};
        check(MFCreateDXGIDeviceManager(&token,&manager));
        check(manager->ResetDevice(gpu,token));
        ComPtr<IMFAttributes> attr;
        check(MFCreateAttributes(&attr,4));
        check(attr->SetUnknown(MF_SOURCE_READER_D3D_MANAGER,manager.Get()));
        check(attr->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS,TRUE));
        check(attr->SetUINT32(MF_SOURCE_READER_PASSTHROUGH_MODE,TRUE));
        check(MFCreateSourceReaderFromURL(l.file.c_str(),attr.Get(),&reader));
        constexpr DWORD stream=DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
        check(reader->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS),FALSE));
        check(reader->SetStreamSelection(stream,TRUE));
        ComPtr<IMFMediaType> type;
        check(reader->GetNativeMediaType(stream,0,&type));
        UINT32 width{},height{};
        check(MFGetAttributeSize(type.Get(),MF_MT_FRAME_SIZE,&width,&height));
        if(width!=UINT(l.picture.width)||height!=UINT(l.picture.height)||
           MFGetAttributeUINT32(type.Get(),MF_MT_VIDEO_ROTATION,0))throw E_NOTIMPL;
        const auto matrix=MFGetAttributeUINT32(type.Get(),MF_MT_YUV_MATRIX,height>=720?MFVideoTransferMatrix_BT709:MFVideoTransferMatrix_BT601);
        if(matrix>MFVideoTransferMatrix_BT601)throw E_NOTIMPL;
        const bool full=MFGetAttributeUINT32(type.Get(),MF_MT_VIDEO_NOMINAL_RANGE,0)==MFNominalRange_0_255;
        type.Reset();check(MFCreateMediaType(&type));
        check(type->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video));
        check(type->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_NV12));
        check(reader->SetCurrentMediaType(stream,nullptr,type.Get()));
        if(l.in>0){
            PROPVARIANT pos{};pos.vt=VT_I8;pos.hVal.QuadPart=std::llround(l.in*10000000);
            check(reader->SetCurrentPosition(GUID_NULL,pos));
        }
        check(gpu->QueryInterface(IID_PPV_ARGS(&device)));
        ComPtr<ID3D11DeviceContext> immediate;gpu->GetImmediateContext(&immediate);check(immediate.As(&context));
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC info{};
        info.InputFrameFormat=D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        info.InputWidth=width;info.InputHeight=height;info.OutputWidth=w;info.OutputHeight=h;
        info.InputFrameRate=info.OutputFrameRate={30,1};
        check(device->CreateVideoProcessorEnumerator(&info,&caps));
        check(device->CreateVideoProcessor(caps.Get(),0,&processor));
        D3D11_TEXTURE2D_DESC d{};d.Width=w;d.Height=h;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> texture;check(gpu->CreateTexture2D(&d,nullptr,&texture));check(texture.As(&rgba));
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC out{};out.ViewDimension=D3D11_VPOV_DIMENSION_TEXTURE2D;
        check(device->CreateVideoProcessorOutputView(texture.Get(),caps.Get(),&out,&output));
        RECT crop{0,0,LONG(width),LONG(height)};
        context->VideoProcessorSetStreamSourceRect(processor.Get(),0,TRUE,&crop);
        context->VideoProcessorSetStreamAutoProcessingMode(processor.Get(),0,FALSE);
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE yuv{},rgb{};
        yuv.YCbCr_Matrix=matrix==MFVideoTransferMatrix_BT709;
        yuv.Nominal_Range=full?D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255:D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
        rgb.Nominal_Range=D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255;
        context->VideoProcessorSetStreamColorSpace(processor.Get(),0,&yuv);
        context->VideoProcessorSetOutputColorSpace(processor.Get(),&rgb);
    }
    void read(double seconds,const std::function<bool()>& cancel)override{
        const auto time=std::llround(seconds*10000000)+1;
        ComPtr<IMFSample> current;
        // Retain one future sample. Compare timestamps, not frame numbers, for VFR.
        for(;;){
            if(cancel())throw E_ABORT;
            if(!next&&!ended){
                DWORD flags{};
                check(reader->ReadSample(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM),0,nullptr,&flags,&pts,&next));
                if(flags&MF_SOURCE_READERF_ERROR)throw E_FAIL;
                if(ready&&(flags&MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED))throw E_NOTIMPL;
                ended=(flags&MF_SOURCE_READERF_ENDOFSTREAM)!=0;
                if(!next&&!ended)continue;
            }
            if(!next||(pts>time&&(ready||current)))break;
            current=std::move(next);
        }
        if(!current){if(!ready)throw E_FAIL;return;}
        if(MFGetAttributeUINT32(current.Get(),MFSampleExtension_Interlaced,0))throw E_NOTIMPL;
        ComPtr<IMFMediaBuffer> buffer;check(current->GetBufferByIndex(0,&buffer));
        ComPtr<IMFDXGIBuffer> dx;check(buffer.As(&dx));
        ComPtr<ID3D11Texture2D> frame;check(dx->GetResource(IID_PPV_ARGS(&frame)));
        D3D11_TEXTURE2D_DESC desc{};frame->GetDesc(&desc);
        if(!(desc.BindFlags&D3D11_BIND_DECODER)||desc.Format!=DXGI_FORMAT_NV12||desc.CPUAccessFlags||desc.Usage!=D3D11_USAGE_DEFAULT)throw E_FAIL;
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC in{};in.ViewDimension=D3D11_VPIV_DIMENSION_TEXTURE2D;
        check(dx->GetSubresourceIndex(&in.Texture2D.ArraySlice));
        ComPtr<ID3D11VideoProcessorInputView> view;
        check(device->CreateVideoProcessorInputView(frame.Get(),caps.Get(),&in,&view));
        D3D11_VIDEO_PROCESSOR_STREAM stream{};stream.Enable=TRUE;stream.pInputSurface=view.Get();
        check(context->VideoProcessorBlt(processor.Get(),output.Get(),0,1,&stream));
        ready=true;
    }
};
}
std::unique_ptr<GpuSource> GpuSource::open(ID3D11Device* device,const Layer& layer,int w,int h){
    return std::make_unique<Source>(device,layer,w,h);
}
}
