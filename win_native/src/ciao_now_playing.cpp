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
            std::uint32_t art_size,art_revision;
            char text[3][text_capacity];
            std::uint8_t artwork[art_capacity];
        };
        static_assert(offsetof(shared_track,artwork)==3104);
        static_assert(sizeof(shared_track)==3104+art_capacity);

        std::mutex gate;
        std::atomic<bool> playing_session{false};
        std::atomic<std::uint32_t> last_packet{0};
        track_fields fields;
        std::vector<std::uint8_t> art,pending_art;
        std::int64_t track_timestamp=-1,pending_art_timestamp=-1;
        std::int32_t elapsed=-1,duration=-1;
        std::optional<std::array<std::uint32_t,2>> progress_range;
        std::uint32_t art_revision=0;
        HANDLE child=nullptr,mapping=nullptr;
        shared_track *view=nullptr;

        void close_handles() {
            if(child) CloseHandle(child);
            if(view) UnmapViewOfFile(view);
            if(mapping) CloseHandle(mapping);
            child=nullptr; view=nullptr; mapping=nullptr;
        }

        void publish() {
            if(child && WaitForSingleObject(child,0)==WAIT_OBJECT_0) close_handles();
            if(!view) return;
            // An odd revision marks an in-flight write. The reader accepts only a
            // snapshot bracketed by the same even revision, so the receiver never
            // waits for its UI (including on disconnect).
            InterlockedIncrement(&view->revision);
            view->version=1;
            view->active=playing_session.load(std::memory_order_relaxed)?1:0;
            view->last_audio_tick=last_packet.load(std::memory_order_relaxed);
            view->elapsed=elapsed;
            view->duration=duration;
            view->art_size=static_cast<std::uint32_t>(art.size());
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
            track_timestamp=-1;
            ++art_revision;
            elapsed=-1; duration=-1; progress_range.reset();
        }

        bool start_helper() {
            std::wstring executable(32768,L'\0');
            auto length=GetModuleFileNameW(nullptr,executable.data(),static_cast<DWORD>(executable.size()));
            if(!length || length>=executable.size()) return false;
            executable.resize(length);
            auto folder=std::filesystem::path(executable).parent_path();
            auto script=folder/L"now_playing.ps1";
            std::error_code error;
            if(!std::filesystem::is_regular_file(script,error) ||
               !std::filesystem::is_regular_file(folder/L"now_playing.cs",error)) return false;
            std::wstring system(32768,L'\0');
            auto size=GetSystemDirectoryW(system.data(),static_cast<UINT>(system.size()));
            if(!size || size>=system.size()) return false;
            system.resize(size);
            auto powershell=std::filesystem::path(system)/L"WindowsPowerShell\\v1.0\\powershell.exe";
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
            publish();
            std::wstring command=L"\""+powershell.wstring()+L"\" -NoProfile -STA -ExecutionPolicy Bypass -File \""+
                script.wstring()+L"\" -ParentProcessId "+std::to_wstring(GetCurrentProcessId())+L" -Channel \""+channel+L"\"";
            STARTUPINFOW startup{};
            startup.cb=sizeof(startup);
            PROCESS_INFORMATION process{};
            if(!CreateProcessW(powershell.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,
                               nullptr,folder.c_str(),&startup,&process)) return false;
            CloseHandle(process.hThread);
            child=process.hProcess;
            return true;
        }
    }

    void open_window(void *parent) {
        {
            std::scoped_lock lock{gate};
            if(child && WaitForSingleObject(child,0)==WAIT_TIMEOUT) {
                auto window=FindWindowW(nullptr,L"Ciao Now Playing");
                if(window) { ShowWindow(window,SW_RESTORE); SetForegroundWindow(window); }
                return;
            }
            close_handles();
            if(start_helper()) return;
            close_handles();
        }
        MessageBoxW(static_cast<HWND>(parent),L"Ciao could not open Now Playing. Install Ciao Setup to include its helper.",
                    L"Ciao Now Playing",MB_OK|MB_ICONINFORMATION);
    }

    void begin(bool audio_only) {
        std::scoped_lock lock{gate};
        playing_session.store(audio_only,std::memory_order_relaxed);
        last_packet.store(0,std::memory_order_relaxed);
        clear_track();
        pending_art.clear(); pending_art_timestamp=-1;
        publish();
    }

    void clear() { begin(false); }

    void on_packet(std::uint32_t rtp_timestamp) {
        if(!playing_session.load(std::memory_order_relaxed)) return;
        auto now=GetTickCount();
        auto previous=last_packet.load(std::memory_order_relaxed);
        if(previous && now-previous<500) return;
        std::scoped_lock lock{gate};
        if(!playing_session.load(std::memory_order_relaxed)) return;
        last_packet.store(now,std::memory_order_relaxed);
        if(progress_range) {
            auto value=timing((*progress_range)[0],rtp_timestamp,(*progress_range)[1]);
            // The sender's progress report is authoritative after seek. Only
            // advance from audio timestamps consistent with that report.
            if(value && std::abs((*value)[0]-elapsed)<30000) elapsed=(*value)[0];
        }
        publish();
    }

    void on_metadata(const void *data,int size,std::int64_t rtp_timestamp) {
        if(!data || size<=0 || !playing_session.load(std::memory_order_relaxed)) return;
        auto parsed=track({static_cast<const std::uint8_t*>(data),static_cast<std::size_t>(size)});
        if(!parsed) return;
        std::scoped_lock lock{gate};
        if(!playing_session.load(std::memory_order_relaxed) ||
           (fields==*parsed && track_timestamp==rtp_timestamp)) return;
        clear_track();
        fields=std::move(*parsed);
        track_timestamp=rtp_timestamp;
        if(!fields[0].empty() && same_artwork_track(track_timestamp,pending_art_timestamp)) {
            art.swap(pending_art);
            pending_art.clear(); pending_art_timestamp=-1;
        }
        publish();
    }

    void on_artwork(const void *data,int size,std::int64_t rtp_timestamp) {
        if(rtp_timestamp<0) return;
        std::scoped_lock lock{gate};
        if(!playing_session.load(std::memory_order_relaxed)) return;
        bool current=!fields[0].empty() && same_artwork_track(track_timestamp,rtp_timestamp);
        auto &image=current?art:pending_art;
        image.clear();
        if(data && size>0 && static_cast<unsigned>(size)<=art_capacity) {
            auto bytes=static_cast<const std::uint8_t*>(data);
            image.assign(bytes,bytes+size);
        }
        if(current) {
            ++art_revision;
            publish();
        } else {
            pending_art_timestamp=rtp_timestamp;
        }
    }

    void on_progress(std::uint32_t start,std::uint32_t position,std::uint32_t end) {
        auto value=timing(start,position,end);
        if(!value) return;
        std::scoped_lock lock{gate};
        if(!playing_session.load(std::memory_order_relaxed)) return;
        elapsed=(*value)[0]; duration=(*value)[1];
        progress_range=std::array{start,end};
        publish();
    }
}
