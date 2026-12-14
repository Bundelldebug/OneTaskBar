#include "launcher/Overview.h"

#include <algorithm>
#include <cmath>
#include "ui/Style.h"

namespace otb {
void Overview::PlaceThumbnail(Card& card) {
    if (!card.thumbnail || card.sourceSize.cx <= 0 || card.sourceSize.cy <= 0) {
        return;
    }
    const float scale = surface.Scale();
    const float w = card.image.right - card.image.left, h = card.image.bottom - card.image.top;
    const float factor = std::min(w / card.sourceSize.cx, h / card.sourceSize.cy);
    const float fw = card.sourceSize.cx * factor, fh = card.sourceSize.cy * factor;
    RECT target{LONG(std::lround((card.image.left + (w - fw) / 2) * scale)), LONG(std::lround((card.image.top + (h - fh) / 2) * scale)),
                LONG(std::lround((card.image.left + (w + fw) / 2) * scale)), LONG(std::lround((card.image.top + (h + fh) / 2) * scale))};
    const bool reference = style::Version() == 95 && !IsRectEmpty(&card.origin);
    if (reference) {
        auto mix = [&](LONG a, LONG b) { return LONG(std::lround(a + (b - a) * progress)); };
        target = RECT{mix(card.origin.left, target.left), mix(card.origin.top, target.top),
                      mix(card.origin.right, target.right), mix(card.origin.bottom, target.bottom)};
    }
    DWM_THUMBNAIL_PROPERTIES properties{};
    properties.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_OPACITY | DWM_TNP_VISIBLE | DWM_TNP_SOURCECLIENTAREAONLY;
    properties.rcDestination = target;
    properties.opacity = reference ? 255 : BYTE(std::lround(progress * 255));
    properties.fVisible = TRUE;
    properties.fSourceClientAreaOnly = TRUE;
    DwmUpdateThumbnailProperties(card.thumbnail, &properties);
}
}  // namespace otb
