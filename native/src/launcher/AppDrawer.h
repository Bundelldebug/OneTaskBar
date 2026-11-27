#pragma once
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "launcher/LauncherField.h"
#include "launcher/LauncherPanel.h"
#include "shell/StartData.h"

namespace otb {

// The native all-apps screen (the C# DrawerWindow, non-Dex): a 720 x 680 glass panel with the "앱" title and a close
// pill, the apps and folders of the C# app screen in six columns (scrolled with the wheel), the search field and the
// app count below.
class AppDrawer : public LauncherPanel {
public:
    AppDrawer();
    ~AppDrawer() override;
    void SetSearch(std::function<void(const std::wstring&)> action) { search = std::move(action); }
    // Decodes the icons it will show on a background thread, so the first open does not wait for them.
    void Warm();

private:
    enum Hot : int {
        kSearch = 1,
        kClose = 2,
        kFolderBack = 3,
        kTiles = 100,
    };

    void Load() override;
    D2D1_SIZE_F Preferred() override { return D2D1::SizeF(720, 680); }
    void Content(ID2D1DeviceContext* context) override;
    void Pressed(int id) override;
    bool Plain(int id) const override { return id == kSearch; }
    bool Back() override;
    void Wheel(int delta) override;
    bool Extra(UINT message, WPARAM w, LPARAM l, LRESULT& result) override {
        return searchField.Message(surface.Handle(), message, w, l, result);
    }

    void DrawTile(ID2D1DeviceContext* context, const StartTile& tile, const D2D1_RECT_F& cell);
    const std::vector<StartTile>& Current() const;
    const std::wstring& NameOf(const StartTile& tile) const;
    int LeafCount() const;
    void ScrollTo(float target);

    std::vector<StartTile> tiles;
    std::map<std::wstring, std::wstring> names;
    std::wstring openFolder;
    std::function<void(const std::wstring&)> search;
    LauncherField searchField;
    // SmoothScrollViewer: the offset eases to its target over 135 ms; notches add up while it moves.
    Tween offset;
    float scrollTarget = 0, scrollMax = 0;
};

}  // namespace otb
