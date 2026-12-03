#include "codec.hpp"
#include "document.hpp"
#include "Fw3Save.hpp"
#include "raster_simd.hpp"
#include "selection.hpp"
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <stdexcept>
#include <cstdio>
#include <cstring>

namespace edit {
namespace {
using Microsoft::WRL::ComPtr;
std::string error_text(HRESULT hr,const char* step) {
    char message[128]{};
    sprintf_s(message, "%s (0x%08lX)", step, static_cast<unsigned long>(hr));
    return message;
}

void check(HRESULT hr, const char* step) {
    if (FAILED(hr)) throw HResultError(hr,step);
}

ComPtr<IWICImagingFactory> factory() {
    ComPtr<IWICImagingFactory> codec;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                           IID_PPV_ARGS(&codec)), "Initialize Windows codecs");
    return codec;
}

std::vector<BYTE> profile_bytes(IWICColorContext& context) {
    UINT bytes{};
    if(FAILED(context.GetProfileBytes(0,nullptr,&bytes))||!bytes||bytes>4*1024*1024) return {};
    std::vector<BYTE> data(bytes);
    if(FAILED(context.GetProfileBytes(bytes,data.data(),&bytes))||bytes!=data.size()) return {};
    return data;
}

ComPtr<IWICColorContext> srgb_context(IWICImagingFactory& codec) {
    static const auto directory=[] {
        wchar_t buffer[MAX_PATH]{};
        const auto length=GetSystemDirectoryW(buffer,MAX_PATH);
        return length&&length<MAX_PATH?std::filesystem::path(buffer)/L"spool/drivers/color":std::filesystem::path{};
    }();
    if(directory.empty()) return {};
    const auto path=directory/L"sRGB Color Space Profile.icm";
    ComPtr<IWICColorContext> profile;
    if(FAILED(codec.CreateColorContext(&profile))||FAILED(profile->InitializeFromFilename(path.c_str()))) return {};
    return profile;
}

ComPtr<IWICColorTransform> srgb_conversion(IWICImagingFactory& codec,IWICBitmapFrameDecode& frame) {
    UINT count{};
    if(FAILED(frame.GetColorContexts(0,nullptr,&count))||!count||count>16) return {};
    std::vector<ComPtr<IWICColorContext>> contexts(count);
    std::vector<IWICColorContext*> pointers(count);
    for(UINT i=0;i<count;++i) {
        if(FAILED(codec.CreateColorContext(&contexts[i]))) return {};
        pointers[i]=contexts[i].Get();
    }
    if(FAILED(frame.GetColorContexts(count,pointers.data(),&count))||count>pointers.size()) return {};
    for(UINT i=0;i<count;++i) {
        WICColorContextType type{};
        if(FAILED(contexts[i]->GetType(&type))||type!=WICColorContextProfile) continue;
        const auto source=profile_bytes(*contexts[i].Get());
        if(source.empty()) continue;
        const auto target=srgb_context(codec);
        if(!target||source==profile_bytes(*target.Get())) return {};
        ComPtr<IWICColorTransform> transform;
        if(SUCCEEDED(codec.CreateColorTransformer(&transform))&&SUCCEEDED(transform->Initialize(&frame,
            contexts[i].Get(),target.Get(),GUID_WICPixelFormat32bppBGRA))) return transform;
    }
    return {};
}

ComPtr<IWICBitmapDecoder> decoder(IWICImagingFactory* codec, const std::filesystem::path& path) {
    ComPtr<IWICBitmapDecoder> result;
    check(codec->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                           WICDecodeMetadataCacheOnDemand, &result), "Open image");
    return result;
}

unsigned metadata_number(IWICMetadataQueryReader* reader,const wchar_t* name,VARTYPE type,unsigned fallback=0) {
    PROPVARIANT value{};
    unsigned result=fallback;
    if(SUCCEEDED(reader->GetMetadataByName(name,&value))&&value.vt==type) {
        if(type==VT_UI2) result=value.uiVal;
        else if(type==VT_UI1) result=value.bVal;
        else if(type==VT_BOOL) result=value.boolVal!=VARIANT_FALSE;
    }
    PropVariantClear(&value);
    return result;
}

unsigned exif_orientation(const GUID& container,IWICBitmapFrameDecode* frame) {
    const auto tag=container==GUID_ContainerFormatJpeg?L"/app1/ifd/{ushort=274}":
                   container==GUID_ContainerFormatTiff?L"/ifd/{ushort=274}":nullptr;
    if(!tag) return 1;
    ComPtr<IWICMetadataQueryReader> reader;
    if(FAILED(frame->GetMetadataQueryReader(&reader))) return 1;
    const auto orientation=metadata_number(reader.Get(),tag,VT_UI2,1);
    return orientation>=1&&orientation<=8?orientation:1;
}

struct FrameLayout {
    UINT width{},height{},frameWidth{},frameHeight{};
    UINT left{},top{};
    unsigned orientation=1;
    unsigned disposal{};
    bool hasPadding{},transparent{};
    ComPtr<IWICMetadataQueryReader> gifMetadata;
};

FrameLayout frame_layout(IWICBitmapDecoder& file,IWICBitmapFrameDecode& frame) {
    FrameLayout layout;
    check(frame.GetSize(&layout.frameWidth,&layout.frameHeight),"Read dimensions");
    layout.width=layout.frameWidth;
    layout.height=layout.frameHeight;
    GUID container{};
    if(FAILED(file.GetContainerFormat(&container))) return layout;
    if(container!=GUID_ContainerFormatGif) {
        layout.orientation=exif_orientation(container,&frame);
        return layout;
    }
    if(FAILED(file.GetMetadataQueryReader(&layout.gifMetadata))) return layout;
    const UINT width=metadata_number(layout.gifMetadata.Get(),L"/logscrdesc/Width",VT_UI2);
    const UINT height=metadata_number(layout.gifMetadata.Get(),L"/logscrdesc/Height",VT_UI2);
    if(!width||!height) return layout;
    layout.width=width;
    layout.height=height;
    ComPtr<IWICMetadataQueryReader> reader;
    if(SUCCEEDED(frame.GetMetadataQueryReader(&reader))) {
        layout.left=metadata_number(reader.Get(),L"/imgdesc/Left",VT_UI2);
        layout.top=metadata_number(reader.Get(),L"/imgdesc/Top",VT_UI2);
        layout.disposal=metadata_number(reader.Get(),L"/grctlext/Disposal",VT_UI1);
        layout.transparent=metadata_number(reader.Get(),L"/grctlext/TransparencyFlag",VT_BOOL)!=0;
    }
    if(layout.left>=width||layout.top>=height) throw std::invalid_argument("GIF frame is outside the canvas");
    layout.frameWidth=std::min(layout.frameWidth,width-layout.left);
    layout.frameHeight=std::min(layout.frameHeight,height-layout.top);
    layout.hasPadding=layout.left||layout.top||layout.frameWidth!=width||layout.frameHeight!=height;
    return layout;
}

Pixel gif_background(IWICImagingFactory& codec,IWICBitmapDecoder& file,IWICMetadataQueryReader& metadata) {
    if(!metadata_number(&metadata,L"/logscrdesc/GlobalColorTableFlag",VT_BOOL)) return 0;
    const auto index=metadata_number(&metadata,L"/logscrdesc/BackgroundColorIndex",VT_UI1,256);
    ComPtr<IWICPalette> palette;
    WICColor colors[256];
    UINT count{};
    if(FAILED(codec.CreatePalette(&palette))||FAILED(file.CopyPalette(palette.Get()))||
       FAILED(palette->GetColors(UINT(std::size(colors)),colors,&count))||index>=count) return 0;
    return colors[index]|0xff000000u;
}

struct Output {
    PixelExtraction pixels;
    Format format;
    JpegOptions jpeg{};
    bool mask{};
};

struct Scanlines {
    const PixelExtraction& input;
    RECT area=input.bounds();
    int width=area.right-area.left;
    int height=area.bottom-area.top;
    bool direct=width==input.source.width&&(!input.selection||input.selection->mask.empty())&&
        (!input.layer||!input.layer->effective_mask());
    std::vector<Pixel> buffer;
    const Pixel* read(int top,int count) {
        if(direct) return input.source.row(area.top+top);
        buffer.resize(size_t(width)*count);
        input.write_rows(buffer.data(),top,count);
        return buffer.data();
    }
};

void encode_jpeg_row(const Pixel* source,BYTE* dest,int width,Pixel background,__m128i backdrop) {
    const auto zero=_mm_setzero_si128(),opaque=_mm_set1_epi32(255);
    int x=0;
    for(;x+4<=width;x+=4,dest+=12) {
        auto pixels=_mm_loadu_si128(reinterpret_cast<const __m128i*>(source+x));
        if(_mm_movemask_epi8(_mm_cmpeq_epi32(_mm_srli_epi32(pixels,24),opaque))!=0xffff) {
            const auto low=blend_bgra16_over_opaque(_mm_unpacklo_epi8(pixels,zero),backdrop);
            const auto high=blend_bgra16_over_opaque(_mm_unpackhi_epi8(pixels,zero),backdrop);
            pixels=_mm_packus_epi16(low,high);
        }
        const Pixel a=_mm_cvtsi128_si32(pixels);
        const Pixel b=_mm_cvtsi128_si32(_mm_srli_si128(pixels,4));
        const Pixel c=_mm_cvtsi128_si32(_mm_srli_si128(pixels,8));
        const Pixel d=_mm_cvtsi128_si32(_mm_srli_si128(pixels,12));
        // Drop the alpha bytes from four BGRA pixels to produce 12 packed BGR bytes.
        const Pixel bgr[]{(a&0xffffffu)|(b<<24),((b>>8)&0xffffu)|(c<<16),((c>>16)&0xffu)|(d<<8)};
        std::memcpy(dest,bgr,sizeof(bgr));
    }
    for(;x<width;++x) {
        const auto p=source[x],alpha=p>>24;
        for(unsigned bit=0;bit<24;bit+=8) {
            const auto c=(p>>bit)&255u;
            const auto matte=(background>>bit)&255u;
            *dest++=BYTE((c*alpha+matte*(255-alpha)+127)/255);
        }
    }
}

HRESULT write(IStream* stream, void* raw) {
    const auto& [input,format,jpeg,mask] = *static_cast<Output*>(raw);
    Scanlines source{input};
    const auto codec = factory();
    const GUID& container = format == Format::png ? GUID_ContainerFormatPng :
                            format == Format::jpeg ? GUID_ContainerFormatJpeg :
                            format == Format::tiff ? GUID_ContainerFormatTiff : GUID_ContainerFormatBmp;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> properties;
    check(codec->CreateEncoder(container, nullptr, &encoder), "Create encoder");
    check(encoder->Initialize(stream, WICBitmapEncoderNoCache), "Initialize encoder");
    check(encoder->CreateNewFrame(&frame, &properties), "Create output frame");
    if (format == Format::jpeg) {
        PROPBAG2 option{};
        option.pstrName = const_cast<wchar_t*>(L"ImageQuality");
        VARIANT value{};
        value.vt = VT_R4;
        value.fltVal = float(jpeg.quality)/100.0f;
        check(properties->Write(1, &option, &value), "Set JPEG quality");
    } else if (format == Format::bmp&&!mask) {
        PROPBAG2 option{};
        option.pstrName = const_cast<wchar_t*>(L"EnableV5Header32bppBGRA");
        VARIANT value{};
        value.vt = VT_BOOL;
        value.boolVal = VARIANT_TRUE;
        check(properties->Write(1, &option, &value), "Enable BMP alpha");
    }
    check(frame->Initialize(properties.Get()), "Initialize output frame");
    check(frame->SetSize(UINT(source.width), UINT(source.height)), "Set output size");
    const auto maskFormat=format==Format::bmp?GUID_WICPixelFormat8bppIndexed:GUID_WICPixelFormat8bppGray;
    WICPixelFormatGUID pixels=mask?maskFormat:format==Format::jpeg?GUID_WICPixelFormat24bppBGR:
        GUID_WICPixelFormat32bppBGRA;
    check(frame->SetPixelFormat(&pixels), "Set output format");
    if(!mask&&format!=Format::bmp) {
        const auto profile=srgb_context(*codec.Get());
        if(profile) {
            auto* context=profile.Get();
            check(frame->SetColorContexts(1,&context),"Embed sRGB profile");
        }
    }
    if(mask&&pixels==maskFormat) {
        if(format==Format::bmp) {
            ComPtr<IWICPalette> palette;
            check(codec->CreatePalette(&palette),"Create grayscale palette");
            WICColor shades[256];
            for(UINT i=0;i<256;++i) shades[i]=0xff000000u|i*0x010101u;
            check(palette->InitializeCustom(shades,256),"Initialize grayscale palette");
            check(frame->SetPalette(palette.Get()),"Set grayscale palette");
        }
        constexpr int batchRows=64;
        const UINT stride=UINT(source.width);
        std::vector<BYTE> rows(size_t(stride)*std::min(batchRows,source.height));
        for(int top=0;top<source.height;top+=batchRows) {
            const UINT count=UINT(std::min(batchRows,source.height-top));
            const UINT bytes=stride*count;
            const auto alphaSource=source.read(top,int(count));
            UINT i=0;
            for(;i+16<=bytes;i+=16)
                _mm_storeu_si128(reinterpret_cast<__m128i*>(rows.data()+i),packed_alpha16(alphaSource+i));
            for(;i<bytes;++i) rows[i]=BYTE(alphaSource[i]>>24);
            check(frame->WritePixels(count,stride,bytes,rows.data()),"Encode mask pixels");
        }
    } else if(pixels==GUID_WICPixelFormat32bppBGRA&&!mask) {
        const UINT stride=UINT(source.width)*sizeof(Pixel);
        // The native BMP encoder is substantially faster when given one frame-sized batch.
        const int batchRows=source.direct||format==Format::bmp?source.height:64;
        for(int top=0;top<source.height;top+=batchRows) {
            const int count=std::min(batchRows,source.height-top);
            const auto* rows=reinterpret_cast<const BYTE*>(source.read(top,count));
            check(frame->WritePixels(UINT(count),stride,stride*UINT(count),const_cast<BYTE*>(rows)),"Encode pixels");
        }
    } else if(pixels==GUID_WICPixelFormat24bppBGR&&!mask) {
        constexpr int batchRows = 32;
        const UINT stride = UINT(source.width) * 3;
        const auto backdrop=_mm_unpacklo_epi8(_mm_set1_epi32(int(jpeg.background)),_mm_setzero_si128());
        std::vector<BYTE> rows(size_t(stride) * batchRows);
        for (int top = 0; top < source.height; top += batchRows) {
            const int count = std::min(batchRows, source.height - top);
            const auto inputRows=source.read(top,count);
            for(int y=0;y<count;++y)
                encode_jpeg_row(inputRows+size_t(y)*source.width,rows.data()+size_t(y)*stride,
                    source.width,jpeg.background,backdrop);
            check(frame->WritePixels(UINT(count), stride, stride * UINT(count), rows.data()), "Encode JPEG pixels");
        }
    } else {
        throw std::runtime_error("Encoder did not accept the requested color format");
    }
    check(frame->Commit(), "Commit frame");
    check(encoder->Commit(), "Commit image");
    return S_OK;
}
}

HResultError::HResultError(HRESULT result,const char* step):
    std::runtime_error(error_text(result,step)),result(result) {}

Apartment::Apartment(DWORD mode) { check(CoInitializeEx(nullptr, mode), "Initialize COM"); }
Apartment::~Apartment() { CoUninitialize(); }

Info inspect(const std::filesystem::path& path) {
    const auto codec = factory();
    const auto file = decoder(codec.Get(), path);
    Info result;
    ComPtr<IWICBitmapFrameDecode> frame;
    check(file->GetFrameCount(&result.frames), "Read frame count");
    check(file->GetFrame(0, &frame), "Read first frame");
    const auto layout=frame_layout(*file.Get(),*frame.Get());
    result.width=layout.orientation>=5?layout.height:layout.width;
    result.height=layout.orientation>=5?layout.width:layout.height;
    return result;
}

static void decode_frame_into(IWICImagingFactory& codec,IWICBitmapFrameDecode& frame,const FrameLayout& layout,
                              Image& result,std::vector<Pixel>* overlay=nullptr) {
    ComPtr<IWICBitmapSource> converter=srgb_conversion(codec,frame);
    if(!converter) {
        ComPtr<IWICFormatConverter> format;
        check(codec.CreateFormatConverter(&format), "Create pixel converter");
        check(format->Initialize(&frame, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone,
                                 nullptr, 0, WICBitmapPaletteTypeCustom), "Convert to BGRA");
        converter=std::move(format);
    }
    if(overlay) {
        constexpr UINT batch=64;
        const UINT stride=layout.frameWidth*sizeof(Pixel);
        overlay->resize(size_t(layout.frameWidth)*std::min(batch,layout.frameHeight));
        for(UINT top=0;top<layout.frameHeight;top+=batch) {
            const UINT rows=std::min(batch,layout.frameHeight-top);
            const WICRect rect{0,INT(top),INT(layout.frameWidth),INT(rows)};
            check(converter->CopyPixels(&rect,stride,rows*stride,reinterpret_cast<BYTE*>(overlay->data())),
                "Decode GIF frame pixels");
            for(UINT y=0;y<rows;++y) {
                const auto* source=overlay->data()+size_t(y)*layout.frameWidth;
                auto* dest=result.row(int(layout.top+top+y))+layout.left;
                for(UINT x=0;x<layout.frameWidth;++x) if(source[x]>>24) dest[x]=source[x];
            }
        }
        return;
    }
    const WICRect framePixels{0,0,INT(layout.frameWidth),INT(layout.frameHeight)};
    const size_t offset=size_t(layout.top)*layout.width+layout.left;
    check(converter->CopyPixels(&framePixels,result.stride(),UINT((result.count()-offset)*sizeof(Pixel)),
                                reinterpret_cast<BYTE*>(result.pixels.get()+offset)), "Decode pixels");
}

static std::shared_ptr<Image> decode_gif_at(IWICImagingFactory& codec,IWICBitmapDecoder& file,UINT index,
                                          ComPtr<IWICBitmapFrameDecode> frame,FrameLayout layout) {
    const auto background=gif_background(codec,file,*layout.gifMetadata.Get());
    const UINT width=layout.width,height=layout.height;
    const Pixel initial=layout.transparent?0:background;
    auto result=create(int(width),int(height),!layout.hasPadding&&layout.disposal!=3?0:initial);
    std::vector<Pixel> overlay;
    for(UINT i=0;;++i) {
        if(i) {
            frame.Reset();
            check(file.GetFrame(i,&frame),"Read GIF frame");
            layout=frame_layout(file,*frame.Get());
            if(layout.width!=width||layout.height!=height) throw std::runtime_error("GIF canvas changed between frames");
        }
        if(i==index) {
            decode_frame_into(codec,*frame.Get(),layout,*result,layout.transparent?&overlay:nullptr);
            return result;
        }
        // Disposed frames have no surviving image pixels at the requested frame.
        if(layout.disposal==2) {
            const auto color=layout.transparent?0:background;
            for(UINT y=layout.top;y<layout.top+layout.frameHeight;++y)
                std::fill_n(result->row(int(y))+layout.left,layout.frameWidth,color);
        } else if(layout.disposal!=3) {
            decode_frame_into(codec,*frame.Get(),layout,*result,i&&layout.transparent?&overlay:nullptr);
        }
    }
}

static std::shared_ptr<Image> decode(IWICImagingFactory* codec,IWICBitmapDecoder* file,UINT* frames,UINT index=0) {
    if(frames||index) {
        UINT count{};
        check(file->GetFrameCount(&count),"Read frame count");
        if(frames) *frames=count;
        if(index>=count) throw std::invalid_argument("Frame number out of range");
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    check(file->GetFrame(index,&frame),"Read image frame");
    auto layout=frame_layout(*file,*frame.Get());
    if(index&&layout.gifMetadata) {
        frame.Reset();
        check(file->GetFrame(0,&frame),"Read first GIF frame");
        layout=frame_layout(*file,*frame.Get());
        return decode_gif_at(*codec,*file,index,std::move(frame),std::move(layout));
    }
    if(layout.width>maxSide||layout.height>maxSide) throw std::invalid_argument("Image exceeds the size limit");
    auto result=allocate(int(layout.width),int(layout.height));
    if(layout.hasPadding&&!layout.transparent) {
        if(const auto background=gif_background(*codec,*file,*layout.gifMetadata.Get())) {
            for(UINT y=0;y<layout.height;++y) {
                auto row=result->row(int(y));
                if(y<layout.top||y>=layout.top+layout.frameHeight) std::fill_n(row,layout.width,background);
                else {
                    std::fill_n(row,layout.left,background);
                    std::fill(row+layout.left+layout.frameWidth,row+layout.width,background);
                }
            }
        }
    }
    decode_frame_into(*codec,*frame.Get(),layout,*result);
    const auto orientation=layout.orientation;
    if(orientation>=5)
        return transpose_pixels(*result,orientation==6||orientation==7,orientation>=7);
    // The decoder just allocated these pixels, so a mirror can run in place.
    if(orientation==2)
        for(int y=0;y<result->height;++y)
            std::reverse(result->row(y),result->row(y)+result->width);
    else if(orientation==3)
        std::reverse(result->pixels.get(),result->pixels.get()+result->count());
    else if(orientation==4)
        for(int y=0;y<result->height/2;++y)
            std::swap_ranges(result->row(y),result->row(y)+result->width,result->row(result->height-1-y));
    return result;
}

std::shared_ptr<Image> load(const std::filesystem::path& path, UINT* frames) {
    const auto codec=factory();
    const auto file=decoder(codec.Get(),path);
    return decode(codec.Get(),file.Get(),frames);
}

std::shared_ptr<Image> load_frame(const std::filesystem::path& path,UINT index) {
    const auto codec=factory();
    const auto file=decoder(codec.Get(),path);
    return decode(codec.Get(),file.Get(),nullptr,index);
}

std::shared_ptr<Image> load_memory(const BYTE* bytes,UINT size) {
    const auto codec=factory();
    ComPtr<IWICStream> stream;
    check(codec->CreateStream(&stream),"Open memory image");
    check(stream->InitializeFromMemory(const_cast<BYTE*>(bytes),size),"Read memory image");
    ComPtr<IWICBitmapDecoder> file;
    check(codec->CreateDecoderFromStream(stream.Get(),nullptr,WICDecodeMetadataCacheOnLoad,&file),"Decode memory image");
    return decode(codec.Get(),file.Get(),nullptr);
}

std::shared_ptr<Image> resize_export(std::shared_ptr<Image> image,SIZE size) {
    if(!size.cx&&!size.cy) return image;
    if(!size_valid(size.cx,size.cy)) throw std::invalid_argument("Invalid export size");
    if(image->width==size.cx&&image->height==size.cy) return image;
    Operation resize;
    resize.kind=Kind::resize;
    resize.width=size.cx;resize.height=size.cy;resize.quality=true;
    return transform(image,resize);
}

std::shared_ptr<Image> fit_preview(std::shared_ptr<Image> image,SIZE limits) {
    const double scale=std::min({1.,double(limits.cx)/image->width,double(limits.cy)/image->height});
    return resize_export(image,{std::max(1L,LONG(std::lround(image->width*scale))),
                               std::max(1L,LONG(std::lround(image->height*scale)))});
}

ExportPreview jpeg_preview(std::shared_ptr<Image> image,ExportPreset preset,SIZE previewSize) {
    image=resize_export(std::move(image),{preset.width,preset.height});
    ComPtr<IStream> stream;
    check(CreateStreamOnHGlobal(nullptr,TRUE,&stream),"Create JPEG preview stream");
    Output parameters{{*image},Format::jpeg,{preset.quality}};
    check(write(stream.Get(),&parameters),"Encode JPEG preview");
    STATSTG stats{};
    check(stream->Stat(&stats,STATFLAG_NONAME),"Measure JPEG size");
    LARGE_INTEGER first{};
    check(stream->Seek(first,STREAM_SEEK_SET,nullptr),"Rewind JPEG preview");
    const auto codec=factory();
    ComPtr<IWICBitmapDecoder> file;
    check(codec->CreateDecoderFromStream(stream.Get(),nullptr,WICDecodeMetadataCacheOnDemand,&file),"Read JPEG preview");
    ComPtr<IWICBitmapFrameDecode> frame;
    check(file->GetFrame(0,&frame),"Read JPEG frame");
    const auto scale=std::min({1.,double(previewSize.cx)/image->width,double(previewSize.cy)/image->height});
    const auto w=std::max(1,int(std::lround(image->width*scale))),h=std::max(1,int(std::lround(image->height*scale)));
    ComPtr<IWICBitmapScaler> scaler;
    check(codec->CreateBitmapScaler(&scaler),"Create JPEG preview scaler");
    check(scaler->Initialize(frame.Get(),w,h,WICBitmapInterpolationModeFant),"Scale JPEG preview");
    ComPtr<IWICFormatConverter> converter;
    check(codec->CreateFormatConverter(&converter),"Create JPEG preview converter");
    check(converter->Initialize(scaler.Get(),GUID_WICPixelFormat32bppBGRA,WICBitmapDitherTypeNone,
        nullptr,0,WICBitmapPaletteTypeCustom),"Prepare JPEG preview colors");
    auto preview=allocate(w,h);
    check(converter->CopyPixels(nullptr,preview->stride(),UINT(preview->count()*sizeof(Pixel)),
        reinterpret_cast<BYTE*>(preview->pixels.get())),"Read JPEG preview pixels");
    return {std::move(preview),stats.cbSize.QuadPart};
}

std::optional<ExportPreset> read_export_preset(unsigned slot) {
    if(slot<1||slot>3) return {};
    const auto name=L"ExportPreset"+std::to_wstring(slot);
    ExportPreset preset;
    if(!fw3::ui::read_setting_data(L"FW3 ImageEdit",name.c_str(),&preset,sizeof(preset))||
       !size_valid(preset.width,preset.height)||preset.quality<0||preset.quality>100||
       preset.format<Format::png||preset.format>Format::tiff) return {};
    return preset;
}

bool write_export_preset(unsigned slot,const ExportPreset& preset) {
    if(slot<1||slot>3||!size_valid(preset.width,preset.height)||preset.quality<0||preset.quality>100||
       preset.format<Format::png||preset.format>Format::tiff) return false;
    const auto name=L"ExportPreset"+std::to_wstring(slot);
    return fw3::ui::write_setting_data(L"FW3 ImageEdit",name.c_str(),&preset,sizeof(preset));
}

Format format_of(const std::filesystem::path& path) {
    const auto ext = path.extension().wstring();
    if (!_wcsicmp(ext.c_str(), L".png")) return Format::png;
    if (!_wcsicmp(ext.c_str(), L".jpg") || !_wcsicmp(ext.c_str(), L".jpeg")) return Format::jpeg;
    if (!_wcsicmp(ext.c_str(), L".bmp")) return Format::bmp;
    if (!_wcsicmp(ext.c_str(), L".tif") || !_wcsicmp(ext.c_str(), L".tiff")) return Format::tiff;
    throw std::invalid_argument("Choose .png, .jpg, .bmp or .tiff");
}

const wchar_t* format_extension(Format format) {
    switch(format) {
    case Format::png:return L".png";
    case Format::jpeg:return L".jpg";
    case Format::bmp:return L".bmp";
    case Format::tiff:return L".tiff";
    case Format::project:return L".fw3edit";
    }
    throw std::invalid_argument("Unknown output format");
}

void save(const Image& image, const std::filesystem::path& path, Format format, bool replace,JpegOptions jpeg) {
    save(PixelExtraction{image},path,format,replace,jpeg);
}

void save(const PixelExtraction& pixels,const std::filesystem::path& path,Format format,bool replace,JpegOptions jpeg) {
    if(format==Format::jpeg&&(jpeg.quality<0||jpeg.quality>100))
        throw std::invalid_argument("JPEG quality must be between 0 and 100");
    fw3::ui::SaveSelection selection{std::filesystem::absolute(path), DWORD(format), replace, {}};
    Output parameters{pixels,format,jpeg};
    check(fw3::ui::write_save_file(selection, write, &parameters), "Save image");
}

void save_mask_image(const Image& mask,const std::filesystem::path& path,Format format,bool replace) {
    if(format!=Format::png&&format!=Format::bmp&&format!=Format::tiff)
        throw std::invalid_argument("Choose PNG, BMP or TIFF for a mask image");
    fw3::ui::SaveSelection selection{std::filesystem::absolute(path),DWORD(format),replace,{}};
    Output parameters{{mask},format,{},true};
    check(fw3::ui::write_save_file(selection,write,&parameters),"Save mask image");
}
}
