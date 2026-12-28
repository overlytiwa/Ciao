// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>

namespace ciao::now_playing {
    void open_window(void *parent);
    void begin(bool audio_only);
    void clear();
    void on_packet(std::uint32_t rtp_timestamp);
    void on_metadata(const void *data,int size,std::int64_t rtp_timestamp);
    void on_artwork(const void *data,int size,std::int64_t rtp_timestamp);
    void on_progress(std::uint32_t start,std::uint32_t position,std::uint32_t end);
}
