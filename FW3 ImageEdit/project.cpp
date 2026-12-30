#include "document.hpp"
#include "workflow.hpp"
#include "draw.hpp"
#include "selection.hpp"
#include "raster_simd.hpp"
#include "Fw3Save.hpp"
#include <compressapi.h>
#include <fstream>
#include <objidl.h>
#include <stdexcept>
#include <optional>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <emmintrin.h>

namespace edit {
namespace {
constexpr uint64_t signature=0x01304445335746ull; // FW3ED0, version 1
constexpr uint64_t vectorSignature=0x02304445335746ull;
constexpr uint32_t vectorFlag=1u<<17;
constexpr uint64_t maskSignature=0x03304445335746ull;
constexpr uint32_t maskFlag=1u<<18;
constexpr uint64_t bitmapSignature=0x04304445335746ull;
constexpr uint32_t bitmapFlag=1u<<19;
constexpr uint64_t lockedSignature=0x05304445335746ull;
constexpr uint32_t lockedFlag=1u<<20;
constexpr uint64_t maskBlockSignature=0x06304445335746ull;
constexpr uint64_t maskPropertiesSignature=0x07304445335746ull;
constexpr uint64_t constantRasterSignature=0x08304445335746ull;
constexpr uint64_t objectMaskSignature=0x0a304445335746ull;
constexpr uint32_t objectMaskFlag=1u<<29;
constexpr uint64_t savedSelectionSignature=0x09304445335746ull;
constexpr unsigned densityShift=21;
constexpr uint32_t maskDisabledFlag=1u<<28;
constexpr uint32_t maskPropertiesFlags=maskDisabledFlag|(127u<<densityShift);
constexpr uint32_t blockTarget=256*1024;
constexpr uint32_t rawFlag=0x80000000u;
constexpr uint32_t constantFlag=0x40000000u;

struct Compressor {
    COMPRESSOR_HANDLE handle{};
    Compressor() {
        if(!CreateCompressor(COMPRESS_ALGORITHM_XPRESS_HUFF,nullptr,&handle))
            throw std::runtime_error("Create project compressor");
    }
    ~Compressor() { CloseCompressor(handle); }
};
struct Decompressor {
    DECOMPRESSOR_HANDLE handle{};
    Decompressor() {
        if(!CreateDecompressor(COMPRESS_ALGORITHM_XPRESS_HUFF,nullptr,&handle))
            throw std::runtime_error("Create project decompressor");
    }
    ~Decompressor() { CloseDecompressor(handle); }
};

void write(IStream* stream,const void* data,uint32_t length) {
    ULONG bytes{};
    const auto hr=stream->Write(data,length,&bytes);
    if(FAILED(hr)||bytes!=length)
        throw HResultError(FAILED(hr)?hr:STG_E_WRITEFAULT,"Write project");
}
template<class T> void write(IStream* stream,const T& value) { write(stream,&value,sizeof(value)); }

void read(std::istream& file,void* data,uint32_t length) {
    if(!file.read(static_cast<char*>(data),length)) throw std::runtime_error("Truncated project");
}
template<class T> T read(std::istream& file) {
    T value{};
    read(file,&value,sizeof(value));
    return value;
}

struct PayloadReader {
    std::stop_token stop;
    void check_cancel() const {
        if(stop.stop_requested()) throw std::runtime_error("Project read cancelled");
    }
    std::optional<Decompressor> decoder;
    std::vector<BYTE> compressed;
    std::vector<BYTE> scratch;
    void read_block(std::istream& file,uint32_t entry,uint32_t bytes,void* output) {
        const auto length=entry&~rawFlag;
        if(!length||length>bytes||((entry&rawFlag)&&length!=bytes))
            throw std::runtime_error("Invalid project data block");
        if(entry&rawFlag) {
            if(output) read(file,output,length);
            else if(file.ignore(length).gcount()!=length) throw std::runtime_error("Truncated project");
            return;
        }
        compressed.resize(length);
        read(file,compressed.data(),length);
        if(!output) {
            scratch.resize(bytes);
            output=scratch.data();
        }
        if(!decoder) decoder.emplace();
        SIZE_T actual{};
        if(!Decompress(decoder->handle,compressed.data(),length,output,bytes,&actual)||actual!=bytes)
            throw std::runtime_error("Decode project data block");
    }
};

bool write_pixels(IStream* stream,const Image& image,RECT region,Compressor& compressor,
                  std::vector<Pixel>& input,std::vector<BYTE>& packed,RecoveryRead* recovery,std::stop_token stop) {
    if(IsRectEmpty(&region)) return true;
    const int width=region.right-region.left;
    const int rowsPerBlock=int(blockTarget/(width*sizeof(Pixel)));
    const bool fullRows=width==image.width;
    for(int top=region.top;top<region.bottom;top+=rowsPerBlock) {
        if(stop.stop_requested()) return false;
        const int rows=std::min(rowsPerBlock,int(region.bottom)-top);
        const Pixel* source;
        if(recovery||(!fullRows&&rows>1)) {
            const auto count=size_t(width)*rows;
            if(input.size()<count) input.resize(count);
            std::unique_lock<std::mutex> lock;
            if(recovery) {
                lock=std::unique_lock(recovery->mutex);
                if(recovery->cancelled) return false;
            }
            if(recovery&&recovery->protectedLayer==&image&&recovery->original.bytes()) {
                const auto& original=recovery->original;
                for(int y=0;y<rows;++y) {
                    auto* dest=input.data()+size_t(y)*width;
                    for(int x=region.left;x<region.right;) {
                        const int n=std::min(original.row_remaining(x),int(region.right)-x);
                        std::copy_n(original.original_row(image,x,top+y),n,dest);
                        x+=n;
                        dest+=n;
                    }
                }
            } else if(fullRows) std::copy_n(image.row(top),count,input.data());
            else for(int y=0;y<rows;++y)
                std::copy_n(image.row(top+y)+region.left,width,input.data()+size_t(y)*width);
            source=input.data();
        } else source=image.row(top)+region.left;
        const uint32_t count=width*uint32_t(rows),bytes=count*sizeof(Pixel);
        if(uniform_pixels(source,count,source[0])) {
            write(stream,constantFlag);
            write(stream,source[0]);
            continue;
        }
        SIZE_T size{};
        if(Compress(compressor.handle,source,bytes,packed.data(),packed.size(),&size)&&size<bytes) {
            write(stream,uint32_t(size));
            write(stream,packed.data(),uint32_t(size));
        } else {
            write(stream,rawFlag|bytes);
            write(stream,source,bytes);
        }
    }
    return true;
}

void read_pixels(std::istream& file,Image* image,RECT region,PayloadReader& reader,
                 std::vector<Pixel>& decoded,bool allowConstant,int originY=0,
                 const std::function<void(int,int)>& consume={}) {
    if(IsRectEmpty(&region)) return;
    const int width=region.right-region.left;
    const int rowsPerBlock=int(blockTarget/(width*sizeof(Pixel)));
    const bool fullRows=image&&width==image->width;
    for(int top=region.top;top<region.bottom;top+=rowsPerBlock) {
        reader.check_cancel();
        const int rows=std::min(rowsPerBlock,int(region.bottom)-top);
        const uint32_t bytes=width*uint32_t(rows)*sizeof(Pixel);
        const auto entry=read<uint32_t>(file);
        if(consume) {
            if(allowConstant&&entry==constantFlag) {
                const auto color=read<Pixel>(file);
                if(!color) continue;
                std::fill_n(image->row(0),size_t(width)*rows,color);
            } else reader.read_block(file,entry,bytes,image->row(0));
            consume(top,rows);
            continue;
        }
        const int first=std::max(top,originY);
        const int end=image?std::min(top+rows,originY+image->height):first;
        if(allowConstant&&entry==constantFlag) {
            const auto color=read<Pixel>(file);
            if(first>=end||!color) continue;
            if(fullRows) std::fill_n(image->row(first-originY),size_t(width)*(end-first),color);
            else for(int y=first;y<end;++y)
                std::fill_n(image->row(y-originY)+region.left,width,color);
            continue;
        }
        if(first>=end) {
            reader.read_block(file,entry,bytes,nullptr);
            continue;
        }
        // Read raw blocks through the reused buffer. Large file reads into fresh
        // pages are slower than reading into a resident buffer and copying.
        const bool needsScatter=(entry&rawFlag)||(!fullRows&&rows>1)||end-first!=rows;
        auto target=image->row(first-originY)+region.left;
        if(needsScatter) {
            const auto count=size_t(width)*rows;
            if(decoded.size()<count) decoded.resize(count);
            target=decoded.data();
        }
        reader.read_block(file,entry,bytes,target);
        if(needsScatter) {
            if(fullRows) std::copy_n(target+size_t(first-top)*width,size_t(width)*(end-first),image->row(first-originY));
            else for(int y=first;y<end;++y)
                std::copy_n(target+size_t(y-top)*width,width,image->row(y-originY)+region.left);
        }
    }
}

bool encode_alpha(const Pixel* pixels,BYTE* alpha,uint32_t count) {
    const BYTE first=BYTE(pixels[0]>>24);
    const auto reference=_mm_set1_epi8(char(first));
    bool uniform=true;
    uint32_t i=0;
    for(;i+16<=count;i+=16) {
        const auto bytes=packed_alpha16(pixels+i);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(alpha+i),bytes);
        uniform&=_mm_movemask_epi8(_mm_cmpeq_epi8(bytes,reference))==0xffff;
    }
    for(;i<count;++i) {
        alpha[i]=BYTE(pixels[i]>>24);
        uniform&=alpha[i]==first;
    }
    return uniform;
}

void decode_alpha(const BYTE* alpha,Pixel* pixels,uint32_t count) {
    const auto zero=_mm_setzero_si128(),white=_mm_set1_epi32(0xffffff);
    uint32_t i=0;
    for(;i+16<=count;i+=16) {
        const auto bytes=_mm_loadu_si128(reinterpret_cast<const __m128i*>(alpha+i));
        const auto lo=_mm_unpacklo_epi8(bytes,zero),hi=_mm_unpackhi_epi8(bytes,zero);
        const auto store=[&](int offset,__m128i values) {
            _mm_storeu_si128(reinterpret_cast<__m128i*>(pixels+i+offset),_mm_or_si128(_mm_slli_epi32(values,24),white));
        };
        store(0,_mm_unpacklo_epi16(lo,zero));
        store(4,_mm_unpackhi_epi16(lo,zero));
        store(8,_mm_unpacklo_epi16(hi,zero));
        store(12,_mm_unpackhi_epi16(hi,zero));
    }
    for(;i<count;++i) pixels[i]=(Pixel(alpha[i])<<24)|0xffffffu;
}

struct ProjectWrite {const Document& doc;RecoveryRead* recovery;std::stop_token stop;};
HRESULT write_project(IStream* stream,void* state) {
    const auto& [doc,recovery,stop]=*static_cast<ProjectWrite*>(state);
    const auto cancelled=[&]{return stop.stop_requested()||(recovery&&recovery->cancelled);};
    auto version=signature;
    for(const auto& layer:doc.layers) {
        if((layer.image&&!IsRectEmpty(&layer.content))||(layer.vector&&layer.vector->bitmap)) {
            version=constantRasterSignature;
            break;
        }
        if(layer.mask) {
            version=std::max(version,!layer.maskEnabled||layer.maskDensity!=100?
                maskPropertiesSignature:maskBlockSignature);
        } else if(layer.locked) version=std::max(version,lockedSignature);
        else if(layer.vector) version=std::max(version,vectorSignature);
    }
    if(!doc.savedSelections.empty()) version=savedSelectionSignature;
    if(std::any_of(doc.layers.begin(),doc.layers.end(),[](const Layer& l){return bool(l.maskSource);}))
        version=objectMaskSignature;
    write(stream,version);
    for(uint32_t value : {uint32_t(doc.width),uint32_t(doc.height),uint32_t(doc.layers.size()),uint32_t(doc.active)})
        write(stream,value);
    Compressor compressor;
    std::vector<Pixel> input;
    std::vector<BYTE> packed(blockTarget+maxSide*sizeof(Pixel));
    std::vector<BYTE> alpha;
    for(const auto& layer : doc.layers) {
        if(cancelled()) return E_ABORT;
        write(stream,uint32_t(layer.name.size()));
        write(stream,layer.name.data(),uint32_t(layer.name.size()*sizeof(wchar_t)));
        const auto bitmap=layer.vector?layer.vector->bitmap.get():nullptr;
        const uint32_t maskProperties=layer.mask?(uint32_t(100-layer.maskDensity)<<densityShift)|
            (layer.maskEnabled?0u:maskDisabledFlag):0u;
        write(stream,uint32_t(layer.opacity | (unsigned(layer.blend)<<8) | (unsigned(layer.visible)<<16) |
                              (layer.vector?vectorFlag:0)|(layer.mask?maskFlag:0)|(bitmap?bitmapFlag:0)|
                              (layer.locked?lockedFlag:0)|maskProperties|(layer.maskSource?objectMaskFlag:0)));
        if(layer.mask) {
            alpha.resize(blockTarget);
            for(size_t at=0;at<layer.mask->count();at+=blockTarget) {
                if(cancelled()) return E_ABORT;
                const auto bytes=uint32_t(std::min<size_t>(blockTarget,layer.mask->count()-at));
                bool constant;
                {
                    std::unique_lock<std::mutex> lock;
                    if(recovery) {
                        lock=std::unique_lock(recovery->mutex);
                        if(recovery->cancelled) return E_ABORT;
                    }
                    constant=encode_alpha(layer.mask->row(0)+at,alpha.data(),bytes);
                }
                if(constant) {
                    write(stream,constantFlag|uint32_t(alpha.front()));
                    continue;
                }
                SIZE_T length{};
                if(Compress(compressor.handle,alpha.data(),bytes,packed.data(),packed.size(),&length)&&length<bytes) {
                    write(stream,uint32_t(length));write(stream,packed.data(),uint32_t(length));
                } else {write(stream,rawFlag|bytes);write(stream,alpha.data(),bytes);}
            }
        }
        if(layer.maskSource) {
            write(stream,layer.maskMatrix);
            write(stream,uint32_t(layer.maskSource->width));
            write(stream,uint32_t(layer.maskSource->height));
            if(!write_pixels(stream,*layer.maskSource,layer.maskSource->bounds(),compressor,input,packed,recovery,stop)) return E_ABORT;
        }
        if(bitmap) {
            write(stream,layer.vector->matrix);
            write(stream,uint32_t(bitmap->width));
            write(stream,uint32_t(bitmap->height));
            if(!write_pixels(stream,*bitmap,bitmap->bounds(),compressor,input,packed,recovery,stop)) return E_ABORT;
            continue;
        }
        if(layer.vector) {
            const auto object=describe_vector(*layer.vector);
            write(stream,uint32_t(object.size()));
            write(stream,object.data(),uint32_t(object.size()*sizeof(wchar_t)));
            continue;
        }
        const RECT region=layer.image?layer.content:RECT{};
        write(stream,region);
        if(layer.image&&!write_pixels(stream,*layer.image,region,compressor,input,packed,recovery,stop)) return E_ABORT;
    }
    if(version>=savedSelectionSignature) {
        write(stream,uint32_t(doc.savedSelections.size()));
        for(const auto& item:doc.savedSelections) {
            const auto& selection=*item.selection;
            write(stream,uint32_t(item.name.size()));
            write(stream,item.name.data(),uint32_t(item.name.size()*sizeof(wchar_t)));
            write(stream,selection.bounds);
            write(stream,uint32_t(!selection.mask.empty()));
            if(selection.mask.empty()) continue;
            const auto& area=selection.bounds;
            const auto width=area.right-area.left;
            const size_t total=size_t(width)*(area.bottom-area.top);
            const bool contiguous=width==selection.storage.right-selection.storage.left;
            if(!contiguous) alpha.resize(blockTarget);
            for(size_t at=0;at<total;at+=blockTarget) {
                if(cancelled()) return E_ABORT;
                const auto bytes=uint32_t(std::min<size_t>(blockTarget,total-at));
                const BYTE* source=selection.mask_row(area.left,area.top)+at;
                if(!contiguous) {
                    for(size_t n=0;n<bytes;) {
                        const auto x=(at+n)%width,y=(at+n)/width;
                        const auto length=std::min(bytes-n,width-x);
                        std::memcpy(alpha.data()+n,selection.mask_row(area.left+int(x),area.top+int(y)),length);
                        n+=length;
                    }
                    source=alpha.data();
                }
                SIZE_T length{};
                if(Compress(compressor.handle,source,bytes,packed.data(),packed.size(),&length)&&length<bytes) {
                    write(stream,uint32_t(length));write(stream,packed.data(),uint32_t(length));
                } else {write(stream,rawFlag|bytes);write(stream,source,bytes);}
            }
        }
    }
    return cancelled()?E_ABORT:S_OK;
}

// Project rasters are stored bottom to top. Keep only the accumulated image
// and the current block. A mask precedes its pixels and needs one byte per
// canvas pixel until the corresponding layer has been composited.
struct ProjectComposite {
    std::shared_ptr<Image> image;

    void raster(std::istream& file,Layer& layer,const Document& doc,PayloadReader& reader,
                std::vector<Pixel>& decoded,bool constant,const std::vector<BYTE>& mask) {
        const auto area=layer.content;
        if(!layer.visible||!layer.opacity) {
            read_pixels(file,nullptr,area,reader,decoded,constant);
            return;
        }
        if(!image&&layer.opacity==100&&mask.empty()) {
            image=allocate(doc.width,doc.height);
            read_pixels(file,image.get(),area,reader,decoded,constant);
            return;
        }
        if(!image) image=allocate(doc.width,doc.height);
        const int width=area.right-area.left;
        const int height=std::min<int>(area.bottom-area.top,blockTarget/(width*sizeof(Pixel)));
        layer.image=allocate(width,height);
        if(!mask.empty()) layer.mask=allocate(width,height);
        read_pixels(file,layer.image.get(),area,reader,decoded,constant,0,[&](int top,int rows) {
            layer.content={0,0,width,rows};
            if(layer.mask) {
                const auto* src=mask.data()+size_t(top)*doc.width+area.left;
                if(width==doc.width) decode_alpha(src,layer.mask->row(0),width*rows);
                else for(int y=0;y<rows;++y) decode_alpha(src+size_t(y)*doc.width,layer.mask->row(y),width);
            }
            composite_layer_at(layer,*image,{area.left,top});
        });
    }
};

// A point query retains only the requested scanlines. All compressed blocks still
// pass through the normal decoder and size checks, including off-screen blocks.
struct SampleRows {POINT point;int radius;bool vectorsOnly=false;};
Document read_project(const std::filesystem::path& path,ProjectInfo* index=nullptr,SampleRows* query=nullptr,
                      ProjectComposite* preview=nullptr,std::stop_token stop={}) {
    std::ifstream file(path,std::ios::binary);
    if(!file) throw std::runtime_error("Open project");
    const auto version=read<uint64_t>(file);
    const int validBits=version==objectMaskSignature?30:version==savedSelectionSignature||version==constantRasterSignature||version==maskPropertiesSignature?29:
        version==maskBlockSignature||version==lockedSignature?21:version==bitmapSignature?20:
        version==maskSignature?19:version==vectorSignature?18:version==signature?17:0;
    if(!validBits)
        throw std::runtime_error("Unsupported FW3 project format");
    const auto width=read<uint32_t>(file),height=read<uint32_t>(file);
    const auto count=read<uint32_t>(file),active=read<uint32_t>(file);
    if(width>maxSide || height>maxSide || !size_valid(int(width),int(height)) ||
        count<1 || count>layerLimit || active>=count) throw std::runtime_error("Invalid project dimensions or layers");
    Document doc{int(width),int(height),{},active};
    const bool vectorsOnly=query&&query->vectorsOnly;
    if(query&&(unsigned(query->point.x)>=width||unsigned(query->point.y)>=height))
        throw std::invalid_argument("Number out of range");
    const int top=query?std::max(0,int(query->point.y)-query->radius):0;
    const int bottom=query?std::min(doc.height,int(query->point.y)+query->radius+1):doc.height;
    const size_t startPixel=size_t(top)*width,endPixel=size_t(bottom)*width;
    if(index) {
        *index={int(width),int(height),active,{}};
        index->layers.reserve(count);
    } else doc.layers.reserve(count);
    size_t storedPixels=0;
    const size_t canvasPixels=size_t(width)*height;
    const auto reservePixels=[&](size_t pixels) {
        if(pixels>pixelBudget-storedPixels) throw std::invalid_argument("Project exceeds the layer pixel budget");
        storedPixels+=pixels;
    };
    std::vector<Pixel> decoded;
    std::vector<BYTE> alpha;
    PayloadReader payload;
    payload.stop=stop;
    for(uint32_t i=0;i<count;++i) {
        payload.check_cancel();
        const auto nameLength=read<uint32_t>(file);
        if(!nameLength || nameLength>layerNameLimit) throw std::runtime_error("Invalid project layer name");
        Layer layer;
        layer.name.resize(nameLength);
        read(file,layer.name.data(),nameLength*sizeof(wchar_t));
        if(std::any_of(layer.name.begin(),layer.name.end(),[](wchar_t c){return c<32;}))
            throw std::runtime_error("Invalid project layer name");
        const auto flags=read<uint32_t>(file),opacity=flags&255,blend=(flags>>8)&255;
        const auto densityLoss=(flags>>densityShift)&127u;
        if(opacity>100||blend>=unsigned(Blend::count)||(flags>>validBits)||((flags&bitmapFlag)&&!(flags&vectorFlag))||
           ((flags&objectMaskFlag)&&(!(flags&maskFlag)||!(flags&vectorFlag)))||
           (flags&maskPropertiesFlags&&!(flags&maskFlag))||densityLoss>100)
            throw std::runtime_error("Invalid project layer properties");
        layer.opacity=int(opacity);
        layer.blend=Blend(blend);
        layer.visible=(flags&0x10000)!=0;
        layer.locked=(flags&lockedFlag)!=0;
        layer.maskDensity=100-int(densityLoss);
        layer.maskEnabled=(flags&maskDisabledFlag)==0;
        const bool useMask=layer.visible&&layer.opacity&&layer.maskEnabled&&layer.maskDensity;
        std::vector<BYTE> maskBytes;
        if(flags&maskFlag) {
            reservePixels(canvasPixels);
            if(preview&&(!(flags&vectorFlag)||!useMask)) {
                if(useMask) maskBytes.resize(canvasPixels);
            } else if(!index&&(!vectorsOnly||(flags&vectorFlag))) {
                layer.mask=allocate(doc.width,bottom-top);
                alpha.resize(blockTarget);
            }
            for(size_t at=0;at<canvasPixels;at+=blockTarget) {
                payload.check_cancel();
                const auto bytes=uint32_t(std::min<size_t>(blockTarget,canvasPixels-at));
                const auto entry=read<uint32_t>(file);
                const auto first=std::max(at,startPixel),end=std::min(at+bytes,endPixel);
                auto dest=layer.mask&&first<end?layer.mask->row(0)+(first-startPixel):nullptr;
                if(version>=maskBlockSignature&&(entry&constantFlag)) {
                    if(entry&~(constantFlag|255u)) throw std::runtime_error("Invalid constant mask block");
                    // The mask stores coverage only; leave zero blocks on the zero-filled pages.
                    const auto coverage=entry&255u;
                    if(!maskBytes.empty()&&coverage) std::fill_n(maskBytes.data()+at,bytes,BYTE(coverage));
                    if(dest&&coverage) std::fill_n(dest,end-first,(coverage<<24)|0xffffffu);
                    continue;
                }
                auto* target=maskBytes.empty()?(dest?alpha.data():nullptr):maskBytes.data()+at;
                payload.read_block(file,entry,bytes,target);
                if(dest) decode_alpha(alpha.data()+(first-at),dest,uint32_t(end-first));
            }
        }
        if(flags&objectMaskFlag) {
            layer.maskMatrix=read<Affine>(file);
            const auto& m=layer.maskMatrix;
            if(std::any_of(m.begin(),m.end(),[](float x){return !std::isfinite(x)||std::abs(x)>1.e7f;})||
               std::abs(double(m[0])*m[3]-double(m[1])*m[2])<1.e-9)
                throw std::runtime_error("Invalid object mask transform");
            const auto w=read<uint32_t>(file),h=read<uint32_t>(file);
            if(w>maxSide||h>maxSide||!size_valid(int(w),int(h)))
                throw std::runtime_error("Invalid object mask dimensions");
            reservePixels(size_t(w)*h);
            if(!index&&!query&&!preview) layer.maskSource=allocate(int(w),int(h));
            read_pixels(file,layer.maskSource.get(),{0,0,LONG(w),LONG(h)},payload,decoded,true);
        }
        std::wstring description;
        if(flags&bitmapFlag) {
            Ink object;
            object.kind=InkKind::bitmap;
            object.matrix=read<Affine>(file);
            if(std::any_of(object.matrix.begin(),object.matrix.end(),[](float value) {
                return !std::isfinite(value)||std::abs(value)>10000000.f;
            })) throw std::runtime_error("Invalid image object transform");
            const auto w=read<uint32_t>(file),h=read<uint32_t>(file);
            if(w>maxSide||h>maxSide||!size_valid(int(w),int(h)))
                throw std::runtime_error("Invalid image object dimensions");
            reservePixels(size_t(w)*h);
            if(!index) object.bitmap=allocate(int(w),int(h));
            read_pixels(file,object.bitmap.get(),{0,0,LONG(w),LONG(h)},payload,decoded,version>=constantRasterSignature);
            if(index) description=describe_bitmap_vector(object.matrix,int(w),int(h));
            else layer.vector=std::make_shared<const Ink>(std::move(object));
        } else if(flags&vectorFlag) {
            const auto size=read<uint32_t>(file);
            if(!size || size>9000) throw std::runtime_error("Invalid vector object size");
            std::wstring object(size,L'\0');
            read(file,object.data(),size*sizeof(wchar_t));
            auto ink=parse_vector(object);
            if(index) description=describe_vector(ink);
            else layer.vector=std::make_shared<const Ink>(std::move(ink));
        } else {
            layer.content=read<RECT>(file);
            const auto& r=layer.content;
            if(r.left<0 || r.top<0 || r.right<r.left || r.bottom<r.top ||
               r.right>doc.width || r.bottom>doc.height) throw std::runtime_error("Invalid project layer bounds");
            if(!IsRectEmpty(&r)) {
                reservePixels(canvasPixels);
                if(preview) {
                    preview->raster(file,layer,doc,payload,decoded,version>=constantRasterSignature,maskBytes);
                    continue;
                }
                if(!index&&!vectorsOnly) layer.image=allocate(doc.width,bottom-top);
                read_pixels(file,layer.image.get(),r,payload,decoded,version>=constantRasterSignature,top);
            }
        }
        if(preview) {
            if(!layer.vector) continue;
            doc.active=0;
            doc.layers.push_back(std::move(layer));
            refresh_vector(doc);
            auto& rendered=doc.current();
            if(rendered.image) {
                reservePixels(canvasPixels);
                if(rendered.visible&&rendered.opacity&&!IsRectEmpty(&rendered.content)) {
                    if(!preview->image) preview->image=direct_composite(doc);
                    if(preview->image!=rendered.image) {
                        if(!preview->image) preview->image=allocate(doc.width,doc.height);
                        composite_layer_at(rendered,*preview->image,{});
                    }
                }
            }
            doc.layers.clear();
        } else if(index) index->layers.push_back({std::move(layer.name),std::move(description),layer.opacity,
            layer.visible,layer.locked,(flags&maskFlag)!=0,layer.maskEnabled,layer.blend,layer.maskDensity});
        else doc.layers.push_back(std::move(layer));
    }
    if(version>=savedSelectionSignature) {
        const auto countSaved=read<uint32_t>(file);
        if(countSaved>namedSelectionLimit) throw std::runtime_error("Invalid saved selection count");
        std::vector<std::wstring> names;
        size_t total=0;
        for(uint32_t i=0;i<countSaved;++i) {
            const auto length=read<uint32_t>(file);
            if(!length||length>layerNameLimit) throw std::runtime_error("Invalid saved selection name");
            std::wstring name(length,L'\0');
            read(file,name.data(),length*sizeof(wchar_t));
            if(name.find_first_of(L"\r\n")!=name.npos||name.find(L'\0')!=name.npos||
               std::find(names.begin(),names.end(),name)!=names.end())
                throw std::runtime_error("Invalid saved selection name");
            names.push_back(name);
            const auto area=read<RECT>(file);
            const auto hasMask=read<uint32_t>(file);
            if(area.left<0||area.top<0||area.right>maxSide||area.bottom>maxSide||IsRectEmpty(&area)||hasMask>1)
                throw std::runtime_error("Invalid saved selection bounds");
            const size_t size=hasMask?size_t(area.right-area.left)*(area.bottom-area.top):0;
            if(size>namedSelectionBudget-total) throw std::runtime_error("Saved selections exceed project limits");
            total+=size;
            const bool retain=!index&&!query&&!preview;
            std::vector<uint8_t> mask(retain?size:std::min<size_t>(size,blockTarget));
            bool covered=!size;
            for(size_t at=0;at<size;at+=blockTarget) {
                payload.check_cancel();
                const auto bytes=uint32_t(std::min<size_t>(blockTarget,size-at));
                const auto entry=read<uint32_t>(file);
                auto data=mask.data()+(retain?at:0);
                payload.read_block(file,entry,bytes,data);
                if(std::any_of(data,data+bytes,[](uint8_t pixel){return pixel>1;}))
                    throw std::runtime_error("Invalid saved selection coverage");
                covered=covered||retain||std::memchr(data,1,bytes);
            }
            if(!covered) throw std::runtime_error("Empty saved selection");
            if(retain) {
                doc.savedSelections.push_back({std::move(name),restore_selection(area,std::move(mask))});
            }
        }
        if(index) index->savedSelections=std::move(names);
    }
    if(file.peek()!=std::char_traits<char>::eof()) throw std::runtime_error("Unexpected project data");
    if(preview) {
        if(!preview->image) preview->image=allocate(doc.width,doc.height);
        return {};
    }
    if(index) return {};
    for(doc.active=0;doc.active<doc.layers.size();++doc.active) {
        payload.check_cancel();
        auto& layer=doc.current();
        if(layer.vector) {
            refresh_vector(doc);
            if(query&&layer.image) {
                reservePixels(canvasPixels);
                auto rows=allocate(doc.width,bottom-top);
                std::copy_n(layer.image->row(top),rows->count(),rows->row(0));
                layer.image=std::move(rows);
                if(!vectorsOnly) layer.vector.reset();
            }
        }
        if(query) {
            RECT clip{0,top,doc.width,bottom};
            if(IntersectRect(&layer.content,&layer.content,&clip)) OffsetRect(&layer.content,0,-top);
        }
    }
    if(query) {doc.height=bottom-top;query->point.y-=top;}
    doc.active=active;
    return doc;
}

bool has_live_recovery_owner(const std::filesystem::path& path) {
    const auto name=path.filename().wstring();
    const auto dash=name.find(L'-');
    if(dash==name.npos||dash==0||dash>10||name.find_first_not_of(L"0123456789")!=dash) return false;
    const auto pid=wcstoul(name.c_str(),nullptr,10);
    const auto process=OpenProcess(SYNCHRONIZE,FALSE,pid);
    if(!process) return false;
    const bool running=WaitForSingleObject(process,0)==WAIT_TIMEOUT;
    CloseHandle(process);
    return running;
}
}

bool is_project(const std::filesystem::path& path) {
    return _wcsicmp(path.extension().c_str(),L".fw3edit")==0;
}

ProjectInfo inspect_project(const std::filesystem::path& path) {
    ProjectInfo index;
    read_project(path,&index);
    return index;
}

std::vector<std::filesystem::path> recovery_candidates(const std::filesystem::path& folder) {
    namespace fs=std::filesystem;
    struct Candidate {fs::path path;fs::file_time_type modified;};
    std::vector<Candidate> files;
    std::error_code error;
    const fs::directory_iterator end;
    for(fs::directory_iterator it(folder,error);!error&&it!=end;it.increment(error)) {
        const auto& item=*it;
        std::error_code itemError;
        if(!is_project(item.path())||!item.is_regular_file(itemError)||has_live_recovery_owner(item.path())) continue;
        const auto modified=item.last_write_time(itemError);
        if(!itemError) files.push_back({item.path(),modified});
    }
    if(error&&error!=std::errc::no_such_file_or_directory)
        throw fs::filesystem_error("List recovery projects",folder,error);
    std::sort(files.begin(),files.end(),[](const Candidate& a,const Candidate& b) {
        if(a.modified!=b.modified) return a.modified>b.modified;
        return a.path<b.path;
    });
    std::vector<fs::path> paths;
    paths.reserve(files.size());
    for(auto& file:files) paths.push_back(std::move(file.path));
    return paths;
}

Document open_recovery(const std::vector<std::filesystem::path>& candidates,std::filesystem::path& source,
                       std::stop_token stop) {
    for(const auto& candidate:candidates) {
        if(stop.stop_requested()) throw std::runtime_error("Recovery cancelled");
        if(has_live_recovery_owner(candidate)) continue;
        try {
            auto doc=read_project(candidate,nullptr,nullptr,nullptr,stop);
            source=candidate;
            return doc;
        } catch(const std::bad_alloc&) {
            throw;
        } catch(const std::exception&) {
            if(stop.stop_requested()) throw;
            // A missing, unreadable, or invalid candidate can be bypassed.
        }
    }
    throw std::runtime_error(candidates.empty()?"No recovery projects found":"No readable recovery projects");
}

std::shared_ptr<Image> project_composite(const std::filesystem::path& path,std::stop_token stop) {
    ProjectComposite result;
    read_project(path,nullptr,nullptr,&result,stop);
    return std::move(result.image);
}

std::shared_ptr<Image> open_preview(const std::filesystem::path& path,SIZE bounds,std::stop_token stop) {
    if(stop.stop_requested()) return {};
    if(is_project(path)) return fit_preview(project_composite(path,stop),bounds,stop);
    if(is_show(path)) return fit_preview(composite(open_document(path)),bounds,stop);
    return load_scaled(path,bounds,ScaleMode::fit,stop);
}

Document open_document(const std::filesystem::path& path,UINT* frames,std::stop_token stop) {
    if(is_show(path)) {
        if(frames) *frames=1;
        return render_show(read_show(path));
    }
    if(is_project(path)) {
        if(frames) *frames=1;
        return read_project(path,nullptr,nullptr,nullptr,stop);
    }
    return make_document(load(path,frames,stop));
}

size_t pick_object_file(const std::filesystem::path& path,POINT point,int radius) {
    if(unsigned(radius)>25) throw std::invalid_argument("Number out of range");
    SampleRows query{point,radius,true};
    const auto doc=is_project(path)?read_project(path,nullptr,&query):open_document(path);
    if(unsigned(query.point.x)>=unsigned(doc.width)||unsigned(query.point.y)>=unsigned(doc.height))
        throw std::invalid_argument("Number out of range");
    const auto picked=pick_object_layer(doc,query.point,radius);
    return picked==doc.layers.size()?0:picked+1;
}

Pixel sample_file(const std::filesystem::path& path,POINT point,int radius,int layer) {
    if(radius<0||radius>25) throw std::invalid_argument("Number out of range");
    if(!is_project(path)&&!is_show(path)) {
        if(unsigned(layer)>1) throw std::invalid_argument("Number out of range");
        return sample_raster(path,point,radius);
    }
    SampleRows query{point,radius};
    const auto doc=is_project(path)?read_project(path,nullptr,&query):open_document(path);
    point=query.point;
    if(unsigned(point.x)>=unsigned(doc.width)||unsigned(point.y)>=unsigned(doc.height)||
       unsigned(layer)>doc.layers.size()) throw std::invalid_argument("Number out of range");
    if(layer) return sample(doc.layers[layer-1].image.get(),point,radius);
    if(auto direct=display_source(doc)) return sample(direct.get(),point,radius);
    RECT area{point.x-radius,point.y-radius,point.x+radius+1,point.y+radius+1};
    const auto bounds=doc.bounds();
    IntersectRect(&area,&area,&bounds);
    return sample(composite_area(doc,area).get(),{point.x-area.left,point.y-area.top},radius);
}

void save_document(const Document& doc,const std::filesystem::path& path,bool replace,RecoveryRead* recovery,std::stop_token stop) {
    if(!is_project(path)) throw std::invalid_argument("Project output needs .fw3edit");
    fw3::ui::SaveSelection selection{std::filesystem::absolute(path),DWORD(Format::project),replace,{}};
    ProjectWrite args{doc,recovery,stop};
    const auto hr=fw3::ui::write_save_file(selection,write_project,&args);
    if(recovery&&recovery->cancelled) return;
    if(FAILED(hr)) throw HResultError(hr,"Save project");
}
}
