// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// What a window shows while the app has not drawn for its new size yet
// (WINDOW-HOST.md "A window's new size"): where a picture of another size goes,
// and until when the last whole picture is held. No Windows here, so that
// engine/tests/picture_fit_tests.cpp runs anywhere.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace androdos_fit {
struct Size{int width=0,height=0;bool empty() const{return width<=0 || height<=0;}
    bool operator==(const Size& o) const{return width==o.width && height==o.height;}
    bool operator!=(const Size& o) const{return !(*this==o);}};
// A picture inside an area: one scale for both directions, centred.
struct Fit{double scale=1,left=0,top=0;};
inline Fit fit(double picture_width,double picture_height,double width,double height) {
    if(picture_width<=0 || picture_height<=0 || width<=0 || height<=0)return {};
    Fit f;f.scale=std::min(width/picture_width,height/picture_height);
    f.left=(width-picture_width*f.scale)/2;f.top=(height-picture_height*f.scale)/2;return f;
}
inline Fit fit(Size picture,Size area){return fit(picture.width,picture.height,area.width,area.height);}
struct Box{int left=0,top=0,width=0,height=0;};
// The same in whole pixels.
inline Box box(Size picture,Size area) {
    const Fit f=fit(picture,area);
    Box b;b.width=std::clamp(static_cast<int>(std::lround(picture.width*f.scale)),1,std::max(1,area.width));
    b.height=std::clamp(static_cast<int>(std::lround(picture.height*f.scale)),1,std::max(1,area.height));
    b.left=(area.width-b.width)/2;b.top=(area.height-b.height)/2;return b;
}
// A point of the area in the picture's own pixels; false beside the picture.
inline bool to_picture(Size picture,Size area,double& x,double& y) {
    if(picture.empty() || area.empty() || picture==area)return true;
    const Fit f=fit(picture,area);x=(x-f.left)/f.scale;y=(y-f.top)/f.scale;
    const bool inside=x>=0 && y>=0 && x<picture.width && y<picture.height;
    x=std::clamp(x,0.0,picture.width-1.0);y=std::clamp(y,0.0,picture.height-1.0);return inside;
}

// One surface of the app inside a window (a SurfaceView's layer): the sizes of
// its frames beside the size the app was asked for. A producer that keeps a
// size of its own (a video, a game that sets its buffers' size) follows none:
// its frames are scaled to their place, as Android does.
class Follower {
public:
    void frame(Size size,Size wanted,int64_t now_ms) {
        if(wanted!=asked){asked=wanted;others=0;}
        if(size==wanted) {
            if(size!=last || !count){since=now_ms;count=0;}
            ++count;follows=true;others=0;
        } else {
            count=0;if(++others>=kOwnSize)follows=false;
        }
        last=size;
    }
    // Its last frame was made for another size than the one asked for now.
    bool stale(Size wanted) const{return follows && last!=wanted;}
    // It has a picture of the size asked for. An app can draw its first frames
    // in the new buffers as for the old ones, so a picture counts from the
    // third frame, or when it was the only one for a moment.
    bool settled(Size wanted,int64_t now_ms) const{return !follows || (last==wanted && (count>=kFrames || now_ms-since>=kAloneMs));}
private:
    static constexpr int kOwnSize=4,kFrames=3;static constexpr int64_t kAloneMs=150;
    Size asked,last;int others=0,count=0;int64_t since=0;bool follows=false;
};

// A window's change of size: what a paint shows until the app's picture is for
// the new size, and never longer than kLimitMs.
class Change {
public:
    static constexpr int64_t kLimitMs=1000;
    enum Show{kLive,kHeld};
    bool active() const{return is_active;}
    bool late() const{return is_late;}              // the last change ended by the limit
    int64_t since() const{return started;}
    void begin(int64_t now_ms){if(is_active)return;is_active=true;is_late=false;started=now_ms;}
    // drawn: every picture is for the new size; whole: the pictures still have
    // the shapes of the last whole one (the app goes on drawing at its old
    // size); has_held: there is a last whole one.
    Show paint(bool drawn,bool whole,bool has_held,int64_t now_ms) {
        if(!is_active)return kLive;
        if(drawn){is_active=false;return kLive;}
        if(now_ms-started>=kLimitMs){is_active=false;is_late=true;return kLive;}
        return whole || !has_held?kLive:kHeld;
    }
private:
    bool is_active=false,is_late=false;int64_t started=0;
};
// The size of the canvas a frame of the window is drawn on, for a client area:
// the frame's own if it is an old one of a window it used to fill (then it is
// fitted), else the client area (the frame at its top left). filled: the client
// area the app's frame last filled; changing: a change of size is under way.
inline Size canvas(Size frame,Size client,Size filled,bool changing) {
    if(frame.empty() || frame==client || filled.empty())return client;
    return changing || filled!=client?frame:client;
}
}
