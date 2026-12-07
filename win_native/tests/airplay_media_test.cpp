// SPDX-License-Identifier: MIT
// An isolated real AirPlay HTTP receiver, without discovery or installation.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdio>
extern "C" {
#include "raop.h"
}
import std;
import uxplay_log;
import uxplay_clock;
import uxplay_media_types;
import uxplay_media_engine;
import uxplay_media_player;
using namespace uxplay;
struct test_session {
    media_engine *engine=nullptr;
    bool prefer_sdr=false;
    std::unique_ptr<media_player> player;
    std::atomic<bool> played=false,paused=false,sought=false,stopped=false;
    std::atomic<std::uint64_t> decoded{0},presented{0},before_seek{0};
};
static void line(void *,int,char const *text){std::println("{}",text);std::fflush(stdout);}
int main(int argc,char **argv) {
    if(argc<3){std::println("airplay_media_test <port> <pair-key-path> [seconds]");return 2;}
    log::install_sink([](int level,char const *text){line(nullptr,level,text);},log::level::info);
    engine_settings settings;settings.window_title=L"Ciao AirPlay media test";settings.mode=performance_mode::quality;
    auto created=media_engine::create(settings,{});if(!created){std::println("{}",created.error().describe());return 1;}
    (*created)->set_volume(media_source::airplay,0.001);
    test_session state;state.engine=created->get();state.prefer_sdr=argc>4 && std::string_view{argv[4]}=="sdr";
    raop_callbacks_t callbacks{};callbacks.cls=&state;
    callbacks.audio_process=[](void*,raop_ntp_t*,audio_decode_struct*){};
    callbacks.video_process=[](void*,raop_ntp_t*,video_decode_struct*){};
    callbacks.on_video_play=[](void *data,char const *url,float start){auto &s=*static_cast<test_session*>(data);s.player=std::make_unique<media_player>(*s.engine,url,start,std::function<void()>{},s.prefer_sdr);s.played.store(true);};
    callbacks.on_video_rate=[](void *data,float rate){auto &s=*static_cast<test_session*>(data);if(s.player)s.player->set_rate(rate);if(rate==0)s.paused.store(true);};
    callbacks.on_video_scrub=[](void *data,float pos){auto &s=*static_cast<test_session*>(data);s.before_seek.store(s.engine->statistics(media_source::airplay).decoded);if(s.player)s.player->seek(pos);s.sought.store(true);};
    callbacks.on_video_stop=[](void *data){auto &s=*static_cast<test_session*>(data);auto stats=s.engine->statistics(media_source::airplay);s.decoded.store(stats.decoded);s.presented.store(stats.presented);s.player.reset();s.stopped.store(true);};
    callbacks.on_video_acquire_playback_info=[](void *data,playback_info_t *info){auto &s=*static_cast<test_session*>(data);*info={};if(s.player){auto p=s.player->playback();info->duration=p.ended?-1:p.duration;info->seek_start=0;info->seek_duration=p.duration;info->position=p.position;info->rate=p.rate;info->ready_to_play=p.ready;info->playback_likely_to_keep_up=p.ready;}};
    callbacks.get_custom_profile=[](void*,char const **profile){*profile="AVC:1080,720,480,0";};
    auto *server=raop_init(&callbacks);if(!server)return 1;
    raop_set_log_level(server,4);raop_set_log_callback(server,line,nullptr);
    if(raop_init2(server,0,"02:00:00:00:00:01",argv[2]))return 1;
    dnssd_t discovery{};char name[]="Ciao media test";char mac[]={2,0,0,0,0,1};
    discovery.name=name;discovery.name_len=static_cast<int>(sizeof(name)-1);discovery.hw_addr=mac;discovery.hw_addr_len=6;
    discovery.features1=(1u<<0)|(1u<<4)|(1u<<7)|(1u<<9);raop_set_dnssd(server,&discovery);
    auto port=static_cast<unsigned short>(std::stoi(argv[1]));
    if(raop_start_httpd(server,&port)<0){raop_destroy(server);return 1;}raop_set_port(server,port);
    std::println("READY AirPlay HTTP {}",port);std::fflush(stdout);
    int seconds=argc>3?std::stoi(argv[3]):60;
    for(int i=0;i<seconds*10 && !state.stopped.load();++i)std::this_thread::sleep_for(std::chrono::milliseconds(100));
    raop_stop_httpd(server);state.player.reset();raop_destroy(server);
    bool okay=state.played.load() && state.paused.load() && state.sought.load() && state.stopped.load() && state.decoded.load()>30 && state.decoded.load()>state.before_seek.load()+10 && state.presented.load()>20;
    std::println("{} AirPlay HTTP/HLS: played={} paused={} sought={} stopped={} decoded={} presented={}",okay?"PASS":"FAIL",state.played.load(),state.paused.load(),state.sought.load(),state.stopped.load(),state.decoded.load(),state.presented.load());
    return okay?0:1;
}
