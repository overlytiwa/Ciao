// SPDX-License-Identifier: MIT
#include "ciao_now_playing_metadata.h"
#include <cstdlib>
#include <iostream>
#include <vector>

namespace {
    void require(bool result) {
        if(!result) { std::cerr<<"Now Playing metadata check failed\n"; std::exit(1); }
    }
}

int main() {
    using namespace ciao::now_playing;
    std::vector<std::uint8_t> payload{
        'm','l','i','t',0,0,0,32,
        'm','i','n','m',0,0,0,4,'S','o','n','g',
        'a','s','a','r',0,0,0,3,'A',0,'B',
        'a','s','a','l',0,0,0,1,'C'
    };
    auto fields=track(payload);
    require(fields && (*fields)[0]=="Song" && (*fields)[1]=="AB" && (*fields)[2]=="C");
    payload[15]=255;
    require(!track(payload));
    payload[15]=4;
    payload.pop_back();
    require(!track(payload));
    const std::uint32_t start=0xffff1000;
    auto progress=timing(start,start+44100u*3,start+44100u*90);
    require(progress && (*progress)[0]==3000 && (*progress)[1]==90000);
    require(!timing(90,80,100));
    require(match_artwork({0,10},{0,11})==artwork_source::rtp);
    require(match_artwork({100,10},{101,11})==artwork_source::none);
    require(match_artwork({-1,10},{900,11})==artwork_source::adjacent);
    require(match_artwork({-1,10},{-1,9})==artwork_source::none);
    require(match_artwork({-1,10},{-1,12})==artwork_source::none);
    require(match_artwork({-1,-1},{-1,-1})==artwork_source::none);
    // An identifierless cover posted immediately after the current track,
    // or immediately before the first title, can use same-stream request order.
    require(match_artwork({-1,20},{-1,21})==artwork_source::adjacent);
    require(match_artwork({-1,20},{-1,19},true)==artwork_source::adjacent);
    require(match_artwork({-1,20},{-1,19},false)==artwork_source::none);
    require(match_artwork({-1,20},{-1,18},true)==artwork_source::none);
    require(match_artwork({400,20},{399,19},true)==artwork_source::none);
    require(match_artwork({400,20},{400,19})==artwork_source::rtp);
    require(same_track_metadata({"Song","Artist","Album"},{"Song","Artist",""}));
    require(!same_track_metadata({"Song","Artist","Album"},{"Song","Someone else","Album"}));
    require(!same_track_metadata({"Song","Artist","Album"},{"Song","Artist","Another edition"}));
}
