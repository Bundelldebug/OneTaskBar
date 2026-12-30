// Today's date, the year's progress, the PC's load, the network, the drives, favourite apps and a photo.
#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cmath>
#include <cwctype>

#include "desktop/WidgetTiles.h"
#include "gfx/Colours.h"
#include "system/AiUsage.h"
#include "shell/Icons.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/IconShape.h"
#include "ui/Loc.h"
#include "ui/MediaCard.h"

namespace otb {

using draw::Label;
using draw::TextHeight;
using draw::TextWidth;

namespace {

constexpr float kTau = 6.2831853f;

int DaysInMonth(int year, int month) {
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return month == 2 && leap ? 29 : days[month - 1];
}

std::wstring Percent(double share) { return std::to_wstring(int(std::floor(std::clamp(share, 0.0, 1.0) * 100 + .5))) + L"%"; }

std::wstring Size(double bytes) {
    wchar_t text[32];
    if (bytes >= 1099511627776.0) swprintf(text, 32, L"%.1fTB", bytes / 1099511627776.0);
    else swprintf(text, 32, L"%.0fGB", bytes / 1073741824.0);
    return text;
}

std::wstring Rate(double bytesPerSecond) {
    wchar_t text[32];
    if (bytesPerSecond >= 1048576) swprintf(text, 32, L"%.1f MB/s", bytesPerSecond / 1048576);
    else swprintf(text, 32, L"%.0f KB/s", bytesPerSecond / 1024);
    return text;
}

// A round-capped arc from 12 o'clock, clockwise, `share` of a turn.
void Arc(ID2D1DeviceContext* context, D2D1_POINT_2F centre, float radius, float width, double share, ID2D1Brush* brush) {
    share = std::clamp(share, 0.0, 1.0);
    if (share <= 0) return;
    Com<ID2D1StrokeStyle> caps;
    Graphics::Instance().D2DFactory()->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND), nullptr, 0,
                                                        reinterpret_cast<ID2D1StrokeStyle**>(caps.Put()));
    if (share >= .999) {
        context->DrawEllipse(D2D1::Ellipse(centre, radius, radius), brush, width, caps.Get());
        return;
    }
    Com<ID2D1PathGeometry> path;
    Com<ID2D1GeometrySink> sink;
    if (FAILED(Graphics::Instance().D2DFactory()->CreatePathGeometry(path.Put())) || FAILED(path->Open(sink.Put()))) return;
    float angle = float(share) * kTau;
    sink->BeginFigure(D2D1::Point2F(centre.x, centre.y - radius), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(centre.x + radius * std::sin(angle), centre.y - radius * std::cos(angle)), D2D1::SizeF(radius, radius), 0,
                                  D2D1_SWEEP_DIRECTION_CLOCKWISE, share > .5 ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    context->DrawGeometry(path.Get(), brush, width, caps.Get());
}

// A ring gauge: the track, the share, the value inside and the name under it.
void Ring(ID2D1DeviceContext* context, const TileScheme& scheme, D2D1_POINT_2F centre, float radius, double share, const std::wstring& value, const std::wstring& name) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(scheme.track, brush.Put());
    if (!brush) return;
    float width = std::max(5.f, radius * .2f);
    context->DrawEllipse(D2D1::Ellipse(centre, radius, radius), brush.Get(), width);
    brush->SetColor(scheme.ink);
    Arc(context, centre, radius, width, share, brush.Get());
    Label(context, value, std::max(11.f, radius * .44f), DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center,
          D2D1::RectF(centre.x - radius, centre.y - radius, centre.x + radius, centre.y + radius), scheme.ink, false);
    if (!name.empty())
        Label(context, name, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(centre.x - radius - 8, centre.y + radius + width / 2 + 2, centre.x + radius + 8, centre.y + radius + width / 2 + 18),
              scheme.muted, false);
}

void Bar(ID2D1DeviceContext* context, const TileScheme& scheme, const D2D1_RECT_F& box, double share) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(scheme.track, brush.Put());
    if (!brush) return;
    float r = (box.bottom - box.top) / 2;
    context->FillRoundedRectangle(D2D1::RoundedRect(box, r, r), brush.Get());
    if (share <= 0) return;
    float length = std::max(box.bottom - box.top, float((box.right - box.left) * std::min(1.0, share)));
    brush->SetColor(scheme.ink);
    context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(box.left, box.top, box.left + length, box.bottom), r, r), brush.Get());
}

ULONGLONG Ticks(const FILETIME& time) { return ULONGLONG(time.dwHighDateTime) << 32 | time.dwLowDateTime; }

// The fixed drives: letter, used and total bytes.
struct Drive {
    std::wstring name;
    double used, total;
};
std::vector<Drive> Drives() {
    std::vector<Drive> drives;
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i))) continue;
        wchar_t root[] = {wchar_t(L'A' + i), L':', L'\\', 0};
        if (GetDriveTypeW(root) != DRIVE_FIXED) continue;
        ULARGE_INTEGER available{}, total{}, free{};
        if (!GetDiskFreeSpaceExW(root, &available, &total, &free) || total.QuadPart == 0) continue;
        drives.push_back({std::wstring(root, 2), double(total.QuadPart - free.QuadPart), double(total.QuadPart)});
    }
    return drives;
}

// Screen captures are not photographs, and may show what should not be on the desktop.
bool Capture(const wchar_t* name) {
    for (const wchar_t* start : {L"Screenshot", L"Screen Shot", L"스크린샷", L"화면 캡처", L"캡처", L"ShareX"})
        if (_wcsnicmp(name, start, wcslen(start)) == 0) return true;
    return false;
}

// The photographs of the user's Pictures folder, two folders deep, 600 at most.
void CollectPictures(const std::wstring& folder, int depth, std::vector<std::wstring>& found) {
    WIN32_FIND_DATAW entry;
    HANDLE search = FindFirstFileExW((folder + L"\\*").c_str(), FindExInfoBasic, &entry, FindExSearchNameMatch, nullptr, 0);
    if (search == INVALID_HANDLE_VALUE) return;
    do {
        if (entry.cFileName[0] == L'.' || (entry.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE))) continue;
        if (Capture(entry.cFileName)) continue;
        std::wstring path = folder + L"\\" + entry.cFileName;
        if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (depth > 0) CollectPictures(path, depth - 1, found);
            continue;
        }
        const wchar_t* dot = wcsrchr(entry.cFileName, L'.');
        if (!dot || entry.nFileSizeLow < 40 * 1024) continue;  // small files are icons and thumbnails
        if (_wcsicmp(dot, L".jpg") == 0 || _wcsicmp(dot, L".jpeg") == 0 || _wcsicmp(dot, L".png") == 0 || _wcsicmp(dot, L".bmp") == 0) found.push_back(path);
    } while (found.size() < 600 && FindNextFileW(search, &entry));
    FindClose(search);
}

// A picture decoded and scaled so that it covers `width` x `height` pixels.
Com<IWICBitmap> Scaled(const std::wstring& path, UINT width, UINT height) {
    Com<IWICBitmap> result;
    auto* wic = Graphics::Instance().Wic();
    Com<IWICBitmapDecoder> decoder;
    Com<IWICBitmapFrameDecode> frame;
    Com<IWICBitmapScaler> scaler;
    Com<IWICFormatConverter> converter;
    UINT w = 0, h = 0;
    if (FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.Put())) || FAILED(decoder->GetFrame(0, frame.Put())) ||
        FAILED(frame->GetSize(&w, &h)) || !w || !h)
        return result;
    double scale = std::max(double(width) / w, double(height) / h);
    UINT sw = std::max(1u, UINT(w * scale + .5)), sh = std::max(1u, UINT(h * scale + .5));
    if (sw > 4096 || sh > 4096 || FAILED(wic->CreateBitmapScaler(scaler.Put())) || FAILED(scaler->Initialize(frame.Get(), sw, sh, WICBitmapInterpolationModeFant)) ||
        FAILED(wic->CreateFormatConverter(converter.Put())) ||
        FAILED(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeMedianCut)))
        return result;
    wic->CreateBitmapFromSource(converter.Get(), WICBitmapCacheOnLoad, result.Put());
    return result;
}

}  // namespace

void WidgetTile::DrawDate(ID2D1DeviceContext* context, const TileScheme& scheme, const SYSTEMTIME& now) {
    // The weekday over a big day number and the month; the wide pill puts them side by side.
    float w = Width(), h = Height();
    std::wstring day = std::to_wstring(now.wDay), week = loc::Date(now, L"dddd"), month = loc::Date(now, L"M월");
    D2D1_COLOR_F accent = scheme.coloured || scheme.navy ? scheme.ink : colour::Of(colour::kPhotoAccent);
    if (columns == 2 && rows == 1) {
        Label(context, day, 40, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, D2D1::RectF(8, 0, 88, h), scheme.ink, false);
        Label(context, week, 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(94, h / 2 - 21, w - 10, h / 2), accent, false);
        Label(context, month, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(94, h / 2 + 1, w - 10, h / 2 + 21), scheme.muted, false);
        return;
    }
    bool small = rows == 1;
    float size = small ? 34.f : 76.f, label = small ? 11.f : 16.f;
    float labelHeight = TextHeight(week, label, DWRITE_FONT_WEIGHT_SEMI_BOLD, 400, 60), dayHeight = TextHeight(day, size, DWRITE_FONT_WEIGHT_SEMI_BOLD, 400, 160);
    float total = labelHeight + dayHeight + (small ? 0 : labelHeight), top = (h - total) / 2;
    Label(context, week, label, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, D2D1::RectF(0, top, w, top + labelHeight), accent, false, true);
    Label(context, day, size, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, D2D1::RectF(0, top + labelHeight, w, top + labelHeight + dayHeight), scheme.ink, false, true);
    if (!small) Label(context, month, label, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(0, top + labelHeight + dayHeight, w, top + total), scheme.muted, false, true);
}

void WidgetTile::DrawProgress(ID2D1DeviceContext* context, const TileScheme& scheme, const SYSTEMTIME& now) {
    // How much of the year, month and day has gone.
    float w = Width(), h = Height();
    bool leap = (now.wYear % 4 == 0 && now.wYear % 100 != 0) || now.wYear % 400 == 0;
    int yearDay = now.wDay - 1;
    for (int m = 1; m < now.wMonth; ++m) yearDay += DaysInMonth(now.wYear, m);
    double dayShare = (now.wHour * 60 + now.wMinute) / 1440.0;
    const double shares[] = {(yearDay + dayShare) / (leap ? 366.0 : 365.0), (now.wDay - 1 + dayShare) / DaysInMonth(now.wYear, now.wMonth), dayShare};
    const std::wstring names[] = {loc::Date(now, L"yyyy년"), loc::Date(now, L"M월"), loc::T(L"오늘")};
    int count = rows == 1 ? 1 : 3;
    if (rows == 2 && columns == 2) {
        // The year as a ring, the month and day as bars under it.
        Ring(context, scheme, D2D1::Point2F(w / 2, 62), 40, shares[0], Percent(shares[0]), L"");
        float top = 120;
        for (int i = 1; i < 3; ++i) {
            Label(context, names[i], 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(16, top, 66, top + 20), scheme.muted, false);
            Bar(context, scheme, D2D1::RectF(68, top + 7, w - 16, top + 13), shares[i]);
            top += 24;
        }
        return;
    }
    float row = rows == 1 ? 34.f : 46.f, top = (h - row * count) / 2, side = rows == 1 ? 20.f : 24.f;
    for (int i = 0; i < count; ++i) {
        Label(context, names[i], 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(side, top, w - side - 50, top + 22), scheme.ink, false);
        Label(context, Percent(shares[i]), 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Trailing, D2D1::RectF(w - side - 60, top, w - side, top + 22), scheme.muted, false);
        Bar(context, scheme, D2D1::RectF(side, top + 25, w - side, top + 33), shares[i]);
        top += row;
    }
}

void WidgetTile::DrawSystemMetrics(ID2D1DeviceContext*& context, auto& scheme, float& height, float& width) {
    std::wstring cpu = load < 0 ? L"—" : Percent(load);
    MEMORYSTATUSEX memory{sizeof(memory)};
    double used = 0, total = 0;
    if (GlobalMemoryStatusEx(&memory)) {
        total = double(memory.ullTotalPhys);
        used = total - double(memory.ullAvailPhys);
    }
    double share = total > 0 ? used / total : 0;
    if (rows == 1) {
        Label(context, L"CPU", 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(20, height / 2 - 26, 58, height / 2 - 6), scheme.muted, false);
        Label(context, cpu, 11, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Trailing, D2D1::RectF(width - 58, height / 2 - 26, width - 20, height / 2 - 6), scheme.ink, false);
        Bar(context, scheme, D2D1::RectF(20, height / 2 - 6, width - 20, height / 2), load);
        Label(context, L"RAM", 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(20, height / 2 + 6, 58, height / 2 + 26), scheme.muted, false);
        Label(context, Percent(share), 11, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Trailing, D2D1::RectF(width - 58, height / 2 + 6, width - 20, height / 2 + 26), scheme.ink, false);
        Bar(context, scheme, D2D1::RectF(20, height / 2 + 26, width - 20, height / 2 + 32), share);
        return;
    }
    wchar_t text[48];
    swprintf(text, 48, L"%.1f / %.0f GB", used / 1073741824.0, total / 1073741824.0);
    if (columns >= 4) {
        Ring(context, scheme, D2D1::Point2F(64, height / 2 - 10), 40, load, cpu, L"CPU");
        Ring(context, scheme, D2D1::Point2F(168, height / 2 - 10), 40, share, Percent(share), L"RAM");
        ULONGLONG minutes = GetTickCount64() / 60000;
        std::wstring up = (minutes >= 1440 ? std::to_wstring(minutes / 1440) + loc::T(L"일 ") : L"") + std::to_wstring(minutes / 60 % 24) + loc::T(L"시간 ") +
                          std::to_wstring(minutes % 60) + loc::T(L"분");
        Label(context, loc::T(L"메모리"), 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(232, 46, width - 14, 64), scheme.muted, false);
        Label(context, text, 15, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(232, 64, width - 14, 88), scheme.ink, false);
        Label(context, loc::T(L"켜 둔 시간"), 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(232, 100, width - 14, 118), scheme.muted, false);
        Label(context, up, 15, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(232, 118, width - 14, 142), scheme.ink, false);
        return;
    }
    Ring(context, scheme, D2D1::Point2F(52, 68), 33, load, cpu, L"CPU");
    Ring(context, scheme, D2D1::Point2F(width - 52, 68), 33, share, Percent(share), L"RAM");
    Label(context, text, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(8, height - 40, width - 8, height - 18), scheme.muted, false);
}

void WidgetTile::DrawSystem(ID2D1DeviceContext* context, const TileScheme& scheme) {
    // CPU load since the last draw and memory in use, as rings (two wide tiles add the up time); a press opens the
    // task manager.
    float w = Width(), h = Height();
    FILETIME idleTime, kernelTime, userTime;
    if (GetSystemTimes(&idleTime, &kernelTime, &userTime)) {
        ULONGLONG idle = Ticks(idleTime), busy = Ticks(kernelTime) + Ticks(userTime);  // kernel time includes idle
        if (busyBefore != 0 && busy - busyBefore > 200000) {
            load = 1 - double(idle - idleBefore) / double(busy - busyBefore);
            idleBefore = idle;
            busyBefore = busy;
        } else if (busyBefore == 0) {
            idleBefore = idle;
            busyBefore = busy;
        }
    }
    return DrawSystemMetrics(context, scheme, h, w);
}

void WidgetTile::DrawAiUsageRow(ID2D1DeviceContext* context, const TileScheme& scheme, const auto& e, ID2D1SolidColorBrush* brush, float padX,
                                float ry, float rowH) {
    const float w = Width();
    const D2D1_COLOR_F dot = scheme.monochrome ? scheme.ink : D2D1::ColorF(e.color, 1.f);
    if (brush) {
        brush->SetColor(dot);
        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(padX + 4.f, ry + 9.f), 4.f, 4.f), brush);
    }
    std::wstring pctText = L"5h " + std::to_wstring(e.usedPercent) + L"% · " +
                           loc::Fill(L"주 {}%", {std::to_wstring(e.weeklyPercent)});
    // The shares are always whole; the name gives way.
    const float shares = w - padX - std::ceil(draw::TextWidth(pctText, 10.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD)) - 1.f;
    Label(context, e.name, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
          D2D1::RectF(padX + 13.f, ry, shares - 4.f, ry + 18.f), scheme.ink, false);
    Label(context, pctText, 10.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Trailing,
          D2D1::RectF(shares, ry, w - padX, ry + 18.f), dot, false);
    const float barY = ry + 19.f;
    if (brush) {
        brush->SetColor(scheme.track);
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(padX, barY, w - padX, barY + 4.f), 2.f, 2.f), brush);
        brush->SetColor(dot);
        float fill5h = std::max(4.f, (w - padX * 2.f) * float(std::clamp(e.usedPercent, 0, 100)) / 100.f);
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(padX, barY, padX + fill5h, barY + 4.f), 2.f, 2.f), brush);
        const float weekY = barY + 6.f;
        brush->SetColor(scheme.track);
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(padX, weekY, w - padX, weekY + 4.f), 2.f, 2.f), brush);
        brush->SetColor(D2D1::ColorF(dot.r, dot.g, dot.b, 0.72f));
        float fill7d = std::max(4.f, (w - padX * 2.f) * float(std::clamp(e.weeklyPercent, 0, 100)) / 100.f);
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(padX, weekY, padX + fill7d, weekY + 4.f), 2.f, 2.f), brush);
    }
    if (rows >= 2 && rowH >= 46.f) {
        Label(context, e.detail, 9.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
              D2D1::RectF(padX, barY + 12.f, w - padX, ry + rowH - 1.f), scheme.muted, false);
    }
}

void WidgetTile::DrawAiUsage(ID2D1DeviceContext* context, const TileScheme& scheme) {
    float w = Width(), h = Height();
    auto list = ai_usage::Snapshot();
    const bool tall = rows >= 2;
    const float padX = tall ? 14.f : 18.f;
    float y = tall ? 12.f : 10.f;
    if (tall) {
        Label(context, loc::T(L"AI 사용량"), 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
              D2D1::RectF(padX, y, w - padX, y + 22), scheme.ink, false);
        y += 26.f;
    }
    if (list.empty()) {
        Label(context, loc::T(L"설치된 AI 서비스 없음"), 11.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Center,
              D2D1::RectF(padX, y, w - padX, h - 10.f), scheme.muted, false);
        return;
    }
    const size_t maxRows = tall ? 3 : 2;
    const size_t count = std::min(list.size(), maxRows);
    const float rowH = std::max(30.f, (h - y - 10.f) / float(count));
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(scheme.ink, brush.Put());
    for (size_t i = 0; i < count; ++i) {
        DrawAiUsageRow(context, scheme, list[i], brush.Get(), padX, y + float(i) * rowH, rowH);
    }
}

void WidgetTile::DrawNetwork(ID2D1DeviceContext* context, const TileScheme& scheme) {
    // The Wi-Fi connection (name and signal) and the bytes a second since the last draw.
    float w = Width(), h = Height();
    if (!wifi) wifi = std::make_shared<WifiWatcher>(host);
    WifiWatcher::State state = wifi->Read();
    ULONGLONG now = GetTickCount64();
    if (state.received >= 0 && receivedBefore >= 0 && now > networkAt + 500) {
        double seconds = (now - networkAt) / 1000.0;
        downRate = std::max(0.0, (state.received - receivedBefore) / seconds);
        upRate = std::max(0.0, (state.sent - sentBefore) / seconds);
    }
    if (receivedBefore < 0 || now > networkAt + 500) {
        receivedBefore = state.received;
        sentBefore = state.sent;
        networkAt = now;
    }
    std::wstring name = state.connected ? state.network : loc::T(state.present ? L"연결 안 됨" : L"Wi-Fi 없음");
    std::wstring down = L"↓ " + (downRate < 0 ? std::wstring(L"—") : Rate(downRate)), up = L"↑ " + (upRate < 0 ? std::wstring(L"—") : Rate(upRate));
    const char* icon = state.connected ? "wifi" : "wifi-off";
    WifiMark mark;
    mark.bars = state.quality > 66 ? 3 : state.quality > 33 ? 2 : 1;
    mark.generation = 0;
    mark.traffic = -1;
    if (rows == 1) {
        glyphs::Draw(context, icon, scheme.ink, D2D1::Point2F(32, h / 2), 26, &mark);
        Label(context, name, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(54, h / 2 - 22, w - 10, h / 2), scheme.ink, false);
        Label(context, down, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(54, h / 2 + 2, w - 10, h / 2 + 22), scheme.muted, false);
        return;
    }
    glyphs::Draw(context, icon, scheme.ink, D2D1::Point2F(38, 40), 40, &mark);
    Label(context, name, 15, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(18, 76, w - 14, 100), scheme.ink, false);
    Label(context, down, 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(18, 114, w - 14, 136), scheme.ink, false);
    Label(context, up, 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(18, 138, w - 14, 160), scheme.muted, false);
}

void WidgetTile::DrawStorage(ID2D1DeviceContext* context, const TileScheme& scheme) {
    // Each fixed drive's used share: a ring for one drive in the square, else a bar a drive (three at most).
    float w = Width(), h = Height();
    std::vector<Drive> drives = Drives();
    if (drives.empty()) return;
    if (columns == 2 && drives.size() == 1) {
        const Drive& drive = drives.front();
        Ring(context, scheme, D2D1::Point2F(w / 2, 76), 48, drive.used / drive.total, Percent(drive.used / drive.total), L"");
        Label(context, drive.name + L"  " + Size(drive.used) + L" / " + Size(drive.total), 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(8, h - 42, w - 8, h - 20), scheme.muted, false);
        return;
    }
    if (drives.size() > 3) drives.resize(3);
    float row = 46, top = (h - row * drives.size()) / 2, side = columns >= 4 ? 24.f : 18.f;
    for (const auto& drive : drives) {
        Label(context, drive.name, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(side, top, side + 40, top + 22), scheme.ink, false);
        std::wstring text = columns >= 4 ? Size(drive.used) + L" / " + Size(drive.total) : Size(drive.total - drive.used) + L" " + loc::T(L"남음");
        Label(context, text, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Trailing, D2D1::RectF(side + 40, top, w - side, top + 22), scheme.muted, false);
        Bar(context, scheme, D2D1::RectF(side, top + 26, w - side, top + 34), drive.used / drive.total);
        top += row;
    }
}

void WidgetTile::DrawAppPin(ID2D1DeviceContext*& context, int& pixels, auto& pin, std::wstring& key, auto& found) {
    std::wstring source = !pin.appId.empty() ? L"shell:AppsFolder\\" + pin.appId : !pin.target.empty() ? pin.target : pin.executable;
    // Themed on the shared device, read back, and put on the widget's own render target.
    Com<ID2D1Bitmap> drawn;
    Com<IWICBitmap> raw = Icons::Original(source, pixels);
    if (raw) {
        Com<ID2D1DeviceContext> shared;
        Graphics::Instance().D2D()->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, shared.Put());
        Com<ID2D1Bitmap> themed = shared ? iconshape::Theme(shared.Get(), raw.Get(), pixels, pin.Identity(), squircle) : Com<ID2D1Bitmap>();
        Com<IWICBitmap> back = themed ? iconshape::ReadBack(themed.Get(), pixels) : Com<IWICBitmap>();
        IWICBitmapSource* use = back ? static_cast<IWICBitmapSource*>(back.Get()) : static_cast<IWICBitmapSource*>(raw.Get());
        context->CreateBitmapFromWicBitmap(use, nullptr, drawn.Put());
    }
    found = icons.emplace(key, std::move(drawn)).first;
}

void WidgetTile::DrawApps(ID2D1DeviceContext* context, const TileScheme& scheme) {
    // The dock's pinned apps, in its order; a press opens one.
    float w = Width(), h = Height();
    int across = columns >= 4 ? 6 : 2, down = rows >= 2 ? 2 : 1;
    apps = LoadDockPins();
    // What only means something on the dock itself.
    std::erase_if(apps, [](const Pin& pin) { return PlaceOf(pin) == Place::Group || PlaceOf(pin) == Place::Divider; });
    if (apps.size() > size_t(across * down)) apps.resize(size_t(across * down));
    if (apps.empty()) {
        Label(context, loc::T(L"독에 고정한 앱이 여기에 나옵니다"), 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(12, 0, w - 12, h), scheme.muted, true);
        return;
    }
    float side = rows >= 2 ? 52.f : 44.f, marginX = columns >= 4 ? 18.f : 22.f, marginY = rows >= 2 ? 24.f : 0.f;
    float cellW = (w - marginX * 2) / across, cellH = (h - marginY * 2) / down;
    float dpiX = 96, dpiY = 96;
    context->GetDpi(&dpiX, &dpiY);
    D2D1_MATRIX_3X2_F transform;
    context->GetTransform(&transform);
    int pixels = std::clamp(int(side * transform._11 * dpiX / 96 + .5f), 24, 256);
    for (size_t i = 0; i < apps.size(); ++i) {
        float x = marginX + float(i % across) * cellW + (cellW - side) / 2, y = marginY + float(i / across) * cellH + (cellH - side) / 2;
        D2D1_RECT_F box = D2D1::RectF(x, y, x + side, y + side);
        const Pin& pin = apps[i];
        std::wstring key = pin.Identity() + L"|" + std::to_wstring(pixels);
        auto found = icons.find(key);
        if (found == icons.end()) {
            DrawAppPin(context, pixels, pin, key, found);
        }
        if (found->second) context->DrawBitmap(found->second.Get(), box);
        else glyphs::Draw(context, "apps", scheme.ink, D2D1::Point2F(x + side / 2, y + side / 2), side * .6f);
        spots.push_back(Spot{box, 40 + int(i)});
    }
}

void WidgetTile::DrawPhoto(ID2D1DeviceContext* context, const TileScheme& scheme) {
    // A picture from the Pictures folder, another every ten minutes.
    float w = Width(), h = Height();
    ULONGLONG now = GetTickCount64();
    D2D1_MATRIX_3X2_F transform;
    context->GetTransform(&transform);
    float dpiX = 96, dpiY = 96;
    context->GetDpi(&dpiX, &dpiY);
    float scale = transform._11 * dpiX / 96;
    if (!preview && !photo && (!photoSource || now >= photoDue)) {
        photoSource.Reset();
        photoDue = now + 600000;
        std::vector<std::wstring> files;
        std::wstring pictures = shell::KnownFolder(FOLDERID_Pictures);
        if (!pictures.empty()) CollectPictures(pictures, 2, files);
        if (!files.empty()) {
            size_t pick = size_t(now / 997 + size_t(Width())) % files.size();
            for (int attempt = 0; attempt < 5 && !photoSource; ++attempt)
                photoSource = Scaled(files[(pick + attempt) % files.size()], UINT(w * scale + .5f), UINT(h * scale + .5f));
        }
    }
    if (!photo && photoSource) context->CreateBitmapFromWicBitmap(photoSource.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(photo.Put()));
    if (photo) {
        draw::Cover(context, photo.Get(), D2D1::RectF(0, 0, w, h), 28);
        return;
    }
    glyphs::Draw(context, "photo", scheme.ink, D2D1::Point2F(w / 2, h / 2 - 14), 40);
    Label(context, loc::T(preview ? L"사진 폴더의 사진" : L"사진 폴더가 비어 있습니다"), 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(8, h / 2 + 18, w - 8, h / 2 + 44), scheme.muted, false);
}

// Everything made on the widget's render target goes with it (the photo is scaled again from its decoded copy).
void WidgetTile::DropDrawing() {
    cover.Reset();
    coverVersion = ~0u;
    icons.clear();
    photo.Reset();
}

}  // namespace otb
