#include "audio_tools.hpp"
#include "Fw3Data.hpp"
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace fw3::media {
AudioCache::AudioCache() {
    const auto root=data::directory(L"FW3 MediaPlay");
    if (root.empty()) return;
    const auto dir=root/L"Cache";
    std::filesystem::create_directories(dir);
    static std::atomic<unsigned> index{};
    const auto name=std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+
        L"-"+std::to_wstring(++index)+L".pcm";
    file=CreateFileW((dir/name).c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
}
AudioCache::~AudioCache() {
    if (data) UnmapViewOfFile(data);
    if (file!=INVALID_HANDLE_VALUE) CloseHandle(file);
}
bool AudioCache::append(const float* samples,DWORD count) {
    DWORD written{};
    if (!WriteFile(file,samples,count*4,&written,nullptr) || written!=count*4) return false;
    frames+=count/2;
    return true;
}
bool AudioCache::map() {
    const auto mapping=CreateFileMappingW(file,nullptr,PAGE_READONLY,0,0,nullptr);
    if (!mapping) return false;
    data=static_cast<const float*>(MapViewOfFile(mapping,FILE_MAP_READ,0,0,0));
    CloseHandle(mapping);
    return data!=nullptr;
}

double mix_duration(const Clips& clips) {
    double length=0;
    for (const auto& c:clips) length=std::max(length,c.offset+c.length());
    return length;
}

namespace {
constexpr int rate=48000;
using Frame=std::array<float,2>;
long long ticks(double t) { return std::llround(t*rate); }
float gain(double db) { return float(std::exp2(db/6.020599913)); }

struct Voice {
    Frame low{}, high{};
    std::vector<Frame> delay;
    size_t head{};
    float envelope{},amp{};
    long long next=-1;
    const AudioCache* source{};
    // Pitch-scaled grains use overlapping, phase-aligned windows when
    // the requested playback tempo differs from the pitch ratio.
    static constexpr int hop=960;
    long long grain=-1;
    double previous{},current{};
    Frame sample(const Layer& c,double pos) const {
        const auto first=ticks(c.in), last=std::min(ticks(c.out),c.pcm->frames)-1;
        if (last<first) return {};
        const double p=std::clamp(c.reverse?last-pos:first+pos,double(first),double(last));
        const auto frame=static_cast<long long>(p);
        const auto* a=c.pcm->data+frame*2;
        const auto* b=frame<last?a+2:a;
        const float t=float(p-frame);
        return {std::lerp(a[0],b[0],t),std::lerp(a[1],b[1],t)};
    }
    Frame stretch(const Layer& c,long long n,double pitch) {
        if (pitch==c.tempo) return sample(c,n*pitch);
        const auto k=n/hop;
        const int i=int(n%hop);
        if (grain!=k) {
            previous=grain>=0 && grain+1==k?current+hop*pitch:k*hop*c.tempo;
            current=k*hop*c.tempo;
            if (k>0) {
                double best=1e30;
                for (int shift=-144;shift<=144;shift+=2) {
                    double error=std::abs(shift)*1.e-7;
                    for (int s=0;s<240;s+=8) {
                        auto a=sample(c,previous+s*pitch),b=sample(c,k*hop*c.tempo+shift+s*pitch);
                        const float dl=a[0]-b[0],dr=a[1]-b[1];
                        error+=dl*dl+dr*dr;
                    }
                    if (error<best) { best=error; current=k*hop*c.tempo+shift; }
                }
            }
            grain=k;
        }
        auto a=sample(c,current+i*pitch);
        if (i>=240) return a;
        const auto b=sample(c,previous+i*pitch);
        for (int ch=0;ch<2;++ch) a[ch]=std::lerp(b[ch],a[ch],i/240.f);
        return a;
    }
    void render(const Layer& c,long long start,float* out,int frames) {
        const auto first=ticks(c.offset),length=ticks(c.length());
        const auto n=std::max(0LL,start-first);
        const auto skip=std::max(0LL,first-start);
        if (skip>=frames || n>=length || !c.pcm || !c.pcm->data) return;
        if (next!=n || source!=c.pcm.get()) {
            low=high={}; envelope=0; grain=-1; head=0;
            std::fill(delay.begin(),delay.end(),Frame{});
            source=c.pcm.get();
            amp=gain(c.gain);
        }
        if (c.echo && delay.empty()) delay.resize(8640);
        const float bass=gain(c.bass)-1,treble=gain(c.treble)-1,level=gain(c.gain);
        const float pan[]={float(1-std::max(0.,c.balance)/100),float(1+std::min(0.,c.balance)/100)};
        const double pitch=std::exp2(c.pitch/12.);
        const auto fi=ticks(c.fadeInSec),fo=ticks(c.fadeOutSec);
        const int count=int(std::min(length-n,frames-skip));
        for (int i=0;i<count;++i) {
            Frame v=stretch(c,n+i,pitch);
            for (int ch=0;ch<2;++ch) {
                float& x=v[ch];
                if (!std::isfinite(x)) x=0;
                low[ch]+=.0143f*(x-low[ch]);
                high[ch]+=.4076f*(x-high[ch]);
                x+=bass*low[ch]+treble*(x-high[ch]);
            }
            const float peak=std::max(std::abs(v[0]),std::abs(v[1]));
            envelope+=(peak-envelope)*(peak>envelope?.01f:.0003f);
            float scale=c.noise?std::clamp((envelope-.001f)*250.f,0.f,1.f):1.f;
            if (c.compressor>1 && envelope>.125f) scale*=std::pow(envelope*8,float(1/c.compressor-1));
            amp+=(level-amp)*.01f;
            float fade=amp;
            if (n+i<fi) fade*=float(n+i)/fi;
            if (length-n-i<fo) fade*=float(length-n-i)/fo;
            for (int ch=0;ch<2;++ch) {
                float x=v[ch]*scale;
                if (!delay.empty()) {
                    const auto old=delay[head][ch];
                    delay[head][ch]=x;
                    x+=old*float(c.echo*.01);
                }
                out[2*(skip+i)+ch]+=x*pan[ch]*fade;
            }
            if (!delay.empty() && ++head==delay.size()) head=0;
        }
        next=n+count;
    }
};

struct Mixer {
    std::vector<Voice> voices;
    float limit=1;
    void render(const Clips& clips,long long begin,float* out,int frames,float volume) {
        std::fill_n(out,frames*2,0.f);
        voices.resize(clips.size());
        const bool solo=std::any_of(clips.begin(),clips.end(),[](auto& c){return !c.disabled&&c.solo;});
        for (size_t i=0;i<clips.size();++i) {
            const auto& c=clips[i];
            if (!c.disabled && !c.mute && (!solo || c.solo)) voices[i].render(c,begin,out,frames);
        }
        for (int i=0;i<frames*2;i+=2) {
            const float peak=std::max(std::abs(out[i]),std::abs(out[i+1]));
            limit=std::min(limit+.0002f,.97f/std::max(.97f,peak));
            out[i]*=limit*volume;
            out[i+1]*=limit*volume;
        }
    }
};
}

bool write_mix(HANDLE pipe,const Clips& clips,const std::function<bool()>& cancel) {
    Mixer mixer;
    std::array<float,8192> block;
    const auto end=ticks(mix_duration(clips));
    for (long long pos=0;pos<end;pos+=4096) {
        if (cancel()) return false;
        const int n=int(std::min(4096LL,end-pos));
        mixer.render(clips,pos,block.data(),n,1);
        DWORD written{};
        if (!WriteFile(pipe,block.data(),n*8,&written,nullptr) || written!=DWORD(n*8)) return false;
    }
    return true;
}

LiveMix::~LiveMix() { stop(); }
void LiveMix::stop() {
    ++serial_;
    if (worker_.joinable()) { worker_.request_stop(); worker_.join(); }
    cue_=false;
    target_=-1;
}
void LiveMix::seek(double time) {
    if(cue_)stop();
    const auto pos=ticks(std::max(0.,time));
    frame_=pos;
    if (active()) target_=pos;
}
void LiveMix::update(const Clips& clips) {
    clips_.store(std::make_shared<const Clips>(clips));
}
void LiveMix::start(HWND owner,std::wstring device,bool cue,double from,double to) {
    stop();
    const auto duration=mix_duration(*clips_.load());
    if(duration<=0 || (cue&&position()>=duration))return;
    cue_=cue;
    loopIn_=ticks(std::clamp(from,0.,duration));
    loopOut_=ticks(std::clamp(to,0.,duration));
    if(!cue&&(from>=0||to>=0))frame_=loopIn_;
    if(cue||loopOut_-loopIn_<rate/200)loopOut_=0;
    if(position()>=duration)frame_=0;
    worker_=std::jthread([this,owner,id=serial_,device=std::move(device)](std::stop_token stop) {
        const auto com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        bool ok=false;
        try { ok=run(stop,device); } catch (...) {}
        if (SUCCEEDED(com)) CoUninitialize();
        if (!stop.stop_requested()) PostMessageW(owner,mixDone,id,ok);
    });
}
bool LiveMix::run(std::stop_token stop,const std::wstring& endpoint) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IMMDeviceEnumerator> devices;
    ComPtr<IMMDevice> device;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioRenderClient> output;
    WAVEFORMATEX fmt{WAVE_FORMAT_IEEE_FLOAT,2,rate,rate*8,8,32,0};
    std::unique_ptr<void,decltype(&CloseHandle)> event(CreateEventW(nullptr,FALSE,FALSE,nullptr),CloseHandle);
    const DWORD flags=AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM|AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY|AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
    UINT capacity{};
    if (!event || FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&devices))) ||
        FAILED(endpoint.empty()?devices->GetDefaultAudioEndpoint(eRender,eMultimedia,&device):devices->GetDevice(endpoint.c_str(),&device)) ||
        FAILED(device->Activate(__uuidof(IAudioClient),CLSCTX_INPROC_SERVER,nullptr,&client)) ||
        FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED,flags,300000,0,&fmt,nullptr)) ||
        FAILED(client->SetEventHandle(event.get())) || FAILED(client->GetBufferSize(&capacity)) ||
        FAILED(client->GetService(IID_PPV_ARGS(&output)))) return false;
    Mixer mixer;
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_HIGHEST);
    // WASAPI counts output samples. Keep the UI and video in project time.
    double speed=cue_?1.:speed_.load();
    auto outputTick=[&](long long t){return std::llround(t/speed);};
    auto projectTick=[&](long long t){return std::llround(t*speed);};
    auto pos=outputTick(frame_.load());
    const auto cueEnd=pos+rate/5;
    bool repeat=loopOut_>loopIn_;
    long long lastCycle=0;
    bool started=false;
    std::shared_ptr<const Clips> source;
    Clips scaled;
    while (!stop.stop_requested()) {
        const auto current=clips_.load();
        const auto target=target_.exchange(-1);
        const double nextSpeed=cue_?1.:speed_.load();
        if(nextSpeed!=speed){
            speed=nextSpeed;
            pos=outputTick(frame_.load());
            lastCycle=0;
            if(started){client->Stop();client->Reset();started=false;}
            mixer={};
            source.reset();
        }
        if(source!=current){
            source=current;
            if(speed!=1.){
                scaled=*source;
                for(auto& clip:scaled){
                    clip.offset/=speed;
                    clip.tempo*=speed;
                    clip.fadeInSec/=speed;
                    clip.fadeOutSec/=speed;
                }
            }
        }
        const auto& clips=speed==1.?*source:scaled;
        const auto loopIn=outputTick(loopIn_),loopOut=outputTick(loopOut_);
        const auto period=loopOut-loopIn;
        auto end=ticks(mix_duration(clips));
        if(cue_)end=std::min(end,cueEnd);
        if (target>=0) {
            pos=outputTick(target);
            repeat=false;
            if (started) { client->Stop(); client->Reset(); started=false; }
            mixer={};
        }
        UINT padding{};
        if (FAILED(client->GetCurrentPadding(&padding))) return false;
        if(repeat&&end<loopOut){pos=loopIn+(pos-loopIn)%period;repeat=false;}
        if(repeat){
            const auto elapsed=std::max(0LL,pos-padding-loopIn);
            frame_=projectTick(loopIn+elapsed%period);
            if(elapsed/period!=lastCycle){lastCycle=elapsed/period;++cycle_;}
            const UINT available=capacity-padding;
            if(available){
                BYTE* data{};
                if(FAILED(output->GetBuffer(available,&data)))return false;
                for(UINT used=0;used<available;){
                    const auto at=loopIn+(pos-loopIn)%period;
                    const UINT n=UINT(std::min<long long>(available-used,loopOut-at));
                    if(at==loopIn&&pos!=loopIn)mixer={};
                    mixer.render(clips,at,reinterpret_cast<float*>(data)+2*used,int(n),level_.load());
                    used+=n;
                    pos+=n;
                }
                if(FAILED(output->ReleaseBuffer(available,0)))return false;
            }
        }else{
            if(!cue_)frame_=projectTick(std::max(0LL,pos-padding));
            if(pos>=end&&!padding)break;
        }
        if (!repeat && pos<end && padding<capacity) {
            const UINT n=UINT(std::min<long long>(capacity-padding,end-pos));
            BYTE* data{};
            if (FAILED(output->GetBuffer(n,&data))) return false;
            mixer.render(clips,pos,reinterpret_cast<float*>(data),int(n),level_.load());
            if(cue_){
                auto* samples=reinterpret_cast<float*>(data);
                for(UINT i=0;i<n;i++){
                    const float envelope=std::clamp(std::min(pos+i-frame_.load()+1,end-pos-i)/144.f,0.f,1.f);
                    samples[i*2]*=envelope;
                    samples[i*2+1]*=envelope;
                }
            }
            if (FAILED(output->ReleaseBuffer(n,0))) return false;
            pos+=n;
        }
        if (!started && FAILED(client->Start())) return false;
        started=true;
        WaitForSingleObject(event.get(),15);
    }
    client->Stop();
    return true;
}
}
