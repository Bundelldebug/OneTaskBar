#pragma once
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "launcher/FolderName.h"
#include "launcher/LauncherField.h"
#include "ui/Style.h"
#include "launcher/AdaptiveLauncher.h"
#include "launcher/TileDrag.h"
#include "shell/StartData.h"
#include "ui/ScrollView.h"

namespace otb {

// The native all-apps screen (the C# DrawerWindow, non-Dex): a 720 x 680 glass panel with the "앱" title and a close
// pill, the apps and folders of the C# app screen in six columns (scrolled with the wheel), the search field and the
// app count below.
class AppDrawer : public AdaptiveLauncher {
public:
    AppDrawer();
    ~AppDrawer() override;
    void SetSearch(std::function<void(const std::wstring&)> action) { search = std::move(action); }
    // Decodes the icons it will show on a background thread, so the first open does not wait for them.
    void Warm();
    // The screen opened (the installed apps are read again), and apps-layout.json changed under it.
    std::function<void()> opened;
    void AppsChanged();
    void RedrawIfVisible() { if (surface.Visible()) Render(); }
    // --panel-probe: the first folder opened with its name being edited, then the tile menu of the shown tile `index`
    // (modal until the probe cancels it). False when there is no folder.
    bool ProbeFolder(bool edit);
    void ProbeMenu(int index) { Context(kTiles + index); }
    // --panel-probe: a tile held over another, without input.
    void ProbeDrag(size_t from, size_t to, bool combine) { drag.Probe(from, to, combine); }
    void ProbeDragEnd() { drag.Cancel(); }

private:
    enum Hot : int {
        kSearch = 1,
        kClose = 2,
        kFolderBack = 3,
        kHiddenToggle = 4,
        kFolderName = 5,
        kTiles = 100,
    };

    void Load() override;
    D2D1_SIZE_F NaturalSize() override;
    void Content(ID2D1DeviceContext* context) override;
    void DrawReferenceGrid(ID2D1DeviceContext* context);
    bool SolidPlate(D2D1_COLOR_F& color) const override;
    bool OrbTarget(D2D1_RECT_F& box, float& corner) const override {
        box = searchField.drawn;
        corner = (box.bottom - box.top) / 2;
        return true;
    }
    void DrawSharedBar(ID2D1DeviceContext* context, const D2D1_RECT_F& box) override {
        const auto own = searchField.drawn;
        searchField.Draw(context, box, 100, DexReference());
        searchField.drawn = own;
    }
    bool SharedSearchBar(D2D1_RECT_F& box) const override {
        if (searchField.drawn.right > searchField.drawn.left && searchField.drawn.bottom > searchField.drawn.top) {
            box = searchField.drawn;
            return true;
        }
        if (width > 120 && height > 120) {
            float sw = std::max(200.f, std::min(420.f, width - 112.f));
            float top = height - 16.f - 18.f - 8.f - 44.f;
            box = D2D1::RectF((width - sw) * .5f, top, (width + sw) * .5f, top + 44.f);
            return true;
        }
        return false;
    }
    void Pressed(int id) override;
    // DrawerWindow.AppMenu: the app and folder menus (launcher/FolderMenu).
    void Context(int id) override;
    bool Plain(int id) const override { return id == kSearch || id == kFolderName; }
    void Leaving() override {
        EndLayout();
        drag.Cancel();
        CommitName();
    }
    bool Pointer(UINT message, float x, float y) override { return drag.Pointer(message, x, y); }
    bool Back() override;
    void Wheel(int delta) override;
    bool Extra(UINT message, WPARAM w, LPARAM l, LRESULT& result) override;

    // Opens a folder (empty: back to the top) and puts its name in the heading field.
    void OpenFolder(const std::wstring& key);
    void CommitName();
    void EditName();
    // The screen read again after a change; the open folder stays while it still shows apps.
    void ReloadTiles();
    void ResolveNames();

    void DrawTile(ID2D1DeviceContext* context, const StartTile& tile, const D2D1_RECT_F& cell);
    const std::vector<StartTile>& Current() const;
    const std::wstring& NameOf(const StartTile& tile) const;
    int LeafCount() const;
    // DrawerWindow.Visible: hidden apps (settings HiddenApps) drop out of the screen and its folders, unless shown dimmed.
    void Refilter();
    bool IsHidden(const std::wstring& key) const;
    int HiddenPresent() const;
    std::vector<std::wstring> hidden;
    bool showHidden = false;
    std::vector<StartTile> view;
    void ScrollTo(float target);

    std::vector<StartTile> tiles;
    std::map<std::wstring, std::wstring> names;
    std::wstring openFolder;
    std::function<void(const std::wstring&)> search;
    LauncherField searchField;
    FolderName folderName;
    TileDrag drag;
    // SmoothScrollViewer: the offset eases to its target over 135 ms; notches add up while it moves.
    Tween offset;
    ScrollView viewer;
    float scrollTarget = 0, scrollMax = 0;
    friend struct ReferenceUiChecks;

    void DrawAppColumns(ID2D1DeviceContext*& context, float& right, float& bottom, float& top);
    void DrawDrawerHeader(ID2D1DeviceContext*& context, float& right, float& headerTop);
    void HandleDrawerAction(int& id);
    void DrawReferenceCell(ID2D1DeviceContext*& context, auto& list, size_t& index, D2D1_RECT_F& cell, bool& dim);
    void DrawReferenceColumns(ID2D1DeviceContext*& context, D2D1_COLOR_F& soft, float& top, float& right);
    void DrawReferenceFooter(ID2D1DeviceContext* context, float searchTop, const D2D1_COLOR_F& soft);
};

}  // namespace otb
