#include "launcher/GroupPanel.h"

#include <algorithm>

#include "dock/Dock.h"
#include "shell/AppGroups.h"
#include "shell/Icons.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "ui/Material.h"
#include "ui/ScrollView.h"
#include "ui/Style.h"

namespace otb {

namespace {
constexpr float kWide = 316, kPad = 14, kHeader = 56, kRow = 44, kFoot = 96;
constexpr float kTile = 88, kFolderFoot = 54;
constexpr float kMostRows = 6.5f;  // the cut row says that there is more
}

GroupPanel::GroupPanel() : LauncherPanel(L"One TaskBar · app group", 24, Style::Rise) {
    SetOwnedArea([this](POINT at) { return PtInRect(&anchor, at) != 0; });
    name.redraw = [this] {
        if (surface.Visible()) Render();
    };
    name.rename = [this](const std::wstring& id, const std::wstring& typed) {
        if (groups::Rename(id, typed) && renamed) renamed(id);
    };
}

void GroupPanel::Show(const std::wstring& id, const RECT& button, bool naming) {
    if (Visible() && group == id && !naming) return Close();
    if (surface.Visible()) HideNow();
    group = id;
    folderMode = groups::IsFolder(id);
    editing = folderMode && naming;
    anchor = button;
    scroll = 0;
    name.Show(id, groups::Of(id).name);
    Open();
    if (naming) {
        name.Edit(surface.Handle());
        Render();
    }
}

D2D1_SIZE_F GroupPanel::Preferred() {
    if (folderMode) {
        const int count = int(groups::Of(group).apps.size());
        const float tall = editing ? kRow * std::clamp(count, 1, 6) : kTile * std::clamp((count + 2) / 3, 1, 3);
        return D2D1::SizeF(kWide, kHeader + tall + kFolderFoot);
    }
    return D2D1::SizeF(kWide, kHeader + kRow * std::clamp(float(groups::Of(group).apps.size()), 1.f, kMostRows) + kFoot);
}

D2D1_POINT_2F GroupPanel::Position(float w, float h, float, float, const D2D1_RECT_F& work) {
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(PlacementMonitor(), &info);
    const float scale = surface.Scale();
    const float x = (float(anchor.left + anchor.right) / 2 - float(info.rcMonitor.left)) / scale, y = (float(anchor.top + anchor.bottom) / 2 - float(info.rcMonitor.top)) / scale;
    const float left = std::clamp(x - w / 2, work.left, std::max(work.left, work.right - w)), top = std::clamp(y - h / 2, work.top, std::max(work.top, work.bottom - h));
    if (style::dockEdge == 0) return D2D1::Point2F(work.left, top);
    if (style::dockEdge == 2) return D2D1::Point2F(work.right - w, top);
    return D2D1::Point2F(left, style::dockEdge == 1 ? work.top : work.bottom - h);
}

void GroupPanel::DrawApp(ID2D1DeviceContext* context, size_t index, float top) {
    const groups::App& app = groups::Of(group).apps[index];
    const float middle = top + kRow / 2;
    const D2D1_RECT_F icon = D2D1::RectF(kPad + 6, middle - 14, kPad + 34, middle + 14);
    if (auto* picture = Icons::Get(context, DockIconSource(app.pin), int(28 * surface.Scale() + .5f), DockIconIdentity(app.pin), true, surface.Handle()))
        context->DrawBitmap(picture, icon, 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    const bool open = running && !app.program.empty() && running(app.program);
    const std::wstring now = open ? loc::Say(L"실행 중", L"Running", L"実行中", L"正在运行") : L"";
    const float right = width - kPad - 36, state = now.empty() ? 0 : draw::TextWidth(now, 11.5f, DWRITE_FONT_WEIGHT_NORMAL) + 4;
    draw::VerbatimLabel(context, app.pin.name, 13.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(icon.right + 10, top, right - state - 6, top + kRow), material::Text());
    if (!now.empty()) draw::VerbatimLabel(context, now, 11.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Trailing, D2D1::RectF(right - state, top, right, top + kRow), material::Muted());
    const D2D1_RECT_F out = D2D1::RectF(width - kPad - 30, middle - 15, width - kPad, middle + 15);
    Press(context, kTakeOut + int(index), out, [&] { glyphs::Draw(context, "close", material::Muted(), D2D1::Point2F((out.left + out.right) / 2, middle), 12); }, 15);
}

void GroupPanel::Pill(ID2D1DeviceContext* context, int id, const D2D1_RECT_F& box, const wchar_t* words) {
    Press(context, id, box, [&] {
        material::Card(context, box, (box.bottom - box.top) / 2);
        draw::VerbatimLabel(context, words, 12.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(box.left + 8, box.top, box.right - 8, box.bottom), material::Text());
    }, (box.bottom - box.top) / 2);
}

void GroupPanel::DrawFolder(ID2D1DeviceContext* context) {
    const auto& apps = groups::Of(group).apps;
    const float bottom = height - kFolderFoot;
    const float tall = editing ? kRow * apps.size() : kTile * ((apps.size() + 2) / 3);
    const float limit = std::max(0.f, tall - (bottom - kHeader));
    scroll = std::clamp(scroll, 0.f, limit);
    const auto before = SpotCount();
    const auto list = D2D1::RectF(0, kHeader, width, bottom);
    context->PushAxisAlignedClip(list, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    for (size_t i = 0; i < apps.size(); ++i) {
        const float top = kHeader + (editing ? i * kRow : (i / 3) * kTile) - scroll;
        if (top >= bottom || top + (editing ? kRow : kTile) <= kHeader) continue;
        if (editing) {
            DrawApp(context, i, top);
            continue;
        }
        const auto& pin = apps[i].pin;
        const float cell = (width - 2 * kPad) / 3;
        const float left = kPad + cell * (i % 3), cx = left + cell / 2;
        const auto box = D2D1::RectF(left, top, left + cell, top + kTile);
        Press(context, kLaunch + int(i), box, [&] {
            if (auto* icon = Icons::Get(context, DockIconSource(pin), int(44 * surface.Scale() + .5f), DockIconIdentity(pin), true, surface.Handle())) {
                context->DrawBitmap(icon, D2D1::RectF(cx - 22, top + 8, cx + 22, top + 52), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            } else {
                glyphs::Draw(context, "apps", material::Muted(), D2D1::Point2F(cx, top + 30), 32);
            }
            draw::VerbatimLabel(context, pin.name, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Center,
                D2D1::RectF(left + 3, top + 54, left + cell - 3, top + 78), material::Text());
        }, 16);
    }
    context->PopAxisAlignedClip();
    ClipSpots(before, list);
    if (limit > 0) {
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(material::Muted(), brush.Put());
        const float visible = bottom - kHeader, thumb = visible * visible / tall;
        const float y = kHeader + (visible - thumb) * scroll / limit;
        if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(width - 8, y, width - 5, y + thumb), 1.5f, 1.5f), brush.Get());
    }
    Pill(context, kDone, D2D1::RectF(kPad, bottom + 6, width - kPad, bottom + 40),
        editing ? loc::Say(L"완료", L"Done", L"完了", L"完成") : loc::Say(L"앱 폴더 편집", L"Edit app folder", L"アプリフォルダーを編集", L"编辑应用文件夹"));
}

void GroupPanel::Content(ID2D1DeviceContext* context) {
    const auto& apps = groups::Of(group).apps;
    const D2D1_RECT_F title = D2D1::RectF(kPad, 14, width - kPad - 34, 42);
    name.Draw(context, title);
    Spot(kName, D2D1::RectF(kPad, 10, width - kPad, 46));
    glyphs::Draw(context, "edit", material::Muted(), D2D1::Point2F(width - kPad - 16, 28), 15);
    if (folderMode) return DrawFolder(context);
    const float bottom = height - kFoot, tall = kRow * float(apps.size());
    scroll = std::clamp(scroll, 0.f, std::max(0.f, tall - (bottom - kHeader)));
    const size_t before = SpotCount();
    const D2D1_RECT_F list = D2D1::RectF(0, kHeader, width, bottom);
    context->PushAxisAlignedClip(list, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    for (size_t i = 0; i < apps.size(); ++i) {
        const float top = kHeader + float(i) * kRow - scroll;
        if (top + kRow > kHeader && top < bottom) DrawApp(context, i, top);
    }
    context->PopAxisAlignedClip();
    ClipSpots(before, list);
    const float half = (width - kPad * 2 - 8) / 2, first = bottom + 8;
    Pill(context, kOpen, D2D1::RectF(kPad, first, kPad + half, first + 34), loc::Say(L"모두 열기", L"Open all", L"すべて開く", L"全部打开"));
    Pill(context, kCloseAll, D2D1::RectF(kPad + half + 8, first, width - kPad, first + 34), loc::Say(L"모두 닫기", L"Close all", L"すべて閉じる", L"全部关闭"));
    Pill(context, kAnew, D2D1::RectF(kPad, first + 41, width - kPad, first + 75),
         loc::Say(L"지금 열린 앱과 창 자리로 바꾸기", L"Replace with the apps open now", L"今開いているアプリに置き換える", L"替换为当前打开的应用"));
}

std::wstring GroupPanel::SpotName(int id) const {
    if (folderMode && id == kName) return groups::Of(group).name;
    if (folderMode && id == kDone) return editing ? loc::Say(L"완료", L"Done", L"完了", L"完成") : loc::Say(L"앱 폴더 편집", L"Edit app folder", L"アプリフォルダーを編集", L"编辑应用文件夹");
    if (folderMode && id >= kLaunch && size_t(id - kLaunch) < groups::Of(group).apps.size()) return groups::Of(group).apps[id - kLaunch].pin.name;
    if (id == kName) return loc::Say(L"묶음 이름 ", L"Group name ", L"グループ名 ", L"组名称 ") + groups::Of(group).name;
    const auto& apps = groups::Of(group).apps;
    if (id >= kTakeOut && size_t(id - kTakeOut) < apps.size()) return apps[size_t(id - kTakeOut)].pin.name + loc::Say(L" 빼기", L", take out", L"を外す", L"，移出");
    return {};
}

void GroupPanel::Pressed(int id) {
    const std::wstring mine = group;
    if (id == kName) {
        name.Edit(surface.Handle());
        return Render();
    }
    name.Commit(surface.Handle());
    if (folderMode && id == kDone) {
        editing = !editing;
        scroll = 0;
        ResetPresses();
        Replace();
        return;
    }
    if (folderMode && !editing && id >= kLaunch && size_t(id - kLaunch) < groups::Of(mine).apps.size()) {
        const auto pin = groups::Of(mine).apps[id - kLaunch].pin;
        Close();
        if (launch) launch(pin);
        return;
    }
    if (folderMode && (!editing || id < kTakeOut || id >= kLaunch)) return;
    if (id == kOpen) {
        Close();
        if (open) open(mine);
    } else if (id == kCloseAll) {
        Close();
        if (closeAll) closeAll(mine);
    } else if (id == kAnew) {
        if (keepAnew) keepAnew(mine);
        if (Visible()) Replace();
    } else if (id >= kTakeOut && size_t(id - kTakeOut) < groups::Of(mine).apps.size()) {
        if (takeOut) takeOut(mine, size_t(id - kTakeOut));
        if (groups::Of(mine).apps.empty()) return Close();
        ResetPresses();
        Replace();
    }
}

void GroupPanel::Leaving() { name.Commit(surface.Handle()); }

void GroupPanel::Wheel(int delta) {
    scroll -= float(delta) / 120 * (folderMode && !editing ? kTile : kRow);
    Render();
}

bool GroupPanel::Extra(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (message == Icons::kReady) {
        if (Visible()) RenderSoon();
        return true;
    }
    return name.Message(surface.Handle(), message, w, l, result);
}

}  // namespace otb
