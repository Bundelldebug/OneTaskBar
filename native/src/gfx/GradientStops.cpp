#include "gfx/GradientStops.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace otb {
namespace {
struct Kept {
    std::vector<D2D1_GRADIENT_STOP> stops;
    Com<ID2D1GradientStopCollection> collection;
};
// The most that stay on the graphics card (a few KiB each). Colours that change with every frame pass through; the ones
// asked for longest ago go first, so those that stay the same are kept.
constexpr size_t kMost = 64;
std::vector<Kept> kept;          // the one used last at the end
ID2D1Device* keptDevice = nullptr;  // only compared: another device starts anew
DWORD keptThread = 0;            // the thread that draws the windows; any other makes its own
unsigned made = 0;
}  // namespace

Com<ID2D1GradientStopCollection> gradient::Stops(ID2D1DeviceContext* context, const D2D1_GRADIENT_STOP* stops, UINT32 count) {
    Com<ID2D1GradientStopCollection> collection;
    const DWORD thread = GetCurrentThreadId();
    if (!keptThread) keptThread = thread;
    if (thread != keptThread) {
        context->CreateGradientStopCollection(stops, count, collection.Put());
        return collection;
    }
    Com<ID2D1Device> device;
    context->GetDevice(device.Put());
    if (device.Get() != keptDevice) {
        kept.clear();
        keptDevice = device.Get();
    }
    for (size_t i = kept.size(); i-- > 0;)
        if (kept[i].stops.size() == count && !std::memcmp(kept[i].stops.data(), stops, count * sizeof(*stops))) {
            std::rotate(kept.begin() + ptrdiff_t(i), kept.begin() + ptrdiff_t(i) + 1, kept.end());
            return kept.back().collection;
        }
    if (FAILED(context->CreateGradientStopCollection(stops, count, collection.Put()))) return {};
    ++made;
    if (kept.size() >= kMost) kept.erase(kept.begin());
    kept.push_back({{stops, stops + count}, collection});
    return collection;
}

void gradient::Release() {
    kept.clear();
    keptDevice = nullptr;
}

unsigned gradient::Made() { return made; }

}  // namespace otb
