#include "canvas.hpp"
#include "draw.hpp"
#include "raster_simd.hpp"
#include "raster_rows.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <smmintrin.h>

namespace edit {
namespace {
constexpr int tileSide = 1024;
constexpr size_t previousBudget=16u*1024*1024;
D2D1_COLOR_F color(COLORREF c) {
    return D2D1::ColorF(float(GetRValue(c)) / 255, float(GetGValue(c)) / 255, float(GetBValue(c)) / 255);
}

D2D1_RECT_F rect(RECT r) { return D2D1::RectF(float(r.left), float(r.top), float(r.right), float(r.bottom)); }

D2D1::Matrix3x2F matrix(const Affine& m) {
    return D2D1::Matrix3x2F(m[0],m[1],m[2],m[3],m[4],m[5]);
}

bool has_alpha(const Image& image,RECT area) {
    const auto alpha=_mm_set1_epi32(-16777216);
    const auto zero=_mm_setzero_si128();
    for(int y=area.top;y<area.bottom;++y) {
        const auto row=image.row(y);
        int x=area.left;
        for(;x+4<=area.right;x+=4) {
            const auto pixels=_mm_loadu_si128(reinterpret_cast<const __m128i*>(row+x));
            if(_mm_movemask_epi8(_mm_cmpeq_epi32(_mm_and_si128(pixels,alpha),zero))!=0xffff)
                return true;
        }
        for(;x<area.right;++x) if(row[x]>>24) return true;
    }
    return false;
}
}

TransformBox transform_box(const std::array<D2D1_POINT_2F,4>& corners,float rotateOffset) {
    TransformBox result;
    const auto mid=[](auto a,auto b){return D2D1::Point2F((a.x+b.x)/2,(a.y+b.y)/2);};
    for(size_t i=0;i<corners.size();++i) {
        result.handles[i*2]=corners[i];
        result.handles[i*2+1]=mid(corners[i],corners[(i+1)%4]);
    }
    const auto top=result.handles[1],bottom=result.handles[5];
    const float dx=top.x-bottom.x,dy=top.y-bottom.y;
    const float length=std::max(.01f,std::hypot(dx,dy));
    result.rotate={top.x+dx*rotateOffset/length,top.y+dy*rotateOffset/length};
    return result;
}

D2D1_POINT_2F source_marker_center(POINT p,const Image& image,RECT area) {
    // At reduced zoom several source samples share a single display pixel.
    const auto center=[](LONG origin,LONG span,int size,LONG index) {
        const double offset=(index+.5)*span/size;
        return float(origin+(span<size?std::floor(offset)+.5:offset));
    };
    return D2D1::Point2F(center(area.left,area.right-area.left,image.width,p.x),
                         center(area.top,area.bottom-area.top,image.height,p.y));
}

RECT marker_damage(D2D1_POINT_2F before,D2D1_POINT_2F after) {
    // Radius 6 + half of the outer 3px stroke, rounded outwards.
    return {LONG(std::floor(std::min(before.x,after.x)))-8,LONG(std::floor(std::min(before.y,after.y)))-8,
            LONG(std::ceil(std::max(before.x,after.x)))+8,LONG(std::ceil(std::max(before.y,after.y)))+8};
}

void reduce_upload_tiles(std::span<const UploadRegion> regions,int stride,Pixel* dst,int reduction) {
    // Every reduction divides 64. Assign complete averaging blocks to one writer.
    constexpr int band=64,bandsPerTile=tileSide/band;
    size_t pixels=0;
    for(const auto& r:regions) pixels+=size_t(r.width)*r.height;
    parallel_rows<1,4>(0,int(regions.size())*bandsPerTile,pixels,{},[&](int index) {
        const auto& r=regions[index/bandsPerTile];
        const int y=(index%bandsPerTile)*band;
        if(y>=r.height) return;
        const int pitch=(r.width+reduction-1)/reduction;
        reduce_canvas<true>(r.src+y*stride,stride,dst+r.offset+(y/reduction)*pitch,
                            r.width,std::min(r.height-y,band),reduction);
    });
}

void Canvas::drop_visibility() {
    if(!comparing_) return;
    comparison_.reset();
    comparing_=false;
    previousBytes_=0;
    for(auto& tile:tiles_) tile.previous={};
}

// A visibility comparison borrows the previous zoom level's storage. Never
// keep the image itself alive, or use a comparison bitmap as a zoom level.
bool Canvas::switch_visibility(const std::shared_ptr<Image>& before,const std::shared_ptr<Image>& after) {
    if(tiles_.empty()||!before||!after||before->width!=after->width||before->height!=after->height) {
        reset();
        return false;
    }
    const bool restore=comparing_&&comparison_.lock()==after;
    previousBytes_=0;
    for(auto& [current,previous]:tiles_) {
        if(!restore) previous={};
        std::swap(current,previous);
        if(!current.reduction) current.reduction=previous.reduction;
        const auto bytes=previous.bytes();
        if(bytes>previousBudget-previousBytes_) previous={};
        else previousBytes_+=bytes;
    }
    comparison_=before;
    comparing_=true;
    lastPlacement_={};
    clear_transform();
    return restore;
}

void Canvas::reset() {
    outlineCache_={};
    comparing_=false;
    comparison_.reset();
    lastPlacement_={};
    previousBytes_=0;
    columns_ = rows_ = 0;
    imageBounds_={};
    tiles_.clear();
    clear_transform();
}

void Canvas::refresh_vector_preview(bool textChanged) {
    if(textChanged) {
        liveText_.layout.Reset();
        liveText_.geometry.Reset();
        liveText_.glow={};
    }
    panText_.Reset();
    panTextAttempted_=false;
    sampleView_={};
}

void Canvas::clear_transform() {
    layers_.clear();
    movingTiles_.clear();
    liveBrush_.Reset();
    liveLayer_.Reset();
    liveText_={};
    panText_.Reset();
    panTextAttempted_=false;
    liveShape_={};
    sampledShape_={};
    liveSample_.Reset();
    sampleFill_.reset();
    sampleGradientStops_.clear();
    shapeSampleBrush_.Reset();
    shapeSampler_.Reset();
    shapeSample_.Reset();
    shapeSampleCom_.reset();
    shapePixels_.clear();
}

void Canvas::discard() {
    reset();
    checker_.Reset();
    gridBrush_.Reset();
    markerBrush_.Reset();
    frameBrush_.Reset();
    target_.Reset();
}

void Canvas::patch(RECT area) {
    drop_visibility();
    if(!IntersectRect(&area,&area,&imageBounds_)) return;
    for (int y = area.top / tileSide; y <= (area.bottom - 1) / tileSide; ++y) {
        for (int x = area.left / tileSide; x <= (area.right - 1) / tileSide; ++x) {
            auto& tile = tiles_[size_t(y) * columns_ + x];
            const RECT limits{x * tileSide, y * tileSide, (x + 1) * tileSide, (y + 1) * tileSide};
            RECT part{};
            if(!IntersectRect(&part,&limits,&area)) continue;
            for(auto* level:{&tile.current,&tile.previous})
                if(level->bitmap||level->transparent) UnionRect(&level->dirty,&level->dirty,&part);
        }
    }
}

HRESULT Canvas::prepare(HWND window,HDC dc,RECT area,const fw3::ui::Context& ui) {
    const auto size=D2D1::SizeU(UINT(area.right),UINT(area.bottom));
    if (target_) {
        if(dcOnly_) return static_cast<ID2D1DCRenderTarget*>(target_.Get())->BindDC(dc,&area);
        if (target_->GetPixelSize().width != size.width || target_->GetPixelSize().height != size.height)
            return static_cast<ID2D1HwndRenderTarget*>(target_.Get())->Resize(size);
        return S_OK;
    }
    if (!factory_) {
        const HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory_.GetAddressOf());
        if (FAILED(hr)) return hr;
    }
    HRESULT hr{};
    if(dcOnly_) {
        Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> target;
        const auto render=D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE),96,96);
        hr=factory_->CreateDCRenderTarget(&render,&target);
        if(SUCCEEDED(hr)) hr=target->BindDC(dc,&area);
        target_=std::move(target);
        hardware_=false;
    } else {
        Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> target;
        // Waiting for vblank in EndDraw can block pointer input.
        const auto properties=D2D1::HwndRenderTargetProperties(window,size,
            D2D1_PRESENT_OPTIONS_IMMEDIATELY|D2D1_PRESENT_OPTIONS_RETAIN_CONTENTS);
        auto render=D2D1::RenderTargetProperties(softwareOnly_?D2D1_RENDER_TARGET_TYPE_SOFTWARE:
            D2D1_RENDER_TARGET_TYPE_HARDWARE,D2D1::PixelFormat(),96,96);
        hr=factory_->CreateHwndRenderTarget(render,properties,&target);
        hardware_=SUCCEEDED(hr)&&!softwareOnly_;
        if(FAILED(hr)&&!softwareOnly_) {
            softwareOnly_=true;
            render.type=D2D1_RENDER_TARGET_TYPE_SOFTWARE;
            hr=factory_->CreateHwndRenderTarget(render,properties,&target);
        }
        target_=std::move(target);
    }
    if (FAILED(hr)) return hr;
    const int square = std::max(1, ui.px(8));
    const UINT side = UINT(square * 2);
    const auto paper = RGB(232, 235, 236), contrast = RGB(199, 207, 209);
    const auto pixel = [](COLORREF c) { return 0xff000000u | (Pixel(GetRValue(c)) << 16) |
                                             (Pixel(GetGValue(c)) << 8) | GetBValue(c); };
    std::vector<Pixel> pattern(size_t(side) * side);
    for (UINT y = 0; y < side; ++y)
        for (UINT x = 0; x < side; ++x)
            pattern[size_t(y) * side + x] = ((x < UINT(square)) == (y < UINT(square))) ? pixel(paper) : pixel(contrast);
    Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
    hr = target_->CreateBitmap(D2D1::SizeU(side, side), pattern.data(), side * sizeof(Pixel),
            D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE)), &bitmap);
    if (FAILED(hr)) return hr;
    return target_->CreateBitmapBrush(bitmap.Get(), D2D1::BitmapBrushProperties(
        D2D1_EXTEND_MODE_WRAP, D2D1_EXTEND_MODE_WRAP, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR), &checker_);
}

HRESULT Canvas::sample_vector_shape(const Ink& ink,const Affine& transform,float left,float top,
                                    float stepX,float stepY,int width,int height) {
    if(!shapeSampleCom_) shapeSampleCom_=std::make_unique<Apartment>(COINIT_APARTMENTTHREADED);
    const auto size=shapeSampler_?shapeSampler_->GetPixelSize():D2D1_SIZE_U{};
    HRESULT hr=S_OK;
    if(size.width!=UINT(width)||size.height!=UINT(height)) {
        sampledShape_={};
        shapeSampleBrush_.Reset();
        shapeSampler_.Reset();
        shapeSample_.Reset();
        Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
        hr=CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory));
        if(SUCCEEDED(hr)) hr=factory->CreateBitmap(UINT(width),UINT(height),GUID_WICPixelFormat32bppPBGRA,
            WICBitmapCacheOnLoad,&shapeSample_);
        if(SUCCEEDED(hr)) hr=factory_->CreateWicBitmapRenderTarget(shapeSample_.Get(),
            D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96),&shapeSampler_);
        if(SUCCEEDED(hr)) hr=shapeSampler_->CreateSolidColorBrush(D2D1::ColorF(0,0.f),&shapeSampleBrush_);
        if(FAILED(hr)) {shapeSampler_.Reset();return hr;}
    }
    shapeSampler_->BeginDraw();
    shapeSampler_->Clear(D2D1::ColorF(0,0.f));
    shapeSampler_->SetTransform(D2D1::Matrix3x2F(1.f/stepX,0,0,1.f/stepY,-left/stepX,-top/stepY));
    const auto shapeTransform=matrix(ink.matrix)*matrix(transform);
    paint_vector_shape(*shapeSampler_.Get(),*shapeSampleBrush_.Get(),ink,&shapeTransform,1,&sampledShape_);
    hr=shapeSampler_->EndDraw();
    if(FAILED(hr)) return hr;
    shapePixels_.resize(size_t(width)*height);
    hr=shapeSample_->CopyPixels(nullptr,UINT(width)*sizeof(Pixel),UINT(shapePixels_.size()*sizeof(Pixel)),
        reinterpret_cast<BYTE*>(shapePixels_.data()));
    if(FAILED(hr)) return hr;
    for(auto& pixel:shapePixels_) {
        const auto alpha=pixel>>24;
        if(alpha==0||alpha==255) continue;
        const auto channel=[&](unsigned bit) {return std::min(255u,(((pixel>>bit)&255)*255+alpha/2)/alpha);};
        pixel=(alpha<<24)|(channel(16)<<16)|(channel(8)<<8)|channel(0);
    }
    return S_OK;
}

HRESULT Canvas::draw_sampled_transform(const LiveTransform& live,RECT screen,D2D1_SIZE_U viewport) {
    const RECT limits{0,0,LONG(viewport.width),LONG(viewport.height)};
    RECT visible{};
    if(!IntersectRect(&visible,&screen,&limits)) return S_OK;
    const auto& doc=live.document;
    const int sw=visible.right-visible.left,sh=visible.bottom-visible.top;
    const auto budget=std::min<size_t>(360000,1500000/doc.layers.size());
    const auto scale=std::min(1.0,std::sqrt(double(budget)/(double(sw)*sh)));
    const int w=std::max(1,int(sw*scale)),h=std::max(1,int(sh*scale));
    std::optional<std::array<int64_t,10>> fillKey;
    if(const auto ink=live.fill) fillKey=std::array<int64_t,10>{ink->start.x,ink->start.y,
        ink->end.x,ink->end.y,ink->color,ink->endColor,ink->radial,int(ink->kind),ink->size,int(ink->pattern)};
    HRESULT hr=S_OK;
    if(!liveSample_ || !EqualRect(&sampleView_,&visible) || !EqualRect(&sampleImage_,&screen) ||
        sampleMatrix_!=live.matrix || sampleFill_!=fillKey ||
        (live.fill&&sampleGradientStops_!=live.fill->gradientStops)) {
        upload_.resize(size_t(w)*h);
        const auto dx=float(doc.width)/(screen.right-screen.left),dy=float(doc.height)/(screen.bottom-screen.top);
        const float left=(visible.left-screen.left)*dx,top=(visible.top-screen.top)*dy,stepX=dx*sw/w,stepY=dy*sh/h;
        const auto& active=doc.current();
        const Pixel* vectorPreview=nullptr;
        if(!live.vectorGroup&&live.matrix!=identityAffine&&!live.selection&&active.visible&&active.opacity&&
           active.vector&&active.vector->kind<InkKind::text) {
            hr=sample_vector_shape(*active.vector,live.matrix,left,top,stepX,stepY,w,h);
            if(FAILED(hr)) return hr;
            vectorPreview=shapePixels_.data();
        }
        if(live.fill) sample_fill(doc,live.selection,*live.fill,left,top,stepX,stepY,w,h,upload_.data());
        else sample_transform(doc,live.selection,live.matrix,left,top,stepX,stepY,w,h,upload_.data(),vectorPreview,
                              live.vectorGroup);
        premultiply(upload_.data(),upload_.data(),int(upload_.size()));
        if(!liveSample_ || liveSample_->GetPixelSize().width!=UINT(w) || liveSample_->GetPixelSize().height!=UINT(h)) {
            liveSample_.Reset();
            hr=target_->CreateBitmap(D2D1::SizeU(UINT(w),UINT(h)),nullptr,0,D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED)),&liveSample_);
        }
        if(SUCCEEDED(hr)) hr=liveSample_->CopyFromMemory(nullptr,upload_.data(),UINT(w)*sizeof(Pixel));
        if(FAILED(hr)) return hr;
        sampleMatrix_=live.matrix;sampleView_=visible;sampleImage_=screen;sampleFill_=fillKey;
        if(live.fill) sampleGradientStops_=live.fill->gradientStops;
    }
    target_->DrawBitmap(liveSample_.Get(),rect(visible),1,
        scale<1?D2D1_BITMAP_INTERPOLATION_MODE_LINEAR:D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    return S_OK;
}

bool Canvas::draw_pan_text(const Ink& ink,RECT bounds) {
    if(!std::exchange(panTextAttempted_,true)) {
        const float width=float(bounds.right-bounds.left),height=float(bounds.bottom-bounds.top);
        const float scale=std::min({1.f,4096.f/std::max(width,height),std::sqrt(1048576.f/(width*height))});
        const auto pixels=D2D1::SizeU(std::max(1u,UINT(std::floor(width*scale))),
                                      std::max(1u,UINT(std::floor(height*scale))));
        Microsoft::WRL::ComPtr<ID2D1BitmapRenderTarget> surface;
        if(FAILED(target_->CreateCompatibleRenderTarget(D2D1::SizeF(width,height),pixels,&surface))) return false;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
        if(FAILED(surface->CreateSolidColorBrush(D2D1::ColorF(ink.color&0xffffffu,(ink.color>>24)/255.f),&brush)))
            return false;
        TextArtwork text;
        text.layout=liveText_.layout;
        text.geometry=liveText_.geometry;
        text.roundedStroke=liveText_.roundedStroke;
        surface->BeginDraw();
        surface->Clear(D2D1::ColorF(0,0.f));
        surface->SetTransform(D2D1::Matrix3x2F::Translation(-float(bounds.left),-float(bounds.top)));
        try {text.draw(*surface.Get(),*brush.Get(),ink);}
        catch(...) {surface->EndDraw();return false;}
        if(FAILED(surface->EndDraw())||FAILED(surface->GetBitmap(&panText_))) return false;
    }
    if(!panText_) return false;
    target_->DrawBitmap(panText_.Get(),rect(bounds),1,ink.antialias?
        D2D1_BITMAP_INTERPOLATION_MODE_LINEAR:D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    return true;
}

HRESULT Canvas::draw_transform(const LiveTransform& live,RECT screen,D2D1_SIZE_U viewport,const RECT* margin) {
    const auto& doc=live.document;
    if(live.fill&&live.fill->kind==InkKind::bucket&&live.selection&&
       live.selection->mask.empty()&&(live.fill->color>>24)==255&&doc.active+1==doc.layers.size()) {
        const auto& layer=doc.current();
        const auto bounds=doc.bounds();
        if(EqualRect(&bounds,&live.selection->bounds)&&layer.visible&&layer.opacity==100&&
           layer.blend==Blend::normal&&!layer.effective_mask()) {
            const auto tint=D2D1::ColorF(live.fill->color&0xffffffu,1.f);
            if(!liveBrush_) {
                const auto result=target_->CreateSolidColorBrush(tint,&liveBrush_);
                if(FAILED(result)) return result;
            } else liveBrush_->SetColor(tint);
            target_->FillRectangle(rect(screen),liveBrush_.Get());
            return S_OK;
        }
    }
    if(live.fill||live.vectorGroup) return draw_sampled_transform(live,screen,viewport);
    if(!margin&&std::any_of(doc.layers.begin(),doc.layers.end(),[](const Layer& layer) {
        return layer.visible && layer.opacity && layer.image && (layer.blend!=Blend::normal || layer.effective_mask());
    })) return draw_sampled_transform(live,screen,viewport);
    if(layers_.empty()) layers_.resize(doc.layers.size());
    const float zoomX=float(screen.right-screen.left)/doc.width,zoomY=float(screen.bottom-screen.top)/doc.height;
    const auto view=D2D1::Matrix3x2F(zoomX,0,0,zoomY,float(screen.left),float(screen.top));
    const auto transformedView=matrix(live.matrix)*view;
    const auto sampling=zoomX<1?D2D1_BITMAP_INTERPOLATION_MODE_LINEAR:D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR;
    const int previewStep=std::clamp(int(.7f/std::max(zoomX,zoomY)),1,8);
    HRESULT hr=S_OK;
    const auto visible=[&](RECT area,const D2D1::Matrix3x2F& map) {
        float minX=float(viewport.width),minY=float(viewport.height),maxX=0,maxY=0;
        for(const auto x:{area.left,area.right}) for(const auto y:{area.top,area.bottom}) {
            const auto p=map.TransformPoint(D2D1::Point2F(float(x),float(y)));
            minX=std::min(minX,p.x);minY=std::min(minY,p.y);
            maxX=std::max(maxX,p.x);maxY=std::max(maxY,p.y);
        }
        return maxX>0 && maxY>0 && minX<float(viewport.width) && minY<float(viewport.height);
    };
    const auto draw_tiles=[&](const Layer& layer,std::vector<Bitmap>& cache,
                              const D2D1::Matrix3x2F& map,const Selection* selection,bool moving,float opacity,bool smooth=false) {
        RECT region=layer.content;
        if(moving && selection && !IntersectRect(&region,&region,&selection->bounds)) return;
        if(IsRectEmpty(&region) || !visible(region,map)) return;
        const int columns=(layer.image->width+tileSide-1)/tileSide;
        if(cache.empty()) cache.resize(size_t((layer.image->height+tileSide-1)/tileSide)*columns);
        target_->SetTransform(map);
        for(int ty=region.top/tileSide;ty<=(region.bottom-1)/tileSide && SUCCEEDED(hr);++ty) {
            for(int tx=region.left/tileSide;tx<=(region.right-1)/tileSide && SUCCEEDED(hr);++tx) {
                const RECT area{std::max(region.left,LONG(tx*tileSide)),std::max(region.top,LONG(ty*tileSide)),
                    std::min(region.right,LONG((tx+1)*tileSide)),std::min(region.bottom,LONG((ty+1)*tileSide))};
                if(!visible(area,map)) continue;
                auto& bitmap=cache[size_t(ty)*columns+tx];
                if(!bitmap) {
                    const int step=moving?std::min(2,previewStep):previewStep;
                    const int w=(area.right-area.left+step-1)/step,h=(area.bottom-area.top+step-1)/step;
                    RECT intersection{};
                    const bool masked=selection && IntersectRect(&intersection,&area,&selection->bounds);
                    if(masked && !moving && selection->mask.empty() && EqualRect(&intersection,&area)) continue;
                    upload_.resize(size_t(w)*h);
                    for(int y=0;y<h;++y) {
                        auto row=upload_.data()+size_t(y)*w;
                        const int sy=std::min(int(area.bottom)-1,int(area.top)+y*step+step/2);
                        const auto source=layer.image->row(sy);
                        if(step==1) premultiply(source+area.left,row,w);
                        else {
                            for(int x=0;x<w;++x) row[x]=source[std::min(int(area.right)-1,int(area.left)+x*step+step/2)];
                            premultiply(row,row,w);
                        }
                        if(masked) for(int x=0;x<w;++x) {
                            const int sx=std::min(int(area.right)-1,int(area.left)+x*step+step/2);
                            if(selection->contains(sx,sy)!=moving) row[x]=0;
                        }
                    }
                    hr=target_->CreateBitmap(D2D1::SizeU(UINT(w),UINT(h)),upload_.data(),UINT(w)*sizeof(Pixel),
                        D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                            D2D1_ALPHA_MODE_PREMULTIPLIED)),&bitmap);
                }
                if(SUCCEEDED(hr)) target_->DrawBitmap(bitmap.Get(),rect(area),opacity,
                    smooth?D2D1_BITMAP_INTERPOLATION_MODE_LINEAR:sampling);
            }
        }
    };
    const RECT clip=margin?*margin:screen;
    target_->PushAxisAlignedClip(rect(clip),D2D1_ANTIALIAS_MODE_ALIASED);
    for(size_t i=margin?doc.active:0;i<(margin?doc.active+1:doc.layers.size()) && SUCCEEDED(hr);++i) {
        const auto& layer=doc.layers[i];
        if(!layer.visible || !layer.opacity || (!layer.image && !(i==doc.active && layer.vector))) continue;
        const float opacity=layer.opacity/100.f*(margin ? .55f : 1.f);
        if(i!=doc.active) {
            draw_tiles(layer,layers_[i],view,nullptr,false,opacity);
            continue;
        }
        target_->SetTransform(D2D1::Matrix3x2F::Identity());
        const bool group=opacity<1 && (live.selection ||
            (layer.vector && !layer.vector->bitmap && (layer.vector->outline||layer.vector->textStyle.decorated())));
        if(group) {
            if(!liveLayer_) hr=target_->CreateLayer(&liveLayer_);
            if(FAILED(hr)) break;
            target_->PushLayer(D2D1::LayerParameters(rect(clip),nullptr,D2D1_ANTIALIAS_MODE_ALIASED,
                D2D1::Matrix3x2F::Identity(),opacity),liveLayer_.Get());
        }
        if(live.selection) {
            if(!margin) draw_tiles(layer,layers_[i],view,live.selection,false,1);
            draw_tiles(layer,movingTiles_,transformedView,live.selection,true,1);
        } else if(layer.vector) {
            const auto& ink=*layer.vector;
            if(ink.kind==InkKind::bitmap) {
                const Layer source{L"",ink.bitmap,ink.bitmap->bounds()};
                const auto object=matrix(ink.matrix)*matrix(live.matrix);
                const bool exact=preserves_pixel_size({object._11,object._12,object._21,object._22,object._31,object._32});
                draw_tiles(source,movingTiles_,object*view,nullptr,true,opacity,!exact);
                continue;
            }
            if(!liveBrush_) hr=target_->CreateSolidColorBrush(D2D1::ColorF(0.f,0.f,0.f,1.f),&liveBrush_);
            if(SUCCEEDED(hr)) {
                const float alpha=group?1:opacity;
                const auto tint=[&](Pixel pixel) {
                    liveBrush_->SetColor(D2D1::ColorF(pixel&0xffffffu,alpha*(pixel>>24)/255.f));
                };
                tint(ink.color);
                if(ink.kind==InkKind::text) {
                    const auto textView=matrix(ink.matrix)*transformedView;
                    target_->SetTransform(textView);
                    if(!liveText_.layout) {
                        if(live.textLayout) liveText_.layout=live.textLayout;
                        else liveText_.prepare(ink);
                    }
                    const auto bounds=layer.vectorBounds;
                    const auto effect=ink.textStyle.effect;
                    const bool useCache=live.panning&&std::max(zoomX,zoomY)>=4.f&&!IsRectEmpty(&bounds)&&
                        ink.textStyle.has_effect()&&(effect==TextEffect::neon||effect==TextEffect::smoothNeon);
                    if(!useCache||(visible(bounds,textView)&&!draw_pan_text(ink,bounds)))
                        liveText_.draw(*target_.Get(),*liveBrush_.Get(),ink);
                } else {
                    target_->SetTransform(view);
                    const auto shapeTransform=matrix(ink.matrix)*matrix(live.matrix);
                    const auto transform=ink.matrix==identityAffine&&live.matrix==identityAffine?nullptr:&shapeTransform;
                    paint_vector_shape(*target_.Get(),*liveBrush_.Get(),ink,transform,alpha,&liveShape_);
                }
            }
        } else draw_tiles(layer,movingTiles_,transformedView,nullptr,true,opacity);
        if(group) {
            target_->SetTransform(D2D1::Matrix3x2F::Identity());
            target_->PopLayer();
        }
    }
    target_->SetTransform(D2D1::Matrix3x2F::Identity());
    target_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    target_->PopAxisAlignedClip();
    return hr;
}

RECT brush_damage(const Image& image,RECT screen,RECT pixels) {
    const LONG w=screen.right-screen.left,h=screen.bottom-screen.top;
    // Keep the sampling origin of linearly filtered tiles unchanged.
    if(w<image.width||h<image.height) return screen;
    const auto x=[&](LONG n){return screen.left+double(n)*w/image.width;};
    const auto y=[&](LONG n){return screen.top+double(n)*h/image.height;};
    return {LONG(std::floor(x(pixels.left)))-1,LONG(std::floor(y(pixels.top)))-1,
            LONG(std::ceil(x(pixels.right)))+1,LONG(std::ceil(y(pixels.bottom)))+1};
}

RECT selection_damage(const Image& image,RECT screen,RECT bounds,int pixel) {
    // Every dash changes phase together, even on a one-pixel brush update.
    auto dirty=brush_damage(image,screen,bounds);
    const int pad=std::max(3,pixel)+2;
    InflateRect(&dirty,pad,pad);
    return dirty;
}

int canvas_reduction(const Image& image,RECT r) {
    const auto scale=std::max(float(r.right-r.left)/image.width,float(r.bottom-r.top)/image.height);
    int reduction=1;
    while(reduction<64&&scale*reduction<=.5f) reduction*=2;
    return reduction;
}

// Retain only the parts of a sparse outline that can contain ink. Use the
// original surface for rasterization so dash origins and pixel rounding stay intact.
void Canvas::OutlineCache::layout(float scaleX,float scaleY,LONG pad) {
    constexpr unsigned step=16;
    const unsigned w=clip.right-clip.left,h=clip.bottom-clip.top;
    const unsigned columns=(w+step-1)/step,rows=(h+step-1)/step;
    std::vector<uint8_t> used(size_t(columns)*rows);
    const auto cell=[](float value,LONG start,unsigned extent) {
        return unsigned(std::clamp(value-float(start),0.f,float(extent-1)))/step;
    };
    for(const auto& edge:edges) {
        const auto x=[&](LONG v){return float(placement.left)+v*scaleX;};
        const auto y=[&](LONG v){return float(placement.top)+v*scaleY;};
        const auto left=cell(x(std::min(edge.a.x,edge.b.x))-pad,clip.left,w);
        const auto right=cell(x(std::max(edge.a.x,edge.b.x))+pad,clip.left,w);
        const auto top=cell(y(std::min(edge.a.y,edge.b.y))-pad,clip.top,h);
        const auto bottom=cell(y(std::max(edge.a.y,edge.b.y))+pad,clip.top,h);
        for(unsigned j=top;j<=bottom;++j)
            std::fill_n(used.data()+j*columns+left,right-left+1,uint8_t{1});
    }
    // Join adjacent cells. Dense or fragmented contours cost more to copy
    // and draw as strips than as a single bitmap.
    constexpr unsigned pitch=512;
    unsigned px=0,py=0;
    for(unsigned row=0;row<rows;++row) for(unsigned col=0;col<columns;) {
        if(!used[row*columns+col]) {++col;continue;}
        const auto start=col++;
        while(col<columns&&used[row*columns+col]&&(col-start)*step<pitch) ++col;
        const D2D1_RECT_U src{start*step,row*step,std::min(w,col*step),std::min(h,(row+1)*step)};
        const auto length=src.right-src.left;
        if(px+length>pitch) {px=0;py+=step;}
        if(strips.size()>=192||pitch*(py+step)>w*h/2) {
            strips.clear();
            return;
        }
        strips.push_back({src,{px,py}});
        px+=length;
    }
    packed={pitch,py+step};
}

bool Canvas::OutlineCache::store(ID2D1RenderTarget* target,ID2D1BitmapRenderTarget* surface,Bitmap& phase) {
    Bitmap full;
    if(FAILED(surface->GetBitmap(&full))) return false;
    if(strips.empty()) {
        phase=std::move(full);
        return true;
    }
    Bitmap bitmap;
    HRESULT hr=target->CreateBitmap(packed,nullptr,0,D2D1::BitmapProperties(full->GetPixelFormat()),&bitmap);
    for(const auto& strip:strips) {
        if(FAILED(hr)) break;
        hr=bitmap->CopyFromBitmap(&strip.atlas,full.Get(),&strip.source);
    }
    if(FAILED(hr)) {
        // Reuse the fully rendered frame and keep one layout for all phases.
        phases={};
        underlay.Reset();
        strips.clear();
        phase=std::move(full);
    } else phase=std::move(bitmap);
    return true;
}

void Canvas::OutlineCache::paint(ID2D1RenderTarget* target,ID2D1Bitmap* phase) const {
    constexpr auto nearest=D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR;
    if(strips.empty()) {
        target->DrawBitmap(phase,rect(clip),1,nearest);
        return;
    }
    for(const auto& [s,p]:strips) {
        const float x=float(clip.left)+s.left,y=float(clip.top)+s.top;
        const float w=float(s.right-s.left),h=float(s.bottom-s.top);
        target->DrawBitmap(phase,D2D1::RectF(x,y,x+w,y+h),1,nearest,
                           D2D1::RectF(float(p.x),float(p.y),p.x+w,p.y+h));
    }
}

HRESULT Canvas::draw(const Image& image, RECT r, const Overlay& overlay, const fw3::ui::Context& ui,RECT damage) {
    animatedOutline_=false;
    if(overlay.edges.empty()&&!outlineCache_.edges.empty()) outlineCache_={};
    if(overlay.reducedPreview) {
        const int step=overlay.previewScale;
        if(step<2||step>64||(step&(step-1))||
           overlay.reducedPreview->width!=(image.width+step-1)/step||
           overlay.reducedPreview->height!=(image.height+step-1)/step) return E_INVALIDARG;
    }
    const auto bounds=image.bounds();
    if(!EqualRect(&bounds,&imageBounds_)) {
        drop_visibility();
        const int columns = (image.width + tileSide - 1) / tileSide;
        const int rows = (image.height + tileSide - 1) / tileSide;
        tiles_.clear();
        previousBytes_=0;
        tiles_.resize(size_t(columns) * rows);
        imageBounds_=bounds;
        columns_ = columns;
        rows_ = rows;
    }
    const auto viewport = target_->GetPixelSize();
    const float scaleX = float(r.right - r.left) / float(image.width);
    const float scaleY = float(r.bottom - r.top) / float(image.height);
    const int reduction=overlay.reducedPreview?overlay.previewScale:canvas_reduction(image,r);
    const auto reduced=[&](LONG n){return UINT((n+reduction-1)/reduction);};
    const auto mapped = [&](RECT a) { return D2D1::RectF(float(r.left) + float(a.left)*scaleX,
        float(r.top) + float(a.top)*scaleY, float(r.left) + float(a.right)*scaleX,
        float(r.top) + float(a.bottom)*scaleY); };
    target_->BeginDraw();
    target_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    const RECT full{0,0,LONG(viewport.width),LONG(viewport.height)};
    // Clipping a linearly interpolated bitmap can change its sampling phase.
    const bool wholeImage=damage.left<=r.left&&damage.top<=r.top&&damage.right>=r.right&&damage.bottom>=r.bottom;
    const bool partial=((scaleX>=1.f&&scaleY>=1.f)||wholeImage)&&!IsRectEmpty(&damage)&&!EqualRect(&damage,&full);
    const RECT viewBounds=partial?damage:full;
    if(partial) target_->PushAxisAlignedClip(rect(damage),D2D1_ANTIALIAS_MODE_ALIASED);
    target_->Clear(color(ui.colors().canvas));
    if(!overlay.rawMask) {
        checker_->SetTransform(D2D1::Matrix3x2F::Translation(float(r.left),float(r.top)));
        target_->FillRectangle(rect(r),checker_.Get());
    }
    HRESULT hr=overlay.live?draw_transform(*overlay.live,r,viewport):S_OK;
    // Reuse one upload buffer and join workers once per batch. Direct2D calls
    // remain on the drawing thread in the original tile order.
    constexpr size_t maxTiles=16,batchPixels=tileSide*tileSide/4;
    struct Pending { Level* tile; D2D1_RECT_U dest; D2D1_RECT_F screen; };
    std::array<Pending,maxTiles> pending;
    std::array<UploadRegion,maxTiles> regions;
    size_t pendingCount=0,used=0;
    const auto interpolation=scaleX>=1.f?D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR:
                                         D2D1_BITMAP_INTERPOLATION_MODE_LINEAR;
    const auto flush=[&]() {
        if(!pendingCount||FAILED(hr)) return;
        if(upload_.size()<used) upload_.resize(used);
        reduce_upload_tiles({regions.data(),pendingCount},image.width,upload_.data(),reduction);
        for(size_t i=0;i<pendingCount;++i) {
            const auto& [level,dest,screen]=pending[i];
            hr=level->bitmap->CopyFromMemory(&dest,upload_.data()+regions[i].offset,
                                              (dest.right-dest.left)*sizeof(Pixel));
            if(FAILED(hr)) break;
            level->dirty={};
            target_->DrawBitmap(level->bitmap.Get(),screen,1,interpolation);
        }
        pendingCount=used=0;
    };
    for (int y = 0; !overlay.live && y < rows_ && SUCCEEDED(hr); ++y) {
        for (int x = 0; x < columns_ && SUCCEEDED(hr); ++x) {
            const RECT a{x * tileSide, y * tileSide, std::min(image.width, (x + 1) * tileSide),
                                                       std::min(image.height, (y + 1) * tileSide)};
            const auto screen = mapped(a);
            if(screen.right<=viewBounds.left||screen.bottom<=viewBounds.top||
               screen.left>=viewBounds.right||screen.top>=viewBounds.bottom) continue;
            auto& [tile,previous] = tiles_[size_t(y) * columns_ + x];
            if(tile.reduction!=reduction) {
                drop_visibility();
                // Zooming across a reduction threshold often reverses on the
                // next wheel tick. Keep one prior level within a canvas-wide cap.
                previousBytes_-=previous.bytes();
                std::swap(tile,previous);
                if(tile.reduction!=reduction) {
                    tile={};
                    tile.reduction=reduction;
                    tile.dirty=a;
                }
                const auto bytes=previous.bytes();
                if(bytes>previousBudget-previousBytes_) previous={};
                else previousBytes_+=bytes;
            }
            if (!tile.bitmap) {
                // Untouched transparent tiles already look correct over the checkerboard.
                RECT affected{};
                if(!overlay.reducedPreview&&!overlay.rawMask&&!(overlay.adjustment&&IntersectRect(&affected,&a,&overlay.adjustmentArea))&&
                   !has_alpha(image,tile.transparent?tile.dirty:a)) {
                    tile.transparent=true;
                    tile.dirty={};
                    continue;
                }
                tile.dirty = a;
                hr = target_->CreateBitmap(D2D1::SizeU(reduced(a.right-a.left), reduced(a.bottom-a.top)),
                    D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                                             D2D1_ALPHA_MODE_PREMULTIPLIED)), &tile.bitmap);
                if (FAILED(hr)) break;
                tile.transparent=false;
            }
            auto d = tile.dirty;
            if (!IsRectEmpty(&d)) {
                d.left-=d.left%reduction;
                d.top-=d.top%reduction;
                d.right=std::min(a.right,LONG(reduced(d.right)*reduction));
                d.bottom=std::min(a.bottom,LONG(reduced(d.bottom)*reduction));
                const int width = d.right - d.left;
                const int height=d.bottom-d.top;
                RECT part{};
                const bool adjusted=overlay.adjustment&&IntersectRect(&part,&d,&overlay.adjustmentArea);
                const auto dest = D2D1::RectU(reduced(d.left-a.left), reduced(d.top-a.top),
                                              reduced(d.right-a.left), reduced(d.bottom-a.top));
                if(overlay.reducedPreview) {
                    const auto& preview=*overlay.reducedPreview;
                    hr=tile.bitmap->CopyFromMemory(&dest,preview.row(d.top/reduction)+d.left/reduction,preview.stride());
                    if(FAILED(hr)) break;
                    tile.dirty={};
                    target_->DrawBitmap(tile.bitmap.Get(),screen,1,interpolation);
                    continue;
                }
                if(reduction>1&&!overlay.rawMask&&!adjusted) {
                    const size_t pixels=size_t(reduced(width))*reduced(height);
                    if(pendingCount==maxTiles||used+pixels>batchPixels) flush();
                    if(FAILED(hr)) break;
                    pending[pendingCount]={&tile,dest,screen};
                    regions[pendingCount++]={image.row(d.top)+d.left,width,height,used};
                    used+=pixels;
                    continue;
                }
                flush();
                if(FAILED(hr)) break;
                upload_.resize(size_t(width)*height);
                for(int row=d.top;row<d.bottom;++row) {
                    const auto source=image.row(row)+d.left;
                    const auto output=upload_.data()+size_t(row-d.top)*width;
                    if(overlay.rawMask) mask_gray_row(source,output,width);
                    else premultiply(source,output,width);
                }
                if(adjusted) {
                    const auto& area=overlay.adjustmentArea;
                    for(int row=part.top;row<part.bottom;++row)
                        premultiply(overlay.adjustment->row(row-area.top)+(part.left-area.left),
                            upload_.data()+size_t(row-d.top)*width+(part.left-d.left),part.right-part.left);
                }
                if(reduction>1) reduce_canvas<false>(upload_.data(),width,upload_.data(),width,height,reduction);
                hr = tile.bitmap->CopyFromMemory(&dest, upload_.data(), reduced(width) * sizeof(Pixel));
                if (FAILED(hr)) break;
                tile.dirty = {};
            } else if(pendingCount) {
                flush();
                if(FAILED(hr)) break;
            }
            target_->DrawBitmap(tile.bitmap.Get(),screen,1,interpolation);
        }
    }
    flush();
    // Only the active object extends into the workspace. Never composite
    // these dimmed pixels into the document or write them to an export.
    if(SUCCEEDED(hr)&&overlay.outside) {
        const LiveTransform idle{*overlay.outside,nullptr,identityAffine};
        const auto& motion=overlay.live?*overlay.live:idle;
        const auto& layer=motion.document.current();
        const auto sourceBounds=motion.selection?motion.selection->bounds:layer.vector?layer.vectorBounds:layer.content;
        const auto basis=layer.vector?matrix(layer.vector->matrix):D2D1::Matrix3x2F::Identity();
        const auto transform=basis*matrix(motion.matrix)*
            D2D1::Matrix3x2F(scaleX,0,0,scaleY,float(r.left),float(r.top));
        D2D1_RECT_F extent{float(full.right),float(full.bottom),0,0};
        for(auto x:{sourceBounds.left,sourceBounds.right}) for(auto y:{sourceBounds.top,sourceBounds.bottom}) {
            const auto p=transform.TransformPoint(D2D1::Point2F(float(x),float(y)));
            extent.left=std::min(extent.left,p.x);extent.top=std::min(extent.top,p.y);
            extent.right=std::max(extent.right,p.x);extent.bottom=std::max(extent.bottom,p.y);
        }
        for(const RECT strip:{RECT{0,0,full.right,r.top},RECT{0,r.bottom,full.right,full.bottom},
                              RECT{0,r.top,r.left,r.bottom},RECT{r.right,r.top,full.right,r.bottom}}) {
            RECT clip{};
            if(!IntersectRect(&clip,&strip,&viewBounds)||extent.right<=clip.left||extent.bottom<=clip.top||
               extent.left>=clip.right||extent.top>=clip.bottom) continue;
            hr=draw_transform(motion,r,viewport,&clip);
            if(FAILED(hr)) break;
        }
    }
    // Keep the frame entirely in the workspace, including at 100% zoom.
    if(SUCCEEDED(hr)) {
        const auto ink=color(ui.colors().muted);
        if(!frameBrush_) target_->CreateSolidColorBrush(ink,&frameBrush_);
        if(frameBrush_) {
            frameBrush_->SetColor(ink);
            const float stroke=float(std::max(1,ui.px(1))),half=stroke*.5f;
            target_->DrawRectangle(D2D1::RectF(r.left-half,r.top-half,r.right+half,r.bottom+half),
                                   frameBrush_.Get(),stroke);
        }
    }
    if(SUCCEEDED(hr) && overlay.preview) {
        const auto& ink=*overlay.preview;
        const auto color=D2D1::ColorF(ink.color&0xffffffu,float(ink.color>>24)/255.0f);
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
        if(SUCCEEDED(target_->CreateSolidColorBrush(color,&brush))) {
            const auto clip=ink.kind==InkKind::gradient && !IsRectEmpty(&overlay.bounds)?overlay.bounds:image.bounds();
            target_->PushAxisAlignedClip(mapped(clip),D2D1_ANTIALIAS_MODE_ALIASED);
            target_->SetTransform(D2D1::Matrix3x2F(scaleX,0,0,scaleY,float(r.left),float(r.top)));
            if(ink.kind==InkKind::gradient) {
                Ink ruler=ink;ruler.kind=InkKind::line;ruler.size=3;
                brush->SetColor(D2D1::ColorF(D2D1::ColorF::Black));
                draw_shape(*target_.Get(),*brush.Get(),ruler);
                ruler.size=1;
                brush->SetColor(D2D1::ColorF(D2D1::ColorF::White));
                draw_shape(*target_.Get(),*brush.Get(),ruler);
            } else {
                paint_vector_shape(*target_.Get(),*brush.Get(),ink);
            }
            target_->SetTransform(D2D1::Matrix3x2F::Identity());
            target_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
            target_->PopAxisAlignedClip();
        }
    }
    const bool pixelGrid=overlay.pixelGrid&&std::min(scaleX,scaleY)>=4.f;
    RECT gridArea{};
    if(SUCCEEDED(hr)&&(pixelGrid||overlay.grid>0)&&IntersectRect(&gridArea,&viewBounds,&r)) {
        if(!gridBrush_)
            (void)target_->CreateSolidColorBrush(D2D1::ColorF(0x9eb8cb),&gridBrush_);
        if(gridBrush_) {
            const float left=float(gridArea.left),top=float(gridArea.top);
            const float right=float(gridArea.right),bottom=float(gridArea.bottom);
            const auto lines=[&](float sx,float sy,float opacity) {
                gridBrush_->SetOpacity(opacity);
                for(int index=std::max(1,int(std::ceil((left-r.left)/sx)));; ++index) {
                    const float x=r.left+index*sx;
                    if(x>=right) break;
                    const float edge=std::floor(x)+.5f;
                    target_->DrawLine(D2D1::Point2F(edge,top),D2D1::Point2F(edge,bottom),gridBrush_.Get(),1);
                }
                for(int index=std::max(1,int(std::ceil((top-r.top)/sy)));; ++index) {
                    const float y=r.top+index*sy;
                    if(y>=bottom) break;
                    const float edge=std::floor(y)+.5f;
                    target_->DrawLine(D2D1::Point2F(left,edge),D2D1::Point2F(right,edge),gridBrush_.Get(),1);
                }
            };
            if(pixelGrid) lines(scaleX,scaleY,.30f);
            if(overlay.grid>0) {
                const auto step=[](float pixels) { return pixels>=8?pixels:pixels*std::ceil(8/pixels); };
                lines(step(overlay.grid*scaleX),step(overlay.grid*scaleY),.48f);
            }
        }
    }
    if (SUCCEEDED(hr) && (!IsRectEmpty(&overlay.bounds) || !overlay.polygon.empty() || overlay.box)) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> border;
        if (SUCCEEDED(target_->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::Black), &border))) {
            if(overlay.crop&&!IsRectEmpty(&overlay.bounds)) {
                const auto a=mapped(overlay.bounds);
                border->SetOpacity(.44f);
                target_->FillRectangle(D2D1::RectF(float(r.left),float(r.top),float(r.right),a.top),border.Get());
                target_->FillRectangle(D2D1::RectF(float(r.left),a.bottom,float(r.right),float(r.bottom)),border.Get());
                target_->FillRectangle(D2D1::RectF(float(r.left),a.top,a.left,a.bottom),border.Get());
                target_->FillRectangle(D2D1::RectF(a.right,a.top,float(r.right),a.bottom),border.Get());
                border->SetOpacity(1.f);
            }
            const auto& m=overlay.outline;
            const auto origin=[&](POINT p) {
                return D2D1::Point2F(float(r.left)+(p.x*m[0]+p.y*m[2]+m[4])*scaleX,
                    float(r.top)+(p.x*m[1]+p.y*m[3]+m[5])*scaleY);
            };
            const bool axisEdges=overlay.edges.size()>=256&&overlay.polygon.empty()&&!overlay.box&&
#ifdef FW3_CANVAS_TEST
                !bypassOutline_&&
#endif
                overlay.outline==identityAffine;
            const auto outline=[&](ID2D1RenderTarget* output,float stroke,ID2D1StrokeStyle* style) {
                const auto line=[&](D2D1_POINT_2F a,D2D1_POINT_2F b) {
                    const float margin=stroke*.5f+1;
                    if(std::max(a.x,b.x)<-margin||std::max(a.y,b.y)<-margin||
                       std::min(a.x,b.x)>viewport.width+margin||std::min(a.y,b.y)>viewport.height+margin)
                        return;
                    animatedOutline_|=style!=nullptr;
                    if(axisEdges&&(a.x==b.x||a.y==b.y)) {
                        const float p=a.x==b.x?a.y:a.x,q=a.x==b.x?b.y:b.x;
                        const float length=std::abs(p-q);
                        constexpr float guard=.08f;
                        // Every segment starts a fresh dash pattern. A segment
                        // wholly within the leading gap contributes no white.
                        if(style&&overlay.ants%8>=4&&length+guard<(8-overlay.ants%8)*stroke) return;
                        // Flat caps and aliased rendering cannot cover a pixel
                        // between adjacent pixel centres. Allow for subpixel rounding.
                        if(length<1.f&&std::floor(std::min(p,q)+(.5f-guard))==std::floor(std::max(p,q)+(.5f+guard)))
                            return;
                    }
                    output->DrawLine(a,b,border.Get(),stroke,style);
                };
                if(overlay.object && overlay.box) {
                    const auto& h=overlay.box->handles;
                    for(size_t i=0;i<8;i+=2) line(h[i],h[(i+2)%8]);
                    return;
                }
                if(!overlay.polygon.empty()) {
                    auto points=overlay.polygon;
                    auto previous=points.back();
                    if(overlay.polygonEnd) {previous=points.front();points=points.subspan(1);}
                    for(const auto p : points) {
                        line(origin(previous),origin(p));
                        previous=p;
                    }
                    if(overlay.polygonEnd) line(origin(previous),origin(*overlay.polygonEnd));
                } else if(!overlay.edges.empty()) {
                    for(const auto& edge : overlay.edges)
                        line(origin(edge.a),origin(edge.b));
                } else if(overlay.ellipse) {
                    const auto area=mapped(overlay.bounds);
                    const auto e=D2D1::Ellipse(D2D1::Point2F((area.left+area.right)/2,(area.top+area.bottom)/2),
                        (area.right-area.left)/2,(area.bottom-area.top)/2);
                    animatedOutline_|=style!=nullptr;
                    output->DrawEllipse(e,border.Get(),stroke,style);
                } else if(!IsRectEmpty(&overlay.bounds)) {
                    const auto b=overlay.bounds;
                    const POINT corners[]={{b.left,b.top},{b.right,b.top},{b.right,b.bottom},{b.left,b.bottom}};
                    for(size_t i=0;i<4;++i) line(origin(corners[i]),origin(corners[(i+1)%4]));
                }
            };
            auto& dashed=dashed_[overlay.ants%dashed_.size()];
            const float width=std::max(1.f,float(ui.px(1)));
            if(!dashed) {
                constexpr float pattern[]{4.f,4.f};
                const auto properties=D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_FLAT,D2D1_CAP_STYLE_FLAT,
                    D2D1_CAP_STYLE_FLAT,D2D1_LINE_JOIN_MITER,10,D2D1_DASH_STYLE_CUSTOM,float(overlay.ants));
                factory_->CreateStrokeStyle(properties,pattern,2,&dashed);
            }
            const auto drawOutline=[&](ID2D1RenderTarget* output) {
                border->SetColor(D2D1::ColorF(D2D1::ColorF::Black));
                outline(output,3,nullptr);
                border->SetColor(D2D1::ColorF(D2D1::ColorF::White));
                if(dashed) outline(output,width,dashed.Get());
            };
            // Keep the eight original dash phases, including the separate
            // stroke origin of each edge. Cache only the transparent overlay.
            const auto reuseOutline=[&]() -> bool {
#ifdef FW3_CANVAS_TEST
                if(bypassOutline_) return false;
#endif
                if(!dashed||overlay.edges.size()<256||overlay.edges.size_bytes()>1024*1024||
                   overlay.outline!=identityAffine||overlay.box||!overlay.polygon.empty()||
                   overlay.polygonEnd||overlay.crop) return false;
                const auto box=mapped(overlay.bounds);
                const auto pad=LONG(std::ceil(std::max(3.f,width)))+2;
                RECT clip{LONG(std::floor(box.left))-pad,LONG(std::floor(box.top))-pad,
                          LONG(std::ceil(box.right))+pad,LONG(std::ceil(box.bottom))+pad};
                if(!IntersectRect(&clip,&clip,&full)) return false;
                const auto size=D2D1::SizeU(clip.right-clip.left,clip.bottom-clip.top);
                auto& cache=outlineCache_;
                // Cap the eight BGRA images together at 16 MiB.
                if(uint64_t(size.width)*size.height>524288) {
                    cache={};
                    return false;
                }
                if(!EqualRect(&cache.image,&bounds)||!EqualRect(&cache.placement,&r)||
                   !EqualRect(&cache.clip,&clip)||cache.width!=width||
                   cache.edges.size()!=overlay.edges.size()||
                   std::memcmp(cache.edges.data(),overlay.edges.data(),overlay.edges.size_bytes())) {
                    cache={};
                    try {cache.edges.assign(overlay.edges.begin(),overlay.edges.end());}
                    catch(const std::bad_alloc&) {return false;}
                    cache.image=bounds;
                    cache.placement=r;
                    cache.clip=clip;
                    cache.width=width;
                    return false; // Avoid creating bitmaps during a continuous pan.
                }
                auto& phase=cache.phases[overlay.ants%cache.phases.size()];
                if(!phase) {
                    Microsoft::WRL::ComPtr<ID2D1BitmapRenderTarget> surface;
                    if(FAILED(target_->CreateCompatibleRenderTarget(
                        D2D1::SizeF(float(size.width),float(size.height)),size,&surface))) return false;
                    if(!cache.packed.width) {
                        try {cache.layout(scaleX,scaleY,pad);}
                        catch(const std::bad_alloc&) {cache.strips.clear();}
                        if(!cache.packed.width) cache.packed=size;
                    }
                    surface->BeginDraw();
                    surface->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
                    surface->Clear(D2D1::ColorF(0,0.f));
                    surface->SetTransform(D2D1::Matrix3x2F::Translation(-float(clip.left),-float(clip.top)));
                    // A packed copy is independent of the surface. Reuse its
                    // black stroke until all white dash phases are ready.
                    if(cache.strips.empty()) drawOutline(surface.Get());
                    else {
                        if(cache.underlay) cache.paint(surface.Get(),cache.underlay.Get());
                        else {
                            border->SetColor(D2D1::ColorF(D2D1::ColorF::Black));
                            outline(surface.Get(),3,nullptr);
                            if(FAILED(surface->EndDraw())) return false;
                            Bitmap copy;
                            if(cache.store(target_.Get(),surface.Get(),copy)&&!cache.strips.empty())
                                cache.underlay=std::move(copy);
                            surface->BeginDraw();
                        }
                        border->SetColor(D2D1::ColorF(D2D1::ColorF::White));
                        outline(surface.Get(),width,dashed.Get());
                        if(std::count_if(cache.phases.begin(),cache.phases.end(),
                            [](const auto& bitmap){return !bitmap;})==1) cache.underlay.Reset();
                    }
                    if(FAILED(surface->EndDraw())||!animatedOutline_||!cache.store(target_.Get(),surface.Get(),phase)) return false;
                } else {
                    animatedOutline_=true;
#ifdef FW3_CANVAS_TEST
                    ++outlineHits_;
#endif
                }
                cache.paint(target_.Get(),phase.Get());
                return true;
            };
            if(!reuseOutline()) drawOutline(target_.Get());
            if(overlay.polygonEnd&&!overlay.polygon.empty()) {
                const auto p=origin(overlay.polygon.front());
                const float radius=float(ui.px(3));
                const auto marker=D2D1::Ellipse(p,radius,radius);
                target_->FillEllipse(marker,border.Get());
                border->SetColor(D2D1::ColorF(D2D1::ColorF::Black));
                target_->DrawEllipse(marker,border.Get(),width);
            }
            if(overlay.box&&!overlay.outlineOnly) {
                const auto& box=*overlay.box;
                const auto stroke=float(ui.px(1));
                if(!overlay.crop) {
                    const auto link=box.handles[1];
                    border->SetColor(D2D1::ColorF(D2D1::ColorF::Black));
                    target_->DrawLine(link,box.rotate,border.Get(),3*stroke);
                    border->SetColor(D2D1::ColorF(D2D1::ColorF::White));
                    target_->DrawLine(link,box.rotate,border.Get(),stroke);
                }
                const float size=float(ui.px(4));
                for(const auto pt:box.handles) {
                    const auto handle=D2D1::RectF(pt.x-size,pt.y-size,pt.x+size,pt.y+size);
                    border->SetColor(D2D1::ColorF(D2D1::ColorF::White));
                    target_->FillRectangle(handle,border.Get());
                    border->SetColor(D2D1::ColorF(D2D1::ColorF::Black));
                    target_->DrawRectangle(handle,border.Get(),stroke);
                }
                if(!overlay.crop) {
                    const auto circle=D2D1::Ellipse(box.rotate,size+stroke,size+stroke);
                    border->SetColor(D2D1::ColorF(D2D1::ColorF::White));
                    target_->FillEllipse(circle,border.Get());
                    border->SetColor(D2D1::ColorF(D2D1::ColorF::Black));
                    target_->DrawEllipse(circle,border.Get(),stroke);
                }
            }
        }
    }
    if(SUCCEEDED(hr)&&overlay.textCursor) {
        const auto& cursor=*overlay.textCursor;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
        if(SUCCEEDED(target_->CreateSolidColorBrush(D2D1::ColorF(0x5795f4,.33f),&brush))) {
            target_->PushAxisAlignedClip(rect(r),D2D1_ANTIALIAS_MODE_ALIASED);
            target_->SetTransform(cursor.projection);
            for(const auto& box:cursor.selection)
                target_->FillRectangle(D2D1::RectF(box.left,box.top,box.left+box.width,box.top+box.height),brush.Get());
            target_->SetTransform(D2D1::Matrix3x2F::Identity());
            const auto stroke=float(std::max(1,ui.px(1)));
            brush->SetColor(D2D1::ColorF(D2D1::ColorF::Black));
            target_->DrawLine(cursor.top,cursor.bottom,brush.Get(),stroke+2);
            brush->SetColor(D2D1::ColorF(D2D1::ColorF::White));
            target_->DrawLine(cursor.top,cursor.bottom,brush.Get(),stroke);
            target_->PopAxisAlignedClip();
        }
    }
    if(SUCCEEDED(hr)&&overlay.sourceMarker) {
        const auto p=*overlay.sourceMarker;
        const RECT imageBounds=image.bounds();
        if(PtInRect(&imageBounds,p)) {
            const auto center=source_marker_center(p,image,r);
            auto& marker=markerBrush_;
            if(marker||SUCCEEDED(target_->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::Black),&marker))) {
                marker->SetColor(D2D1::ColorF(D2D1::ColorF::Black));
                const auto ring=D2D1::Ellipse(center,6,6);
                target_->DrawEllipse(ring,marker.Get(),3);
                marker->SetColor(D2D1::ColorF(D2D1::ColorF::White));
                target_->DrawEllipse(ring,marker.Get(),1);
                target_->DrawLine(D2D1::Point2F(center.x-3,center.y),D2D1::Point2F(center.x+3,center.y),marker.Get(),1);
                target_->DrawLine(D2D1::Point2F(center.x,center.y-3),D2D1::Point2F(center.x,center.y+3),marker.Get(),1);
            }
        }
    }
    if(SUCCEEDED(hr)&&(overlay.line||overlay.snapPoint||overlay.selectionHint)) {
        const auto screen=[&](D2D1_POINT_2F p) {
            return D2D1::Point2F(r.left+p.x*scaleX,r.top+p.y*scaleY);
        };
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> hint;
        if(SUCCEEDED(target_->CreateSolidColorBrush(color(ui.colors().surface),&hint))) {
            target_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            if(overlay.snapPoint) {
                const auto ring=D2D1::Ellipse(screen(*overlay.snapPoint),float(ui.px(5)),float(ui.px(5)));
                target_->FillEllipse(ring,hint.Get());
                hint->SetColor(color(ui.colors().accent));
                target_->DrawEllipse(ring,hint.Get(),float(ui.px(2)));
            }
            const auto drawBadge=[&](const wchar_t* caption,UINT32 count,D2D1_POINT_2F origin,int widthDip) {
                const int size=ui.px(11);
                if(size!=hintFontSize_) {
                    hintFormat_.Reset();
                    Microsoft::WRL::ComPtr<IDWriteFactory> factory;
                    if(SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
                        reinterpret_cast<IUnknown**>(factory.GetAddressOf())))&&
                        SUCCEEDED(factory->CreateTextFormat(L"Segoe UI",nullptr,DWRITE_FONT_WEIGHT_SEMI_BOLD,
                            DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,float(size),L"",&hintFormat_))) {
                        hintFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                        hintFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                        hintFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                        hintFontSize_=size;
                    }
                }
                if(!hintFormat_) return;
                const float width=float(ui.px(widthDip)),height=float(ui.px(19));
                const float left=std::clamp(origin.x,0.f,std::max(0.f,float(viewport.width)-width));
                const float top=std::clamp(origin.y,0.f,std::max(0.f,float(viewport.height)-height));
                const auto badge=D2D1::RectF(left,top,left+width,top+height);
                const auto body=D2D1::RoundedRect(badge,float(ui.px(4)),float(ui.px(4)));
                hint->SetColor(color(ui.colors().surface));
                target_->FillRoundedRectangle(body,hint.Get());
                hint->SetColor(color(ui.colors().border));
                target_->DrawRoundedRectangle(body,hint.Get());
                hint->SetColor(color(ui.colors().text));
                target_->DrawText(caption,count,hintFormat_.Get(),badge,hint.Get());
            };
            if(overlay.line) {
                const auto [a,b]=*overlay.line;
                if(a.x!=b.x||a.y!=b.y) {
                    const float angle=std::atan2(b.y-a.y,b.x-a.x)*180.f/3.141592654f;
                    const int tenths=(int(std::lround(angle*10))+3600)%3600;
                    wchar_t caption[16]{};
                    const int count=tenths%10?swprintf_s(caption,L"%d.%d°",tenths/10,tenths%10):
                        swprintf_s(caption,L"%d°",tenths/10);
                    const auto center=screen(D2D1::Point2F((a.x+b.x)*.5f,(a.y+b.y)*.5f));
                    if(count>0) drawBadge(caption,UINT32(count),
                        D2D1::Point2F(center.x+ui.px(8),center.y-ui.px(27)),53);
                }
            }
            if(overlay.selectionHint) {
                const auto [position,combine]=*overlay.selectionHint;
                constexpr const wchar_t* marks[]{L"",L"+",L"−",L"∩",L"⊕"};
                drawBadge(marks[unsigned(combine)],1,
                    D2D1::Point2F(float(position.x+ui.px(13)),float(position.y+ui.px(14))),19);
            }
        }
    }
    if(partial) target_->PopAxisAlignedClip();
    const HRESULT end = target_->EndDraw();
    return FAILED(hr) ? hr : end;
}

bool Canvas::paint(HWND window,HDC dc,const fw3::ui::Context& ui,const Image& image,RECT imageRect,
                   const Overlay& overlay,RECT damage) {
    if(!overlay.live && (!layers_.empty() || liveSample_)) clear_transform();
    RECT area{};
    GetClientRect(window, &area);
    for(int attempt=0;attempt<3;++attempt) {
        if(!target_||!EqualRect(&lastPlacement_,&imageRect)||
           target_->GetPixelSize().width!=UINT(area.right)||target_->GetPixelSize().height!=UINT(area.bottom))
            damage={};
        auto hr=prepare(window,dc,area,ui);
        if (SUCCEEDED(hr)) {
            try { hr = draw(image, imageRect, overlay, ui,damage); }
            catch (...) { discard(); throw; }
        }
        if(SUCCEEDED(hr)) {
            lastPlacement_=imageRect;
            if(dcOnly_) return true;
            auto* target=static_cast<ID2D1HwndRenderTarget*>(target_.Get());
            // A presentation that Direct2D treated as occluded may still have an
            // exposed Win32 canvas. Confirm this before falling back to the paint DC.
            if(!(target->CheckWindowState()&D2D1_WINDOW_STATE_OCCLUDED)) return true;
            POINT center{area.right/2,area.bottom/2};
            if(!ClientToScreen(window,&center)) return true;
            const auto exposed=WindowFromPoint(center);
            if(exposed!=window&&!IsChild(window,exposed)) return true;
            dcOnly_=true;
            discard();
            continue;
        }
        if (hr != D2DERR_RECREATE_TARGET) softwareOnly_ = true;
        discard();
    }
    return false;
}
}
