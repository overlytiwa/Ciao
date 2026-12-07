// SPDX-License-Identifier: MIT
#include <cstdio>
#include <cstdlib>
#include <cstring>
extern "C" {
#include "raop.h"
}
int main() {
    auto *log=logger_init();if(!log)return 1;
    logger_set_callback(log,[](void*,int,char const *message){std::puts(message);},nullptr);
    char const *mixed="#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=9000000,RESOLUTION=3840x2160,CODECS=\"hvc1.2.4.L153.B0\",VIDEO-RANGE=PQ\nhdr.m3u8\n#EXT-X-STREAM-INF:BANDWIDTH=3000000,RESOLUTION=1920x1080,CODECS=\"avc1.640028\",VIDEO-RANGE=SDR\nsdr.m3u8\n";
    char *playlist=strdup(mixed);
    bool okay=filter_master_playlist(&playlist,"SDR AVC:1080,1080",log) && strstr(playlist,"sdr.m3u8") && !strstr(playlist,"hdr.m3u8");
    free(playlist);
    char const *audio_first="#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=3000000,RESOLUTION=1920x1080,CODECS=\"mp4a.40.2,avc3.640028\",VIDEO-RANGE=SDR\nsdr.m3u8\n#EXT-X-STREAM-INF:BANDWIDTH=9000000,RESOLUTION=3840x2160,CODECS=\"mp4a.40.2,hvc1.2.4.L153.B0\",VIDEO-RANGE=HLG\nhdr.m3u8\n";
    playlist=strdup(audio_first);
    okay=okay && filter_master_playlist(&playlist,"SDR AVC:1080,1080",log) && strstr(playlist,"sdr.m3u8") && !strstr(playlist,"hdr.m3u8");
    free(playlist);
    char const *hdr="#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=9000000,RESOLUTION=3840x2160,CODECS=\"hvc1.2.4.L153.B0\",VIDEO-RANGE=PQ\nhdr.m3u8\n";
    playlist=strdup(hdr);
    okay=okay && filter_master_playlist(&playlist,"SDR AVC:1080,1080",log) && !strcmp(playlist,hdr);
    free(playlist);logger_destroy(log);
    std::puts(okay?"PASS SDR variant preference and HDR-only fallback":"FAIL SDR filtering");return okay?0:1;
}
