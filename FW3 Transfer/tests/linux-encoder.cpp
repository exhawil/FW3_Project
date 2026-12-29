// Build with Linux/encoder.cpp and the host FFmpeg, VA-API and PipeWire libraries.
#include "../Linux/host.hpp"
#include "../remote_video_datagram.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <spa/param/video/raw.h>
extern "C" {
#include <libavcodec/avcodec.h>
}

using namespace fw3::transfer::linux_host;
namespace wire=fw3::transfer::remote::video_datagram;
static void require(bool ok) { if (!ok) throw std::runtime_error("H.264 recovery check failed"); }

// Start from an empty decoder, with no parameter sets or earlier references.
struct Reader {
    AVCodecContext* ctx=avcodec_alloc_context3(avcodec_find_decoder(AV_CODEC_ID_H264));
    AVFrame* frame=av_frame_alloc();
    AVPacket* packet=av_packet_alloc();
    Reader() {
        require(ctx && frame && packet);
        ctx->thread_count=1;
        require(avcodec_open2(ctx,ctx->codec,nullptr)>=0);
    }
    ~Reader(){av_packet_free(&packet); av_frame_free(&frame); avcodec_free_context(&ctx);}
    void verify(std::span<const char> bytes, int gray, Dimensions size){
        av_packet_unref(packet);
        require(av_new_packet(packet,static_cast<int>(bytes.size()))==0);
        std::memcpy(packet->data,bytes.data(),bytes.size());
        require(avcodec_send_packet(ctx,packet)==0 && avcodec_receive_frame(ctx,frame)==0);
        require(frame->width==int(size.width) && frame->height==int(size.height));
        const int expected=16+(gray*219+127)/255;
        require(std::abs(int(frame->data[0][0])-expected)<8);
        av_frame_unref(frame);
    }
};

static void run(Dimensions size,unsigned fps){
    Frame frame{};
    frame.size=size;
    frame.stride=size.width*4;
    frame.format=SPA_VIDEO_FORMAT_BGRx;
    frame.pixels.resize(frame.stride*size.height+64);
    auto create=[&]{return std::make_unique<Encoder>(size,remote::defaultVideoRate,fps);};
    auto encoder=create();
    auto fill=[&](int gray){
        std::ranges::fill(frame.pixels,static_cast<unsigned char>(gray));
        ++frame.sequence;
        frame.captured=Clock::now();
    };
    auto encode=[&]{
        auto packet=encoder->encode(frame);
        if(!packet)packet=encoder->drain_due(Clock::time_point::max());
        require(packet && packet->sequence==frame.sequence && packet->captured==frame.captured);
        return packet->bytes;
    };
    fill(72);
    require(wire::is_key_frame(encode(),true));
    std::vector<double> rebuild,reuse;
    for(int pass=0;pass<12;++pass){
        const bool reset=pass%4==0 || pass%4==3;
        // Include repeated requests for the last captured screen.
        const int gray=pass%2 ? 165 : 72;
        if(pass%3!=0)fill(gray);
        const int actual=frame.pixels.front();
        const auto start=Clock::now();
        if(reset)encoder=create();
        else {encoder->request_key_frame();encoder->request_key_frame();}
        const auto packet=encoder->encode(frame);
        require(packet && packet->sequence==frame.sequence && wire::is_key_frame(packet->bytes,true));
        auto elapsed=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        (reset?rebuild:reuse).push_back(elapsed);
        Reader viewer;
        viewer.verify(packet->bytes,actual,size);
        fill(actual+1);
        const auto next=encode();
        require(!wire::is_key_frame(next));
        viewer.verify(next,actual+1,size);
    }
    auto median=[](auto samples){
        std::ranges::sort(samples);
        return (samples[2]+samples[3])/2;
    };
    std::printf("PASS %up%u independent IDR and successor, 6 pairs median rebuild %.2f ms reuse %.2f ms\n",
                size.height,fps,median(rebuild),median(reuse));
}
int main() try {
    run({1920,1080},30);
    run({1920,1080},60);
    run({3840,2160},60);
} catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
