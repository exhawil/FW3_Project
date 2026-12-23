#include "runtime.hpp"
#include <thread>
#include "Fw3AppLaunch.hpp"
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winhttp.h>
#include <shlobj.h>
#include <bcrypt.h>
#include <atomic>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <utility>
#include <fstream>
#include <sstream>
#include <cmath>
#include <algorithm>
#include <iterator>

namespace fs=std::filesystem;
fs::path defaultImageFolder(){return home()/L"LayerDiffuse";}
fs::path imageFolder(){
    DWORD bytes=0;
    if(!fw3::data::read(group,L"imageFolder",nullptr,bytes)||!bytes)return defaultImageFolder();
    if(bytes>65536||bytes%sizeof(wchar_t))throw Text(L"이미지 저장 폴더 설정 오류");
    Text value(bytes/sizeof(wchar_t),0);
    if(!fw3::data::read(group,L"imageFolder",value.data(),bytes))throw Text(L"이미지 저장 위치를 다시 지정하세요.");
    if(value==L"*")return defaultImageFolder();
    if(!fs::path(value).is_absolute())throw Text(L"이미지 저장 위치를 다시 지정하세요.");
    return value;
}
void setImageFolder(const fs::path& folder){
    const auto value=folder.empty()?Text(L"*"):fs::absolute(folder).lexically_normal().native();
    if(!folder.empty()&&(!fs::is_directory(folder)||value.size()>32767))
        throw Text(L"사용할 수 있는 이미지 저장 폴더를 선택하세요.");
    if(!fw3::data::write(group,L"imageFolder",value.data(),DWORD(value.size()*sizeof(wchar_t))))
        throw Text(L"이미지 저장 위치를 저장하지 못했습니다.");
}

namespace {
using namespace winrt::Windows::Data::Json;
using winrt::to_string;
using winrt::to_hstring;
std::atomic_bool stopping{};
std::atomic_bool immediate{};
std::atomic<DWORD> viewerPid{};
HWND launcher{};
std::mutex promptLock;
Text latestText;
using Http=std::unique_ptr<void,decltype(&WinHttpCloseHandle)>;
struct Client {
    Http session{WinHttpOpen(L"FW3 Layer",WINHTTP_ACCESS_TYPE_NO_PROXY,nullptr,nullptr,0),WinHttpCloseHandle};
    Http conn{WinHttpConnect(session.get(),L"127.0.0.1",8188,0),WinHttpCloseHandle};
    JsonObject request(const Text& path,std::string body={}){
        Http r(WinHttpOpenRequest(conn.get(),body.empty()?L"GET":L"POST",path.c_str(),nullptr,nullptr,nullptr,0),WinHttpCloseHandle);
        DWORD policy=WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(r.get(),WINHTTP_OPTION_REDIRECT_POLICY,&policy,sizeof(policy));
        WinHttpSetTimeouts(r.get(),2000,3000,5000,30000);
        DWORD n=DWORD(body.size()),status=0,len=sizeof(status);
        if(!WinHttpSendRequest(r.get(),L"Content-Type: application/json\r\n",DWORD(-1),n?body.data():nullptr,n,n,0)
           || !WinHttpReceiveResponse(r.get(),nullptr) ||
           !WinHttpQueryHeaders(r.get(),WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&status,&len,nullptr))
            throw Text(L"ComfyUI 연결이 끊겼습니다. 서버 상태를 확인하세요.");
        std::string result;
        char block[8192];
        do{
            if(!WinHttpReadData(r.get(),block,sizeof(block),&n) || result.size()>8000000)throw Text(L"ComfyUI 응답 오류");
            result.append(block,n);
        }while(n);
        if(status!=200)throw Text(L"ComfyUI 요청 실패 · 모델 및 서버 확인 · HTTP ")+std::to_wstring(status);
        if(result.empty() && (path==L"/interrupt"||path==L"/queue"))return JsonObject{};
        return JsonObject::Parse(to_hstring(result));
    }
    void cancel(const winrt::hstring& id){
        // The caller has validated the ID. Delete pending work before interrupting a running job.
        const auto key=winrt::to_string(id);
        request(L"/queue","{\"delete\":[\""+key+"\"]}");
        request(L"/interrupt","{\"prompt_id\":\""+key+"\"}");
    }
};
// One connection per run. Broadcasts and late events must match the submitted job.
struct FrameTimes {
    ULONGLONG sent{},sample{},first{},decode{},save{},done{};
};
struct Sampling {
    Http socket{nullptr,WinHttpCloseHandle};
    std::atomic<int> step{};
    std::thread reader;
    std::mutex mutex;
    std::condition_variable wake;
    winrt::hstring current;
    std::string png;
    std::string preview;
    bool success=false;
    FrameTimes times;
    bool connected=false,finished=false;
    ULONGLONG nextCheck=0;
    winrt::hstring submit(Client& server,const std::string& graph){
        std::lock_guard guard(mutex);
        if(!connected)throw Text(L"PNG 수신 연결이 끊겼습니다. 다시 생성하세요.");
        step=0;preview.clear();finished=false;success=false;png.clear();times={GetTickCount64()};
        nextCheck=times.sent+(connected?10000:200);
        current=server.request(L"/prompt",graph).GetNamedString(L"prompt_id");
        if(current.empty()||current.size()>80||Text(current.c_str()).find_first_not_of(L"0123456789abcdefABCDEF-")!=Text::npos)
            throw Text(L"작업 ID 오류");
        return current;
    }
    bool ready(int ms){
        std::unique_lock lock(mutex);
        wake.wait_for(lock,std::chrono::milliseconds(ms),[&]{return finished||!connected||immediate.load();});
        if(immediate)return false;
        const auto now=GetTickCount64();
        if(!finished&&now<nextCheck)return false;
        finished=false;
        nextCheck=now+(connected?5000:200);
        return true;
    }
    FrameTimes timing(){
        std::lock_guard guard(mutex);
        auto result=times;
        if(!result.done)result.done=GetTickCount64();
        return result;
    }
    std::string takePNG(){
        std::lock_guard guard(mutex);
        if(success&&times.done){
            if(png.empty())throw Text(L"PNG를 수신하지 못했습니다. ComfyUI의 SaveImageWebsocket 노드를 확인하세요.");
            return std::move(png);
        }
        if(!connected)throw Text(L"PNG 전송 연결이 끊겼습니다. 결과를 저장하지 못했습니다.");
        return {};
    }
    explicit Sampling(Client& server,const std::string& name){
        auto path=L"/ws?clientId="+Text(name.begin(),name.end());
        Http req(WinHttpOpenRequest(server.conn.get(),L"GET",path.c_str(),nullptr,nullptr,nullptr,0),WinHttpCloseHandle);
        WinHttpSetTimeouts(req.get(),2000,2000,3000,60000);
        DWORD policy=WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(req.get(),WINHTTP_OPTION_REDIRECT_POLICY,&policy,sizeof(policy));
        if(!WinHttpSetOption(req.get(),WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET,nullptr,0)
           ||!WinHttpSendRequest(req.get(),nullptr,0,nullptr,0,0,0)||!WinHttpReceiveResponse(req.get(),nullptr))return;
        socket.reset(WinHttpWebSocketCompleteUpgrade(req.get(),0));
        if(!socket)return;
        connected=true;
        reader=std::thread([this]{
            winrt::init_apartment();
            try{
                char block[32768];
                DWORD n;WINHTTP_WEB_SOCKET_BUFFER_TYPE kind;
                std::string message,binary;
                while(!WinHttpWebSocketReceive(socket.get(),block,sizeof(block),&n,&kind)){
                    if(kind==WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE)break;
                    if(kind==WINHTTP_WEB_SOCKET_BINARY_FRAGMENT_BUFFER_TYPE||kind==WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE){
                        if(binary.size()+n>64000008)break;
                        binary.append(block,n);
                        if(kind==WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE){
                            if(binary.size()>16&&!memcmp(binary.data(),"\0\0\0\1\0\0\0\2\x89PNG\r\n\x1a\n",16)){
                                std::lock_guard guard(mutex);
                                if(times.save&&!finished)png=std::move(binary);
                            }else if(binary.size()>10&&binary.size()<=524288&&!memcmp(binary.data(),"\0\0\0\1\0\0\0\1\xff\xd8",10)){
                                std::lock_guard guard(mutex);
                                if(step>=1000&&!finished)preview.assign(binary,8);
                            }
                            binary.clear();
                        }
                        continue;
                    }
                    if(kind!=WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE && kind!=WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE)continue;
                    if(message.size()+n>2000000)break;
                    message.append(block,n);
                    if(kind==WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE)continue;
                    auto event=JsonObject::Parse(to_hstring(message));message.clear();
                    auto type=event.GetNamedString(L"type",L"");
                    if(type!=L"progress"&&type!=L"executing"&&type!=L"executed"&&type!=L"execution_success")continue;
                    auto data=event.GetNamedObject(L"data");
                    const auto id=data.GetNamedString(L"prompt_id",L"");
                    std::lock_guard guard(mutex);
                    if(id.empty()||id!=current)continue;
                    if(type==L"execution_success"){success=true;continue;}
                    if(!data.HasKey(L"node"))continue;
                    const auto node=data.GetNamedValue(L"node");
                    if(!node)continue;
                    const auto now=GetTickCount64();
                    if(type==L"executing"&&node.ValueType()==JsonValueType::Null){
                        // ComfyUI sends this after task_done has committed history.
                        times.done=now;finished=true;wake.notify_one();
                    }else if(node.ValueType()==JsonValueType::String){
                        const auto key=node.GetString();
                        nextCheck=now+10000;
                        if(type==L"progress"&&(key==L"3"||key==L"14")){
                            step=(key==L"14"?1000:0)+int(data.GetNamedNumber(L"value",0));
                            if(!times.first)times.first=now;
                        }else if(type==L"executing"){
                            if(key==L"3")times.sample=now;
                            if(key==L"8")times.decode=now;
                            if(key==L"9")times.save=now;
                        }
                    }
                }
            }catch(...){}
            {std::lock_guard guard(mutex);connected=false;nextCheck=0;}
            wake.notify_one();
            winrt::uninit_apartment();
        });
    }
    ~Sampling(){
        if(reader.joinable()){
            WinHttpWebSocketShutdown(socket.get(),1000,nullptr,0);
            reader.join();
        }
    }
};
// Record only scheduling boundaries, never prompts or checkpoint contents.
struct RunTiming {
    std::ofstream out;
    std::string mode="unknown";
    ULONGLONG lastDone=0;
    RunTiming(Client& server,const fs::path& root){
        try{
            auto args=server.request(L"/system_stats").GetNamedObject(L"system").GetNamedArray(L"argv");
            mode="auto";
            for(auto item:args){
                if(item.GetString()==L"--disable-dynamic-vram")mode="estimate";
                if(item.GetString()==L"--cpu")mode="cpu";
            }
        }catch(...){}
        try{
            const auto path=root/L"generation-times.csv";
            const auto bytes=fs::exists(path)?fs::file_size(path):0;
            const bool reset=bytes>2*1024*1024;
            out.open(path,reset?std::ios::trunc:std::ios::app);
            if(!bytes||reset)out<<"file,vram,width,height,steps,transparent,previous_gap_ms,pre_sampler_ms,first_step_ms,remaining_steps_ms,decode_ms,png_ms,server_ms,copy_ms\n";
        }catch(...){}
    }
    void record(const FrameTimes& t,const Text& file,int w,int h,int steps,ULONGLONG copy){
        auto duration=[](ULONGLONG a,ULONGLONG b)->long long{
            return a&&b>=a?static_cast<long long>(b-a):-1;
        };
        if(out){
            out<<winrt::to_string(winrt::hstring(file))<<','<<mode<<','<<w<<','<<h<<','<<steps<<','<<0
               <<','<<duration(lastDone,t.sent)<<','<<duration(t.sent,t.sample)<<','<<duration(t.sample,t.first)
               <<','<<duration(t.first,t.decode)<<','<<duration(t.decode,t.save)<<','<<duration(t.save,t.done)
               <<','<<duration(t.sent,t.done)<<','<<copy<<std::endl;
        }
        lastDone=t.done;
    }
};
fs::path imageCLI(){
    if(auto p=fw3::app::find(L"fw3image.exe");!p.empty())return p;
    PWSTR base=nullptr;
    if(FAILED(SHGetKnownFolderPath(FOLDERID_ProgramFilesX64,0,nullptr,&base)))return {};
    fs::path p(base);CoTaskMemFree(base);
    return p/L"FW3 ImageView"/L"fw3image.exe";
}
struct Viewer{
    HANDLE writer=nullptr,process=nullptr;
    void reset(){viewerPid=0;if(writer)CloseHandle(writer);if(process)CloseHandle(process);writer=process=nullptr;}
    ~Viewer(){reset();}
    bool send(std::string line){
        line+='\n';DWORD n=0;
        return writer&&!closed()&&WriteFile(writer,line.data(),DWORD(line.size()),&n,nullptr)&&n==line.size();
    }
    bool closed()const{return process && WaitForSingleObject(process,0)!=WAIT_TIMEOUT;}
    // Keep each command below the line limit of older ImageView clients.
    void preview(const std::string& jpeg){
        if(jpeg.empty())return;
        std::string frames;
        frames.reserve(jpeg.size()*2+1024);
        constexpr char hex[]="0123456789abcdef";
        for(size_t i=0;i<jpeg.size();++i){
            if(i%960==0)frames+=i?"\n@preview+ ":"@preview ";
            unsigned char b=jpeg[i];
            frames+=hex[b>>4];frames+=hex[b&15];
        }
        send(frames+"\n@preview-end");
    }
    fs::path folder;
    bool show(const fs::path& file){
        auto next=fs::is_directory(file)?file:file.parent_path();
        if(closed()||next!=folder)reset();
        folder=next;
        if(process){
            if(file!=folder)return send(to_string(file.filename().native()));
            // Only a new run can take focus. Subsequent frames just replace the image.
            if(launcher && GetForegroundWindow()==launcher){
                AllowSetForegroundWindow(GetProcessId(process));
                return send("@activate");
            }
            return true;
        }
        auto cli=imageCLI();
        HANDLE reader{};
        SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
        if(!CreatePipe(&reader,&writer,&sa,0))return false;
        SetHandleInformation(writer,HANDLE_FLAG_INHERIT,0);
        Text command=fw3::app::quote(cli.native())+L" follow "+fw3::app::quote(file.native());
        STARTUPINFOW si{sizeof(si)};
        si.dwFlags=STARTF_USESTDHANDLES;
        si.hStdInput=reader;
        auto sink=CreateFileW(L"NUL",GENERIC_WRITE,FILE_SHARE_WRITE|FILE_SHARE_READ,&sa,OPEN_EXISTING,0,nullptr);
        si.hStdOutput=si.hStdError=sink;
        PROCESS_INFORMATION pi{};
        BOOL ok=CreateProcessW(cli.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi);
        CloseHandle(reader);CloseHandle(sink);
        if(!ok)return false;
        CloseHandle(pi.hThread);process=pi.hProcess;
        viewerPid=pi.dwProcessId;
        if(launcher)send("@owner "+std::to_string(reinterpret_cast<uintptr_t>(launcher)));
        return WaitForSingleObject(process,120)==WAIT_TIMEOUT;
    }
};
Viewer viewer;
int number(const JsonObject& o,const wchar_t* key,int value,int min,int max){
    double x=o.GetNamedNumber(key,value);
    if(x<min||x>max||floor(x)!=x)throw Text(L"옵션 범위를 확인하세요 · ")+key;
    return int(x);
}
uint64_t randomSeed(){
    uint64_t seed;
    if(BCryptGenRandom(nullptr,reinterpret_cast<BYTE*>(&seed),sizeof(seed),BCRYPT_USE_SYSTEM_PREFERRED_RNG))throw Text(L"시드 생성 실패");
    return seed&0x1fffffffffffffULL;
}
// Stage only the selected local output for ComfyUI's LoadImage.
struct HiresInput {
    fs::path path;
    int width=0,height=0;
    ~HiresInput(){if(!path.empty()){std::error_code ec;fs::remove(path,ec);}}
    void stage(const fs::path& root,const Text& name,const Text& id){
        if(name.size()>=240||!name.starts_with(L"FW3_")||!name.ends_with(L".png")||
           name.find_first_not_of(L"FW3_HRV0123456789.png")!=Text::npos)throw Text(L"원본 파일명을 확인하세요.");
        auto src=root/name;
        if(!fs::is_regular_file(src)||fs::is_symlink(src)||fs::file_size(src)>64000000)
            throw Text(L"원본 PNG를 찾을 수 없거나 64 MB를 초과합니다.");
        auto dest=fs::path(LR"(\\wsl.localhost\FW3-WSL2\home\fw3\ComfyUI\input)")/(id+L".png");
        fs::copy_file(src,dest);
        path=dest;
        unsigned char data[24]{};
        std::ifstream in(path,std::ios::binary);
        if(!in.read(reinterpret_cast<char*>(data),24)||memcmp(data,"\x89PNG\r\n\x1a\n",8)||memcmp(data+12,"IHDR",4)||
           data[16]||data[17]||data[20]||data[21])throw Text(L"원본 PNG 형식이 올바르지 않습니다.");
        width=data[18]*256+data[19];height=data[22]*256+data[23];
        if(!width||!height||width>4096||height>4096)throw Text(L"원본 크기를 확인하세요.");
    }
};
bool refine(const JsonObject& hr){
    return hr.GetNamedNumber(L"denoise",.32)>0&&hr.GetNamedNumber(L"preserve",0)<100;
}
// Each saved PNG carries the exact input used for this frame.
void finishGraph(std::string& graph, JsonObject recipe, uint64_t seed,const HiresInput& source,bool showPreview){
    auto body=JsonObject::Parse(to_hstring(graph));
    auto nodes=body.GetNamedObject(L"prompt");
    auto inputs=[&](const wchar_t* id){return nodes.GetNamedObject(id).GetNamedObject(L"inputs");};
    auto num=[](double d){return JsonValue::CreateNumberValue(d);};
    auto str=[](const winrt::hstring& v){return JsonValue::CreateStringValue(v);};
    auto link=[&](const Text& id,int slot=0){
        JsonArray a;a.Append(str(id.c_str()));a.Append(num(slot));return a;
    };
    recipe.SetNamedValue(L"seed",num(double(seed)));
    recipe.SetNamedValue(L"count",num(1));
    for(auto key:{L"queued",L"comparison"})if(recipe.HasKey(key))recipe.Remove(key);
    inputs(L"6").SetNamedValue(L"text",recipe.Lookup(L"prompt"));
    inputs(L"7").SetNamedValue(L"text",str(recipe.GetNamedString(L"negative",L"")));
    auto adapters=recipe.GetNamedArray(L"loras",JsonArray{});
    if(adapters.Size()>16)throw Text(L"LoRA는 16개까지 사용 가능합니다.");
    Text prior=L"4";
    for(unsigned i=0;i<adapters.Size();++i){
        auto a=adapters.GetObjectAt(i);
        if(!a.GetNamedBoolean(L"enabled",true))continue;
        auto name=a.GetNamedString(L"name");
        double model=a.GetNamedNumber(L"model",1),clip=a.GetNamedNumber(L"clip",model);
        if(name.empty()||name.size()>1024||abs(model)>4||abs(clip)>4)throw Text(L"LoRA 설정을 확인하세요.");
        JsonObject n,p;
        n.SetNamedValue(L"class_type",str(L"LoraLoader"));
        p.SetNamedValue(L"model",link(prior));p.SetNamedValue(L"clip",link(prior,1));
        p.SetNamedValue(L"lora_name",str(name));
        p.SetNamedValue(L"strength_model",num(model));p.SetNamedValue(L"strength_clip",num(clip));
        n.SetNamedValue(L"inputs",p);
        prior=std::to_wstring(20+i);nodes.SetNamedValue(prior,n);
    }
    inputs(nodes.HasKey(L"12")?L"12":L"3").SetNamedValue(L"model",link(prior));
    for(auto id:{L"6",L"7"})inputs(id).SetNamedValue(L"clip",link(prior,1));
    if(recipe.HasKey(L"hires")){
        auto hr=recipe.GetNamedObject(L"hires");
        double scale=hr.GetNamedNumber(L"scale",1.5),noise=hr.GetNamedNumber(L"denoise",0.32);
        auto mode=hr.GetNamedString(L"method",L"latent");
        int keep=number(hr,L"preserve",0,0,100);
        if(scale<1.1||scale>2||noise<0||noise>1||(mode!=L"latent"&&mode!=L"pixel"))
            throw Text(L"고해상도 설정을 확인하세요.");
        bool sample=refine(hr);
        if(mode==L"pixel"||!source.path.empty()||!sample||keep){
            auto scaled=[&](int n){
                auto size=8*int(std::round(n*scale/8));
                if(size<8||size>4096)throw Text(L"확대 결과는 가로·세로 각각 4096px 이하로 설정하세요.");
                return num(size);
            };
            if(source.path.empty()){
                nodes.SetNamedValue(L"15",JsonObject::Parse(nodes.GetNamedObject(L"8").Stringify()));
            }else{
                nodes.SetNamedValue(L"15",JsonObject::Parse(LR"({"class_type":"LoadImage","inputs":{}})"));
                inputs(L"15").SetNamedValue(L"image",str(source.path.filename().c_str()));
            }
            nodes.SetNamedValue(L"16",JsonObject::Parse(LR"({"class_type":"ImageScale","inputs":{"image":["15",0],"upscale_method":"lanczos","crop":"disabled"}})"));
            inputs(L"16").SetNamedValue(L"width",scaled(source.width?source.width:int(inputs(L"5").GetNamedNumber(L"width"))));
            inputs(L"16").SetNamedValue(L"height",scaled(source.height?source.height:int(inputs(L"5").GetNamedNumber(L"height"))));
            if(sample){
                nodes.SetNamedValue(L"13",JsonObject::Parse(LR"({"class_type":"VAEEncode","inputs":{"pixels":["16",0],"vae":["4",2]}})"));
                if(keep){
                    nodes.SetNamedValue(L"17",JsonObject::Parse(LR"({"class_type":"ImageBlend","inputs":{"image1":["8",0],"image2":["16",0],"blend_mode":"normal"}})"));
                    inputs(L"17").SetNamedValue(L"blend_factor",num(keep/100.0));
                    inputs(L"9").SetNamedValue(L"images",link(L"17"));
                }
            }else{
                inputs(L"9").SetNamedValue(L"images",link(L"16"));
                nodes.Remove(L"8");
            }
        }else{
            nodes.SetNamedValue(L"13",JsonObject::Parse(LR"({"class_type":"LatentUpscaleBy","inputs":{"samples":["3",0],"upscale_method":"bislerp"}})"));
            inputs(L"13").SetNamedValue(L"scale_by",num(scale));
        }
        if(sample){
            nodes.SetNamedValue(L"14",JsonObject::Parse(nodes.GetNamedObject(L"3").Stringify()));
            inputs(L"14").SetNamedValue(L"latent_image",link(L"13"));
            inputs(L"14").SetNamedValue(L"denoise",num(noise));
            inputs(L"14").SetNamedValue(L"steps",num(number(hr,L"steps",12,1,100)));
            inputs(L"8").SetNamedValue(L"samples",link(L"14"));
        }
        if(!source.path.empty()){
            nodes.Remove(L"3");nodes.Remove(L"5");
            if(!sample){
                for(auto key:{L"4",L"6",L"7",L"12"})if(nodes.HasKey(key))nodes.Remove(key);
                for(unsigned i=0;i<adapters.Size();++i){
                    auto key=std::to_wstring(20+i);
                    if(nodes.HasKey(key))nodes.Remove(key);
                }
            }
        }
    }
    JsonObject extra;
    if(showPreview)extra.SetNamedValue(L"preview_method",str(L"latent2rgb"));
    body.SetNamedValue(L"extra_data",extra);
    graph=to_string(body.Stringify());
}
// SaveImageWebsocket sends an eight-byte event header and a complete PNG.
// Add the FW3 recipe before IDAT without decoding or recompressing pixels.
std::string recipeChunk(const std::string& recipe){
    std::string chunk(4,0);
    chunk.append("iTXtfw3\0\0\0\0\0",12);
    chunk+=recipe;
    uint32_t size=_byteswap_ulong(static_cast<unsigned long>(chunk.size()-8));
    memcpy(chunk.data(),&size,4);
    uint32_t crc=0xffffffffu;
    for(size_t i=4;i<chunk.size();++i){
        crc^=static_cast<unsigned char>(chunk[i]);
        for(int j=0;j<8;++j)crc=(crc>>1)^((crc&1)?0xedb88320u:0u);
    }
    crc=_byteswap_ulong(~crc);
    chunk.append(reinterpret_cast<const char*>(&crc),4);
    return chunk;
}
void writeResult(const fs::path& path,const std::string& frame,const std::string& recipe){
    if(frame.size()<65||memcmp(frame.data()+8,"\x89PNG\r\n\x1a\n\0\0\0\rIHDR",16)||
       memcmp(frame.data()+frame.size()-8,"IEND\xae\x42\x60\x82",8))
        throw Text(L"완전한 PNG를 수신하지 못했습니다.");
    auto chunk=recipeChunk(recipe);
    HANDLE out=CreateFileW(path.c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(out==INVALID_HANDLE_VALUE)throw Text(L"PNG 파일을 만들 수 없습니다. 저장 폴더와 권한을 확인하세요. · ")+path.native();
    auto put=[out](const char* data,size_t length){
        DWORD n=0;
        return WriteFile(out,data,DWORD(length),&n,nullptr)&&n==length;
    };
    bool ok=put(frame.data()+8,33)&&put(chunk.data(),chunk.size())&&put(frame.data()+41,frame.size()-41);
    if(!ok){
        FILE_DISPOSITION_INFO remove{TRUE};
        SetFileInformationByHandle(out,FileDispositionInfo,&remove,sizeof(remove));
    }
    if(!CloseHandle(out)||!ok)throw Text(L"PNG 저장 실패 · ")+path.native();
}
Text work(const JsonObject& o,const Progress& notify,bool view){
    ULONGLONG started=0;
    auto sendStatus=[&](int p,const Text& phase){
        if(!view||!started)return;
        const auto percent=std::to_string(p);
        viewer.send("@progress "+percent+"\n@status "+percent+" "+
                    std::to_string(GetTickCount64()-started)+" "+winrt::to_string(winrt::hstring(phase)));
    };
    auto report=[&](int p,const Text& stage,const Text& detail){
        sendStatus(std::min(p,99),stage);
        notify(p,stage,detail);
    };
    const double rescale=o.GetNamedNumber(L"rescale",0);
    if(rescale<0||rescale>1)throw Text(L"CFG 리스케일은 0~1 범위입니다.");
    const auto sampler=o.GetNamedString(L"sampler_name",L"res_multistep");
    const auto scheduler=o.GetNamedString(L"scheduler",L"sgm_uniform");
    if(sampler.empty()||scheduler.empty()||sampler.size()>256||scheduler.size()>256)
        throw Text(L"샘플러와 스케줄러 이름을 확인하세요.");
    auto model=o.GetNamedString(L"model",L"");
    auto prompt=o.GetNamedString(L"prompt",L"");
    auto negative=o.GetNamedString(L"negative",L"");
    int w=number(o,L"width",1536,512,2048),h=number(o,L"height",1024,512,2048);
    int steps=number(o,L"steps",25,1,100),count=number(o,L"count",1,0,9999);
    double cfg=o.GetNamedNumber(L"cfg",5),fixed=o.GetNamedNumber(L"seed",-1);
    if(w%64||h%64||cfg<1||cfg>20||fixed< -1||fixed>9007199254740991.||floor(fixed)!=fixed||
       prompt.empty()||model.empty()||prompt.size()>16002||negative.size()>16002||model.size()>1024)
        throw Text(L"모델, 프롬프트, 시드 및 생성 옵션을 확인하세요.");
    auto quote=[](const winrt::hstring& s){return to_string(JsonValue::CreateStringValue(s).Stringify());};
    using std::to_string;
    auto root=imageFolder();
    prepareLayer(report);
    if(root==defaultImageFolder())fs::create_directories(root);
    if(!fs::is_directory(root))throw Text(L"지정한 이미지 저장 폴더에 접근할 수 없습니다. 설정을 확인하세요.");
    if(view&&!viewer.show(root))throw Text(L"FW3 ImageView 1.6.19 이상을 확인하세요.");
    struct EndProgress{bool active;~EndProgress(){if(active)viewer.send("@idle");}} idle{view};
    started=GetTickCount64();
    sendStatus(0,L"준비 중");
    Client server;
    const auto clientId="FW3_run_"+to_string(GetCurrentProcessId())+"_"+to_string(randomSeed());
    HiresInput source;
    auto hr=o.GetNamedObject(L"hires",JsonObject{});
    if(hr.HasKey(L"source")){
        if(count!=1)throw Text(L"저장된 PNG 확대는 한 번에 한 장만 가능합니다.");
        source.stage(root,hr.GetNamedString(L"source").c_str(),to_hstring(clientId).c_str());
    }
    const int first=source.path.empty()?steps:0;
    const int extra=o.HasKey(L"hires")&&refine(hr)?number(hr,L"steps",12,1,100):0;
    const int total=first+extra;
    Sampling samples(server,clientId);
    RunTiming timing(server,home());
    Text last;
    const bool fixedSeed=count==1 && fixed>=0;
    uint64_t seed=0;
    // At most one completed PNG awaits a Windows write. Submit the next sampler
    // first, then drain this slot on the same thread, in order, without a worker.
    std::function<void()> pending;
    auto flush=[&]{
        if(pending){
            auto publish=std::exchange(pending,{});
            publish();
        }
    };
    try{
    for(int i=0;!count||i<count;){
        if(stopping||(view&&viewer.closed()))break;
        {
            seed=fixedSeed?uint64_t(fixed):randomSeed();
            if(!pending){
                started=GetTickCount64();
                idle.active=view;
                sendStatus(0,L"생성 준비");
            }
        }
        Text stage=std::to_wstring(i+1)+(count?L" / "+std::to_wstring(count):L"")+L"장 · 시드 "+std::to_wstring(seed);
        auto prefix="FW3_"+to_string(GetTickCount64())+"_"+to_string(seed);
        std::string graph=R"({"client_id":")"+clientId+R"(","prompt":{
"4":{"class_type":"CheckpointLoaderSimple","inputs":{"ckpt_name":)"+quote(model)+R"(}},
"5":{"class_type":"EmptyLatentImage","inputs":{"width":)"+to_string(w)+R"(,"height":)"+to_string(h)+R"(,"batch_size":1}},
"6":{"class_type":"CLIPTextEncode","inputs":{"clip":["4",1],"text":)"+quote(prompt)+R"(}},
"7":{"class_type":"CLIPTextEncode","inputs":{"clip":["4",1],"text":)"+quote(negative)+R"(}},
"3":{"class_type":"KSampler","inputs":{"seed":)"+to_string(seed)+R"(,"model":["4",0],"positive":["6",0],"negative":["7",0],"latent_image":["5",0],"steps":)"+to_string(steps)+R"(,"cfg":)"+to_string(cfg)+R"(,"sampler_name":)"+quote(sampler)+R"(,"scheduler":)"+quote(scheduler)+R"(,"denoise":1}},
"8":{"class_type":"VAEDecode","inputs":{"samples":["3",0],"vae":["4",2]}},
"9":{"class_type":"SaveImageWebsocket","inputs":{"images":["8",0]}}}})";
        if(!pending)started=GetTickCount64();
        auto update=[&](int p,const Text& phase){
            sendStatus(p,phase);
            notify(p,stage,phase);
        };
        if(!pending)update(5,L"ComfyUI 작업 등록");
        if(rescale>0){
            auto body=JsonObject::Parse(to_hstring(graph));
            auto nodes=body.GetNamedObject(L"prompt");
            auto patch=JsonObject::Parse(LR"({"class_type":"RescaleCFG","inputs":{"model":["4",0]}})");
            patch.GetNamedObject(L"inputs").SetNamedValue(L"multiplier",JsonValue::CreateNumberValue(rescale));
            nodes.SetNamedValue(L"12",patch);
            nodes.GetNamedObject(L"3").GetNamedObject(L"inputs").SetNamedValue(L"model",JsonArray::Parse(LR"(["12",0])"));
            graph=winrt::to_string(body.Stringify());
        }
        if(stopping)break;
        auto recipe=JsonObject::Parse(o.Stringify());
        if(view&&!o.GetNamedBoolean(L"queued",false)){
            Text edited;
            {std::lock_guard lock(promptLock);edited=latestText;}
            if(!edited.empty()){
                auto text=JsonObject::Parse(edited);
                for(auto k:{L"prompt",L"negative",L"fields",L"muted"})if(text.HasKey(k))recipe.SetNamedValue(k,text.Lookup(k));
                prompt=text.GetNamedString(L"prompt");
                negative=text.GetNamedString(L"negative");
                if(prompt.empty()||prompt.size()>16002||negative.size()>16002)
                    throw Text(L"프롬프트를 확인하세요. 다음 장 생성을 중지했습니다.");
            }
        }
        finishGraph(graph,recipe,seed,source,view&&extra>0&&samples.socket!=nullptr);
        if(stopping||(view&&viewer.closed()))break;
        const auto submitted=GetTickCount64();
        auto id=samples.submit(server,graph);
        if(pending){
            try{flush();}
            catch(...){
                try{server.cancel(id);}catch(...){}
                throw;
            }
            started=submitted;
            idle.active=view;
        }
        std::string png;
        int previous=-1;
        for(int tick=0;tick<18000;++tick){
            if(immediate){server.cancel(id);return {};}
            int rawStep=samples.step.load();
            int step=std::clamp(rawStep>=1000?first+rawStep-1000:rawStep,0,total);
            if(step!=previous || tick%10==0){
                Text detail=step?L"샘플링 "+std::to_wstring(step)+L" / "+std::to_wstring(total):L"작업 대기 및 모델 준비";
                    if(rawStep>=1000)detail=L"2차 샘플링 "+std::to_wstring(rawStep-1000)+L" / "+std::to_wstring(extra);
                    if(step==total)detail=total?L"RGB 디코딩":L"원본 이미지 확대";
                    int percent=total?6+80*step/total:50;

                sendStatus(percent,detail);
                notify(percent,stage,detail+L" · "+std::to_wstring((GetTickCount64()-started)/1000)+L"초");
                previous=step;
            }
            if(view&&rawStep>=1000){
                std::string frame;
                {std::lock_guard guard(samples.mutex);frame.swap(samples.preview);}
                viewer.preview(frame);
            }
            if(!samples.ready(100))continue;
            png=samples.takePNG();
            if(!png.empty())break;
            auto history=server.request(Text(L"/history/")+id.c_str());
            if(history.HasKey(id)&&history.GetNamedObject(id).GetNamedObject(L"status").GetNamedString(L"status_str")!=L"success")
                throw Text(L"ComfyUI 생성 실패 · 실행 로그에서 모델과 VRAM을 확인하세요.");
        }
        if(png.empty())throw Text(L"PNG 수신 시간 초과");
        update(90,L"PNG 저장");
        const Text file=Text(prefix.begin(),prefix.end())+L"_"+std::to_wstring(randomSeed())+L"_.png";
        auto result=root/file;
        auto frame=samples.timing();
        auto publish=[&,file,stage,result,frame](ULONGLONG copy){
                timing.record(frame,file,w,h,total,copy);
            last=result.native();
            if(view&&!viewer.closed()&&!viewer.show(result))throw Text(L"PNG 저장 완료 · FW3 ImageView 1.6.19 이상을 확인하세요.");
            sendStatus(100,L"완료");
            idle.active=false;
            notify(100,stage,file);
        };
        pending=[png=std::move(png),info=winrt::to_string(recipe.Stringify()),result,publish]{
            const auto begin=GetTickCount64();
            writeResult(result,png,info);
            publish(GetTickCount64()-begin);
        };
        ++i;
    }
    }catch(...){flush();throw;}
    flush();
    return last;
}
}
void stopLayers(){stopping=true;}
void resetLayers(){
    stopping=false;immediate=false;
    std::lock_guard lock(promptLock);latestText.clear();
}
void layerWindow(HWND hwnd){launcher=hwnd;}
bool layerViewer(DWORD pid){return pid&&viewerPid==pid;}
void interruptLayer(){stopping=true;immediate=true;}
void updateLayerText(const Text& json){
    if(json.size()>210000)return;
    std::lock_guard lock(promptLock);latestText=json;
}
bool viewLayer(const fs::path& file){
    return viewer.show(file);
}
Text samplingOptions(){
    if(!running())throw Text(L"ComfyUI 실행 중에 샘플링 목록을 갱신할 수 있습니다.");
    winrt::init_apartment();
    struct Guard{~Guard(){winrt::clear_factory_cache();winrt::uninit_apartment();}} guard;
    try{
        auto inputs=Client{}.request(L"/object_info/KSampler").GetNamedObject(L"KSampler")
            .GetNamedObject(L"input").GetNamedObject(L"required");
        JsonObject result;
        for(auto key:{L"sampler_name",L"scheduler"}){
            auto spec=inputs.GetNamedArray(key);
            auto options=spec.GetAt(0).ValueType()==JsonValueType::Array
                ?spec.GetArrayAt(0):spec.GetObjectAt(1).GetNamedArray(L"options");
            if(!options.Size())throw Text(L"샘플링 목록이 비어 있습니다.");
            result.SetNamedValue(key,options);
        }
        try{
            auto spec=Client{}.request(L"/object_info/LoraLoader").GetNamedObject(L"LoraLoader")
                .GetNamedObject(L"input").GetNamedObject(L"required").GetNamedArray(L"lora_name");
            result.SetNamedValue(L"loras",spec.GetAt(0).ValueType()==JsonValueType::Array
                ?spec.GetArrayAt(0):spec.GetObjectAt(1).GetNamedArray(L"options"));
        }catch(...){}
        return result.Stringify().c_str();
    }catch(const winrt::hresult_error&){throw Text(L"KSampler 목록을 읽지 못했습니다.");}
}
Text generationModels(){
    Text result;
    auto append=[&](const Text& name){
        if(name.empty()||name.find_first_of(L"\r\n")!=Text::npos)return;
        if(!result.empty())result+=L"\n";
        result+=name;
    };
    if(running()){
        winrt::init_apartment();
        struct Guard{~Guard(){winrt::clear_factory_cache();winrt::uninit_apartment();}} guard;
        try{
            auto input=Client{}.request(L"/object_info/CheckpointLoaderSimple")
                .GetNamedObject(L"CheckpointLoaderSimple").GetNamedObject(L"input")
                .GetNamedObject(L"required").GetNamedArray(L"ckpt_name");
            auto names=input.GetAt(0).ValueType()==JsonValueType::Array
                ?input.GetArrayAt(0):input.GetObjectAt(1).GetNamedArray(L"options");
            for(auto item:names)append(item.GetString().c_str());
            return result;
        }catch(const winrt::hresult_error&){throw Text(L"ComfyUI 체크포인트 목록을 읽지 못했습니다.");}
    }
    // Use ComfyUI's own file discovery without loading a checkpoint or starting a server.
    auto status=torchAdapter(LR"py(
import sys, os
root='/home/fw3/ComfyUI'
sys.path.insert(0,root)
import folder_paths
config=os.path.join(root,'extra_model_paths.yaml')
if os.path.isfile(config):
    from utils.extra_config import load_extra_path_config
    load_extra_path_config(config)
for name in folder_paths.get_filename_list('checkpoints'):
    if '\n' not in name and '\r' not in name: print('ckpt',name)
)py",L"list",[&](const std::string& line){
        if(line.starts_with("ckpt "))append(winrt::to_hstring(line.substr(5)).c_str());
    });
    if(status)throw Text(L"ComfyUI 체크포인트 폴더를 읽지 못했습니다.");
    return result;
}
Text generateLayers(const Text& settings,const Progress& report,bool view){
    winrt::init_apartment();
    // This worker may own the last apartment. Release cached JSON factories before COM unloads.
    struct Guard{~Guard(){winrt::clear_factory_cache();winrt::uninit_apartment();}} guard;
    try{
        auto parsed=JsonObject::Parse(settings);
        if(parsed.GetNamedString(L"format",L"")==L"FW3.Generation.1")parsed=parsed.GetNamedObject(L"recipe");
        return work(parsed,report,view);
    }
    catch(const winrt::hresult_error&){throw Text(L"생성 설정 JSON 또는 ComfyUI 응답 형식이 올바르지 않습니다.");}
}
