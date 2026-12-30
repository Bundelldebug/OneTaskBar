#pragma once
#include "settings/PrefSpecs.h"
#include "shell/DataStore.h"

// How dragging an app answers, the same in Start, all apps and on the dock: how long the others take to slide aside and
// how long the pointer has to rest before they do, or before two apps become a folder (seconds).
namespace otb {

struct DragTiming {
    double slide, reorder, folder;
    static DragTiming For(int speed) {
        static constexpr DragTiming kSpeeds[] = {{.28, .12, .35}, {.24, .09, .26}, {.16, 0, 0}};  // calm, medium, quick
        static_assert(std::size(kSpeeds) == size_t(prefs::kDragSpeed.high - prefs::kDragSpeed.low + 1));
        return kSpeeds[speed - prefs::kDragSpeed.low];
    }
    static DragTiming Read() {
        Json settings;
        data::Load(L"settings.json", settings);
        return For(prefs::kDragSpeed.Read(settings));
    }
};

}  // namespace otb
