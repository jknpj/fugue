// Touch grip for CHILD splitters on Android.
//
// A native Android WebView sits above the Qt surface and takes every touch inside the pane it covers, so a
// SplitterHandle that is widened past the 4 px bar to suit a finger is covered by the WebViews on both sides and only
// the bar itself can be touched. The panes are therefore drawn short of the bar, and the strip they leave (the bar
// plus the clearance each side) is the handle's visible, grabbable grip. Pure geometry, so it is tested on the host.
#pragma once
#include "skin/layout.h"
#include <cstdlib>
#include <string>
#include <vector>

namespace fugue::skin {
// pane, shrunk by `clear` on each side that meets the bar of a splitter in the same window (same `top`). A side is left
// alone if shrinking it would leave the pane under 1 px.
inline Rect clearOfSplitters(Rect pane, const std::string& top, const std::vector<Splitter>& splitters, int clear) {
    if (clear <= 0) return pane;
    const Rect original = pane;
    for (const Splitter& sp : splitters) {
        if (sp.top != top || sp.rect.empty()) continue;
        if (sp.vert) {
            if (!(original.y0 < sp.rect.y1 && sp.rect.y0 < original.y1)) continue;
            if (std::abs(original.x1 - sp.rect.x0) <= 1 && pane.x1 - clear > pane.x0) pane.x1 -= clear;
            if (std::abs(original.x0 - sp.rect.x1) <= 1 && pane.x0 + clear < pane.x1) pane.x0 += clear;
        } else {
            if (!(original.x0 < sp.rect.x1 && sp.rect.x0 < original.x1)) continue;
            if (std::abs(original.y1 - sp.rect.y0) <= 1 && pane.y1 - clear > pane.y0) pane.y1 -= clear;
            if (std::abs(original.y0 - sp.rect.y1) <= 1 && pane.y0 + clear < pane.y1) pane.y0 += clear;
        }
    }
    return pane;
}
}  // namespace fugue::skin
