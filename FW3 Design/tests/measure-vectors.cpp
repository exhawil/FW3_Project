#include "../design.hpp"
#include "../canvas.hpp"
#include <objidl.h>
#include <gdiplus.h>
#include <winrt/base.h>
#include <algorithm>
#include <chrono>
#include <iostream>
#include <sstream>
#include <cstdlib>
#include <cstring>
using namespace fw3::design;
template<class F> double measure(F&& operation) {
    double times[11];
    operation();
    for(auto& elapsed: times){
        auto start=std::chrono::steady_clock::now();
        operation();
        elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    }
    std::sort(times,times+11);return times[5];
}
int wmain(int argc,wchar_t** args){
    if (argc < 2) return 1;
    winrt::init_apartment();
    Gdiplus::GdiplusStartupInput config;
    ULONG_PTR token{};
    if (Gdiplus::GdiplusStartup(&token,&config,nullptr)!=Gdiplus::Ok) return 1;
    for(int i=1;i<argc;i++){
        Document d;
        if(!load(args[i],d))return 1;
        if(d.shapes.size()==1 && d.shapes.front().contours){
            for(int j=1;j<180;++j){ Shape s=d.shapes.front();move(s,{250.*(j%12),80.*(j/12)});d.shapes.push_back(std::move(s)); }
        }
        size_t n=0;for(auto& s:d.shapes)if(s.contours)for(auto& c:*s.contours)n+=c.size();
        std::string out;
        auto encode=measure([&]{out=json(d);});
        const auto parse=measure([&]{Document item;std::istringstream in(out);if(!read(in,item))std::abort();});
        fw3::ui::Context ui;
        if (!ui.update_resources(96,fw3::ui::Theme::light)) return 1;
        CanvasResources resources;
        RECT area{0,0,1600,900};
        HDC dc=CreateCompatibleDC(nullptr);
        BITMAPINFO info{};
        info.bmiHeader={sizeof(BITMAPINFOHEADER),1600,-900,1,32,BI_RGB};
        void* bits{};
        auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
        if (!bitmap) return 1;
        auto previous=SelectObject(dc,bitmap);
        auto draw=[&]{
            paint_canvas(dc,area,area,ui,d,resources,-1,-1,{0,0},.5,{});
            GdiFlush();
        };
        auto paint=measure(draw);
        if (d.shapes.size()>=1000 && d.shapes.front().kind==Kind::quadrilateral) {
            std::vector<int> all;
            for (int j=0;j<static_cast<int>(d.shapes.size());++j) all.push_back(j);
            std::vector<unsigned char> pixels(1600*900*4);
            for (auto zoom:{.5,.76,1.,1.33,2.}) {
                for (int mode=0;mode<2;++mode) {
                    paint_canvas(dc,area,area,ui,d,resources,-1,-1,{.125,.25},zoom,{}, {},{},
                        defaultMultiSelectionArgb,true,true,mode?std::span<const int>(all):std::span<const int>{});
                    GdiFlush();
                    if (!mode) std::memcpy(pixels.data(),bits,pixels.size());
                    else if (std::memcmp(pixels.data(),bits,pixels.size())) {
                        std::cerr<<"batch pixel mismatch "<<zoom<<std::endl;return 3;
                    }
                }
            }
            std::cout<<"pixelChecks=5 ";
        }
        if (d.shapes.size()==180 && d.shapes.front().contours && d.shapes.front().contours.use_count()>1) {
            std::vector<unsigned char> reference(1600*900*4);
            std::memcpy(reference.data(),bits,reference.size());
            auto other=d;
            for (auto& s:other.shapes) if (s.contours) s.contours=std::make_shared<const Contours>(*s.contours);
            double samples[2][41]{};
            for (int j=0;j<41;++j) {
                for (int k=0;k<2;++k) {
                    auto start=std::chrono::steady_clock::now();
                    draw();
                    samples[k^(j%2)][j]=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
                    std::swap(d,other);
                }
                std::swap(d,other);
            }
            draw();
            for (auto& times:samples) std::sort(times,times+41);
            paint=samples[0][20];
            auto separate=samples[1][20];
            int changed=0,maximum=0;
            for (size_t p=0;p<reference.size();++p) if (p%4!=3) {
                int delta=std::abs(int(reference[p])-static_cast<unsigned char*>(bits)[p]);
                if (delta) ++changed;
                maximum=std::max(maximum,delta);
            }
            std::cout<<"separate="<<separate<<" changedChannels="<<changed<<" maxDifference="<<maximum<<" ";
        }
        SelectObject(dc,previous);
        DeleteObject(bitmap);
        DeleteDC(dc);
        std::cout<<"shapes="<<d.shapes.size()<<" points="<<n<<" bytes="<<out.size()<<" json="<<encode<<" read="<<parse<<" paint="<<paint<<std::endl;
    }
    Gdiplus::GdiplusShutdown(token);
}
