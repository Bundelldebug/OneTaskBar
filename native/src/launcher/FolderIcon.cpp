#include "launcher/FolderIcon.h"
#include "shell/Icons.h"
#include "ui/IconShape.h"
#include "ui/Material.h"

#include <algorithm>

namespace otb {
void DrawFolderIcon(ID2D1DeviceContext* context, const StartTile& tile, const D2D1_RECT_F& icon, float pixelScale, HWND notify, float opacity) {
    Com<ID2D1SolidColorBrush> brush;
    if (FAILED(context->CreateSolidColorBrush(material::Wash(opacity * 0x32 / 255.f), brush.Put()))) return;
    iconshape::FillSquircle(context, icon, brush.Get());
    float size = icon.right - icon.left;
    bool category = tile.key.rfind(L"folder:auto:", 0) == 0;
    int columns = category ? 3 : 2;
    float inner = size * (category ? .84f : .8f), cell = inner / columns;
    float small = size * (category ? .25f : .325f);
    float left = icon.left + (size - inner) / 2, top = icon.top + (size - inner) / 2;
    size_t count = std::min(tile.children.size(), size_t(columns * columns));
    for (size_t index = 0; index < count; ++index) {
        float cx = left + (index % columns) * cell + cell / 2, cy = top + (index / columns) * cell + cell / 2;
        const auto& child = tile.children[index];
        if (auto* bitmap = Icons::Tile(context, child, int(small * pixelScale + .5f), notify))
            context->DrawBitmap(bitmap, D2D1::RectF(cx - small / 2, cy - small / 2, cx + small / 2, cy + small / 2), opacity,
                                D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    }
}
}  // namespace otb
