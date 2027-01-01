    if(dir==L"images" || dir==L"holdout"){
        using Microsoft::WRL::ComPtr;
        wchar_t windir[MAX_PATH];auto len=GetWindowsDirectoryW(windir,MAX_PATH);
        need(len && len<MAX_PATH);
        need(SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)));
        struct Cleanup{~Cleanup(){CoUninitialize();}} cleanup;
        ComPtr<IWICImagingFactory> w;
        need(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&w))));
        std::vector<fs::path> files;
        for(auto& f:fs::recursive_directory_iterator(fs::path(windir)/L"Web",fs::directory_options::skip_permission_denied)){
            if(f.is_regular_file() && f.path().extension()==L".jpg" &&
                !(GetFileAttributesW(f.path().c_str())&FILE_ATTRIBUTE_REPARSE_POINT))files.push_back(f.path());
        }
        std::sort(files.begin(),files.end());
        if(dir==L"holdout")std::reverse(files.begin(),files.end());
        files.resize(files.size()/2);
        for(auto& path:files){
            ComPtr<IWICBitmapDecoder> decoder;
            need(SUCCEEDED(w->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,&decoder)));
            ComPtr<IWICBitmapFrameDecode> frame;
            need(SUCCEEDED(decoder->GetFrame(0,&frame)));
            UINT width,height;
            need(SUCCEEDED(frame->GetSize(&width,&height)));
            if(!width || !height || width>16384 || height>16384)continue;
            UINT bytes=width*height*4;
            if(bytes>(192u<<20))continue;
            ComPtr<IWICFormatConverter> converter;
            need(SUCCEEDED(w->CreateFormatConverter(&converter)));
            need(SUCCEEDED(converter->Initialize(frame.Get(),GUID_WICPixelFormat32bppBGRA,
                WICBitmapDitherTypeNone,nullptr,0.,WICBitmapPaletteTypeCustom)));
            b.resize(pos+bytes);
            need(SUCCEEDED(converter->CopyPixels(nullptr,width*4,bytes,b.data()+pos)));
            pos+=bytes;if(pos>=192u<<20)break;
        }
        need(pos>=8u<<20);
        return b;
    }
