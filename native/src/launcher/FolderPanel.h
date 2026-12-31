#pragma once
#include <future>
#include <memory>
#include <string>
#include <vector>

#include "launcher/LauncherPanel.h"
#include "ui/Motion.h"
#include "ui/ScrollView.h"

namespace otb {

// What is in a folder kept on the dock, over its button: icons with names in a grid, folders opened in place, newest or
// by name. A press opens a file, dragging one takes it along, a right click has the usual few things. The keyboard walks
// it: arrows, Enter, Backspace for the folder above, letters for a name.
class FolderPanel : public LauncherPanel {
public:
    FolderPanel();
    ~FolderPanel() override;
    // Opens over `button` (screen pixels), or closes when it shows this folder already.
    void Toggle(const std::wstring& folder, const RECT& button);

private:
    friend class Dock;
    const RECT* FolderOrigin() const override { return &anchor; }
    enum Hot : int { kUp = 1, kOrder, kExplorer, kItems = 100 };
    static constexpr UINT kRead = WM_APP + 233;
    struct Entry {
        std::wstring name;
        bool folder = false;
    };
    void Load() override;
    D2D1_SIZE_F Preferred() override;
    D2D1_POINT_2F Position(float width, float height, float screenWidth, float screenHeight, const D2D1_RECT_F& work) override;
    void Content(ID2D1DeviceContext* context) override;
    void DrawHeader(ID2D1DeviceContext* context);
    void DrawEntry(ID2D1DeviceContext* context, size_t index, const D2D1_RECT_F& cell);
    void Pressed(int id) override;
    void Context(int id) override;
    void Wheel(int delta) override;
    bool Back() override;
    bool Extra(UINT message, WPARAM w, LPARAM l, LRESULT& result) override;
    bool Pointer(UINT message, float x, float y) override;
    // Reads `path` aside; what is quick to read is there before the panel is drawn.
    void Read();
    void Taken(const std::vector<std::wstring>& texts);
    void Go(const std::wstring& folder);
    void ScrollTo(float target);
    void Choose(int index);
    bool Key(WPARAM key);
    void Find(wchar_t letter);
    std::wstring PathOf(size_t index) const;

    std::wstring root, path;
    RECT anchor{};
    std::vector<Entry> entries;
    bool gone = false, reading = false, newest = false;
    std::shared_ptr<std::promise<std::vector<std::wstring>>> work;
    std::future<std::vector<std::wstring>> found;
    unsigned turn = 0;  // which reading is waited for
    Tween offset;
    float scrollTarget = 0, scrollMax = 0;
    ScrollView viewer;
    int chosen = -1, held = -1;
    D2D1_POINT_2F heldAt{};
    std::wstring typed;
    ULONGLONG typedAt = 0;
};

}  // namespace otb
