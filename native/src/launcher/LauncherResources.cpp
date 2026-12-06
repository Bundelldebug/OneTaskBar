#include "launcher/LauncherPanel.h"
#include "gfx/Graphics.h"

namespace otb {

void LauncherPanel::DeferDrawingRetirement() {
    // Rapid switches/reversals keep their pixels. An idle hidden panel keeps only reusable model/artwork state.
    SetTimer(surface.Handle(), kDrawingTimer, 4000, nullptr);
}

void LauncherPanel::Preheat() {
    // The first drawing of a big panel (all its icons, text and brushes) took 0.3-1.7 s; done once while nothing shows,
    // the real opening then only draws again with those warm. The panel stays hidden and gives its pixels back as usual.
    if (surface.Visible() || closing || fade >= 0)
        return;
    Load();
    Place();
    ResetPresses();
    Render();
    DeferDrawingRetirement();
}

void LauncherPanel::RetireDrawing() {
    KillTimer(surface.Handle(), kDrawingTimer);
    if (surface.Visible())
        return;
    rimStill.Reset();
    surface.ReleaseHiddenDrawing();
    Graphics::Instance().RestSoon();
}

}  // namespace otb
