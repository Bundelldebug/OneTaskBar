#pragma once
#include <windows.h>

#include <functional>
#include <memory>
#include <utility>

// Work that must not hold up the interface thread and that nobody waits for.
namespace otb::background {

void Start(const char* name, std::function<void()> work);

// Runs `work` once on a thread of its own. An exception in it is logged under `name` and ends only that piece of work.
// The work sets up COM itself when it needs it.
template <class Work>
void Run(const char* name, Work&& work) {
    auto held = std::make_shared<std::decay_t<Work>>(std::forward<Work>(work));
    Start(name, [held] { (*held)(); });
}

// Waits that long, or less: false as soon as the app is closing.
bool Pause(DWORD milliseconds);
// At the end of the app: waits for what still runs, `milliseconds` at most.
void Finish(DWORD milliseconds);
// Two failing pieces of work and one waiting one, then Finish.
bool SelfTest();

}  // namespace otb::background
