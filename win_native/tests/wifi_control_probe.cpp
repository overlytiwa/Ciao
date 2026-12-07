// SPDX-License-Identifier: MIT
// Trusted Wi-Fi diagnostic. Optional control handshake sends no user input.
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
import std;
import uxplay_usbmux;
import uxplay_lockdown;
import uxplay_remote_control;
using namespace uxplay;
int main(int argc,char **argv) {
    if(argc<2 || argc>3){std::println("wifi_control_probe <Ciao developer_disk_image cache> [--control]");return 2;}
    if(argc==3 && std::string_view(argv[2])!="--control")return 2;
    WSADATA data{};if(WSAStartup(MAKEWORD(2,2),&data))return 2;
    auto devices=usbmux_devices();
    if(devices)std::println("Apple device service: {} USB, {} network device(s)",
        std::ranges::count_if(*devices,&usbmux_device::over_cable),
        std::ranges::count_if(*devices,[](auto const &d){return !d.over_cable;}));
    else std::println("Apple device service: {}",devices.error().describe());
    auto wireless=wifi_devices(std::filesystem::path(argv[1]));
    if(!wireless){std::println("FAIL discovery: {}",wireless.error().describe());return 1;}
    std::println("DNS-SD: {} Wi-Fi address candidate(s)",wireless->size());
    for(auto const &device:*wireless) {
        auto session=lockdown_session::open(device);
        if(!session){std::println("FAIL trusted Wi-Fi session: {}",session.error().describe());continue;}
        auto identity=(*session)->value("","UniqueDeviceID");
        if(!identity || identity->root().item("Value").text().value_or("")!=device.serial) {
            std::println("FAIL trusted Wi-Fi identity did not match saved pairing");continue;
        }
        std::println("PASS encrypted Wi-Fi session and saved phone identity; USB is not used for this connection");
        session->reset();
        if(argc==3) {
            std::mutex mutex;std::condition_variable changed;bool done=false,ready=false;
            auto control=remote_control::start([&](remote_control_status const &state){
                std::scoped_lock lock{mutex};std::println("Control status: {}",state.detail);
                if(state.state==remote_control_state::ready || state.state==remote_control_state::failed) {
                    ready=state.state==remote_control_state::ready && state.detail.find("Wi-Fi")!=std::string::npos;
                    done=true;changed.notify_all();
                }
            },std::filesystem::path(argv[1]));
            if(!control){std::println("FAIL control start: {}",control.error().describe());return 1;}
            {
                std::unique_lock lock{mutex};changed.wait_for(lock,std::chrono::seconds(35),[&]{return done;});
                if(ready) {
                    std::println("Keeping the Wi-Fi control session open for 25 seconds...");
                    changed.wait_for(lock,std::chrono::seconds(25),[&]{return !ready;});
                }
            }
            control->reset();
            if(!ready){std::println("FAIL Wi-Fi control handshake did not reach Ready");return 1;}
            std::println("PASS Wi-Fi control reached Ready and stayed connected for 25 seconds; no clicks or keys injected");
        }
        return 0;
    }
    return 1;
}
