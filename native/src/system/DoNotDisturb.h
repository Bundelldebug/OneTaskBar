#pragma once
#include <windows.h>

#include <memory>

namespace otb {

// Windows do-not-disturb (the shell's quiet hours settings, as C# DoNotDisturb): whether it is on, and switching it.
// The shell object is used on a worker thread; results are posted to the owner window as kDisturbMessage and Read()
// returns them. Refresh() is asked for while quick settings shows (C# re-reads it every second while it is shown).
class DoNotDisturb {
public:
    static constexpr UINT kDisturbMessage = WM_APP + 73;

    struct State {
        bool available = false, enabled = false;
        // on only by an automatic rule (a full-screen app, a game, a shared screen), not chosen.
        bool automatic = false;
    };

    explicit DoNotDisturb(HWND target);
    ~DoNotDisturb();
    State Read() const;
    void Refresh();
    void Toggle();
    // On or off, whatever it is now. Off leaves alone what an automatic rule holds on.
    void Set(bool on);

    struct Shared;

private:
    std::shared_ptr<Shared> shared;
};

}  // namespace otb
