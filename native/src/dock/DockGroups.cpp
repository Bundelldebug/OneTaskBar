// Dock: several apps behind one button, started together.
#include <algorithm>
#include <cwctype>

#include "core/Log.h"
#include "gfx/Colours.h"
#include "core/RustFeatures.h"
#include "dock/Dock.h"
#include "launcher/FolderIcon.h"
#include "launcher/GroupPanel.h"
#include "shell/AppGroups.h"
#include "shell/DataStore.h"
#include "shell/Icons.h"
#include "ui/DockLook.h"
#include "ui/GlassMenu.h"
#include "ui/Loc.h"
#include "ui/Style.h"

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
bool Dock::PinTileAt(const StartTile& tile, POINT at) {
    if (!data::Writable()) return false;
    for (auto* bar : tileDocks) {
        RECT bounds{};
        if (!bar->apps.Visible() || !GetWindowRect(bar->apps.Handle(), &bounds) || !PtInRect(&bounds, at)) continue;
        std::vector<std::wstring> before, after;
        size_t gap = 0;
        for (const auto& item : bar->items) {
            if (!item.pinned || item.further) continue;
            const auto box = bar->IconOnScreen(item);
            if (style::DockVertical() ? at.y > (box.top + box.bottom) / 2 : at.x > (box.left + box.right) / 2) ++gap;
        }
        const auto folder = tile.Folder() ? groups::ImportFolder(tile) : std::wstring{};
        if (tile.Folder() && folder.empty()) {
            MessageBeep(MB_ICONWARNING);
            return true;
        }
        Pin pin = tile.Folder() ? groups::PinOf(folder) : Pin{tile.key, tile.name, tile.appId, tile.target, tile.executable};
        for (const auto& item : bar->all) {
            if (!item.pinned || item.further) continue;
            before.push_back(item.pin.key);
            if (_wcsicmp(item.pin.key.c_str(), pin.key.c_str())) after.push_back(item.pin.key);
            else if (before.size() <= gap) --gap;
        }
        const bool added = before.size() == after.size();
        if (added) {
            if (!data::SetDockPinned({pin.key, pin.name, pin.appId, pin.target, pin.executable}, true)) {
                if (!folder.empty()) groups::Remove(folder);
                return true;
            }
            before.push_back(pin.key);
            std::rotate(before.begin(), before.end() - 1, before.end());
        }
        after.insert(after.begin() + std::min(gap, after.size()), pin.key);
        // A new pin at the very front still has to be written.
        if (added && before == after) std::rotate(before.begin(), before.begin() + 1, before.end());
        data::SetDockOrder(before, after);
        ReloadDockOrder();
        bar->ReloadPins();
        return true;
    }
    return false;
}

bool Dock::KeepGroup(const std::wstring& id) {
    const Pin pin = groups::PinOf(id);
    std::vector<std::wstring> order;
    for (const auto& item : all)
        if (item.pinned) order.push_back(item.pin.key);
    const bool known = std::find(order.begin(), order.end(), pin.key) != order.end();
    if (!data::SetDockPinned({pin.key, pin.name, L"", pin.target, L""}, true)) return false;
    if (!known) {
        // Its place is written down, so that a new name leaves it there.
        order.push_back(pin.key);
        auto before = order;
        std::rotate(before.begin(), before.end() - 1, before.end());
        data::SetDockOrder(before, order);
        ReloadDockOrder();
    }
    ReloadPins();
    return true;
}

// Save the shortcuts before hiding any individual pins. Running windows remain in the running list.
bool Dock::MergeApps(const std::wstring& source, const std::wstring& target) {
    if (!data::Writable() || source == target) return false;
    auto find = [&](const std::wstring& key) {
        return std::find_if(items.begin(), items.end(), [&](const Item& entry) { return entry.pin.key == key; });
    };
    const auto from = find(source), to = find(target);
    if (from == items.end() || to == items.end() || PlaceOf(from->pin) != Place::None) return false;
    const bool create = PlaceOf(to->pin) == Place::None;
    if (!create && (PlaceOf(to->pin) != Place::Group || !groups::IsFolder(to->pin.target))) return false;
    const auto shortcut = [&](const Item& item) {
        Pin p = item.pin;
        if (!item.pinned) {
            data::AppRef app{p.key, p.name, p.appId, p.target, p.executable};
            NameRunningApp(item, app);
            p.name = app.name;
            p.target = app.target;
        }
        return p;
    };
    const auto moving = shortcut(*from);
    const auto id = create ? groups::AddShortcut(L"", shortcut(*to), &moving) : groups::AddShortcut(to->pin.target, moving);
    if (id.empty()) return false;
    if (create) {
        const auto folder = groups::PinOf(id);
        if (!data::SetDockPinned({folder.key, folder.name, L"", folder.target, L""}, true)) {
            groups::Remove(id);
            return false;
        }
        std::vector<std::wstring> before, after;
        for (const auto& item : all) {
            if (!item.pinned || item.further) continue;
            before.push_back(item.pin.key);
            if (item.pin.key == target) after.push_back(folder.key);
            after.push_back(item.pin.key);
        }
        before.push_back(folder.key);
        if (!to->pinned) after.push_back(folder.key);
        if (before == after) std::rotate(before.begin(), before.end() - 1, before.end());
        data::SetDockOrder(before, after);
    }
    const auto hide = [](const Pin& p) {
        if (!data::SetDockPinned({p.key, p.name, p.appId, p.target, p.executable}, false))
            Log("dock", "folder saved, individual pin retained");
    };
    if (create && to->pinned) hide(to->pin);
    if (from->pinned) hide(from->pin);
    return true;
}

void Dock::AddToAppFolder(const std::wstring& id, const Pin& pin) {
    if (!data::Writable()) return;
    const auto made = groups::AddShortcut(id, pin);
    if (made.empty()) return;
    if (id.empty() && !KeepGroup(made)) {
        groups::Remove(made);
        return;
    }
    DrawApps();
    ShowGroup(made, id.empty());
}

void Dock::DropGroup(const std::wstring& id) {
    const Pin pin = groups::PinOf(id);
    if (data::SetDockPinned({pin.key, pin.name, L"", pin.target, L""}, false)) ReloadPins();
}

void Dock::ShowGroup(const std::wstring& id, bool naming) {
    if (!group) {
        group.reset(new GroupPanel());
        group->launch = [](const Pin& app) {
            LaunchApp(app.appId, app.target.empty() ? app.executable : app.target);
        };
        group->renamed = [this](const std::wstring& id) { KeepGroup(id); };
        group->open = [](const std::wstring& id) { groups::Open(id); };
        group->closeAll = [this](const std::wstring& id) { CloseGroup(id); };
        group->keepAnew = [this](const std::wstring& id) {
            if (const auto open = OpenApps(); !open.empty()) groups::Save(id, open);
            DrawApps();
        };
        group->takeOut = [this](const std::wstring& id, size_t app) {
            const bool last = groups::Of(id).apps.size() == 1;
            if (!groups::TakeOut(id, app)) return;
            if (last) DropGroup(id);
            else DrawApps();
        };
        group->running = [this](const std::wstring& program) { return !GroupWindows(program).empty(); };
    }
    previews.Close();
    HideTip();
    const auto pin = groups::PinOf(id);
    const auto found = std::find_if(items.begin(), items.end(), [&](const Item& entry) { return entry.pin.key == pin.key; });
    const auto origin = groups::IsFolder(id) && found != items.end() ? IconOnScreen(*found) : ButtonOf(pin.key);
    group->Show(id, origin, naming);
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
    if (groups::IsFolder(id)) {
        entries.erase(entries.begin() + 1);
        entries.back().text = loc::Say(L"앱 폴더 편집", L"Edit app folder", L"アプリフォルダーを編集", L"编辑应用文件夹");
    }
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
        ShowGroup(id, groups::IsFolder(id));
    } else if (choice == 4) {
        DropGroup(id);
        groups::Remove(id);
    }
}

// The tab stays visible at dock size. App folders show their first four shortcuts.
void Dock::DrawFolderIcon(ID2D1DeviceContext* context, const Item& item, const D2D1_RECT_F& box, float fade) const {
    if (PlaceOf(item.pin) == Place::Group)
        return otb::DrawFolderIcon(context, groups::Of(item.pin.target).preview, box, apps.Scale(), apps.Handle(), fade);
    const float size = box.right - box.left;
    const auto rect = [&](float x, float y, float w, float h) {
        return D2D1::RectF(box.left + x * size, box.top + y * size, box.left + (x + w) * size, box.top + (y + h) * size);
    };
    Com<ID2D1SolidColorBrush> brush;
    if (FAILED(context->CreateSolidColorBrush(D2D1::ColorF(0u, fade), brush.Put()))) return;
    const auto layer = [&](D2D1_RECT_F r, float radius, UINT32 colour) {
        brush->SetColor(D2D1::ColorF(colour, fade));
        context->FillRoundedRectangle(D2D1::RoundedRect(r, size * radius, size * radius), brush.Get());
    };
    const UINT32 back = colour::kFolderBack;
    layer(rect(.02f, .07f, .45f, .37f), .09f, back);
    layer(rect(.02f, .18f, .96f, .73f), .11f, back);
    layer(rect(.085f, .24f, .83f, .24f), .045f, colour::kFolderPaper);
    layer(rect(0, .31f, 1, .63f), .11f, colour::kFolderFront);
    layer(rect(.12f, .42f, .39f, .065f), .03f, colour::kFolderShine);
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
