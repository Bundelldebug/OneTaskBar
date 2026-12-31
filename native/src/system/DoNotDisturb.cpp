#include "system/DoNotDisturb.h"

#include <objbase.h>

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

#include "core/Background.h"
#include "core/Com.h"
#include "core/Log.h"

namespace otb {

namespace quiet {

// Shell quiet hours interfaces (from Rafael Rivera's MIT-licensed QuietHours IDL, as the C# app declares them).
const CLSID CLSID_QuietHoursSettings = {0xF53321FA, 0x34F8, 0x4B7F, {0xB9, 0xA3, 0x36, 0x18, 0x77, 0xCB, 0x94, 0xCF}};
const IID IID_QuietHoursSettings = {0x6BFF4732, 0x81EC, 0x4FFB, {0xAE, 0x67, 0xB6, 0xC1, 0xBC, 0x29, 0x63, 0x1F}};

struct IQuietMomentsManager : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetAll(UINT* count, void** modes) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMoment(UINT id, void** moment) = 0;
    virtual HRESULT STDMETHODCALLTYPE TurnOffCurrent() = 0;
};
struct IQuietHoursSettings : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetSelected(LPWSTR* profile) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetSelected(LPCWSTR profile) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProfile(LPCWSTR profile, void** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetAllProfileData(UINT* count, void* data) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDisplayName(LPCWSTR profile, LPWSTR* name) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMoments(IQuietMomentsManager** manager) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetOff(LPWSTR* profile) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMomentProfile(LPWSTR* profile) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetMomentProfile(LPCWSTR profile) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetActive(LPWSTR* profile) = 0;
};

}  // namespace quiet

using namespace quiet;

struct DoNotDisturb::Shared {
    HWND target;
    mutable std::mutex gate;
    State state;
    bool alive = true;
    std::atomic<bool> busy{false}, wantToggle{false};
    std::atomic<int> asked{-1};  // what the wanted toggle is to end as: 0 off, 1 on, -1 the other way round
    std::wstring enabledProfile = L"Microsoft.QuietHoursProfile.PriorityOnly";

    void Post() {
        if (alive) PostMessageW(target, kDisturbMessage, 0, 0);
    }
};

namespace {

std::wstring Take(LPWSTR text) {
    std::wstring value = text ? text : L"";
    CoTaskMemFree(text);
    return value;
}

bool EndsWith(const std::wstring& text, const std::wstring& tail) {
    return text.size() >= tail.size() && _wcsicmp(text.c_str() + text.size() - tail.size(), tail.c_str()) == 0;
}

// C# DoNotDisturb.Read: on unless the active profile is the "off" one (or an unrestricted one).
bool ReadState(IQuietHoursSettings* settings, std::wstring& active, std::wstring& off, bool& enabled, bool* automatic = nullptr) {
    LPWSTR raw = nullptr;
    if (FAILED(settings->GetOff(&raw))) return false;
    off = Take(raw);
    raw = nullptr;
    if (FAILED(settings->GetActive(&raw))) return false;
    active = Take(raw);
    if (active.empty() || off.empty()) return false;
    enabled = !(_wcsicmp(active.c_str(), off.c_str()) == 0 || EndsWith(active, L".Unrestricted"));
    if (automatic) {
        // What the user picked: when that is "off" while it is on, a rule (full screen, game...) is holding it.
        LPWSTR picked = nullptr;
        std::wstring selected = SUCCEEDED(settings->GetSelected(&picked)) ? Take(picked) : std::wstring();
        *automatic = enabled && !selected.empty() && (_wcsicmp(selected.c_str(), off.c_str()) == 0 || EndsWith(selected, L".Unrestricted"));
    }
    return true;
}

static void UpdateQuietState(auto& shared, bool& toggle, auto& next) {
    Com<IQuietHoursSettings> settings;
    if (SUCCEEDED(CoCreateInstance(CLSID_QuietHoursSettings, nullptr, CLSCTX_LOCAL_SERVER | CLSCTX_INPROC_SERVER, IID_QuietHoursSettings, settings.PutVoid()))) {
        std::wstring active, off;
        bool enabled = false, automatic = false;
        if (ReadState(settings.Get(), active, off, enabled, &automatic)) {
            next.available = true;
            next.enabled = enabled;
            next.automatic = automatic;
            if (toggle) {
                std::wstring profile;
                {
                    std::lock_guard<std::mutex> lock(shared->gate);
                    if (enabled) shared->enabledProfile = active;
                    profile = shared->enabledProfile;
                }
                const int asked = shared->asked.exchange(-1);
                if (asked >= 0 && ((asked != 0) == enabled ? !(asked && automatic) : (!asked && automatic))) return;
                bool wanted = asked < 0 ? !enabled : asked != 0;
                settings->SetSelected(wanted ? profile.c_str() : off.c_str());
                if (!wanted && ReadState(settings.Get(), active, off, enabled) && enabled) {
                    // An automatic rule is holding it on: end the current moment, as C# does.
                    Com<IQuietMomentsManager> moments;
                    if (SUCCEEDED(settings->GetMoments(moments.Put())) && moments) moments->TurnOffCurrent();
                }
                if (ReadState(settings.Get(), active, off, enabled, &automatic)) {
                    next.enabled = enabled;
                    next.automatic = automatic;
                }
                if (next.enabled != wanted) Log("dnd", "Windows kept do-not-disturb as it was");
            }
        }
    }
}

void Work(const std::shared_ptr<DoNotDisturb::Shared>& shared, bool toggle) {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    DoNotDisturb::State next;
    {
        UpdateQuietState(shared, toggle, next);
    }
    if (SUCCEEDED(com)) CoUninitialize();
    std::lock_guard<std::mutex> lock(shared->gate);
    bool changed = shared->state.available != next.available || shared->state.enabled != next.enabled || shared->state.automatic != next.automatic;
    if (changed) Log("dnd", next.available ? (next.enabled ? (next.automatic ? "on (automatic rule)" : "on") : "off") : "unavailable");
    shared->state = next;
    if (changed || toggle) shared->Post();
}

void Start(const std::shared_ptr<DoNotDisturb::Shared>& shared, bool toggle) {
    // One worker at a time; a toggle asked for while a read runs is done right after it.
    if (toggle) shared->wantToggle = true;
    if (shared->busy.exchange(true)) return;
    background::Run("DoNotDisturb.Start", [shared] {
        for (;;) {
            Work(shared, shared->wantToggle.exchange(false));
            shared->busy = false;
            if (!shared->wantToggle || shared->busy.exchange(true)) break;
        }
    });
}

}  // namespace

DoNotDisturb::DoNotDisturb(HWND target) : shared(std::make_shared<Shared>()) { shared->target = target; }

DoNotDisturb::~DoNotDisturb() {
    std::lock_guard<std::mutex> lock(shared->gate);
    shared->alive = false;
}

DoNotDisturb::State DoNotDisturb::Read() const {
    std::lock_guard<std::mutex> lock(shared->gate);
    return shared->state;
}

void DoNotDisturb::Refresh() { Start(shared, false); }
void DoNotDisturb::Toggle() {
    shared->asked = -1;
    Start(shared, true);
}
void DoNotDisturb::Set(bool on) {
    shared->asked = on ? 1 : 0;
    Start(shared, true);
}

}  // namespace otb
