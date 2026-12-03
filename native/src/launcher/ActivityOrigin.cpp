#include "launcher/ActivityOrigin.h"

namespace otb {
struct ActivityOrigin::State {
    std::function<void(float)> change;
    unsigned generation = 0;
    bool active = false;
};
ActivityOrigin::ActivityOrigin(std::function<void(float)> change) : state(std::make_shared<State>()) { state->change = std::move(change); }
ActivityOrigin::~ActivityOrigin() { state->change = nullptr; }
bool ActivityOrigin::Active() const { return state->active; }
Bud ActivityOrigin::From(const RECT& source, Bud::Attachment attachment) {
    const unsigned generation = ++state->generation;
    state->active = true;
    std::weak_ptr<State> weak = state;
    Bud bud;
    bud.source = source;
    bud.attachment = attachment;
    bud.sheet = true;
    bud.take = [weak, generation](float progress) {
        if (auto state = weak.lock(); state && state->active && state->generation == generation && state->change) state->change(progress);
    };
    bud.release = [weak, generation] {
        if (auto state = weak.lock(); state && state->active && state->generation == generation) {
            state->active = false;
            if (state->change) state->change(-1);
        }
    };
    return bud;
}
}  // namespace otb
