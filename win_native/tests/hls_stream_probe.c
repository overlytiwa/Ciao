/* SPDX-License-Identifier: MIT
 * CPU-only diagnostic using the production FFmpeg build and input options.
 * Run: hls_stream_probe.exe URL [legacy-extension-check: 0|1]
 * Logs can contain signed URLs; keep real-media diagnostics private. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/log.h>
#include "airplay_media_options.h"

static int deadline(void *opaque) {
    return GetTickCount64() >= *(ULONGLONG *) opaque;
}
static int failed(int result, const char *stage) {
    if (result >= 0) return 0;
    char message[AV_ERROR_MAX_STRING_SIZE];
    av_strerror(result, message, sizeof(message));
    printf("FAIL %s code=%d %s\n", stage, result, message);
    return 1;
}
static AVCodecContext *decoder(AVFormatContext *input, int index) {
    if (index < 0) return NULL;
    const AVCodec *codec = avcodec_find_decoder(input->streams[index]->codecpar->codec_id);
    if (!codec) return NULL;
    AVCodecContext *result = avcodec_alloc_context3(codec);
    if (!result) return NULL;
    if (failed(avcodec_parameters_to_context(result, input->streams[index]->codecpar), "decoder parameters") ||
        failed(avcodec_open2(result, codec, NULL), "decoder open")) avcodec_free_context(&result);
    return result;
}
static void decode(AVCodecContext *codec, AVPacket *packet, AVFrame *frame, int *count) {
    if (!codec || avcodec_send_packet(codec, packet) < 0) return;
    while (avcodec_receive_frame(codec, frame) >= 0) {
        ++*count;
        av_frame_unref(frame);
    }
}
int main(int argc, char **argv) {
    if (argc < 2 || argc > 3) return 2;
    av_log_set_level(AV_LOG_DEBUG);
    avformat_network_init();
    ULONGLONG limit = GetTickCount64() + 90000;
    AVFormatContext *input = avformat_alloc_context();
    if (!input) return 1;
    input->interrupt_callback.callback = deadline;
    input->interrupt_callback.opaque = &limit;
    AVDictionary *options = NULL;
    ciao_airplay_media_options(&options);
    if (argc == 3) av_dict_set(&options, "extension_picky", argv[2], 0);
    if (strncmp(argv[1], "http://", 7) && strncmp(argv[1], "https://", 8))
        av_dict_set(&options, "protocol_whitelist", "file,http,https,tcp,tls,crypto,data", 0);
    int result = avformat_open_input(&input, argv[1], NULL, &options);
    av_dict_free(&options);
    if (failed(result, "open input")) return 1;
    printf("OPEN format=%s streams=%u\n", input->iformat->name, input->nb_streams);
    result = avformat_find_stream_info(input, NULL);
    if (failed(result, "stream info")) return 1;
    int vi = av_find_best_stream(input, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    int ai = av_find_best_stream(input, AVMEDIA_TYPE_AUDIO, -1, vi, NULL, 0);
    printf("INFO streams=%u video=%d audio=%d\n", input->nb_streams, vi, ai);
    for (unsigned int i = 0; i < input->nb_streams; ++i) {
        AVCodecParameters *p = input->streams[i]->codecpar;
        printf("STREAM %u type=%d codec=%s width=%d height=%d\n", i, p->codec_type, avcodec_get_name(p->codec_id), p->width, p->height);
        if ((int) i != vi && (int) i != ai) input->streams[i]->discard = AVDISCARD_ALL;
    }
    if (vi < 0 && ai < 0) return 1;
    AVCodecContext *video = decoder(input, vi), *audio = decoder(input, ai);
    AVPacket *packet = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    int video_frames = 0, audio_frames = 0;
    if (!packet || !frame) return 1;
    for (int i = 0; i < 2000 && GetTickCount64() < limit; ++i) {
        result = av_read_frame(input, packet);
        if (result < 0) break;
        if (packet->stream_index == vi) decode(video, packet, frame, &video_frames);
        if (packet->stream_index == ai) decode(audio, packet, frame, &audio_frames);
        av_packet_unref(packet);
        if ((vi < 0 || video_frames >= 5) && (ai < 0 || audio_frames >= 1)) break;
    }
    decode(video, NULL, frame, &video_frames);
    decode(audio, NULL, frame, &audio_frames);
    printf("DECODE video_frames=%d audio_frames=%d\n", video_frames, audio_frames);
    av_frame_free(&frame);
    av_packet_free(&packet);
    avcodec_free_context(&video);
    avcodec_free_context(&audio);
    avformat_close_input(&input);
    return (vi < 0 || video_frames >= 3) && (ai < 0 || audio_frames >= 1) ? 0 : 1;
}
