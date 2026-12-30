#include "custom/FirstRun.h"
#include "gfx/Colours.h"

#include <windows.h>

#include <memory>
#include <string>

#include "core/Log.h"
#include "launcher/LauncherPanel.h"
#include "launcher/QuickToggles.h"
#include "shell/DataStore.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/Style.h"

namespace otb::custom {
namespace {
// Change this to show the guide again after a release that needs new connections.
constexpr const wchar_t* kVersion = L"10.0.2-native-c10";
using draw::Label;

DWORD PolicyValue(const wchar_t* name, DWORD fallback) {
    DWORD value = fallback, size = sizeof(value);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System", name, RRF_RT_REG_DWORD, nullptr,
                     &value, &size) != ERROR_SUCCESS)
        return fallback;
    return value;
}

class FirstRunPanel : public LauncherPanel {
public:
    explicit FirstRunPanel(FirstRunHooks given) : LauncherPanel(L"One TaskBar · 처음 설정", 30, Style::Rise), hooks(std::move(given)) {}
    void Show() { Open(); }

private:
    enum Hot : int { kLink = 1, kStartup, kSettings, kDone };
    FirstRunHooks hooks;
    std::wstring note;
    bool approvalAsked = false, rebootPending = false;

    D2D1_SIZE_F Preferred() override { return D2D1::SizeF(420, 392); }
    bool Mirrors() const override { return false; }
    D2D1_POINT_2F Position(float w, float h, float, float, const D2D1_RECT_F& work) override {
        return D2D1::Point2F((work.left + work.right - w) / 2, (work.top + work.bottom - h) / 2);
    }

    void Content(ID2D1DeviceContext* context) override {
        D2D1_COLOR_F ink = material::Text(), soft = material::Muted();
        float left = 22, right = width - 22, y = 22;
        Label(context, L"처음 설정", 21, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(left, y, right, y + 30), ink, false);
        y += 34;
        Label(context, L"아래 항목은 Windows의 동의가 필요해 자동으로 켜지지 않을 수 있습니다. 필요한 것만 연결하세요. 나중에 설정에서도 바꿀 수 있습니다.",
              12.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left, y, right, y + 52), soft, true);
        y += 60;
        bool notices = hooks.notificationsAllowed && hooks.notificationsAllowed();
        bool startup = toggles::On(L"startup");
        auto row = [&](int id, const char* glyph, const wchar_t* title, const wchar_t* detail, bool done, const wchar_t* action) {
            D2D1_RECT_F card = D2D1::RectF(left, y, right, y + 62);
            material::Card(context, card, 20);
            glyphs::Draw(context, glyph, done ? D2D1::ColorF(colour::kReadyGreen) : ink, D2D1::Point2F(card.left + 24, card.top + 31), 18);
            Label(context, title, 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(card.left + 46, card.top + 10, card.right - 96, card.top + 32), ink, false);
            Label(context, detail, 11.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(card.left + 46, card.top + 31, card.right - 96, card.top + 54), soft, false);
            if (!done) {
                D2D1_RECT_F key = D2D1::RectF(card.right - 86, card.top + 15, card.right - 12, card.top + 47);
                Press(context, id, key, [&] {
                    Com<ID2D1SolidColorBrush> face;
                    context->CreateSolidColorBrush(D2D1::ColorF(colour::kAccent), face.Put());
                    context->FillRoundedRectangle(D2D1::RoundedRect(key, 16, 16), face.Get());
                    Label(context, action, 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, key, D2D1::ColorF(colour::kWhite), false);
                }, 16);
            } else {
                Label(context, L"완료됨", 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(card.right - 86, card.top + 15, card.right - 12, card.top + 47), soft, false);
            }
            y += 70;
        };
        row(kLink, "notification", L"Windows 알림 연결", L"알림을 알림센터와 배너로 가져옵니다", notices, L"연결");
        row(kStartup, "startup", L"로그인 시 자동 시작", L"Windows에 로그인하면 자동으로 켜집니다", startup, L"켜기");
        row(kSettings, "shield", L"관리자 권한 창 지원 (선택)", L"설정 > PC 호환성에서 켭니다", false, L"설정");
        if (!note.empty())
            Label(context, note, 11.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left, y - 4, right, y + 30), D2D1::ColorF(colour::kNoteOrange), true);
        D2D1_RECT_F done = D2D1::RectF(right - 110, height - 56, right, height - 20);
        Press(context, kDone, done, [&] {
            material::Card(context, done, 18);
            Label(context, L"완료", 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, done, ink, false);
        }, 18);
    }

    void Pressed(int id) override {
        if (id == kLink) {
            // elevated starts now reach the identity through the shell (identity::Relaunch), as the C#
            // build did, so the link runs the same way on every account.
            HideNow();
            if (hooks.linkNotifications) hooks.linkNotifications();
            return;
        }
        if (id == kStartup) {
            toggles::Invoke(L"startup");
        } else if (id == kSettings) {
            if (hooks.openSettings) hooks.openSettings();
        } else if (id == kDone) {
            // After turning approval mode on, the guide comes back once the PC restarts.
            if (rebootPending) {
                Close();
                return;
            }
            data::EditPreferences([](Json& data) { data.Set("FirstRunSeen", Json::Of(std::wstring(kVersion))); });
            Close();
            return;
        } else {
            return;
        }
        ResetPresses();
        Render();
    }
};

std::unique_ptr<FirstRunPanel> panel;
}  // namespace

AccountState ReadAccount() {
    AccountState state;
    HANDLE token = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        TOKEN_ELEVATION elevation{};
        TOKEN_ELEVATION_TYPE type = TokenElevationTypeDefault;
        DWORD size = 0;
        state.elevated = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) && elevation.TokenIsElevated;
        // Default with elevation: no limited token linked to this one.
        state.fullOnly = state.elevated && GetTokenInformation(token, TokenElevationType, &type, sizeof(type), &size) && type == TokenElevationTypeDefault;
        BYTE buffer[256];
        if (GetTokenInformation(token, TokenUser, buffer, sizeof(buffer), &size)) {
            PSID sid = reinterpret_cast<TOKEN_USER*>(buffer)->User.Sid;
            UCHAR count = *GetSidSubAuthorityCount(sid);
            state.builtIn = count > 0 && *GetSidSubAuthority(sid, count - 1) == DOMAIN_USER_RID_ADMIN;
        }
        CloseHandle(token);
    }
    state.enableLua = PolicyValue(L"EnableLUA", 1);
    state.filterAdmin = PolicyValue(L"FilterAdministratorToken", 0);
    return state;
}

bool EnableApprovalMode() {
    AccountState account = ReadAccount();
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System", 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS)
        return false;
    DWORD one = 1;
    bool ok = RegSetValueExW(key, L"EnableLUA", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&one), sizeof(one)) == ERROR_SUCCESS;
    if (account.builtIn)
        ok = RegSetValueExW(key, L"FilterAdministratorToken", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&one), sizeof(one)) == ERROR_SUCCESS && ok;
    RegCloseKey(key);
    Log("app", std::string("approval mode ") + (ok ? "turned on" : "not changed") + " (restart needed)");
    return ok;
}

void ScheduleFirstRun(FirstRunHooks given) {
    Json settings;
    if (!data::Load(L"settings.json", settings) || settings["FirstRunSeen"].String() == kVersion) return;
    panel = std::make_unique<FirstRunPanel>(std::move(given));
    SetTimer(nullptr, 0, 4000, [](HWND, UINT, UINT_PTR id, DWORD) {
        KillTimer(nullptr, id);
        if (panel) panel->Show();
    });
}

void EndFirstRun() { panel.reset(); }
}  // namespace otb::custom
