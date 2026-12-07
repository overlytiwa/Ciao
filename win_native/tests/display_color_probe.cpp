// SPDX-License-Identifier: MIT
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <vector>
#include <string>
#include <iostream>
#include "ciao_display_color.h"
int main() {
    auto displays=ciao::display_colors();
    std::cout<<"{\"displays\":[";
    for(std::size_t i=0;i<displays.size();++i) {
        auto const &d=displays[i];if(i)std::cout<<',';
        std::cout<<"{\"index\":"<<i<<",\"bits_per_color\":"<<d.bits<<",\"dxgi_color_space\":"<<d.color_space
            <<",\"advanced_color_query_succeeded\":"<<(d.advanced_known?"true":"false")
            <<",\"advanced_color_supported\":"<<(d.advanced_supported?"true":"false")
            <<",\"advanced_color_enabled\":"<<(d.advanced_enabled?"true":"false")<<'}';
    }
    std::cout<<"]}\n";
    return displays.empty()?1:0;
}
