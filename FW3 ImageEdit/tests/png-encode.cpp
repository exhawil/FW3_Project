#include "../document.hpp"
#include "../selection.hpp"
#include <fstream>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <vector>

using namespace edit;
using Microsoft::WRL::ComPtr;
using Clock=std::chrono::steady_clock;
static void check(HRESULT hr) {
    if(FAILED(hr)) throw HResultError(hr,"PNG probe");
}

static size_t encode(IWICImagingFactory* factory,const Image& image,int filter,bool rgb) {
    ComPtr<IStream> stream;
    check(CreateStreamOnHGlobal(nullptr,TRUE,&stream));
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> props;
    check(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder));
    check(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache));
    check(encoder->CreateNewFrame(&frame,&props));
    if(filter) {
        PROPBAG2 option{};
        option.pstrName=const_cast<wchar_t*>(L"FilterOption");
        VARIANT value{};
        value.vt=VT_UI1;
        value.bVal=BYTE(filter);
        check(props->Write(1,&option,&value));
    }
    check(frame->Initialize(props.Get()));
    check(frame->SetSize(image.width,image.height));
    auto format=rgb?GUID_WICPixelFormat24bppBGR:GUID_WICPixelFormat32bppBGRA;
    check(frame->SetPixelFormat(&format));
    const UINT stride=UINT(image.width)*(rgb?3:4);
    const int rows=std::min(64,image.height);
    std::vector<BYTE> temp(rgb?size_t(stride)*rows:0);
    for(int y=0;y<image.height;y+=rows) {
        const UINT count=std::min(rows,image.height-y);
        const auto* input=image.row(y);
        if(rgb) for(size_t i=0;i<size_t(count)*image.width;++i) {
            temp[3*i]=BYTE(input[i]);temp[3*i+1]=BYTE(input[i]>>8);temp[3*i+2]=BYTE(input[i]>>16);
        }
        check(frame->WritePixels(count,stride,stride*count,rgb?temp.data():reinterpret_cast<BYTE*>(const_cast<Pixel*>(input))));
    }
    check(frame->Commit());check(encoder->Commit());
    STATSTG stat{};
    check(stream->Stat(&stat,STATFLAG_NONAME));
    return size_t(stat.cbSize.QuadPart);
}

static void compare(const Image& expected,const Image& actual) {
    if(expected.width!=actual.width||expected.height!=actual.height||
       !std::equal(expected.row(0),expected.row(0)+expected.count(),actual.row(0)))
        throw std::runtime_error("Decoded PNG pixels differ");
}

static void verify_png() {
    namespace fs=std::filesystem;
    const auto path=fs::temp_directory_path()/(L"fw3-png-"+std::to_wstring(GetCurrentProcessId())+L".png");
    auto image=allocate(1027,521);
    for(size_t i=0;i<image->count();++i) image->row(0)[i]=0xff000000u|Pixel(i*238109u);
    const auto verify=[&](const Image& expected,int colorType) {
        std::ifstream file(path,std::ios::binary);
        if(file.seekg(25).get()!=colorType) throw std::runtime_error("Unexpected PNG color type");
        file.close();
        compare(expected,*load(path));
        fs::remove(path);
    };
    const auto direct=[&](int colorType) {
        save(*image,path,Format::png,false);
        verify(*image,colorType);
    };
    direct(2);
    auto& last=image->row(0)[image->count()-1];
    last=0xfe62718c;
    direct(6);
    last=0x0062718c;
    direct(6);
    Selection selection{{3,1,1024,516}};
    PixelExtraction crop{*image,&selection};
    auto expected=allocate(1021,515);
    crop.write(expected->row(0));
    save(crop,path,Format::png,false);
    verify(*expected,2);
    selection.storage=selection.bounds;
    selection.mask.assign(expected->count(),1);
    selection.mask.back()=0;
    crop.write(expected->row(0));
    save(crop,path,Format::png,false);
    verify(*expected,6);
    last|=0xff000000;
    auto doc=make_document(image);
    auto mask=create(image->width,image->height,0xffffffffu);
    mask->row(520)[1026]=0xfeffffff;
    doc.current().mask=mask;
    PixelExtraction masked{*image,nullptr,&doc.current()};
    auto full=allocate(image->width,image->height);
    masked.write(full->row(0));
    save(masked,path,Format::png,false);
    verify(*full,6);
    doc.layers.push_back({L"wash",create(image->width,image->height,0x28995566),{10,0,1010,510}});
    save_composite(doc,path,Format::png,false,{});
    verify(*composite(doc),6);
    doc.layers.front().maskEnabled=false;
    for(unsigned mode=0;mode<unsigned(Blend::count);++mode) {
        doc.layers.back().blend=Blend(mode);
        save_composite(doc,path,Format::png,false,{});
        const auto result=composite(doc);
        verify(*result,2);
    }
    doc.layers.front().visible=false;
    save_composite(doc,path,Format::png,false,{});
    verify(*composite(doc),6);
    doc.layers.front().visible=true;
    doc.layers.front().content.left=1;
    save_composite(doc,path,Format::png,false,{});
    verify(*composite(doc),6);
    doc.layers.front().content=image->bounds();
    doc.layers.front().opacity=99;
    save_composite(doc,path,Format::png,false,{});
    verify(*composite(doc),6);
    std::puts("PNG round-trips passed for opaque, tail alpha, crop, hole, mask, all blends, hidden, partial and opacity.");
}

int wmain(int argc,wchar_t** argv) try {
    Apartment com(COINIT_MULTITHREADED);
    if(argc==1){verify_png();return 0;}
    if(argc==4&&std::wstring_view(argv[1])==L"--compare") {
        compare(*load(argv[2]),*load(argv[3]));
        return 0;
    }
    ComPtr<IWICImagingFactory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)));
    for(int arg=1;arg<argc;++arg) {
        auto image=load(argv[arg]);
        bool opaque=std::all_of(image->row(0),image->row(0)+image->count(),[](Pixel p){return (p>>24)==255;});
        std::printf("input %d %dx%d\n",arg,image->width,image->height);
        for(int rgb=0;rgb<=int(opaque);++rgb) for(int filter:{0,1,2,3,5}) {
            auto start=Clock::now();
            auto bytes=encode(factory.Get(),*image,filter,rgb!=0);
            std::printf("%s filter %d %.1f ms %zu bytes\n",rgb?"RGB":"RGBA",filter,
                std::chrono::duration<double,std::milli>(Clock::now()-start).count(),bytes);
            std::fflush(stdout);
        }
    }
    return 0;
} catch(const std::exception& error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
