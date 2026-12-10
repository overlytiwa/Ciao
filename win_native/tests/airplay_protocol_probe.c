/* SPDX-License-Identifier: MIT
 * Real protocol core with a stub player: no discovery, GPU or internet. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "raop.h"
#include "native_media.h"

typedef struct {
    volatile LONG stopped;
    int played;
    float position;
} test_state;

static void audio(void *cls, raop_ntp_t *ntp, audio_decode_struct *data) {
    (void) cls; (void) ntp; (void) data;
}
static void video(void *cls, raop_ntp_t *ntp, video_decode_struct *data) {
    (void) cls; (void) ntp; (void) data;
}
static void play(void *cls, const char *url, float position) {
    test_state *state = cls;
    state->played = 1;
    state->position = position;
    printf("PLAY %s\n", url);
    fflush(stdout);
}
static void stop(void *cls) {
    test_state *state = cls;
    InterlockedExchange(&state->stopped, 1);
}
static void info(void *cls, playback_info_t *result) {
    test_state *state = cls;
    memset(result, 0, sizeof(*result));
    if (!state->played) {
        /* Exercise the shipped backend's actual pre-player state, rather
           than assuming that the receiver is ready before FCUP finishes. */
        native_media_playback pending;
        native_media_url_info(&pending);
        result->duration = pending.ended ? -1 : pending.duration;
        result->position = pending.position;
        result->rate = pending.rate;
        result->ready_to_play = pending.ready;
        result->playback_buffer_empty = !pending.ready;
        return;
    }
    result->ready_to_play = state->played != 0;
    result->duration = 20;
    result->position = state->position;
    result->rate = 1;
}
static void log_line(void *cls, int level, const char *message) {
    (void) cls; (void) level;
    puts(message);
}

int main(int argc, char **argv) {
    if (argc != 2) return 1;
    test_state state = {0};
    raop_callbacks_t callbacks = {0};
    callbacks.cls = &state;
    callbacks.audio_process = audio;
    callbacks.video_process = video;
    callbacks.on_video_play = play;
    callbacks.on_video_stop = stop;
    callbacks.on_video_acquire_playback_info = info;
    raop_t *server = raop_init(&callbacks);
    if (!server) return 1;
    raop_set_log_callback(server, log_line, NULL);
    raop_set_log_level(server, 3);
    if (raop_init2(server, 0, "02:00:00:00:00:01", argv[1])) return 1;
    dnssd_t discovery = {0};
    char name[] = "Ciao protocol test";
    char mac[] = {2, 0, 0, 0, 0, 1};
    discovery.name = name;
    discovery.name_len = (int) strlen(name);
    discovery.hw_addr = mac;
    discovery.hw_addr_len = 6;
    discovery.features1 = (1u << 0) | (1u << 4) | (1u << 7) | (1u << 9);
    raop_set_dnssd(server, &discovery);
    unsigned short port = 0;
    if (raop_start_httpd(server, &port) < 0) return 1;
    raop_set_port(server, port);
    printf("READY %u\n", port);
    fflush(stdout);
    for (int i = 0; i < 300 && !InterlockedCompareExchange(&state.stopped, 0, 0); ++i) Sleep(100);
    raop_stop_httpd(server);
    raop_destroy(server);
    return state.played && state.stopped ? 0 : 1;
}
