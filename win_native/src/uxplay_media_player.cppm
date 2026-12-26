// SPDX-License-Identifier: MIT
module;
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavcodec/bsf.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include "airplay_media_options.h"
}
export module uxplay_media_player;
import std;
import uxplay_clock;
import uxplay_log;
import uxplay_media_types;
import uxplay_video_decoder;
import uxplay_media_engine;

export namespace uxplay {
struct media_playback_state { double duration=0,position=0;float rate=1;bool ready=false,ended=false; };
// Native non-mirroring AirPlay player. FFmpeg handles HTTP/HLS demuxing;
// encoded video goes through the existing hardware decoder/D3D11 engine.
class media_player {
    media_engine &engine;
    std::string location;
    float initial_position=0;
    bool prefer_sdr=false;
    std::function<void()> on_ended;
    std::atomic<bool> stopping{false},paused{false},ready{false},ended{false};
    std::atomic<double> requested_seek{-1},duration{0},position{0};
    std::atomic<std::int64_t> network_deadline{0};
    std::thread worker;
    struct resources {
        AVFormatContext *input=nullptr;AVBSFContext *filter=nullptr;
        AVCodecContext *audio=nullptr;SwrContext *resampler=nullptr;
        AVPacket *packet=av_packet_alloc(),*video=av_packet_alloc();AVFrame *frame=av_frame_alloc();
        ~resources(){avformat_close_input(&input);av_bsf_free(&filter);avcodec_free_context(&audio);swr_free(&resampler);av_packet_free(&packet);av_packet_free(&video);av_frame_free(&frame);}
    };
    static void require(int value,char const *stage) {
        if(value<0){char error[AV_ERROR_MAX_STRING_SIZE]{};av_strerror(value,error,sizeof(error));throw std::runtime_error(std::format("{}: {}",stage,error));}
    }
    void run() {
        try {
            av_log_set_level(AV_LOG_WARNING);
            if(!location.starts_with("http://") && !location.starts_with("https://"))throw std::runtime_error("AirPlay media must use HTTP or HTTPS");
            resources r;if(!r.packet || !r.video || !r.frame)throw std::bad_alloc{};
            r.input=avformat_alloc_context();if(!r.input)throw std::bad_alloc{};
            r.input->interrupt_callback={[](void *opaque)->int{auto *self=static_cast<media_player*>(opaque);return self->stopping.load() || clock::now_ns()>self->network_deadline.load()?1:0;},this};
            AVDictionary *options=nullptr;
            ciao_airplay_media_options(&options);
            network_deadline.store(clock::now_ns()+45*clock::ns_per_second);
            int opened=avformat_open_input(&r.input,location.c_str(),nullptr,&options);av_dict_free(&options);require(opened,"Open AirPlay media");
            network_deadline.store(clock::now_ns()+30*clock::ns_per_second);
            require(avformat_find_stream_info(r.input,nullptr),"Read media streams");
            int vi=av_find_best_stream(r.input,AVMEDIA_TYPE_VIDEO,-1,-1,nullptr,0);
            if(prefer_sdr) {
                std::int64_t best=std::numeric_limits<std::int64_t>::min();
                for(unsigned int i=0;i<r.input->nb_streams;++i) {
                    auto *p=r.input->streams[i]->codecpar;
                    if(p->codec_type!=AVMEDIA_TYPE_VIDEO || (p->codec_id!=AV_CODEC_ID_H264 && p->codec_id!=AV_CODEC_ID_HEVC))continue;
                    bool hdr=p->color_trc==AVCOL_TRC_SMPTE2084 || p->color_trc==AVCOL_TRC_ARIB_STD_B67;
                    bool light=std::max(p->width,p->height)<=1920 && std::min(p->width,p->height)<=1080;
                    std::int64_t score=(hdr?0:4'000'000'000LL)+(p->codec_id==AV_CODEC_ID_H264?2'000'000'000LL:0)+(light?1'000'000'000LL:0)+static_cast<std::int64_t>(p->width)*p->height;
                    if(score>best){best=score;vi=static_cast<int>(i);}
                }
            }
            int ai=av_find_best_stream(r.input,AVMEDIA_TYPE_AUDIO,-1,vi,nullptr,0);
            for(unsigned int i=0;i<r.input->nb_streams;++i)
                if(static_cast<int>(i)!=vi && static_cast<int>(i)!=ai)r.input->streams[i]->discard=AVDISCARD_ALL;
            if(vi<0 && ai<0)throw std::runtime_error(std::format("No supported media streams (streams={}, video={}, audio={})",r.input->nb_streams,vi,ai));
            video_codec codec=video_codec::h264;
            if(vi>=0) {
                auto *parameters=r.input->streams[vi]->codecpar;
                if(parameters->codec_id!=AV_CODEC_ID_H264 && parameters->codec_id!=AV_CODEC_ID_HEVC)throw std::runtime_error("This AirPlay video codec is not supported");
                codec=parameters->codec_id==AV_CODEC_ID_HEVC?video_codec::h265:video_codec::h264;
                require(av_bsf_alloc(av_bsf_get_by_name(codec==video_codec::h264?"h264_mp4toannexb":"hevc_mp4toannexb"),&r.filter),"Create video filter");
                require(avcodec_parameters_copy(r.filter->par_in,parameters),"Copy video format");
                r.filter->time_base_in=r.input->streams[vi]->time_base;require(av_bsf_init(r.filter),"Initialize video filter");
                engine.video_configure(media_source::airplay,codec,parameters->width,parameters->height);
                engine.media_color(static_cast<int>(parameters->color_trc),static_cast<int>(parameters->color_primaries),static_cast<int>(parameters->color_space),static_cast<int>(parameters->color_range));
                log::info("AirPlay media: {} {}x{}, transfer {} primaries {} range {}, SDR preference {}",codec==video_codec::h264?"H.264":"HEVC",parameters->width,parameters->height,
                    static_cast<int>(parameters->color_trc),static_cast<int>(parameters->color_primaries),static_cast<int>(parameters->color_range),prefer_sdr);
            }
            if(ai>=0) {
                auto *parameters=r.input->streams[ai]->codecpar;
                auto *decoder=avcodec_find_decoder(parameters->codec_id);
                if(!decoder)throw std::runtime_error("This AirPlay audio codec is not supported");
                r.audio=avcodec_alloc_context3(decoder);if(!r.audio)throw std::bad_alloc{};
                require(avcodec_parameters_to_context(r.audio,parameters),"Copy audio format");
                r.audio->pkt_timebase=r.input->streams[ai]->time_base;
                require(avcodec_open2(r.audio,decoder,nullptr),"Open audio decoder");
            }
            double total=r.input->duration>0?static_cast<double>(r.input->duration)/AV_TIME_BASE:0;
            duration.store(total);
            if(initial_position<=-1)requested_seek.store((-initial_position-1)*total);
            else if(initial_position>0)requested_seek.store(initial_position);
            double stream_start=r.input->start_time==AV_NOPTS_VALUE?0:static_cast<double>(r.input->start_time)/AV_TIME_BASE;
            std::optional<std::int64_t> origin;
            double discard_audio_before=-1;
            int output_rate=0,input_rate=0,input_format=-1;
            auto timestamp=[&](std::int64_t pts,AVRational tb) {
                double seconds=pts==AV_NOPTS_VALUE?position.load()+stream_start:pts*av_q2d(tb);
                if(!origin)origin=clock::now_ns()+180*clock::ns_per_ms-static_cast<std::int64_t>(seconds*clock::ns_per_second);
                return *origin+static_cast<std::int64_t>(seconds*clock::ns_per_second);
            };
            auto pace=[&](std::int64_t target) {
                while(!stopping.load() && target-clock::now_ns()>120*clock::ns_per_ms) {
                    if(paused.load() || requested_seek.load()>=0)return;
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
            };
            ready.store(true);
            while(!stopping.load()) {
                if(paused.load()) {
                    auto before=clock::now_ns();
                    while(paused.load() && !stopping.load())std::this_thread::sleep_for(std::chrono::milliseconds(10));
                    if(origin)*origin+=clock::now_ns()-before;
                }
                double seek=requested_seek.exchange(-1);
                if(seek>=0) {
                    int seek_stream=vi>=0?vi:ai;
                    auto seek_stamp=av_rescale_q(static_cast<std::int64_t>((seek+stream_start)*AV_TIME_BASE),AV_TIME_BASE_Q,r.input->streams[seek_stream]->time_base);
                    log::info("AirPlay media seek: {:.3f} seconds",seek);
                    int result=av_seek_frame(r.input,seek_stream,seek_stamp,AVSEEK_FLAG_BACKWARD);
                    log::info("AirPlay seek: demuxer reset {}",result);
                    if(result<0 && seek<position.load()) {
                        // A non-seekable stream cannot rewind. Keep the actual playback position.
                        log::warning("AirPlay media: this stream cannot seek backwards to {:.3f} seconds",seek);
                        continue;
                    }
                    if(result<0)
                        log::warning("AirPlay media: stream is not seekable; decoding forward to {:.3f} seconds",seek);
                    if(r.filter)av_bsf_flush(r.filter);if(r.audio)avcodec_flush_buffers(r.audio);
                    swr_free(&r.resampler);output_rate=0;
                    origin=clock::now_ns()+180*clock::ns_per_ms-static_cast<std::int64_t>((seek+stream_start)*clock::ns_per_second);
                    position.store(seek);
                    discard_audio_before=seek+stream_start;
                    // Decode reference frames but do not display them before the requested time.
                    // This also works when the demuxer cannot seek and must read from the start.
                    engine.media_seek(*origin+static_cast<std::int64_t>((seek+stream_start)*clock::ns_per_second));
                }
                network_deadline.store(clock::now_ns()+12*clock::ns_per_second);
                int result=av_read_frame(r.input,r.packet);
                if(result==AVERROR_EOF)break;
                require(result,"Read AirPlay media");
                auto *stream=r.input->streams[r.packet->stream_index];
                std::int64_t target=timestamp(r.packet->pts==AV_NOPTS_VALUE?r.packet->dts:r.packet->pts,stream->time_base);
                pace(target);if(stopping.load()){av_packet_unref(r.packet);break;}
                double shown=std::max(0.0,static_cast<double>(target-origin.value_or(target))/clock::ns_per_second-stream_start);
                position.store(std::max(shown,discard_audio_before>=0?discard_audio_before-stream_start:0.0));
                if(r.packet->stream_index==vi) {
                    require(av_bsf_send_packet(r.filter,r.packet),"Filter media video");
                    while(av_bsf_receive_packet(r.filter,r.video)>=0) {
                        auto pts=timestamp(r.video->pts==AV_NOPTS_VALUE?r.video->dts:r.video->pts,r.filter->time_base_out);
                        // A seek may need seconds of reference-frame preroll.
                        // Bound input rather than overflowing/resetting the decoder.
                        while(!stopping.load() && !paused.load() && requested_seek.load()<0 && engine.video_pending_units(media_source::airplay)>=64)
                            std::this_thread::sleep_for(std::chrono::milliseconds(2));
                        if(stopping.load() || requested_seek.load()>=0){av_packet_unref(r.video);break;}
                        engine.video_access_unit(media_source::airplay,{r.video->data,static_cast<std::size_t>(r.video->size)},pts,clock::now_ns());
                        av_packet_unref(r.video);
                    }
                } else if(r.packet->stream_index==ai) {
                    auto audio_pts=r.packet->pts==AV_NOPTS_VALUE?r.packet->dts:r.packet->pts;
                    if(discard_audio_before>=0 && audio_pts!=AV_NOPTS_VALUE && audio_pts*av_q2d(stream->time_base)<discard_audio_before) {
                        av_packet_unref(r.packet);continue;
                    }
                    require(avcodec_send_packet(r.audio,r.packet),"Decode media audio");
                    while(avcodec_receive_frame(r.audio,r.frame)>=0) {
                        int rate=engine.audio_sample_rate();
                        if(!r.resampler || rate!=output_rate || r.frame->sample_rate!=input_rate || r.frame->format!=input_format) {
                            swr_free(&r.resampler);AVChannelLayout stereo=AV_CHANNEL_LAYOUT_STEREO;
                            require(swr_alloc_set_opts2(&r.resampler,&stereo,AV_SAMPLE_FMT_FLT,rate,&r.frame->ch_layout,static_cast<AVSampleFormat>(r.frame->format),r.frame->sample_rate,0,nullptr),"Create media resampler");
                            require(swr_init(r.resampler),"Initialize media resampler");output_rate=rate;input_rate=r.frame->sample_rate;input_format=r.frame->format;
                        }
                        int capacity=swr_get_out_samples(r.resampler,r.frame->nb_samples);require(capacity,"Size media audio");
                        std::vector<float> samples(static_cast<std::size_t>(capacity)*2);auto *output=reinterpret_cast<std::uint8_t*>(samples.data());
                        auto delay=swr_get_delay(r.resampler,clock::ns_per_second);
                        int count=swr_convert(r.resampler,&output,capacity,const_cast<std::uint8_t const**>(r.frame->extended_data),r.frame->nb_samples);require(count,"Resample media audio");
                        samples.resize(static_cast<std::size_t>(count)*2);
                        auto pts=timestamp(r.frame->best_effort_timestamp,stream->time_base)-delay;
                        engine.media_pcm(samples,rate,pts);av_frame_unref(r.frame);
                    }
                }
                av_packet_unref(r.packet);
            }
            // Let the final scheduled samples reach the devices before ending.
            if(!stopping.load())std::this_thread::sleep_for(std::chrono::milliseconds(350));
        } catch(std::exception const &problem) {
            if(!stopping.load()){log::error("AirPlay media: {}",problem.what());engine.notify(L"AirPlay video",L"This stream could not be played. Try Prefer SDR video, then reconnect. Open the log for the exact playback error.");}
        }
        ready.store(false);ended.store(true);engine.video_stop(media_source::airplay);engine.audio_stop(media_source::airplay);
        if(on_ended)on_ended();
    }
public:
    media_player(media_engine &target,std::string url,float start,std::function<void()> ended_callback={},bool request_sdr=false):engine(target),location(std::move(url)),initial_position(start),prefer_sdr(request_sdr),on_ended(std::move(ended_callback)),worker([this]{run();}){}
    ~media_player(){stopping.store(true);if(worker.joinable())worker.join();}
    media_player(media_player const&)=delete;media_player &operator=(media_player const&)=delete;
    void set_rate(float rate){paused.store(rate==0);}
    void seek(double seconds){requested_seek.store(std::max(seconds,0.0));}
    media_playback_state playback()const{return {duration.load(),position.load(),paused.load()?0.0F:1.0F,ready.load(),ended.load()};}
};
}
