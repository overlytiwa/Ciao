// SPDX-License-Identifier: MIT
import std;
import uxplay_phone_frame;
int main() {
    int failures=0;
    auto check=[&](bool okay,std::string_view message) {std::println("{} {}",okay?"PASS":"FAIL",message);if(!okay)++failures;};
    using namespace uxplay;
    int twelve=phone_model_index("iPhone13,2"),pro=phone_model_index("iPhone15,2");
    auto portrait=phone_layout(twelve,phone_frame_style::automatic,500,1080);
    check(portrait.enabled && portrait.camera==phone_camera::none && portrait.cutout.width==0,"iPhone 12 has a clean rounded screen without a notch overlay");
    check(std::abs(portrait.width/portrait.height-1170.0F/2532.0F)<0.00001F,"window has the iPhone screen aspect ratio");
    check(portrait.screen.width==1170 && portrait.screen.height==2532,"iPhone 12 screen uses its native dimensions");
    check(portrait.screen.x==0 && portrait.screen.y==0 && portrait.width==portrait.screen.width && portrait.height==portrait.screen.height,"screen reaches every edge with no bezel");
    auto content=phone_content_rectangle(portrait,500,1080);
    check(std::abs(content.width/content.height-500.0F/1080.0F)<0.00001F,"downscaled AirPlay picture is never stretched");
    auto landscape=phone_layout(twelve,phone_frame_style::automatic,1080,500);
    check(landscape.landscape && landscape.width==portrait.height && landscape.height==portrait.width,"landscape swaps the screen's axes");
    check(landscape.camera==phone_camera::none && landscape.cutout.width==0,"notched phones keep a clean screen in landscape");
    auto island=phone_layout(pro,phone_frame_style::automatic,500,1080);
    check(island.camera==phone_camera::island && island.cutout.y>island.screen.y,"iPhone 14 Pro gets a floating Dynamic Island");
    check(phone_layout(phone_model_index("iPhone17,5"),phone_frame_style::automatic,500,1080).camera==phone_camera::none,"iPhone 16e has no notch overlay");
    auto island_landscape=phone_layout(pro,phone_frame_style::automatic,1080,500);
    check(island_landscape.cutout.x>0 && island_landscape.cutout.height>island_landscape.cutout.width,"Dynamic Island rotates to the left in landscape");
    check(!phone_layout(0,phone_frame_style::automatic,500,1080).enabled,"unknown senders are not assigned an invented model");
    check(phone_layout(0,phone_frame_style::island,500,1080).enabled,"manual override works if model metadata is absent");
    auto plain=phone_layout(twelve,phone_frame_style::off,500,1080);
    check(!plain.enabled && plain.width==500 && plain.height==1080,"plain-screen mode retains the original stream dimensions");
    return failures?1:0;
}
