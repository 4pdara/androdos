// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Back, Minimise and Close for a full-screen window, which has no title bar
// (art/framework/WINDOW-HOST.md "Full screen"): a small bar at the top edge of
// the screen, as remote desktop and video players have. It comes when the
// pointer rests at the edge (full_screen_bar_state.h says when) without taking
// the focus from the app, and goes at once when the pointer leaves it; or it is
// opened with the focus (Ctrl+Alt+Home) and goes with that. A window of its own
// that the app's window owns, with three buttons of Windows' own Button class,
// as back_button.h: a screen reader finds them by name and can press them.
// Window thread only.
#pragma once
#include <cstdio>
#include "back_button.h"
#include "full_screen_bar_state.h"

namespace androdos_bar {
enum Action{kBack=0,kMinimize=1,kClose=2};
// What a screen reader says, and what is shown when the pointer rests on a button.
struct Texts{const wchar_t *bar,*names[kButtons],*tips[kButtons];};
inline constexpr wchar_t kBarClass[]=L"AndroDosFullScreenBar",kButtonClass[]=L"AndroDosFullScreenBarButton";
constexpr UINT_PTR kTimer=1;constexpr UINT kIdleMs=150,kShownMs=50;
constexpr int kButtonWidth=48,kHeight=32;  // at 96 DPI
struct Palette{COLORREF back=RGB(0x20,0x20,0x20),glyph=RGB(0xff,0xff,0xff),line=RGB(0x8a,0x8a,0x8a),hot=RGB(0x45,0x45,0x45),hot_glyph=RGB(0xff,0xff,0xff),
    close=RGB(0xc4,0x2b,0x1c);};
struct Bar {
    HWND window=nullptr,owner=nullptr,buttons[kButtons]{};void (*press)(HWND,Action)=nullptr;
    bool right_to_left=false,focused=false,closing=false;int hot=-1,pressed=-1;State state;Palette palette;
};
inline WNDPROC& button_base(){static WNDPROC procedure=nullptr;return procedure;}
inline Bar* of(HWND window){return window?reinterpret_cast<Bar*>(GetWindowLongPtrW(window,GWLP_USERDATA)):nullptr;}
inline int index_of(const Bar& bar,HWND button){for(int i=0;i<kButtons;++i)if(bar.buttons[i]==button)return i;return -1;}
inline Box box_of(HWND window){RECT r{};GetWindowRect(window,&r);return {static_cast<int>(r.left),static_cast<int>(r.top),static_cast<int>(r.right),static_cast<int>(r.bottom)};}
inline Palette palette_now() {
    Palette out;HIGHCONTRASTW contrast{};contrast.cbSize=sizeof(contrast);
    if(SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(contrast),&contrast,0) && (contrast.dwFlags&HCF_HIGHCONTRASTON)) {
        out.back=GetSysColor(COLOR_BTNFACE);out.glyph=out.line=GetSysColor(COLOR_BTNTEXT);
        out.hot=out.close=GetSysColor(COLOR_HIGHLIGHT);out.hot_glyph=GetSysColor(COLOR_HIGHLIGHTTEXT);
    }
    return out;
}
inline Pointer pointer_now(const Bar& bar) {
    CURSORINFO info{};info.cbSize=sizeof(info);if(!GetCursorInfo(&info))return {};
    Pointer out{static_cast<int>(info.ptScreenPos.x),static_cast<int>(info.ptScreenPos.y),false};
    // Suppressed (2) is what a finger or a pen leaves; without an image an app hides it.
    out.free=info.flags==CURSOR_SHOWING && info.hCursor && GetForegroundWindow()==bar.owner && !IsIconic(bar.owner);
    for(int button:{VK_LBUTTON,VK_RBUTTON,VK_MBUTTON,VK_XBUTTON1,VK_XBUTTON2})if(GetAsyncKeyState(button)&0x8000)out.free=false;
    return out;
}
inline void hide(Bar& bar) {
    if(bar.closing)return;
    bar.closing=true;
    bar.state.close();bar.hot=bar.pressed=-1;
    const bool focus=bar.focused;bar.focused=false;
    if(focus && GetActiveWindow()==bar.window)SetForegroundWindow(bar.owner);
    if(IsWindowVisible(bar.window)){ShowWindow(bar.window,SW_HIDE);SetTimer(bar.window,kTimer,kIdleMs,nullptr);}
    if(GetForegroundWindow()!=bar.owner)KillTimer(bar.window,kTimer);  // set_active starts it again
    bar.closing=false;
}
inline void show(Bar& bar,int x,bool focus) {
    const int dpi=static_cast<int>(androdos_back::dpi_of(bar.owner)),line=std::max(1,dpi/USER_DEFAULT_SCREEN_DPI);
    const int width=kButtons*MulDiv(kButtonWidth,dpi,USER_DEFAULT_SCREEN_DPI),height=MulDiv(kHeight,dpi,USER_DEFAULT_SCREEN_DPI);
    const Box at=place(box_of(bar.owner),x,width+2*line,height+line);
    bar.palette=palette_now();bar.focused=focus;
    for(int i=0;i<kButtons;++i) {
        const Box b=button(i,width,height,bar.right_to_left);
        SetWindowPos(bar.buttons[i],nullptr,line+b.left,b.top,b.right-b.left,b.bottom-b.top,SWP_NOZORDER|SWP_NOACTIVATE);
    }
    SetWindowPos(bar.window,HWND_TOP,at.left,at.top,at.right-at.left,at.bottom-at.top,SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_SHOWWINDOW);
    SetTimer(bar.window,kTimer,kShownMs,nullptr);
    if(focus){SetForegroundWindow(bar.window);SetFocus(bar.buttons[0]);}
    std::fprintf(stderr,"ANDRODOS_FULL_SCREEN_BAR=%s x=%d y=%d width=%d height=%d arrow=%s\n",focus?"keyboard":"pointer",at.left,at.top,
        at.right-at.left,at.bottom-at.top,bar.right_to_left?"right":"left");std::fflush(stderr);
}
inline void look(Bar& bar) {
    const Pointer pointer=pointer_now(bar);
    if(!bar.state.step(static_cast<int64_t>(GetTickCount64()),pointer,box_of(bar.owner),box_of(bar.window),
        androdos_back::dpi_of(bar.owner)/static_cast<double>(USER_DEFAULT_SCREEN_DPI)))return;
    if(bar.state.shown())show(bar,pointer.x,false);else hide(bar);
}
inline void press(Bar& bar,int index) {
    if(index<0 || !bar.state.ready())return;
    const HWND owner=bar.owner;const auto act=bar.press;
    hide(bar);act(owner,static_cast<Action>(index));
}
inline void draw(const Bar& bar,int index,HWND window,HDC dc) {
    RECT client{};GetClientRect(window,&client);const int width=client.right,height=client.bottom;if(width<=0 || height<=0)return;
    const bool hot=bar.hot==index && (bar.pressed<0 || bar.pressed==index),focus=bar.focused && GetFocus()==window;
    const COLORREF back=!hot?bar.palette.back:index==kClose?bar.palette.close:bar.palette.hot,glyph=hot?bar.palette.hot_glyph:bar.palette.glyph;
    const double scale=androdos_back::dpi_of(bar.owner)/static_cast<double>(USER_DEFAULT_SCREEN_DPI),half=0.6*scale,side=bar.right_to_left?-1:1;
    const int ring=std::max(2,static_cast<int>(2*scale));
    std::vector<uint32_t> pixels(static_cast<size_t>(width)*static_cast<size_t>(height));
    const auto part=[](COLORREF from,COLORREF to,double much,int shift){
        const double a=(from>>shift)&0xff,b=(to>>shift)&0xff;return static_cast<uint32_t>(std::lround(a+(b-a)*much));};
    for(int y=0;y<height;++y)for(int x=0;x<width;++x) {
        const double px=(x+0.5-width/2.0)/scale,py=(y+0.5-height/2.0)/scale;double away=1e9;
        const auto stroke=[&](double x0,double y0,double x1,double y1){away=std::min(away,androdos_back::segment_distance(px,py,x0,y0,x1,y1)*scale);};
        if(index==kBack){stroke(-5*side,0,5*side,0);stroke(-5*side,0,-0.5*side,-4.5);stroke(-5*side,0,-0.5*side,4.5);}
        else if(index==kMinimize)stroke(-5,0,5,0);
        else{stroke(-4.5,-4.5,4.5,4.5);stroke(-4.5,4.5,4.5,-4.5);}
        double ink=std::clamp(half+0.5-away,0.0,1.0);
        if(focus && (x<ring || y<ring || x>=width-ring || y>=height-ring))ink=1;
        pixels[static_cast<size_t>(y)*static_cast<size_t>(width)+static_cast<size_t>(x)]=part(back,glyph,ink,0)<<16|part(back,glyph,ink,8)<<8|part(back,glyph,ink,16);
    }
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(info.bmiHeader);info.bmiHeader.biWidth=width;info.bmiHeader.biHeight=-height;
    info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
    SetDIBitsToDevice(dc,0,0,static_cast<DWORD>(width),static_cast<DWORD>(height),0,0,0,static_cast<UINT>(height),pixels.data(),&info,DIB_RGB_COLORS);
}
inline LRESULT CALLBACK button_procedure(HWND window,UINT message,WPARAM wparam,LPARAM lparam) {
    Bar* bar=of(GetParent(window));const int index=bar?index_of(*bar,window):-1;
    const auto redraw=[bar]{for(HWND button:bar->buttons)InvalidateRect(button,nullptr,FALSE);};
    if(bar && index>=0)switch(message) {
    case WM_MOUSEACTIVATE:return MA_NOACTIVATE;
    case WM_ERASEBKGND:return 1;
    case WM_PAINT:{PAINTSTRUCT paint{};HDC dc=BeginPaint(window,&paint);if(dc)draw(*bar,index,window,dc);EndPaint(window,&paint);return 0;}
    case WM_SETCURSOR:SetCursor(LoadCursorW(nullptr,MAKEINTRESOURCEW(32512)));return TRUE;  // IDC_ARROW
    // The focus is the app's, unless the keyboard opened the bar.
    case WM_SETFOCUS:if(!bar->focused)SetFocus(bar->owner);else redraw();return 0;
    case WM_KILLFOCUS:redraw();return 0;
    case WM_MOUSEMOVE:{
        RECT client{};GetClientRect(window,&client);const POINT at{static_cast<short>(LOWORD(lparam)),static_cast<short>(HIWORD(lparam))};
        const int hot=PtInRect(&client,at)?index:-1;
        if(bar->hot!=hot){bar->hot=hot;TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,window,0};TrackMouseEvent(&track);redraw();}
        return 0;}
    case WM_MOUSELEAVE:if(bar->hot==index){bar->hot=-1;redraw();}if(bar->pressed<0)look(*bar);return 0;
    case WM_LBUTTONDOWN:case WM_LBUTTONDBLCLK:look(*bar);SetCapture(window);bar->pressed=index;redraw();return 0;
    case WM_LBUTTONUP:{
        RECT client{};GetClientRect(window,&client);const POINT at{static_cast<short>(LOWORD(lparam)),static_cast<short>(HIWORD(lparam))};
        const bool click=bar->pressed==index && PtInRect(&client,at);
        bar->pressed=-1;if(GetCapture()==window)ReleaseCapture();
        redraw();if(click)press(*bar,index);
        return 0;}
    case WM_CAPTURECHANGED:if(bar->pressed>=0){bar->pressed=-1;redraw();}return 0;
    case BM_CLICK:bar->state.open_by_keyboard();press(*bar,index);return 0;  // a screen reader's press
    case WM_GETDLGCODE:return DLGC_WANTALLKEYS;
    case WM_CHAR:case WM_KEYUP:return 0;
    case WM_KEYDOWN:{
        const bool back=wparam==VK_TAB?GetKeyState(VK_SHIFT)<0:(wparam==VK_LEFT)!=bar->right_to_left;
        if(wparam==VK_TAB || wparam==VK_LEFT || wparam==VK_RIGHT)SetFocus(bar->buttons[(index+(back?kButtons-1:1))%kButtons]);
        else if(wparam==VK_ESCAPE)hide(*bar);
        else if((wparam==VK_RETURN || wparam==VK_SPACE) && !((lparam>>30)&1))press(*bar,index);
        return 0;}
    default:break;
    }
    return CallWindowProcW(button_base(),window,message,wparam,lparam);
}
inline LRESULT CALLBACK bar_procedure(HWND window,UINT message,WPARAM wparam,LPARAM lparam) {
    Bar* bar=of(window);
    if(bar)switch(message) {
    case WM_MOUSEACTIVATE:return MA_NOACTIVATE;
    case WM_TIMER:look(*bar);return 0;
    case WM_ACTIVATE:if(LOWORD(wparam)==WA_INACTIVE && bar->focused)hide(*bar);return 0;
    case WM_CLOSE:press(*bar,kClose);return 0;  // Alt+F4 while the bar has the focus
    case WM_ERASEBKGND:{
        RECT client{};GetClientRect(window,&client);HBRUSH brush=CreateSolidBrush(bar->palette.line);
        if(brush){FillRect(reinterpret_cast<HDC>(wparam),&client,brush);DeleteObject(brush);}
        return 1;}
    case WM_NCDESTROY:SetWindowLongPtrW(window,GWLP_USERDATA,0);delete bar;break;
    default:break;
    }
    return DefWindowProcW(window,message,wparam,lparam);
}
// The app's window is the one in front now, or not: the pointer is looked at only then.
inline void set_active(HWND window,bool active) {
    Bar* bar=of(window);if(!bar)return;
    if(active)SetTimer(window,kTimer,bar->state.shown()?kShownMs:kIdleMs,nullptr);
    else if(!bar->focused){hide(*bar);KillTimer(window,kTimer);}
}
inline void close(HWND window){if(Bar* bar=of(window))hide(*bar);}
inline void open_by_keyboard(HWND window) {
    Bar* bar=of(window);if(!bar)return;
    const Box screen=box_of(bar->owner);
    bar->state.open_by_keyboard();show(*bar,(screen.left+screen.right)/2,true);
}
// The bar of a window, hidden.
inline HWND create(HWND owner,const Texts& texts,bool right_to_left,void (*press)(HWND,Action)) {
    const HINSTANCE module=GetModuleHandleW(nullptr);
    if(!button_base()) {
        WNDCLASSEXW type{};type.cbSize=sizeof(type);if(!GetClassInfoExW(nullptr,L"Button",&type))return nullptr;
        button_base()=type.lpfnWndProc;
        type.cbSize=sizeof(type);type.lpfnWndProc=button_procedure;type.hInstance=module;type.lpszClassName=kButtonClass;type.style&=~static_cast<UINT>(CS_GLOBALCLASS|CS_PARENTDC);
        WNDCLASSEXW frame{};frame.cbSize=sizeof(frame);frame.lpfnWndProc=bar_procedure;frame.hInstance=module;frame.lpszClassName=kBarClass;
        if(!RegisterClassExW(&type) || !RegisterClassExW(&frame)){UnregisterClassW(kButtonClass,module);button_base()=nullptr;return nullptr;}
    }
    HWND window=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,kBarClass,texts.bar,WS_POPUP|WS_CLIPCHILDREN,0,0,1,1,owner,nullptr,module,nullptr);
    if(!window)return nullptr;
    auto* bar=new Bar;bar->window=window;bar->owner=owner;bar->press=press;bar->right_to_left=right_to_left;
    HWND tips=nullptr;
    BOOL (WINAPI* controls)(const INITCOMMONCONTROLSEX*)=nullptr;androdos_back::find(controls,L"comctl32.dll","InitCommonControlsEx");
    if(controls) {
        const INITCOMMONCONTROLSEX wanted{sizeof(wanted),ICC_BAR_CLASSES};controls(&wanted);
        tips=CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_NOPREFIX|TTS_ALWAYSTIP,
            CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,window,nullptr,module,nullptr);
    }
    for(int i=0;i<kButtons;++i) {
        bar->buttons[i]=CreateWindowExW(0,kButtonClass,texts.names[i],WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_PUSHBUTTON,0,0,1,1,window,nullptr,module,nullptr);
        if(!bar->buttons[i]){DestroyWindow(window);delete bar;return nullptr;}
        TTTOOLINFOW tool{};tool.cbSize=TTTOOLINFOW_V1_SIZE;tool.uFlags=TTF_IDISHWND|TTF_SUBCLASS|(right_to_left?TTF_RTLREADING:0);
        tool.hwnd=window;tool.uId=reinterpret_cast<UINT_PTR>(bar->buttons[i]);tool.lpszText=const_cast<wchar_t*>(texts.tips[i]);
        if(tips)SendMessageW(tips,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool));
    }
    SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(bar));
    if(GetForegroundWindow()==owner)set_active(window,true);
    return window;
}
inline void unregister() {
    if(!button_base())return;
    UnregisterClassW(kBarClass,GetModuleHandleW(nullptr));UnregisterClassW(kButtonClass,GetModuleHandleW(nullptr));button_base()=nullptr;
}
}
