// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Back and Forward from inside a page (art/framework/WEBVIEW-HOST.md
// "Back and Forward"). The wheel over a page goes to Edge's own window, so the
// app's window never sees a swipe on the touchpad there. This script watches
// for one, by the rules of the app's window (framework_surface.cpp, swipe()).
// It runs in a JavaScript world of its own (an isolated world of the DevTools
// protocol), as a browser extension's does: the page can neither see it nor
// the function it reports with, and only the user's own events count
// (isTrusted), not those a page makes. It reports the way the content would
// have scrolled; the provider knows which of Back and Forward that is. A page
// that scrolls that way at the pointer, or that takes the wheel itself
// (preventDefault), keeps its gesture. The mouse's side buttons are Back and
// Forward of the app too, not of Edge's history behind its back.
//
// It also tells how far the page is scrolled (ADW_EVENT_SCROLL): Android's
// WebView has the page's position, and apps move their own views by it.
#pragma once
// The world's name and the function only it has.
#define ADW_SWIPE_WORLD L"androdos"
#define ADW_SWIPE_BINDING L"androdosNavigate"
inline constexpr wchar_t kSwipeScript[] = LR"JS((() => {
  let across = 0, along = 0, last = 0, fine = false, asked = false, taken = false, done = false, left = false, right = false, before = null;
  const scrollers = (nodes) => {
    if (self.visualViewport && visualViewport.scale > 1.01) { left = right = true; return; }
    for (const node of nodes) {
      if (node.nodeType !== 1) continue;
      const room = node.scrollWidth - node.clientWidth;
      if (room < 1 || !node.clientWidth) continue;
      const view = node.ownerDocument.defaultView, style = view.getComputedStyle(node), body = node.ownerDocument.body;
      const root = node === node.ownerDocument.scrollingElement;
      let overflow = style.overflowX;
      if (root && overflow === 'visible') overflow = body ? view.getComputedStyle(body).overflowX : 'auto';  // the page takes its body's
      if (overflow === 'hidden' || overflow === 'clip' || (overflow === 'visible' && !root)) continue;
      const from = style.direction === 'rtl' ? -room : 0;
      if (node.scrollLeft > from + 1) left = true;
      if (node.scrollLeft < from + room - 1) right = true;
    }
  };
  const ask = (event) => {
    left = right = false;
    scrollers(event.composedPath());
    // A frame inside a page of the same site: what the frame itself is in may scroll.
    try {
      for (let frame = self.frameElement; frame; frame = frame.ownerDocument.defaultView.frameElement) {
        const nodes = [];
        for (let node = frame; node; node = node.parentElement) nodes.push(node);
        scrollers(nodes);
      }
    } catch (e) {}
  };
  addEventListener('wheel', (event) => {
    if (!event.isTrusted || event.ctrlKey || event.shiftKey) return;
    if (event.timeStamp - last > (done ? 80 : 200)) { across = along = 0; fine = asked = taken = done = false; before = null; }
    last = event.timeStamp;
    const pixels = event.deltaMode ? 33 : 1;
    along += Math.abs(event.deltaY) * pixels;
    if (!event.deltaX) return;
    across += event.deltaX * pixels;
    // A touchpad's steps: not a wheel's whole notches, or much shorter than one.
    if (event.wheelDeltaX % 120 || Math.abs(event.deltaX) * pixels < 50) fine = true;
    if (!asked) { asked = true; ask(event); }
    // What the page did with the event before this one: its listeners run after
    // this one, and a page with JavaScript off has no timers to wait with.
    if (before && before.defaultPrevented) taken = true;
    const second = before !== null;
    before = event;
    if (done || !second || Math.abs(across) < (fine ? 200 : 500) || along * 2 >= Math.abs(across)) return;
    done = true;
    if (!taken && !(across > 0 ? right : left)) self.androdosNavigate(across > 0 ? 'right' : 'left');
  }, {capture: true, passive: true});
  let sent = '';
  const report = () => {
    const root = document.scrollingElement || document.documentElement;
    const at = root ? [root.scrollLeft + (getComputedStyle(root).direction === 'rtl' ? root.scrollWidth - root.clientWidth : 0),
                       root.scrollTop, root.scrollWidth, root.scrollHeight] : [0, 0, 0, 0];
    const text = 'scroll,' + at.map((n) => Math.max(0, Math.round(n * devicePixelRatio))).join(',');
    if (text !== sent) { sent = text; self.androdosNavigate(text); }
  };
  if (self === top) {
    report();
    addEventListener('scroll', report, {capture: true, passive: true});
    for (const when of ['DOMContentLoaded', 'load', 'resize']) addEventListener(when, report);
  }
  addEventListener('mouseup', (event) => {
    if (!event.isTrusted || (event.button !== 3 && event.button !== 4)) return;
    event.preventDefault();
    self.androdosNavigate(event.button === 3 ? 'back' : 'forward');
  }, true);
})())JS";
