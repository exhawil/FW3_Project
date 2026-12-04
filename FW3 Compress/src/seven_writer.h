#pragma once

// Included inside namespace advanced alongside the DLL reader.
struct WriteItem {
    fs::path source;
    wstring name;
    WIN32_FILE_ATTRIBUTE_DATA info{};
    bool directory() const {return (info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0;}
    uint64_t size() const {return directory()?0:(uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow;}
};

class SourceStream final:public ISequentialInStream {
    Handle file;
    uint64_t left;
public:
    explicit SourceStream(const WriteItem& item):left(item.size()) {
        parallel_zip::open_input({item.source,{},left,file_ticks(item.info.ftLastWriteTime)},file);
    }
    FW3_REFCOUNT()
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) noexcept override {
        *out=nullptr;
        if(id!=IID_IUnknown && id!=IID_ISequentialInStream)return E_NOINTERFACE;
        *out=static_cast<ISequentialInStream*>(this);AddRef();return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Read(void* data,UInt32 size,UInt32* processed) noexcept override {
        if(processed)*processed=0;
        if(cancelled())return E_ABORT;
        DWORD request=static_cast<DWORD>(min<uint64_t>(size,left)),got=0;
        if(request && (!ReadFile(file.h,data,request,&got,nullptr) || !got))return E_FAIL;
        left-=got;if(processed)*processed=got;
        advance(got);
        return S_OK;
    }
};

class Update final:public IArchiveUpdateCallback {
    const vector<WriteItem>& items;
    UInt32 retained;
public:
    bool failed=false;
    Update(const vector<WriteItem>& items,UInt32 retained):items(items),retained(retained){}
    FW3_REFCOUNT()
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) noexcept override {
        *out=nullptr;
        if(id!=IID_IUnknown && id!=IID_IProgress && id!=IID_IArchiveUpdateCallback)return E_NOINTERFACE;
        *out=static_cast<IArchiveUpdateCallback*>(this);AddRef();return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetTotal(UInt64) noexcept override{return cancelled()?E_ABORT:S_OK;}
    HRESULT STDMETHODCALLTYPE SetCompleted(const UInt64*) noexcept override{return cancelled()?E_ABORT:S_OK;}
    HRESULT STDMETHODCALLTYPE GetUpdateItemInfo(UInt32 i,Int32* data,Int32* props,UInt32* index) noexcept override {
        if(data)*data=i>=retained;
        if(props)*props=i>=retained;
        if(index)*index=i<retained?i:UInt32(-1);
        return cancelled()?E_ABORT:S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetProperty(UInt32 i,PROPID id,PROPVARIANT* v) noexcept override {
        PropVariantInit(v);
        if(i<retained || i-retained>=items.size())return E_INVALIDARG;
        const auto& item=items[i-retained];
        switch(id) {
        case kpidPath:v->vt=VT_BSTR;v->bstrVal=SysAllocString(item.name.c_str());if(!v->bstrVal)return E_OUTOFMEMORY;break;
        case kpidSize:v->vt=VT_UI8;v->uhVal.QuadPart=item.size();break;
        case kpidIsDir:v->vt=VT_BOOL;v->boolVal=item.directory()?VARIANT_TRUE:VARIANT_FALSE;break;
        case kpidAttrib:v->vt=VT_UI4;v->ulVal=item.info.dwFileAttributes;break;
        case kpidMTime:v->vt=VT_FILETIME;v->filetime=item.info.ftLastWriteTime;break;
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetStream(UInt32 i,ISequentialInStream** stream) noexcept override {
        *stream=nullptr;
        if(cancelled())return E_ABORT;
        if(i<retained || i-retained>=items.size())return E_INVALIDARG;
        const auto& item=items[i-retained];
        try{if(!item.directory())*stream=new SourceStream(item);return S_OK;}catch(...){return E_FAIL;}
    }
    HRESULT STDMETHODCALLTYPE SetOperationResult(Int32 result) noexcept override {
        if(result!=NArchive::NUpdate::NOperationResult::kOK)failed=true;
        return failed?E_FAIL:S_OK;
    }
};

// A seekable logical file. Header rewrites and truncation work across volumes;
// the staging directory owns all parts until the archive has been finalized.
class VolumeOutput final:public IOutStream {
    volumes::Name base;
    const fs::path& destination;
    const uint64_t limit;
    uint64_t pos=0,length=0,active=UINT64_MAX;
    Handle handle;
    fs::path path(uint64_t part) const {
        if(part>=1000000)fail("Too many archive volumes");
        return limit?volumes::part(base,static_cast<unsigned>(part+1)):base.base;
    }
    void closePart() {
        if(handle.h!=INVALID_HANDLE_VALUE)CloseHandle(handle.h);
        handle.h=INVALID_HANDLE_VALUE;active=UINT64_MAX;
    }
    bool position(uint64_t offset) {
        uint64_t part=limit?offset/limit:0;
        if(active!=part) {
            closePart();
            const auto name=path(part);
            constexpr DWORD flags=FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT;
            const bool created=interruptedWork.has_staged(name);
            if(created)handle.h=CreateFileW(name.c_str(),GENERIC_WRITE|FILE_READ_ATTRIBUTES,0,nullptr,OPEN_EXISTING,flags,nullptr);
            else handle.h=interruptedWork.create_file(InterruptedWork::Kind::stagedFile,name,GENERIC_WRITE,flags);
            if(handle.h==INVALID_HANDLE_VALUE) {
                outputStorageError.capture(GetLastError(),&destination);
                return false;
            }
            if(created && !interruptedWork.owns_staged(name,handle.h))return false;
            active=part;
        }
        LARGE_INTEGER seek;seek.QuadPart=limit?offset%limit:offset;
        return SetFilePointerEx(handle.h,seek,nullptr,FILE_BEGIN)!=0;
    }
public:
    VolumeOutput(const fs::path& staged,const fs::path& dest,uint64_t limit):base{staged,true,false,3},destination(dest),limit(limit){}
    FW3_REFCOUNT()
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) noexcept override {
        *out=nullptr;
        if(id!=IID_IUnknown && id!=IID_ISequentialOutStream && id!=IID_IOutStream)return E_NOINTERFACE;
        *out=static_cast<IOutStream*>(this);AddRef();return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Seek(Int64 off,UInt32 origin,UInt64* result) noexcept override {
        if(origin>2)return E_INVALIDARG;
        uint64_t start=origin==0?0:origin==1?pos:length;
        if((off<0 && uint64_t(-(off+1))+1>start) || (off>=0 && uint64_t(off)>INT64_MAX-start))return E_INVALIDARG;
        pos=start+off;if(result)*result=pos;return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetSize(UInt64 size) noexcept override {
        if(size>INT64_MAX)return E_INVALIDARG;
        try {
            if(size<length) {
                closePart();
                if(limit)for(uint64_t i=(length-1)/limit;i>(size?(size-1)/limit:0);--i)
                    interruptedWork.remove_staged(path(i));
                if(!limit || !size || size%limit)
                    if(!position(size) || !resize_output(handle.h,destination))return E_FAIL;
                length=size;
            }
            while(length<size) {
                if(cancelled())return E_ABORT;
                uint64_t n=limit?min(size-length,limit-length%limit):size-length;
                if(!position(length))return E_FAIL;
                LARGE_INTEGER end;end.QuadPart=(limit?length%limit:length)+n;
                if(!SetFilePointerEx(handle.h,end,nullptr,FILE_BEGIN) || !resize_output(handle.h,destination))return E_FAIL;
                length+=n;
            }
            return S_OK;
        }catch(...){return E_FAIL;}
    }
    HRESULT STDMETHODCALLTYPE Write(const void* data,UInt32 size,UInt32* processed) noexcept override {
        if(processed)*processed=0;
        if(size>INT64_MAX-pos)return E_INVALIDARG;
        try {
            if(pos>length && SetSize(pos)!=S_OK)return E_FAIL;
            auto* bytes=static_cast<const BYTE*>(data);
            while(size) {
                if(cancelled())return E_ABORT;
                const DWORD n=limit?static_cast<DWORD>(min<uint64_t>(size,limit-pos%limit)):size;
                if(!position(pos) || !write_output(handle.h,bytes,n,&destination))return E_FAIL;
                bytes+=n;size-=n;pos+=n;length=max(length,pos);
                if(processed)*processed+=n;
            }
            return S_OK;
        }catch(...){return E_FAIL;}
    }
};

static void write_batch(Module& module,bool seven,const vector<WriteItem>& items,const fs::path& output,
                        const fs::path& destination,uint64_t limit,unsigned level,unsigned threads,Reader* previous) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IOutArchive> writer;
    if(previous) {
        if(FAILED(previous->arc->QueryInterface(IID_IOutArchive,reinterpret_cast<void**>(writer.GetAddressOf()))))fail("Cannot update staged 7z archive");
    }else module.create(seven?7:1,IID_IOutArchive,reinterpret_cast<void**>(writer.GetAddressOf()));
    ComPtr<ISetProperties> props;
    if(FAILED(writer->QueryInterface(IID_ISetProperties,reinterpret_cast<void**>(props.GetAddressOf()))))fail("Cannot configure archive writer");
    const wchar_t* names[]={L"x",L"mt",L"s"};
    PROPVARIANT values[3]{};
    values[0].vt=values[1].vt=VT_UI4;
    values[0].ulVal=level;values[1].ulVal=clamp(threads,1u,64u);
    Reader::Value solid;
    if(seven && limit) {
        solid.vt=VT_BSTR;solid.bstrVal=SysAllocString(L"16m");if(!solid.bstrVal)fail("Out of memory");
        values[2]=solid;
    }
    if(props->SetProperties(names,values,seven && limit?3:2)!=S_OK)fail("Archive options rejected");
    const size_t old=previous?previous->rows.size():0;
    if(old+items.size()>1000000)fail("Too many archive entries");
    ComPtr<Update> callback;callback.Attach(new Update(items,static_cast<UInt32>(old)));
    ComPtr<IOutStream> stream;stream.Attach(new VolumeOutput(output,destination,limit));
    if(writer->UpdateItems(stream.Get(),static_cast<UInt32>(old+items.size()),callback.Get())!=S_OK || callback->failed)
        fail(cancelled()?"Cancelled":"Archive creation failed");
}
