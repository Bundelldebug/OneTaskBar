#include "ui/NowPlayingFace.h"
#include "launcher/NowBar.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "gfx/Graphics.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Style.h"

namespace otb {
void NowBar::RetireReference() {
    for (auto& brush : waveBrushes) brush.Reset();
    referenceDevice.Reset();
    bodyClip.Reset();
    reelShows = false;
    reel.Close();
}

void NowBar::DrawReference(ID2D1DeviceContext* context, const D2D1_RECT_F& shape, D2D1_COLOR_F ink) {
    DrawReferenceWave(context, shape);
    const int keys[]{kCapsule,kPrevious,kPlay,kNext};
    now_playing::Face(context,shape,ink,player.Cover(),media,capsuleTitle,[&](D2D1_RECT_F area,int key){
        if(!expanded)spots.push_back({area,keys[key]});
    });
}

void NowBar::DrawReferenceWave(ID2D1DeviceContext* context, const D2D1_RECT_F& shape) {
    // The ribbon settles into the floor as playback pauses; draw it behind the evenly inset circular cover.
    if (waveAmount <= 0 || reelShows) return;
    Com<ID2D1Device> device;
    context->GetDevice(device.Put());
    auto identity = device.As<IUnknown>();
    if (identity.Get() != referenceDevice.Get()) {
        RetireReference();
        referenceDevice = std::move(identity);
    }
    now_playing::Wave(context,shape,waveTone,waveAmount,activityTime,waveBrushes);
}
}  // namespace otb
