// Dock: several apps behind one button, started together.
#include <algorithm>
#include <cwctype>

#include "core/Log.h"
#include "core/RustFeatures.h"
#include "dock/Dock.h"
#include "launcher/GroupPanel.h"
#include "shell/AppGroups.h"
#include "shell/DataStore.h"
#include "shell/Icons.h"
#include "ui/DockLook.h"
#include "ui/GlassMenu.h"
#include "ui/Loc.h"

namespace otb {

std::vector<groups::App> Dock::OpenApps() const {
    std::vector<groups::App> open;
    for (const auto& item : all) {
        if (item.windows.empty() || PlaceOf(item.pin) != Place::None) continue;
        groups::App app{item.pin, rust::Take(otb_window_program(item.windows.front()))};
        // Another program's window that cannot be asked has no place that could be kept.
        if (app.program.empty()) app.program = ProgramOf(item);
        if (app.pin.name.empty()) app.pin.name = app.program;
        open.push_back(std::move(app));
    }
    return open;
}

RECT Dock::ButtonOf(const std::wstring& key) const {
    for (size_t i = 0; i < items.size(); ++i)
        if (items[i].pin.key == key) return AppColumn(ItemX(i), ItemWidth(i));
    return MoreKey();
}

void Dock::NewGroup() {
    const std::wstring id = groups::Save(L"", OpenApps());
    if (id.empty()) return;
    KeepGroup(id);
    ShowGroup(id, true);
}

// Among the pins, at its place or (new) after them.
void Dock::KeepGroup(const std::wstring& id) {
    const Pin pin = groups::PinOf(id);
    std::vector<std::wstring> order;
    for (const auto& item : all)
        if (item.pinned) order.push_back(item.pin.key);
    const bool known = std::find(order.begin(), order.end(), pin.key) != order.end();
    if (!data::SetDockPinned({pin.key, pin.name, L"", pin.target, L""}, true)) return;
    if (!known) {
        // Its place is written down, so that a new name leaves it there.
        order.push_back(pin.key);
        auto before = order;
        std::rotate(before.begin(), before.end() - 1, before.end());
        data::SetDockOrder(before, order);
        ReloadDockOrder();
    }
    ReloadPins();
}

void Dock::DropGroup(const std::wstring& id) {
    const Pin pin = groups::PinOf(id);
    if (data::SetDockPinned({pin.key, pin.name, L"", pin.target, L""}, false)) ReloadPins();
}

void Dock::ShowGroup(const std::wstring& id, bool naming) {
    if (!group) {
        group.reset(new GroupPanel());
        group->renamed = [this](const std::wstring& id) { KeepGroup(id); };
        group->open = [](const std::wstring& id) { groups::Open(id); };
        group->closeAll = [this](const std::wstring& id) { CloseGroup(id); };
        group->keepAnew = [this](const std::wstring& id) {
            if (const auto open = OpenApps(); !open.empty()) groups::Save(id, open);
            DrawApps();
        };
        group->takeOut = [this](const std::wstring& id, size_t app) {
            const bool last = groups::Of(id).apps.size() == 1;
            groups::TakeOut(id, app);
            if (last) DropGroup(id);
            else DrawApps();
        };
        group->running = [this](const std::wstring& program) { return !GroupWindows(program).empty(); };
    }
    previews.Close();
    HideTip();
    group->Show(id, ButtonOf(groups::PinOf(id).key), naming);
}

std::vector<HWND> Dock::GroupWindows(const std::wstring& program) const {
    for (const auto& item : all)
        if (!item.windows.empty() && ProgramOf(item) == program) return item.windows;
    return {};
}

void Dock::CloseGroup(const std::wstring& id) {
    for (const auto& app : groups::Of(id).apps)
        for (HWND window : GroupWindows(app.program)) PostMessageW(window, WM_CLOSE, 0, 0);
}

void Dock::GroupMenu(const Item& item) {
    const std::wstring id = item.pin.target;
    std::vector<GlassMenuItem> entries = {{1, loc::Say(L"모두 열기", L"Open all", L"すべて開く", L"全部打开"), "window"},
                                          {2, loc::Say(L"모두 닫기", L"Close all", L"すべて閉じる", L"全部关闭"), "close"},
                                          {3, loc::Say(L"묶음 편집", L"Edit group", L"グループを編集", L"编辑应用组"), "edit"}};
    if (data::Writable()) {
        entries.push_back({});
        entries.push_back({4, L"작업표시줄에서 빼기", "close"});
    }
    POINT at;
    input::PointerPosition(&at);
    menuOpen = true;
    const int choice = glass_menu::Run(entries, at);
    menuOpen = false;
    if (choice == 1) {
        groups::Open(id);
    } else if (choice == 2) {
        CloseGroup(id);
    } else if (choice == 3) {
        ShowGroup(id, false);
    } else if (choice == 4) {
        DropGroup(id);
        groups::Remove(id);
    }
}

// Up to four of its apps, two by two on one plate.
void Dock::DrawGroupIcon(ID2D1DeviceContext* context, const Item& item, const D2D1_RECT_F& box, float fade) const {
    const auto& apps_ = groups::Of(item.pin.target).apps;
    const float side = box.right - box.left, inset = side * .13f, gap = side * .06f, small = (side - inset * 2 - gap) / 2;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(dock_look::Ink(darkInk[1] ? 1.f : 0.f, .2f * fade), brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(box, side * .28f, side * .28f), brush.Get());
    const size_t count = std::min<size_t>(4, apps_.size());
    const int pixels = int(small * apps.Scale() * 1.08f + .5f);
    for (size_t i = 0; i < count; ++i) {
        float x = box.left + inset + float(i % 2) * (small + gap), y = box.top + inset + float(i / 2) * (small + gap);
        // One or two stand in the middle.
        if (count <= 2) y = (box.top + box.bottom - small) / 2;
        if (count == 1) x = (box.left + box.right - small) / 2;
        const Pin& pin = apps_[i].pin;
        if (auto* icon = Icons::Get(context, DockIconSource(pin), pixels, DockIconIdentity(pin), true, apps.Handle()))
            context->DrawBitmap(icon, D2D1::RectF(x, y, x + small, y + small), fade, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    }
}

}  // namespace otb
