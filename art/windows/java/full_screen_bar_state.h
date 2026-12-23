// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// When the bar of a full-screen window (full_screen_bar.h) is shown and where:
// no Windows here, so that engine/tests/full_screen_bar_tests.cpp runs anywhere.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>

namespace androdos_bar {
struct Box{int left=0,top=0,right=0,bottom=0;bool holds(int x,int y) const{return x>=left && x<right && y>=top && y<bottom;}};
// What the pointer does now. free: it is a mouse's, seen, with no button held,
// and the window is the one in front (a hidden pointer is a game's, and a
// finger has none).
struct Pointer{int x=0,y=0;bool free=false;};

constexpr int64_t kRestMs=450;  // at the edge, before the bar comes
constexpr int kSlack=6,kEdge=2; // at 96 DPI: a hand's tremble; how near the edge is "at" it

class State {
public:
    bool shown() const{return is_shown;}
    // The buttons work: the pointer moved since the bar came under it, or the keyboard opened it.
    bool ready() const{return is_ready;}
    // Called again and again with the pointer; returns whether shown() changed.
    // bar: where it is while it is shown; scale: DPI/96.
    bool step(int64_t now_ms,const Pointer& p,const Box& screen,const Box& bar,double scale) {
        const int edge=std::max(1,static_cast<int>(kEdge*scale)),slack=static_cast<int>(kSlack*scale);
        const bool at_edge=screen.holds(p.x,p.y) && p.y<screen.top+edge;
        if(is_shown) {
            if(by_keyboard)return false;  // it goes with the focus
            is_ready=is_ready || std::abs(p.x-from.x)>slack || std::abs(p.y-from.y)>slack;
            // A press of its own buttons holds one too.
            if(bar.holds(p.x,p.y) && (p.free || is_ready))return false;
            close();armed=!at_edge;return true;
        }
        if(!at_edge){armed=true;resting=false;return false;}
        if(!armed || !p.free){resting=false;return false;}
        if(!resting || std::abs(p.x-from.x)>slack){resting=true;since=now_ms;from=p;return false;}
        if(now_ms-since<kRestMs)return false;
        is_shown=true;is_ready=false;by_keyboard=false;from=p;return true;
    }
    void open_by_keyboard(){is_shown=is_ready=by_keyboard=true;}
    // Not again until the pointer has left the edge.
    void close(){is_shown=is_ready=by_keyboard=armed=resting=false;}
private:
    bool is_shown=false,is_ready=false,by_keyboard=false,armed=true,resting=false;
    int64_t since=0;Pointer from;
};
// Its place: at the top edge, under the pointer's x, whole on the screen.
inline Box place(const Box& screen,int x,int width,int height) {
    const int left=std::clamp(x-width/2,screen.left,std::max(screen.left,screen.right-width));
    return {left,screen.top,left+width,screen.top+height};
}
constexpr int kButtons=3;  // Back, Minimise, Close, from where reading starts
inline Box button(int index,int width,int height,bool right_to_left) {
    const int at=right_to_left?kButtons-1-index:index;
    return {width*at/kButtons,0,width*(at+1)/kButtons,height};
}
}
