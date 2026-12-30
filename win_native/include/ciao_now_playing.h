// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>

namespace ciao::now_playing {
    void append_tray_menu(void *menu);
    bool handle_tray_menu(unsigned item);
    void begin(const void *session,bool audio_only);
    void clear();
    void end(const void *session);
    void on_packet(const void *session,std::uint32_t rtp_timestamp);
    void on_metadata(const void *session,const void *data,int size,std::int64_t time,std::int64_t sequence);
    void on_artwork(const void *session,const void *data,int size,std::int64_t time,std::int64_t sequence);
    void on_progress(const void *session,std::uint32_t start,std::uint32_t position,std::uint32_t end);
    void on_now_playing(const void *session,const char *const text[3],const char *id,const void *image,
                        std::uint64_t length,bool has_artwork,bool replace,double position,double duration,double rate,int state,std::int64_t sequence);
}
