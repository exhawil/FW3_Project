#include <android/log.h>
#include <android/native_window_jni.h>
#include "transport_link.hpp"
#include "touch_input.hpp"
#include "audio_output.hpp"
#include "../remote_frame_timing.hpp"
#include "../remote_input_status.hpp"
#include "../remote_link_quality.hpp"
#include "../remote_playout.hpp"
#include "../remote_screen_protocol.hpp"
#include "video_burst.hpp"
#include "codec_events.hpp"
#include "../remote_encoded_frame_pool.hpp"
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>
#include <sys/system_properties.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace fw3::android;
using namespace fw3::transfer::remote;
using Clock = std::chrono::steady_clock;
constexpr std::string_view controlProtocol = "FW3 Remote Y";
constexpr std::array<Byte, 4> requested{0x80, 0x07, 0x38, 0x04};
constexpr std::array<Byte, 4> noVideo{};
constexpr Byte ready = 1, denied = 2, pointer = 4, button = 5, wheel = 6,
               release = 8, keepAlive = 9, status = 10, audioSamples = 14, audioStatus = 15, videoRate = 16;
constexpr Byte gameCatalog = 21, gameSelect = 22, gamepadStatus = 24;
constexpr Byte gameClockProbe = 25, gameClockReply = 26;
constexpr int requestedWidth = 1920, requestedHeight = 1080;
constexpr std::size_t maxFrame = 8 * 1024 * 1024;

Byte authenticate(Link& link, std::string_view pinned, std::string_view version, Bytes mode, bool screen = false) {
    const auto own = link.value("publicKey", "()[B");
    const auto random = link.random();
    const auto binding = link.value("binding", "()[B");
    if (own.size() != 72 || random.size() != 16 || binding.size() != 32)
        throw std::runtime_error("기기 인증 데이터를 읽지 못했습니다.");
    const std::array<Byte, 1> supported{audioCapability | inputStatusCapability | videoDatagramCapability};
    std::array<Byte, 1> selected{};
    const auto offered = Bytes(supported).first(screen ? 1 : 0);
    const auto accepted = std::span(selected).first(offered.size());
    link.send(join({bytes(version), own, random, mode, offered}));
    std::array<Byte, 72> host{};
    std::array<Byte, 16> nonce{};
    std::array<Byte, 64> proof{};
    link.read(host);
    link.read(nonce);
    link.read(accepted);
    if (selected[0] & ~supported[0]) throw std::runtime_error("지원하지 않는 원격 화면 기능을 받았습니다.");
    link.read(proof);
    const auto fields = [&](std::string_view role) {
        return join({bytes(version), bytes(role), binding, own, host, random, nonce, mode, offered, accepted});
    };
    if (hex(link.hash(host)) != pinned || !link.verify(host, fields("host"), proof))
        throw std::runtime_error("등록한 PC의 인증 키가 일치하지 않습니다.");
    const auto signature = link.sign(fields("viewer"));
    if (signature.size() != 64) throw std::runtime_error("기기 서명을 만들지 못했습니다.");
    link.send(signature);
    return selected[0];
}

std::uint32_t number(Bytes value) {
    std::uint32_t result = 0;
    for (std::size_t i = 0; i < value.size(); ++i) result |= static_cast<std::uint32_t>(value[i]) << (i * 8);
    return result;
}

std::int64_t time_us() {
    return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now().time_since_epoch()).count();
}

struct ReceiveTimes {
    std::int64_t header{}, complete{};
};

struct MessageHeader {
    Byte type;
    std::size_t length;
};

MessageHeader receive_header(Link& link, bool control = false, ReceiveTimes* times = nullptr) {
    std::array<Byte, 5> header{};
    link.read(header);
    const auto length = number(Bytes(header).subspan(1));
    if (control && ((header.front() != ready && header.front() != denied && header.front() != keepAlive &&
                     header.front() != status) || (header.front() != status && length)))
        throw std::runtime_error("올바르지 않은 PC 리모컨 응답입니다.");
    if ((header.front() == timedFrameMessageId && (!times || length <= sizeof(TimedFrameHeader))) ||
        (header.front() == gameClockReply && (!times || length != 16)))
        throw std::runtime_error("게임 측정 메시지 길이가 올바르지 않습니다.");
    std::size_t limit{};
    switch (header.front()) {
    case ready: limit = control ? 0 : 6; break;
    case timedFrameMessageId: limit = maxFrame + sizeof(TimedFrameHeader); break;
    case gameClockReply: limit = 16; break;
    case status: limit = 1024; break;
    case gameCatalog: limit = 32 * 1024; break;
    case gamepadStatus: limit = 1; break;
    case inputStatusMessageId:
        if (length != 1) throw std::runtime_error("원격 입력 상태 길이가 올바르지 않습니다.");
        limit = 1;
        break;
    case audioStatus: case videoRate: limit = 1; break;
    case audioSamples: limit = AudioOutput::packetBytes; break;
    case denied: case keepAlive: break;
    default: throw std::runtime_error("지원하지 않는 영상 메시지를 받았습니다.");
    }
    if (length > limit) throw std::runtime_error("영상 메시지 길이가 올바르지 않습니다.");
    if (times) times->header = time_us();
    if ((header.front() == audioSamples && (!length || length % AudioOutput::frameBytes)) ||
        (header.front() == audioStatus && length != 1))
        throw std::runtime_error("오디오 메시지 길이가 올바르지 않습니다.");
    return {header.front(), length};
}

void receive_payload(Link& link, std::vector<Byte>& payload, MessageHeader header, ReceiveTimes* times = nullptr) {
    payload.resize(header.length);
    link.read(payload);
    if (times) times->complete = time_us();
    if (header.type == status) throw std::runtime_error(std::string(payload.begin(), payload.end()));
    if (header.type == denied) throw std::runtime_error("PC에서 이 폰의 원격 제어를 허용해 주세요.");
}

Byte receive(Link& link, std::vector<Byte>& payload, bool control = false, ReceiveTimes* times = nullptr) {
    const auto header = receive_header(link, control, times);
    receive_payload(link, payload, header, times);
    return header.type;
}

class DatagramInput {
public:
    struct Packet {
        MessageHeader header{};
        ReceiveTimes time{};
        std::vector<Byte> control;
        std::vector<char> video;
    };

    DatagramInput(JNIEnv* env, JavaVM* vm, jobject transport, jmethodID close)
        : env_(env), vm_(vm), transport_(transport), close_(close) {}

    ~DatagramInput() {
        if (!control_.joinable() && !video_.joinable()) return;
        stop();
        const LocalReference pending{env_, env_->ExceptionOccurred()};
        if (pending.value) env_->ExceptionClear();
        env_->CallVoidMethod(transport_, close_);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
        if (control_.joinable()) control_.join();
        if (video_.joinable()) video_.join();
        if (pending.value) env_->Throw(pending.value);
    }

    void start(jmethodID read, jmethodID recover, jmethodID repair) {
        control_ = std::thread([this] { worker([&](JNIEnv* env) {
            Link link(env, transport_);
            for (;;) {
                Packet packet;
                packet.header = receive_header(link, false, &packet.time);
                if (packet.header.type == timedFrameMessageId)
                    throw std::runtime_error("영상 데이터그램 사용 중 스트림 영상을 받았습니다.");
                receive_payload(link, packet.control, packet.header, &packet.time);
                if (!push(std::move(packet))) return;
            }
        }); });
        video_ = std::thread([this, read, recover, repair] { worker([&](JNIEnv* env) {
            namespace wire = video_datagram;
            VideoBurst burst;
            const LocalReference target{env, env->NewDirectByteBuffer(burst.bytes.data(), burst.bytes.size())};
            checked(env);
            wire::Receiver frames([this](std::size_t length) {
                std::lock_guard hold(lock_);
                return pool_.acquire(length);
            });
            auto retry = Clock::time_point{};
            jlong request{};
            for (;;) {
                auto due = frames.next_expiration();
                if (frames.needs_key_frame_request()) due = std::min(due, retry);
                const auto timeout = due == Clock::time_point::max() ? -1 :
                    static_cast<jint>(std::max(std::chrono::milliseconds(1),
                        std::chrono::ceil<std::chrono::milliseconds>(due - Clock::now())).count());
                const auto count = env->CallIntMethod(transport_, read, target.value, timeout);
                checked(env);
                const auto now = Clock::now();
                bool ready = false;
                burst.visit(count, [&](const auto& header, auto payload) {
                    if (frames.accept(header, payload, now)) ready = true;
                });
                if (!ready && now < due) continue;
                while (auto frame = frames.take(now)) {
                    Packet packet;
                    packet.header = {timedFrameMessageId, frame->size()};
                    packet.time = {time_us(), time_us()};
                    packet.video = std::move(*frame);
                    if (!push(std::move(packet))) return;
                }
                frames.repair(now, [&](const auto& header) {
                    env->CallVoidMethod(transport_, repair, static_cast<jlong>(header.frame), static_cast<jint>(header.index));
                    checked(env);
                });
                if (frames.needs_key_frame_request() && now >= retry) {
                    env->CallVoidMethod(transport_, recover, ++request);
                    checked(env);
                    retry = now + std::chrono::milliseconds(100);
                }
            }
        }); });
    }

    Packet take(std::vector<char>& previous) {
        std::unique_lock hold(lock_);
        pool_.recycle(previous);
        changed_.wait(hold, [&] { return stopped_ || queued_; });
        if (failure_) std::rethrow_exception(failure_);
        if (stopped_) throw std::runtime_error("원격 영상 연결이 종료되었습니다.");
        auto packet = std::move(packets_[head_]);
        head_ = (head_ + 1) % packets_.size();
        --queued_;
        hold.unlock();
        changed_.notify_all();
        return packet;
    }

private:
    template<class Function>
    void worker(Function&& run) {
        JNIEnv* env{};
        if (vm_->AttachCurrentThread(&env, nullptr) == JNI_OK) {
            try { run(env); } catch (...) {
                std::lock_guard hold(lock_);
                if (!stopped_) failure_ = std::current_exception();
            }
            if (env->ExceptionCheck()) env->ExceptionClear();
            vm_->DetachCurrentThread();
        }
        stop();
    }

    bool push(Packet&& packet) {
        std::unique_lock hold(lock_);
        changed_.wait(hold, [&] { return stopped_ || queued_ < packets_.size(); });
        if (stopped_) return false;
        packets_[(head_ + queued_) % packets_.size()] = std::move(packet);
        ++queued_;
        hold.unlock();
        changed_.notify_all();
        return true;
    }

    void stop() {
        {
            std::lock_guard hold(lock_);
            stopped_ = true;
        }
        changed_.notify_all();
    }

    JNIEnv* env_;
    JavaVM* vm_;
    jobject transport_;
    jmethodID close_;
    std::mutex lock_;
    std::condition_variable changed_;
    std::array<Packet, 4> packets_{};
    std::size_t head_{}, queued_{};
    EncodedFramePool<4, 2 * 1024 * 1024> pool_;
    std::exception_ptr failure_;
    bool stopped_{};
    std::thread control_, video_;
};

std::size_t start_code(Bytes unit, std::size_t from) {
    for (auto i = from; i + 2 < unit.size(); ++i)
        if (!unit[i] && !unit[i+1] && (unit[i+2] == 1 || (!unit[i+2] && i+3 < unit.size() && unit[i+3] == 1)))
            return i;
    return unit.size();
}

constexpr char decoderFailure[] = "H.264 영상을 디코딩하지 못했습니다.";

class Decoder {
public:
    Decoder(ANativeWindow* window, unsigned width, unsigned height, bool diagnostic, std::atomic_bool& outputFailed,
            std::function<void()> firstOutput, std::function<void()> interruptReader)
        : window_(window), width_(width), height_(height), diagnostic_(diagnostic),
          firstOutput_(std::move(firstOutput)), interruptReader_(std::move(interruptReader)), outputFailed_(outputFailed) {}
    ~Decoder() {
        stopOutput_.store(true);
        events_.close();
        if (output_.joinable()) output_.join();
        if (codec_) { if (started_) AMediaCodec_stop(codec_); AMediaCodec_delete(codec_); }
    }
    [[nodiscard]] bool started() const noexcept { return started_; }
    bool start_from(Bytes unit) { return start(unit); }

    template<class Fill>
    unsigned submit(std::size_t length, std::uint32_t frameId, std::uint32_t captureTime, unsigned budgetMs, Fill fill) {
        const auto index = events_.wait_input();
        if (index < 0) fail();
        std::size_t capacity{};
        auto* input = AMediaCodec_getInputBuffer(codec_, static_cast<std::size_t>(index), &capacity);
        if (!input || !length || length > capacity) fail();
        const auto received = fill(std::span(input, length));
        const auto inputTime = time_us();
        const auto at = std::max(inputTime - clockUs_, lastPts_ + 1);
        lastPts_ = at;
        {
            // One record per codec input slot, indexed by a monotonically increasing input count.
            const auto deadline = playout_.deadline(captureTime, received, 1000ll * budgetMs);
            std::lock_guard hold(samplesMutex_);
            samples_[nextSample_++ % samples_.size()] = {at, inputTime, frameId, deadline};
        }
        latestSubmitted_.store(at);
        if (AMediaCodec_queueInputBuffer(codec_, static_cast<std::size_t>(index), 0, length, at, 0) != AMEDIA_OK)
            fail();
        return poll();
    }

    unsigned poll() {
        if (!started_) return 0;
        if (outputFailed_.load()) fail();
        return presented_.exchange(0);
    }

private:
    struct Sample {
        std::int64_t pts{}, input{};
        std::uint32_t frameId{};
        std::int64_t deadline{};
    };

    Sample take_sample(std::int64_t pts) {
        std::lock_guard hold(samplesMutex_);
        for (auto& sample : samples_) {
            if (pts > 0 && sample.pts == pts) {
                const auto found = sample;
                sample.pts = 0;
                return found;
            }
        }
        return {};
    }

    unsigned release_timed_output(ssize_t index, Sample sample, std::int64_t dequeued) {
        // Do not submit a burst of stale frames at the same display refresh.
        const bool show = !stopOutput_.load() && sample.pts &&
            (!shownOutput_ || sample.pts == latestSubmitted_.load() ||
             sample.deadline >= dequeued - RemotePlayout::frameIntervalUs);
        const auto presentationNs = std::max(dequeued, sample.deadline) * 1000;
        const auto result = show
            ? AMediaCodec_releaseOutputBufferAtTime(codec_, static_cast<std::size_t>(index), presentationNs)
            : AMediaCodec_releaseOutputBuffer(codec_, static_cast<std::size_t>(index), false);
        if (result != AMEDIA_OK) fail();
        if (show && !shownOutput_) {
            shownOutput_ = true;
            firstOutput_();
        }
        if (diagnostic_ && sample.pts)
            __android_log_print(ANDROID_LOG_INFO, "FW3GameTiming", "output,%u,%lld,%lld,%lld,%d",
                sample.frameId, static_cast<long long>(sample.input), static_cast<long long>(dequeued),
                static_cast<long long>(presentationNs / 1000), show);
        return show ? 1 : 0;
    }

    [[noreturn]] static void fail() { throw std::runtime_error(decoderFailure); }
    bool start(Bytes unit) {
        Bytes sps, pps;
        bool keyFrame{};
        for (auto pos = start_code(unit, 0); pos < unit.size();) {
            const auto header = pos + (unit[pos+2] == 1 ? 3 : 4);
            if (header >= unit.size()) break;
            const auto next = start_code(unit, header + 1);
            if (next > header + 1) {
                switch (unit[header] & 31) {
                case 7: sps = unit.subspan(pos, next - pos); break;
                case 8: pps = unit.subspan(pos, next - pos); break;
                case 5: keyFrame = true; break;
                }
            }
            pos = next;
        }
        if (!keyFrame || (sps.empty() && pendingSps_.empty()) || (pps.empty() && pendingPps_.empty())) {
            if (!sps.empty()) pendingSps_.assign(sps.begin(), sps.end());
            if (!pps.empty()) pendingPps_.assign(pps.begin(), pps.end());
            return false;
        }
        std::unique_ptr<AMediaFormat, decltype(&AMediaFormat_delete)> format(AMediaFormat_new(), AMediaFormat_delete);
        if (!format) fail();
        AMediaFormat_setString(format.get(), AMEDIAFORMAT_KEY_MIME, "video/avc");
        AMediaFormat_setInt32(format.get(), AMEDIAFORMAT_KEY_WIDTH, width_);
        AMediaFormat_setInt32(format.get(), AMEDIAFORMAT_KEY_HEIGHT, height_);
        AMediaFormat_setInt32(format.get(), AMEDIAFORMAT_KEY_LOW_LATENCY, 1);
        AMediaFormat_setInt32(format.get(), AMEDIAFORMAT_KEY_MAX_INPUT_SIZE,
                              static_cast<int32_t>(std::max<std::size_t>(1024 * 1024, unit.size())));
        const auto setParameter = [&](const char* key, Bytes current, Bytes pending) {
            const auto data = current.empty() ? pending : current;
            if (data[2] == 1) {
                const std::array<Byte, 1> leadingZero{};
                const auto normalized = join({leadingZero, data});
                AMediaFormat_setBuffer(format.get(), key, normalized.data(), normalized.size());
            } else AMediaFormat_setBuffer(format.get(), key, data.data(), data.size());
        };
        setParameter("csd-0", sps, pendingSps_);
        setParameter("csd-1", pps, pendingPps_);
        codec_ = AMediaCodec_createDecoderByType("video/avc");
        const AMediaCodecOnAsyncNotifyCallback callbacks{
            [](AMediaCodec*, void* context, int32_t index) {
                static_cast<CodecEvents*>(context)->input(index);
            },
            [](AMediaCodec*, void* context, int32_t index, AMediaCodecBufferInfo* info) {
                static_cast<CodecEvents*>(context)->output({index, info->flags, info->presentationTimeUs});
            },
            [](AMediaCodec*, void*, AMediaFormat*) {},
            [](AMediaCodec*, void* context, media_status_t, int32_t, const char*) {
                static_cast<CodecEvents*>(context)->close();
            }
        };
        if (!codec_ || AMediaCodec_setAsyncNotifyCallback(codec_, callbacks, &events_) != AMEDIA_OK ||
            AMediaCodec_configure(codec_, format.get(), window_, nullptr, 0) != AMEDIA_OK ||
            AMediaCodec_start(codec_) != AMEDIA_OK) fail();
        std::vector<Byte>().swap(pendingSps_);
        std::vector<Byte>().swap(pendingPps_);
        started_ = true;
        output_ = std::thread([this] {
            try {
                CodecEvents::Output buffer{};
                while (events_.wait_output(buffer)) {
                    if (stopOutput_.load()) return;
                    if (buffer.index < 0) fail();
                    const bool ended = (buffer.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) != 0;
                    if (ended || (buffer.flags & AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG)) {
                        if (AMediaCodec_releaseOutputBuffer(codec_, buffer.index, false) != AMEDIA_OK || ended)
                            fail();
                        continue;
                    }
                    const auto at = time_us();
                    if (release_timed_output(buffer.index, take_sample(buffer.pts), at))
                        presented_.fetch_add(1);
                }
            } catch (...) {
                events_.close();
            }
            if (!stopOutput_.load()) {
                outputFailed_.store(true);
                interruptReader_();
            }
        });
        return true;
    }

    CodecEvents events_;
    ANativeWindow* window_;
    unsigned width_, height_;
    AMediaCodec* codec_{};
    bool started_{};
    bool diagnostic_{};
    bool shownOutput_{};
    std::vector<Byte> pendingSps_, pendingPps_;
    std::function<void()> firstOutput_;
    std::function<void()> interruptReader_;
    std::mutex samplesMutex_;
    std::array<Sample, 64> samples_{};
    std::size_t nextSample_{};
    RemotePlayout playout_;
    std::atomic_bool stopOutput_{};
    std::atomic<std::int64_t> latestSubmitted_{};
    std::atomic_bool& outputFailed_;
    std::atomic<unsigned> presented_{};
    std::thread output_;
    const std::int64_t clockUs_{time_us()};
    std::int64_t lastPts_{};
};

void append(std::vector<Byte>& packet, Byte type, Bytes payload = {}) {
    packet.insert(packet.end(), {type, static_cast<Byte>(payload.size()), 0, 0, 0});
    packet.insert(packet.end(), payload.begin(), payload.end());
}

void measure_clock(Link& link, std::vector<Byte>& payload) {
    std::vector<Byte> packet;
    append(packet, gameClockProbe);
    std::int64_t bestRtt = INT64_MAX, bestOffset{};
    for (int probe = 0; probe < 8; ++probe) {
        ReceiveTimes times;
        const auto start = time_us();
        link.send(packet);
        if (receive(link, payload, false, &times) != gameClockReply || payload.size() != 16)
            throw std::runtime_error("게임 호스트 시계를 측정하지 못했습니다.");
        std::array<std::int64_t, 2> host{};
        std::memcpy(host.data(), payload.data(), payload.size());
        if (host[0] < 0 || host[1] < host[0] || host[1] > INT64_MAX / 2)
            throw std::runtime_error("게임 호스트 시각이 올바르지 않습니다.");
        const auto rtt = (times.complete - start) - (host[1] - host[0]);
        if (rtt < 0 || rtt >= bestRtt) continue;
        bestRtt = rtt;
        bestOffset = ((start - host[0]) + (times.complete - host[1])) / 2;
    }
    __android_log_print(ANDROID_LOG_INFO, "FW3GameTiming", "clock,%lld,%lld",
        static_cast<long long>(bestOffset), static_cast<long long>(bestRtt));
}

} // namespace

extern "C" JNIEXPORT jbyteArray JNICALL Java_com_fw3_transfer_viewer_ViewerActivity_fetchGameCatalog(
        JNIEnv* env, jobject, jobject transport, jstring hostKey) {
    try {
        Link link(env, transport);
        authenticate(link, utf_string(env, hostKey), gameScreenProtocol, requested);
        std::vector<Byte> payload;
        if (receive(link, payload) != gameCatalog)
            throw std::runtime_error("게임 호스트에서 이 폰의 접속을 허용하세요.");
        auto result = env->NewByteArray(static_cast<jsize>(payload.size()));
        if (result && !payload.empty())
            env->SetByteArrayRegion(result, 0, static_cast<jsize>(payload.size()),
                                    reinterpret_cast<const jbyte*>(payload.data()));
        return result;
    } catch (const std::exception& error) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->ThrowNew(env->FindClass("java/io/IOException"), error.what());
        return nullptr;
    }
}

extern "C" JNIEXPORT jstring JNICALL Java_com_fw3_transfer_viewer_ViewerActivity_runViewer(
        JNIEnv* env, jobject activity, jobject transport, jobject surface, jstring hostKey, jint ratePreset,
        jint outputWidth, jint outputHeight, jint displayScale, jboolean singleDisplay, jstring gameId) {
    bool awaitingAuthentication = true;
    std::atomic_bool outputFailed{};
    try {
        Link link(env, transport);
        const bool mobile = displayScale != 0;
        const auto scale = static_cast<unsigned>(displayScale) | (singleDisplay ? 0x8000u : 0u);
        const std::array<Byte, 6> mobileRequest{static_cast<Byte>(outputWidth), static_cast<Byte>(outputWidth >> 8),
            static_cast<Byte>(outputHeight), static_cast<Byte>(outputHeight >> 8), static_cast<Byte>(scale),
            static_cast<Byte>(scale >> 8)};
        const bool game = gameId != nullptr;
        const bool fitGame = game && (outputWidth != requestedWidth || outputHeight != requestedHeight);
        const auto screenRequest = Bytes(mobileRequest).first(requested.size());
        const auto pinned = utf_string(env, hostKey);
        char timingProperty[PROP_VALUE_MAX]{};
        const bool diagnostic = __system_property_get("debug.fw3.game_timing", timingProperty) == 1 &&
            timingProperty[0] == '1';
        const auto capabilities = game ? authenticate(link, pinned, gameScreenProtocol, screenRequest) | appInputCapabilities :
            authenticate(link, pinned, mobile ? mobileScreenProtocol : screenProtocols.back(),
                         mobile ? Bytes(mobileRequest) : screenRequest, true);
        const bool offersAudio = game || (capabilities & audioCapability);
        awaitingAuthentication = false;
        std::vector<Byte> payload;
        if (game) {
            if (receive(link, payload) != gameCatalog)
                throw std::runtime_error("게임 호스트에서 이 폰의 접속을 허용하세요.");
            if (diagnostic) measure_clock(link, payload);
            const auto selected = utf_string(env, gameId);
            if (selected.empty() || selected.size() > 32 || selected.front() == '-' ||
                selected.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") != selected.npos)
                throw std::runtime_error("등록된 게임 ID를 선택하세요.");
            std::vector<Byte> command;
            append(command, gameSelect, bytes(selected));
            link.game_starting();
            link.send(command);
        }
        const auto start = receive(link, payload);
        if (start == denied)
            throw std::runtime_error("Linux 서버가 이 기기를 허용하지 않았습니다. SSH로 다시 인증하세요.");
        if (start != ready || payload.size() != (mobile ? 6u : 4u))
            throw std::runtime_error("PC의 원격 화면을 시작할 수 없습니다.");
        const auto width = number(Bytes(payload).first(2)), height = number(Bytes(payload).subspan(2, 2));
        const auto appliedScale = mobile ? number(Bytes(payload).last(2)) : 0u;
        if (width < 320 || height < 200 || width % 2 || height % 2 ||
            (mobile || fitGame ? width != static_cast<unsigned>(outputWidth) || height != static_cast<unsigned>(outputHeight) ||
                      (mobile && (appliedScale < 100 || appliedScale > 300 || appliedScale % 25))
                    : width > static_cast<unsigned>(outputWidth) || height > static_cast<unsigned>(outputHeight)))
            throw std::runtime_error("PC에서 잘못된 영상 크기를 보냈습니다.");
        const auto transportType = env->GetObjectClass(transport);
        const auto configureVideo = env->GetMethodID(transportType, "configureVideoClient", "()Z");
        checked(env);
        const bool datagrams = (capabilities & videoDatagramCapability) && env->CallBooleanMethod(transport, configureVideo);
        checked(env);
        std::vector<Byte> rate;
        constexpr std::array presets{32, 48, 64, 72, 80};
        const auto validRate = [&](int value) {
            return std::ranges::find(presets, value) != presets.end() || (game && value == 160);
        };
        if (!validRate(ratePreset))
            throw std::runtime_error("지원하지 않는 영상 비트레이트입니다.");
        const std::array<Byte, 1> limit{static_cast<Byte>(ratePreset)};
        append(rate, videoRate, limit);
        link.send(rate);
        if (receive(link, payload) != videoRate || !std::ranges::equal(payload, limit))
            throw std::runtime_error("PC에 영상 비트레이트를 적용하지 못했습니다.");
        link.stream_started();
        std::unique_ptr<ANativeWindow, decltype(&ANativeWindow_release)> window(
            ANativeWindow_fromSurface(env, surface), ANativeWindow_release);
        if (!window) throw std::runtime_error("폰 화면을 열 수 없습니다.");
        const auto type = env->GetObjectClass(activity);
        const auto opened = env->GetMethodID(type, "streamOpened", "(IIIZZ)V");
        const auto bufferSetting = env->GetMethodID(type, "videoBufferBudget", "()I");
        const auto first = env->GetMethodID(type, "firstFrame", "(Lcom/fw3/transfer/viewer/Transport;)V");
        const auto inputChanged = env->GetMethodID(type, "remoteInputChanged", "(I)V");
        const auto controllerChanged = env->GetMethodID(type, "gamepadChanged", "(Z)V");
        const auto rateChanged = env->GetMethodID(type, "gameVideoRateChanged", "(I)V");
        const auto qualityChanged = env->GetMethodID(type, "directLinkQuality", "(IZ)V");
        const auto direct = env->GetMethodID(transportType, "isWifiDirect", "()Z");
        const auto roundTrip = env->GetMethodID(transportType, "directRoundTripMillis", "()I");
        const auto closeTransport = env->GetMethodID(transportType, "close", "()V");
        checked(env);
        const bool wifiDirect = env->CallBooleanMethod(transport, direct);
        checked(env);
        env->CallVoidMethod(activity, opened, static_cast<jint>(width), static_cast<jint>(height),
                            static_cast<jint>(appliedScale), static_cast<jboolean>(true),
                            static_cast<jboolean>(offersAudio));
        checked(env);
        if (game) env->CallVoidMethod(activity, rateChanged, ratePreset);
        checked(env);
        JavaVM* vm{};
        if (env->GetJavaVM(&vm) != JNI_OK) throw std::runtime_error("첫 화면 알림을 준비할 수 없습니다.");
        const auto releaseGlobal = [env](jobject ref) { env->DeleteGlobalRef(ref); };
        const std::unique_ptr<_jobject, decltype(releaseGlobal)> outputActivity(env->NewGlobalRef(activity), releaseGlobal);
        checked(env);
        const std::unique_ptr<_jobject, decltype(releaseGlobal)> outputSession(env->NewGlobalRef(transport), releaseGlobal);
        checked(env);
        const auto onOutputThread = [vm](auto call) noexcept {
            JNIEnv* outputEnv{};
            if (vm->AttachCurrentThread(&outputEnv, nullptr) != JNI_OK) return false;
            call(outputEnv);
            const bool failed = outputEnv->ExceptionCheck();
            if (failed) outputEnv->ExceptionClear();
            vm->DetachCurrentThread();
            return !failed;
        };
        Decoder decoder(window.get(), width, height, diagnostic, outputFailed, [&] {
            if (!onOutputThread([&](JNIEnv* outputEnv) {
                    outputEnv->CallVoidMethod(outputActivity.get(), first, outputSession.get());
                })) throw std::runtime_error("첫 화면 알림을 보낼 수 없습니다.");
        }, [&] {
            onOutputThread([&](JNIEnv* outputEnv) { outputEnv->CallVoidMethod(outputSession.get(), closeTransport); });
        });
        AudioOutput audio;
        DatagramInput datagramInput(env, vm, outputSession.get(), closeTransport);
        if (datagrams) {
            const auto readDatagram = env->GetMethodID(transportType, "readVideoDatagram", "(Ljava/nio/ByteBuffer;I)I");
            const auto recoverVideo = env->GetMethodID(transportType, "requestVideoRecovery", "(J)V");
            const auto repairVideo = env->GetMethodID(transportType, "requestVideoRepair", "(JI)V");
            checked(env);
            datagramInput.start(readDatagram, recoverVideo, repairVideo);
        }
        unsigned rendered = 0;
        unsigned frameNumber = 0, loggedKeyframes = 0;
        LinkQuality quality;
        auto nextQuality = Clock::now();
        DatagramInput::Packet packet;
        for (;;) {
            ReceiveTimes times;
            if (datagrams) packet = datagramInput.take(packet.video);
            const auto header = datagrams ? packet.header : receive_header(link, false, &times);
            if (datagrams) times = packet.time;
            const auto message = header.type;
            const bool video = message == timedFrameMessageId;
            if (!video) {
                if (datagrams) payload = std::move(packet.control);
                else receive_payload(link, payload, header, &times);
            }
            if (wifiDirect && rendered && Clock::now() >= nextQuality) {
                nextQuality = Clock::now() + std::chrono::seconds(2);
                const auto rtt = env->CallIntMethod(transport, roundTrip);
                checked(env);
                env->CallVoidMethod(activity, qualityChanged, rtt, static_cast<jboolean>(quality.sample(rtt)));
                checked(env);
            }
            if (message == videoRate && game) {
                if (payload.size() != 1 || !validRate(payload[0]))
                    throw std::runtime_error("PC에서 올바르지 않은 게임 비트레이트를 보냈습니다.");
                ratePreset = payload[0];
                __android_log_print(ANDROID_LOG_INFO, "FW3Viewer", "Game video bitrate: %d kbps",
                                    ratePreset * 250);
                env->CallVoidMethod(activity, rateChanged, ratePreset);
                checked(env);
                continue;
            }
            if (message == gamepadStatus) {
                if (!game || payload.size() != 1 || payload[0] > 1)
                    throw std::runtime_error("PC에서 잘못된 게임패드 상태를 보냈습니다.");
                env->CallVoidMethod(activity, controllerChanged, static_cast<jboolean>(payload[0] == 1));
                checked(env);
                continue;
            }
            if (message == audioStatus) {
                if (!offersAudio || payload.front() > 2)
                    throw std::runtime_error("PC에서 올바르지 않은 오디오 상태를 보냈습니다.");
                if (payload.front() != 1) audio.stop();
                continue;
            }
            if (message == audioSamples) {
                if (!offersAudio) throw std::runtime_error("지원하지 않는 원격 오디오를 받았습니다.");
                audio.submit(payload);
                continue;
            }
            if (message == inputStatusMessageId) {
                if (payload.front() > static_cast<Byte>(InputStatus::rejected))
                    throw std::runtime_error("원격 입력 상태가 올바르지 않습니다.");
                env->CallVoidMethod(activity, inputChanged, static_cast<jint>(payload.front()));
                checked(env);
                continue;
            }

            if (!video && message != keepAlive) continue;
            unsigned count{};
            if (video) {
                std::array<Byte, sizeof(TimedFrameHeader)> prefix;
                if (!datagrams) link.read(prefix);
                const Bytes assembled{reinterpret_cast<const Byte*>(packet.video.data()), packet.video.size()};
                const auto timing = read_timed_frame_header(datagrams ? assembled.data() : prefix.data());
                const auto& metrics = timing.measurements;
                if (!metrics[capturedCount] || !timing.valid())
                    throw std::runtime_error("게임 프레임 시각이 올바르지 않습니다.");
                const auto budgetMs = env->CallIntMethod(activity, bufferSetting);
                checked(env);
                const auto length = header.length - prefix.size();
                const auto record_video = [&](Bytes image) {
                    const auto completed = datagrams ? times.complete : time_us();
                    if (!diagnostic) return completed;
                    ++frameNumber;
                    __android_log_print(ANDROID_LOG_INFO, "FW3GameTiming", "frame,%u,%u,%u,%u,%u,%u,%lld,%lld,%lld,%zu",
                        metrics[capturedCount], metrics[skippedCount], metrics[captureElapsedUs], metrics[encodeUs],
                        metrics[queueUs], metrics[previousSendUs],
                        static_cast<long long>(timing.sendStartUs), static_cast<long long>(times.header),
                        static_cast<long long>(completed), image.size());
                    if (loggedKeyframes >= 4) return completed;
                    for (auto pos = start_code(image, 0); pos < image.size();) {
                        const auto nal = pos + (image[pos + 2] == 1 ? 3 : 4);
                        if (nal >= image.size()) break;
                        const auto kind = image[nal] & 31;
                        if (kind == 5) {
                            ++loggedKeyframes;
                            __android_log_print(ANDROID_LOG_INFO, "FW3Viewer", "H.264 keyframe %u: %zu bytes",
                                                frameNumber, image.size());
                        }
                        if (kind >= 1 && kind <= 5) break;
                        pos = start_code(image, nal + 1);
                    }
                    return completed;
                };
                if (decoder.started()) {
                    count = decoder.submit(length, metrics[capturedCount], timing.capture_time(),
                                           std::clamp(budgetMs, 0, 100), [&](auto input) {
                        if (datagrams) std::memcpy(input.data(), assembled.data() + prefix.size(), length);
                        else link.read(input);
                        return record_video(input);
                    });
                } else {
                    if (!datagrams) {
                        payload.resize(length);
                        link.read(payload);
                    }
                    const Bytes unit = datagrams ? assembled.subspan(prefix.size()) : Bytes(payload);
                    const auto received = record_video(unit);
                    if (decoder.start_from(unit)) {
                        count = decoder.submit(length, metrics[capturedCount], timing.capture_time(),
                                               std::clamp(budgetMs, 0, 100), [&](auto input) {
                            std::ranges::copy(unit, input.begin());
                            return received;
                        });
                        std::vector<Byte>().swap(payload);
                    }
                }
            } else count = decoder.poll();
            if (!rendered && count) {
                const auto kbps = game ? 250ull * ratePreset :
                    (1000ull * ratePreset * width * height) / (3840ull * 2160ull);
                __android_log_print(ANDROID_LOG_INFO, "FW3Viewer", "H.264 first frame %ux%u, %llu kbps",
                                    width, height, kbps);
            }
            if (const auto before = rendered; (rendered += count) / 120 != before / 120)
                __android_log_print(ANDROID_LOG_INFO, "FW3Viewer", "Presented frames: %u", rendered);
        }
    } catch (const IoFailure& error) {
        const LocalReference cause{env, env->ExceptionOccurred()};
        if (cause.value) env->ExceptionClear();
        if (outputFailed.load()) return env->NewStringUTF(decoderFailure);
        if (awaitingAuthentication && !gameId) {
            const LocalReference timeout{env, env->FindClass("java/net/SocketTimeoutException")};
            const LocalReference socket{env, env->FindClass("java/net/SocketException")};
            if (!cause.value || (timeout.value && env->IsInstanceOf(cause.value, timeout.value)) ||
                (socket.value && env->IsInstanceOf(cause.value, socket.value))) {
                const LocalReference unavailable{env, env->FindClass("com/fw3/transfer/viewer/Transport$RouteUnavailable")};
                if (unavailable.value) {
                    env->ThrowNew(unavailable.value, "PC의 원격 서비스와 초기 연결을 완료하지 못했습니다.");
                    return nullptr;
                }
            }
        }
        return env->NewStringUTF(error.what());
    } catch (const std::exception& error) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        __android_log_print(ANDROID_LOG_INFO, "FW3Viewer", "Session ended: %s", error.what());
        return env->NewStringUTF(error.what());
    }
}

extern "C" JNIEXPORT jint JNICALL Java_com_fw3_transfer_viewer_Transport_socketRoundTripMillis(
    JNIEnv*, jclass, jint fd) {
    tcp_info stats{};
    socklen_t size = sizeof(stats);
    if (getsockopt(fd, IPPROTO_TCP, TCP_INFO, &stats, &size) != 0 || !stats.tcpi_rtt) return -1;
    return static_cast<jint>(stats.tcpi_rtt / 1000);
}

extern "C" JNIEXPORT jstring JNICALL Java_com_fw3_transfer_viewer_ViewerActivity_runController(
        JNIEnv* env, jobject activity, jobject transport, jstring hostKey) {
    try {
        Link link(env, transport);
        authenticate(link, utf_string(env, hostKey), controlProtocol, noVideo);
        std::vector<Byte> payload;
        if (receive(link, payload, true) != ready)
            throw std::runtime_error("PC 리모컨을 시작할 수 없습니다.");
        link.stream_started();
        const auto opened = env->GetMethodID(env->GetObjectClass(activity), "controllerOpened", "(Lcom/fw3/transfer/viewer/Transport;)V");
        checked(env);
        env->CallVoidMethod(activity, opened, transport);
        checked(env);
        for (;;) {
            if (receive(link, payload, true) != keepAlive)
                throw std::runtime_error("올바르지 않은 PC 리모컨 응답입니다.");
        }
    } catch (const std::exception& error) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return env->NewStringUTF(error.what());
    }
}

extern "C" JNIEXPORT jbyteArray JNICALL Java_com_fw3_transfer_viewer_ViewerActivity_makeInputPacket(
        JNIEnv* env, jclass, jint action, jint x, jint y, jint videoWidth, jint videoHeight, jint targetWidth,
        jint targetHeight, jint wheelDelta) {
    std::vector<Byte> packet;
    const auto input = static_cast<InputAction>(action);
    if ((input == InputAction::down || input == InputAction::move || input == InputAction::up ||
         input == InputAction::tap || input == InputAction::rightTap || input == InputAction::wheel) &&
        videoWidth > 0 && videoHeight > 0) {
        const bool widthLimited = targetWidth * videoHeight <= targetHeight * videoWidth;
        const auto width = widthLimited ? targetWidth : targetHeight * videoWidth / videoHeight;
        const auto height = widthLimited ? targetWidth * videoHeight / videoWidth : targetHeight;
        const auto scale = [](int axis, int source, int target) {
            return (target - source) / 2 +
                (std::clamp(axis, 0, 65535) * (source - 1) + 32767) / 65535;
        };
        x = scale(x, width, targetWidth);
        y = scale(y, height, targetHeight);
        const std::array position{static_cast<Byte>(x), static_cast<Byte>(x >> 8),
                                  static_cast<Byte>(y), static_cast<Byte>(y >> 8)};
        append(packet, pointer, position);
        const auto click = [&](Byte which, bool pressed) {
            const std::array<Byte, 2> value{which, static_cast<Byte>(pressed)};
            append(packet, button, value);
        };
        if (input == InputAction::down || input == InputAction::up) click(0, input == InputAction::down);
        else if (input == InputAction::tap || input == InputAction::rightTap) {
            const Byte which = input == InputAction::rightTap ? 1 : 0;
            click(which, true);
            click(which, false);
        } else if (input == InputAction::wheel) {
            const auto delta = static_cast<std::uint16_t>(wheelDelta);
            const std::array scroll{static_cast<Byte>(delta), static_cast<Byte>(delta >> 8), Byte{0}};
            append(packet, wheel, scroll);
        }
    }
    if (input == InputAction::release) append(packet, release);
    if (input == InputAction::keepAlive) append(packet, keepAlive);
    auto result = env->NewByteArray(static_cast<jsize>(packet.size()));
    if (result) env->SetByteArrayRegion(result, 0, static_cast<jsize>(packet.size()),
                                       reinterpret_cast<const jbyte*>(packet.data()));
    return result;
}

extern "C" JNIEXPORT jlong JNICALL Java_com_fw3_transfer_viewer_ViewerActivity_createTouchInput(
        JNIEnv*, jclass) {
    return reinterpret_cast<jlong>(new TouchInput);
}

extern "C" JNIEXPORT void JNICALL Java_com_fw3_transfer_viewer_ViewerActivity_destroyTouchInput(
        JNIEnv*, jclass, jlong handle) {
    delete reinterpret_cast<TouchInput*>(handle);
}

extern "C" JNIEXPORT jlong JNICALL Java_com_fw3_transfer_viewer_ViewerActivity_updateTouchInput(
        JNIEnv*, jclass, jlong handle, jint action, jint fingers, jfloat x, jfloat y, jfloat secondX, jfloat secondY,
        jint width, jint height, jfloat slop, jboolean mouse, jlong time) {
    return reinterpret_cast<TouchInput*>(handle)->update(static_cast<TouchAction>(action),
        fingers, x, y, secondX, secondY, width, height, slop, mouse, time);
}

extern "C" JNIEXPORT void JNICALL Java_com_fw3_transfer_viewer_ViewerActivity_centerTouchInput(
        JNIEnv*, jclass, jlong handle) {
    reinterpret_cast<TouchInput*>(handle)->center();
}
