#include "Fw3Data.hpp"
#include <iomanip>
#include <cctype>
#include <cstdio>
#include <sstream>
#include "audio_tools.hpp"
#include "composition.hpp"
#include "mpv_runtime.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <fstream>
#include <memory>
#include <numbers>
#include <utility>
#include <wincodec.h>
#include <wrl/client.h>

namespace fw3::media {
namespace fs = std::filesystem;

std::wstring Encoding::options()const{
    constexpr const wchar_t* names[][3]={{L"h264_nvenc",L"hevc_nvenc",L"av1_nvenc"},
        {L"h264_qsv",L"hevc_qsv",L"av1_qsv"},{L"libx264",L"libx265",L"libaom-av1"}};
    constexpr int levels[]={15,18,23,28};
    const auto q=std::to_wstring(levels[quality]);
    std::wstring args=L"-c:v ";
    args+=names[device-1][codec];
    if(device==1)args+=std::wstring(fast?L" -preset p1":L" -preset p4")+L" -rc vbr -cq "+q+L" -b:v 0";
    else if(device==2)args+=std::wstring(fast?L" -preset veryfast":L" -preset medium")+L" -global_quality:v "+q;
    else if(codec==2)args+=std::wstring(fast?L" -cpu-used 8":L" -cpu-used 6")+L" -pix_fmt yuv420p -row-mt 1 -b:v 0 -crf "+q;
    else args+=std::wstring(fast?L" -preset ultrafast":L" -preset veryfast")+L" -pix_fmt yuv420p -crf "+q;
    if(codec==1)args+=L" -tag:v hvc1";
    return args;
}
namespace {
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;

DWORD color(float level) {
    constexpr DWORD ramp[] = {0x080c20,0x23134b,0x53218b,0xa83094,0xe34a54,0xff932e,0xffea73,0xfffdee};
    const float pos = std::clamp(level, 0.f, 1.f) * 7;
    const int i = std::min(6, static_cast<int>(pos));
    DWORD rgb = 0;
    for (int shift : {0,8,16}) {
        const auto a = (ramp[i] >> shift) & 255;
        const auto b = (ramp[i+1] >> shift) & 255;
        rgb |= static_cast<DWORD>(std::lerp(float(a), float(b), pos - i)) << shift;
    }
    return rgb;
}

// Keep only the peak energy for each time/frequency cell, even for multi-hour files.
class Analyzer {
    static constexpr int n = graphHeight * 2;
    using Complex = std::complex<float>;
    std::array<Complex, n / 2> twiddle_{};
    std::array<float, n> window_{}, block_{};
    std::array<int, n> reversed_{};
    std::array<float, graphWidth> peaks_{};
    std::vector<float> power_;
    std::shared_ptr<AudioCache> pcm_;
    bool scan_{},failed_{};
    std::vector<float> envelope_;
    long long stride_{128};
    int used_{};
    long long samples_{};
    double scale_;
public:
    explicit Analyzer(const AudioJob& job) : scale_(graphWidth / ((job.end - job.begin) * job.rate)) {
        scan_ = job.action == scanLayer;
        if (scan_) pcm_=std::make_shared<AudioCache>();
        if (job.action != spectrum) return;
        power_.resize(graphWidth * graphHeight);
        for (int i = 0; i < n; ++i) {
            const float phase = 2 * std::numbers::pi_v<float> * i / n;
            if (i < n / 2) twiddle_[i] = std::polar(1.f, -phase);
            window_[i] = 0.5f - 0.5f * std::cos(phase);
        }
        for (int i = 0; i < n; ++i) {
            int reverse = 0;
            for (int bit = 1; bit < n; bit <<= 1) reverse = reverse * 2 + ((i & bit) != 0);
            reversed_[i] = reverse;
        }
    }
    int column(long long sample) const {
        return static_cast<int>(std::clamp(double(sample) * scale_, 0., double(graphWidth - 1)));
    }
    void transform() {
        std::array<Complex, n> bins;
        for (int i = 0; i < n; ++i) bins[reversed_[i]] = block_[i] * window_[i];
        for (int size = 2; size <= n; size *= 2) {
            for (int base = 0; base < n; base += size) {
                for (int k = 0; k < size / 2; ++k) {
                    auto& even = bins[base+k];
                    auto& odd = bins[base+k+size/2];
                    const auto v = odd * twiddle_[k * (n / size)];
                    odd = even - v;
                    even += v;
                }
            }
        }
        const int last = column(samples_ - 1);
        for (int x = column(samples_ - used_); x <= last; ++x) {
            auto* row = power_.data() + x * graphHeight;
            for (int i = 0; i < graphHeight; ++i)
                row[i] = std::max(row[i], std::norm(bins[i]));
        }
        used_ = 0;
    }
    void feed(const float* input, size_t count) {
        if (scan_ && (failed_ || count%2 || !pcm_->append(input,DWORD(count)))) {
            failed_=true;
            return;
        }
        for (size_t i = 0; i < count; ++i) {
            const float value = std::isfinite(input[i]) ? input[i] : 0.f;
            if (scan_) {
                if (samples_%stride_==0) {
                    if (envelope_.size()==262144) {
                        for (size_t k=0;k<131072;++k)
                            envelope_[k]=std::max(envelope_[k*2],envelope_[k*2+1]);
                        envelope_.resize(131072);
                        stride_*=2;
                    }
                    envelope_.push_back(0);
                }
                ++i;
                envelope_.back()=std::max({envelope_.back(),std::abs(value),std::abs(input[i])});
                ++samples_;
                continue;
            }
            auto& peak = peaks_[column(samples_++)];
            peak = std::max(peak, std::abs(value));
            if (!power_.empty()) {
                block_[used_++] = value;
                if (used_ == n) transform();
            }
        }
    }
    bool finish(AudioResult& result) {
        if (!samples_) return false;
        if (scan_) {
            if (failed_ || !pcm_->map()) return false;
            Layer l;
            l.pcm=pcm_;
            l.file=result.job.input;
            l.stream=result.job.stream;
            l.out=l.duration=double(samples_)/result.job.rate;
            l.peaks=std::make_shared<const std::vector<float>>(std::move(envelope_));
            result.job.layers.push_back(std::move(l));
            return true;
        }
        if (used_) {
            std::fill(block_.begin()+used_, block_.end(), 0.f);
            transform();
        }
        result.peak = *std::max_element(peaks_.begin(), peaks_.end());
        result.pixels.resize(graphWidth * graphHeight);
        for (int x = 0; x < graphWidth; ++x) {
            for (int y = 0; y < graphHeight; ++y) {
                DWORD& pixel = result.pixels[(graphHeight-1-y)*graphWidth+x];
                if (power_.empty()) {
                    const float distance = std::abs(2.f * y / graphHeight - 1.f);
                    pixel = distance <= peaks_[x] ? 0x65ddbf : y == graphHeight/2 ? 0x355362 : 0x0d1b22;
                } else {
                    const float db = 10.f * std::log10(std::max(1e-15f, power_[x*graphHeight+y] / (n*n/16.f)));
                    pixel = color(1.f + db / 110.f);
                }
            }
        }
        return true;
    }
};

std::wstring seconds(double time) { return std::to_wstring(time); }

// Normalize the processing rate before pitch shifting. Split tempo changes
// into factors of at most two so the time stretcher keeps every sample block.
std::wstring process_layer(const Layer& l, int rate, bool stereo) {
    std::wstring fx = L"aresample=" + std::to_wstring(rate);
    if (stereo) fx += L",aformat=channel_layouts=stereo";
    if (l.noise) fx += L",afftdn";
    if (l.reverse) fx += L",areverse";
    double speed = l.tempo;
    if (l.pitch) {
        const auto shifted = std::llround(rate * std::exp2(l.pitch/12.));
        fx += L",asetrate=" + std::to_wstring(shifted) + L",aresample=" + std::to_wstring(rate);
        speed *= double(rate)/shifted;
    }
    while (speed < .5) { fx += L",atempo=0.5"; speed *= 2; }
    while (speed > 2) { fx += L",atempo=2"; speed /= 2; }
    if (speed != 1) fx += L",atempo=" + seconds(speed);
    if (l.bass) fx += L",bass=g=" + seconds(l.bass);
    if (l.treble) fx += L",treble=g=" + seconds(l.treble);
    if (l.compressor) fx += L",acompressor=threshold=0.125:ratio=" + seconds(l.compressor);
    if (l.echo) fx += L",aecho=0.85:0.8:180:" + seconds(l.echo/100);
    if (l.gain) fx += L",volume=" + seconds(l.gain) + L"dB";
    if (stereo && l.balance) {
        fx += L",pan=stereo|c0=" + seconds(1-std::max(l.balance,0.)/100) +
              L"*c0|c1=" + seconds(1+std::min(l.balance,0.)/100) + L"*c1";
    }
    const auto samples = std::to_wstring(std::llround(rate*l.length()));
    fx += L",apad=whole_len=" + samples + L",atrim=end_sample=" + samples + L",asetpts=N/SR/TB";
    if (l.fadeInSec) fx += L",afade=t=in:d=" + seconds(l.fadeInSec);
    if (l.fadeOutSec) fx += L",afade=t=out:st=" + seconds(l.length()-l.fadeOutSec) + L":d=" + seconds(l.fadeOutSec);
    return fx;
}

// Only the edit decisions go into the saved session. Rebuild waveforms
// from the original files when restoring to avoid stale cached samples.
bool save_session(const fs::path& path,const std::vector<Layer>& layers) {
    if(path.empty()||layers.empty()||layers.size()>512)return false;
    std::wostringstream out;
    out.imbue(std::locale::classic());
    out<<std::setprecision(17)<<6<<L' '<<layers.size()<<L'\n';
    for (const auto& l:layers) {
        out<<l.streams()<<L' '<<l.disabled<<L' '<<l.folded<<L' ';
        if(l.empty()){out<<l.track<<L'\n';continue;}
        out<<std::quoted(l.titleOnly?std::wstring{}:fs::absolute(l.file).wstring())<<L' '<<l.stream<<L' '<<l.offset<<L' '<<l.in<<L' '<<l.out
           <<L' '<<l.gain<<L' '<<l.balance<<L' '<<l.tempo<<L' '<<l.pitch<<L' '<<l.fadeInSec<<L' '<<l.fadeOutSec
           <<L' '<<l.bass<<L' '<<l.treble<<L' '<<l.echo<<L' '<<l.compressor
           <<L' '<<l.mute<<L' '<<l.solo<<L' '<<l.noise<<L' '<<l.reverse<<L' '<<l.track;
        auto v=l.visual;
        for(auto p:v.fields())out<<L' '<<*p;
        out<<L' '<<std::quoted(v.text)<<L'\n';
    }
    const auto text=out.str();
    if(!out.good()||text.size()>524288||!data::write_file_atomic(path,text.data(),DWORD(text.size()*sizeof(wchar_t))))return false;
    // Keep only a path for the original CLI shorthand, never a second project.
    data::write(L"FW3 MediaPlay",L"LastMixPath",path.c_str(),DWORD(path.native().size()*sizeof(wchar_t)));
    return true;
}

bool load_session(fs::path project,std::vector<Layer>& layers,const std::function<bool()>& cancelled) {
    if(project.empty()){
        wchar_t last[32768]{};
        DWORD bytes=sizeof(last)-sizeof(wchar_t);
        if(!data::read(L"FW3 MediaPlay",L"LastMixPath",last,bytes)||!bytes||bytes%2)return false;
        project=last;
    }
    std::ifstream file(project,std::ios::binary|std::ios::ate);
    const std::streamoff size=file.tellg();
    if(size<=0||size>1048576||size%2)return false;
    std::wstring text(size_t(size)/2,L'\0');
    if(!file.seekg(0).read(reinterpret_cast<char*>(text.data()),size))return false;
    std::wistringstream in(text);
    in.imbue(std::locale::classic());
    int version{}, count{};
    if (!(in>>version>>count) || (version<1 || version>6) || count<1 || count>(version==1?8:512)) return false;
    layers.clear();
    Clips sources;
    for (int i=0;i<count;++i) {
        Layer l;
        unsigned streams=3;
        if(version>=3){
            if(!(in>>streams)||streams>(version>=6?4u:3u))return false;
            if(version>=4&&!(in>>l.disabled))return false;
            if(version>=6&&!(in>>l.folded))return false;
            if(!streams){
                if(!(in>>l.track)||l.track>=8)return false;
                layers.push_back(l);
                continue;
            }
        }
        std::wstring path;
        if (!(in>>std::quoted(path)>>l.stream>>l.offset>>l.in>>l.out>>l.gain>>l.balance>>l.tempo>>l.pitch
              >>l.fadeInSec>>l.fadeOutSec>>l.bass>>l.treble>>l.echo>>l.compressor>>l.mute>>l.solo>>l.noise>>l.reverse))
            return false;
        if (version==1) l.track=unsigned(i);
        else if (!(in>>l.track) || l.track>=8) return false;
        if(version>=5){
            size_t k=0;
            for(auto p:l.visual.fields()){
                const auto& b=Visual::bounds[k++];
                if(!(in>>*p)||*p<b[0]||*p>b[1])return false;
            }
            if(!(in>>std::quoted(l.visual.text))||l.visual.text.size()>512)return false;
        }
        if (cancelled() || l.stream<0 || l.stream>=1000 || l.offset<0 || l.offset>86400 || l.in<0 ||
            l.out<=l.in || l.gain< -60 || l.gain>24 || std::abs(l.balance)>100 || l.tempo<.5 || l.tempo>2 ||
            std::abs(l.pitch)>12 || l.fadeInSec<0 || l.fadeOutSec<0 || l.fadeInSec+l.fadeOutSec>l.length()+1e-8 ||
            std::abs(l.bass)>12 || std::abs(l.treble)>12 || l.echo<0 || l.echo>80 ||
            l.compressor<0 || l.compressor>20 || (l.compressor>0 && l.compressor<1)) return false;
        if(streams==4){
            if(!path.empty()||l.out>86400||l.pcm)return false;
            l.titleOnly=true;l.duration=86400;
            l.picture={1920,1080,30,0};
            layers.push_back(std::move(l));
            continue;
        }
        l.file=path;
        if (!l.file.is_absolute() || !fs::is_regular_file(l.file)) return false;
        const auto found=std::find_if(sources.begin(),sources.end(),[&](const auto& t) {
            return t.file==l.file && t.stream==l.stream;
        });
        if (found!=sources.end()) {
            l.duration=found->duration;
            l.peaks=found->peaks;
            l.pcm=found->pcm;
            l.picture=found->picture;
        } else {
            AudioJob probe;
            probe.input=l.file;
            probe.action=scanLayer;
            probe.stream=l.stream;
            probe.end=1;
            auto result=run_audio(probe,cancelled);
            if (!result.error.empty()) return false;
            l.duration=result.job.layers.front().duration;
            l.peaks=result.job.layers.front().peaks;
            l.pcm=result.job.layers.front().pcm;
            l.picture=result.job.layers.front().picture;
            sources.push_back(l);
        }
        if(version>=3){
            if((l.streams()&streams)!=streams)return false;
            if(!(streams&1))l.picture={};
            if(!(streams&2)){
                l.pcm.reset();l.peaks.reset();
                if(l.picture.duration>0)l.duration=std::max(l.duration,l.picture.duration);
            }
        }
        if (l.out>l.duration+.001) return false;
        layers.push_back(std::move(l));
    }
    // Earlier sessions kept both streams on one clip. Preserve edit timing and
    // only migrate whole tracks when a second lane fits the project limits.
    if(version<3){
        unsigned next=0;
        for(const auto& c:layers)next=std::max(next,c.track+1);
        const unsigned original=next;
        for(unsigned track=0;track<original&&next<8;++track){
            Clips audio;
            for(auto& c:layers)if(c.track==track&&c.pcm&&c.picture){
                auto sound=c;
                sound.track=next;sound.picture={};
                audio.push_back(std::move(sound));
            }
            if(audio.empty()||layers.size()+audio.size()>512)continue;
            for(auto& c:layers)if(c.track==track&&c.pcm&&c.picture){
                c.pcm.reset();c.peaks.reset();c.mute=c.solo=false;
            }
            layers.insert(layers.end(),audio.begin(),audio.end());
            ++next;
        }
    }
    for(const auto& row:layers)if(row.empty()&&std::count_if(layers.begin(),layers.end(),
        [&](const auto& c){return c.track==row.track;})!=1)return false;
    order_tracks(layers);
    return true;
}

std::wstring filters(const AudioJob& job) {

    const auto start = seconds(job.begin), end = seconds(job.end);
    const auto src = L"[0:a:" + std::to_wstring(job.stream) + L"]";
    const auto trim = [](std::wstring from, std::wstring to) {
        return L"atrim=start=" + from + (to.empty() ? L"" : L":end=" + to) + L",asetpts=PTS-STARTPTS";
    };
    const auto part = trim(start,end);
    const auto other = L"[1:a:" + std::to_wstring(job.extraStream) + L"]";
    if (job.action == cropAudio || job.action == exportAudio) return src + part + L"[out]";
    if (job.action == mixAudio)
        return src + L"asetpts=PTS-STARTPTS[a];" + other + L"adelay=" +
            std::to_wstring(std::llround(job.begin*1000)) + L":all=1[b];[a][b]amix=inputs=2:duration=longest[out]";
    std::wstring graph, inputs;
    int count = 0;
    const auto add = [&](const std::wstring& expression) {
        const auto id = L"[s" + std::to_wstring(count++) + L"]";
        graph += expression + id + L";";
        inputs += id;
    };
    if (job.begin > 0) add(src + trim(L"0", start));
    const double fade = std::min(2., (job.end - job.begin) / 2);
    std::wstring effect;
    switch (job.action) {
    case pasteAudio: add(other + trim(seconds(job.extraBegin), seconds(job.extraEnd))); break;
    case cutAudio:
    case deleteAudio: break;
    case insertSilence:
        add(src + L"atrim=end_sample=1,asetpts=PTS-STARTPTS,volume=0,apad,atrim=duration="+seconds(job.extraEnd));
        break;
    case adjustAudio:
        if (job.layers.empty()) return {};
        effect=process_layer(job.layers.front(),job.rate,false);
        break;
    case silence: effect = L"volume=0"; break;
    case fadeIn: effect = L"afade=t=in:d=" + seconds(fade); break;
    case fadeOut: effect = L"afade=t=out:st=" + seconds(job.end-job.begin-fade) + L":d=" + seconds(fade); break;
    case amplify: effect = L"volume=3dB"; break;
    case attenuate: effect = L"volume=-3dB"; break;
    case denoise: effect = L"afftdn"; break;
    case normalize: effect = L"loudnorm=I=-16:TP=-1.5:LRA=11,aresample=" + std::to_wstring(job.rate); break;
    case reverseAudio: effect = L"areverse"; break;
    default: return {};
    }
    if (!effect.empty()) add(src + part + L"," + effect);
    const double tail = (job.action == pasteAudio || job.action == insertSilence) ? job.begin : job.end;
    if (tail < job.duration) add(src + trim(seconds(tail), L""));
    if (!count) return {};
    return graph + inputs + L"concat=n=" + std::to_wstring(count) + L":v=0:a=1[out]";
}

std::wstring quoted_path(const fs::path& path) {
    const auto full = fs::absolute(path).wstring();
    if (full.find(L'"') != full.npos) throw std::invalid_argument("path");
    return L"\"" + full + L"\"";
}

Picture read_picture(const std::string& info) {
    Picture p;
    const auto duration=info.find("Duration: ");
    int h{},m{};
    double s{};
    if (duration!=info.npos && sscanf_s(info.c_str()+duration,"Duration: %d:%d:%lf",&h,&m,&s)==3)
        p.duration=h*3600.+m*60.+s;
    const auto output=info.rfind("Output #0, null,");
    const auto pos=info.find(": Video: ",output);
    if (pos==info.npos) return {};
    const auto row=info.substr(pos,info.find('\n',pos)-pos);
    for (size_t i=0;i<row.size();++i) {
        if (row[i]!=' ' || i+1==row.size() || !std::isdigit(static_cast<unsigned char>(row[i+1]))) continue;
        int w{},height{};
        if (sscanf_s(row.c_str()+i," %dx%d",&w,&height)==2 && w>0 && height>0 && w<=32768 && height<=32768) {
            p.width=w; p.height=height;
        }
    }
    auto fps=row.find(" fps");
    if (fps==row.npos) fps=row.find(" tbr");
    if (fps!=row.npos) p.fps=std::atof(row.c_str()+row.rfind(' ',fps-1)+1);
    if (!(p.fps>0 && p.fps<=240)) p.fps=30;
    if (info.find("rotation of -90.00")!=info.npos || info.find("rotation of 90.00")!=info.npos)
        std::swap(p.width,p.height);
    return p;
}

// Resolve visibility once per boundary. Adjacent spans from the same clip
// stay together even when another track starts underneath them.
std::wstring video_args(const Clips& clips,bool sound,const Encoding& encoding) {
    const auto first=std::find_if(clips.begin(),clips.end(),[](const auto& c){return bool(c.picture);});
    if (first==clips.end()) return {};
    const auto pic=encoding.output(first->picture);
    const auto w=std::to_wstring((pic.width+1)&~1),h=std::to_wstring((pic.height+1)&~1);
    const auto fps=seconds(pic.fps);
    std::vector<double> points{0,mix_duration(clips)};
    for (const auto& c:clips) if (c.picture) {
        points.push_back(c.offset);
        points.push_back(c.offset+c.length());
    }
    std::sort(points.begin(),points.end());
    struct Span { const Layer* clip; double from,to; };
    std::vector<Span> spans;
    for (size_t i=1;i<points.size();++i) {
        double a=points[i-1],b=points[i];
        if (b<=a) continue;
        const auto* c=picture_at(clips,(a+b)/2);
        if (!spans.empty() && spans.back().clip==c) spans.back().to=b;
        else spans.push_back({c,a,b});
    }
    std::wstring inputs,graph,pads;
    int input=sound?0:-1,n=0;
    for (auto [c,a,b]:spans) {
        const auto frames=std::llround(b*pic.fps)-std::llround(a*pic.fps);
        if (frames<1) continue;
        if (c) {
            const double start=source_time(*c,c->reverse?b:a);
            inputs+=L" -threads 2 -ss "+seconds(start)+L" -t "+seconds((b-a)*c->tempo)+
                    L" -protocol_whitelist file,pipe -i "+quoted_path(c->file);
            graph+=L"["+std::to_wstring(++input)+L":V:0]"+(c->reverse?L"reverse,":L"")+
                L"setpts=(PTS-STARTPTS)/"+seconds(c->tempo)+L",scale="+w+L":"+h+
                L":force_original_aspect_ratio=decrease:force_divisible_by=2,pad="+w+L":"+h+
                L":(ow-iw)/2:(oh-ih)/2,fps="+fps+L":round=up,tpad=stop=-1:stop_mode=clone,";
        } else graph+=L"color=black:s="+w+L"x"+h+L":r="+fps+L",";
        const auto label=L"[v"+std::to_wstring(n++)+L"]";
        graph+=L"trim=end_frame="+std::to_wstring(frames)+L",setpts=PTS-STARTPTS,setsar=1,format=yuv420p"+label+L";";
        pads+=label;
    }
    if (!n) return {};
    return inputs+L" -filter_complex \""+graph+pads+L"concat=n="+std::to_wstring(n)+
           L":v=1:a=0[vout]\" -map \"[vout]\" "+(sound?L"-map 0:a:0 ":L"-an ")+encoding.options();
}

bool execute(const std::wstring& tool, std::wstring args, Analyzer* analyzer, const std::function<bool()>& cancelled, const Clips* mix=nullptr, std::string* info=nullptr, std::vector<DWORD>* image=nullptr, EncodeState* state=nullptr,double duration=0) {
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    HANDLE read{}, write{};
    if (!CreatePipe(&read, &write, &security, 1024*1024)) return false;
    Handle input(read, CloseHandle), output(write, CloseHandle);
    if (!SetHandleInformation(mix?write:read, HANDLE_FLAG_INHERIT, 0)) return false;
    Handle sink(CreateFileW(L"NUL", GENERIC_WRITE|GENERIC_READ, FILE_SHARE_READ|FILE_SHARE_WRITE,
                            &security, OPEN_EXISTING, 0, nullptr), CloseHandle);
    STARTUPINFOW start{};
    start.cb = sizeof(start);
    start.dwFlags = STARTF_USESTDHANDLES;
    HANDLE reportRead{},reportWrite{};
    if(state&&(!CreatePipe(&reportRead,&reportWrite,&security,65536)))return false;
    Handle progressIn(reportRead,CloseHandle),progressOut(reportWrite,CloseHandle);
    if(state){
        if(!SetHandleInformation(reportRead,HANDLE_FLAG_INHERIT,0))return false;
        args=L"-progress pipe:1 -nostats "+args;
    }
    start.hStdOutput = state?reportWrite:mix?sink.get():write;
    start.hStdInput = mix?read:sink.get();
    start.hStdError = info?write:sink.get();
    PROCESS_INFORMATION pi{};
    auto line = quoted_path(tool) + L" -nostdin -hide_banner -loglevel error -n -threads 2 " + args;
    if (!CreateProcessW(tool.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW|BELOW_NORMAL_PRIORITY_CLASS,
                        nullptr, nullptr, &start, &pi)) return false;
    CloseHandle(pi.hThread);
    Handle process(pi.hProcess, CloseHandle);
    progressOut.reset();
    std::jthread reporter;
    if(state)reporter=std::jthread([&](std::stop_token stop){
        std::string lineBuffer;
        while(!stop.stop_requested()&&WaitForSingleObject(process.get(),100)==WAIT_TIMEOUT){
            if(cancelled()){TerminateProcess(process.get(),ERROR_CANCELLED);break;}
            DWORD available{},count{};
            char chunk[4096];
            if(!PeekNamedPipe(reportRead,nullptr,0,nullptr,&available,nullptr)||!available)continue;
            if(!ReadFile(reportRead,chunk,std::min<DWORD>(available,sizeof(chunk)),&count,nullptr))break;
            lineBuffer.append(chunk,count);
            auto end=lineBuffer.rfind('\n');
            if(end==std::string::npos)continue;
            auto pos=lineBuffer.rfind("out_time_us=",end);
            if(pos!=std::string::npos&&duration>0){
                const double us=std::strtod(lineBuffer.c_str()+pos+12,nullptr);
                state->progress=int(std::clamp(us/(duration*10000.),0.,99.));
            }
            lineBuffer.erase(0,end+1);
        }
    });
    if (mix) {
        input.reset();
        const bool complete=write_mix(write,*mix,cancelled);
        output.reset();
        if (!complete) TerminateProcess(process.get(),ERROR_CANCELLED);
        WaitForSingleObject(process.get(),INFINITE);
        DWORD code{};
        return complete && GetExitCodeProcess(process.get(),&code) && code==0;
    }
    output.reset();
    std::array<float, 16384> buffer;
    size_t received=0;
    while (!cancelled()) {
        DWORD bytes{};
        if (!PeekNamedPipe(read, nullptr, 0, nullptr, &bytes, nullptr)) break;
        if (!bytes) {
            if(WaitForSingleObject(process.get(), image?1:4)==WAIT_OBJECT_0){
                if(!PeekNamedPipe(read,nullptr,0,nullptr,&bytes,nullptr)||!bytes)break;
            }
            continue;
        }
        if (!ReadFile(read, buffer.data(), sizeof(buffer), &bytes, nullptr) || !bytes) break;
        if (image) {
            if(received+bytes>image->size()*sizeof(DWORD)){
                TerminateProcess(process.get(),ERROR_INVALID_DATA);
                return false;
            }
            memcpy(reinterpret_cast<BYTE*>(image->data())+received,buffer.data(),bytes);
            received+=bytes;
        }
        if (info && info->size()<262144) info->append(reinterpret_cast<char*>(buffer.data()),bytes);
        if (analyzer) analyzer->feed(buffer.data(), bytes / sizeof(float));
    }
    if (cancelled()) TerminateProcess(process.get(), ERROR_CANCELLED);
    input.reset();
    WaitForSingleObject(process.get(), INFINITE);
    DWORD status{};
    if(image&&received!=image->size()*sizeof(DWORD))return false;
    return GetExitCodeProcess(process.get(), &status) && status == 0 && !cancelled();
}
}

std::vector<double> frame_times(const std::wstring& file,double start,const std::function<bool()>& cancelled){
    // Copy packet timestamps around the visible interval. No video decode.
    thread_local std::wstring tool;
    thread_local Handle lock(nullptr,CloseHandle);
    if(!lock)lock.reset(prepare_audio_tool(tool));
    if(!lock||cancelled())return {};
    std::string info;
    auto args=L"-ss "+seconds(std::max(0.,start-1))+L" -copyts -start_at_zero -protocol_whitelist file,pipe -i "+
        quoted_path(file)+L" -map 0:V:0 -to "+seconds(start+9)+L" -c copy -copyinkf -f framecrc pipe:1";
    if(!execute(tool,args,nullptr,cancelled,nullptr,&info))return {};
    std::istringstream stream(info);
    std::string line;
    std::vector<double> times;
    int num=0,den=0;
    while(std::getline(stream,line)){
        if(line.starts_with("#tb 0: ")){sscanf_s(line.c_str(),"#tb 0: %d/%d",&num,&den);continue;}
        long long dts{},pts{};
        if(num>0&&den>0&&sscanf_s(line.c_str(),"0, %lld, %lld,",&dts,&pts)==2){
            double t=double(pts)*num/den;
            if(t>=start-1&&t<=start+9)times.push_back(t);
        }
    }
    std::sort(times.begin(),times.end());
    times.erase(std::unique(times.begin(),times.end()),times.end());
    return times;
}

std::vector<DWORD> timeline_frame(const std::wstring& file,double time,int w,int h,int count,long long stepUs,bool preview,const std::function<bool()>& cancelled){
    thread_local std::wstring tool;
    thread_local Handle lock(nullptr,CloseHandle);
    if(!lock)lock.reset(prepare_audio_tool(tool));
    if(!lock||cancelled()||w<=0||h<=0||w>512||h>512)return {};
    if(count<1||count>24||(count>1&&stepUs<=0))return {};
    std::vector<DWORD> pixels(size_t(w)*h*count);
    // One seek for adjacent filmstrip frames, with timestamps relative to the seek.
    std::wstring filter=count>1?L"fps=1000000/"+std::to_wstring(stepUs)+L":start_time=0:round=up,":L"";
    std::wstring args=preview?L"-noaccurate_seek ":L"";
    args+=L"-ss "+seconds(time)+L" -protocol_whitelist file,pipe -i "+quoted_path(file)+
        L" -map 0:V:0 -an -sn -dn -frames:v "+std::to_wstring(count)+L" -filter_threads 1 -vf "+
        filter+L"scale="+std::to_wstring(w)+L":"+std::to_wstring(h)+
        L":flags=fast_bilinear -fps_mode passthrough -pix_fmt bgra -f rawvideo pipe:1";
    if(!execute(tool,args,nullptr,cancelled,nullptr,nullptr,&pixels))return {};
    return pixels;
}

AudioResult run_audio(const AudioJob& job, const std::function<bool()>& cancelled) {
    AudioResult result{job, {}, L"오디오를 처리할 수 없습니다."};
    try {
        if (job.action==saveSession || job.action==loadSession) {
            if (job.action==saveSession ? save_session(job.output,job.layers) : load_session(job.input,result.job.layers,cancelled))
                result.error.clear();
            else result.error=job.action==saveSession?L"작업을 저장할 수 없습니다.":L"저장된 작업과 트랙 원본 파일을 확인하세요.";
            return result;
        }
        if ((job.input.empty()&&job.action!=renderMix) || job.rate < 1000 || (!(job.end > job.begin) && !((job.action == pasteAudio || job.action == insertSilence || job.action == mixAudio) && job.begin == job.duration)) || job.begin < 0) return result;
        // Keep the verified binary locked for the lifetime of this analysis thread.
        thread_local std::wstring tool;
        thread_local Handle lock(nullptr, CloseHandle);
        if (!lock) lock.reset(prepare_audio_tool(tool));
        if (!lock) {
            result.error = L"FFmpeg 설치 실패 · 인터넷 연결과 저장 공간을 확인하세요.";
            return result;
        }
        if (cancelled()) return result;
        const auto input = job.input.empty()?std::wstring{}:L" -protocol_whitelist file,pipe -i " + quoted_path(job.input);
        if (job.action == waveform || job.action == spectrum || job.action == scanLayer) {
            Picture pic;
            if (job.action==scanLayer) {
                std::string meta;
                execute(tool,L"-loglevel info "+input+L" -map 0:V:0? -map 0:a:0? -t 0 -c copy -f null -",
                    nullptr,cancelled,nullptr,&meta);
                if (cancelled()) return result;
                pic=read_picture(meta);
                if (pic && pic.duration>0 && meta.find(": Audio: ",meta.rfind("Output #0, null,"))==meta.npos) {
                    Layer clip;
                    clip.file=job.input;
                    clip.picture=pic;
                    clip.out=clip.duration=pic.duration;
                    result.job.layers.push_back(std::move(clip));
                    result.error.clear();
                    return result;
                }
            }
            Analyzer analyzer(job);
            const auto args = L"-ss " + seconds(job.begin) + input + (job.action==scanLayer ? std::wstring{} : L" -t " + seconds(job.end-job.begin)) +
                L" -map 0:a:" + std::to_wstring(job.stream) + (job.action==scanLayer ? L" -vn -ac 2 -ar " : L" -vn -ac 1 -ar ") + std::to_wstring(job.rate) +
                L" -f f32le pipe:1";
            if (execute(tool, args, &analyzer, cancelled) && analyzer.finish(result)) {
                if (pic) result.job.layers.front().picture=pic;
                result.error.clear();
            }
            return result;
        }
        const bool mixing=job.action==renderMix || job.action==previewMix;
        const auto graph = mixing?std::wstring{}:filters(job);
        if ((!mixing && graph.empty()) || job.output.empty()) return result;
        std::error_code ec;
        if ((!job.input.empty()&&fs::equivalent(job.input, job.output, ec)) ||
            (!job.extra.empty() && fs::equivalent(job.extra, job.output, ec))) {
            result.error = L"원본과 다른 이름으로 저장하세요.";
            return result;
        }
        const auto ext = job.output.extension().wstring();
        const bool mp4=!_wcsicmp(ext.c_str(),L".mp4");
        const bool video=mixing&&(mp4||!_wcsicmp(ext.c_str(),L".mkv"));
        auto enc=job.encoding;
        const std::wstring fast=mp4?L" -movflags +faststart":L"";
        const bool silentVideo=video&&std::none_of(job.layers.begin(),job.layers.end(),[](const auto& c){return bool(c.pcm);});
        std::wstring encoder;
        if (!_wcsicmp(ext.c_str(), L".wav")) encoder = L"pcm_s24le";
        else if (!_wcsicmp(ext.c_str(), L".flac")) encoder = L"flac -sample_fmt s32";
        else if (!_wcsicmp(ext.c_str(), L".mp3")) encoder = L"libmp3lame -q:a 2";
        else if (video || !_wcsicmp(ext.c_str(), L".m4a")) encoder = L"aac -b:a "+std::to_wstring(enc.audio)+L"k";
        else return result;
        auto file = job.output;
        file += L"." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64()) + ext;
        auto args = input;
        if (mixing) {
            if (job.layers.empty()) return result;
            for (const auto& l:job.layers) {
                if ((!l.pcm || !l.pcm->data) && !l.picture) return result;
                if (!l.titleOnly&&fs::equivalent(l.file,job.output,ec)) {
                    result.error=L"트랙 원본과 다른 이름으로 저장하세요.";
                    return result;
                }
            }
            args=silentVideo?L"":L" -f f32le -ar 48000 -ac 2 -i pipe:0";
            if(video){
                auto it=std::find_if(job.layers.begin(),job.layers.end(),[](const Layer& l){return l.picture&&!l.titleOnly;});
                if(it==job.layers.end())it=std::find_if(job.layers.begin(),job.layers.end(),[](const Layer& l){return bool(l.picture);});
                if(it==job.layers.end())return result;
                const auto pic=enc.output(it->titleOnly?Picture{1920,1080,30,0}:it->picture);
                if(pic.width>16384||pic.height>16384){result.error=L"출력 크기가 너무 큽니다.";return result;}
                const auto* direct=direct_video(job.layers);
                if(enc.zeroCopy&&(enc.copy||enc.device==3))return result;
                if(enc.copy){
                    if(!direct||enc.fps||enc.shortEdge){
                        result.error=L"영상 복사는 길이와 화면을 변경하지 않은 단일 원본에서만 가능합니다.";return result;
                    }
                    enc.device=4;
                }
                if(!enc.device&&!enc.zeroCopy){
                    for(enc.device=1;enc.device<3;++enc.device){
                        if(cancelled())return result;
                        auto probe=L"-f lavfi -i color=size="+std::to_wstring(pic.width)+L"x"+std::to_wstring(pic.height)+
                            L":rate="+seconds(pic.fps)+L" -frames:v 1 "+enc.options()+L" -f null -";
                        if(execute(tool,probe,nullptr,cancelled))break;
                    }
                }
                if(enc.state){enc.state->device=enc.device;enc.state->progress=0;}
                result.error=L"인코딩 실패 · 인코더, 출력 크기 및 저장 공간을 확인하세요.";
                if(!enc.zeroCopy&&direct&&!enc.fps&&!enc.shortEdge){
                    const auto stream=silentVideo?L"0":L"1";
                    const auto suffix=L" -protocol_whitelist file,pipe -i "+quoted_path(direct->file)+
                        L" -map "+stream+L":V:0 "+(silentVideo?std::wstring(L"-an"):L"-map 0:a:0 -c:a "+encoder)+
                        (enc.copy?L" -c:v copy":L" "+enc.options())+fast+L" "+quoted_path(file);
                    const auto run=[&](const std::wstring& decode){
                        return execute(tool,args+decode+suffix,nullptr,cancelled,silentVideo?nullptr:&job.layers,
                            nullptr,nullptr,enc.state.get(),mix_duration(job.layers));
                    };
                    if(fs::exists(file))return result;
                    bool ok=false;
                    if(enc.device<=2&&enc.fast){
                        ok=run(enc.device==1?L" -hwaccel cuda -hwaccel_output_format cuda":L" -hwaccel qsv -hwaccel_output_format qsv");
                        if(!ok)DeleteFileW(file.c_str());
                    }
                    if(!ok&&!cancelled())ok=run(L"");
                    if(ok&&!cancelled()&&MoveFileExW(file.c_str(),job.output.c_str(),job.replace?MOVEFILE_REPLACE_EXISTING:0))
                        result.error.clear();
                    else DeleteFileW(file.c_str());
                    return result;
                }
            }
            if(video&&(enc.zeroCopy||std::any_of(job.layers.begin(),job.layers.end(),styled))){
                auto tmp=file;tmp+=L".video"+ext;
                if(fs::exists(tmp)||fs::exists(file))return result;
                result.error=L"영상 합성 실패 · 인코더, 원본, GPU 및 저장 공간을 확인하세요.";
                bool ok=composite_export(tool,job.layers,enc,tmp,cancelled);
                if(ok&&!silentVideo){
                    ok=execute(tool,args+L" -i "+quoted_path(tmp)+L" -map 1:v -map 0:a -c:v copy -c:a "+encoder+
                        fast+L" "+quoted_path(file),nullptr,cancelled,&job.layers);
                }
                if(ok&&!cancelled()&&MoveFileExW((silentVideo?tmp:file).c_str(),job.output.c_str(),job.replace?MOVEFILE_REPLACE_EXISTING:0))
                    result.error.clear();
                DeleteFileW(tmp.c_str());DeleteFileW(file.c_str());
                return result;
            }
            if (video) {
                auto options=video_args(job.layers,!silentVideo,enc);
                if (options.empty() || options.size()>31000) {
                    result.error=L"영상 클립 수 또는 파일 경로 길이를 확인하세요.";
                    return result;
                }
                args+=options+fast;
            }
        } else {
            if (!job.extra.empty()) args += L" -protocol_whitelist file,pipe -i " + quoted_path(job.extra);
            args += L" -filter_complex \""+graph+L"\" -map \"[out]\" -map_metadata 0";
        }
        if(!silentVideo)args+=L" -c:a "+encoder;
        args+=L" "+quoted_path(file);
        if (fs::exists(file)) return result;
        if (execute(tool, args, nullptr, cancelled, mixing&&!silentVideo?&job.layers:nullptr,nullptr,nullptr,video?enc.state.get():nullptr,video?mix_duration(job.layers):0) && !cancelled() &&
            MoveFileExW(file.c_str(), job.output.c_str(), job.replace ? MOVEFILE_REPLACE_EXISTING : 0))
            result.error.clear();
        else DeleteFileW(file.c_str());
    } catch (...) {}
    return result;
}

bool save_graph(const fs::path& path, const std::vector<DWORD>& pixels) {
    using Microsoft::WRL::ComPtr;
    if (pixels.size() != graphWidth*graphHeight) return false;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IWICBitmap> image;
    return SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
        SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
        SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
        SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
        SUCCEEDED(factory->CreateBitmapFromMemory(graphWidth, graphHeight, GUID_WICPixelFormat32bppBGR,
            graphWidth*4, graphWidth*graphHeight*4, reinterpret_cast<BYTE*>(const_cast<DWORD*>(pixels.data())), &image)) &&
        SUCCEEDED(frame->WriteSource(image.Get(), nullptr)) && SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
}

AudioWorker::~AudioWorker() {
    if (worker_.joinable()) {
        worker_.request_stop();
        cancel();
    }
}
void AudioWorker::cancel() {
    std::scoped_lock guard(mutex_);
    ++generation_;
    pending_.reset();
    ready_.reset();
}
std::optional<AudioResult> AudioWorker::take(WPARAM id) {
    std::scoped_lock guard(mutex_);
    if (id != generation_) return {};
    return std::exchange(ready_, {});
}
void AudioWorker::start(HWND owner, AudioJob job) {
    std::scoped_lock guard(mutex_);
    ++generation_;
    ready_.reset();
    pending_ = std::move(job);
    if (!worker_.joinable()) worker_ = std::jthread([this, owner](std::stop_token stop) {
        const auto com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        while (!stop.stop_requested()) {
            std::unique_lock lock(mutex_);
            if (!changed_.wait(lock, stop, [this] { return pending_.has_value(); })) break;
            const auto id = generation_.load();
            auto next = std::exchange(pending_, {});
            lock.unlock();
            auto result = run_audio(*next, [&] { return generation_ != id || stop.stop_requested() ||
                (next->encoding.state&&next->encoding.state->cancel.load()); });
            lock.lock();
            if (id != generation_) continue;
            ready_ = std::move(result);
            PostMessageW(owner, audio_done, id, 0);
        }
        if (SUCCEEDED(com)) CoUninitialize();
    });
    changed_.notify_one();
}
}
