#pragma once
// the One UI clipboard panel (C# ClipboardHistory / ClipboardWindow). An in-memory history of
// copied text and optional images (40 entries, pinned ones kept; nothing is written to disk; content a password manager marks private is
// skipped), opened from the quick settings header. A press on an entry pastes it into the app that was in front.
#include <windows.h>

#include <functional>
#include <memory>
#include "core/RustFeatures.h"
#include <string>
#include <vector>

#include "launcher/LauncherPanel.h"
#include "ui/TextField.h"

namespace otb {

namespace clipboard_history {
struct Entry {
    std::wstring text;
    bool pinned = false;
    ULONGLONG time = 0;  // GetTickCount64 when copied
    std::shared_ptr<ClipImage> image;
    ClipPreview preview{};
    mutable Com<ID2D1Bitmap> thumb;
};
// Starts listening on the UI thread (once).
void Start();
void Stop();
void ShelveShots(bool on);
std::vector<Entry> Snapshot();
void KeepImages(bool on);
void Pin(const Entry& entry);
void Remove(const Entry& entry);
void RecordImage(Entry entry);
void ClearUnpinned();
void Paste(const std::wstring& text);
}  // namespace clipboard_history

class ClipboardPanel : public LauncherPanel {
public:
    ClipboardPanel();
    // Shows a text as a QR code (the search does it).
    std::function<void(const std::wstring&)> showQr;
    // Opens beside `anchor` (the quick settings window), or closes when open.
    void ToggleBeside(HWND anchor);
    void ToggleFromTopCapsule(const RECT& source,TopBar* bar=nullptr);

private:
    friend struct FeatureChecks;
    enum Hot : int { kClear = 1, kEntries = 100, kPins = 300, kRemoves = 500, kLinks = 700 };
    void Load() override;
    D2D1_SIZE_F Preferred() override { return D2D1::SizeF(360, 520); }
    bool Mirrors() const override { return false; }
    D2D1_POINT_2F Position(float width, float height, float screenWidth, float screenHeight, const D2D1_RECT_F& work) override;
    void Content(ID2D1DeviceContext* context) override;
    void Pressed(int id) override;
    bool Pointer(UINT message, float x, float y) override;
    D2D1_POINT_2F dragStart{};
    void Wheel(int delta) override;
    void Context(int id) override;
    bool Back() override;
    void Leaving() override;
    bool Extra(UINT message, WPARAM w, LPARAM l, LRESULT& result) override;
    // The entries the question is in; all of them without one.
    void Filter();
    // The entry the arrow keys are on, scrolled into view.
    void Choose(int index);
    // What Enter pastes: the chosen entry, or the first one found.
    int Aimed() const;
    void DrawFind(ID2D1DeviceContext* context, const D2D1_RECT_F& box, const D2D1_COLOR_F& ink, const D2D1_COLOR_F& soft);

    RECT anchor{};
    std::vector<clipboard_history::Entry> shown;
    TextField find;
    int chosen = -1;
    std::vector<D2D1_POINT_2F> rows;  // each entry's top and bottom in the list
    float scroll = 0, listHeight = 0, viewHeight = 0;

    void DrawClipboardCards(ID2D1DeviceContext*& context, D2D1_COLOR_F& soft, D2D1_COLOR_F& ink, float& top, float& left,
        float& right);
};

}  // namespace otb
