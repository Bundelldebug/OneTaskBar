#pragma once
// the One UI clipboard panel (C# ClipboardHistory / ClipboardWindow). An in-memory history of
// copied text (40 entries, pinned ones kept; nothing is written to disk; content a password manager marks private is
// skipped), opened from the quick settings header. A press on an entry pastes it into the app that was in front.
#include <windows.h>

#include <string>
#include <vector>

#include "launcher/LauncherPanel.h"

namespace otb {

namespace clipboard_history {
struct Entry {
    std::wstring text;
    bool pinned = false;
    ULONGLONG time = 0;  // GetTickCount64 when copied
};
// Starts listening on the UI thread (once).
void Start();
void Stop();
std::vector<Entry> Snapshot();
void Pin(const std::wstring& text);
void Remove(const std::wstring& text);
void ClearUnpinned();
void Paste(const std::wstring& text);
}  // namespace clipboard_history

class ClipboardPanel : public LauncherPanel {
public:
    ClipboardPanel();
    // Opens beside `anchor` (the quick settings window), or closes when open.
    void ToggleBeside(HWND anchor);
    void ToggleFromTopCapsule(const RECT& source,TopBar* bar=nullptr);

private:
    enum Hot : int { kClear = 1, kEntries = 100, kPins = 300, kRemoves = 500 };
    void Load() override;
    D2D1_SIZE_F Preferred() override { return D2D1::SizeF(360, 520); }
    bool Mirrors() const override { return false; }
    D2D1_POINT_2F Position(float width, float height, float screenWidth, float screenHeight, const D2D1_RECT_F& work) override;
    void Content(ID2D1DeviceContext* context) override;
    void Pressed(int id) override;
    void Wheel(int delta) override;

    RECT anchor{};
    std::vector<clipboard_history::Entry> shown;
    float scroll = 0, listHeight = 0, viewHeight = 0;

    void DrawClipboardCards(ID2D1DeviceContext*& context, D2D1_COLOR_F& soft, D2D1_COLOR_F& ink, float& top, float& left,
        float& right);
};

}  // namespace otb
