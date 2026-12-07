// SPDX-License-Identifier: MIT
// Render a supplied PNG with the actual Ciao D3D11 pipeline, without AirPlay.
// This is a build/test tool and is not installed with Ciao.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dwmapi.h>
#include <wincodec.h>
#include <wrl/client.h>
extern "C" {
#include <libavutil/frame.h>
#include <libavutil/pixfmt.h>
}
import std;
import uxplay_status;
import uxplay_clock;
import uxplay_media_types;
import uxplay_gpu_device;
import uxplay_video_frame;
import uxplay_video_window;
import uxplay_video_presenter;
import uxplay_phone_frame;
import uxplay_system_tuning;
using Microsoft::WRL::ComPtr;

static void require(HRESULT code,char const *stage) {
    if(FAILED(code))throw std::runtime_error(std::format("{}: 0x{:08x}",stage,static_cast<unsigned long>(code)));
}
static void check(bool condition,char const *stage) {
    if(!condition)throw std::runtime_error(stage);
}
template<class Predicate> static void await_window(Predicate ready,char const *stage) {
    for(int i=0;i<100;++i) {
        if(ready())return;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    throw std::runtime_error(stage);
}
static void check_phone_window(uxplay::video_window &window,int model,int width,int height) {
    HWND handle=static_cast<HWND>(window.native_handle());
    auto layout=uxplay::phone_layout(model,uxplay::phone_frame_style::automatic,width,height);
    auto aspect_matches=[&](float expected) {
        RECT client{};GetClientRect(handle,&client);
        return client.bottom>0 && std::abs(static_cast<float>(client.right)/client.bottom-expected)<0.004F;
    };
    auto shaped=[&] {
        HRGN region=CreateRectRgn(0,0,0,0);
        int type=GetWindowRgn(handle,region);
        RECT client{};GetClientRect(handle,&client);
        bool result=type==COMPLEXREGION && !PtInRegion(region,0,0) && PtInRegion(region,client.right/2,client.bottom/2);
        DeleteObject(region);return result;
    };
    await_window([&]{return window.visible() && shaped() && aspect_matches(layout.width/layout.height);},"Phone window dimensions/region");
    check((GetWindowLongPtrW(handle,GWL_STYLE)&WS_CAPTION)==0,"Phone window still has a title bar");
    RECT outer{},client{};GetWindowRect(handle,&outer);GetClientRect(handle,&client);
    check(outer.right-outer.left==client.right && outer.bottom-outer.top==client.bottom,"Phone window has nonclient margins");
    RECT resized=outer;resized.right+=80;resized.bottom+=25;
    SendMessageW(handle,WM_SIZING,WMSZ_BOTTOMRIGHT,reinterpret_cast<LPARAM>(&resized));
    check(std::abs(static_cast<float>(resized.right-resized.left)/(resized.bottom-resized.top)-layout.width/layout.height)<0.004F,"Resize constraint lost phone proportions");
    window.toggle_fullscreen();
    await_window([&]{
        if(!window.fullscreen())return false;
        MONITORINFO monitor{sizeof(MONITORINFO)};GetMonitorInfoW(MonitorFromWindow(handle,MONITOR_DEFAULTTONEAREST),&monitor);
        RECT bounds{};GetWindowRect(handle,&bounds);
        return EqualRect(&bounds,&monitor.rcMonitor)!=FALSE;
    },"Full screen did not fill monitor");
    window.toggle_fullscreen();
    await_window([&]{return !window.fullscreen() && shaped() && aspect_matches(layout.width/layout.height);},"Phone shape not restored after full screen");
    window.show_for_video(height,width);
    await_window([&]{return aspect_matches(layout.height/layout.width) && shaped();},"Phone rotation did not resize window");
    window.show_for_video(width,height);
    await_window([&]{return aspect_matches(layout.width/layout.height) && shaped();},"Phone portrait shape not restored");
    std::println("PASS phone window: frameless, shaped, proportional resize, fullscreen restore, rotation");
}
static void save_png(IWICImagingFactory *factory,std::wstring const &path,uxplay::captured_picture const &picture) {
    ComPtr<IWICStream> stream;require(factory->CreateStream(&stream),"CreateStream");
    require(stream->InitializeFromFilename(path.c_str(),GENERIC_WRITE),"Initialize output");
    ComPtr<IWICBitmapEncoder> encoder;require(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder),"CreateEncoder");
    require(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache),"Initialize encoder");
    ComPtr<IWICBitmapFrameEncode> frame;ComPtr<IPropertyBag2> options;
    require(encoder->CreateNewFrame(&frame,&options),"CreateNewFrame");require(frame->Initialize(options.Get()),"Initialize frame");
    require(frame->SetSize(static_cast<UINT>(picture.width),static_cast<UINT>(picture.height)),"SetSize");
    WICPixelFormatGUID format=GUID_WICPixelFormat32bppBGRA;require(frame->SetPixelFormat(&format),"SetPixelFormat");
    require(frame->WritePixels(static_cast<UINT>(picture.height),static_cast<UINT>(picture.width*4),
        static_cast<UINT>(picture.pixels.size()),const_cast<BYTE *>(picture.pixels.data())),"WritePixels");
    require(frame->Commit(),"Commit frame");require(encoder->Commit(),"Commit PNG");
}
// Capture only this test window and a temporary backdrop of its own. This
// verifies the actual layered-window shadow and DWM presentation, not a mockup.
static void save_window_preview(IWICImagingFactory *wic,HWND phone,std::wstring output) {
    RECT bounds{};GetWindowRect(phone,&bounds);
    int pad=MulDiv(45,static_cast<int>(GetDpiForWindow(phone)),96);
    MONITORINFO monitor{sizeof(MONITORINFO)};GetMonitorInfoW(MonitorFromWindow(phone,MONITOR_DEFAULTTONEAREST),&monitor);
    double fit=std::min({1.0,static_cast<double>(monitor.rcWork.right-monitor.rcWork.left-2*pad-4)/(bounds.right-bounds.left),
        static_cast<double>(monitor.rcWork.bottom-monitor.rcWork.top-2*pad-4)/(bounds.bottom-bounds.top)});
    if(fit<1) {
        int w=static_cast<int>(std::lround((bounds.right-bounds.left)*fit)),h=static_cast<int>(std::lround((bounds.bottom-bounds.top)*fit));
        SetWindowPos(phone,nullptr,monitor.rcWork.left+(monitor.rcWork.right-monitor.rcWork.left-w)/2,
            monitor.rcWork.top+(monitor.rcWork.bottom-monitor.rcWork.top-h)/2,w,h,SWP_NOZORDER|SWP_NOACTIVATE);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));GetWindowRect(phone,&bounds);
    }
    HBRUSH color=CreateSolidBrush(RGB(92,185,202));
    WNDCLASSW klass{};klass.lpfnWndProc=DefWindowProcW;klass.hInstance=GetModuleHandleW(nullptr);
    klass.lpszClassName=L"Ciao.Test.Backdrop";klass.hbrBackground=color;RegisterClassW(&klass);
    int width=bounds.right-bounds.left+2*pad,height=bounds.bottom-bounds.top+2*pad;
    HWND background=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,klass.lpszClassName,L"",WS_POPUP,
        bounds.left-pad,bounds.top-pad,width,height,nullptr,nullptr,klass.hInstance,nullptr);
    SetWindowPos(background,phone,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);
    UpdateWindow(background);std::this_thread::sleep_for(std::chrono::milliseconds(150));DwmFlush();
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=width;
    info.bmiHeader.biHeight=-height;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
    HDC screen=GetDC(nullptr),memory=CreateCompatibleDC(screen);void *pixels=nullptr;
    HBITMAP image=CreateDIBSection(memory,&info,DIB_RGB_COLORS,&pixels,nullptr,0);auto previous=SelectObject(memory,image);
    BitBlt(memory,0,0,width,height,screen,bounds.left-pad,bounds.top-pad,SRCCOPY|CAPTUREBLT);
    uxplay::captured_picture picture;picture.width=width;picture.height=height;
    auto *bytes=static_cast<std::uint8_t*>(pixels);picture.pixels.assign(bytes,bytes+static_cast<std::size_t>(width)*height*4);
    for(std::size_t i=3;i<picture.pixels.size();i+=4)picture.pixels[i]=255;
    auto dot=output.rfind(L'.');output.insert(dot==std::wstring::npos?output.size():dot,L"-window");
    save_png(wic,output,picture);
    SelectObject(memory,previous);DeleteObject(image);DeleteDC(memory);ReleaseDC(nullptr,screen);
    DestroyWindow(background);UnregisterClassW(klass.lpszClassName,klass.hInstance);DeleteObject(color);
}
int main(int argc,char **argv) {
    if(argc<4){std::println("phone_frame_preview <input.png> <model ID> <output.png> [seconds]");return 2;}
    try {
        (void)uxplay::system_tuning::apply_process_tuning();
        require(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),"CoInitializeEx");
        ComPtr<IWICImagingFactory> wic;require(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&wic)),"WIC");
        ComPtr<IWICBitmapDecoder> decoder;auto input=uxplay::utf8_to_utf16(argv[1]);
        require(wic->CreateDecoderFromFilename(input.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,&decoder),"Open PNG");
        ComPtr<IWICBitmapFrameDecode> image;require(decoder->GetFrame(0,&image),"GetFrame");
        UINT w=0,h=0;require(image->GetSize(&w,&h),"GetSize");
        ComPtr<IWICBitmapSource> rgba;require(WICConvertBitmapSource(GUID_WICPixelFormat32bppRGBA,image.Get(),&rgba),"Convert RGBA");
        std::vector<BYTE> pixels(static_cast<std::size_t>(w)*h*4);require(rgba->CopyPixels(nullptr,w*4,static_cast<UINT>(pixels.size()),pixels.data()),"Read pixels");
        AVFrame *raw=av_frame_alloc();if(!raw)throw std::bad_alloc{};
        raw->width=static_cast<int>(w);raw->height=static_cast<int>(h);raw->format=AV_PIX_FMT_YUV420P;
        raw->colorspace=AVCOL_SPC_BT709;raw->color_range=AVCOL_RANGE_JPEG;
        if(av_frame_get_buffer(raw,32)<0){av_frame_free(&raw);throw std::runtime_error("Allocate YUV frame");}
        auto value=[&](UINT x,UINT y,int channel){return static_cast<float>(pixels[(static_cast<std::size_t>(std::min(y,h-1))*w+std::min(x,w-1))*4+channel]);};
        auto byte=[](float f){return static_cast<std::uint8_t>(std::clamp(std::lround(f),0L,255L));};
        for(UINT y=0;y<h;++y)for(UINT x=0;x<w;++x) raw->data[0][y*raw->linesize[0]+x]=byte(0.2126F*value(x,y,0)+0.7152F*value(x,y,1)+0.0722F*value(x,y,2));
        for(UINT y=0;y<h;y+=2)for(UINT x=0;x<w;x+=2) {
            float r=0,g=0,b=0;for(UINT dy=0;dy<2;++dy)for(UINT dx=0;dx<2;++dx){r+=value(x+dx,y+dy,0)*0.25F;g+=value(x+dx,y+dy,1)*0.25F;b+=value(x+dx,y+dy,2)*0.25F;}
            float luma=0.2126F*r+0.7152F*g+0.0722F*b;
            raw->data[1][(y/2)*raw->linesize[1]+x/2]=byte(128+(b-luma)/1.8556F);
            raw->data[2][(y/2)*raw->linesize[2]+x/2]=byte(128+(r-luma)/1.5748F);
        }
        auto picture=uxplay::decoded_frame::create(raw);if(!picture)throw std::runtime_error(picture.error().describe());
        auto device=uxplay::gpu_device::create(uxplay::gpu_preference::automatic);if(!device)throw std::runtime_error(device.error().describe());
        std::atomic<bool> done=false;
        std::atomic<bool> hidden=false;
        std::atomic<int> effect_calls=0;
        std::atomic<int> presses=0,moves=0,lifts=0,homes=0,recents=0;
        std::atomic<double> press_y=0;
        std::atomic<uxplay::video_window*> active_window{nullptr};
        std::atomic<uxplay::video_presenter*> active_presenter{nullptr};
        uxplay::window_callbacks callbacks;
        callbacks.on_pointer=[&](uxplay::pointer_action action,double,double y){
            if(action==uxplay::pointer_action::press){++presses;press_y.store(y);}
            else if(action==uxplay::pointer_action::move)++moves;
            else ++lifts;
        };
        callbacks.on_home_button=[&]{++homes;};callbacks.on_recent_apps=[&]{++recents;};
        callbacks.on_client_resized=[&](int width,int height){if(auto *output=active_presenter.load())output->resize(width,height);};
        callbacks.on_close_requested=[&]{done.store(true);if(auto *shown=active_window.load())shown->hide();};
        callbacks.on_visual_transition=[&](float blur){++effect_calls;if(auto *output=active_presenter.load())output->set_transition_blur(blur);};
        callbacks.on_visual_hidden=[&]{hidden.store(true);if(auto *output=active_presenter.load())output->release_source(uxplay::media_source::airplay,false);};
        auto window=uxplay::video_window::create(L"Ciao phone frame preview",std::move(callbacks),false,false);
        if(!window)throw std::runtime_error(window.error().describe());
        active_window.store(window->get());
        int model=uxplay::phone_model_index(argv[2]);if(!model)throw std::runtime_error("Unknown model for preview");
        (*window)->set_phone_frame(model,uxplay::phone_frame_style::automatic);
        auto presenter=uxplay::video_presenter::create(**device,(*window)->native_handle(),16'666'667,
            [&](std::optional<uxplay::presented_stream> shown){if(shown)(*window)->show_for_video(shown->width,shown->height);});
        if(!presenter)throw std::runtime_error(presenter.error().describe());
        active_presenter.store(presenter->get());
        (*presenter)->set_phone_frame(model,uxplay::phone_frame_style::automatic);
        (*window)->show_for_video(static_cast<int>(w),static_cast<int>(h));
        (*presenter)->submit(uxplay::media_source::airplay,std::move(*picture),uxplay::clock::now_ns());
        std::this_thread::sleep_for(std::chrono::milliseconds(450));
        auto capture=(*presenter)->capture(std::chrono::seconds(3),true);
        if(!capture)throw std::runtime_error(capture.error().describe());
        save_png(wic.Get(),uxplay::utf8_to_utf16(argv[3]),*capture);
        save_window_preview(wic.Get(),static_cast<HWND>((*window)->native_handle()),uxplay::utf8_to_utf16(argv[3]));
        std::println("Rendered {}: {}x{}",uxplay::phone_model_name(model),capture->width,capture->height);
        check_phone_window(**window,model,static_cast<int>(w),static_cast<int>(h));
        {
            HWND handle=static_cast<HWND>((*window)->native_handle());RECT client{};GetClientRect(handle,&client);
            POINT edge{client.right/2,client.bottom-1},screen=edge;ClientToScreen(handle,&screen);
            check(SendMessageW(handle,WM_NCHITTEST,0,MAKELPARAM(screen.x,screen.y))==HTBOTTOM,"Mirror edge must remain resizable");
            (*window)->set_remote_control(true,true);
            check(SendMessageW(handle,WM_NCHITTEST,0,MAKELPARAM(screen.x,screen.y))==HTCLIENT,"Control bottom edge swallowed by resize handle");
            SendMessageW(handle,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(edge.x,edge.y));
            SendMessageW(handle,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(edge.x,client.bottom/2));
            SendMessageW(handle,WM_LBUTTONUP,0,MAKELPARAM(edge.x,client.bottom/2));
            check(presses.load()==1 && moves.load()>=1 && lifts.load()==1 && press_y.load()>0.99,"Bottom-edge drag did not reach phone input callbacks");
            SendMessageW(handle,WM_KEYDOWN,VK_F6,0);SendMessageW(handle,WM_KEYUP,VK_F6,0);
            SendMessageW(handle,WM_KEYDOWN,VK_F7,0);SendMessageW(handle,WM_KEYUP,VK_F7,0);
            check(homes.load()==1 && recents.load()==1,"Home/recent-app shortcuts did not reach navigation callbacks");
            (*window)->set_remote_control(false,false);
            std::println("PASS Control bottom-edge swipe, release, Home and Recent Apps shortcuts");
        }
        int duration=argc>4?std::stoi(argv[4]):1;
        for(int i=0;i<duration*10 && !done.load();++i)std::this_thread::sleep_for(std::chrono::milliseconds(100));
        PostMessageW(static_cast<HWND>((*window)->native_handle()),WM_CLOSE,0,0);
        await_window([&]{return done.load();},"Close did not request disconnection");
        await_window([&]{return hidden.load();},"Blur-out did not hide the window");
        check(!IsWindowVisible(static_cast<HWND>((*window)->native_handle())),"Window still visible after blur-out");
        check(effect_calls.load()>=2,"Connect/disconnect effect callbacks missing");
        std::println("PASS connect/disconnect transitions and final hide");
        std::println("PASS phone window close callback");
        (*window)->detach_callbacks();presenter->reset();window->reset();device->reset();CoUninitialize();return 0;
    } catch(std::exception const &error) {std::println(std::cerr,"{}",error.what());return 1;}
}
