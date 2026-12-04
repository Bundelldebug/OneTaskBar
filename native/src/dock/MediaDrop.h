#pragma once
#include "launcher/LauncherPanel.h"
#include "ui/MediaCard.h"

namespace otb {

// The player opened from the DeX/topbar chip. Audio metadata comes from its parent's existing watcher.
class MediaDrop : public LauncherPanel {
public:
    MediaDrop();
    std::function<void()> openSound;
    float anchorRight = 0;
    MediaSession* source = nullptr;
    void Play(const MediaSession::State& media);
    void Update(const MediaSession::State& media);
    void SetOutput(const std::wstring& name);
    const std::wstring& Output() const { return device; }

private:
    enum Id : int { kOutput = 1, kShuffle, kPrevious, kPlay, kNext, kSeek };
    D2D1_SIZE_F Preferred() override;
    float Density() const override { return DexDensity(); }
    D2D1_POINT_2F Position(float w, float, float screenWidth, float, const D2D1_RECT_F&) override;
    void Content(ID2D1DeviceContext* context) override;
    void Pressed(int id) override;
    bool Enabled(int id) const override;
    bool Pointer(UINT message, float x, float y) override;
    bool Extra(UINT message, WPARAM w, LPARAM, LRESULT&) override;
    MediaSession::State state;
    std::wstring device;
    MediaCard player{{kOutput, kShuffle, kPrevious, kPlay, kNext, kSeek}, 7};
};
}  // namespace otb
