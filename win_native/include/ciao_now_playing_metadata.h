// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace ciao::now_playing {
    constexpr std::size_t text_capacity=1024;
    constexpr std::uint32_t art_capacity=6*1024*1024;
    using track_fields=std::array<std::string,3>; // title, artist, album

    inline std::uint32_t dmap_size(std::span<const std::uint8_t> field) {
        return (std::uint32_t{field[4]}<<24)|(std::uint32_t{field[5]}<<16)|
               (std::uint32_t{field[6]}<<8)|field[7];
    }

    inline std::optional<track_fields> track(std::span<const std::uint8_t> data) {
        if(data.size()<8 || data.size()>64*1024 ||
           std::string_view{reinterpret_cast<const char*>(data.data()),4}!="mlit" ||
           dmap_size(data)!=data.size()-8) return {};
        track_fields fields;
        for(data=data.subspan(8); !data.empty();) {
            if(data.size()<8) return {};
            auto size=dmap_size(data);
            if(size>data.size()-8) return {};
            std::string_view tag{reinterpret_cast<const char*>(data.data()),4};
            auto payload=data.subspan(8,size);
            for(std::size_t index=0; index<fields.size(); ++index) {
                constexpr std::array<std::string_view,3> tags{"minm","asar","asal"};
                if(tag!=tags[index]) continue;
                if(size>=text_capacity) break;
                fields[index].clear();
                for(auto value:payload) if(value>=32 && value!=127) fields[index]+=static_cast<char>(value);
            }
            data=data.subspan(8+size);
        }
        return fields;
    }

    enum class artwork_source : std::uint32_t { none, rtp, adjacent, inline_track };
    struct artwork_stamp { std::int64_t time=-1, sequence=-1; };

    inline artwork_source match_artwork(artwork_stamp track,artwork_stamp art) {
        if(track.time>=0 && art.time>=0)
            return track.time==art.time ? artwork_source::rtp : artwork_source::none;
        if(track.sequence>=0 && art.sequence>track.sequence && art.sequence-track.sequence==1)
            return artwork_source::adjacent;
        return artwork_source::none;
    }

    // An artwork-only update needs the source's track identifier. Complete
    // metadata and explicit replacement messages can bind an inline cover.
    inline bool accepts_inline_cover(bool same_id,bool changed_title,bool complete,bool replace,bool titled) {
        return (same_id && !changed_title) || complete || (replace && titled);
    }

    // Unsigned subtraction preserves elapsed time when the 44.1 kHz RTP clock wraps.
    inline std::optional<std::array<std::int32_t,2>> timing(std::uint32_t start,std::uint32_t current,std::uint32_t end) {
        auto position=current-start;
        auto duration=end-start;
        if(duration==0 || position>duration || duration>44100u*60*60*12) return {};
        return std::array<std::int32_t,2>{static_cast<std::int32_t>(std::uint64_t{position}*1000/44100),
                                         static_cast<std::int32_t>(std::uint64_t{duration}*1000/44100)};
    }
}
