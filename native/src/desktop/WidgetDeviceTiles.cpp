// The battery and care tiles (C# PowerListTile, CareTile, LevelBar in InfoTileDevices.cs).
#include <windows.h>

#include <algorithm>
#include <cmath>

#include "desktop/WidgetTiles.h"
#include "system/DeviceLevels.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"

namespace otb {

using draw::Label;
using draw::TextWidth;

namespace {

std::wstring Gigabytes(double bytes) {
    // .ToString("0.#") + "GB"
    double value = std::round(bytes / 1073741824.0 * 10) / 10;
    wchar_t text[32];
    if (value == std::floor(value)) swprintf(text, 32, L"%.0fGB", value);
    else swprintf(text, 32, L"%.1fGB", value);
    return text;
}

}  // namespace

void WidgetTile::LevelBar(ID2D1DeviceContext* context, const TileScheme& scheme, const D2D1_RECT_F& box, const char* icon, const std::wstring& name, double share,
                          const std::wstring& value, D2D1_COLOR_F fill, const std::wstring& model) {
    float height = box.bottom - box.top, width = box.right - box.left, radius = height / 2;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(scheme.track, brush.Put());
    if (!brush) return;
    context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
    // The fill keeps a round end at every level and never sticks out of the track.
    if (share > 0) {
        float length = std::min(width, std::max(height, float(width * std::min(1.0, share))));
        brush->SetColor(fill);
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(box.left, box.top, box.left + length, box.bottom), radius, radius), brush.Get());
    }
    float inset = height * .35f, glyph = height * .62f;
    float left = box.left + inset, right = box.right - inset;
    D2D1_POINT_2F centre = D2D1::Point2F(left + glyph / 2, box.top + height / 2);
    if (!budsSymbol.Output(context, model, scheme.ink, centre, glyph))
        glyphs::Draw(context, icon, scheme.ink, centre, glyph);
    float valueWidth = TextWidth(value, 12, DWRITE_FONT_WEIGHT_NORMAL) + 1;
    Label(context, value, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Trailing, D2D1::RectF(right - valueWidth, box.top, right, box.bottom), scheme.ink, false);
    if (!name.empty())
        Label(context, name, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left + glyph + 6, box.top, right - valueWidth - 4, box.bottom), scheme.ink, false);
}

void WidgetTile::DrawPowerList(ID2D1DeviceContext* context, const TileScheme& scheme) {
    // PowerListTile: the PC (named "노트북" when wide) and up to two connected devices, bars of 34 (28 with three) 8
    // apart, centred with a margin of 12; "배터리 정보 없음" when there is nothing.
    float w = Width(), h = Height();
    int pc = pcReader ? pcReader() : PcBattery();
    std::vector<DeviceLevel> devices = deviceReader ? deviceReader() : ConnectedLevels();
    size_t room = pc >= 0 ? 2 : 3;
    if (devices.size() > room) devices.resize(room);
    int count = int(devices.size()) + (pc >= 0 ? 1 : 0);
    if (count == 0) {
        Label(context, L"배터리 정보 없음", 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(0, 0, w, h), scheme.muted, false);
        return;
    }
    float bar = count >= 3 ? 28.f : 34.f, total = count * bar + (count - 1) * 8;
    float top = std::max(12.f, (h - total) / 2);
    bool wide = columns == 4;
    if (pc >= 0) {
        LevelBar(context, scheme, D2D1::RectF(12, top, w - 12, top + bar), "laptop", wide ? L"노트북" : L"", pc / 100.0, std::to_wstring(pc) + L"%", scheme.Level(pc));
        top += bar + 8;
    }
    for (const auto& device : devices) {
        LevelBar(context, scheme, D2D1::RectF(12, top, w - 12, top + bar), device.icon, wide ? device.name : L"", device.level / 100.0, std::to_wstring(device.level) + L"%",
                 scheme.Level(device.level), device.name);
        top += bar + 8;
    }
}

void WidgetTile::DrawCareSettings(ID2D1DeviceContext*& context, auto& scheme, float& width, float& height, bool& wide, bool& named) {
    float bar = rows == 2 ? 38.f : 30.f, key = columns == 2 && rows == 1 ? 36.f : 44.f, glyph = rows == 2 ? 30.f : 24.f;
    double storageShare = 0, memoryShare = 0;
    std::wstring storageText, memoryText;
    wchar_t system[MAX_PATH] = L"C:\\";
    GetSystemDirectoryW(system, MAX_PATH);
    system[3] = 0;
    ULARGE_INTEGER available{}, total{}, free{};
    if (GetDiskFreeSpaceExW(system, &available, &total, &free) && total.QuadPart > 0) {
        double used = double(total.QuadPart - free.QuadPart);
        storageShare = used / double(total.QuadPart);
        storageText = Gigabytes(used) + (wide ? L" / " + Gigabytes(double(total.QuadPart)) : L"");
    }
    MEMORYSTATUSEX memory{sizeof(memory)};
    if (GlobalMemoryStatusEx(&memory) && memory.ullTotalPhys > 0) {
        double taken = double(memory.ullTotalPhys - memory.ullAvailPhys);
        memoryShare = taken / double(memory.ullTotalPhys);
        memoryText = Gigabytes(taken) + (wide ? L" / " + Gigabytes(double(memory.ullTotalPhys)) : L"");
    }
    D2D1_RECT_F keyBox;
    float barsLeft, barsRight, barsTop;
    if (columns == 2 && rows == 2) {
        keyBox = D2D1::RectF((width - key) / 2, 14, (width + key) / 2, 14 + key);
        barsLeft = 14;
        barsRight = width - 14;
        barsTop = height - 14 - (bar * 2 + 8);
    } else {
        float lineHeight = std::max(key, bar * 2 + 8), lineTop = (height - lineHeight) / 2;
        keyBox = D2D1::RectF(14, lineTop + (lineHeight - key) / 2, 14 + key, lineTop + (lineHeight + key) / 2);
        barsLeft = keyBox.right + 8;
        barsRight = width - 14;
        barsTop = lineTop + (lineHeight - (bar * 2 + 8)) / 2;
    }
    glyphs::Draw(context, "settings", scheme.ink, D2D1::Point2F((keyBox.left + keyBox.right) / 2, (keyBox.top + keyBox.bottom) / 2), glyph);
    spots.push_back(Spot{keyBox, 10});
    LevelBar(context, scheme, D2D1::RectF(barsLeft, barsTop, barsRight, barsTop + bar), "computer", named ? L"저장공간" : L"", storageShare, storageText, scheme.Storage());
    LevelBar(context, scheme, D2D1::RectF(barsLeft, barsTop + bar + 8, barsRight, barsTop + bar * 2 + 8), "apps", named ? L"메모리" : L"", memoryShare, memoryText, scheme.Memory());
}

void WidgetTile::DrawCare(ID2D1DeviceContext* context, const TileScheme& scheme) {
    // CareTile: storage of the Windows drive and memory as two bars (named unless the tile is the narrow pill; "used /
    // total" when four wide) beside or under the settings key, which opens Storage Sense.
    float w = Width(), h = Height();
    bool named = !(columns == 2 && rows == 1), wide = columns == 4;
    DrawCareSettings(context, scheme, w, h, wide, named);
}

}  // namespace otb
