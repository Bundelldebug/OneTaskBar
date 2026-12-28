#include "desktop/FullscreenMedia.h"

#include <algorithm>

namespace otb {
// What runs beside the media, read again for the stack of cards; a card whose activity ended gives way to the media.
void FullscreenMedia::RefreshHub() {
    hubRefreshed = GetTickCount64();
    liveItems = activity::List();
    hubRows = companion::Current(liveItems);
    if (!pillKey.empty() && std::none_of(hubRows.begin(), hubRows.end(), [&](const auto& row) { return row.key == pillKey; })) {
        pillKey.clear();
        pillOpen = false;
        pillExpand = pillFrom = 0;
        Pace();
    }
}
}  // namespace otb
