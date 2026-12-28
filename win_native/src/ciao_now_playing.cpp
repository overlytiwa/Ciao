// SPDX-License-Identifier: MIT
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>

#include "ciao_now_playing.h"
#include "ciao_now_playing_metadata.h"
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cmath>
#include <filesystem>
#include <iterator>
#include <utility>
#include <mutex>
#include <string>
#include <vector>

namespace ciao::now_playing {
    namespace {
        // This binary layout is shared with now_playing.cs. The mapping is
        // page-file backed, session local, and created only when the window opens.
        struct shared_track {
            std::uint32_t version;
            volatile LONG revision;
            std::uint32_t active,last_audio_tick;
            std::int32_t elapsed,duration;
            std::uint32_t art_size,art_revision,art_state,art_kind,playback_state;
            char text[3][text_capacity];
            std::uint8_t artwork[art_capacity];
        };
        static_assert(offsetof(shared_track,artwork)==3116);
        static_assert(sizeof(shared_track)==3116+art_capacity);

        std::mutex gate;
        std::atomic<bool> playing_session{false};
        std::atomic<std::uint32_t> last_packet{0};
        track_fields fields;
        std::vector<std::uint8_t> art,pending_art;
        const void *active_session=nullptr;
        artwork_stamp track_stamp,pending_stamp;
        bool has_pending_art=false,plist_track=false;
        artwork_source art_kind=artwork_source::none;
        enum class art_state : std::uint32_t { waiting, unmatched, empty, offered, too_large };
        art_state art_status=art_state::waiting;
        std::string identifier;
        std::uint32_t playback_state=0,position_tick=0,next_launch=0;
        std::int32_t elapsed=-1,duration=-1;
        std::optional<std::array<std::uint32_t,2>> progress_range;
        std::uint32_t art_revision=0;
        HANDLE child=nullptr,mapping=nullptr,show_settings_event=nullptr;
        shared_track *view=nullptr;

        void close_handles() {
            if(child) CloseHandle(child);
            if(view) UnmapViewOfFile(view);
            if(mapping) CloseHandle(mapping);
            if(show_settings_event) CloseHandle(show_settings_event);
            child=nullptr; view=nullptr; mapping=nullptr; show_settings_event=nullptr;
        }

        void publish() {
            if(child && WaitForSingleObject(child,0)==WAIT_OBJECT_0) close_handles();
            if(!view) return;
            // An odd revision marks an in-flight write. The reader accepts only a
            // snapshot bracketed by the same even revision, so the receiver never
            // waits for its UI (including on disconnect).
            InterlockedIncrement(&view->revision);
            view->version=2;
            view->active=playing_session.load(std::memory_order_relaxed)?1:0;
            view->last_audio_tick=last_packet.load(std::memory_order_relaxed);
            view->elapsed=elapsed;
            if(plist_track && playback_state==1 && position_tick && elapsed>=0 && duration>0) {
                auto advancing=std::uint64_t{static_cast<unsigned>(elapsed)}+(GetTickCount()-position_tick);
                view->elapsed=static_cast<std::int32_t>(std::min<std::uint64_t>(advancing,static_cast<unsigned>(duration)));
            }
            view->playback_state=playback_state;
            view->duration=duration;
            view->art_size=static_cast<std::uint32_t>(art.size());
            view->art_kind=static_cast<std::uint32_t>(art_kind);
            view->art_state=static_cast<std::uint32_t>(art_status);
            for(std::size_t index=0; index<fields.size(); ++index) {
                auto &dest=view->text[index];
                std::fill(std::begin(dest),std::end(dest),'\0');
                std::copy(fields[index].begin(),fields[index].end(),dest);
            }
            if(view->art_revision!=art_revision) {
                std::copy(art.begin(),art.end(),view->artwork);
                view->art_revision=art_revision;
            }
            InterlockedIncrement(&view->revision);
        }

        void clear_track() {
            fields={};
            art.clear();
            track_stamp={}; identifier.clear(); plist_track=false;
            art_kind=artwork_source::none; art_status=art_state::waiting;
            playback_state=position_tick=0;
            ++art_revision;
            elapsed=-1; duration=-1; progress_range.reset();
        }

        bool start_helper(bool show_settings) {
            std::wstring executable(32768,L'\0');
            auto length=GetModuleFileNameW(nullptr,executable.data(),static_cast<DWORD>(executable.size()));
            if(!length || length>=executable.size()) return false;
            executable.resize(length);
            auto folder=std::filesystem::path(executable).parent_path();
            auto helper=folder/L"CiaoNowPlaying.exe";
            auto script=folder/L"now_playing.ps1";
            std::error_code error;
            std::wstring prefix;
            if(!std::filesystem::is_regular_file(helper,error)) {
                if(!std::filesystem::is_regular_file(script,error) ||
                   !std::filesystem::is_regular_file(folder/L"now_playing.cs",error)) return false;
                std::wstring system(32768,L'\0');
                auto size=GetSystemDirectoryW(system.data(),static_cast<UINT>(system.size()));
                if(!size || size>=system.size()) return false;
                system.resize(size);
                helper=std::filesystem::path(system)/L"WindowsPowerShell\\v1.0\\powershell.exe";
                prefix=L" -NoProfile -STA -ExecutionPolicy Bypass -File \""+script.wstring()+L"\"";
            }
            GUID guid{};
            wchar_t name[40]{};
            if(FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid,name,40)) return false;
            std::wstring channel=L"Local\\Ciao.NowPlaying.";
            channel+=name;
            mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,
                                       static_cast<DWORD>(sizeof(shared_track)),channel.c_str());
            if(!mapping || GetLastError()==ERROR_ALREADY_EXISTS) return false;
            view=static_cast<shared_track*>(MapViewOfFile(mapping,FILE_MAP_WRITE,0,0,sizeof(shared_track)));
            if(!view) return false;
            auto settings_name=channel+L".ShowSettings";
            show_settings_event=CreateEventW(nullptr,FALSE,FALSE,settings_name.c_str());
            if(!show_settings_event || GetLastError()==ERROR_ALREADY_EXISTS) return false;
            publish();
            std::wstring command=L"\""+helper.wstring()+L"\""+prefix+L" -ParentProcessId "+
                std::to_wstring(GetCurrentProcessId())+L" -Channel \""+channel+L"\"";
            if(show_settings) command+=L" -ShowSettings";
            STARTUPINFOW startup{};
            startup.cb=sizeof(startup);
            PROCESS_INFORMATION process{};
            if(!CreateProcessW(helper.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,
                               nullptr,folder.c_str(),&startup,&process)) return false;
            CloseHandle(process.hThread);
            child=process.hProcess;
            return true;
        }

        void ensure_background() {
            if(child && WaitForSingleObject(child,0)==WAIT_OBJECT_0) close_handles();
            if(child) return;
            auto now=GetTickCount();
            if(next_launch && static_cast<std::int32_t>(now-next_launch)<0) return;
            next_launch=now+5000;
            if(!start_helper(false)) close_handles();
        }

        void assign_art(std::vector<std::uint8_t> &destination,const void *data,std::uint64_t size) {
            destination.clear();
            if(!data || !size || size>art_capacity) return;
            auto start=static_cast<const std::uint8_t*>(data);
            destination.assign(start,start+size);
        }

        void accept_art(artwork_source source,bool oversized) {
            art_kind=art.empty()?artwork_source::none:source;
            art_status=oversized?art_state::too_large:art.empty()?art_state::empty:art_state::offered;
            ++art_revision;
        }

        bool active_for(const void *session) { return session && active_session==session; }

        void reset_session(const void *session,bool audio_only) {
            active_session=audio_only?session:nullptr;
            playing_session.store(active_session!=nullptr,std::memory_order_relaxed);
            last_packet.store(0,std::memory_order_relaxed);
            clear_track();
            pending_art.clear(); pending_stamp={}; has_pending_art=false;
            publish();
        }
    }

    void open_window(void *parent) {
        {
            std::scoped_lock lock{gate};
            if(child && WaitForSingleObject(child,0)==WAIT_TIMEOUT) {
                if(show_settings_event) SetEvent(show_settings_event);
                return;
            }
            close_handles();
            if(start_helper(true)) return;
            close_handles();
        }
        MessageBoxW(static_cast<HWND>(parent),L"Ciao could not open Now Playing. Install Ciao Setup to include its helper.",
                    L"Ciao Now Playing",MB_OK|MB_ICONINFORMATION);
    }

    void begin(const void *session,bool audio_only) {
        std::scoped_lock lock{gate};
        reset_session(session,audio_only);
    }

    void clear() { begin(nullptr,false); }

    void end(const void *session) {
        std::scoped_lock lock{gate};
        if(active_for(session)) reset_session(nullptr,false);
    }

    void on_packet(const void *session,std::uint32_t rtp_timestamp) {
        if(!playing_session.load(std::memory_order_relaxed)) return;
        auto now=GetTickCount();
        auto previous=last_packet.load(std::memory_order_relaxed);
        if(previous && now-previous<500) return;
        std::scoped_lock lock{gate};
        if(!active_for(session)) return;
        last_packet.store(now,std::memory_order_relaxed);
        if(progress_range && !plist_track) {
            auto value=timing((*progress_range)[0],rtp_timestamp,(*progress_range)[1]);
            if(value && std::abs((*value)[0]-elapsed)<30000) elapsed=(*value)[0];
        }
        ensure_background();
        publish();
    }

    void on_metadata(const void *session,const void *data,int size,std::int64_t time,std::int64_t sequence) {
        if(!data || size<=0 || !playing_session.load(std::memory_order_relaxed)) return;
        auto parsed=track({static_cast<const std::uint8_t*>(data),static_cast<std::size_t>(size)});
        if(!parsed) return;
        std::scoped_lock lock{gate};
        if(!active_for(session) || plist_track) return;
        if(fields!=*parsed || track_stamp.time!=time) {
            clear_track();
            fields=std::move(*parsed);
        }
        track_stamp={time,sequence};
        auto match=match_artwork(track_stamp,pending_stamp);
        if(has_pending_art && !fields[0].empty() && match!=artwork_source::none) {
            art.swap(pending_art);
            pending_art.clear(); pending_stamp={}; has_pending_art=false;
            accept_art(match,false);
        } else if(has_pending_art && art.empty()) art_status=art_state::unmatched;
        ensure_background();
        publish();
    }

    void on_artwork(const void *session,const void *data,int size,std::int64_t time,std::int64_t sequence) {
        std::scoped_lock lock{gate};
        if(!active_for(session) || plist_track) return;
        artwork_stamp stamp{time,sequence};
        auto match=match_artwork(track_stamp,stamp);
        if(!fields[0].empty() && match!=artwork_source::none) {
            assign_art(art,data,size>0?static_cast<std::uint64_t>(size):0);
            accept_art(match,size<0);
        } else if(size>=0) {
            assign_art(pending_art,data,static_cast<std::uint64_t>(size));
            pending_stamp=stamp; has_pending_art=true;
            if(art.empty()) art_status=art_state::unmatched;
        } else if(art.empty()) art_status=art_state::too_large;
        publish();
    }

    void on_progress(const void *session,std::uint32_t start,std::uint32_t position,std::uint32_t end) {
        auto value=timing(start,position,end);
        if(!value) return;
        std::scoped_lock lock{gate};
        if(!active_for(session) || plist_track) return;
        elapsed=(*value)[0]; duration=(*value)[1];
        progress_range=std::array{start,end};
        publish();
    }

    void on_now_playing(const void *session,const char *const text[3],const char *item_id,
                        const void *image,std::uint64_t length,bool has_artwork,bool replace,
                        double position,double length_seconds,double rate,int state,std::int64_t sequence) {
        std::scoped_lock lock{gate};
        if(!active_for(session)) return;
        bool same_id=item_id && !identifier.empty() && identifier==item_id;
        bool new_title=text[0] && fields[0]!=text[0];
        bool new_identity=item_id && !identifier.empty() && !same_id;
        bool full_track=text[0] && *text[0] && text[1] && *text[1] && text[2] && *text[2];
        bool changed_edition=(text[1] && !fields[1].empty() && fields[1]!=text[1]) ||
                             (text[2] && !fields[2].empty() && fields[2]!=text[2]);
        if(replace || new_identity || new_title || changed_edition) clear_track();
        for(std::size_t index=0;index<fields.size();++index) {
            if(!text[index]) continue;
            fields[index].clear();
            for(unsigned char ch:std::string_view{text[index]})
                if(ch>=32 && ch!=127) fields[index]+=static_cast<char>(ch);
        }
        if(item_id) identifier=item_id;
        bool adjacent=plist_track && !text[0] && !text[1] && !text[2] && !item_id &&
            match_artwork(track_stamp,{-1,sequence})==artwork_source::adjacent;
        if(text[0] || same_id) {
            plist_track=true;
            track_stamp={-1,sequence};
        }
        if(has_artwork) {
            if(!fields[0].empty() && (adjacent ||
                accepts_inline_cover(same_id,new_title || changed_edition,full_track,replace,text[0] && *text[0]))) {
                assign_art(art,image,length);
                accept_art(adjacent?artwork_source::adjacent:artwork_source::inline_track,length>art_capacity);
            } else if(art.empty()) art_status=art_state::unmatched;
        }
        if(std::isfinite(length_seconds) && length_seconds>0 && length_seconds<=43200)
            duration=static_cast<std::int32_t>(length_seconds*1000);
        unsigned next_state=playback_state;
        if(state>=1 && state<=3) next_state=static_cast<unsigned>(state);
        else if(std::isfinite(rate) && rate>=0) next_state=rate==0?2u:1u;
        auto now=GetTickCount();
        if(std::isfinite(position) && position>=0 && position<=43200) {
            elapsed=static_cast<std::int32_t>(position*1000); position_tick=now;
        } else if(next_state!=playback_state && elapsed>=0) {
            if(plist_track && playback_state==1 && position_tick && duration>0) {
                auto advanced=std::uint64_t{static_cast<unsigned>(elapsed)}+(now-position_tick);
                elapsed=static_cast<std::int32_t>(std::min<std::uint64_t>(advanced,static_cast<unsigned>(duration)));
            }
            position_tick=now;
        }
        playback_state=next_state;
        if(!fields[0].empty()) ensure_background();
        publish();
    }
}
