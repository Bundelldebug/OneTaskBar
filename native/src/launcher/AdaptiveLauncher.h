#pragma once
#include "launcher/LauncherPanel.h"

namespace otb {
class AdaptiveLauncher : public LauncherPanel {
protected:
    using LauncherPanel::LauncherPanel;
    ~AdaptiveLauncher() override;
    void EndLayout();
    void Refit();
    virtual D2D1_SIZE_F NaturalSize() = 0;

private:
    D2D1_SIZE_F Preferred() override;
    Tween resize;
    D2D1_SIZE_F from{}, to{};
};
}
