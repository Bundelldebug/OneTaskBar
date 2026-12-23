#pragma once
#include "system/TrayIcons.h"

namespace otb::tray_detail {
// The worker reads the DIB directly after GdiFlush. Pixels expire on the next Read or Clear.
class Frame {
public:
    ~Frame();
    Frame() = default;
    Frame(const Frame&) = delete;
    Frame& operator=(const Frame&) = delete;
    bool Read(HWND window);
    bool Prepare(int w, int h);
    uint64_t Hash(const RECT& button) const;
    RECT bounds{};
    int width = 0, height = 0;
    const uint32_t* Pixels() const { return static_cast<const uint32_t*>(bits); }
    void Clear();
private:
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ previous = nullptr;
    void* bits = nullptr;
};
TrayIconImage Extract(const Frame& frame, const RECT& button);
}
