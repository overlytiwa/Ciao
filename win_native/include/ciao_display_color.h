// SPDX-License-Identifier: MIT
// Read-only Windows/DXGI display color queries. The including file supplies
// windows.h, dxgi1_6.h, wrl/client.h and the C++ standard library.
#pragma once
namespace ciao {
struct display_color {
    std::wstring name;
    unsigned bits=0;
    int color_space=-1;
    bool advanced_known=false,advanced_supported=false,advanced_enabled=false;
};
inline std::vector<display_color> display_colors() {
    std::vector<display_color> result;
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if(FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))return result;
    for(UINT a=0;;++a) {
        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        if(factory->EnumAdapters1(a,&adapter)==DXGI_ERROR_NOT_FOUND)break;
        if(!adapter)continue;
        for(UINT o=0;;++o) {
            Microsoft::WRL::ComPtr<IDXGIOutput> output;
            if(adapter->EnumOutputs(o,&output)==DXGI_ERROR_NOT_FOUND)break;
            if(!output)continue;
            Microsoft::WRL::ComPtr<IDXGIOutput6> modern;
            DXGI_OUTPUT_DESC1 description{};
            if(FAILED(output.As(&modern)) || FAILED(modern->GetDesc1(&description)) || !description.AttachedToDesktop)continue;
            result.push_back({description.DeviceName,description.BitsPerColor,static_cast<int>(description.ColorSpace)});
        }
    }
    for(int attempt=0;attempt<3;++attempt) {
        UINT32 np=0,nm=0;
        if(GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS,&np,&nm)!=ERROR_SUCCESS)break;
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(np);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(nm);
        LONG status=QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS,&np,paths.data(),&nm,modes.data(),nullptr);
        if(status==ERROR_INSUFFICIENT_BUFFER)continue;
        if(status!=ERROR_SUCCESS)break;
        for(UINT32 i=0;i<np;++i) {
            DISPLAYCONFIG_SOURCE_DEVICE_NAME name{};
            name.header={DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME,sizeof(name),paths[i].sourceInfo.adapterId,paths[i].sourceInfo.id};
            DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO color{};
            color.header={DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO,sizeof(color),paths[i].targetInfo.adapterId,paths[i].targetInfo.id};
            if(DisplayConfigGetDeviceInfo(&name.header)!=ERROR_SUCCESS || DisplayConfigGetDeviceInfo(&color.header)!=ERROR_SUCCESS)continue;
            for(auto &entry:result)if(entry.name==name.viewGdiDeviceName) {
                entry.advanced_known=true;entry.advanced_supported=color.advancedColorSupported!=0;
                entry.advanced_enabled=color.advancedColorEnabled!=0;
            }
        }
        break;
    }
    return result;
}
}
