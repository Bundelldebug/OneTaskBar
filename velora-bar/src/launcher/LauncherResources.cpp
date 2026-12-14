#include "launcher/LauncherPanel.h"
#include "gfx/Graphics.h"
#include "shell/IconLoader.h"

namespace otb {

void LauncherPanel::DeferDrawingRetirement() {
    icon_loader::Forget(surface.Handle());
    KillTimer(surface.Handle(), kArtworkTimer);
    artworkPending = false;
    // Rapid switches/reversals keep their pixels. An idle hidden panel keeps only reusable model/artwork state.
    SetTimer(surface.Handle(), kDrawingTimer, 4000, nullptr);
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
