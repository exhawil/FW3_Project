#include "../canvas.hpp"
#include "../document.hpp"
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
        {
            auto doc=make_document(80,60,0xffffffff);
            const RECT area{90,70,170,130};
            Canvas view;
            view.use_test_dc();
            auto render=[&](const Overlay& overlay) {
                auto image=composite(doc);
                check(view.paint(window,dc,ui,*image,area,overlay),"Frame render");
                GdiFlush();
            };
            const auto pixel=[&](int x,int y){return static_cast<Pixel*>(bits)[y*w+x]&0xffffff;};
            render({});
            const auto margin=pixel(80,80);
            for(int x=90;x<170;++x) {
                check(pixel(x,69)!=margin&&pixel(x,130)!=margin,"Missing horizontal canvas frame");
                check(pixel(x,70)==0xffffff&&pixel(x,129)==0xffffff,"Frame covered canvas row");
            }
            for(int y=70;y<130;++y) {
                check(pixel(89,y)!=margin&&pixel(170,y)!=margin,"Missing vertical canvas frame");
                check(pixel(90,y)==0xffffff&&pixel(169,y)==0xffffff,"Frame covered canvas column");
            }
            paste_object(doc,create(32,32,0xffff0000),{-16,8});
            view.reset();
            Overlay outside;
            outside.outside=&doc;
            render(outside);
            check(pixel(80,85)!=margin&&pixel(95,85)==0xff0000,"Missing outside bitmap");
            check(pixel(89,85)==pixel(89,73),"Frame lost under outside preview");
            render({});
            check(pixel(80,85)==margin,"Outside preview persisted after deselect");
            LiveTransform motion{doc,nullptr,{1,0,0,1,86,0}};
            outside.live=&motion;
            render(outside);
            check(pixel(80,85)==margin&&pixel(180,85)!=margin&&pixel(165,85)==0xff0000,"Outside drag");
            std::puts("Canvas frame and outside object display passed.");
        }
        auto image=create(2201,1555,0);
        for(int y=0;y<image->height;++y) for(int x=0;x<1024;++x)
            image->row(y)[x]=0x80000000u|unsigned(x*743+y*109);
        Canvas cached,reference;
        cached.use_test_dc();
        reference.use_test_dc();
        reference.bypass_outline_cache();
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
        {
            auto oval=select_region(image->bounds(),{},parse_selection(L"select-ellipse:replace:10,25,2040,1410"),nullptr);
            Overlay overlay;
            overlay.bounds=oval->bounds;
            overlay.edges=oval->edges;
            check(overlay.edges.size()>=256,"Too few ellipse edges");
            for(int zoom:{4,2,1,4}) {
                for(int phase=0;phase<17;++phase) {
                    overlay.ants=phase%8;
                    verify(zoom,overlay);
                    check(cached.animated_outline()==reference.animated_outline(),"Outline animation changed");
                }
            }
            check(cached.outline_hits()>=16,"Outline phases not reused");
            // Both paths start with warm image tiles. Time only the redraw
            // while the phase advances, then compare the complete DIB.
            const RECT area{w/2-256,h/2-256,w/2-256+image->width/4,h/2-256+image->height/4};
            // Move one pixel per pass to invalidate the phases without dropping image tiles.
            double firstMs=0,phaseMs=0;
            for(int pass=0;pass<6;++pass) {
                auto moved=area;
                OffsetRect(&moved,(pass+1)%2,0);
                size_t onePhase=0;
                for(int n=0;n<=8;++n) {
                    overlay.ants=(n+pass)%8;
                    const auto start=std::chrono::steady_clock::now();
                    check(cached.paint(window,dc,ui,*image,moved,overlay),"Cold outline");
                    GdiFlush();
                    (n?phaseMs:firstMs)+=std::chrono::duration<double,std::milli>(
                        std::chrono::steady_clock::now()-start).count();
                    std::memcpy(result.data(),bits,result.size()*4);
                    check(reference.paint(window,dc,ui,*image,moved,overlay),"Direct outline");
                    GdiFlush();
                    check(!std::memcmp(result.data(),bits,result.size()*4),"Cold outline pixels");
                    const auto bytes=cached.outline_bytes();
                    if(n==1) onePhase=bytes/2;
                    check(bytes==onePhase*std::min(n+1,8)&&bytes<=cached.outline_full_bytes(),
                          "Stale outline underlay or excess phase memory");
                }
            }
            std::printf("First placement %.3f ms, first per phase %.3f ms (6 placements).\n",firstMs/6,phaseMs/48);
            double elapsed[2]{};
            for(int n=0;n<32;++n) {
                overlay.ants=n%8;
                for(int pass=0;pass<2;++pass) {
                    const int path=(n+pass)%2;
                    auto& canvas=path?cached:reference;
                    const auto start=std::chrono::steady_clock::now();
                    check(canvas.paint(window,dc,ui,*image,area,overlay),"Outline redraw");
                    GdiFlush();
                    elapsed[path]+=std::chrono::duration<double,std::milli>(
                        std::chrono::steady_clock::now()-start).count();
                    if(!pass) std::memcpy(result.data(),bits,result.size()*4);
                    else check(!std::memcmp(result.data(),bits,result.size()*4),"Warm outline pixels");
                }
            }
            std::printf("%zu edges, 32 warm redraws direct %.3f ms cached %.3f ms per frame.\n",
                        overlay.edges.size(),elapsed[0]/32,elapsed[1]/32);
            std::printf("Warm eight-phase outline storage %zu of %zu bytes.\n",cached.outline_bytes(),cached.outline_full_bytes());
            check(cached.outline_bytes()>0&&cached.outline_bytes()<=cached.outline_full_bytes()/2,"Sparse outline not packed");
            // Measure the idle timer separately from a brush update. Each partial
            // frame starts with a different phase in the destination.
            const RECT viewport{0,0,w,h};
            RECT clip=selection_damage(*image,area,overlay.bounds,ui.px(1));
            check(IntersectRect(&clip,&clip,&viewport)&&!EqualRect(&clip,&viewport),"Outline clip");
            double idle[2]{};
            for(int n=0;n<64;++n) {
                overlay.ants=n%8;
                for(int pass=0;pass<2;++pass) {
                    const auto start=std::chrono::steady_clock::now();
                    const auto saved=SaveDC(dc);
                    if(!pass) IntersectClipRect(dc,clip.left,clip.top,clip.right,clip.bottom);
                    check(cached.paint(window,dc,ui,*image,area,overlay,pass?RECT{}:clip),"Idle outline");
                    RestoreDC(dc,saved);
                    GdiFlush();
                    idle[pass]+=std::chrono::duration<double,std::milli>(
                        std::chrono::steady_clock::now()-start).count();
                    if(!pass) std::memcpy(result.data(),bits,result.size()*4);
                    else check(!std::memcmp(result.data(),bits,result.size()*4),"Idle outline pixels");
                }
            }
            std::printf("64 idle phases cached full %.3f ms clipped %.3f ms per frame.\n",idle[1]/64,idle[0]/64);
            for(auto dpi:{144,192,96}) {
                check(ui.update_resources(dpi,fw3::ui::Theme::light),"Outline DPI");
                for(int phase=0;phase<17;++phase) {
                    overlay.ants=phase%8;
                    verify(4,overlay);
                }
            }
            // Dense horizontal runs should keep a single full bitmap per phase.
            std::vector<Edge> dense;
            for(int y=26;y<1435;y+=4) dense.push_back({{10,y},{2050,y}});
            overlay.edges=dense;
            for(int phase=0;phase<17;++phase) {
                overlay.ants=phase%8;
                verify(4,overlay);
            }
            check(cached.outline_bytes()==cached.outline_full_bytes(),"Dense cache layout");
            // Cross pixel-centre and dash boundaries from both directions
            // with non-integral screen coordinates and clipped line ends.
            std::vector<Edge> steps;
            for(int i=0;i<1200;++i) {
                const LONG x=10+(i*127)%1940,y=25+(i*67)%1300,d=1+i%95;
                Edge e{{x,y},{x+(i%2?0:d),y+(i%2?d:0)}};
                if(i&2) std::swap(e.a,e.b);
                steps.push_back(e);
            }
            overlay.edges=steps;
            for(int dpi:{96,192,288}) {
                check(ui.update_resources(dpi,fw3::ui::Theme::light),"Edge DPI");
                for(int z:{1,2,3,4,5,7,8,11,19}) for(int n=0;n<10;++n) {
                    overlay.ants=n%8;
                    verify(z,overlay,850);
                }
            }
            check(ui.update_resources(96,fw3::ui::Theme::light),"Restore DPI");
            auto edges=oval->edges;
            overlay.edges=edges;
            for(int n=0;n<3;++n) verify(4,overlay);
            edges[0]={{350,600},{900,600}};
            verify(4,overlay);
            verify(4,overlay);
            overlay.outline[4]=50;
            verify(4,overlay);
            overlay.outline=identityAffine;
            verify(4,{});
            verify(4,overlay);
            auto cut=select_region(image->bounds(),oval,parse_selection(L"select-rect:subtract:780,320,520,644"),nullptr);
            overlay.edges=cut->edges;
            overlay.bounds=cut->bounds;
            for(int phase=0;phase<17;++phase) {
                overlay.ants=phase%8;
                const RECT edit{850,612,1070,615};
                for(int y=edit.top;y<edit.bottom;++y)
                    std::fill(image->row(y)+edit.left,image->row(y)+edit.right,0xff008899u+phase);
                cached.patch(edit);
                verify(3,overlay);
            }
            check(cached.animated_outline(),"Lost animated selection on brush update");
            verify(3,{});
            check(!cached.animated_outline(),"Selection animation after clear");
            check(!cached.outline_bytes(),"Selection bitmaps retained after clear");
            std::printf("Selection outline identical across eight phases, zoom, change and clear (%u hits).\n",
                        cached.outline_hits());
        }
        {
            auto second=create(image->width,image->height,0x80203040);
            auto third=create(image->width,image->height,0xff005599);
            verify(8,{});
            const auto flip=[&](auto& next,bool hit,int zoom) {
                check(cached.switch_visibility(image,next)==hit,"Incorrect visibility cache identity");
                image.swap(next);
                verify(zoom,{});
            };
            flip(second,false,8);
            flip(second,true,8);
            flip(second,true,8);
            flip(third,false,8);
            flip(third,true,8);
            image->row(1024)[1024]=0xffffffff;
            cached.patch({1024,1024,1025,1025});
            verify(8,{});
            flip(third,false,8);
            verify(4,{});
            flip(third,false,4);
            cached.drop_visibility();
            check(!cached.previous_bytes(),"Retained expired comparison");
            flip(second,false,8);
            cached.reset();
            std::puts("Visibility, zoom, edit, expiration and replacement matched fresh frames.");
        }
        {
            auto original=image;
            auto layers=make_document(2201,1555,0x80445566);
            layers.layers.push_back({L"brush",create(2201,1555,0x88224488),layers.bounds()});
            layers.active=1;
            auto& top=layers.current();
            top.mask=create(2201,1555,0x99000000);
            top.maskDensity=65;
            top.blend=Blend::multiply;
            image=composite(layers);
            verify(8,{});
            verify(4,{});
            for(int diameter:{3,17,33}) {
                Patch patch(diameter);
                Operation op;
                op.kind=Kind::stroke;
                op.brush=diameter;
                op.color=0xc0ffaa22;
                op.points={{0,0},{2200,1554}};
                draw_segment(layers,op,op.points.front(),op.points.back(),nullptr,&patch);
                check(patch.bytes()>0&&patch.bytes()<image->count()*2,"Not a sparse stroke");
                for(int pass=0;pass<3;++pass) {
                    if(pass) patch.swap(*top.image);
                    patch.for_each_area([&](RECT area) {
                        compose_region(layers,*image,area);
                        cached.patch(area);
                    });
                    auto fresh=composite(layers);
                    check(!std::memcmp(image->row(0),fresh->row(0),image->count()*sizeof(Pixel)),
                          "Sparse composition differs from full redraw");
                    verify(4,{},1024,fresh.get());
                    verify(8,{},1024,fresh.get());
                }
            }
            // Compare each live pointer update against full composition,
            // including reversed, clipped and overlapping spans of one stroke.
            for(int diameter:{1,7,16,31,44}) {
                Operation op;
                op.kind=Kind::stroke;
                op.brush=diameter;
                op.smoothStroke=diameter>=31;
                op.tip=diameter==31?Operation::Tip::ink:Operation::Tip::round;
                op.hardness=diameter==44?40:100;
                op.color=0xb1ee3311u+diameter*128;
                op.points={{2200,0},{-16,1512},{2050,25},{12,1554},{2020,1554}};
                if(diameter==31) op.diameters={3,31,15,9,1};
                StrokeCoverage coverage;
                Patch patch(diameter);
                for(size_t i=1;i<op.points.size();++i) {
                    StrokeDamage damage;
                    draw_segment(layers,op,op.points[i-1],op.points[i],nullptr,&patch,
                        {.coverage=&coverage,.sampleIndex=i,.damage=&damage});
                    damage.for_each_area([&](RECT area) {
                        compose_region(layers,*image,area);
                        cached.patch(area);
                    });
                    auto fresh=composite(layers);
                    check(!std::memcmp(image->row(0),fresh->row(0),image->count()*sizeof(Pixel)),
                          "Pointer bands missed changed pixels");
                    verify(4,{},1024,fresh.get());
                }
            }
            std::puts("Live brush bands, clipping, variable nib and overlap matched fresh frames.");
            cached.reset();
            image=original;
            std::puts("Sparse brush, masked blend, undo and redo matched full canvas pixels.");
        }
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
        {
            auto savedImage=image;
            image=create(2201,1555,0x80885533);
            Overlay brush;
            brush.pixelGrid=true;
            brush.grid=7;
            auto mask=select_region(image->bounds(),{},parse_selection(L"select-ellipse:replace:0,0,1110,1080"),nullptr);
            for(bool masked:{false,true}) for(double scale:{.125,.375,.75,1.,1.25,1.5625,1.953125,4.,32.}) {
                if(masked) {brush.bounds=mask->bounds;brush.edges=mask->edges;}
                const int x=w/2-int(1024*scale),y=h/2-int(1024*scale);
                const RECT dest{x,y,x+int(image->width*scale),y+int(image->height*scale)};
                cached.reset();
                check(cached.paint(window,dc,ui,*image,dest,brush),"Brush initial");
                for(int i=0;i<12;++i) {
                    const RECT part{1019+i,1022-i,1031+i,1034-i};
                    for(int row=part.top;row<part.bottom;++row)
                        std::fill(image->row(row)+part.left,image->row(row)+part.right,
                                  i%3==0?0u:i%3==1?0x801233ffu:0xff223300u);
                    cached.patch(part);
                    auto damage=brush_damage(*image,dest,part);
                    if(masked) {
                        brush.ants=i%8;
                        const auto outline=selection_damage(*image,dest,mask->bounds,ui.px(1));
                        UnionRect(&damage,&damage,&outline);
                    }
                    const RECT viewport{0,0,w,h};
                    check(IntersectRect(&damage,&damage,&viewport),"Missing brush damage");
                    const auto saved=SaveDC(dc);
                    IntersectClipRect(dc,damage.left,damage.top,damage.right,damage.bottom);
                    check(cached.paint(window,dc,ui,*image,dest,brush,damage),"Brush damage");
                    RestoreDC(dc,saved);
                    GdiFlush();
                    std::memcpy(result.data(),bits,result.size()*4);
                    reference.reset();
                    check(reference.paint(window,dc,ui,*image,dest,brush),"Brush reference");
                    GdiFlush();
                    if(std::memcmp(result.data(),bits,result.size()*4)) {
                        std::printf("Brush damage mismatch at scale %.4f step %d\n",scale,i);
                        throw std::runtime_error("Clipped brush differs from reference");
                    }
                }
            }
            cached.reset();
            reference.reset();
            image=savedImage;
            std::puts("216 clipped brush frames matched full redraws.");
        }
        // A reduced layer preview carries premultiplied pixels. Check the
        // actual Direct2D upload, also on tiles empty in the original.
        {
            auto doc=make_document(image->width,image->height,0);
            doc.layers[0].image=image;
            doc.layers[0].content=doc.bounds();
            auto top=create(image->width,image->height,0);
            for(int y=0;y<top->height;++y) for(int x=813;x<top->width;++x)
                top->row(y)[x]=unsigned(x*731+y*313)*134775813u;
            doc.layers.push_back({L"preview",top,doc.bounds()});
            LayerPreviewRows cache;
            std::shared_ptr<Image> spare;
            for(int zoom:{2,4,8,16,32,64,8,8}) {
                doc.layers.back().opacity=100-zoom;
                doc.layers.back().blend=zoom==4?Blend::multiply:Blend::normal;
                doc.layers.back().mask=zoom==16?image:nullptr;
                doc.layers.back().maskEnabled=zoom==16;
                doc.layers[0].visible=zoom!=32;
                auto full=composite(doc);
                spare=composite_area(doc,doc.bounds(),{},&spare,&cache,zoom);
                auto expected=allocate(spare->width,spare->height);
                reduce_canvas<true>(full->row(0),full->width,expected->row(0),full->width,full->height,zoom);
                check(std::equal(expected->row(0),expected->row(0)+expected->count(),spare->row(0)),
                      "Banded layer preview differs");
                Overlay overlay{};
                overlay.reducedPreview=spare.get();
                overlay.previewScale=zoom;
                cached.patch(image->bounds());
                verify(zoom,overlay,1024,full.get());
                // Applying keeps these tiles, and the next zoom must use the
                // newly committed full image rather than the pre-edit document.
                std::swap(image,full);
                verify(zoom,{});
                verify(zoom==2?4:2,{});
                std::swap(image,full);
                cached.patch(image->bounds());
                verify(zoom,{});
            }
            std::stop_source cancelled;
            cancelled.request_stop();
            check(!composite_area(doc,doc.bounds(),cancelled.get_token(),&spare,&cache,8),
                  "Cancelled preview published");
            std::puts("Banded preview pixels, Direct2D uploads and cancellation matched.");
        }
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
        {
            // Eight full tiles occupy twice the comparison budget. Both the
            // retained and evicted quadrants must survive a round trip.
            auto alternate=create(4096,4096,0x80445566);
            cached.reset();
            verify(1,{});
            verify(1,{},3072);
            check(!cached.switch_visibility(image,alternate),"Unexpected first comparison");
            check(cached.previous_bytes()==16u*1024*1024,"Comparison budget not enforced");
            image.swap(alternate);
            verify(1,{},3072);
            verify(1,{});
            check(cached.switch_visibility(image,alternate),"Missing comparison after pan");
            image.swap(alternate);
            verify(1,{});
            verify(1,{},3072);
            std::weak_ptr<Image> released=alternate;
            alternate.reset();
            check(released.expired(),"Comparison retained full source");
            auto replacement=create(4096,4096,0xff112233);
            check(!cached.switch_visibility(image,replacement),"Restored an expired image");
            image.swap(replacement);
            verify(1,{},3072);
            cached.reset();
            std::puts("Capped comparison, offscreen tiles and expired source passed.");
        }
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
