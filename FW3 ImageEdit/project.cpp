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

bool uniform_pixels(const Pixel* pixels,size_t count) {
    const auto first=pixels[0];
    const auto color=_mm_set1_epi32(static_cast<int>(first));
    size_t i=0;
    for(;i+4<=count;i+=4) {
        const auto batch=_mm_loadu_si128(reinterpret_cast<const __m128i*>(pixels+i));
        if(_mm_movemask_epi8(_mm_cmpeq_epi32(batch,color))!=0xffff) return false;
    }
    for(;i<count;++i) if(pixels[i]!=first) return false;
    return true;
}

void write_pixels(IStream* stream,const Image& image,RECT region,Compressor& compressor,
                  std::vector<Pixel>& input,std::vector<BYTE>& packed) {
    if(IsRectEmpty(&region)) return;
    const int width=region.right-region.left;
    const int rowsPerBlock=int(blockTarget/(width*sizeof(Pixel)));
    const bool fullRows=width==image.width;
    for(int top=region.top;top<region.bottom;top+=rowsPerBlock) {
        const int rows=std::min(rowsPerBlock,int(region.bottom)-top);
        const Pixel* source=image.row(top)+region.left;
        if(!fullRows&&rows>1) {
            const auto count=size_t(width)*rows;
            if(input.size()<count) input.resize(count);
            for(int y=0;y<rows;++y)
                std::copy_n(image.row(top+y)+region.left,width,input.data()+size_t(y)*width);
            source=input.data();
        }
        const uint32_t count=width*uint32_t(rows),bytes=count*sizeof(Pixel);
        if(uniform_pixels(source,count)) {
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
}

void read_pixels(std::istream& file,Image* image,RECT region,PayloadReader& reader,
                 std::vector<Pixel>& decoded,bool allowConstant) {
    if(IsRectEmpty(&region)) return;
    const int width=region.right-region.left;
    const int rowsPerBlock=int(blockTarget/(width*sizeof(Pixel)));
    const bool fullRows=image&&width==image->width;
    for(int top=region.top;top<region.bottom;top+=rowsPerBlock) {
        const int rows=std::min(rowsPerBlock,int(region.bottom)-top);
        const uint32_t bytes=width*uint32_t(rows)*sizeof(Pixel);
        const auto entry=read<uint32_t>(file);
        if(allowConstant&&entry==constantFlag) {
            const auto color=read<Pixel>(file);
            if(image&&color&&fullRows) std::fill_n(image->row(top),size_t(width)*rows,color);
            else if(image&&color) for(int y=0;y<rows;++y)
                std::fill_n(image->row(top+y)+region.left,width,color);
            continue;
        }
        if(!image) {
            reader.read_block(file,entry,bytes,nullptr);
            continue;
        }
        // Read raw blocks through the reused buffer. Large file reads into fresh
        // pages are slower than reading into a resident buffer and copying.
        const bool needsScatter=(entry&rawFlag)||(!fullRows&&rows>1);
        auto target=image->row(top)+region.left;
        if(needsScatter) {
            const auto count=size_t(width)*rows;
            if(decoded.size()<count) decoded.resize(count);
            target=decoded.data();
        }
        reader.read_block(file,entry,bytes,target);
        if(needsScatter) {
            if(fullRows) std::copy_n(target,size_t(width)*rows,image->row(top));
            else for(int y=0;y<rows;++y)
                std::copy_n(target+size_t(y)*width,width,image->row(top+y)+region.left);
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

HRESULT write_project(IStream* stream,void* state) {
    const auto& doc=*static_cast<const Document*>(state);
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
    write(stream,version);
    for(uint32_t value : {uint32_t(doc.width),uint32_t(doc.height),uint32_t(doc.layers.size()),uint32_t(doc.active)})
        write(stream,value);
    Compressor compressor;
    std::vector<Pixel> input;
    std::vector<BYTE> packed(blockTarget+maxSide*sizeof(Pixel));
    std::vector<BYTE> alpha;
    for(const auto& layer : doc.layers) {
        write(stream,uint32_t(layer.name.size()));
        write(stream,layer.name.data(),uint32_t(layer.name.size()*sizeof(wchar_t)));
        const auto bitmap=layer.vector?layer.vector->bitmap.get():nullptr;
        const uint32_t maskProperties=layer.mask?(uint32_t(100-layer.maskDensity)<<densityShift)|
            (layer.maskEnabled?0u:maskDisabledFlag):0u;
        write(stream,uint32_t(layer.opacity | (unsigned(layer.blend)<<8) | (unsigned(layer.visible)<<16) |
                              (layer.vector?vectorFlag:0)|(layer.mask?maskFlag:0)|(bitmap?bitmapFlag:0)|
                              (layer.locked?lockedFlag:0)|maskProperties));
        if(layer.mask) {
            alpha.resize(blockTarget);
            for(size_t at=0;at<layer.mask->count();at+=blockTarget) {
                const auto bytes=uint32_t(std::min<size_t>(blockTarget,layer.mask->count()-at));
                if(encode_alpha(layer.mask->row(0)+at,alpha.data(),bytes)) {
                    write(stream,constantFlag|uint32_t(alpha.front()));
                    continue;
                }
                SIZE_T length{};
                if(Compress(compressor.handle,alpha.data(),bytes,packed.data(),packed.size(),&length)&&length<bytes) {
                    write(stream,uint32_t(length));write(stream,packed.data(),uint32_t(length));
                } else {write(stream,rawFlag|bytes);write(stream,alpha.data(),bytes);}
            }
        }
        if(bitmap) {
            write(stream,layer.vector->matrix);
            write(stream,uint32_t(bitmap->width));
            write(stream,uint32_t(bitmap->height));
            write_pixels(stream,*bitmap,bitmap->bounds(),compressor,input,packed);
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
        if(layer.image) write_pixels(stream,*layer.image,region,compressor,input,packed);
    }
    if(version==savedSelectionSignature) {
        write(stream,uint32_t(doc.savedSelections.size()));
        std::vector<BYTE> mask;
        for(const auto& item:doc.savedSelections) {
            const auto& selection=*item.selection;
            write(stream,uint32_t(item.name.size()));
            write(stream,item.name.data(),uint32_t(item.name.size()*sizeof(wchar_t)));
            write(stream,selection.bounds);
            write(stream,uint32_t(!selection.mask.empty()));
            if(selection.mask.empty()) continue;
            const auto& area=selection.bounds;
            const auto width=area.right-area.left;
            mask.resize(size_t(width)*(area.bottom-area.top));
            for(int y=area.top;y<area.bottom;++y)
                std::memcpy(mask.data()+size_t(y-area.top)*width,selection.mask_row(area.left,y),width);
            for(size_t at=0;at<mask.size();at+=blockTarget) {
                const auto bytes=uint32_t(std::min<size_t>(blockTarget,mask.size()-at));
                SIZE_T length{};
                if(Compress(compressor.handle,mask.data()+at,bytes,packed.data(),packed.size(),&length)&&length<bytes) {
                    write(stream,uint32_t(length));write(stream,packed.data(),uint32_t(length));
                } else {write(stream,rawFlag|bytes);write(stream,mask.data()+at,bytes);}
            }
        }
    }
    return S_OK;
}

Document read_project(const std::filesystem::path& path,ProjectInfo* index=nullptr) {
    std::ifstream file(path,std::ios::binary);
    if(!file) throw std::runtime_error("Open project");
    const auto version=read<uint64_t>(file);
    const int validBits=version==savedSelectionSignature||version==constantRasterSignature||version==maskPropertiesSignature?29:
        version==maskBlockSignature||version==lockedSignature?21:version==bitmapSignature?20:
        version==maskSignature?19:version==vectorSignature?18:version==signature?17:0;
    if(!validBits)
        throw std::runtime_error("Unsupported FW3 project format");
    const auto width=read<uint32_t>(file),height=read<uint32_t>(file);
    const auto count=read<uint32_t>(file),active=read<uint32_t>(file);
    if(width>maxSide || height>maxSide || !size_valid(int(width),int(height)) ||
        count<1 || count>layerLimit || active>=count) throw std::runtime_error("Invalid project dimensions or layers");
    Document doc{int(width),int(height),{},active};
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
    for(uint32_t i=0;i<count;++i) {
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
           (flags&maskPropertiesFlags&&!(flags&maskFlag))||densityLoss>100)
            throw std::runtime_error("Invalid project layer properties");
        layer.opacity=int(opacity);
        layer.blend=Blend(blend);
        layer.visible=(flags&0x10000)!=0;
        layer.locked=(flags&lockedFlag)!=0;
        layer.maskDensity=100-int(densityLoss);
        layer.maskEnabled=(flags&maskDisabledFlag)==0;
        if(flags&maskFlag) {
            reservePixels(canvasPixels);
            if(!index) {
                layer.mask=allocate(doc.width,doc.height);
                alpha.resize(blockTarget);
            }
            for(size_t at=0;at<canvasPixels;at+=blockTarget) {
                const auto bytes=uint32_t(std::min<size_t>(blockTarget,canvasPixels-at));
                const auto entry=read<uint32_t>(file);
                if(version>=maskBlockSignature&&(entry&constantFlag)) {
                    if(entry&~(constantFlag|255u)) throw std::runtime_error("Invalid constant mask block");
                    // The mask stores coverage only; leave zero blocks on the zero-filled pages.
                    const auto coverage=entry&255u;
                    if(layer.mask&&coverage)
                        std::fill_n(layer.mask->row(0)+at,bytes,(coverage<<24)|0xffffffu);
                    continue;
                }
                payload.read_block(file,entry,bytes,layer.mask?alpha.data():nullptr);
                if(layer.mask) decode_alpha(alpha.data(),layer.mask->row(0)+at,bytes);
            }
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
                if(!index) layer.image=create(doc.width,doc.height);
                read_pixels(file,layer.image.get(),r,payload,decoded,version>=constantRasterSignature);
            }
        }
        if(index) index->layers.push_back({std::move(layer.name),std::move(description),layer.opacity,
            layer.visible,layer.locked,(flags&maskFlag)!=0,layer.maskEnabled,layer.blend,layer.maskDensity});
        else doc.layers.push_back(std::move(layer));
    }
    if(version==savedSelectionSignature) {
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
            std::vector<uint8_t> mask(index?0:size);
            for(size_t at=0;at<size;at+=blockTarget) {
                const auto bytes=uint32_t(std::min<size_t>(blockTarget,size-at));
                const auto entry=read<uint32_t>(file);
                payload.read_block(file,entry,bytes,index?nullptr:mask.data()+at);
            }
            if(!index) {
                if(std::any_of(mask.begin(),mask.end(),[](uint8_t pixel){return pixel>1;}))
                    throw std::runtime_error("Invalid saved selection coverage");
                doc.savedSelections.push_back({std::move(name),restore_selection(area,std::move(mask))});
            }
        }
        if(index) index->savedSelections=std::move(names);
    }
    if(file.peek()!=std::char_traits<char>::eof()) throw std::runtime_error("Unexpected project data");
    if(index) return {};
    for(doc.active=0;doc.active<doc.layers.size();++doc.active)
        if(doc.current().vector) refresh_vector(doc);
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

Document open_recovery(const std::vector<std::filesystem::path>& candidates,std::filesystem::path& source) {
    for(const auto& candidate:candidates) {
        if(has_live_recovery_owner(candidate)) continue;
        try {
            auto doc=read_project(candidate);
            source=candidate;
            return doc;
        } catch(const std::bad_alloc&) {
            throw;
        } catch(const std::exception&) {
            // A missing, unreadable, or invalid candidate can be bypassed.
        }
    }
    throw std::runtime_error(candidates.empty()?"No recovery projects found":"No readable recovery projects");
}

Document open_document(const std::filesystem::path& path,UINT* frames) {
    if(is_show(path)) {
        if(frames) *frames=1;
        return render_show(read_show(path));
    }
    if(is_project(path)) {
        if(frames) *frames=1;
        return read_project(path);
    }
    return make_document(load(path,frames));
}

void save_document(const Document& doc,const std::filesystem::path& path,bool replace) {
    if(!is_project(path)) throw std::invalid_argument("Project output needs .fw3edit");
    fw3::ui::SaveSelection selection{std::filesystem::absolute(path),DWORD(Format::project),replace,{}};
    const auto hr=fw3::ui::write_save_file(selection,write_project,const_cast<Document*>(&doc));
    if(FAILED(hr)) throw HResultError(hr,"Save project");
}
}
