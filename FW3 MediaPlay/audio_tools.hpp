#pragma once
#include <algorithm>
#include <windows.h>
#include <atomic>
#include <array>
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <memory>
#include <functional>
#include <optional>
#include <thread>
#include <vector>

namespace fw3::media {
constexpr UINT audio_done = WM_APP + 70;
constexpr UINT recording_done = WM_APP + 71;

enum AudioAction : UINT {
    audioMenu = 700, graphSeek, library, lastLibrary, shuffleList, replayGain, eqFlat, eqBass, eqVoice, eqTreble,
    panel, spectrum, waveform, zoom, zoomReset, audition, selectAll, copyAudio, pasteAudio,
    cropAudio, deleteAudio, silence, fadeIn, fadeOut, amplify, attenuate, normalize, denoise,
    reverseAudio, mixAudio, undoAudio, redoAudio, exportAudio, saveGraph,
    preciseRange, cutAudio, insertSilence, adjustAudio, tracksView, addLayer, editLayer,
    zoomIn, zoomOut, exportVideo, addClip, cloneClip, splitClip, removeClip, moveLayer, muteLayer, soloLayer, removeLayer, cloneLayer, saveSession, loadSession, newMix, previewMix, renderMix, scanLayer,
    recordMic, recordSystem, stopRecord, trackContext, exportTrack, toggleTrack, trackMore, exportOptions, trimEdge, trimBefore, trimAfter, closeGaps, closeGap, rippleDelete, reverseClip, quickFade, clearFades, fitSelection, splitAcross, trimRange, visualEdit, addTitle, foldTrack, raiseTrack, lowerTrack
};

struct AudioCache {
    HANDLE file{INVALID_HANDLE_VALUE};
    const float* data{};
    long long frames{};
    AudioCache();
    ~AudioCache();
    bool append(const float* samples, DWORD count);
    bool map();
};
struct Picture {
    int width{}, height{};
    double fps{},duration{};
    explicit operator bool() const { return width>0 && height>0; }
};
struct Visual {
    int alpha=100,scale=100,x=0,y=0,angle=0,filter=0,brightness=0,contrast=100,saturation=100;
    int enter=0,exit=0,ms=500,shape=0,color=1,sx=50,sy=82,sw=60,sh=13,opacity=80;
    int tx=50,ty=82,size=6,ink=0;
    std::wstring text;
    bool operator==(const Visual&) const = default;
    static constexpr int bounds[][2]={{0,100},{1,400},{-100,100},{-100,100},{-180,180},{0,8},{-100,100},{0,200},{0,200},
        {0,6},{0,6},{10,30000},{0,4},{0,7},{0,100},{0,100},{1,100},{1,100},{0,100},{0,100},{0,100},{1,40},{0,7}};
    auto fields(){return std::array{&alpha,&scale,&x,&y,&angle,&filter,&brightness,&contrast,&saturation,&enter,&exit,&ms,
        &shape,&color,&sx,&sy,&sw,&sh,&opacity,&tx,&ty,&size,&ink};}
};
struct Layer {
    Visual visual;
    Picture picture;
    unsigned track{};
    std::shared_ptr<AudioCache> pcm;
    std::filesystem::path file;
    int stream{};
    double duration{}, offset{}, in{}, out{}, gain{}, balance{}, tempo{1}, pitch{}, fadeInSec{}, fadeOutSec{};
    double bass{}, treble{}, echo{}, compressor{};
    bool mute{}, solo{}, noise{}, reverse{}, disabled{};
    std::shared_ptr<const std::vector<float>> peaks;
    bool titleOnly{},folded{};
    bool empty() const { return !titleOnly&&file.empty(); }
    unsigned streams() const { return titleOnly?4u:(picture?1u:0u)|(pcm?2u:0u); }
    double length() const { return (out-in)/tempo; }
};

struct EncodeState {
    std::atomic<int> progress{-1},device{-1};
    std::atomic<bool> cancel{},gpuFrames{};
};
struct Encoding {
    bool fast{},copy{},zeroCopy{};
    int codec{},device{3},shortEdge{},fps{},quality{1},audio{256};
    std::shared_ptr<EncodeState> state;
    Picture output(Picture p)const{
        double scale=shortEdge?double(shortEdge)/std::min(p.width,p.height):1.;
        auto even=[&](int n){return std::max(2,2*int(std::lround(n*scale/2)));};
        return {even(p.width),even(p.height),fps?double(fps):p.fps,p.duration};
    }
    std::wstring options()const;
};
struct AudioJob {
    AudioAction action{};
    std::filesystem::path input, output, extra;
    int stream{}, rate{48000}, extraStream{};
    double begin{}, end{}, duration{}, extraBegin{}, extraEnd{};
    bool replace{},singleTrack{};
    int destination{-1};
    std::vector<Layer> layers;
    Encoding encoding;
};

struct AudioResult {
    AudioJob job;
    std::vector<DWORD> pixels;
    std::wstring error;
    double peak{};
};

inline const Layer* direct_video(const std::vector<Layer>& clips){
    const Layer* video=nullptr;
    double duration=0;
    for(const auto& c:clips){
        if(c.disabled||c.empty())continue;
        duration=std::max(duration,c.offset+c.length());
        if(!c.picture)continue;
        if(video||c.titleOnly||c.visual!=Visual{}||c.tempo!=1||c.reverse||c.offset!=0||c.in!=0||
           std::abs(c.out-c.picture.duration)>.001)return nullptr;
        video=&c;
    }
    return video&&duration-video->length()<=.001?video:nullptr;
}

constexpr int graphWidth = 2048, graphHeight = 512;
std::vector<double> frame_times(const std::wstring&,double,const std::function<bool()>&);
std::vector<DWORD> timeline_frame(const std::wstring& file,double time,int w,int h,int count,long long stepUs,bool preview,const std::function<bool()>& cancelled);
AudioResult run_audio(const AudioJob& job, const std::function<bool()>& cancelled);
bool save_graph(const std::filesystem::path& file, const std::vector<DWORD>& pixels);

class AudioWorker {
public:
    ~AudioWorker();
    void start(HWND owner, AudioJob job);
    void cancel();
    std::optional<AudioResult> take(WPARAM id);
private:
    std::atomic<WPARAM> generation_{};
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::optional<AudioJob> pending_;
    std::optional<AudioResult> ready_;
    std::jthread worker_;
};

constexpr UINT mixDone=WM_APP+72;
using Clips=std::vector<Layer>;
// A row without media represents one empty track. Keep it in the same
// snapshot as the clips so undo, redo and session restore preserve layout.
inline void order_tracks(Clips& clips){
    // Keep clip indices stable for selection and undo. Only the track numbers change.
    std::array<bool,8> used{},audio{};
    std::array<unsigned,8> order{};
    Picture canvas{1920,1080,30,0};
    bool found=false;
    for(const auto& c:clips){
        used.at(c.track)=true;
        if(c.pcm&&!c.picture)audio[c.track]=true;
        if(!found&&c.picture&&!c.titleOnly&&!c.disabled){canvas=c.picture;found=true;}
    }
    unsigned next=0;
    for(bool sound:{false,true})for(unsigned i=0;i<8;++i)
        if(used[i]&&audio[i]==sound)order[i]=next++;
    for(auto& c:clips){
        c.track=order[c.track];
        if(c.titleOnly)c.picture=canvas;
    }
}
inline bool append_media(Clips& clips,Layer source,int destination) {
    unsigned count=0;
    for(const auto& c:clips)count=std::max(count,c.track+1);
    const unsigned track=destination<0?count:unsigned(destination);
    if(track>count||track>=8)return false;
    const auto end=[&](unsigned id){
        double at=0;
        for(const auto& c:clips)if(c.track==id)at=std::max(at,c.offset+c.length());
        return at;
    };
    const auto first=[&](unsigned id)->const Layer*{
        for(const auto& c:clips)if(c.track==id)return &c;
        return nullptr;
    };
    const auto* target=first(track);
    const bool split=source.pcm&&source.picture;
    const bool audioFirst=split&&target&&target->pcm&&!target->picture;
    if(target&&!target->empty()&&target->titleOnly!=source.titleOnly)return false;
    if(!split&&target&&!target->empty()&&bool(target->picture)!=bool(source.picture))return false;
    unsigned partner=8;
    double at=end(track);
    if(split){
        // Reuse a neighbouring matching lane when appending a second movie.
        const unsigned adjacent=audioFirst?(track?track-1:8):track+1;
        const auto* other=first(adjacent);
        if(other&&(other->empty()||(target&&!target->empty()&&bool(other->picture)==audioFirst&&
                target->file==other->file&&std::abs(target->offset-other->offset)<.001)))
            partner=adjacent;
        if(partner==8)for(const auto& c:clips)if(c.empty()&&c.track!=track){partner=c.track;break;}
        if(partner==8)partner=std::max(count,track+1);
        if(partner>=8)return false;
        at=std::max(at,end(partner));
    }
    const auto vacant=std::count_if(clips.begin(),clips.end(),[&](const auto& c){
        return c.empty()&&(c.track==track||c.track==partner);
    });
    if(at>86400.||clips.size()-vacant+1+split>512)return false;
    const auto place=[&](Layer part,unsigned id){
        part.track=id;
        part.offset=at;
        if(const auto* row=first(id)){part.mute=row->mute;part.solo=row->solo;part.disabled=row->disabled;part.folded=row->folded;}
        std::erase_if(clips,[&](const auto& c){return c.empty()&&c.track==id;});
        clips.push_back(std::move(part));
    };
    if(split){
        auto video=source;
        video.peaks.reset();video.pcm.reset();
        if(video.picture.duration>0)video.out=video.duration=video.picture.duration;
        source.picture={};
        if(audioFirst){
            place(std::move(video),partner);
            place(std::move(source),track);
        }else{
            place(std::move(source),partner);
            place(std::move(video),track);
        }
    }else place(std::move(source),track);
    return true;
}
bool write_mix(HANDLE pipe,const Clips& clips,const std::function<bool()>& cancel);
// Timeline edges are in project seconds. Source in/out are always increasing,
// even on reversed clips. Extending an edge can recover trimmed source material.
inline bool trim_clip(Layer& clip,double start,double end){
    if(clip.empty()||start<0||start>86400||end-start<.005||clip.tempo<=0)return false;
    if(clip.titleOnly){
        // Generated graphics have no source frames before or after the cut.
        const auto span=(end-start)*clip.tempo;
        if(span>clip.duration+.000001)return false;
        clip.offset=start;clip.in=0;clip.out=std::min(span,clip.duration);
    }else{
        const double deltaIn=(start-clip.offset)*clip.tempo;
        const double deltaOut=(end-clip.offset-clip.length())*clip.tempo;
        const double in=clip.in+(clip.reverse?-deltaOut:deltaIn);
        const double out=clip.out+(clip.reverse?-deltaIn:deltaOut);
        if(in<-.000001||out>clip.duration+.000001||out<=in)return false;
        clip.in=std::max(0.,in);
        clip.out=std::min(clip.duration,out);
        clip.offset=start;
    }
    clip.fadeInSec=std::min(clip.fadeInSec,clip.length());
    clip.fadeOutSec=std::min(clip.fadeOutSec,std::max(0.,clip.length()-clip.fadeInSec));
    return true;
}

// Split all requested clips as one edit. Neither order nor track identity changes.
inline size_t split_at(Clips& clips,size_t selected,double at,bool across){
    const auto n=clips.size();
    auto eligible=[&](size_t i){
        const auto& c=clips[i];
        return (i==selected||across)&&!c.empty()&&at-c.offset>=.005&&c.offset+c.length()-at>=.005;
    };
    size_t total=0;
    for(size_t i=0;i<n;++i)if(eligible(i))++total;
    if(!total||n+total>512)return SIZE_MAX;
    clips.reserve(n+total);
    size_t next=selected;
    for(size_t i=0;i<n;++i)if(eligible(i)){
        auto& left=clips[i];
        auto right=left;
        const double delta=(at-left.offset)*left.tempo;
        if(left.reverse){right.out-=delta;left.in=right.out;}
        else{right.in+=delta;left.out=right.in;}
        right.offset=at;
        left.fadeOutSec=right.fadeInSec=0;
        left.visual.exit=right.visual.enter=0;
        left.fadeInSec=std::min(left.fadeInSec,left.length());
        right.fadeOutSec=std::min(right.fadeOutSec,right.length());
        if(i==selected)next=clips.size();
        clips.push_back(std::move(right));
    }
    return next;
}

// Move each connected run together so intentional overlaps survive.
inline bool close_gaps(Clips& clips,unsigned track,double at=-1){
    std::vector<Layer*> order;
    for(auto& c:clips)if(!c.empty()&&c.track==track)order.push_back(&c);
    std::sort(order.begin(),order.end(),[](auto* a,auto* b){return a->offset<b->offset;});
    double covered=0,shift=0;
    for(auto* c:order){
        const double start=c->offset;
        if(start-covered>.000001&&(at<0||(at>=covered&&at<start)))shift+=start-covered;
        covered=std::max(covered,start+c->length());
        c->offset=std::max(0.,start-shift);
    }
    return shift>0;
}
double mix_duration(const Clips& clips);
inline const Layer* picture_at(const Clips& clips,double time) {
    const Layer* best=nullptr;
    for (const auto& c:clips)
        if (!c.disabled && c.picture && c.offset<=time && time<c.offset+c.length() && (!best || c.track<=best->track)) best=&c;
    return best;
}
inline double source_time(const Layer& c,double time) {
    const double delta=(time-c.offset)*c.tempo;
    return std::clamp(c.reverse ? c.out-delta : c.in+delta,c.in,c.out);
}
class LiveMix {
public:
    ~LiveMix();
    void update(const Clips& clips);
    void start(HWND owner,std::wstring device,bool cue=false,double from=-1,double to=-1);
    unsigned cycle() const {return cycle_.load();}
    void stop();
    void seek(double time);
    double position() const { return double(frame_.load())/48000.; }
    void speed(double value){speed_=std::clamp(value,.5,2.);}
    void volume(unsigned percent) { level_=percent/100.f; }
    bool active() const { return worker_.joinable() && !cue_; }
    WPARAM serial() const { return serial_; }
private:
    bool run(std::stop_token stop, const std::wstring& device);
    bool cue_{};
    long long loopIn_{},loopOut_{};
    std::atomic<unsigned> cycle_{};
    std::atomic<std::shared_ptr<const Clips>> clips_;
    std::atomic<long long> frame_{},target_{-1};
    std::atomic<float> level_{};
    std::atomic<double> speed_{1.};
    WPARAM serial_{};
    std::jthread worker_;
};

class Recorder {
public:
    void start(HWND owner, bool loopback, std::filesystem::path path);
    void stop() { worker_.request_stop(); }
    bool active() const { return worker_.joinable(); }
    std::filesystem::path finish();
private:
    std::filesystem::path result_;
    std::jthread worker_;
};
}
