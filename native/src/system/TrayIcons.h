#pragma once
#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace otb {

// The hidden notification area icons (C# TrayIcons / TrayIconSession): Explorer's overflow is opened through its
// chevron and kept transparent, its buttons are read through UI Automation, their pictures are taken from the
// overflow's own pixels, and a press is handed back to the same button. All of it runs on one worker thread.
struct TrayIconImage {
    int width = 0, height = 0;
    std::vector<uint32_t> pixels;  // premultiplied BGRA
    bool operator==(const TrayIconImage& other) const { return width == other.width && height == other.height && pixels == other.pixels; }
};

struct TrayIconItem {
    std::wstring name, executable;
    TrayIconImage image;
    std::wstring id;
};

// NativeTrayOverflow: Windows' own overflow is opened (or closed when it is already open) and left alone.
void ToggleWindowsTray();

class TraySession {
public:
    // The three messages posted to `notify`: wParam says which (below).
    enum Notice : WPARAM { kOpened = 1, kFailed = 2, kUpdated = 3, kGone = 4 };

    // Notices carry `id` as their lParam.
    TraySession(HWND notify, UINT message, LPARAM id);
    ~TraySession();
    void Open();
    // Reads names and pictures again (kUpdated when they changed, kGone when the overflow has closed).
    void Refresh();
    // A press (or the context menu) on icon `index`; the overflow is then closed, or shown for the menu.
    void Invoke(size_t index, bool context, int times = 1);
    // Closes the overflow unless a menu was left open on it.
    void End();
    std::vector<TrayIconItem> Items() const;

private:
    struct State;
    std::shared_ptr<State> state;
};

}  // namespace otb
