#pragma once
#include "launcher/LauncherPanel.h"
#include "launcher/ActivityOrigin.h"
#include "ui/MediaCard.h"

namespace otb {

// The player opened from the DeX/topbar chip. Audio metadata comes from its parent's existing watcher.
class MediaDrop : public LauncherPanel {
public:
    MediaDrop();
    std::function<void()> openSound;
    std::function<void(const Bud&)> openOutput;
    bool companion = false;
    float anchorPixels=112;
    void CompanionResumed()override{PaceCompanion();}
    float CompanionAnchorWidth()const override{return companion?anchorPixels/surface.Scale():0;}
    std::function<void()> openFullscreen;
    float anchorRight = 0;
    float anchorCenter = 0;
    MediaSession* source = nullptr;
    void Play(const MediaSession::State& media);
    void Update(const MediaSession::State& media);
    void SetOutput(const std::wstring& name);
    const std::wstring& Output() const { return device; }

private:
    friend struct ReferenceUiChecks;
    Bud OutputOrigin();
    void Leaving() override;
    std::unique_ptr<ActivityOrigin> outputOrigin;
    enum Id : int { kOutput = 1, kShuffle, kPrevious, kPlay, kNext, kSeek, kTheater };
    D2D1_SIZE_F Preferred() override;
    float Density() const override { return !companion && Reference95() ? .75f : 1.f; }
    bool TunedPlate(ID2D1DeviceContext*,const D2D1_RECT_F&,float) const override;
    D2D1_POINT_2F Position(float w, float, float screenWidth, float, const D2D1_RECT_F&) override;
    void Content(ID2D1DeviceContext* context) override;
    void Pressed(int id) override;
    bool Enabled(int id) const override;
    bool Pointer(UINT message, float x, float y) override;
    bool Extra(UINT message, WPARAM w, LPARAM, LRESULT&) override;
    MediaSession::State state;
    std::wstring device;
    void CompanionContent(ID2D1DeviceContext* context);
    Com<ID2D1Bitmap> companionArt;
    Com<IWICBitmapSource> companionArtSource;
    bool companionSeeking = false;
    double companionSeek = 0;
    void PaceCompanion();
    MediaCard player{{kOutput, kShuffle, kPrevious, kPlay, kNext, kSeek}, 7};
};
}  // namespace otb
