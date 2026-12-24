// SPDX-License-Identifier: Apache-2.0
// Where a picture of another size than its window goes, and what a resized
// window shows until its app has drawn (art/windows/java/picture_fit.h).
#include "../../art/windows/java/picture_fit.h"
#include <cstdio>
#include <cstdlib>

using namespace androdos_fit;

int main() {
    int failures=0;
    const auto expect=[&](bool ok,const char* what){if(!ok){std::printf("FAILED %s\n",what);++failures;}};
    const auto near=[](double a,double b){return std::abs(a-b)<0.001;};
    const Size phone{824,1729},whole{2880,1755};

    // The two directions of the fault: a phone's picture in a maximised window and the other way round.
    Fit f=fit(phone,whole);
    expect(near(f.scale,1755.0/1729) && near(f.top,0) && near(f.left,(2880-824*f.scale)/2),"enlarged: full height, centred, not stretched sideways");
    f=fit(whole,phone);
    expect(near(f.scale,824.0/2880) && near(f.left,0) && near(f.top,(1729-1755*f.scale)/2),"shrunk: full width, centred");
    expect(near(fit(phone,phone).scale,1) && near(fit(phone,phone).left,0),"the same size is not moved");
    int sizes=0;
    for(int w=1;w<3000;w+=171)for(int h=1;h<2000;h+=133)for(const Size area:{phone,whole,Size{1,1},Size{640,480},Size{3000,40}}) {
        const Size picture{w,h};const Box b=box(picture,area);const Fit g=fit(picture,area);++sizes;
        expect(b.left>=0 && b.top>=0 && b.left+b.width<=area.width && b.top+b.height<=area.height,"inside the area");
        expect(b.width==area.width || b.height==area.height,"touches two edges");
        expect(std::abs(b.width-w*g.scale)<=1 && std::abs(b.height-h*g.scale)<=1,"one factor for both directions, to a pixel");
    }
    expect(sizes>1000,"sizes");

    // Input: the picture's own pixels, and nothing beside it.
    double x=1440,y=877.5;expect(to_picture(phone,whole,x,y) && near(x,412) && near(y,864.5),"the middle is the middle");
    x=100;y=800;expect(!to_picture(phone,whole,x,y) && near(x,0),"beside the picture");
    x=5;y=6;expect(to_picture(phone,phone,x,y) && x==5 && y==6,"the same size");
    x=5;y=6;expect(to_picture({},phone,x,y) && x==5,"nothing painted yet");

    // The canvas of a frame.
    expect(canvas(phone,whole,phone,true)==phone,"an old frame of a window it filled is fitted");
    expect(canvas(phone,whole,phone,false)==phone,"also when the app never draws again");
    expect(canvas(whole,whole,phone,true)==whole,"the new one fills it");
    expect(canvas({400,300},whole,{},false)==whole,"an app whose frame never filled its window keeps its place");
    expect(canvas({400,300},whole,whole,false)==whole,"or that made it smaller itself");
    expect(canvas({900,1000},phone,phone,true)==Size({900,1000}),"a frame in between, of a window back at its size");

    // A surface that follows its size.
    Follower s;s.frame(phone,phone,0);s.frame(phone,phone,16);
    expect(!s.settled(phone,17) && s.settled(phone,150),"two pictures: after a moment");
    s.frame(phone,phone,33);expect(s.settled(phone,33) && !s.stale(phone),"three: at once");
    expect(!s.settled(whole,40) && s.stale(whole),"asked for another size");
    s.frame(phone,whole,50);expect(s.stale(whole),"one on its way still has the old size");
    s.frame(whole,whole,66);expect(!s.settled(whole,66) && !s.stale(whole),"the first new one may have the old picture in it");
    s.frame(whole,whole,82);s.frame(whole,whole,99);expect(s.settled(whole,99),"the third does");
    expect(!s.settled(phone,200),"and back");
    // A video keeps its own size, also when it once was that of its view.
    Follower v;for(int i=0;i<9;++i){v.frame({640,360},phone,i*33);expect(v.settled(phone,i*33) && !v.stale(phone),"a video is scaled as before");}
    Follower w;w.frame(phone,phone,0);
    for(int i=0;i<3;++i){w.frame(phone,whole,i*33);expect(w.stale(whole),"it may still follow");}
    w.frame(phone,whole,99);expect(!w.stale(whole) && w.settled(whole,99),"it does not");

    // The window: fast app, slow app, dead app, and one that only draws old pictures.
    Change c;expect(c.paint(false,false,true,0)==Change::kLive,"no change, nothing held");
    c.begin(1000);expect(c.paint(false,true,true,1010)==Change::kLive,"the app still draws whole old pictures: they are shown");
    expect(c.paint(false,false,true,1020)==Change::kHeld,"a mixture is not");
    expect(c.paint(false,false,false,1030)==Change::kLive,"unless there is nothing else");
    c.begin(1500);expect(c.since()==1000,"sizes that follow each other do not hold it longer");
    expect(c.paint(true,false,true,1600)==Change::kLive && !c.active() && !c.late(),"drawn: shown in one step");
    c.begin(3000);expect(c.paint(false,false,true,3999)==Change::kHeld,"held");
    expect(c.paint(false,false,true,4000)==Change::kLive && c.late() && !c.active(),"never longer than the limit");
    c.begin(5000);expect(c.active() && !c.late(),"the next one");
    if(failures)return 1;
    std::printf("picture fit: passed\n");return 0;
}
