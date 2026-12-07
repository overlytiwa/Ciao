// SPDX-License-Identifier: MIT
// A cached, per-pixel soft shadow. No image assets or polling while idle.
#pragma once
struct ciao_shadow {
    HWND popup=nullptr;
    HDC pixels_dc=nullptr;
    HBITMAP bitmap=nullptr;
    HGDIOBJ previous=nullptr;
    int width=0,height=0,radius=0,padding=0;
    ~ciao_shadow() { reset();if(popup)DestroyWindow(popup); }
    void reset() {
        if(pixels_dc){SelectObject(pixels_dc,previous);DeleteObject(bitmap);DeleteDC(pixels_dc);}
        pixels_dc=nullptr;bitmap=nullptr;previous=nullptr;width=height=0;
    }
    void hide() { if(popup)ShowWindow(popup,SW_HIDE);reset(); }
    void update(HWND owner,int curve,float opacity,bool enabled) {
        if(!enabled || !IsWindowVisible(owner) || IsIconic(owner) || IsZoomed(owner)){hide();return;}
        RECT bounds{};GetWindowRect(owner,&bounds);
        int pad=MulDiv(42,static_cast<int>(GetDpiForWindow(owner)),96);
        int w=bounds.right-bounds.left+2*pad,h=bounds.bottom-bounds.top+2*pad;
        if(w<=2*pad || h<=2*pad)return;
        if(!popup)popup=CreateWindowExW(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,
            L"STATIC",L"Ciao shadow",WS_POPUP,0,0,0,0,owner,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!popup)return;
        if(w!=width || h!=height || curve!=radius || pad!=padding) {
            reset();width=w;height=h;radius=curve;padding=pad;
            BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
            info.bmiHeader.biWidth=w;info.bmiHeader.biHeight=-h;info.bmiHeader.biPlanes=1;
            info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
            void *memory=nullptr;pixels_dc=CreateCompatibleDC(nullptr);
            bitmap=CreateDIBSection(pixels_dc,&info,DIB_RGB_COLORS,&memory,nullptr,0);
            if(!bitmap || !memory){reset();return;}
            previous=SelectObject(pixels_dc,bitmap);
            float const halfw=(w-2*pad)*0.5F,halfh=(h-2*pad)*0.5F;
            float const sigma=pad/2.8F,offset=pad/5.0F;
            auto distance=[&](float x,float y){
                float qx=std::abs(x)-halfw+curve,qy=std::abs(y)-halfh+curve;
                return std::hypot(std::max(qx,0.0F),std::max(qy,0.0F))+std::min(std::max(qx,qy),0.0F)-curve;
            };
            auto *out=static_cast<std::uint32_t*>(memory);
            for(int y=0;y<h;++y)for(int x=0;x<w;++x) {
                float px=x+0.5F-w*0.5F,py=y+0.5F-h*0.5F;
                float body=distance(px,py),shadow=std::max(distance(px,py-offset),0.0F);
                float a=body<0?0:65.0F*std::exp(-0.5F*shadow*shadow/(sigma*sigma));
                out[static_cast<std::size_t>(y)*w+x]=static_cast<std::uint32_t>(std::clamp(a,0.0F,255.0F))<<24;
            }
        }
        POINT point{bounds.left-pad,bounds.top-pad},origin{};SIZE size{w,h};
        BLENDFUNCTION blend{AC_SRC_OVER,0,static_cast<BYTE>(std::clamp(opacity,0.0F,1.0F)*255),AC_SRC_ALPHA};
        UpdateLayeredWindow(popup,nullptr,&point,&size,pixels_dc,&origin,0,&blend,ULW_ALPHA);
        ShowWindow(popup,SW_SHOWNOACTIVATE);
    }
};
