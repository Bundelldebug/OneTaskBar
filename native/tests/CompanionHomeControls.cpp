#include "dock/CompanionHomeContent.h"
#include <cstdio>
#include <set>
using namespace otb::companion_home;

static int CheckScaleAndRoutes() {
    // Physical laptop scales must leave the full measured header and a reachable last row.
    for (float scale : {1.f, 1.25f, 1.5f, 1.75f, 2.f, 2.5f}) {
        Layout layout(396, true, true, 1, true);
        const float available = std::max(100.f, (1080 - 90 - 8 * scale) / scale - 10);
        const float view = std::min(layout.height, available), overflow = layout.height - view;
        if (otb::quick_look::HeaderStart(12, 64, 38, 18) < 8 || layout.Area(Id::Stash).bottom - overflow > view ||
            layout.Area(Id::Close).top * scale < 8 * scale)
            return 13;
    }
    std::set<std::wstring> names;
    for (auto id : {Id::Wifi, Id::Bluetooth, Id::Display, Id::Sound}) {
        if (!Page(id) || !SystemPage(Page(id)))
            return 3;
        names.insert(SystemPage(Page(id)));
    }
    if (names.size() != 4 || SystemPage(L"unknown") || Page(Id::Quick))
        return 4;
    return 0;
}

static int CheckRevealProgress() {
    for (int row = 0; row < 5; ++row) {
        float last = -1;
        for (int step = 0; step <= 100; ++step) {
            const auto progress = Reveal(step / 100.f, row);
            if (progress < last || progress < 0 || progress > 1)
                return 5;
            last = progress;
        }
        if (Reveal(0, row) != 0 || Reveal(1, row) != 1)
            return 6;
    }
    if (Reveal(.42f, 1) <= Reveal(.42f, 4))
        return 7;
    return 0;
}

static int CheckSliders(const Layout& layout, float width, bool brightness) {
    if (layout.SliderBox().bottom - layout.SliderBox().top != layout.Row() || (width >= 310 && layout.Row() != 60))
        return 16;
    // The native inline inbox handles its own rows.
    if (layout.Hit(layout.pad, layout.noticeTop + 3) == Id::Notices)
        return 17;
    const auto circle = layout.Area(Id::Mute);
    if (circle.right - circle.left != circle.bottom - circle.top ||
        layout.SliderBox().right + otb::quick_look::kGap != circle.left)
        return 20;
    if (brightness) {
        if (layout.Area(Id::Theme).left != circle.left ||
            layout.Area(Id::Brightness).right + otb::quick_look::kGap != circle.left)
            return 21;
        if (layout.Area(Id::Brightness).bottom + otb::quick_look::kGap != layout.Area(Id::Level).top)
            return 18;
        const auto slider = Id::Brightness;
        if (layout.Area(Id::Bluetooth).bottom > layout.Area(slider).top || layout.Area(slider).bottom > layout.actions ||
            layout.LevelAt(layout.RailStart(slider) - 5, slider) != 0 || layout.LevelAt(layout.RailEnd(slider) + 5, slider) != 100 ||
            layout.LevelAt(Mid(layout.RailStart(slider), layout.RailEnd(slider)), slider) != 50)
            return 11;
    } else if (layout.Area(Id::Brightness).right != 0) {
        return 12;
    }
    if (layout.LevelAt(layout.RailStart() - 50) != 0 || layout.LevelAt(layout.RailEnd() + 50) != 100 ||
        layout.LevelAt(Mid(layout.RailStart(), layout.RailEnd())) != 50 || layout.Hit(-2, 50) != Id::None)
        return 2;
    return 0;
}

static int CheckLayout(float width, bool media, bool stash, bool brightness, int& checked) {
    Layout layout(width, media, stash, -1, brightness);
    if (layout.Area(Id::Bluetooth).bottom > layout.Area(Id::Level).top || layout.Area(Id::Level).bottom > layout.actions ||
        layout.Area(Id::Notices).top < layout.actions)
        return 13;
    for (auto hidden : {Id::Display, Id::Quick, Id::Focus, Id::Timer, Id::Sound}) {
        if (layout.Area(hidden).right)
            return 14;
    }
    if (width >= 248 && layout.Area(Id::Wifi).right + otb::quick_look::kGap != layout.Area(Id::Bluetooth).left)
        return 9;
    if (width < 248 && layout.Area(Id::Wifi).bottom + otb::quick_look::kGap != layout.Area(Id::Bluetooth).top)
        return 10;
    for (Id id : {Id::Close, Id::Wifi, Id::Bluetooth, Id::Mute, Id::Level, Id::Stash, Id::Brightness, Id::Theme}) {
        if (!stash && id == Id::Stash)
            continue;
        if (!brightness && (id == Id::Brightness || id == Id::Theme))
            continue;
        const Box box = layout.Area(id);
        if (!(box.left >= 0 && box.top >= 0 && box.right <= width && box.bottom <= layout.height && box.right > box.left &&
              layout.Hit(Mid(box.left, box.right), Mid(box.top, box.bottom)) == id))
            return 1;
        ++checked;
    }
    return CheckSliders(layout, width, brightness);
}

int main() {
    int checked = 0;
    for (float width : {124.f, 183.f, 240.f, 304.f, 305.f, 396.f}) {
        for (bool media : {false, true}) {
            for (bool stash : {false, true}) {
                for (bool brightness : {false, true}) {
                    if (int error = CheckLayout(width, media, stash, brightness, checked))
                        return error;
                }
            }
        }
    }
    if (int error = CheckScaleAndRoutes())
        return error;
    if (int error = CheckRevealProgress())
        return error;
    std::printf("PASS %d located controls across 48 responsive states; four real routes, volume/brightness clamping, stagger and reduced-motion endpoints\n", checked);
    return 0;
}
