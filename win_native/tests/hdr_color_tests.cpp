// SPDX-License-Identifier: MIT
// Read back the real D3D11 shader with known PQ/HLG reference gray levels.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
extern "C" {
#include <libavutil/frame.h>
#include <libavutil/pixfmt.h>
}
import std;
import uxplay_clock;
import uxplay_media_types;
import uxplay_gpu_device;
import uxplay_video_frame;
import uxplay_video_presenter;
using namespace uxplay;

static void require(bool value,std::string const &why){if(!value)throw std::runtime_error(why);}
static std::unique_ptr<decoded_frame> gray_frame(AVPixelFormat format,AVColorTransferCharacteristic transfer,
    std::array<double,4> levels) {
    AVFrame *frame=av_frame_alloc();require(frame!=nullptr,"frame allocation");
    frame->width=256;frame->height=64;frame->format=format;
    frame->color_trc=transfer;frame->color_primaries=AVCOL_PRI_BT2020;
    frame->colorspace=AVCOL_SPC_BT2020_NCL;frame->color_range=AVCOL_RANGE_MPEG;
    require(av_frame_get_buffer(frame,32)>=0,"frame buffers");
    bool packed=format==AV_PIX_FMT_P010LE;
    for(int y=0;y<64;++y) {
        auto *row=reinterpret_cast<std::uint16_t*>(frame->data[0]+y*frame->linesize[0]);
        for(int x=0;x<256;++x) {
            unsigned code=static_cast<unsigned>(std::lround(64+876*levels[static_cast<std::size_t>(x/64)]));
            row[x]=static_cast<std::uint16_t>(packed?code<<6:code);
        }
    }
    for(int p=1;p<(packed?2:3);++p)for(int y=0;y<32;++y) {
        auto *row=reinterpret_cast<std::uint16_t*>(frame->data[p]+y*frame->linesize[p]);
        std::fill_n(row,packed?256:128,static_cast<std::uint16_t>(packed?512<<6:512));
    }
    auto value=decoded_frame::create(frame);require(value.has_value(),value?"":value.error().describe());
    return std::move(*value);
}
int main() {
    try {
        auto gpu=gpu_device::create(gpu_preference::automatic);require(gpu.has_value(),gpu?"":gpu.error().describe());
        HWND window=CreateWindowExW(0,L"STATIC",L"Ciao HDR test",WS_POPUP,0,0,256,64,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        require(window!=nullptr,"hidden test window");
        auto presenter=video_presenter::create(**gpu,window,16'666'667,{});
        require(presenter.has_value(),presenter?"":presenter.error().describe());
        auto check=[&](char const *name,AVPixelFormat format,AVColorTransferCharacteristic transfer,
            std::array<double,4> levels,std::array<int,4> expected) {
            auto frame=gray_frame(format,transfer,levels);
            require(frame->bit_depth()==10,"ten-bit frame not retained");
            if(transfer==AVCOL_TRC_UNSPECIFIED)frame->set_color_fallback(AVCOL_TRC_SMPTE2084,AVCOL_PRI_BT2020,AVCOL_SPC_BT2020_NCL,AVCOL_RANGE_MPEG);
            (*presenter)->submit(media_source::airplay,std::move(frame),clock::now_ns());
            auto capture=(*presenter)->capture(std::chrono::seconds(3));
            require(capture.has_value(),capture?"":capture.error().describe());
            std::array<int,4> actual{};
            for(int i=0;i<4;++i) {
                std::size_t at=(32*256+32+static_cast<std::size_t>(i)*64)*4;
                int b=capture->pixels[at],g=capture->pixels[at+1],r=capture->pixels[at+2];actual[static_cast<std::size_t>(i)]=r;
                require(std::abs(r-expected[static_cast<std::size_t>(i)])<=4 && std::abs(g-r)<=2 && std::abs(b-r)<=2,
                    std::format("{} tile {}: RGB {},{},{} expected {}",name,i,r,g,b,expected[static_cast<std::size_t>(i)]));
                if(i)require(actual[static_cast<std::size_t>(i)]>actual[static_cast<std::size_t>(i-1)],"gray ramp collapsed");
            }
            std::println("PASS {}: [{}, {}, {}, {}]",name,actual[0],actual[1],actual[2],actual[3]);
            (*presenter)->release_source(media_source::airplay,false);
        };
        // PQ signal codes for 0, 100, 203 and 1000 cd/m^2, using ST.2084.
        check("PQ planar 10-bit",AV_PIX_FMT_YUV420P10LE,AVCOL_TRC_SMPTE2084,
            {0,0.5080784215,0.580688881,0.7518270962},{0,157,191,255});
        check("PQ P010 packed 10-bit",AV_PIX_FMT_P010LE,AVCOL_TRC_SMPTE2084,
            {0,0.5080784215,0.580688881,0.7518270962},{0,157,191,255});
        check("PQ from container fallback",AV_PIX_FMT_YUV420P10LE,AVCOL_TRC_UNSPECIFIED,
            {0,0.5080784215,0.580688881,0.7518270962},{0,157,191,255});
        check("HLG planar 10-bit",AV_PIX_FMT_YUV420P10LE,AVCOL_TRC_ARIB_STD_B67,
            {0,0.5,0.75,1},{0,124,191,255});
        check("SDR 10-bit passthrough",AV_PIX_FMT_P010LE,AVCOL_TRC_BT709,
            {0,0.25,0.5,1},{0,64,128,255});
        presenter->reset();gpu->reset();DestroyWindow(window);
        return 0;
    } catch(std::exception const &error){std::println(std::cerr,"{}",error.what());return 1;}
}
