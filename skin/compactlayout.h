// Layout rules of the compact mobile skin (Android; see shell/compactmode.h). Pure geometry over what the skin laid out,
// so they are tested on the host.
#pragma once
#include "skin/layout.h"
#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace fugue::skin {

// ---- Buttons -> one menu button ------------------------------------------------------------------------------------
//
// A skin's row of BUTTONs (tg's Changelog / Rules / Wiki / Forum / Github / Report Issue across the top) is folded into
// one menu button that lists them. The rule, in full:
//   * a candidate is a BUTTON of the main window (not a floating one) that is visible, enabled, a plain push button
//     (button-type empty or pushbutton: a group or a saved is-checked does not matter), has text and a command, and is at most kRowMaxH px tall and kButtonMaxW wide;
//   * buttons are one row when they are in the same window, their vertical extents overlap by at least half of the
//     shorter one, and each one starts at or after the end of the one before it, at most kRowGap px away;
//   * a row is folded only when it has kFoldMin (3) or more buttons, and no INPUT control in ANY pane of the window shares
//     its screen row (vertical extent): a button beside the chat bar (Say, Hotkeys) is something to tap, not a link list;
//   * everything else stays as the skin drew it. Two buttons, a lone button, an icon-only or toggle button, a tall
//     button and a button in a popup window are never touched.
constexpr int kFoldMin = 3;
constexpr int kRowMaxH = 48;
constexpr int kButtonMaxW = 300;
constexpr int kRowGap = 24;
constexpr int kIconGapMin = 64;  // icon-only buttons sit further out than text ones (NSV's Donate/Discord are ~30-60 px right of the row)

struct ButtonInfo {
    std::string window;
    Rect rect;
    bool plain = true;       // a push button: not pushbox / checkbox
    bool hasText = false;
    bool hasCommand = false;
    bool iconOnly = false;   // drawn from an image, no text (vg/NSV's Discord and Donate): a client that cannot draw the image shows a blank box
};

inline bool foldCandidate(const ButtonInfo& b) {
    return b.plain && b.hasText && b.hasCommand && !b.rect.empty() && b.rect.dy() <= kRowMaxH && b.rect.dx() <= kButtonMaxW;
}

// Indices into `buttons` of each foldable row, left to right. inputs: the INPUT controls' windows and rects.
inline std::vector<std::vector<int>> foldableRows(const std::vector<ButtonInfo>& buttons,
                                                 const std::vector<ButtonInfo>& inputs) {
    auto overlapY = [](const Rect& a, const Rect& b) {
        const int lo = std::max(a.y0, b.y0), hi = std::min(a.y1, b.y1);
        return std::max(0, hi - lo);
    };
    std::vector<int> order;
    for (size_t i = 0; i < buttons.size(); ++i)
        if (foldCandidate(buttons[i])) order.push_back(int(i));
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        const auto &x = buttons[a], &y = buttons[b];
        if (x.window != y.window) return x.window < y.window;
        if (x.rect.x0 != y.rect.x0) return x.rect.x0 < y.rect.x0;
        return x.rect.y0 < y.rect.y0;
    });
    std::vector<std::vector<int>> rows;
    std::vector<bool> used(buttons.size(), false);
    for (int seed : order) {
        if (used[seed]) continue;
        std::vector<int> row{seed};
        used[seed] = true;
        Rect last = buttons[seed].rect, extent = last;
        for (int next : order) {
            if (used[next] || buttons[next].window != buttons[seed].window) continue;
            const Rect& r = buttons[next].rect;
            const int shorter = std::min(extent.dy(), r.dy());
            if (overlapY(extent, r) * 2 < shorter) continue;
            if (r.x0 < last.x1 || r.x0 - last.x1 > kRowGap) continue;
            row.push_back(next);
            used[next] = true;
            last = r;
            extent.y0 = std::min(extent.y0, r.y0);
            extent.y1 = std::max(extent.y1, r.y1);
        }
        if (int(row.size()) < kFoldMin) {
            for (int i : row) used[i] = false;  // not a row: let a later seed try them in another row
            used[seed] = true;
            continue;
        }
        bool beside = false;
        for (const ButtonInfo& in : inputs)
            if (overlapY(extent, in.rect) > 0) beside = true;  // any pane: rects are screen space
        if (!beside) rows.push_back(std::move(row));
    }
    return rows;
}

// An icon-only button on the same screen row as a folded row (same window, vertical extents overlapping by at least half of
// the shorter one) joins that row's menu instead of staying a blank box: {button index, row index}. Its limit is larger
// than a text button's (kIconGapMin, or twice the row's height when that is more) and it measures the distance to the row or
// to an icon already joined to it, nearest first, so a pair of icons (NSV's Donate then Discord) both join. Without a row
// beside it, it stays as the skin drew it.
inline std::vector<std::pair<int, int>> iconJoins(const std::vector<ButtonInfo>& buttons, const std::vector<std::vector<int>>& rows) {
    std::vector<std::pair<int, int>> out;
    std::vector<bool> joined(buttons.size(), false);
    for (size_t r = 0; r < rows.size(); ++r) {
        const ButtonInfo& first = buttons[rows[r].front()];
        int y0 = first.rect.y0, y1 = first.rect.y1, x0 = first.rect.x0, x1 = first.rect.x1;
        for (int k : rows[r]) {
            y0 = std::min(y0, buttons[k].rect.y0);
            y1 = std::max(y1, buttons[k].rect.y1);
            x0 = std::min(x0, buttons[k].rect.x0);
            x1 = std::max(x1, buttons[k].rect.x1);
        }
        const int limit = std::max(2 * (y1 - y0), kIconGapMin);
        for (;;) {
            int best = -1, bestGap = limit + 1;
            for (size_t i = 0; i < buttons.size(); ++i) {
                const ButtonInfo& b = buttons[i];
                if (joined[i] || !b.iconOnly || !b.plain || !b.hasCommand || b.rect.empty() || b.rect.dy() > kRowMaxH) continue;
                if (b.window != first.window) continue;
                const int lo = std::max(y0, b.rect.y0), hi = std::min(y1, b.rect.y1);
                if (std::max(0, hi - lo) * 2 < std::min(y1 - y0, b.rect.dy())) continue;
                const int gap = std::max({0, b.rect.x0 - x1, x0 - b.rect.x1});
                if (gap < bestGap) {
                    best = int(i);
                    bestGap = gap;
                }
            }
            if (best < 0) break;
            joined[best] = true;
            out.emplace_back(best, int(r));
            x0 = std::min(x0, buttons[best].rect.x0);
            x1 = std::max(x1, buttons[best].rect.x1);
        }
    }
    return out;
}

inline Rect unionOf(const std::vector<ButtonInfo>& buttons, const std::vector<int>& row) {
    Rect u = buttons[row.front()].rect;
    for (int i : row) {
        const Rect& r = buttons[i].rect;
        u.x0 = std::min(u.x0, r.x0);
        u.y0 = std::min(u.y0, r.y0);
        u.x1 = std::max(u.x1, r.x1);
        u.y1 = std::max(u.y1, r.y1);
    }
    return u;
}

// ---- The status pane --------------------------------------------------------------------------------------------------
//
// Which CHILD divider separates the status pane from the chat: one side holds an INFO control or a BROWSER named like a
// stat browser, the other an OUTPUT control or a BROWSER named like a chat. firstIsStatus says which side collapses.
struct PaneControl {
    Rect rect;
    std::string type;  // INFO, OUTPUT, BROWSER, ...
    std::string name;
    std::string top;  // floating window, "" = main
};
struct StatusSplit {
    std::string path;
    bool firstIsStatus = true;
    bool vert = true;
    bool found = false;
};

inline bool nameHas(const std::string& name, std::initializer_list<const char*> words) {
    std::string low;
    for (char c : name) low += char(std::tolower(static_cast<unsigned char>(c)));
    for (const char* w : words)
        if (low.find(w) != std::string::npos) return true;
    return false;
}
inline bool isStatControl(const PaneControl& c) {
    return c.type == "INFO" || (c.type == "BROWSER" && nameHas(c.name, {"stat", "info"}));
}
inline bool isChatControl(const PaneControl& c) {
    return c.type == "OUTPUT" || (c.type == "BROWSER" && nameHas(c.name, {"chat", "output"}));
}

inline StatusSplit statusSplitter(const std::vector<Splitter>& splitters, const std::vector<PaneControl>& controls) {
    auto side = [&](const Splitter& sp, bool first, auto&& pred) {
        for (const PaneControl& c : controls) {
            if (c.top != sp.top || c.rect.empty() || !pred(c)) continue;
            const int cx = (c.rect.x0 + c.rect.x1) / 2, cy = (c.rect.y0 + c.rect.y1) / 2;
            const bool in = sp.vert ? (first ? cx >= sp.box.x0 && cx < sp.rect.x0 : cx >= sp.rect.x1 && cx < sp.box.x1) &&
                                          cy >= sp.box.y0 && cy < sp.box.y1
                                    : (first ? cy >= sp.box.y0 && cy < sp.rect.y0 : cy >= sp.rect.y1 && cy < sp.box.y1) &&
                                          cx >= sp.box.x0 && cx < sp.box.x1;
            if (in) return true;
        }
        return false;
    };
    for (const Splitter& sp : splitters) {
        if (!sp.top.empty() || sp.rect.empty()) continue;
        const bool firstStat = side(sp, true, isStatControl), secondChat = side(sp, false, isChatControl);
        const bool secondStat = side(sp, false, isStatControl), firstChat = side(sp, true, isChatControl);
        if (firstStat && secondChat && !(secondStat && firstChat)) return {sp.path, true, sp.vert, true};
        if (secondStat && firstChat && !(firstStat && secondChat)) return {sp.path, false, sp.vert, true};
    }
    return {};
}

// The percent a collapsed status side is set to: 0 if it is the first side, 100 if the second.
inline double collapsedPct(const StatusSplit& s) { return s.firstIsStatus ? 0 : 100; }

}  // namespace fugue::skin
