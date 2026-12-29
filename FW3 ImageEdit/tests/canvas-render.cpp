#include "../canvas.hpp"
#include "../raster_simd.hpp"
#include "../raster_rows.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

using namespace edit;

static void check(bool value,const char* message) {
    if(!value) throw std::runtime_error(message);
}

static void check_reduction() {
    unsigned seed=123;
    for(int w:{1,2,3,16,31,63,257,837,1024}) for(int h:{1,2,3,16,33,127,899,1024}) {
        std::vector<Pixel> input(size_t(w)*h);
        for(auto& p:input) p=(seed=seed*1664525u+1013904223u);
        std::fill_n(input.data(),input.size()/3,0xffffffffu);
        for(int step:{2,4,8,16,32,64}) {
            auto reduced=input;
            reduce_canvas<false>(reduced.data(),w,reduced.data(),w,h,step);
            const int stride=w+7;
            std::vector<Pixel> padded(size_t(stride)*h,0xdeadbeef);
            auto premul=input;
            for(int row=0;row<h;++row) {
                std::copy_n(input.data()+row*w,w,padded.data()+row*stride+3);
                premultiply(input.data()+row*w,premul.data()+row*w,w);
            }
            reduce_canvas<false>(premul.data(),w,premul.data(),w,h,step);
            std::vector<Pixel> direct(size_t((w+step-1)/step)*((h+step-1)/step));
            const UploadRegion region{padded.data()+3,w,h,0};
            reduce_upload_tiles({&region,1},stride,direct.data(),step);
            check(std::equal(direct.begin(),direct.end(),premul.begin()),"Direct upload differs");
            size_t at=0;
            for(int y=0;y<h;y+=step) for(int x=0;x<w;x+=step) {
                const int x1=std::min(w,x+step),y1=std::min(h,y+step);
                const unsigned n=(x1-x)*(y1-y);
                Pixel expected=0;
                for(int shift=0;shift<32;shift+=8) {
                    unsigned sum=n/2;
                    for(int j=y;j<y1;++j) for(int i=x;i<x1;++i)
                        sum+=(input[j*w+i]>>shift)&255;
                    expected|=(sum/n)<<shift;
                }
                check(expected==reduced[at++],"Reduction differs from reference");
            }
        }
    }
}

static void measure_reduction() {
    constexpr int side=1024,stride=4320;
    std::vector<Pixel> source(side*stride),staged(side*side),direct(side*side/4),bands(side*side/4);
    unsigned seed=17;
    for(bool opaque:{true,false}) {
        for(auto& p:source) {
            seed=seed*1664525u+1013904223u;
            p=opaque?seed|0xff000000u:seed;
        }
        for(int step:{2,4,8,16,32,64}) {
            std::vector<double> times[3];
            for(int i=0;i<=15;++i) {
                for(int path:{i%3,(i+1)%3,(i+2)%3}) {
                    const auto begin=std::chrono::steady_clock::now();
                    const UploadRegion region{source.data(),side,side,0};
                    if(path==2) reduce_upload_tiles({&region,1},stride,bands.data(),step);
                    else if(path) reduce_canvas<true>(source.data(),stride,direct.data(),side,side,step);
                    else {
                        for(int y=0;y<side;++y) premultiply(source.data()+y*stride,staged.data()+y*side,side);
                        reduce_canvas<false>(staged.data(),side,staged.data(),side,side,step);
                    }
                    const auto elapsed=std::chrono::steady_clock::now()-begin;
                    if(i) times[path].push_back(std::chrono::duration<double,std::micro>(elapsed).count());
                }
                const auto end=staged.begin()+side*side/(step*step);
                check(std::equal(staged.begin(),end,direct.begin())&&std::equal(staged.begin(),end,bands.begin()),
                      "Benchmark output differs");
            }
            for(auto& values:times) std::sort(values.begin(),values.end());
            std::printf("%s 1/%d staged %.1f direct %.1f bands %.1f us\n",opaque?"opaque":"mixed",step,times[0][7],times[1][7],times[2][7]);
        }
    }
}

static void check_batch(bool measure) {
    constexpr int stride=4320,height=3101;
    std::vector<Pixel> src(size_t(stride)*height);
    unsigned seed=31;
    for(auto& p:src) p=(seed=seed*1664525u+1013904223u);
    for(int step:{2,4,8,16,32,64}) {
        std::vector<UploadRegion> regions;
        size_t size=0;
        for(int y=0;y<height;y+=1024) for(int x=0;x<stride;x+=1024) {
            int w=std::min(stride-x,1024),h=std::min(height-y,1024);
            regions.push_back({src.data()+y*stride+x,w,h,size});
            size+=size_t((w+step-1)/step)*((h+step-1)/step);
        }
        std::vector<Pixel> one(size),many(size,0xffffffff);
        std::vector<double> times[2];
        const size_t limit=std::min(16,step*step/4);
        for(int i=0;i<=(measure?16:0);++i) {
            for(int path:{i%2,1-i%2}) {
                const auto begin=std::chrono::steady_clock::now();
                if(path) {
                    for(size_t j=0;j<regions.size();j+=limit)
                        reduce_upload_tiles(std::span{regions}.subspan(j,std::min(limit,regions.size()-j)),
                                            stride,many.data(),step);
                } else for(const auto& r:regions) {
                    const int pitch=(r.width+step-1)/step;
                    parallel_rows<1>(0,(r.height+63)/64,size_t(r.width)*r.height,{},[&](int k) {
                        const int y=k*64;
                        reduce_canvas<true>(r.src+y*stride,stride,one.data()+r.offset+y/step*pitch,
                                            r.width,std::min(64,r.height-y),step);
                    });
                }
                const auto elapsed=std::chrono::steady_clock::now()-begin;
                if(i) times[path].push_back(std::chrono::duration<double,std::milli>(elapsed).count());
            }
            check(one==many,"Batched edge tiles differ");
        }
        if(measure) {
            for(auto& values:times) std::sort(values.begin(),values.end());
            std::printf("20 tiles 1/%d single %.3f batch %.3f ms\n",step,
                         (times[0][7]+times[0][8])/2,(times[1][7]+times[1][8])/2);
        }
    }
}

static void check_frames() {
    constexpr int w=753,h=525;
    const auto window=CreateWindowExW(0,L"STATIC",L"",WS_POPUP,0,0,w,h,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    check(window!=nullptr,"CreateWindow");
    BITMAPINFO info{};
    info.bmiHeader={sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB};
    void* bits=nullptr;
    const auto dc=CreateCompatibleDC(nullptr);
    const auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    check(dc&&bitmap&&bits,"DIB");
    const auto old=SelectObject(dc,bitmap);
    {
        fw3::ui::Context ui;
        check(ui.update_resources(96,fw3::ui::Theme::light),"UI");
        auto image=create(2201,1555,0);
        for(int y=0;y<image->height;++y) for(int x=0;x<1024;++x)
            image->row(y)[x]=0x80000000u|unsigned(x*743+y*109);
        Canvas cached,reference;
        cached.use_test_dc();
        reference.use_test_dc();
        std::vector<Pixel> result(size_t(w)*h);
        auto verify=[&](int zoom,const Overlay& overlay,int center=1024,const Image* committed=nullptr) {
            const int left=w/2-center/zoom,top=h/2-center/zoom;
            const RECT dest{left,top,left+image->width/zoom,top+image->height/zoom};
            check(cached.paint(window,dc,ui,*image,dest,overlay),"Cached draw");
            GdiFlush();
            std::memcpy(result.data(),bits,result.size()*4);
            reference.reset();
            check(reference.paint(window,dc,ui,committed?*committed:*image,dest,
                                  committed?Overlay{}:overlay),"Fresh draw");
            GdiFlush();
            check(std::memcmp(result.data(),bits,result.size()*4)==0,"Stale pixels after zoom");
            check(cached.previous_bytes()<=16u*1024*1024,"Cache budget");
        };
        // Distinct source samples in a reduced pixel must produce identical
        // marker frames. The first sample in another screen pixel must move it.
        const auto marked=[&](POINT p,int zoom) {
            Overlay overlay;
            overlay.sourceMarker=&p;
            verify(zoom,overlay);
            return result;
        };
        verify(8,{});
        const auto clean=result;
        const auto first=marked({1025,1025},8);
        check(first!=clean,"No source marker");
        check(first==marked({1026,1025},8),"Marker moved within display pixel");
        check(first!=marked({1034,1025},8),"Marker not moved across pixels");
        verify(8,{});
        check(result==clean,"Stale source marker");
        check(marked({1025,1025},1)!=marked({1026,1025},1),"Full-size marker not moved");
        const auto center=source_marker_center({1,2},*image,{-31,-83,2201*32-31,1555*32-83});
        check(center.x==17.f&&center.y==-3.f,"Zoomed marker center changed");
        // Simulate BeginPaint's DC clip, then compare every pixel, including
        // the old ring, the border between tiles and the surrounding grid.
        int markerFrames=0;
        for(double scale:{.125,.75,1.,1.25,1.5625,1.953125,4.,32.}) {
            const int left=w/2-int(1024*scale),top=h/2-int(1024*scale);
            const RECT area{left,top,left+int(image->width*scale),top+int(image->height*scale)};
            POINT at{1021,1022};
            Overlay mark;
            mark.pixelGrid=true;
            mark.grid=7;
            mark.sourceMarker=&at;
            check(cached.paint(window,dc,ui,*image,area,mark),"Initial marker");
            for(POINT next:{POINT{1022,1022},POINT{1023,1023},POINT{1024,1024},POINT{1025,1024},
                            POINT{1025,1025},POINT{1034,1026},POINT{1014,1017}}) {
                const auto damage=marker_damage(source_marker_center(at,*image,area),
                                                source_marker_center(next,*image,area));
                at=next;
                const auto saved=SaveDC(dc);
                IntersectClipRect(dc,damage.left,damage.top,damage.right,damage.bottom);
                check(cached.paint(window,dc,ui,*image,area,mark,damage),"Partial marker");
                RestoreDC(dc,saved);
                GdiFlush();
                std::memcpy(result.data(),bits,result.size()*4);
                check(reference.paint(window,dc,ui,*image,area,mark),"Full marker");
                GdiFlush();
                if(std::memcmp(result.data(),bits,result.size()*4)!=0) {
                    std::printf("Marker error at scale %.3f (%ld,%ld)\n",scale,at.x,at.y);
                    int bad=0;
                    for(int i=0;i<w*h;++i) if(result[i]!=static_cast<Pixel*>(bits)[i]&&++bad<=4)
                        std::printf("(%d,%d) partial %08x full %08x\n",i%w,i/w,result[i],static_cast<Pixel*>(bits)[i]);
                    std::printf("%d mismatches, damage %ld,%ld..%ld,%ld\n",bad,damage.left,damage.top,damage.right,damage.bottom);
                    throw std::runtime_error("Partial marker frame differs");
                }
                ++markerFrames;
            }
        }
        std::printf("%d marker update frames matched full redraws.\n",markerFrames);
        // Preview crosses four tiles, including tiles that were previously transparent.
        const RECT previewBounds{977,993,1128,1166};
        auto committed=create(image->width,image->height,0);
        std::copy_n(image->row(0),image->count(),committed->row(0));
        verify(1,{});
        verify(4,{});
        for(Pixel color:{0x80aa5511u,0x00ffffffu,0xffcc9911u}){
            auto patch=create(previewBounds.right-previewBounds.left,previewBounds.bottom-previewBounds.top,color);
            for(int y=previewBounds.top;y<previewBounds.bottom;++y)
                std::fill(committed->row(y)+previewBounds.left,committed->row(y)+previewBounds.right,color);
            Overlay overlay{};
            overlay.adjustment=patch.get();
            overlay.adjustmentArea=previewBounds;
            cached.patch(previewBounds);
            for(int zoom:{4,1,8,2}) verify(zoom,overlay,1024,committed.get());
            cached.patch(previewBounds);
            for(int zoom:{2,8,1,4}) verify(zoom,{});
        }
        for(bool mask:{false,true}) {
            cached.reset();
            Overlay overlay{};
            overlay.rawMask=mask;
            for(int zoom:{4,1,4,1,2,4,8,4}) verify(zoom,overlay);
            check(cached.previous_bytes()>0,"No previous bitmap");
            for(int i=0;i<8;++i) {
                const RECT area{1007+i,1003+i,1038+i,1049+i};
                for(int y=area.top;y<area.bottom;++y)
                    std::fill(image->row(y)+area.left,image->row(y)+area.right,i%2?0u:0xfa31af56u);
                cached.patch(area);
                verify(8,overlay);
                verify(4,overlay);
            }
            verify(1,overlay);
            verify(2,overlay);
            verify(1,overlay);
        }
        cached.reset();
        check(!cached.previous_bytes(),"Reset retained cache");
        image=create(4096,4096,0xff234567);
        verify(1,{});
        verify(4,{});
        check(cached.previous_bytes()==16u*1024*1024,"Expected four retained full tiles");
        // Pan into four more full tiles, then return through the capped cache.
        verify(1,{},3072);
        verify(4,{},3072);
        image->row(3072)[3072]=0xffabcd12;
        cached.patch({3072,3072,3073,3073});
        verify(1,{},3072);
        verify(1,{});
        // Compare a single frame spanning >16 tiles with drawing one dirty
        // tile per frame. The short final column and row must keep their offsets.
        image=create(4320,3101,0);
        const RECT dest{10,20,550,408};
        reference.reset();
        check(reference.paint(window,dc,ui,*image,dest,{}),"Blank reference");
        for(int y=0;y<image->height;y+=1024) for(int x=0;x<image->width;x+=1024) {
            const RECT part{x,y,std::min(x+1024,image->width),std::min(y+1024,image->height)};
            for(int j=y;j<part.bottom;++j) for(int i=x;i<part.right;++i)
                image->row(j)[i]=unsigned(i)*1618033u+unsigned(j)*2654435761u;
            reference.patch(part);
            check(reference.paint(window,dc,ui,*image,dest,{}),"Single dirty tile");
        }
        GdiFlush();
        std::memcpy(result.data(),bits,result.size()*sizeof(Pixel));
        cached.reset();
        check(cached.paint(window,dc,ui,*image,dest,{}),"Batched frame");
        GdiFlush();
        check(std::memcmp(result.data(),bits,result.size()*sizeof(Pixel))==0,"Batched frame differs");
    }
    SelectObject(dc,old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    DestroyWindow(window);
}

int main(int argc,char** argv) {
    try {
        Apartment apartment(COINIT_MULTITHREADED);
        check_reduction();
        check_frames();
        check_batch(argc==2&&std::strcmp(argv[1],"--measure")==0);
        if(argc==2&&std::strcmp(argv[1],"--measure")==0) measure_reduction();
        std::puts("Reduction, layer preview, cancellation and zoom frames matched.");
        return 0;
    } catch(const std::exception& error) {
        std::fprintf(stderr,"%s\n",error.what());
        return 1;
    }
}
