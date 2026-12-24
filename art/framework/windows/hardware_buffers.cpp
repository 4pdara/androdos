// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// See hardware_buffers.h.
#include "hardware_buffers.h"
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <new>

const AndroDosBufferBridge* AndroDosBuffers() {
    static const AndroDosBufferBridge* const bridge=[]()->const AndroDosBufferBridge* {
        HMODULE vm=GetModuleHandleW(L"AndroDosArtVm.dll");
        using Get=const AndroDosBufferBridge* (*)();
        auto get=vm?reinterpret_cast<Get>(reinterpret_cast<void*>(GetProcAddress(vm,"AndroDosArtVmBufferBridge"))):nullptr;
        return get?get():nullptr;
    }();
    return bridge;
}
const uint32_t* AndroDosBufferPixels(const AndroDosBufferView& v,std::vector<uint32_t>& out,uint32_t* row) {
    if(v.format==1 || v.format==2) {  // RGBA_8888, RGBX_8888 (its X is 255: the engine made it)
        *row=v.plane[0].row/4;return reinterpret_cast<const uint32_t*>(v.plane[0].data);
    }
    const bool yuv=v.planes==3 && v.plane[0].pixel==1;  // 8 bits a sample
    if(!yuv && v.format!=3 && v.format!=4)return nullptr;  // RGB_888, RGB_565
    try{out.resize(static_cast<size_t>(v.width)*v.height);}catch(const std::bad_alloc&){return nullptr;}
    *row=v.width;uint32_t* to=out.data();
    const auto byte=[](int32_t value){return static_cast<uint32_t>(std::clamp(value,0,255));};
    for(uint32_t y=0;y<v.height;++y) {
        const uint8_t* from=v.plane[0].data+static_cast<size_t>(y)*v.plane[0].row;
        if(yuv) {
            const uint8_t *us=v.plane[1].data+static_cast<size_t>(y/2)*v.plane[1].row,*vs=v.plane[2].data+static_cast<size_t>(y/2)*v.plane[2].row;
            for(uint32_t x=0;x<v.width;++x) {  // camera_frame.h's nv21_to_pixels
                const int32_t luma=(from[x]<<16)+32768,cb=us[x/2*v.plane[1].pixel]-128,cr=vs[x/2*v.plane[2].pixel]-128;
                *to++=0xFF000000u|(byte((luma+116130*cb)>>16)<<16)|(byte((luma-22554*cb-46802*cr)>>16)<<8)|byte((luma+91881*cr)>>16);
            }
        } else if(v.format==3) {
            for(uint32_t x=0;x<v.width;++x,from+=3)*to++=0xFF000000u|(uint32_t{from[2]}<<16)|(uint32_t{from[1]}<<8)|from[0];
        } else {
            for(uint32_t x=0;x<v.width;++x,from+=2) {
                const uint32_t c=from[0]|(uint32_t{from[1]}<<8),r=c>>11,g=(c>>5)&63,b=c&31;
                *to++=0xFF000000u|(((b<<3)|(b>>2))<<16)|(((g<<2)|(g>>4))<<8)|((r<<3)|(r>>2));
            }
        }
    }
    return out.data();
}
