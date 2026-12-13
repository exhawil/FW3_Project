#include "composition.hpp"
#include "mpv_runtime.hpp"
#include <d3d11.h>
#include "gpu_encode.hpp"
#include "gpu_reader.hpp"
#include <initguid.h>
#include <d2d1_1.h>
#include <d2d1effects.h>
#include <dwrite.h>
#include <dcomp.h>
#include <d2d1effects_2.h>
#pragma comment(lib,"dcomp.lib")
#include <wrl/client.h>
#include <map>
#include <stdexcept>

namespace fw3::media {
namespace {
using Microsoft::WRL::ComPtr;
using namespace D2D1;
using std::to_wstring;
using Cancel=std::function<bool()>;
void check(HRESULT hr){if(FAILED(hr))throw hr;}
void require(bool b){if(!b)throw E_FAIL;}
struct Handle{
    HANDLE h{};
    ~Handle(){reset();}
    void reset(){if(h&&h!=INVALID_HANDLE_VALUE)CloseHandle(h);h=nullptr;}
};
std::wstring quote(const std::wstring& path){
    require(path.find(L'"')==std::wstring::npos);
    return L"\""+path+L"\"";
}
// Only the two standard handles cross the process boundary. Concurrent
// waveform and thumbnail readers must never keep this stream alive.
struct Pipe {
    Handle process,io;
    bool writing{};
    ~Pipe(){stop();}
    void stop(){
        if(process.h&&WaitForSingleObject(process.h,0)==WAIT_TIMEOUT){
            TerminateProcess(process.h,ERROR_CANCELLED);
            if(writing)WaitForSingleObject(process.h,2000);
        }
        process.reset();io.reset();
    }
    void open(const std::wstring& tool,std::wstring args,bool encode){
        stop();writing=encode;
        SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
        Handle child,sink;
        require(CreatePipe(encode?&child.h:&io.h,encode?&io.h:&child.h,&sa,1024*1024)!=0);
        require(SetHandleInformation(io.h,HANDLE_FLAG_INHERIT,0)!=0);
        sink.h=CreateFileW(L"NUL",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr);
        STARTUPINFOEXW ex{};
        auto& s=ex.StartupInfo;s.cb=sizeof(ex);s.dwFlags=STARTF_USESTDHANDLES;
        s.hStdInput=encode?child.h:sink.h;s.hStdOutput=encode?sink.h:child.h;s.hStdError=sink.h;
        HANDLE handles[]={child.h,sink.h};
        SIZE_T bytes{};
        InitializeProcThreadAttributeList(nullptr,1,0,&bytes);
        std::vector<BYTE> memory(bytes);
        ex.lpAttributeList=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
        auto cmd=quote(tool)+L" -nostdin -v error -n -filter_threads 2 "+args;
        PROCESS_INFORMATION pi{};
        require(InitializeProcThreadAttributeList(ex.lpAttributeList,1,0,&bytes)!=0);
        const bool ok=UpdateProcThreadAttribute(ex.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,handles,sizeof(handles),nullptr,nullptr)&&
            CreateProcessW(tool.c_str(),cmd.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,nullptr,nullptr,&s,&pi);
        DeleteProcThreadAttributeList(ex.lpAttributeList);
        require(ok);CloseHandle(pi.hThread);process.h=pi.hProcess;
    }
    bool read(std::vector<DWORD>& pixels,const Cancel& cancel){
        DWORD bytes=DWORD(pixels.size()*4),done=0;
        while(done<bytes){
            if(cancel())throw E_ABORT;
            DWORD n{};
            if(!ReadFile(io.h,reinterpret_cast<BYTE*>(pixels.data())+done,bytes-done,&n,nullptr)||!n)return false;
            done+=n;
        }
        return true;
    }
};
struct Decoder {
    std::unique_ptr<GpuSource> source;
    bool software{};
    Pipe pipe;
    std::vector<DWORD> buffer;
    ComPtr<ID2D1Bitmap1> bitmap;
    long long last=-1,until=-1;
    int width{},height{};
    void frame(ID2D1DeviceContext* dc,const std::wstring& tool,const Layer& l,double local,int w,int h,double rate,const Cancel& cancel){
        auto frame=std::max(0LL,(long long)floor(local*rate+1e-5));
        if(last==frame&&bitmap&&width==w&&height==h)return;
        if(width!=w||height!=h){bitmap.Reset();width=w;height=h;buffer.resize(size_t(w)*h);}
        if(!bitmap||frame<last||frame-last>std::max(12.,rate*1.5)||frame>=until){
            const double start=frame/rate;
            const auto count=l.reverse?std::max(1,int(std::min(rate*.5,32000000./(w*h*4.)))):INT_MAX;
            until=frame+count;
            const double end=std::min(l.length(),until/rate);
            const auto seek=l.reverse?std::max(l.in,l.out-end*l.tempo):l.in+start*l.tempo;
            const auto length=std::max(1./l.picture.fps,(end-start)*l.tempo);
            auto filter=L"fps="+to_wstring(rate/l.tempo)+L":round=up,scale="+to_wstring(w)+L":"+to_wstring(h)+L":flags=fast_bilinear,format=bgra";
            if(l.reverse)filter+=L",trim=duration="+to_wstring(length)+L",reverse";
            filter+=L",tpad=stop_mode=clone:stop_duration=0.2";
            pipe.open(tool,L"-threads 3 -ss "+to_wstring(seek)+L" -t "+to_wstring(length)+L" -protocol_whitelist file,pipe -i "+
                quote(l.file.native())+L" -map 0:V:0 -an -vf "+filter+L" -threads 1 -f rawvideo pipe:1",false);
            last=frame-1;
        }
        while(last<frame){
            if(!pipe.read(buffer,cancel)){
                require(bitmap&&last>=0&&local>=l.length()-.1);
                return;
            }
            ++last;
        }
        const auto props=BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE));
        if(!bitmap)check(dc->CreateBitmap(SizeU(w,h),buffer.data(),4*w,props,&bitmap));
        else check(bitmap->CopyFromMemory(nullptr,buffer.data(),4*w));
    }
};
constexpr UINT palette[]={0xffffff,0x0a1019,0x60e5c7,0x609cff,0xffcd53,0xff606b,0xb997ff,0xff9538};
struct Canvas{
    ComPtr<ID3D11Device> gpu;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID2D1DeviceContext> dc;
    ComPtr<IDWriteFactory> fonts;
    ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<ID3D11Texture2D> target;
    std::array<ComPtr<ID3D11Texture2D>,3> staging;
    size_t queued{},consumed{};
    ComPtr<ID3D11VideoProcessor> processor;
    ComPtr<ID3D11VideoContext> video;
    ComPtr<ID3D11VideoProcessorInputView> inputView;
    ComPtr<ID3D11VideoProcessorOutputView> outputView;
    ComPtr<ID3D11Texture2D> nv12;
    std::vector<BYTE> packed;
    bool prepare_nv12(D3D11_TEXTURE2D_DESC desc){
        ComPtr<ID3D11VideoDevice> device;
        ComPtr<ID3D11VideoProcessorEnumerator> caps;
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC info{};
        info.InputFrameFormat=D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        info.InputWidth=info.OutputWidth=desc.Width;
        info.InputHeight=info.OutputHeight=desc.Height;
        info.InputFrameRate=info.OutputFrameRate={30,1};
        info.Usage=D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        if(FAILED(gpu.As(&device))||FAILED(context.As(&video))||
           FAILED(device->CreateVideoProcessorEnumerator(&info,&caps))||
           FAILED(device->CreateVideoProcessor(caps.Get(),0,&processor)))return false;
        desc.Format=DXGI_FORMAT_NV12;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
        if(padding){
            desc.BindFlags|=D3D11_BIND_VIDEO_ENCODER;
            desc.Width=(desc.Width+padding)&~padding;desc.Height=(desc.Height+padding)&~padding;
            RECT visible{0,0,w,h};
            video->VideoProcessorSetOutputTargetRect(processor.Get(),TRUE,&visible);
            video->VideoProcessorSetStreamDestRect(processor.Get(),0,TRUE,&visible);
        }
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC in{};in.ViewDimension=D3D11_VPIV_DIMENSION_TEXTURE2D;
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC out{};out.ViewDimension=D3D11_VPOV_DIMENSION_TEXTURE2D;
        if(FAILED(device->CreateVideoProcessorInputView(target.Get(),caps.Get(),&in,&inputView))||
           FAILED(gpu->CreateTexture2D(&desc,nullptr,&nv12))||
           FAILED(device->CreateVideoProcessorOutputView(nv12.Get(),caps.Get(),&out,&outputView)))return false;
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE rgb{},yuv{};
        rgb.Nominal_Range=D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255;
        yuv.YCbCr_Matrix=1;
        yuv.Nominal_Range=D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
        video->VideoProcessorSetStreamColorSpace(processor.Get(),0,&rgb);
        video->VideoProcessorSetOutputColorSpace(processor.Get(),&yuv);
        video->VideoProcessorSetStreamAutoProcessingMode(processor.Get(),0,FALSE);
        return SUCCEEDED(convert());
    }
    HRESULT convert(){
        D3D11_VIDEO_PROCESSOR_STREAM stream{};
        stream.Enable=TRUE;stream.pInputSurface=inputView.Get();
        return video->VideoProcessorBlt(processor.Get(),outputView.Get(),0,1,&stream);
    }
    ComPtr<IDXGISwapChain1> chain;
    ComPtr<IDCompositionDevice> desktop;
    ComPtr<IDCompositionTarget> window;
    ComPtr<IDCompositionVisual> root;
    std::map<size_t,Decoder> readers;
    int w,h,viewW{},viewH{};
    bool hardware{},strict{},hostInput{};
    UINT padding{};
    void select_gpu(int encoder){
        ComPtr<IDXGIFactory1> factory;check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
        for(UINT i=0;;++i){
            ComPtr<IDXGIAdapter1> adapter;check(factory->EnumAdapters1(i,&adapter));
            DXGI_ADAPTER_DESC1 desc{};check(adapter->GetDesc1(&desc));
            if(desc.VendorId!=(encoder==1?0x10deu:0x8086u))continue;
            check(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,
                D3D11_CREATE_DEVICE_BGRA_SUPPORT|D3D11_CREATE_DEVICE_VIDEO_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&gpu,nullptr,&context));
            ComPtr<ID3D11Multithread> threads;check(context.As(&threads));threads->SetMultithreadProtected(TRUE);
            break;
        }
    }
    Canvas(HWND hwnd,int width,int height,bool fast=false,int encoder=0,int codec=0):w(width),h(height),hardware(encoder!=0),
        padding(encoder==2?(codec==1?31:15):0){
        auto create=[&](D3D_DRIVER_TYPE driver){
            return D3D11CreateDevice(nullptr,driver,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&gpu,nullptr,&context);
        };
        if(hardware)select_gpu(encoder);
        else if(FAILED(create(D3D_DRIVER_TYPE_HARDWARE)))check(create(D3D_DRIVER_TYPE_WARP));
        ComPtr<IDXGIDevice> dx;check(gpu.As(&dx));
        ComPtr<ID2D1Device> device;check(D2D1CreateDevice(dx.Get(),nullptr,&device));
        check(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&dc));
        check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),reinterpret_cast<IUnknown**>(fonts.GetAddressOf())));
        check(dc->CreateSolidColorBrush(ColorF(ColorF::White),&brush));
        if(hwnd){
            ComPtr<IDXGIAdapter> adapter;check(dx->GetAdapter(&adapter));
            ComPtr<IDXGIFactory2> factory;check(adapter->GetParent(IID_PPV_ARGS(&factory)));
            DXGI_SWAP_CHAIN_DESC1 desc{};
            desc.Width=w;desc.Height=h;desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.SampleDesc.Count=1;
            desc.BufferCount=2;desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
            desc.AlphaMode=DXGI_ALPHA_MODE_PREMULTIPLIED;
            check(factory->CreateSwapChainForComposition(gpu.Get(),&desc,nullptr,&chain));
            check(DCompositionCreateDevice(dx.Get(),IID_PPV_ARGS(&desktop)));
            check(desktop->CreateTargetForHwnd(hwnd,TRUE,&window));check(desktop->CreateVisual(&root));
            check(root->SetContent(chain.Get()));check(window->SetRoot(root.Get()));check(desktop->Commit());
            check(chain->GetBuffer(0,IID_PPV_ARGS(&target)));
        }else{
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width=w;desc.Height=h;desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
            desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
            check(gpu->CreateTexture2D(&desc,nullptr,&target));
            if((hardware||fast)&&prepare_nv12(desc))desc.Format=DXGI_FORMAT_NV12;
            else{require(!hardware);outputView.Reset();nv12.Reset();}
            desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            if(!hardware)for(auto& slot:staging)check(gpu->CreateTexture2D(&desc,nullptr,&slot));
        }
        ComPtr<IDXGISurface> surface;check(target.As(&surface));
        ComPtr<ID2D1Bitmap1> bitmap;
        auto props=BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET|D2D1_BITMAP_OPTIONS_CANNOT_DRAW,PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED));
        check(dc->CreateBitmapFromDxgiSurface(surface.Get(),&props,&bitmap));dc->SetTarget(bitmap.Get());
    }
    void present(int width,int height){
        if(viewW==width&&viewH==height){check(chain->Present(0,0));return;}
        viewW=width;viewH=height;
        const float scale=std::min(float(width)/w,float(height)/h);
        check(root->SetTransform(Matrix3x2F::Scale(scale,scale)*Matrix3x2F::Translation((width-w*scale)*.5f,(height-h*scale)*.5f)));
        check(desktop->Commit());check(chain->Present(0,0));
    }
    // Submit the next GPU work before mapping the oldest finished frame.
    void queue(HANDLE out){
        if(nv12)check(convert());
        context->CopyResource(staging[queued++%staging.size()].Get(),nv12?nv12.Get():target.Get());
        if(queued-consumed==staging.size())write(out);
    }
    void write(HANDLE out){
        auto& cpu=staging[consumed++%staging.size()];
        D3D11_MAPPED_SUBRESOURCE map{};
        check(context->Map(cpu.Get(),0,D3D11_MAP_READ,0,&map));
        const DWORD stride=nv12?w:4*w,rows=nv12?h+h/2:h;
        const BYTE* data=static_cast<BYTE*>(map.pData);
        if(map.RowPitch!=stride){
            packed.resize(size_t(stride)*rows);
            for(DWORD y=0;y<rows;++y)memcpy(packed.data()+y*stride,data+y*map.RowPitch,stride);
            data=packed.data();
        }
        DWORD written{};
        const bool ok=WriteFile(out,data,stride*rows,&written,nullptr)&&written==stride*rows;
        context->Unmap(cpu.Get(),0);require(ok);
    }

    std::vector<SceneBox> boxes;
    size_t selected=SIZE_MAX;
    bool textSelected{};
    float screenScale=1,viewX{},viewY{},radius=5;
    void paint(const Layer& l,Decoder* input,double t,size_t index){
        const auto& v=l.visual;
        const float W=float(w),H=float(h);
        float a=v.alpha*.01f,zoom=v.scale*.01f,x=v.x*.01f*W,y=v.y*.01f*H;
        auto clip=RectF(0,0,W,H);
        auto transition=[&](int type,double elapsed){
            float r=float(std::clamp(elapsed*1000/std::min(double(v.ms),l.length()*(v.enter&&v.exit?500.:1000.)),0.,1.));
            r=r*r*(3-2*r);
            if(type==1)a*=r;
            if(type==2)x-=W*(1-r);
            if(type==3)x+=W*(1-r);
            if(type==4)y+=H*(1-r);
            if(type==5){zoom*=.65f+.35f*r;a*=r;}
            if(type==6)clip.right=std::min(clip.right,W*r);
        };
        transition(v.enter,t);transition(v.exit,l.length()-t);
        if(a<=0||clip.right<=0)return;
        dc->PushAxisAlignedClip(clip,D2D1_ANTIALIAS_MODE_ALIASED);
        if(a<1)dc->PushLayer(LayerParameters1(InfiniteRect(),nullptr,D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,Matrix3x2F::Identity(),a),nullptr);
        auto center=Point2F(.5f*W,.5f*H);
        auto transform=Matrix3x2F::Scale(v.filter==8?-zoom:zoom,zoom,center)*Matrix3x2F::Rotation(float(v.angle),center)*Matrix3x2F::Translation(x,y);
        if(input){
        auto& reader=*input;
        float factor=std::min(W/l.picture.width,H/l.picture.height);
        float bw=l.picture.width*factor,bh=l.picture.height*factor;
        dc->SetTransform(Matrix3x2F::Scale(bw/reader.width,bh/reader.height)*Matrix3x2F::Translation((W-bw)/2,(H-bh)/2)*transform);
        ComPtr<ID2D1Image> image;check(reader.bitmap.As(&image));
        if((v.filter>0&&v.filter<=5)||v.brightness||v.contrast!=100||v.saturation!=100){
            const float sat=v.filter==1?0.f:v.saturation*.01f;
            float k=v.contrast*.01f;
            if(v.filter==5)k=-k;
            const float bias=.5f*(1-k)+v.brightness*.01f;
            D2D1_MATRIX_5X4_F m{};
            const float lum[]={.2126f,.7152f,.0722f};
            const float sepia[3][3]={{.393f,.349f,.272f},{.769f,.686f,.534f},{.189f,.168f,.131f}};
            for(int i=0;i<3;++i)for(int j=0;j<3;++j){
                float q=v.filter==2?sepia[i][j]:float(i==j);
                m.m[i][j]=k*(q*sat+lum[i]*(1-sat));
            }
            m._44=1;m._51=m._52=m._53=bias;
            if(v.filter==3){m._51+=.08f;m._53-=.06f;}
            if(v.filter==4){m._51-=.06f;m._53+=.08f;}
            ComPtr<ID2D1Effect> fx;check(dc->CreateEffect(CLSID_D2D1ColorMatrix,&fx));fx->SetInput(0,image.Get());
            check(fx->SetValue(D2D1_COLORMATRIX_PROP_COLOR_MATRIX,m));check(fx->SetValue(D2D1_COLORMATRIX_PROP_CLAMP_OUTPUT,TRUE));
            fx->GetOutput(image.ReleaseAndGetAddressOf());
        }
        if(v.filter==6||v.filter==7){
            ComPtr<ID2D1Effect> fx;check(dc->CreateEffect(v.filter==6?CLSID_D2D1GaussianBlur:CLSID_D2D1Sharpen,&fx));
            fx->SetInput(0,image.Get());
            check(fx->SetValue(0u,v.filter==6?reader.height*.008f:1.4f));
            fx->GetOutput(image.ReleaseAndGetAddressOf());
        }
        dc->DrawImage(image.Get());
        }
        auto matrix=Matrix3x2F::Scale(zoom,zoom,center)*Matrix3x2F::Rotation(float(v.angle),center)*Matrix3x2F::Translation(x,y);
        dc->SetTransform(matrix);
        auto bounds=[&](bool text,float cx,float cy,float rx,float ry){
            if(!chain||rx<=0||ry<=0)return;
            auto p=matrix.TransformPoint(Point2F(cx,cy));
            auto inv=matrix;
            if(!inv.Invert())return;
            const float grip=radius/(screenScale*zoom);
            boxes.push_back({{index,text,0,0,inv._11/screenScale/W,inv._21/screenScale/W,inv._12/screenScale/H,inv._22/screenScale/H,rx/W,ry/H},
                viewX+p.x*screenScale,viewY+p.y*screenScale,grip/W,text?0:v.shape,
                viewX,viewY,viewX+clip.right*screenScale,viewY+H*screenScale});
            if(selected!=index||textSelected!=text)return;
            brush->SetColor(ColorF(0x66ffdf));
            dc->DrawRectangle(RectF(cx-rx,cy-ry,cx+rx,cy+ry),brush.Get(),grip*.35f);
            for(float u:{cx-rx,cx+rx})for(float b:{cy-ry,cy+ry}){
                auto square=RectF(u-grip,b-grip,u+grip,b+grip);
                dc->FillRectangle(square,brush.Get());
                brush->SetColor(ColorF(0x113431));
                dc->DrawRectangle(square,brush.Get(),grip*.25f);
                brush->SetColor(ColorF(0x66ffdf));
            }
        };
        if(v.shape){
            float cx=W*v.sx*.01f,cy=H*v.sy*.01f,rx=W*v.sw*.005f,ry=H*v.sh*.005f;
            brush->SetColor(ColorF(palette[v.color],v.opacity*.01f));
            auto box=RectF(cx-rx,cy-ry,cx+rx,cy+ry);
            if(v.shape==1)dc->FillRectangle(box,brush.Get());
            if(v.shape==2)dc->FillRoundedRectangle(RoundedRect(box,ry*.3f,ry*.3f),brush.Get());
            if(v.shape==3)dc->FillEllipse(Ellipse(Point2F(cx,cy),rx,ry),brush.Get());
            if(v.shape==4)dc->DrawRectangle(box,brush.Get(),H*.006f);
            bounds(false,cx,cy,rx,ry);
        }
        if(!v.text.empty()){
            ComPtr<IDWriteTextFormat> format;
            check(fonts->CreateTextFormat(L"Malgun Gothic",nullptr,DWRITE_FONT_WEIGHT_BOLD,DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,H*v.size*.01f,L"ko-KR",&format));
            format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            float cx=W*v.tx*.01f,cy=H*v.ty*.01f;
            ComPtr<IDWriteTextLayout> layout;
            check(fonts->CreateTextLayout(v.text.c_str(),UINT(v.text.size()),format.Get(),W,H,&layout));
            auto text=[&](float d,UINT color,float opacity){
                brush->SetColor(ColorF(color,opacity));
                dc->DrawTextLayout(Point2F(cx-W*.5f+d,cy-H*.5f+d),layout.Get(),brush.Get());
            };
            text(.003f*H,0,.8f);text(0,palette[v.ink],1);
            if(chain){
                DWRITE_TEXT_METRICS tm{};check(layout->GetMetrics(&tm));
                bounds(true,cx,cy,tm.width*.5f,tm.height*.5f);
            }
        }
        dc->SetTransform(Matrix3x2F::Identity());
        if(a<1)dc->PopLayer();
        dc->PopAxisAlignedClip();
    }
    void draw(const Clips& clips,double time,double rate,const std::wstring& tool,const Cancel& cancel){
        boxes.clear();
        std::vector<size_t> active;
        for(size_t i=0;i<clips.size();++i){
            auto& l=clips[i];
            if(l.picture&&!l.disabled&&l.offset<=time&&time<l.offset+l.length()&&l.visual.alpha)active.push_back(i);
        }
        std::stable_sort(active.begin(),active.end(),[&](size_t i,size_t j){return clips[i].track>clips[j].track;});
        // Decode a source only once when synchronized copies have different effects.
        // Skip covered clips only for a guaranteed opaque, full-canvas layer.
        for(size_t k=active.size();k>1;--k){
            const auto& l=clips[active[k-1]];
            const auto& v=l.visual;
            if(!l.titleOnly&&v.alpha==100&&v.scale>=100&&!v.x&&!v.y&&!v.angle&&!v.enter&&!v.exit&&v.filter!=6&&
                l.picture.width*h==l.picture.height*w){
                active.erase(active.begin(),active.begin()+k-1);break;
            }
        }
        std::map<size_t,size_t> link;
        for(auto i:active){
            const auto& l=clips[i];
            if(l.titleOnly)continue;
            size_t source=i;
            for(auto [j,src]:link){
                const auto& b=clips[j];
                if(l.file==b.file&&l.in==b.in&&l.out==b.out&&l.reverse==b.reverse&&l.offset==b.offset&&l.tempo==b.tempo){
                    source=src;break;
                }
            }
            link.emplace(i,source);
        }
        std::erase_if(readers,[&](auto& p){return !link.contains(p.first)||link.at(p.first)!=p.first;});
        for(auto [i,src]:link){
            if(i!=src)continue;
            auto& l=clips[i];
            double ratio=std::min({1.,double(w)/l.picture.width,double(h)/l.picture.height});
            const int sw=std::max(1,int(l.picture.width*ratio+.5)),sh=std::max(1,int(l.picture.height*ratio+.5));
            auto& r=readers[i];
            if(hardware&&!r.software){
                try{
                    if(!r.source){
                        r.source=GpuSource::open(gpu.Get(),l,sw,sh);
                        auto props=BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE));
                        check(dc->CreateBitmapFromDxgiSurface(r.source->surface(),&props,&r.bitmap));
                        r.width=sw;r.height=sh;
                    }
                    r.source->read(l.in+(time-l.offset)*l.tempo,cancel);
                    continue;
                }catch(...){
                    if(strict||cancel())throw;
                    r.bitmap.Reset();r.source.reset();r.width=r.height=0;r.software=true;hostInput=true;
                }
            }
            r.frame(dc.Get(),tool,l,time-l.offset,sw,sh,rate,cancel);
        }
        dc->BeginDraw();dc->Clear(ColorF(ColorF::Black));
        for(auto i:active)paint(clips[i],clips[i].titleOnly?nullptr:&readers.at(link.at(i)),time-clips[i].offset,i);
        check(dc->EndDraw());
    }
};
Picture canvas_size(const Clips& clips){
    for(auto& l:clips)if(l.picture&&!l.disabled&&!l.titleOnly)return l.picture;
    for(auto& l:clips)if(l.titleOnly&&!l.disabled)return {1920,1080,30,0};
    throw E_FAIL;
}
}
static bool render_export(bool hardware,const std::wstring& tool,const Clips& clips,const Encoding& encoding,const std::filesystem::path& path,const Cancel& cancel){
    try{
        const auto pic=encoding.output(canvas_size(clips));
        Canvas c(nullptr,(pic.width+1)&~1,(pic.height+1)&~1,encoding.fast&&pic.width*pic.height>=1920*1080,hardware?encoding.device:0,encoding.codec);
        c.strict=encoding.zeroCopy;
        std::unique_ptr<GpuEncoder> native;
        Pipe encoder;
        if(hardware){
            native=GpuEncoder::open(encoding,pic,c.gpu.Get(),c.nv12.Get());
            const wchar_t* formats[]={L"h264",L"hevc",L"ivf"};
            const bool mp4=!_wcsicmp(path.extension().c_str(),L".mp4");
            // Low-delay input is in display order. HEVC parsers may otherwise
            // timestamp the first packet before zero and MP4 hides that frame.
            const auto timestamps=L" -bsf:v setts=ts=round(N/("+to_wstring(pic.fps)+L"*TB_OUT)) ";
            encoder.open(tool,std::wstring(L"-fflags +genpts -f ")+formats[encoding.codec]+L" -r "+to_wstring(pic.fps)+
                L" -i pipe:0 -an -c:v copy"+timestamps+(mp4&&encoding.codec==1?L"-tag:v hvc1 ":L"")+
                (mp4?L"-movflags +faststart ":L"")+quote(path.native()),true);
        }else{
            const std::wstring format=c.nv12?L"nv12 -colorspace bt709 -color_range tv":L"bgra";
            encoder.open(tool,L"-f rawvideo -pixel_format "+format+L" -video_size "+to_wstring(c.w)+L"x"+to_wstring(c.h)+
                L" -framerate "+to_wstring(pic.fps)+L" -i pipe:0 -an "+encoding.options()+(c.nv12?L" -colorspace bt709 -color_range tv":L"")+(!_wcsicmp(path.extension().c_str(),L".mp4")?L" -movflags +faststart ":L" ")+quote(path.native()),true);
        }
        auto count=std::max(1LL,std::llround(mix_duration(clips)*pic.fps));
        for(long long i=0;i<count;++i){
            if(cancel())return false;
            c.draw(clips,i/pic.fps,pic.fps,tool,cancel);
            if(native){check(c.convert());native->submit(encoder.io.h);}
            else c.queue(encoder.io.h);
            if(encoding.state)encoding.state->progress=int((i+1)*98/count);
        }
        if(native)native->finish(encoder.io.h);
        while(c.consumed<c.queued){
            if(cancel())return false;
            c.write(encoder.io.h);
        }
        encoder.io.reset();
        while(WaitForSingleObject(encoder.process.h,50)==WAIT_TIMEOUT)if(cancel())return false;
        DWORD code{};
        if(!GetExitCodeProcess(encoder.process.h,&code)||code)return false;
        if(encoding.state)encoding.state->gpuFrames=hardware&&!c.hostInput;
        return true;
    }catch(int status){
        if(encoding.zeroCopy)std::fprintf(stderr,"Hardware encoder status %d\n",status);
    }catch(HRESULT hr){
        if(encoding.zeroCopy)std::fprintf(stderr,"GPU export HRESULT %08lx\n",hr);
    }catch(...){}
    return false;
}
bool composite_export(const std::wstring& tool,const Clips& clips,const Encoding& encoding,const std::filesystem::path& path,const Cancel& cancel){
    if(!encoding.device&&encoding.zeroCopy){
        auto candidate=encoding;
        for(int id:{1,2}){
            candidate.device=id;
            if(candidate.state)candidate.state->device=id;
            if(render_export(true,tool,clips,candidate,path,cancel))return true;
            if(cancel())return false;
            DeleteFileW(path.c_str());
        }
        return false;
    }
    if(encoding.device==1||encoding.device==2){
        if(render_export(true,tool,clips,encoding,path,cancel))return true;
        if(encoding.zeroCopy||cancel())return false;
        DeleteFileW(path.c_str());
    }
    return !encoding.zeroCopy&&render_export(false,tool,clips,encoding,path,cancel);
}
SceneHit ScenePreview::hit(POINT p){
    std::lock_guard guard(mutex);
    for(auto it=boxes.rbegin();it!=boxes.rend();++it){
        auto& b=*it;
        if(p.x<b.left||p.x>b.right||p.y<b.top||p.y>b.bottom)continue;
        auto r=b.hit;
        float x=(p.x-b.x)*r.xx+(p.y-b.y)*r.xy,y=(p.x-b.x)*r.yx+(p.y-b.y)*r.yy;
        float gx=b.grip*1.6f,gy=gx*(b.bottom-b.top>0?std::hypot(r.yx,r.yy)/std::hypot(r.xx,r.xy):1.f);
        if(selected==r.index&&textSelected==r.text&&std::abs(std::abs(x)-r.rx)<=gx&&std::abs(std::abs(y)-r.ry)<=gy){
            r.horizontal=x<0?-1:1;r.vertical=y<0?-1:1;return r;
        }
        if(std::abs(x)>r.rx||std::abs(y)>r.ry)continue;
        if(b.shape==3&&x*x/(r.rx*r.rx)+y*y/(r.ry*r.ry)>1)continue;
        if(b.shape==4&&std::abs(x)<r.rx-gx&&std::abs(y)<r.ry-gy)continue;
        return r;
    }
    return {};
}
void ScenePreview::select(size_t index,bool text){
    std::lock_guard guard(mutex);
    if(index==selected&&textSelected==text)return;
    selected=index;textSelected=text;
    if(source){++serial;ready.notify_one();}
}
void ScenePreview::request(HWND hwnd,const Clips& clips,double pos,int cx,int cy,bool changed){
    std::lock_guard guard(mutex);
    if(!source||changed)source=std::make_shared<Clips>(clips);
    else if(width==cx&&height==cy&&std::floor(pos*30)==std::floor(time*30))return;
    width=cx;height=cy;time=pos;++serial;
    if(!thread.joinable())thread=std::jthread([this,hwnd](std::stop_token st){run(hwnd,st);});
    ready.notify_one();
}
void ScenePreview::stop(){
    if(thread.joinable()){thread.request_stop();ready.notify_one();CancelSynchronousIo(thread.native_handle());thread.join();}
    source.reset();boxes.clear();selected=SIZE_MAX;
}
void ScenePreview::run(HWND hwnd,std::stop_token st){
    std::wstring tool;
    Handle lock{prepare_audio_tool(tool)};
    unsigned seen=0;
    std::unique_ptr<Canvas> canvas;
    std::shared_ptr<const Clips> last;
    while(!st.stop_requested()){
        std::unique_lock guard(mutex);
        if(!ready.wait(guard,st,[&]{return seen!=serial;}))break;
        auto clips=source;auto pos=time;int cx=width,cy=height;seen=serial;
        auto chosen=selected;bool label=textSelected;
        guard.unlock();
        try{
            require(lock.h!=nullptr);
            const auto pic=canvas_size(*clips);
            double ratio=std::min({1.,1280./pic.width,720./pic.height});
            int w=std::max(1,int(pic.width*ratio+.5)),h=std::max(1,int(pic.height*ratio+.5));
            if(!canvas||canvas->w!=w||canvas->h!=h){
                canvas.reset();canvas=std::make_unique<Canvas>(hwnd,w,h);
            }
            if(last!=clips){
                std::erase_if(canvas->readers,[&](auto& entry){
                    size_t i=entry.first;
                    if(!last||i>=last->size()||i>=clips->size())return true;
                    auto& a=last->at(i);auto& b=clips->at(i);
                    return a.file!=b.file||a.in!=b.in||a.out!=b.out||a.tempo!=b.tempo||a.reverse!=b.reverse;
                });
                last=clips;
            }
            canvas->selected=chosen;canvas->textSelected=label;
            canvas->screenScale=std::min(float(cx)/w,float(cy)/h);
            canvas->viewX=(cx-w*canvas->screenScale)*.5f;
            canvas->viewY=(cy-h*canvas->screenScale)*.5f;
            canvas->radius=5.f*GetDpiForWindow(hwnd)/96.f;
            canvas->draw(*clips,pos,std::min(30.,pic.fps),tool,[&]{return st.stop_requested();});
            if(!st.stop_requested()){canvas->present(cx,cy);++presents;std::lock_guard publish(mutex);boxes=canvas->boxes;}
        }catch(...){
            canvas.reset();
            if(!st.stop_requested())PostMessageW(GetParent(GetParent(hwnd)),sceneError,0,0);
        }
    }
}
}
