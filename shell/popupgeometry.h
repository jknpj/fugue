// Pure geometry for Android browser popup sheets (host-testable, no Qt).
//
// BrowseParams size=/pos= from browse(url, params) are device pixels (stock DreamSeeker semantics, and the same
// units JS winsets/wingets use). Android Qt logical pixels are dp, so the device size/pos is divided by the window's
// device pixel ratio exactly once, then the requested content is placed in a sheet (header + content) clamped inside
// the skin client rect with a small margin. Desktop keeps its existing top-level PopupWidget path; this helper is the
// Android presentation math.
#pragma once
#include <algorithm>
#include <cmath>

namespace fugue::shell::popupgeometry {

struct Rect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

struct Geometry {
    Rect sheet;               // sheet total rect in anchor-window logical coordinates (clamped inside client)
    Rect content;             // content (BrowserPane) rect in sheet-local logical coordinates
    int desiredContentW = 0;  // requested logical content width before clamping
    int desiredContentH = 0;  // requested logical content height before clamping
};

struct Request {
    int requestedDeviceW = 0;  // browse size= device px; <= 0 uses fallbackLogicalW
    int requestedDeviceH = 0;  // browse size= device px; <= 0 uses fallbackLogicalH
    int fallbackLogicalW = 480;
    int fallbackLogicalH = 600;
    bool posSet = false;       // browse pos= present
    int posDeviceX = 0;        // browse pos= device px, anchor/screen logical after /dpr
    int posDeviceY = 0;
    Rect client;               // skin client area in anchor-window logical coordinates
    double dpr = 1.0;          // window device pixel ratio (3.25 on the test phone)
    int headerHeight = 44;     // Android sheet header height in logical px (also close button target)
    int margin = 8;            // logical margin kept between sheet and client edges
};

inline int deviceToLogical(int devicePx, double dpr) {
    const double d = dpr > 0.0 ? dpr : 1.0;
    return int(std::lround(double(devicePx) / d));
}

// Places an already-logical desired content size in a sheet clamped inside `client`.
inline Geometry computeLogical(int desiredContentW, int desiredContentH, bool posSet, int posLogicalX,
                               int posLogicalY, const Rect& client, int headerHeight, int margin) {
    Geometry g;
    g.desiredContentW = std::max(1, desiredContentW);
    g.desiredContentH = std::max(1, desiredContentH);
    const int m = std::max(0, margin);
    const int innerW = std::max(1, client.w - 2 * m);
    const int innerH = std::max(1, client.h - 2 * m);
    const int header = std::clamp(headerHeight, 0, innerH);
    const int sheetW = std::max(1, std::min(g.desiredContentW, innerW));
    const int maxContentH = std::max(0, innerH - header);
    const int contentH = std::max(0, std::min(g.desiredContentH, maxContentH));
    const int sheetH = std::max(1, header + contentH);
    const int minX = client.x + m;
    const int minY = client.y + m;
    const int maxX = std::max(minX, client.x + client.w - m - sheetW);
    const int maxY = std::max(minY, client.y + client.h - m - sheetH);
    int x = 0, y = 0;
    if (posSet) {
        x = std::clamp(posLogicalX, minX, maxX);
        y = std::clamp(posLogicalY, minY, maxY);
    } else {
        x = client.x + m + std::max(0, (innerW - sheetW) / 2);
        y = client.y + m + std::max(0, (innerH - sheetH) / 2);
    }
    g.sheet = Rect{x, y, sheetW, sheetH};
    g.content = Rect{0, header, sheetW, std::max(0, sheetH - header)};
    return g;
}

// Converts browse/device-px size/pos (divide by DPR once) and clamps the resulting sheet inside `client`.
inline Geometry compute(const Request& r) {
    const double dpr = r.dpr > 0.0 ? r.dpr : 1.0;
    const int contentW = r.requestedDeviceW > 0 ? deviceToLogical(r.requestedDeviceW, dpr) : r.fallbackLogicalW;
    const int contentH = r.requestedDeviceH > 0 ? deviceToLogical(r.requestedDeviceH, dpr) : r.fallbackLogicalH;
    const int posX = r.posSet ? deviceToLogical(r.posDeviceX, dpr) : 0;
    const int posY = r.posSet ? deviceToLogical(r.posDeviceY, dpr) : 0;
    return computeLogical(contentW, contentH, r.posSet, posX, posY, r.client, r.headerHeight, r.margin);
}

}  // namespace fugue::shell::popupgeometry
