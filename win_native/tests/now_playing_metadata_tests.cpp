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
    require(same_artwork_track(0,0) && same_artwork_track(0xffffffff,0xffffffff));
    require(!same_artwork_track(-1,-1) && !same_artwork_track(100,101));
}
