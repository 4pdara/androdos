// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The Back button in the title bar of an app's window, beside Windows' own
// caption buttons (art/framework/WINDOW-HOST.md "Back"). Windows draws the
// title bar, so the button is a small window of its own that the app's window
// owns: it is above its owner and nothing else, follows it, and shows only
// what it draws (UpdateLayeredWindow), so the title bar's colour stays behind
// it. It is made of Windows' own Button class: a screen reader finds a button
// by its name and can press it. It never takes the focus, and it is neither in
// the taskbar nor in Alt+Tab. Window thread only.
#pragma once
#include <windows.h>
#include <commctrl.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace androdos_back {
inline constexpr wchar_t kClass[]=L"AndroDosBackButton";
struct Colours{COLORREF back=RGB(0xf3,0xf3,0xf3),glyph=RGB(0,0,0),hot_back=0,hot_glyph=0;bool solid=false,dark=false;};
struct Button {
    HWND window=nullptr,owner=nullptr,tip=nullptr;void (*press)(HWND)=nullptr;
    bool right_to_left=false,active=false,hovering=false,pressed=false,inside=false,covers_title=false,drawn=false;
    int width=0,height=0;Colours colours;
};
inline WNDPROC& button_procedure(){static WNDPROC procedure=nullptr;return procedure;}
template<typename T> void find(T& target,const wchar_t* library,const char* name) {
    HMODULE module=LoadLibraryExW(library,nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    target=module?reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(module,name))):nullptr;
}
inline bool dwm_attribute(HWND window,DWORD attribute,void* value,DWORD size) {
    static HRESULT (WINAPI* get)(HWND,DWORD,PVOID,DWORD)=nullptr;static bool looked=false;
    if(!looked){looked=true;find(get,L"dwmapi.dll","DwmGetWindowAttribute");}
    return get && SUCCEEDED(get(window,attribute,value,size));
}
inline UINT dpi_of(HWND window) {
    static UINT (WINAPI* get)(HWND)=nullptr;static bool looked=false;
    if(!looked){looked=true;find(get,L"user32.dll","GetDpiForWindow");}
    const UINT dpi=get?get(window):0;return dpi?dpi:USER_DEFAULT_SCREEN_DPI;
}
// Where Windows' caption buttons are, on the screen: from the desktop
// compositor, else from the window's own title bar, else from the sizes
// Windows gives them (a desktop without either: Wine).
inline bool caption_buttons(HWND owner,RECT& bounds) {
    RECT outer{};if(!GetWindowRect(owner,&outer))return false;
    const int least=MulDiv(16,static_cast<int>(dpi_of(owner)),USER_DEFAULT_SCREEN_DPI);
    RECT found{};
    if(dwm_attribute(owner,5 /*DWMWA_CAPTION_BUTTON_BOUNDS*/,&found,sizeof(found)) && found.right-found.left>=3*least && found.bottom-found.top>=least) {
        OffsetRect(&found,outer.left,outer.top);bounds=found;return true;
    }
    TITLEBARINFOEX info{};info.cbSize=sizeof(info);SendMessageW(owner,WM_GETTITLEBARINFOEX,0,reinterpret_cast<LPARAM>(&info));
    SetRectEmpty(&found);
    for(int part:{2,3,5})if(!(info.rgstate[part]&STATE_SYSTEM_INVISIBLE))UnionRect(&found,&found,&info.rgrect[part]);  // minimize, maximize, close
    if(found.right-found.left<3*least || found.bottom-found.top<least) {
        POINT client{0,0};if(!ClientToScreen(owner,&client))return false;
        const int frame=client.x-outer.left,width=GetSystemMetrics(SM_CXSIZE),height=GetSystemMetrics(SM_CYSIZE);
        found=RECT{outer.right-frame-3*width,client.y-height,outer.right-frame,client.y};
        if(width<=0 || height<=0 || found.top<outer.top)return false;
    }
    bounds=found;return true;
}
// The colours of the title bar: a contrast theme's, the accent colour when the
// user chose to show it on title bars, else light (or dark, if the window asks for it).
inline Colours title_colours(HWND owner,bool active) {
    Colours out;
    HIGHCONTRASTW contrast{};contrast.cbSize=sizeof(contrast);
    if(SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(contrast),&contrast,0) && (contrast.dwFlags&HCF_HIGHCONTRASTON)) {
        out.back=GetSysColor(active?COLOR_ACTIVECAPTION:COLOR_INACTIVECAPTION);out.glyph=GetSysColor(active?COLOR_CAPTIONTEXT:COLOR_INACTIVECAPTIONTEXT);
        out.hot_back=GetSysColor(COLOR_HIGHLIGHT);out.hot_glyph=GetSysColor(COLOR_HIGHLIGHTTEXT);out.solid=true;return out;
    }
    BOOL dark=FALSE;if(!dwm_attribute(owner,20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/,&dark,sizeof(dark)))dark=FALSE;
    if(dark)out.back=RGB(0x20,0x20,0x20);
    out.dark=dark!=FALSE;
    HKEY key=nullptr;
    if(active && RegOpenKeyExW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\DWM",0,KEY_READ,&key)==ERROR_SUCCESS) {
        const auto number=[key](const wchar_t* name,DWORD& value){DWORD type=0,size=sizeof(value);
            return RegQueryValueExW(key,name,nullptr,&type,reinterpret_cast<BYTE*>(&value),&size)==ERROR_SUCCESS && type==REG_DWORD;};
        DWORD shown=0,accent=0;
        if(number(L"ColorPrevalence",shown) && shown && number(L"AccentColor",accent)) {
            out.back=accent&0xffffff;  // 0xAABBGGRR
            out.dark=GetRValue(out.back)*299+GetGValue(out.back)*587+GetBValue(out.back)*114<140000;
        }
        RegCloseKey(key);
    }
    // An inactive title bar is grey, and so are its buttons.
    if(out.dark)out.glyph=active?RGB(0xff,0xff,0xff):RGB(0x9a,0x9a,0x9a);else out.glyph=active?RGB(0,0,0):RGB(0x75,0x75,0x75);
    out.hot_glyph=out.dark?RGB(0xff,0xff,0xff):RGB(0,0,0);
    return out;
}
// Whether the window's title reaches under the button (it is written from the
// left, after the icon, and Windows cuts it only at its own buttons).
inline bool title_reaches(HWND owner,int room) {
    wchar_t text[256]{};const int length=GetWindowTextW(owner,text,256);if(length<=0)return false;
    const int dpi=static_cast<int>(dpi_of(owner));
    static BOOL (WINAPI* parameters)(UINT,UINT,PVOID,UINT,UINT)=nullptr;static bool looked=false;
    if(!looked){looked=true;find(parameters,L"user32.dll","SystemParametersInfoForDpi");}
    NONCLIENTMETRICSW metrics{};metrics.cbSize=sizeof(metrics);
    if(!parameters || !parameters(SPI_GETNONCLIENTMETRICS,sizeof(metrics),&metrics,0,static_cast<UINT>(dpi)))
        if(!SystemParametersInfoW(SPI_GETNONCLIENTMETRICS,sizeof(metrics),&metrics,0))return true;
    HDC dc=GetDC(nullptr);if(!dc)return true;
    HFONT font=CreateFontIndirectW(&metrics.lfCaptionFont);HGDIOBJ before=font?SelectObject(dc,font):nullptr;
    SIZE size{};GetTextExtentPoint32W(dc,text,length,&size);
    if(before)SelectObject(dc,before);
    if(font)DeleteObject(font);
    ReleaseDC(nullptr,dc);
    return MulDiv(36,dpi,USER_DEFAULT_SCREEN_DPI)+size.cx>room;
}
inline double segment_distance(double x,double y,double ax,double ay,double bx,double by) {
    const double dx=bx-ax,dy=by-ay,t=std::clamp(((x-ax)*dx+(y-ay)*dy)/(dx*dx+dy*dy),0.0,1.0);
    return std::hypot(x-(ax+t*dx),y-(ay+t*dy));
}
// The button's pixels: an arrow that points to where the last screen is (left,
// and right in a right-to-left interface), on nothing, on a shade while the
// pointer is on it, or on the title bar's colour where that must hide the
// title. Alpha 1 of 255 is not seen, but the pointer finds it.
inline void draw(Button& button) {
    const int width=button.width,height=button.height;if(width<=0 || height<=0)return;
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(info.bmiHeader);info.bmiHeader.biWidth=width;info.bmiHeader.biHeight=-height;
    info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
    HDC screen=GetDC(nullptr);HDC memory=screen?CreateCompatibleDC(screen):nullptr;void* bits=nullptr;
    HBITMAP bitmap=memory?CreateDIBSection(screen,&info,DIB_RGB_COLORS,&bits,nullptr,0):nullptr;
    if(bitmap && bits) {
        const auto& c=button.colours;
        const bool down=button.pressed && button.inside,hot=down || (button.hovering && !button.pressed);
        // A contrast theme has colours of its own for what is selected.
        const COLORREF back=c.solid && hot?c.hot_back:c.back,glyph=hot?c.hot_glyph:c.glyph;
        const double solid=c.solid || button.covers_title?1.0:1.0/255,shade=c.solid || !hot?0.0:down?0.20:0.10;
        const double shade_colour=c.dark?255.0:0.0;
        const double scale=dpi_of(button.owner)/static_cast<double>(USER_DEFAULT_SCREEN_DPI),half=0.6*scale;
        const double cx=width/2.0,cy=height/2.0,side=button.right_to_left?-1:1;
        auto* pixels=static_cast<uint32_t*>(bits);
        for(int y=0;y<height;++y)for(int x=0;x<width;++x) {
            const double px=(x+0.5-cx)*side/scale,py=(y+0.5-cy)/scale;
            const double away=std::min({segment_distance(px,py,-5,0,5,0),segment_distance(px,py,-5,0,-0.5,-4.5),segment_distance(px,py,-5,0,-0.5,4.5)})*scale;
            const double ink=std::clamp(half+0.5-away,0.0,1.0);
            // Premultiplied: the title bar's colour, the shade over it, the arrow over both.
            double alpha=solid,part[3]={GetBValue(back)*solid,GetGValue(back)*solid,GetRValue(back)*solid};
            const double arrow[3]={static_cast<double>(GetBValue(glyph)),static_cast<double>(GetGValue(glyph)),static_cast<double>(GetRValue(glyph))};
            for(auto& value:part)value=value*(1-shade)+shade_colour*shade;
            alpha=alpha*(1-shade)+shade;
            for(int i=0;i<3;++i)part[i]=part[i]*(1-ink)+arrow[i]*ink;
            alpha=alpha*(1-ink)+ink;
            const uint32_t a=static_cast<uint32_t>(std::lround(alpha*255));
            const auto channel=[a](double value){return std::min(a,static_cast<uint32_t>(std::lround(value)));};
            pixels[y*width+x]=a<<24|channel(part[2])<<16|channel(part[1])<<8|channel(part[0]);
        }
        HGDIOBJ before=SelectObject(memory,bitmap);
        POINT from{0,0};SIZE size{width,height};BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
        button.drawn=UpdateLayeredWindow(button.window,screen,nullptr,&size,memory,&from,0,&blend,ULW_ALPHA)!=FALSE;
        SelectObject(memory,before);
    }
    if(bitmap)DeleteObject(bitmap);
    if(memory)DeleteDC(memory);
    if(screen)ReleaseDC(nullptr,screen);
}
inline Button* of(HWND window){return window?reinterpret_cast<Button*>(GetWindowLongPtrW(window,GWLP_USERDATA)):nullptr;}
// Puts the button where it belongs now and shows it, or hides it: the owner is
// hidden or minimized, has no title bar (full screen), or has no room for it.
// restyle: the colours, the title or the owner's activation changed too.
inline void update(HWND window,bool restyle) {
    Button* button=of(window);if(!button)return;
    HWND owner=button->owner;RECT caption{},outer{};
    const auto style=GetWindowLongPtrW(owner,GWL_STYLE);
    const int icon=MulDiv(36,static_cast<int>(dpi_of(owner)),USER_DEFAULT_SCREEN_DPI);
    bool shown=IsWindowVisible(owner) && !IsIconic(owner) && (style&WS_CAPTION)==WS_CAPTION && GetWindowRect(owner,&outer) && caption_buttons(owner,caption);
    const int width=(caption.right-caption.left)/3,height=caption.bottom-caption.top,left=caption.left-width;
    shown=shown && left>=outer.left+icon;
    if(!shown){if(IsWindowVisible(window))ShowWindow(window,SW_HIDE);button->hovering=button->pressed=false;return;}
    const bool sized=width!=button->width || height!=button->height;
    button->width=width;button->height=height;
    const bool covers=title_reaches(owner,left-outer.left);
    if(restyle)button->colours=title_colours(owner,button->active);
    if(sized || restyle || covers!=button->covers_title || !button->drawn){button->covers_title=covers;draw(*button);}
    SetWindowPos(window,nullptr,left,caption.top,width,height,SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOOWNERZORDER|SWP_SHOWWINDOW);
}
inline void set_active(HWND window,bool active){if(Button* button=of(window);button && button->active!=active){button->active=active;update(window,true);}}
inline LRESULT CALLBACK procedure(HWND window,UINT message,WPARAM wparam,LPARAM lparam) {
    Button* button=of(window);
    if(button)switch(message) {
    case WM_MOUSEACTIVATE:return MA_NOACTIVATE;
    case WM_SETFOCUS:SetFocus(button->owner);return 0;
    case WM_PAINT:ValidateRect(window,nullptr);return 0;
    case WM_ERASEBKGND:return 1;
    case WM_SETCURSOR:SetCursor(LoadCursorW(nullptr,MAKEINTRESOURCEW(32512)));return TRUE;  // IDC_ARROW
    case WM_MOUSEMOVE:{
        RECT client{};GetClientRect(window,&client);const POINT at{static_cast<short>(LOWORD(lparam)),static_cast<short>(HIWORD(lparam))};
        const bool inside=PtInRect(&client,at)!=FALSE;
        if(!button->hovering){TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,window,0};TrackMouseEvent(&track);}
        if(!button->hovering || inside!=button->inside){button->hovering=true;button->inside=inside;draw(*button);}
        return 0;}
    case WM_MOUSELEAVE:button->hovering=false;draw(*button);return 0;
    // A click of a window that is behind others brings it forward, as a click of its own buttons does.
    case WM_LBUTTONDOWN:case WM_LBUTTONDBLCLK:
        if(GetForegroundWindow()!=button->owner)SetForegroundWindow(button->owner);
        SetCapture(window);button->pressed=button->inside=true;draw(*button);return 0;
    case WM_LBUTTONUP:{
        // Where it is let go, also when no move came before it.
        RECT client{};GetClientRect(window,&client);const POINT at{static_cast<short>(LOWORD(lparam)),static_cast<short>(HIWORD(lparam))};
        button->inside=PtInRect(&client,at)!=FALSE;
        const bool press=button->pressed && button->inside;
        button->pressed=false;if(GetCapture()==window)ReleaseCapture();
        draw(*button);if(press)button->press(button->owner);
        return 0;}
    case WM_CAPTURECHANGED:if(button->pressed){button->pressed=false;draw(*button);}return 0;
    case BM_CLICK:button->press(button->owner);return 0;  // a screen reader's press
    case WM_NCDESTROY:{
        SetWindowLongPtrW(window,GWLP_USERDATA,0);
        delete button;break;}  // its tip is a window it owns: already gone
    default:break;
    }
    return CallWindowProcW(button_procedure(),window,message,wparam,lparam);
}
// The button of a window; name: what a screen reader says; tip: shown when the pointer rests on it.
inline HWND create(HWND owner,const wchar_t* name,const wchar_t* tip,bool right_to_left,void (*press)(HWND)) {
    const HINSTANCE module=GetModuleHandleW(nullptr);
    if(!button_procedure()) {
        WNDCLASSEXW type{};type.cbSize=sizeof(type);if(!GetClassInfoExW(nullptr,L"Button",&type))return nullptr;
        button_procedure()=type.lpfnWndProc;
        type.cbSize=sizeof(type);type.lpfnWndProc=procedure;type.hInstance=module;type.lpszClassName=kClass;type.style&=~static_cast<UINT>(CS_GLOBALCLASS|CS_PARENTDC);
        if(!RegisterClassExW(&type) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS){button_procedure()=nullptr;return nullptr;}
    }
    HWND window=CreateWindowExW(WS_EX_LAYERED|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,kClass,name,WS_POPUP|BS_PUSHBUTTON,0,0,1,1,owner,nullptr,module,nullptr);
    if(!window)return nullptr;
    auto* button=new Button;button->window=window;button->owner=owner;button->press=press;button->right_to_left=right_to_left;
    button->active=GetActiveWindow()==owner;
    SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(button));
    BOOL (WINAPI* controls)(const INITCOMMONCONTROLSEX*)=nullptr;find(controls,L"comctl32.dll","InitCommonControlsEx");
    if(controls) {
        const INITCOMMONCONTROLSEX wanted{sizeof(wanted),ICC_BAR_CLASSES};controls(&wanted);
        button->tip=CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_NOPREFIX|TTS_ALWAYSTIP,
            CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,window,nullptr,module,nullptr);
        TTTOOLINFOW tool{};tool.cbSize=TTTOOLINFOW_V1_SIZE;tool.uFlags=TTF_IDISHWND|TTF_SUBCLASS|(right_to_left?TTF_RTLREADING:0);
        tool.hwnd=window;tool.uId=reinterpret_cast<UINT_PTR>(window);tool.lpszText=const_cast<wchar_t*>(tip);
        if(button->tip)SendMessageW(button->tip,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool));
    }
    return window;
}
inline void unregister(){if(button_procedure()){UnregisterClassW(kClass,GetModuleHandleW(nullptr));button_procedure()=nullptr;}}
}
