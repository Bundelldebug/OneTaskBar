#include "desktop/WidgetTiles.h"

#include "ui/Style.h"

namespace otb {
bool WidgetTile::ReferenceDesktop() const {
    return desktopReference && style::Version() == 95 && style::dexStyle && rows == 2 &&
           ((family == L"briefing" && columns == 4) || (columns == 2 && (family == L"weather" || family == L"clock-digital")));
}

float WidgetTile::Width() const {
    return ReferenceDesktop() && columns == 2 ? 180.f : Span(columns);
}

float WidgetTile::Height() const {
    return ReferenceDesktop() ? 148.f : Span(rows);
}
}  // namespace otb
