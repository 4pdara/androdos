// SPDX-License-Identifier: Apache-2.0
// When the bar of a full-screen window comes and goes (art/windows/java/full_screen_bar_state.h).
#include "../../art/windows/java/full_screen_bar_state.h"
#include <cstdio>

using namespace androdos_bar;

int main() {
    int failures=0;
    const auto expect=[&](bool ok,const char* what){if(!ok){std::printf("FAILED %s\n",what);++failures;}};
    // A second monitor, left of and above the first one.
    const Box screen{-1920,-200,0,880};
    State state;Box bar{};int64_t now=1000;
    const auto run=[&](int x,int y,bool free,int64_t time) {
        bool changed=false;
        for(const int64_t end=now+time;now<end;now+=50)
            if(state.step(now,{x,y,free},screen,bar,1.0)){changed=true;if(state.shown())bar=place(screen,x,150,32);}
        return changed;
    };
    expect(!run(-900,300,true,5000) && !state.shown(),"in the middle nothing comes");
    expect(!run(-900,-200,true,400) && run(-900,-200,true,200) && state.shown(),"it comes when the pointer rests at the edge");
    expect(bar.left==-975 && bar.top==-200 && bar.right==-825 && bar.bottom==-168,"under the pointer, at the edge");
    expect(!state.ready() && !run(-898,-199,true,1000) && !state.ready(),"a click on what was there does not press it");
    expect(!run(-898,-190,true,100) && state.ready(),"the pointer moved: its buttons work");
    expect(!run(-860,-180,false,1000) && state.shown(),"it stays while its button is held");
    now+=50;expect(state.step(now,{-898,-168,true},screen,bar,1.0) && !state.shown(),"it goes at once with the pointer");
    expect(run(-900,-200,true,1000),"and comes again");
    state.close();
    expect(!run(-900,-200,true,3000),"after a press, not until the pointer left the edge");
    run(-900,0,true,100);
    expect(run(-900,-200,true,1000),"then it does");
    run(-900,300,true,100);
    // Games: a button is held, or there is no pointer to see.
    expect(!run(-900,-200,false,5000) && !state.shown(),"not while a button is held, for a finger or a hidden pointer");
    expect(!run(-900,-200,true,400) && !run(-900,-200,false,100) && !run(-900,-200,true,400),"a press starts the time again");
    run(-900,300,true,100);
    for(int x=-1500;x<-500;x+=20){expect(!run(x,-200,true,50),"moving along the edge is not resting");}
    run(-900,300,true,100);
    expect(run(-900,-200,true,1000) && state.shown(),"shown");
    expect(state.step(now,{-900,-200,false},screen,bar,1.0) && !state.shown(),"the window is behind another, or the game took the pointer: gone");
    run(-900,300,true,100);
    expect(!run(5,-200,true,3000),"the edge of another screen");
    state.open_by_keyboard();
    expect(state.shown() && state.ready() && !run(-900,300,true,2000) && state.shown(),"the keyboard's stays with its focus");
    state.close();expect(!state.shown(),"until it is closed");

    // Its place at the corners, and on a screen narrower than it.
    expect(place(screen,-1920,150,32).left==-1920 && place(screen,-1,150,32).right==0,"whole on the screen");
    expect(place({0,0,100,100},50,150,32).left==0,"a narrow screen");
    // Back is first where reading starts; the three fill the bar.
    const Box first=button(0,150,32,false),last=button(2,150,32,false),mirrored=button(0,150,32,true);
    expect(first.left==0 && first.right==50 && last.right==150 && mirrored.left==100 && mirrored.right==150,"the order of the buttons");
    int covered=0;for(int i=0;i<kButtons;++i){const Box b=button(i,151,32,true);covered+=b.right-b.left;}
    expect(covered==151,"no gap");
    std::printf("%s\n",failures?"full-screen bar: FAILED":"full-screen bar: ok");
    return failures?1:0;
}
