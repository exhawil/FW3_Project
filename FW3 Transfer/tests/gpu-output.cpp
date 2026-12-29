// Headless NVENC -> NVDEC -> production D3D11 shader. No desktop capture or remote session.
#include "../remote_nvenc_encoder.hpp"
#include "../remote_decoder.hpp"
#include "../remote_presenter.hpp"
#include "../remote_incoming_frames.hpp"
#include "../remote_playout.hpp"
#include <d3d11.h>
#include <wrl/client.h>
#include <cstdio>
#include <thread>
#include <stdexcept>
#include <string>
namespace r=fw3::transfer::remote;
using Microsoft::WRL::ComPtr;
using Clock=std::chrono::steady_clock;
void require(bool ok){if(!ok)throw std::runtime_error("GPU output mismatch or timeout");}
void check(HRESULT hr){require(SUCCEEDED(hr));}
struct Target {
    ComPtr<ID3D11Texture2D> image;
    ComPtr<ID3D11RenderTargetView> target;
    Target(ID3D11Device& device,unsigned w,unsigned h){
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w; d.Height=h; d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_B8G8R8A8_UNORM; d.BindFlags=D3D11_BIND_RENDER_TARGET;
        check(device.CreateTexture2D(&d,nullptr,&image));
        check(device.CreateRenderTargetView(image.Get(),nullptr,&target));
    }
};
void stats(const char* label,std::vector<double>& samples){
    std::ranges::sort(samples);
    std::printf("%s median %.1f p95 %.1f us ",label,samples[samples.size()/2],samples[samples.size()*95/100]);
}
int main(int argc,char** argv) try {
    const unsigned w=argc>1?unsigned(std::stoul(argv[1])):3840,h=w*9/16;
    require(w==1920||w==2560||w==3840);
    ComPtr<ID3D11Device> device;
    r::create_video_device(&device);
    ComPtr<ID3D11DeviceContext> ctx;
    device->GetImmediateContext(&ctx);
    std::vector<std::vector<std::byte>> frames(144);
    {
        Target input(*device.Get(),w,h);
        r::NvencEncoder encoder(*device.Get(),w,h,60,40000000);
        for(unsigned i=0;i<frames.size();++i){
            const float color[]{float((i*37)%256)/255,0.27f,0.48f,1};
            ctx->ClearRenderTargetView(input.target.Get(),color);
            require(encoder.submit(*input.image.Get(),i%48==0,r::NvencEncoder::Surface::owned,{},{},Clock::now()));
            if(auto event=encoder.completion_event()) require(WaitForSingleObject(event,2000)==WAIT_OBJECT_0);
            require(encoder.receive(frames[i]).has_value()&&!frames[i].empty());
        }
    }
    const bool interpolate=argc>2 && std::string_view(argv[2])=="--interpolate";
    if(interpolate || (argc>2 && std::string_view(argv[2])=="--tail")){
        using namespace std::chrono_literals;
        HWND window=CreateWindowExW(WS_EX_TOOLWINDOW,L"Static",L"FW3 hidden output test",
            WS_POPUP,0,0,w,h,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        require(window!=nullptr);
        {
            std::stop_source cancel;
            r::DisplayPresenter swap(window,{w,h},cancel.get_token());
            r::VideoDecoder decoder(swap.device(),w,h);
            r::FramePresenter render(swap.device(),decoder.planes(),{w,h});
            r::IncomingFrames queue;
            if(interpolate){
                r::RemotePlayout clock(30);
                render.initialize_interpolation();
                const auto start=Clock::now()+100ms;
                unsigned original=0, intermediate=0, candidates=0, missed=0;
                std::vector<double> dueGaps, actualGaps;
                Clock::time_point lastDue{}, last{};
                for(unsigned i=0;i<frames.size();++i){
                    const auto capture=uint32_t(i*1000000ULL/30);
                    auto at=start+std::chrono::microseconds(capture)+(i%2?18ms:0ms);
                    std::this_thread::sleep_until(at);
                    auto due=swap.frame_deadline(clock,50000,at,capture,true);
                    require(decoder.decode(frames[i]));
                    auto shown=swap.show_frame(render,queue,due,capture,true,false);
                    require(!shown.interpolationUnavailable);
                    if(i>=80){
                        dueGaps.push_back(std::chrono::duration<double,std::milli>(due-lastDue).count());
                        if(shown.original && last!=Clock::time_point{})
                            actualGaps.push_back(std::chrono::duration<double,std::milli>(shown.originalAt-last).count());
                        original+=shown.original;
                        intermediate+=shown.intermediate;
                        candidates+=shown.interpolationCandidate;
                        missed+=shown.preparationTimedOut||shown.presentationTimedOut;
                    }
                    lastDue=due;
                    if(shown.original)last=shown.originalAt;
                }
                require(!actualGaps.empty());
                std::ranges::sort(dueGaps);
                std::ranges::sort(actualGaps);
                std::printf("%up 30fps 0/18ms jitter originals=%u intermediates=%u candidates=%u timeouts=%u due p95=%.2fms actual p95=%.2fms\n",
                    h,original,intermediate,candidates,missed,dueGaps[dueGaps.size()*95/100],actualGaps[actualGaps.size()*95/100]);
                require(dueGaps.back()<34 && candidates>0 && original>0);
            }else{
                unsigned late=0, replaced=0;
                for(unsigned i=0;i<22;++i){
                    require(decoder.decode(frames[i]));
                    if(i==11) require(queue.push({r::Message::timedFrame,Clock::now(),{}},{}));
                    auto due=i ? Clock::now()-40ms : Clock::time_point{};
                    auto shown=swap.show_frame(render,queue,due,i*16667,false,false);
                    if(i==0)require(shown.original);
                    else if(i<=10)late+=shown.original;
                    else replaced+=shown.original;
                }
                std::printf("%up DXGI late final originals %u/10, superseded originals %u/11\n",h,late,replaced);
                require(late==10 && !replaced);
                cancel.request_stop();
                require(!swap.show_frame(render,queue,{},999999,false,false).original);
            }
        }
        DestroyWindow(window);
        return 0;
    }
    Target out(*device.Get(),w,h);
    D3D11_TEXTURE2D_DESC d{};
    out.image->GetDesc(&d);
    d.Width=d.Height=1;d.BindFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> pixel;
    check(device->CreateTexture2D(&d,nullptr,&pixel));
    const D3D11_BOX box{0,0,0,1,1,1};
    const auto verify=[&](ID3D11Texture2D* sample,unsigned i){
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(ctx->Map(sample,0,D3D11_MAP_READ,0,&mapped));
        const auto complete=Clock::now();
        const int red=static_cast<const unsigned char*>(mapped.pData)[2];
        ctx->Unmap(sample,0);
        const int expected=int((i*37)%256);
        if(std::abs(red-expected)>15)std::fprintf(stderr,"frame=%u expected=%d got=%d\n",i,expected,red);
        require(std::abs(red-expected)<=15);
        return complete;
    };
    if(argc>2 && std::string_view(argv[2])=="--paced"){
        using namespace std::chrono;
        HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                           TIMER_MODIFY_STATE|SYNCHRONIZE);
        require(timer!=nullptr);
        auto until=[&](Clock::time_point when){
            const auto remaining=when-Clock::now();
            if(remaining<=0us)return;
            LARGE_INTEGER due{};
            due.QuadPart=-ceil<duration<long long,std::ratio<1,10000000>>>(remaining).count();
            require(SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE));
            require(WaitForSingleObject(timer,1000)==WAIT_OBJECT_0);
        };
        for(unsigned fps:{60,30}){
            r::VideoDecoder decoder(*device.Get(),w,h);
            r::FramePresenter display(*device.Get(),decoder.planes(),{w,h});
            r::RemotePlayout schedule(fps);
            const auto start=Clock::now();
            Clock::time_point last{};
            std::vector<double> gaps;
            for(unsigned i=0;i<100;++i){
                const auto capture=1000000LL*i/fps;
                // Vary arrival by 0..6ms. Once the buffer fills, a frame can
                // already be available when its predecessor reaches the GPU.
                const auto arrival=start+microseconds(capture+(i*1799)%6001);
                until(arrival);
                const auto due=schedule.presentation_time(uint32_t(capture),arrival,50000);
                require(decoder.decode(frames[i]));
                display.begin_frame(false,false);
                until(due);
                display.draw(*out.target.Get());
                ctx->CopySubresourceRegion(pixel.Get(),0,0,0,0,out.image.Get(),0,&box);
                auto complete=verify(pixel.Get(),i);
                const double gap=duration<double,std::milli>(complete-last).count();
                if(i>=20)gaps.push_back(gap);
                if(i==60)std::printf("%up %u fps GPU gap 60->61 %.2f ms ",h,fps,gap);
                last=complete;
            }
            std::ranges::sort(gaps);
            std::printf("p95 %.2f max %.2f ms PASS 100 pixels\n",gaps[gaps.size()*95/100],gaps.back());
        }
        CloseHandle(timer);
        return 0;
    }
    // Use the same NVENC bitstream twice, once decoding every reference and
    // once resuming at the fully parameterized IDR. Verify every retained pixel.
    for(unsigned trial=0;trial<10;++trial){
        const bool jump=trial%4==1 || trial%4==2;
        const bool latestOnly=trial>=2;
        r::VideoDecoder decoder(*device.Get(),w,h);
        r::FramePresenter display(*device.Get(),decoder.planes(),{w,h});
        for(unsigned i=0;i<22;++i)require(!decoder.decode(frames[i],false));
        r::IncomingFrames incoming;
        const auto stale=Clock::now()-std::chrono::milliseconds(500);
        for(unsigned i=22;i<54;++i){
            r::TimedFrameHeader header{};
            header.measurements[r::capturedCount]=i;
            std::vector<char> data(sizeof(header)+frames[i].size());
            std::memcpy(data.data(),&header,sizeof(header));
            std::memcpy(data.data()+sizeof(header),frames[i].data(),frames[i].size());
            require(incoming.push({r::Message::timedFrame,stale,std::move(data)},{}));
        }
        std::vector<char> previous;
        const auto start=Clock::now();
        for(unsigned i=jump?48:22;i<54;++i){
            auto next=incoming.take(previous,r::Message::timedFrame,{},
                jump?std::optional{std::chrono::milliseconds(100)}:std::nullopt);
            require(next && next->discontinuity==(jump&&i==48));
            previous=std::move(next->data);
            require(r::read_timed_frame_header(previous.data()).measurements[r::capturedCount]==i);
            const auto data=std::as_bytes(std::span(previous)).subspan(sizeof(r::TimedFrameHeader));
            const bool prepare=latestOnly ? !incoming.has_newer_video() : i>=48;
            require(decoder.decode(data,prepare)==prepare);
            if(!prepare)continue;
            display.begin_frame(false,false);
            display.draw(*out.target.Get());
            ctx->CopySubresourceRegion(pixel.Get(),0,0,0,0,out.image.Get(),0,&box);
            const auto done=verify(pixel.Get(),i);
            if(i==(latestOnly?53:48))std::printf("%up overdue queue jump=%d verified=%u %.2f ms\n",h,int(jump),i,
                std::chrono::duration<double,std::milli>(done-start).count());
        }
        if(!latestOnly)std::puts("PASS IDR and five following pictures");
    }
    // Submit multiple draws before reading anything back, including repeated IDRs.
    // A CPU fence after every draw would conceal a cross-frame ordering bug.
    {
        r::VideoDecoder decoder(*device.Get(),w,h);
        r::FramePresenter display(*device.Get(),decoder.planes(),{w,h});
        std::array<ComPtr<ID3D11Texture2D>,4> samples;
        for(auto& sample:samples)check(device->CreateTexture2D(&d,nullptr,&sample));
        for(unsigned i=0;i<frames.size();++i){
            require(decoder.decode(frames[i]));
            if(i==0)decoder.wait_for_output(); // headless probe completion
            display.begin_frame(false,false);
            display.draw(*out.target.Get());
            ctx->CopySubresourceRegion(samples[i%4].Get(),0,0,0,0,out.image.Get(),0,&box);
            if(i%4==3)for(unsigned k=0;k<4;++k)verify(samples[k].Get(),i-3+k);
        }
        std::puts("PASS 144 frames, four in flight");
    }
    for(bool skip:{false,true}){
        r::VideoDecoder decoder(*device.Get(),w,h);
        r::FramePresenter display(*device.Get(),decoder.planes(),{w,h});
        std::vector<double> submitted,finished;
        ULONG64 startCycles{},endCycles{};
        for(unsigned i=0;i<frames.size();++i){
            if(i==16)require(QueryThreadCycleTime(GetCurrentThread(),&startCycles));
            const bool show=!skip || i%4==3;
            const auto begin=Clock::now();
            require(decoder.decode(frames[i],show)==show);
            if(!show)continue;
            display.begin_frame(false,false);
            display.draw(*out.target.Get());
            const auto issued=Clock::now();
            ctx->CopySubresourceRegion(pixel.Get(),0,0,0,0,out.image.Get(),0,&box);
            const auto complete=verify(pixel.Get(),i);
            if(i>=16){
                submitted.push_back(std::chrono::duration<double,std::micro>(issued-begin).count());
                finished.push_back(std::chrono::duration<double,std::micro>(complete-begin).count());
            }
        }
        require(QueryThreadCycleTime(GetCurrentThread(),&endCycles));
        std::printf("cycles/frame=%llu ",(endCycles-startCycles)/(frames.size()-16));
        std::printf("%up opaque=%d skip=%d ",h,int(decoder.uses_opaque_output()),int(skip));
        stats("issue",submitted);stats("ready",finished);std::puts("PASS");
    }
} catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
