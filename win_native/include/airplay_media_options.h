/* SPDX-License-Identifier: MIT */
#ifndef CIAO_AIRPLAY_MEDIA_OPTIONS_H
#define CIAO_AIRPLAY_MEDIA_OPTIONS_H
#include <libavutil/dict.h>

static inline void ciao_airplay_media_options(AVDictionary **options) {
    av_dict_set(options, "rw_timeout", "10000000", 0);
    av_dict_set(options, "tls_verify", "1", 0);
    av_dict_set(options, "analyzeduration", "1000000", 0);
    av_dict_set(options, "probesize", "1048576", 0);
    av_dict_set(options, "protocol_whitelist", "http,https,tcp,tls,crypto,data", 0);
    av_dict_set(options, "allowed_extensions", "ALL", 0);
    /* YouTube's expanded HLS segments end in /govp/.../gosq/..., without a
       filename extension. Restrict protocols above; detect segment format
       from the media bytes instead of requiring a suffix on the URL. */
    av_dict_set(options, "extension_picky", "0", 0);
}
#endif
