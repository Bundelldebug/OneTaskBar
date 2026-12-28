#pragma once
#include <functional>
#include <string>

#include "launcher/FolderName.h"
#include "launcher/LauncherPanel.h"

namespace otb {

// An app group of the dock, over its button: its name, which can be typed over, its apps, and what can be done with all
// of them at once.
struct Pin;
class GroupPanel : public LauncherPanel {
public:
    GroupPanel();
    // Opens over `button` (screen pixels); with `naming` the name is ready to be typed.
    void Show(const std::wstring& id, const RECT& button, bool naming);
    std::function<void(const std::wstring& id)> renamed, open, closeAll, keepAnew;
    std::function<void(const std::wstring& id, size_t app)> takeOut;
    std::function<void(const Pin&)> launch;
    std::function<bool(const std::wstring& program)> running;

private:
    friend class Dock;
    enum Hot : int { kName = 1, kOpen, kCloseAll, kAnew, kDone, kTakeOut = 100, kLaunch = 200 };
    D2D1_SIZE_F Preferred() override;
    D2D1_POINT_2F Position(float width, float height, float screenWidth, float screenHeight, const D2D1_RECT_F& work) override;
    void Content(ID2D1DeviceContext* context) override;
    void DrawApp(ID2D1DeviceContext* context, size_t index, float top);
    void Pill(ID2D1DeviceContext* context, int id, const D2D1_RECT_F& box, const wchar_t* words);
    void Pressed(int id) override;
    void Leaving() override;
    void Wheel(int delta) override;
    bool Extra(UINT message, WPARAM w, LPARAM l, LRESULT& result) override;
    std::wstring SpotName(int id) const override;

    const RECT* FolderOrigin() const override { return folderMode ? &anchor : nullptr; }
    void DrawFolder(ID2D1DeviceContext* context);
    bool folderMode = false, editing = false;
    std::wstring group;
    RECT anchor{};
    FolderName name;
    float scroll = 0;
};

}  // namespace otb
