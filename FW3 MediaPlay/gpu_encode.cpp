#include "gpu_encode.hpp"
#include <bit>
#include <cmath>
#pragma warning(push,0)
#include "dependencies/nvEncodeAPI.h"
#include "dependencies/vpl/mfxdispatcher.h"
#include "dependencies/vpl/mfxvideo.h"
#pragma warning(pop)

namespace fw3::media {
namespace {
constexpr int levels[]={15,18,23,28};
struct Module {
    HMODULE dll;
    explicit Module(const wchar_t* name):dll(LoadLibraryExW(name,nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32)){
        if(!dll)throw E_NOINTERFACE;
    }
    ~Module(){FreeLibrary(dll);}
    template<class T>T proc(const char* name){
        auto p=GetProcAddress(dll,name);
        if(!p)throw E_NOINTERFACE;
        return std::bit_cast<T>(p);
    }
};
void write_bytes(HANDLE pipe,const void* bytes,DWORD size){
    DWORD n{};
    if(!WriteFile(pipe,bytes,size,&n,nullptr)||n!=size)throw E_FAIL;
}
// AV1 uses IVF to convey packet boundaries and the exact time base to the muxer.
struct Packets {
    uint64_t index{};
    Picture pic{};
    void send(HANDLE pipe,const void* data,DWORD size){
        if(pic.width){
            if(!index){
                DWORD header[]={0x46494b44,32u<<16,0x31305641,DWORD(pic.width)|(DWORD(pic.height)<<16),
                    DWORD(std::lround(pic.fps*1000000)),1000000,0,0};
                write_bytes(pipe,header,sizeof(header));
            }
            DWORD frame[]={size,DWORD(index),DWORD(index>>32)};
            write_bytes(pipe,frame,sizeof(frame));
        }
        write_bytes(pipe,data,size);
        ++index;
    }
};
void nv(NVENCSTATUS s){if(s!=NV_ENC_SUCCESS)throw int(s);}
struct Nvidia final:GpuEncoder {
    Module dll{L"nvEncodeAPI64.dll"};
    NV_ENCODE_API_FUNCTION_LIST f{};
    void* session{};
    NV_ENC_REGISTERED_PTR resource{};
    NV_ENC_OUTPUT_PTR output{};
    Packets packets;
    NV_ENC_PIC_PARAMS picture{};
    ~Nvidia(){
        if(session){
            if(output)f.nvEncDestroyBitstreamBuffer(session,output);
            if(resource)f.nvEncUnregisterResource(session,resource);
            f.nvEncDestroyEncoder(session);
        }
    }
    void init(const Encoding& e,Picture p,ID3D11Device* device,ID3D11Texture2D* texture){
        f.version=NV_ENCODE_API_FUNCTION_LIST_VER;
        nv(dll.proc<decltype(&NvEncodeAPICreateInstance)>("NvEncodeAPICreateInstance")(&f));
        NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS open{};
        open.version=NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER;
        open.deviceType=NV_ENC_DEVICE_TYPE_DIRECTX;open.device=device;open.apiVersion=NVENCAPI_VERSION;
        nv(f.nvEncOpenEncodeSessionEx(&open,&session));
        NV_ENC_INITIALIZE_PARAMS initParams{};
        auto& a=initParams;
        a.version=NV_ENC_INITIALIZE_PARAMS_VER;
        a.encodeGUID=e.codec==0?NV_ENC_CODEC_H264_GUID:e.codec==1?NV_ENC_CODEC_HEVC_GUID:NV_ENC_CODEC_AV1_GUID;
        if(e.codec==2)packets.pic=p;
        a.presetGUID=e.fast?NV_ENC_PRESET_P1_GUID:NV_ENC_PRESET_P4_GUID;
        a.tuningInfo=NV_ENC_TUNING_INFO_LOW_LATENCY;
        a.encodeWidth=a.darWidth=p.width;a.encodeHeight=a.darHeight=p.height;
        a.frameRateNum=UINT(std::lround(p.fps*1000000));a.frameRateDen=1000000;a.enablePTD=1;
        NV_ENC_PRESET_CONFIG preset{};
        preset.version=NV_ENC_PRESET_CONFIG_VER;preset.presetCfg.version=NV_ENC_CONFIG_VER;
        nv(f.nvEncGetEncodePresetConfigEx(session,a.encodeGUID,a.presetGUID,a.tuningInfo,&preset));
        auto& cfg=preset.presetCfg;a.encodeConfig=&cfg;
        cfg.frameIntervalP=1;cfg.gopLength=UINT(std::lround(p.fps*2));
        auto& rc=cfg.rcParams;
        rc.rateControlMode=NV_ENC_PARAMS_RC_VBR;rc.averageBitRate=rc.maxBitRate=0;
        rc.targetQuality=uint8_t(levels[e.quality]);rc.zeroReorderDelay=1;rc.enableLookahead=0;rc.lookaheadDepth=0;
        if(e.codec==2){
            auto& av1=cfg.encodeCodecConfig.av1Config;
            av1.colorPrimaries=NV_ENC_VUI_COLOR_PRIMARIES_BT709;
            av1.transferCharacteristics=NV_ENC_VUI_TRANSFER_CHARACTERISTIC_BT709;
            av1.matrixCoefficients=NV_ENC_VUI_MATRIX_COEFFS_BT709;
        }else{
            auto& vui=e.codec?cfg.encodeCodecConfig.hevcConfig.hevcVUIParameters:cfg.encodeCodecConfig.h264Config.h264VUIParameters;
            vui.videoSignalTypePresentFlag=1;vui.colourDescriptionPresentFlag=1;vui.videoFormat=NV_ENC_VUI_VIDEO_FORMAT_UNSPECIFIED;
            vui.colourPrimaries=NV_ENC_VUI_COLOR_PRIMARIES_BT709;
            vui.transferCharacteristics=NV_ENC_VUI_TRANSFER_CHARACTERISTIC_BT709;
            vui.colourMatrix=NV_ENC_VUI_MATRIX_COEFFS_BT709;
        }
        nv(f.nvEncInitializeEncoder(session,&a));
        NV_ENC_REGISTER_RESOURCE reg{};
        reg.version=NV_ENC_REGISTER_RESOURCE_VER;reg.resourceType=NV_ENC_INPUT_RESOURCE_TYPE_DIRECTX;
        reg.resourceToRegister=texture;reg.width=p.width;reg.height=p.height;reg.bufferFormat=NV_ENC_BUFFER_FORMAT_NV12;
        nv(f.nvEncRegisterResource(session,&reg));resource=reg.registeredResource;
        NV_ENC_CREATE_BITSTREAM_BUFFER b{};b.version=NV_ENC_CREATE_BITSTREAM_BUFFER_VER;
        nv(f.nvEncCreateBitstreamBuffer(session,&b));output=b.bitstreamBuffer;
        picture.version=NV_ENC_PIC_PARAMS_VER;picture.inputWidth=p.width;picture.inputHeight=p.height;
        picture.pictureStruct=NV_ENC_PIC_STRUCT_FRAME;picture.outputBitstream=output;
    }
    void submit(HANDLE pipe)override{
        NV_ENC_MAP_INPUT_RESOURCE map{};map.version=NV_ENC_MAP_INPUT_RESOURCE_VER;map.registeredResource=resource;
        nv(f.nvEncMapInputResource(session,&map));
        picture.inputBuffer=map.mappedResource;picture.bufferFmt=map.mappedBufferFmt;picture.inputTimeStamp=packets.index;
        NV_ENC_LOCK_BITSTREAM lock{};lock.version=NV_ENC_LOCK_BITSTREAM_VER;lock.outputBitstream=output;
        try{
            nv(f.nvEncEncodePicture(session,&picture));
            nv(f.nvEncLockBitstream(session,&lock));
            try{packets.send(pipe,lock.bitstreamBufferPtr,lock.bitstreamSizeInBytes);}
            catch(...){f.nvEncUnlockBitstream(session,output);throw;}
            nv(f.nvEncUnlockBitstream(session,output));
        }catch(...){f.nvEncUnmapInputResource(session,map.mappedResource);throw;}
        nv(f.nvEncUnmapInputResource(session,map.mappedResource));
    }
    void finish(HANDLE)override{
        NV_ENC_PIC_PARAMS eos{};eos.version=NV_ENC_PIC_PARAMS_VER;eos.encodePicFlags=NV_ENC_PIC_FLAG_EOS;
        nv(f.nvEncEncodePicture(session,&eos));
    }
};
void vpl(mfxStatus s){if(s<0)throw int(s);}
struct Intel final:GpuEncoder {
    Module dll{L"libvpl.dll"};
#define VPL(name) decltype(&name) name##Fn=dll.proc<decltype(&name)>(#name)
    VPL(MFXLoad);VPL(MFXUnload);VPL(MFXCreateConfig);VPL(MFXSetConfigFilterProperty);
    VPL(MFXCreateSession);VPL(MFXClose);VPL(MFXVideoCORE_SetHandle);VPL(MFXVideoENCODE_Init);
    VPL(MFXVideoENCODE_Close);VPL(MFXVideoENCODE_EncodeFrameAsync);VPL(MFXVideoCORE_SyncOperation);
    VPL(MFXVideoCORE_SetFrameAllocator);
#undef VPL
    mfxFrameAllocator allocator{};
    mfxFrameSurface1 input{};
    mfxLoader loader{};
    mfxSession session{};
    std::vector<BYTE> bytes;
    Packets packets;
    ~Intel(){
        if(session){
            MFXVideoENCODE_CloseFn(session);
            MFXCloseFn(session);
        }
        if(loader)MFXUnloadFn(loader);
    }
    void init(const Encoding& e,Picture p,ID3D11Device* device,ID3D11Texture2D* texture){
        loader=MFXLoadFn();if(!loader)throw E_FAIL;
        auto filter=[&](const char* key,mfxU32 value){
            mfxVariant v{};v.Type=MFX_VARIANT_TYPE_U32;v.Data.U32=value;
            vpl(MFXSetConfigFilterPropertyFn(MFXCreateConfigFn(loader),reinterpret_cast<const mfxU8*>(key),v));
        };
        filter("mfxImplDescription.Impl",MFX_IMPL_TYPE_HARDWARE);
        filter("mfxImplDescription.AccelerationMode",MFX_ACCEL_MODE_VIA_D3D11);
        filter("mfxImplDescription.ApiVersion.Version",2u<<16);
        vpl(MFXCreateSessionFn(loader,0,&session));
        vpl(MFXVideoCORE_SetHandleFn(session,MFX_HANDLE_D3D11_DEVICE,device));
        // External video memory only. No oneVPL surface pool, CPU mapping or upload.
        allocator.pthis=texture;
        allocator.GetHDL=[](mfxHDL expected,mfxMemId id,mfxHDL* dst){
            if(id!=expected||!dst)return MFX_ERR_INVALID_HANDLE;
            auto tex=static_cast<ID3D11Texture2D*>(id);
            tex->AddRef();
            *reinterpret_cast<mfxHDLPair*>(dst)={tex,nullptr};
            return MFX_ERR_NONE;
        };
        allocator.Lock=allocator.Unlock=[](mfxHDL,mfxMemId,mfxFrameData*){return MFX_ERR_UNSUPPORTED;};
        allocator.Alloc=[](mfxHDL,mfxFrameAllocRequest*,mfxFrameAllocResponse*){return MFX_ERR_UNSUPPORTED;};
        allocator.Free=[](mfxHDL,mfxFrameAllocResponse*){return MFX_ERR_NONE;};
        vpl(MFXVideoCORE_SetFrameAllocatorFn(session,&allocator));
        mfxVideoParam params{};params.AsyncDepth=1;params.IOPattern=MFX_IOPATTERN_IN_VIDEO_MEMORY;
        auto& c=params.mfx;
        c.CodecId=e.codec==0?MFX_CODEC_AVC:e.codec==1?MFX_CODEC_HEVC:MFX_CODEC_AV1;
        c.TargetUsage=e.fast?7:4;c.RateControlMethod=MFX_RATECONTROL_ICQ;c.ICQQuality=mfxU16(levels[e.quality]);
        c.GopRefDist=1;c.GopPicSize=mfxU16(std::lround(p.fps*2));
        auto& i=c.FrameInfo;i.FourCC=MFX_FOURCC_NV12;i.ChromaFormat=MFX_CHROMAFORMAT_YUV420;
        i.PicStruct=MFX_PICSTRUCT_PROGRESSIVE;
        const int mask=e.codec==1?31:15;
        i.Width=mfxU16((p.width+mask)&~mask);i.Height=mfxU16((p.height+mask)&~mask);
        i.CropW=mfxU16(p.width);i.CropH=mfxU16(p.height);
        i.FrameRateExtN=mfxU32(std::lround(p.fps*1000000));i.FrameRateExtD=1000000;
        mfxExtAV1BitstreamParam av1{};
        mfxExtVideoSignalInfo signal{};
        signal.Header={MFX_EXTBUFF_VIDEO_SIGNAL_INFO,sizeof(signal)};
        signal.VideoFormat=5;signal.ColourDescriptionPresent=1;
        signal.ColourPrimaries=signal.TransferCharacteristics=signal.MatrixCoefficients=1;
        mfxExtBuffer* ext[]={&signal.Header,&av1.Header};
        params.ExtParam=ext;params.NumExtParam=1;
        if(e.codec==2){
            packets.pic=p;av1.Header={MFX_EXTBUFF_AV1_BITSTREAM_PARAM,sizeof(av1)};
            av1.WriteIVFHeaders=MFX_CODINGOPTION_OFF;params.NumExtParam=2;
        }
        vpl(MFXVideoENCODE_InitFn(session,&params));
        input.Info=i;input.Data.MemId=texture;
        bytes.resize(size_t(p.width)*p.height*2+1024*1024);
    }
    bool encode(mfxFrameSurface1* surface,HANDLE pipe){
        mfxBitstream bs{};bs.Data=bytes.data();bs.MaxLength=mfxU32(bytes.size());
        mfxSyncPoint sync{};
        for(int retry=0;;++retry){
            auto s=MFXVideoENCODE_EncodeFrameAsyncFn(session,nullptr,surface,&bs,&sync);
            if(s==MFX_ERR_MORE_DATA)return false;
            if(s==MFX_WRN_DEVICE_BUSY&&retry<2000){Sleep(1);continue;}
            vpl(s);if(!sync)throw E_FAIL;
            break;
        }
        if(MFXVideoCORE_SyncOperationFn(session,sync,30000)!=MFX_ERR_NONE)throw E_FAIL;
        packets.send(pipe,bs.Data+bs.DataOffset,bs.DataLength);
        return true;
    }
    void submit(HANDLE pipe)override{
        // The next VideoProcessorBlt may reuse this texture only after completion.
        if(!encode(&input,pipe)||input.Data.Locked)throw E_FAIL;
    }
    void finish(HANDLE pipe)override{while(encode(nullptr,pipe)){}}
};
}
std::unique_ptr<GpuEncoder> GpuEncoder::open(const Encoding& e,Picture p,ID3D11Device* device,ID3D11Texture2D* texture){
    std::unique_ptr<GpuEncoder> result;
    if(e.device==1){
        auto n=std::make_unique<Nvidia>();n->init(e,p,device,texture);result=std::move(n);
    }else{
        auto q=std::make_unique<Intel>();q->init(e,p,device,texture);result=std::move(q);
    }
    return result;
}
}
