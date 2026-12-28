// SPDX-License-Identifier: MIT
// Ciao's focused host bridge for the MirrorDock native media engine.
// Original AirPlay timestamp mapping and media calls retained from MirrorDock.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include "native_media.h"
#include "uxplay_version.h"
import std;
import uxplay_status;
import uxplay_log;
import uxplay_clock;
import uxplay_media_types;
import uxplay_media_engine;
import uxplay_media_player;
import uxplay_remote_control;
import uxplay_video_decoder;
import uxplay_audio_decoder;
import uxplay_system_tuning;
import uxplay_gpu_device;
import uxplay_video_window;
import uxplay_ui_text;
import uxplay_settings;
import uxplay_crash_report;

#include "ciao_display_color.h"
#include "ciao_now_playing.h"

namespace {
    using uxplay::media_source;
    std::unique_ptr<uxplay::media_engine> owner;
    std::atomic<int> receiver_view{0};
    std::atomic<bool> url_active{false};
    std::atomic<bool> prefer_sdr{false};
    std::mutex player_mutex;
    std::unique_ptr<uxplay::media_player> player;
    std::atomic<bool> wifi_setup_busy{false};
    std::thread wifi_setup_thread;
    std::atomic<uxplay::media_engine*> ready{nullptr};
    std::atomic<int> active_mode{NATIVE_MEDIA_MODE_BALANCED};
    native_media_event_callback event_callback = nullptr;
    void *event_data = nullptr;
    std::string failure_text;
    std::wstring log_path;
    HANDLE network_stopped = nullptr;
    std::mutex mapping_mutex;
    std::optional<std::int64_t> remote_offset;
    std::vector<std::string> early_warnings;
    void show_direct_connection(HWND parent) {
        std::wstring executable(32768,L'\0');
        DWORD length=GetModuleFileNameW(nullptr,executable.data(),static_cast<DWORD>(executable.size()));
        if(!length || length>=executable.size())return;
        executable.resize(length);
        auto folder=std::filesystem::path(executable).parent_path();
        auto helper=folder/L"direct_connection.ps1";
        std::error_code error;
        if(!std::filesystem::is_regular_file(helper,error) ||
           !std::filesystem::is_regular_file(folder/L"direct_connection.cs",error)) {
            MessageBoxW(parent,L"Install this version using Ciao Setup to include the direct connection helper.",
                L"Ciao direct connection",MB_OK|MB_ICONINFORMATION);return;
        }
        std::wstring system(32768,L'\0');
        length=GetSystemDirectoryW(system.data(),static_cast<UINT>(system.size()));
        if(!length || length>=system.size())return;
        system.resize(length);
        auto powershell=std::filesystem::path(system)/L"WindowsPowerShell\\v1.0\\powershell.exe";
        // The installer places the helper beside Ciao. Elevation is limited
        // to its local access point and a rule scoped to that subnet/program.
        std::wstring arguments=L"-NoProfile -STA -WindowStyle Hidden -ExecutionPolicy Bypass -File \""+
            helper.wstring()+L"\" -ParentProcessId "+std::to_wstring(GetCurrentProcessId());
        auto result=ShellExecuteW(parent,L"runas",powershell.c_str(),arguments.c_str(),folder.c_str(),SW_HIDE);
        if(reinterpret_cast<INT_PTR>(result)<=32)
            MessageBoxW(parent,L"The direct connection helper could not open. Allow the Windows prompt to start local Wi-Fi.",
                L"Ciao direct connection",MB_OK|MB_ICONINFORMATION);
    }
    void emit(native_media_event event) {
        if (event_callback) event_callback(event,event_data);
    }
    std::int64_t media_time(std::uint64_t local, std::uint64_t remote) {
        if(local) return static_cast<std::int64_t>(local);
        std::scoped_lock lock{mapping_mutex};
        if(!remote_offset) remote_offset=uxplay::clock::now_ns()-static_cast<std::int64_t>(remote);
        return static_cast<std::int64_t>(remote)+*remote_offset;
    }
    uxplay::performance_mode mode_from_number(int mode) {
        return mode==0?uxplay::performance_mode::quality:
               mode==2?uxplay::performance_mode::performance:uxplay::performance_mode::balanced;
    }
    void show_wireless_guide(HWND parent) {
        std::wstring executable(32768,L'\0');
        DWORD length=GetModuleFileNameW(nullptr,executable.data(),static_cast<DWORD>(executable.size()));
        if(length && length<executable.size()) {
            executable.resize(length);
            auto guide=std::filesystem::path(executable).parent_path()/L"WIFI-CONTROL.txt";
            std::error_code error;
            if(std::filesystem::is_regular_file(guide,error)) {
                auto result=ShellExecuteW(parent,L"open",guide.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
                if(reinterpret_cast<INT_PTR>(result)>32)return;
            }
        }
        MessageBoxW(parent,
            L"1. Connect USB and Trust this PC in Apple Devices.\n2. Start Screen Mirroring and wait for a visible live home screen.\n3. Select Mode > Control from PC. Enable Developer Mode and confirm it after restart if asked.\n4. Prove USB clicks and typing work.\n5. Set up Wi-Fi control, unplug, then switch Mirror > Control and test again.\n\nThe full WIFI-CONTROL.txt guide is included with Ciao Setup. Wireless control remains experimental.",
            L"Wi-Fi control guide",MB_OK|MB_ICONINFORMATION);
    }
    void explain_waiting_control(uxplay::media_engine &engine) {
        if(!IsWindowVisible(static_cast<HWND>(engine.window_handle())))
            engine.notify(L"Start Screen Mirroring first",
                L"Control is selected. Unlock the iPhone and start Control Center > Screen Mirroring > Ciao. Keep the live picture open while testing control. See Wi-Fi control guide in the tray menu.",
                uxplay::tray_command::wireless_guide);
    }
    uxplay::audio_codec codec_for(unsigned char kind) {
        switch(kind) {
            case 2:return uxplay::audio_codec::alac;
            case 4:return uxplay::audio_codec::aac_lc;
            case 8:return uxplay::audio_codec::aac_eld;
            default:return uxplay::audio_codec::pcm_s16le;
        }
    }
}

extern "C" int native_media_start(native_media_settings const *settings) {
    uxplay::log::install_sink(settings->log_callback,static_cast<uxplay::log::level>(settings->log_level));
    for(auto const &warning:early_warnings) uxplay::log::warning("{}",warning);
    early_warnings.clear();
    if(auto detected=uxplay::detect_ui_language();detected) uxplay::set_ui_language(detected->language);
    else uxplay::set_ui_language(uxplay::ui_language::english);
    event_callback=settings->event_callback;event_data=settings->event_user_data;
    log_path=uxplay::utf8_to_utf16(settings->log_path?settings->log_path:"");
    network_stopped=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    if(!network_stopped) {
        failure_text=uxplay::make_win32_failure("CreateEventW",GetLastError()).describe();
        return -1;
    }
    prefer_sdr.store(uxplay::settings::stored_number(L"prefer_sdr_video").value_or(0)!=0);
    for(auto const &display:ciao::display_colors())
        uxplay::log::info("display color: {} bits/channel {}, DXGI space {}; advanced color supported={} enabled={} query={}; Ciao output SDR",
            uxplay::utf16_to_utf8(display.name),display.bits,display.color_space,display.advanced_supported,display.advanced_enabled,display.advanced_known);
    auto tuning=uxplay::system_tuning::apply_process_tuning();
    uxplay::log::info("host tuning: timer resolution kept {}, per-monitor DPI {}",
                     tuning.timer_resolution_ignored_opt_out,tuning.dpi_awareness_set);
    uxplay::engine_settings engine_settings;
    engine_settings.window_title=L"Ciao";
    engine_settings.timestamp_sync=true;
    engine_settings.tray_icon=true;
    engine_settings.keep_window_on_stop=false;
    int chosen_mode=settings->performance_mode;
    if(chosen_mode<0||chosen_mode>2) chosen_mode=static_cast<int>(uxplay::settings::stored_number(L"performance_mode").value_or(0));
    active_mode.store(chosen_mode);
    engine_settings.mode=mode_from_number(chosen_mode);
    engine_settings.crop=uxplay::crop_mode::off;
    if(!log_path.empty())engine_settings.control_cache=std::filesystem::path(log_path).parent_path()/L"developer_disk_image";
    engine_settings.gpu=settings->gpu_preference==1?uxplay::gpu_preference::integrated:
                        settings->gpu_preference==2?uxplay::gpu_preference::discrete:
                        settings->gpu_preference==3?uxplay::gpu_preference::software:
                                                    uxplay::gpu_preference::automatic;
    uxplay::engine_callbacks callbacks;
    callbacks.on_window_closed=[](media_source){emit(NATIVE_MEDIA_EVENT_WINDOW_CLOSED);};
    callbacks.on_second_launch=[] {
        if(auto *engine=ready.load()) engine->notify(L"Ciao is listening",L"Select Ciao in Screen Mirroring on your iPhone.");
    };
    callbacks.on_session_ending=[] {
        ResetEvent(network_stopped);
        emit(NATIVE_MEDIA_EVENT_SESSION_ENDING);
        if(WaitForSingleObject(network_stopped,2000)!=WAIT_OBJECT_0)
            uxplay::log::warning("Windows session ended before network shutdown completed");
    };
    callbacks.on_display_changed=[]{emit(NATIVE_MEDIA_EVENT_DISPLAY_CHANGED);};
    callbacks.on_device_lost=[]{emit(NATIVE_MEDIA_EVENT_DEVICE_LOST);};
    callbacks.on_tray_command=[](uxplay::tray_command command) {
        auto *engine=ready.load();
        if(!engine)return;
        switch(command) {
        case uxplay::tray_command::toggle_sdr_compat: {
            bool enabled=!prefer_sdr.load();prefer_sdr.store(enabled);
            uxplay::settings::store_number(L"prefer_sdr_video",enabled?1U:0U);engine->set_prefer_sdr(enabled);
            engine->notify(L"SDR video compatibility",enabled?L"Ciao will request a simpler video format. Reconnect from your iPhone to test playback.":L"Automatic video selection restored. Reconnect from your iPhone to apply it.");
            emit(NATIVE_MEDIA_EVENT_VIDEO_COMPAT_CHANGED);break;
        }
        case uxplay::tray_command::wireless_guide:
            show_wireless_guide(static_cast<HWND>(engine->window_handle()));break;
        case uxplay::tray_command::now_playing:
            ciao::now_playing::open_window(engine->window_handle());break;
        case uxplay::tray_command::direct_connection:
            show_direct_connection(static_cast<HWND>(engine->window_handle()));break;
        case uxplay::tray_command::pair_wireless: {
            if(wifi_setup_busy.load())break;
            if(MessageBoxW(static_cast<HWND>(engine->window_handle()),
                L"Connect your iPhone once by USB, unlock it, and trust this PC in Apple Devices. PC control also needs iOS 27 and Developer Mode.\n\nFirst prove PC clicks and typing work with USB connected. Keep a live Screen Mirroring picture open. Ciao will save this paired iPhone for a Wi-Fi control attempt after unplugging. A saved pairing does not guarantee wireless input works. Read Wi-Fi control guide in the tray menu for all steps.\n\nContinue with this connected iPhone?",
                L"Set up Wi-Fi control",MB_OKCANCEL|MB_ICONINFORMATION)!=IDOK)break;
            if(wifi_setup_thread.joinable())wifi_setup_thread.join();
            wifi_setup_busy.store(true);
            auto cache=std::filesystem::path(log_path).parent_path()/L"developer_disk_image";
            wifi_setup_thread=std::thread([cache]{
                auto result=uxplay::prepare_wireless_control(cache);
                if(auto *target=ready.load()) {
                    if(result) {
                        uxplay::log::info("Wi-Fi control pairing saved; unplugged input still needs verification");
                        target->notify(L"Wi-Fi pairing saved",L"Keep Screen Mirroring live, unplug USB, then choose Mirror > Control from PC and test clicks/typing. Pairing saved does not prove wireless input works. Click for the guide.",uxplay::tray_command::wireless_guide);
                    }
                    else target->notify(L"Wi-Fi setup could not finish",uxplay::utf8_to_utf16(result.error().describe()));
                }
                wifi_setup_busy.store(false);
            });break;
        }
        case uxplay::tray_command::view_mirror:
            native_media_stop_url();receiver_view.store(0);engine->set_view_mode(0);break;
        case uxplay::tray_command::view_airplay:
            receiver_view.store(1);engine->set_view_mode(1);
            engine->notify(L"AirPlay video",L"Use the AirPlay button inside your video app. For a format error, try Prefer SDR video (compatibility) and reconnect. The HDR test guide has the comparison steps.");break;
        case uxplay::tray_command::view_control:
            native_media_stop_url();receiver_view.store(2);engine->set_view_mode(2);explain_waiting_control(*engine);break;
        case uxplay::tray_command::toggle_remote_control: {
            native_media_stop_url();
            int view=receiver_view.load()==2?0:2;receiver_view.store(view);engine->set_view_mode(view);
            if(view==2)explain_waiting_control(*engine);break;
        }

        case uxplay::tray_command::frame_auto: engine->set_phone_frame_style(0);break;
        case uxplay::tray_command::frame_rounded: engine->set_phone_frame_style(1);break;
        case uxplay::tray_command::frame_island: engine->set_phone_frame_style(2);break;
        case uxplay::tray_command::frame_off: engine->set_phone_frame_style(3);break;
        case uxplay::tray_command::exit:emit(NATIVE_MEDIA_EVENT_EXIT_REQUESTED);break;
        case uxplay::tray_command::refresh_receiver:emit(NATIVE_MEDIA_EVENT_NETWORK_CHANGED);break;
        case uxplay::tray_command::disconnect:emit(NATIVE_MEDIA_EVENT_WINDOW_CLOSED);break;
        case uxplay::tray_command::toggle_autostart: {
            auto registered=uxplay::settings::autostart_command();
            if(!registered) {
                engine->notify(L"Start at sign-in",uxplay::utf8_to_utf16(registered.error().describe()));break;
            }
            bool enabled=!registered->has_value();
            if(auto result=uxplay::settings::set_autostart(enabled);result) engine->set_autostart(enabled);
            else engine->notify(L"Start at sign-in",uxplay::utf8_to_utf16(result.error().describe()));
            break;
        }
        case uxplay::tray_command::open_log:
            if(!log_path.empty()) ShellExecuteW(nullptr,L"open",log_path.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
            break;
        case uxplay::tray_command::mode_quality:
        case uxplay::tray_command::mode_balanced:
        case uxplay::tray_command::mode_performance: {
            int mode=command==uxplay::tray_command::mode_quality?0:
                     command==uxplay::tray_command::mode_performance?2:1;
            active_mode.store(mode);engine->set_performance_mode(mode_from_number(mode));
            uxplay::settings::store_number(L"performance_mode",static_cast<std::uint32_t>(mode));
            emit(NATIVE_MEDIA_EVENT_PERFORMANCE_MODE_CHANGED);break;
        }
        default:break;
        }
    };
    auto created=uxplay::media_engine::create(std::move(engine_settings),std::move(callbacks));
    if(!created){failure_text=created.error().describe();return -1;}
    owner=std::move(*created);ready.store(owner.get(),std::memory_order_release);
    owner->set_log_available(!log_path.empty());owner->set_prefer_sdr(prefer_sdr.load());
    if(auto registered=uxplay::settings::autostart_command();registered) owner->set_autostart(registered->has_value());
    uxplay::log::info("Ciao receiver engine ready; wireless mirroring, synchronized audio/video");
    return 0;
}
extern "C" void native_media_stop(void) {
    native_media_stop_url();
    if(wifi_setup_thread.joinable())wifi_setup_thread.join();
    if(owner) owner->stop_window_callbacks();
    ready.store(nullptr);owner.reset();
    if(network_stopped){CloseHandle(network_stopped);network_stopped=nullptr;}
}
extern "C" char const *native_media_failure_text(void){return failure_text.c_str();}
extern "C" bool native_media_prefer_sdr(void){return prefer_sdr.load();}
extern "C" int native_media_performance_mode(void){return active_mode.load();}
extern "C" void native_media_performance_mode_applied(bool next) {
    if(next) if(auto *engine=ready.load())engine->notify(L"Ciao",L"The new stream size applies on the next connection.");
}
extern "C" bool native_media_query_display(native_media_display_info *info) {
    auto *engine=ready.load();if(!engine||!info)return false;
    auto display=engine->display();
    info->width=display.width;info->height=display.height;
    info->refresh_hz=static_cast<int>(std::lround(display.refresh_hz));
    info->hevc_hardware=engine->hevc_hardware()?1:0;info->h264_hardware=engine->h264_hardware()?1:0;
    return true;
}
extern "C" int native_media_request_running_command(int command) {
    HWND window=FindWindowW(uxplay::video_window_class_name,nullptr);
    if(!window)return 0;
    UINT message=RegisterWindowMessageW(L"Ciao.Receiver.Control.v1");
    DWORD_PTR answer=0;
    if(!SendMessageTimeoutW(window,message,static_cast<WPARAM>(command),0,SMTO_ABORTIFHUNG,3000,&answer))return -1;
    if(command==1) {
        HANDLE mutex=OpenMutexW(SYNCHRONIZE|MUTEX_MODIFY_STATE,FALSE,L"Local\\Ciao.Receiver");
        if(mutex){DWORD wait=WaitForSingleObject(mutex,10000);if(wait==WAIT_OBJECT_0||wait==WAIT_ABANDONED)ReleaseMutex(mutex);CloseHandle(mutex);if(wait==WAIT_TIMEOUT)return -1;}
    }
    return static_cast<int>(answer);
}
extern "C" int native_media_activate_running_instance(char const *name) {
    if(!name)return 0;
    HWND window=FindWindowW(uxplay::video_window_class_name,nullptr);if(!window)return 0;
    UINT message=RegisterWindowMessageW(uxplay::second_launch_message_name);DWORD_PTR answer=0;
    return SendMessageTimeoutW(window,message,uxplay::second_launch_tag(uxplay::utf8_to_utf16(name)),0,SMTO_ABORTIFHUNG,1000,&answer)&&answer==1?1:0;
}
extern "C" int native_media_set_startup(bool enabled) {
    if(auto result=uxplay::settings::set_autostart(enabled);!result)return 1;
    return 0;
}
extern "C" void native_media_network_stopped(void){if(network_stopped)SetEvent(network_stopped);}
extern "C" wchar_t const *native_media_restart_target(void){return L"";}
extern "C" void native_media_show_start_failure(char const *reason,char const *path) {
    std::wstring text=uxplay::utf8_to_utf16(reason?reason:"");
    text+=L"\n\nLog: ";text+=uxplay::utf8_to_utf16(path?path:"");
    MessageBoxW(nullptr,text.c_str(),L"Ciao could not start",MB_OK|MB_ICONERROR|MB_SETFOREGROUND);
}
extern "C" void native_media_install_crash_report(char const *directory) {
    if(!directory)return;
    auto folder=uxplay::utf8_to_utf16(directory);
    if(auto previous=uxplay::crash_report::take_previous_record(folder);previous)
        early_warnings.push_back(std::format("Previous crash record: {}",uxplay::utf16_to_utf8(*previous)));
    if(auto result=uxplay::crash_report::install(folder);!result)early_warnings.push_back(result.error().describe());
}
extern "C" void native_media_airplay_video_configure(int codec,int width,int height) {
    if(url_active.load())return;
    native_media_stop_url();
    if(auto *engine=ready.load()){if(receiver_view.load()!=2)receiver_view.store(0);engine->set_view_mode(receiver_view.load());}
    if(auto *engine=ready.load())engine->video_configure(media_source::airplay,codec==1?uxplay::video_codec::h265:uxplay::video_codec::h264,width,height);
}
extern "C" void native_media_airplay_video_frame(unsigned char const *data,int length,uint64_t local,uint64_t remote) {
    if(url_active.load())return;
    if(auto *engine=ready.load();engine&&data&&length>4&&data[0]==0)
        engine->video_access_unit(media_source::airplay,std::span<std::uint8_t const>{data,static_cast<std::size_t>(length)},media_time(local,remote),uxplay::clock::now_ns());
}
extern "C" void native_media_airplay_video_pause(void){if(url_active.load())return;if(auto *engine=ready.load())engine->video_pause(media_source::airplay);}
extern "C" void native_media_airplay_video_resume(void){if(url_active.load())return;if(auto *engine=ready.load())engine->video_resume(media_source::airplay);}
extern "C" void native_media_airplay_video_stop(void) {
    if(url_active.load())return;
    if(auto *engine=ready.load())engine->video_stop(media_source::airplay);
    std::scoped_lock lock{mapping_mutex};remote_offset.reset();
}
extern "C" void native_media_airplay_audio_configure(unsigned char codec,bool synced,double offset) {
    if(url_active.load())return;
    if(auto *engine=ready.load())engine->audio_configure(media_source::airplay,codec_for(codec),44100,2,synced,offset);
}
extern "C" void native_media_airplay_audio_packet(unsigned char const *data,int length,uint64_t local,uint64_t remote) {
    if(url_active.load())return;
    if(auto *engine=ready.load();engine&&data&&length>0) {
        auto now=uxplay::clock::now_ns();
        engine->audio_packet(media_source::airplay,std::span<std::uint8_t const>{data,static_cast<std::size_t>(length)},local||remote?media_time(local,remote):now,now);
    }
}
extern "C" void native_media_airplay_audio_stop(void){ciao::now_playing::clear();if(url_active.load())return;if(auto *engine=ready.load())engine->audio_stop(media_source::airplay);}
extern "C" void native_media_set_volume(double gain){if(auto *engine=ready.load())engine->set_volume(media_source::airplay,gain);}
// The discovery responder itself filters the Apple USB network adapter.
// USB network monitoring and the updater remain omitted. Optional input
// control is separate from the wireless AirPlay picture transport.
extern "C" int native_media_set_airplay_local_address(char const *){return 0;}
extern "C" bool native_media_prefer_usb_link(void){return false;}
extern "C" bool native_media_usb_link_up(void){return false;}
extern "C" bool native_media_is_usb_link_address(char const *){return false;}
extern "C" void native_media_link_preference_applied(bool){}
extern "C" void native_media_notify(char const *title,char const *text) {
    if(auto *engine=ready.load();engine&&title&&text)engine->notify(uxplay::utf8_to_utf16(title),uxplay::utf8_to_utf16(text));
}
extern "C" void native_media_notify_pin(char const *pin){native_media_notify("Ciao pairing PIN",pin);}

extern "C" void native_media_set_phone_model(char const *model) {
    // A fresh RAOP SETUP is an explicit handoff back from URL playback.
    native_media_stop_url();
    if(receiver_view.load()!=2)receiver_view.store(0);
    if(auto *engine=ready.load())engine->set_view_mode(receiver_view.load());
    if (auto *engine=ready.load()) engine->set_phone_model(model?model:"");
}

extern "C" void native_media_play_url(char const *url,float start) {
    std::scoped_lock lock{player_mutex};player.reset();
    if(auto *engine=ready.load()) {
        receiver_view.store(1);engine->set_view_mode(1);
        engine->video_stop(media_source::airplay);engine->audio_stop(media_source::airplay);
        url_active.store(true);
        player=std::make_unique<uxplay::media_player>(*engine,url?url:"",start,[]{url_active.store(false);},prefer_sdr.load());
    }
}
extern "C" void native_media_stop_url(void){std::scoped_lock lock{player_mutex};player.reset();url_active.store(false);}
extern "C" bool native_media_url_active(void){return url_active.load();}
extern "C" void native_media_seek_url(float seconds){std::scoped_lock lock{player_mutex};if(player)player->seek(seconds);}
extern "C" void native_media_rate_url(float rate){std::scoped_lock lock{player_mutex};if(player)player->set_rate(rate);}
extern "C" void native_media_url_info(native_media_playback *info){
    /* The phone polls while FCUP playlists are arriving, before a player
       exists. Only an existing player's EOS means playback has finished. */
    std::scoped_lock lock{player_mutex};*info={};
    if(player){auto state=player->playback();*info={state.duration,state.position,state.rate,state.ready,state.ended};}
}
