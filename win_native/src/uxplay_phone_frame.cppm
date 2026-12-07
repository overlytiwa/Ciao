// SPDX-License-Identifier: MIT
// Ciao screen geometry. Display pixel dimensions are from
// Apple's technical specifications (ciao/PHONE-FRAMES.txt). Camera/corner
// curves are hand-authored visual approximations, not Apple CAD geometry.
export module uxplay_phone_frame;
import std;

export namespace uxplay {
enum class phone_frame_style { automatic, rounded, island, off };
enum class phone_camera { none, island };
struct phone_profile {
    std::string_view identifier, name;
    float screen_width, screen_height;
    phone_camera camera;
};
inline constexpr auto phone_profiles = std::to_array<phone_profile>({
    {"iPhone13,1", "iPhone 12 mini",1080,2340,phone_camera::none},
    {"iPhone13,2", "iPhone 12",1170,2532,phone_camera::none},
    {"iPhone13,3", "iPhone 12 Pro",1170,2532,phone_camera::none},
    {"iPhone13,4", "iPhone 12 Pro Max",1284,2778,phone_camera::none},
    {"iPhone14,4", "iPhone 13 mini",1080,2340,phone_camera::none},
    {"iPhone14,5", "iPhone 13",1170,2532,phone_camera::none},
    {"iPhone14,2", "iPhone 13 Pro",1170,2532,phone_camera::none},
    {"iPhone14,3", "iPhone 13 Pro Max",1284,2778,phone_camera::none},
    {"iPhone14,7", "iPhone 14",1170,2532,phone_camera::none},
    {"iPhone14,8", "iPhone 14 Plus",1284,2778,phone_camera::none},
    {"iPhone15,2", "iPhone 14 Pro",1179,2556,phone_camera::island},
    {"iPhone15,3", "iPhone 14 Pro Max",1290,2796,phone_camera::island},
    {"iPhone15,4", "iPhone 15",1179,2556,phone_camera::island},
    {"iPhone15,5", "iPhone 15 Plus",1290,2796,phone_camera::island},
    {"iPhone16,1", "iPhone 15 Pro",1179,2556,phone_camera::island},
    {"iPhone16,2", "iPhone 15 Pro Max",1290,2796,phone_camera::island},
    {"iPhone17,3", "iPhone 16",1179,2556,phone_camera::island},
    {"iPhone17,4", "iPhone 16 Plus",1290,2796,phone_camera::island},
    {"iPhone17,1", "iPhone 16 Pro",1206,2622,phone_camera::island},
    {"iPhone17,2", "iPhone 16 Pro Max",1320,2868,phone_camera::island},
    {"iPhone17,5", "iPhone 16e",1170,2532,phone_camera::none},
    {"iPhone18,3", "iPhone 17",1206,2622,phone_camera::island},
    {"iPhone18,1", "iPhone 17 Pro",1206,2622,phone_camera::island},
    {"iPhone18,2", "iPhone 17 Pro Max",1320,2868,phone_camera::island},
    {"iPhone18,4", "iPhone Air",1260,2736,phone_camera::island},
    {"iPhone19,2", "iPhone 18 Pro",1206,2622,phone_camera::island},
    {"iPhone19,3", "iPhone 18 Pro Max",1320,2868,phone_camera::island},
    {"iPhone19,7", "iPhone 18 Pro Max",1320,2868,phone_camera::island}
});
// 0 means unidentified. Never infer a specific model from a downscaled stream.
[[nodiscard]] inline int phone_model_index(std::string_view identifier) {
    for (std::size_t i=0;i<phone_profiles.size();++i)
        if (identifier==phone_profiles[i].identifier || identifier==phone_profiles[i].name)
            return static_cast<int>(i)+1;
    return 0;
}
[[nodiscard]] inline std::string_view phone_model_name(int index) {
    return index>0 && index<=static_cast<int>(phone_profiles.size())
        ? phone_profiles[static_cast<std::size_t>(index-1)].name : "Phone";
}
struct phone_rectangle { float x=0,y=0,width=0,height=0; };
struct phone_frame_layout {
    bool enabled=false, landscape=false;
    phone_camera camera=phone_camera::none;
    float width=0,height=0,outer_radius=0,screen_radius=0,camera_radius=0;
    phone_rectangle screen, cutout;
};
[[nodiscard]] inline phone_frame_layout phone_layout(int index,phone_frame_style style,int video_width,int video_height) {
    phone_frame_layout out;
    out.width=static_cast<float>(std::max(video_width,1));
    out.height=static_cast<float>(std::max(video_height,1));
    out.screen={0,0,out.width,out.height};
    if (style==phone_frame_style::off) return out;
    bool const known=index>0 && index<=static_cast<int>(phone_profiles.size());
    // Unknown/iPad/Mac streams retain their own proportions. A manual choice
    // can add a phone frame without inventing a sender model.
    if (!known && style==phone_frame_style::automatic) return out;
    out.enabled=true;out.landscape=video_width>video_height;
    float sw=static_cast<float>(std::min(std::max(video_width,1),std::max(video_height,1)));
    float sh=static_cast<float>(std::max({video_width,video_height,1}));
    phone_camera camera=phone_camera::none;
    if (known) {
        auto const &profile=phone_profiles[static_cast<std::size_t>(index-1)];
        sw=profile.screen_width;sh=profile.screen_height;
        camera=profile.camera;
    }
    if (style==phone_frame_style::rounded) camera=phone_camera::none;
    if (style==phone_frame_style::island) camera=phone_camera::island;
    // The mirrored screen is the complete window: no device body or bezel.
    out.width=sw;out.height=sh;out.screen={0,0,sw,sh};out.camera=camera;
    out.screen_radius=sw*(camera==phone_camera::island?0.14F:0.12F);
    out.outer_radius=out.screen_radius;
    if (camera==phone_camera::island) {
        float const cw=sw*(20.69F/65.08F),ch=sw*(6.07F/65.08F);
        out.cutout={(sw-cw)*0.5F,sw*0.028F,cw,ch};out.camera_radius=ch*0.5F;
    }
    if (out.landscape) {
        // Rotate the screen anticlockwise: its camera sits on the left.
        out.screen={0,0,sh,sw};
        auto const r=out.cutout;
        out.cutout={r.y,sw-r.x-r.width,r.height,r.width};
        out.width=sh;out.height=sw;
    }
    return out;
}
[[nodiscard]] inline phone_rectangle phone_content_rectangle(phone_frame_layout const &shell,int width,int height) {
    float scale=std::min(shell.screen.width/std::max(width,1),shell.screen.height/std::max(height,1));
    return {shell.screen.x+(shell.screen.width-width*scale)*0.5F,
            shell.screen.y+(shell.screen.height-height*scale)*0.5F,width*scale,height*scale};
}

}
