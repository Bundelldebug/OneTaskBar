#pragma once
#include <memory>
#include "launcher/FluidUnfold.h"

namespace otb {
// A transient visual lease. A retiring source invalidates callbacks already held by a popup.
class ActivityOrigin {
public:
    explicit ActivityOrigin(std::function<void(float)> change);
    ~ActivityOrigin();
    Bud From(const RECT& source, Bud::Attachment attachment = Bud::Attachment::Automatic);
    bool Active() const;
private:
    struct State;
    std::shared_ptr<State> state;
};
}  // namespace otb
