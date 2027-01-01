#include <windows.h>

#include <commdlg.h>

#include <algorithm>
#include <cwchar>
#include <memory>
#include <set>
#include <string_view>

#include "core/RustFeatures.h"
#include "gfx/Colours.h"
#include "core/Log.h"
#include "launcher/QuickToggles.h"
#include "desktop/FullscreenTiles.h"
#include "desktop/WidgetDisplay.h"
#include "ui/Loc.h"
#include "settings/SettingsArt.h"
#include "settings/PrefSpecs.h"
#include "settings/SettingsModel.h"
#include "system/Cities.h"
#include "dock/WidgetPlacement.h"
#include "system/GoogleTasks.h"
#include "system/SoftwareUpdate.h"
#include "shell/AdminSupport.h"
#include "shell/Maintenance.h"
#include "shell/DataStore.h"
#include "shell/Takeover.h"

// The pages of the C# settings window, in its words and order (SettingsWindow.cs, SettingsPersonalization.cs,
// SettingsDesktopWidgets.cs, SettingsFullscreenTiles.cs, SettingsSound.cs, SettingsFluid.cs, WelcomeAbout.cs).

namespace otb::settings {

void Prefs::Load() { data::Load(L"settings.json", data); }
bool Prefs::Flag(const char* key, bool fallback) const { return data[key].Bool(fallback); }
int Prefs::Int(const char* key, int fallback) const { return int(data[key].Number(fallback)); }
std::wstring Prefs::Text(const char* key, const std::wstring& fallback) const { return data[key].String(fallback); }

std::vector<std::wstring> Prefs::List(const char* key) const {
    std::vector<std::wstring> values;
    for (const auto& item : data[key].Items()) values.push_back(item.String());
    return values;
}

bool Prefs::Edit(const std::function<void(Json&)>& change) {
    if (!data::EditPreferences(change)) return false;
    Load();
    return true;
}

namespace {

const wchar_t* const kRefused = L"C# One TaskBar가 켜져 있어 저장하지 않았습니다";

// The shared pieces of every page: reading, writing and telling the app.
struct Writer {
    Context context;

    Prefs& prefs() const { return *context.prefs; }
    bool Write(const std::function<void(Json&)>& change, const std::string& key) const {
        if (!prefs().Edit(change)) {
            context.status(data::CSharpRunning() ? kRefused : L"설정을 저장하지 못했습니다");
            return false;
        }
        context.status(L"");
        if (context.host->changed) context.host->changed(key);
        return true;
    }
    bool Set(const char* key, bool value) const {
        return Write([key, value](Json& data) { data.Set(key, Json::Of(value)); }, key);
    }
    bool Set(const char* key, int value) const {
        return Write([key, value](Json& data) { data.Set(key, Json::Of(double(value))); }, key);
    }
    // An empty text is stored as null, as the C# properties are.
    bool Set(const char* key, const std::wstring& value) const {
        return Write([key, value](Json& data) { data.Set(key, value.empty() ? Json() : Json::Of(value)); }, key);
    }
    bool Set(const char* key, const std::vector<std::wstring>& values) const {
        return Write(
            [key, &values](Json& data) {
                Json list = Json::Array();
                for (const auto& value : values) list.Push(Json::Of(value));
                data.Set(key, list);
            },
            key);
    }
    void Act(const std::string& name, int value = 0) const {
        if (!context.host->action) return;
        std::wstring result = context.host->action(name, value);
        context.status(result);
    }
};

Block Heading(const std::wstring& title) {
    Block block{Kind::Heading};
    block.title = title;
    return block;
}

Block Note(const std::wstring& text, float left, float top, float right, float bottom) {
    Block block{Kind::Note};
    block.detail = text;
    block.left = left;
    block.top = top;
    block.right = right;
    block.bottom = bottom;
    return block;
}

Block Toggle(const std::wstring& title, const std::wstring& detail, std::function<int()> get, std::function<void(int)> set) {
    Block block{Kind::Toggle};
    block.title = title;
    block.detail = detail;
    block.get = std::move(get);
    block.set = std::move(set);
    return block;
}

// A switch kept in settings.json.
Block Pref(const Writer& w, const std::wstring& title, const std::wstring& detail, const char* key, bool fallback) {
    return Toggle(title, detail, [w, key, fallback] { return w.prefs().Flag(key, fallback) ? 1 : 0; },
                  [w, key](int value) { w.Set(key, value != 0); });
}
Block Pref(const Writer& w, const std::wstring& title, const std::wstring& detail, const prefs::Flag& flag) { return Pref(w, title, detail, flag.key, flag.fallback); }
int Chosen(const Writer& w, const prefs::Number& number) { return std::clamp(w.prefs().Int(number.key, number.fallback), number.low, number.high); }

// ChoiceRow: false is the left chip.
Block Choice(const Writer& w, const std::wstring& title, const std::wstring& detail, const char* key, bool fallback,
             const wchar_t* off = L"One TaskBar", const wchar_t* on = L"Windows 기본") {
    Block block = Pref(w, title, detail, key, fallback);
    block.kind = Kind::Choice;
    block.options = {off, on};
    return block;
}

Block Chips(const std::wstring& title, std::vector<std::wstring> options, int columns, std::function<int()> get, std::function<void(int)> set) {
    Block block{Kind::Chips};
    block.title = title;
    block.options = std::move(options);
    block.columns = columns;
    block.get = std::move(get);
    block.set = std::move(set);
    return block;
}

Block Buttons(std::vector<std::wstring> labels, std::function<void(int)> press, float left = 12, float top = 0, float right = 12,
              float bottom = 12) {
    Block block{Kind::Buttons};
    block.options = std::move(labels);
    block.set = std::move(press);
    block.left = left;
    block.top = top;
    block.right = right;
    block.bottom = bottom;
    return block;
}

Block Slider(const std::wstring& title, const char* symbol, int low, int high, int step, const wchar_t* unit, std::function<int()> get,
             std::function<void(int)> set) {
    Block block{Kind::Slider};
    block.title = title;
    block.symbol = symbol;
    block.low = low;
    block.high = high;
    block.step = step;
    block.unit = unit;
    block.get = std::move(get);
    block.set = std::move(set);
    return block;
}

Block PrefSlider(const Writer& w, const std::wstring& title, const char* symbol, const char* key, int fallback, int low, int high, int step,
                 const wchar_t* unit) {
    return Slider(title, symbol, low, high, step, unit,
                  [w, key, fallback, low, high] { return std::clamp(w.prefs().Int(key, fallback), low, high); },
                  [w, key](int value) { w.Set(key, value); });
}

Block Combo(const std::wstring& title, std::vector<std::wstring> options, std::function<int()> get, std::function<void(int)> set) {
    Block block{Kind::Combo};
    block.title = title;
    block.options = std::move(options);
    block.get = std::move(get);
    block.set = std::move(set);
    return block;
}

// A combo whose choices are saved as these strings.
Block TextCombo(const Writer& w, const std::wstring& title, const char* key, const std::wstring& fallback, std::vector<std::wstring> values,
                std::vector<std::wstring> labels) {
    return Combo(
        title, std::move(labels),
        [w, key, fallback, values] {
            auto at = std::find(values.begin(), values.end(), w.prefs().Text(key, fallback));
            return at == values.end() ? -1 : int(at - values.begin());
        },
        [w, key, values](int index) { w.Set(key, values[size_t(index)]); });
}

static Block AddWidgetKinds(auto& writer, const char*& key, const std::wstring& kind, const std::wstring& title,
    const std::wstring& detail, auto& read) {
    return Toggle(title, detail, [writer, read, kind] {
        const auto kinds = read(writer.prefs().Snapshot());
        return std::find(kinds.begin(), kinds.end(), kind) != kinds.end() ? 1 : 0;
    }, [writer, key, read, kind](int value) {
        writer.Write([&](Json& data) {
            auto kinds = read(data);
            if (value) {
                if (std::find(kinds.begin(), kinds.end(), kind) == kinds.end()) kinds.push_back(kind);
            } else {
                std::erase(kinds, kind);
            }
            std::wstring joined;
            for (const auto& selected : kinds) joined += (joined.empty() ? L"" : L",") + selected;
            // An explicit empty list is different from no saved preference (which uses the default widgets).
            data.Set(key, Json::Of(joined));
        }, key);
    });
}

// One kind in a comma list of bar widgets (BarWidgets / TopBarWidgets), kept in the order the strip shows them.
Block BarWidget(const Writer& w, const char* key, const wchar_t* fallback, const std::wstring& kind, const std::wstring& title, const std::wstring& detail) {
    if(std::string_view(key)=="TopBarWidgets"){
        const std::vector<std::wstring> choices={
            loc::Say(L"끔",L"Off",L"オフ",L"关"),
            loc::Say(L"왼쪽",L"Left",L"左",L"左侧"),
            loc::Say(L"오른쪽",L"Right",L"右",L"右侧")};
        auto block=Combo(title,choices,[w,kind]{
            const auto p=WidgetPlacement::Read(w.prefs().Snapshot());
            return !p.Enabled(kind)?0:p.IsRight(kind)?2:1;
        },[w,kind](int position){
            if(position<0 || position>2)return;
            w.Write([&](Json& j){
                auto p=WidgetPlacement::Read(j);
                p.SetEnabled(kind,position!=0,position==2);
                p.Save(j);
            },"TopBarWidgets");
        });
        block.detail = detail;
        block.compact = true;
        return block;
    }
    auto read = [key, fallback](const Json& data) {
        std::vector<std::wstring> kinds;
        const std::wstring text = data[key].String(fallback) + L",";
        std::wstring word;
        for (wchar_t c : text) {
            if (c == L',' || c == L' ') {
                if (!word.empty()) kinds.push_back(word);
                word.clear();
            } else {
                word += wchar_t(towlower(c));
            }
        }
        return kinds;
    };
    return AddWidgetKinds(w, key, kind, title, detail, read);
}

void BarWidgetRows(const Writer& w, std::vector<Block>& rows, const char* key, const wchar_t* fallback) {
    rows.push_back(BarWidget(w, key, fallback, L"system", L"CPU와 메모리",
                            L"누르면 사용량 기록과 작업 관리자가 열립니다"));
    rows.push_back(BarWidget(w, key, fallback, L"weather", L"날씨", L"날씨 위젯에 위치가 설정되어 있을 때만 표시합니다"));
    rows.push_back(BarWidget(w, key, fallback, L"battery", L"배터리", L"배터리가 있는 PC에서만 표시합니다"));
    rows.push_back(BarWidget(w, key, fallback, L"world", L"세계 시각", L"선택한 도시의 현지 시각을 표시합니다"));
    rows.push_back(BarWidget(w, key, fallback, L"storage", L"시스템 드라이브", L"Windows 드라이브의 사용률과 여유 공간을 봅니다"));
    rows.push_back(BarWidget(w, key, fallback, L"uptime", L"시스템 가동 시간", L"부팅 후 경과 시간을 확인합니다"));
    rows.push_back(BarWidget(w, key, fallback, L"media", L"미디어", L"재생 중인 곡을 보고 재생하거나 일시정지합니다"));
    rows.push_back(BarWidget(w, key, fallback, L"focus", L"집중", L"누르면 25분 집중 세션을 시작하거나 끝냅니다"));
    rows.push_back(BarWidget(w, key, fallback, L"ai-usage", L"AI 사용량", L"PC에 설치된 ChatGPT·Claude·Antigravity의 사용량과 한도를 표시합니다"));
    rows.push_back(BarWidget(w, key, fallback, L"reminders", L"리마인더", L"할 일과 Google Tasks 리마인더를 확인하고 바로 추가·완료합니다"));
}

std::wstring FileName(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring PickFile(const Context& context, const wchar_t* title, const wchar_t* filter) {
    if (context.pickFile)
        return context.pickFile(title, filter);
    wchar_t path[MAX_PATH] = {};
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = context.window();
    dialog.lpstrTitle = title;
    dialog.lpstrFilter = filter;
    dialog.lpstrFile = path;
    dialog.nMaxFile = MAX_PATH;
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&dialog) ? std::wstring(path) : std::wstring();
}

const wchar_t* const kSounds = L"소리 파일\0*.wav;*.mp3;*.wma;*.m4a;*.aac\0";
const wchar_t* const kPictures = L"이미지\0*.png;*.jpg;*.jpeg;*.bmp;*.webp\0";

// The colour dialog, starting from "#FFRRGGBB"; empty when cancelled.
std::wstring PickColor(const Context& context, const std::wstring& current) {
    if (context.pickColor)
        return context.pickColor(current);
    unsigned value = colour::kGlowOrange;
    if (current.size() == 9 || current.size() == 7)
        value = unsigned(std::wcstoul(current.c_str() + (current.size() == 9 ? 3 : 1), nullptr, 16));
    static COLORREF custom[16] = {};
    CHOOSECOLORW dialog{sizeof(dialog)};
    dialog.hwndOwner = context.window();
    dialog.lpCustColors = custom;
    dialog.rgbResult = RGB((value >> 16) & 255, (value >> 8) & 255, value & 255);
    dialog.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (!ChooseColorW(&dialog)) return L"";
    wchar_t text[10];
    swprintf_s(text, L"#FF%02X%02X%02X", GetRValue(dialog.rgbResult), GetGValue(dialog.rgbResult), GetBValue(dialog.rgbResult));
    return text;
}

// A sound file row group: the name, then choose / listen / clear.
void SoundBlocks(std::vector<Block>& rows, const Writer& w, const char* fileKey, const char* enabledKey, const wchar_t* pickTitle,
                 const wchar_t* pickLabel, const std::string& playAction) {
    Block name = Note(L"", 15, 3, 15, 7);
    name.text = [w, fileKey] {
        std::wstring file = w.prefs().Text(fileKey);
        return file.empty() ? std::wstring(L"선택한 파일 없음") : FileName(file);
    };
    rows.push_back(name);
    rows.push_back(Buttons({pickLabel, L"미리 듣기", L"파일 지우기"}, [w, fileKey, enabledKey, pickTitle, playAction](int button) {
        if (button == 1) {
            w.Act(playAction);
            return;
        }
        std::wstring file;
        if (button == 0) {
            file = PickFile(w.context, pickTitle, kSounds);
            if (file.empty()) return;
        }
        w.Write(
            [fileKey, enabledKey, file](Json& data) {
                data.Set(fileKey, file.empty() ? Json() : Json::Of(file));
                data.Set(enabledKey, Json::Of(!file.empty()));
            },
            enabledKey);
        w.context.refresh();
    }));
}

// MaterialSetting: the dock's or the Start menu's own colour, opacity and blur.
void MaterialBlocks(std::vector<Block>& rows, const Writer& w, bool dock) {
    std::wstring name = dock ? L"독 배경" : L"시작 패널 배경";
    const char* custom = dock ? "DockMaterialCustom" : "StartMaterialCustom";
    const char* color = dock ? "DockMaterialColor" : "StartMaterialColor";
    const char* opacity = dock ? "DockMaterialOpacity" : "StartMaterialOpacity";
    const char* blur = dock ? "DockMaterialBlur" : "StartMaterialBlur";
    auto enabled = [w, custom] { return w.prefs().Flag(custom, false); };
    rows.push_back(Pref(w, name + L" 미세 조정", dock ? L"기본 재질의 색상·불투명도·블러를 조절합니다" : L"시작 메뉴의 색상·불투명도·블러를 조절합니다",
                        custom, false));
    Block pick = Buttons({L"색상 선택"}, [w, color, dock](int) {
        std::wstring value = PickColor(w.context, w.prefs().Text(color, dock ? L"#FF52616D" : L"#FF3D4854"));
        if (!value.empty()) w.Set(color, value);
    }, 15, 8, 15, 3);
    pick.enabled = enabled;
    pick.faded = false;
    rows.push_back(pick);
    Block first = PrefSlider(w, name + L" 불투명도", "brightness", opacity, 30, 0, 100, 1, L"%");
    first.enabled = enabled;
    first.faded = false;
    rows.push_back(first);
    Block second = PrefSlider(w, name + L" 블러 강도", "photo", blur, 16, 0, 40, 1, L"");
    second.enabled = enabled;
    second.faded = false;
    rows.push_back(second);
    rows.push_back(Buttons({L"기본 재질로 되돌리기"}, [w, custom, color, opacity, blur, dock](int) {
        w.Write(
            [&](Json& data) {
                data.Set(custom, Json::Of(false));
                data.Set(color, Json::Of(std::wstring(dock ? L"#FF52616D" : L"#FF3D4854")));
                data.Set(opacity, Json::Of(30.0));
                data.Set(blur, Json::Of(16.0));
            },
            custom);
    }, 15, 3, 15, 12));
}

struct Monitor {
    std::wstring device, label, description;
};

BOOL CALLBACK EachMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM list) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) return TRUE;
    auto& monitors = *reinterpret_cast<std::vector<Monitor>*>(list);
    bool primary = info.dwFlags & MONITORINFOF_PRIMARY;
    std::wstring label = L"모니터 " + std::to_wstring(monitors.size() + 1) + (primary ? L" · 주 모니터" : L"") + L" · " +
                         std::to_wstring(info.rcMonitor.right - info.rcMonitor.left) + L" × " +
                         std::to_wstring(info.rcMonitor.bottom - info.rcMonitor.top) + L" · " + info.szDevice;
    std::wstring description = loc::T(L"디스플레이") + L" " + std::to_wstring(monitors.size() + 1) + L" · " +
                               std::to_wstring(info.rcMonitor.right - info.rcMonitor.left) + L" × " +
                               std::to_wstring(info.rcMonitor.bottom - info.rcMonitor.top);
    if (primary) description += L" · " + loc::T(L"주 모니터");
    monitors.push_back({info.szDevice, label, description});
    return TRUE;
}

Block DisplayChoice(const Writer& w, const wchar_t* title, const char* key) {
    std::vector<std::wstring> values{L"", L"@all", L"@primary"};
    std::vector<std::wstring> labels{L"작업표시줄과 같이", L"모든 모니터", L"주 모니터만"};
    int index = 1;
    for (const auto& screen : ReadWidgetScreens()) {
        values.push_back(screen.id);
        labels.push_back(L"모니터 " + std::to_wstring(index++) + L" · " + screen.device);
    }
    const auto saved = w.prefs().Text(key);
    if (std::find(values.begin(), values.end(), saved) == values.end()) {
        values.push_back(saved);
        labels.push_back(L"연결되지 않은 모니터 · " + saved);
    }
    auto block = TextCombo(w, title, key, L"", values, labels);
    block.detail = L"작업표시줄과 별도로 표시할 화면을 고릅니다. 연결이 끊기면 주 모니터에 표시합니다";
    block.size = 15;
    return block;
}

static void SaveIslandMode(auto& writer, auto& rows, auto& current) {
    rows.back().set = [writer, current](int card) {
        if (card == 0 || current() == card) return;
        int style = card - 1, from = current() - 1;
        // ChooseDesktopStyle: Mac remembers the options it changes, and leaving it puts them back.
        writer.Write(
            [style, from](Json& data) {
                auto flag = [&data](const char* key, bool fallback) { return data[key].Bool(fallback); };
                auto set = [&data](const char* key, bool value) { data.Set(key, Json::Of(value)); };
                set("DynamicIsland", style == 1);
                set("TopStatusBar", style == 2);
                set("DexDesktop", style == 2);
                if (style == 1) {
                    if (from != 1 || data["DesktopStyleBackup"].String().empty()) {
                        std::wstring saved = std::wstring(flag("LiquidGlass", false) ? L"1" : L"0") + L"," + (flag("Blur", true) ? L"1" : L"0") +
                                             L"," + (flag("ShowNowBar", true) ? L"1" : L"0");
                        data.Set("DesktopStyleBackup", Json::Of(saved));
                    }
                    set("LiquidGlass", true);
                    set("Blur", true);
                    set("ShowNowBar", false);
                    set("DuoStatusIcon", true);
                    return;
                }
                set("DuoStatusIcon", false);
                set("ShowNowBar", true);
                if (from == 1) {
                    std::wstring saved = data["DesktopStyleBackup"].String();
                    bool known = saved.size() == 5;
                    set("LiquidGlass", known && saved[0] == L'1');
                    if (known) set("Blur", saved[2] == L'1');
                }
                set("ShowNowBar", true);
                data.Set("DesktopStyleBackup", Json());
            },
            "DesktopStyle");
    };
}

static void AddDisplayOptions(const Writer& writer, std::vector<Block>& rows, const Monitor& screen) {
    const auto key = Narrow(rust::Take(otb_display_key(screen.device.data(), screen.device.size())));
    if (key.empty()) return;
    Block group{Kind::Expander};
    group.title = loc::T(L"화면별 작업표시줄") + L" · " + screen.description;
    auto choice = [&](const wchar_t* title, const char* field, std::vector<std::wstring> labels) {
        const int count = int(labels.size());
        labels.insert(labels.begin(), L"공통 설정 따르기");
        group.children.push_back(Combo(title, std::move(labels),
            [writer, key, field, count] {
                double value = writer.prefs().Snapshot()["DockPerDisplay"][key][field].Number(0);
                return value >= 1 && value <= count && int(value) == value ? int(value) : 0;
            },
            [writer, key, field, count](int selection) {
                if (selection < 0 || selection > count) return;
                writer.Write([&](Json& data) {
                    auto& profiles = data.MutableMember("DockPerDisplay");
                    auto& local = profiles.MutableMember(key);
                    if (selection) local.Set(field, Json::Of(double(selection)));
                    else local.Remove(field);
                    if (local.Members().empty()) profiles.Remove(key);
                    if (profiles.Members().empty()) data.Remove("DockPerDisplay");
                }, "DockPerDisplay");
            }));
    };
    choice(L"앱 이름 표시", "DockCombine", {L"아이콘만", L"자리가 있으면", L"항상"});
    choice(L"시계 표시", "DockClockMode", {L"시간과 날짜", L"시간만", L"날짜만"});
    choice(L"시계 초 표시", "Seconds", {L"항상 표시", L"숨기기"});
    choice(L"바탕화면 보기 버튼", "ShowDesktopButton", {L"항상 표시", L"숨기기"});
    std::vector<std::wstring> gaps;
    for (int pixels = 0; pixels <= 40; pixels += 4) gaps.push_back(std::to_wstring(pixels) + L" px");
    choice(L"작업표시줄 좌우 여백", "DockEdgeGap", gaps);
    choice(L"윈도우 버튼과 앱 영역 간격", "DockStartGap", gaps);
    choice(L"검색 버튼 표시", "DockSearchButton", {L"항상 표시", L"숨기기"});
    choice(L"다중 데스크톱 버튼 표시", "DockDesktopsButton", {L"항상 표시", L"숨기기"});
    choice(L"호버 확대", "Hover", {L"켜기", L"끄기"});
    choice(L"실행 중인 앱 표시", "RunningDots", {L"켜기", L"끄기"});
    choice(L"알림 표시 점", "NotificationBadge", {L"켜기", L"끄기"});
    choice(L"상태 알약 충전 색상", "DockChargingColor", {L"켜기", L"끄기"});
    choice(L"앱 목록 아이콘을 Windows 로고로", "StartIconWindows", {L"켜기", L"끄기"});
    choice(L"앱 가운데 클릭", "DockMiddleClick", {L"새 창 열기", L"창 닫기", L"사용 안 함"});
    choice(L"앱에서 휠로 창 전환", "DockWheelWindows", {L"켜기", L"끄기"});
    choice(L"휠로 음량 조절", "DockWheelVolume", {L"켜기", L"끄기"});
    choice(L"창이 가릴 때만 숨기기", "DockHideCovered", {L"창이 가릴 때", L"항상 자동 숨기기"});
    group.children.back().detail = L"작업표시줄 자동 숨기기가 켜져 있을 때 적용됩니다";
    group.children.push_back(Buttons({L"이 화면 설정 초기화"}, [writer, key](int) {
        writer.Write([&](Json& data) {
            auto& profiles = data.MutableMember("DockPerDisplay");
            profiles.Remove(key);
            if (profiles.Members().empty()) data.Remove("DockPerDisplay");
        }, "DockPerDisplay");
    }));
    rows.push_back(std::move(group));
}

static void AddDockEdgeRows(auto& writer, auto& rows) {
    rows.push_back(Heading(L"작업표시줄 모양"));
    MaterialBlocks(rows, writer, true);

    rows.push_back(Heading(L"모니터와 크기"));
    rows.push_back(Chips(L"작업표시줄 위치", {L"왼쪽", L"위쪽", L"오른쪽", L"아래쪽"}, 4,
                         [writer] { return std::clamp(writer.prefs().Int("DockEdge", 3), 0, 3); }, [writer](int value) { writer.Set("DockEdge", value); }));
    rows.back().detail = L"선택한 화면 가장자리에 작업표시줄을 배치합니다. Dex 스타일은 아래쪽에 표시합니다";
    rows.push_back(Choice(writer, L"하단 작업표시줄 정렬", L"라이브 액티비티는 작업표시줄과 상태 알약 사이의 빈 공간에서 왼쪽부터 이어집니다", "DockAlignLeft", false, L"중앙", L"왼쪽 끝"));
    // DockDisplaySetting.
    std::vector<std::wstring> values{L"", L"@primary"}, labels{L"모든 모니터", L"주 모니터만"};
    std::vector<Monitor> monitors;
    EnumDisplayMonitors(nullptr, nullptr, EachMonitor, reinterpret_cast<LPARAM>(&monitors));
    for (const auto& monitor : monitors) {
        values.push_back(monitor.device);
        labels.push_back(monitor.label);
    }
    std::wstring saved = writer.prefs().Text("DockMonitor");
    if (std::find(values.begin(), values.end(), saved) == values.end()) {
        values.push_back(saved);
        labels.push_back(L"연결되지 않은 모니터 · " + saved);
    }
    Block monitor = TextCombo(writer, L"작업표시줄 표시 모니터", "DockMonitor", L"", values, labels);
    monitor.detail = L"지정한 모니터가 연결되지 않으면 주 모니터에 표시합니다";
    monitor.size = 15;
    rows.push_back(monitor);

    rows.push_back(DisplayChoice(writer, L"상태 알약 표시 모니터", "StatusMonitor"));

    rows.push_back(Pref(writer, L"보조 모니터에 열린 창만 표시", L"주 모니터가 아닌 작업표시줄에는 고정 앱을 빼고 그 모니터에 열린 창만 표시합니다",
                        "SecondaryDockOpenWindowsOnly", false));
    rows.push_back(PrefSlider(writer, L"작업표시줄 크기", "desktops", "DockScalePercent", 100, 60, 140, 5, L"%"));
    rows.push_back(Chips(L"앱 이름 표시", {L"아이콘만", L"자리가 있으면", L"항상"}, 3,
                         [writer] { return std::clamp(writer.prefs().Int("DockCombine", 0), 0, 2); }, [writer](int value) { writer.Set("DockCombine", value); }));
    rows.back().detail = L"열린 창마다 버튼과 이름을 따로 표시합니다. 자리가 있으면을 고르면 좁아질 때 창이 많은 앱부터 하나로 묶습니다. 위쪽과 아래쪽 작업표시줄에만 적용됩니다";
    for (const auto& screen : monitors) AddDisplayOptions(writer, rows, screen);
    rows.push_back(Heading(L"작업표시줄 배치"));
    // dock spacing, alignment and the show-desktop strip.
    rows.push_back(PrefSlider(writer, L"작업표시줄 위·아래 여백", "desktops", "DockSpacing", 12, 0, 16, 1, L"px"));
    rows.back().detail = L"작업표시줄과 화면 가장자리 사이, 그리고 작업표시줄과 창 사이의 빈 공간입니다. 기본값은 12px입니다";
    rows.push_back(PrefSlider(writer, L"작업표시줄 좌우 여백", "desktops", "DockEdgeGap", 12, 0, 40, 1, L"px"));
}

static void AddDockSurfaceRows(auto& writer, auto& rows) {
    rows.push_back(Pref(writer, L"검색 버튼 표시", L"독 왼쪽의 검색 버튼을 표시합니다", "DockSearchButton", true));
    rows.push_back(Pref(writer, L"다중 데스크톱 버튼 표시", L"독 왼쪽의 데스크톱 전환 · 작업 보기 버튼을 표시합니다", "DockDesktopsButton", true));
    rows.push_back(PrefSlider(writer, L"숨겨진 아이콘 패널 크기", "desktops", "TrayPanelPercent", 100, 50, 130, 5, L"%"));
    Block clock = Combo(L"시계 표시", {L"시간과 날짜", L"시간만", L"날짜만"},
                        [writer] { return std::clamp(writer.prefs().Int("DockClockMode", 0), 0, 2); },
                        [writer](int value) { writer.Set("DockClockMode", value); });
    clock.detail = L"전체 시간과 날짜는 마우스를 올리거나 알림창에서 볼 수 있습니다";
    clock.size = 15;
    rows.push_back(clock);
    rows.push_back(Heading(L"위치와 배경"));
    rows.push_back(Pref(writer, L"패널 색상을 작업표시줄과 맞추기", L"빠른 설정·알림·시작 메뉴에 선택한 작업표시줄 색상을 사용합니다",
                        "PanelsUseDockColor", false));
    rows.push_back(Toggle(L"작업표시줄 단색 배경", L"하단 작업표시줄을 블러 없는 회색 단색으로 표시합니다",
                          [writer] { return writer.prefs().Flag("DockSolidBackground", false) ? 1 : 0; },
                          [writer](int value) {
                              writer.Write(
                                  [value](Json& data) {
                                      data.Set("DockSolidBackground", Json::Of(value != 0));
                                      data.Set("DockBackgroundKind", Json::Of(value ? 1.0 : 0.0));
                                  },
                                  "DockBackgroundKind");
                          }));
    rows.push_back(Chips(L"작업표시줄 배경", {L"기본 재질", L"단색", L"이미지", L"아이콘만"}, 4,
                         [writer] {
                             int kind = std::clamp(writer.prefs().Int("DockBackgroundKind", 0), 0, 3);
                             return kind == 0 && writer.prefs().Flag("DockSolidBackground", false) ? 1 : kind;
                         },
                         [writer](int value) {
                             writer.Write(
                                 [value](Json& data) {
                                     data.Set("DockBackgroundKind", Json::Of(double(value)));
                                     data.Set("DockSolidBackground", Json::Of(value == 1));
                                 },
                                 "DockBackgroundKind");
                         }));
    rows.back().bottom = 10;
}

static Section ChooseDockColor(auto& writer, auto& rows) {
    // The two buttons belong to the same C# panel as the chips above: no separator between them.
    rows.back().extra = {L"색상 선택", L"이미지 선택"};
    rows.back().extraSet = [writer](int button) {
        bool color = button == 0;
        std::wstring picked = color ? PickColor(writer.context, writer.prefs().Text("DockBackgroundColor", L"#FFBAC1C7"))
                                    : PickFile(writer.context, L"작업표시줄 배경 이미지", kPictures);
        if (picked.empty()) return;
        writer.Write(
            [color, picked](Json& data) {
                data.Set(color ? "DockBackgroundColor" : "DockBackgroundImage", Json::Of(picked));
                data.Set("DockBackgroundKind", Json::Of(color ? 1.0 : 2.0));
                data.Set("DockSolidBackground", Json::Of(color));
            },
            "DockBackgroundKind");
        if (!color) writer.context.status(FileName(picked));
    };
    return {L"데스크톱", "desktops", std::move(rows)};
}

static void AddReplacementToggle(auto& writer, auto& rows) {
    rows.push_back(Heading(L"작업표시줄 동작"));
    rows.push_back(Toggle(L"Windows 작업표시줄 대체", L"기본 작업표시줄과 전환합니다",
                          [writer] { return writer.context.host->state && writer.context.host->state("replace") ? 1 : 0; },
                          [writer](int value) { writer.Act("replace", value); }));
    rows.push_back(Toggle(L"작업표시줄 자동 숨기기", L"선택한 화면 가장자리에 커서를 대면 다시 표시합니다",
                          [] { return takeover::AutoHide() ? 1 : 0; }, [writer](int value) { writer.Act("autohide", value); }));
    rows.push_back(Pref(writer, L"창이 가릴 때만 숨기기", L"자동 숨기기를 켰을 때, 작업표시줄 자리를 덮는 창이 없으면 계속 표시합니다", "DockHideCovered", false));
    rows.push_back(Pref(writer, L"테두리 없는 전체화면에서 작업표시줄 숨기기",
                        L"게임이나 앱이 모니터 전체를 덮으면 해당 화면의 작업표시줄을 숨깁니다", "HideBorderlessFullscreen", false));
    rows.push_back(Pref(writer, L"최대화 창을 작업표시줄 뒤까지 확장", L"최대화한 앱이 화면 가장자리까지 채우고 작업표시줄이 그 위에 표시됩니다",
                        "MaximizedBehindDock", false));
    rows.push_back(Pref(writer, L"앱 드래그로 분할·팝업 열기", L"독의 앱을 화면 가장자리로 끌면 분할, 중앙으로 끌면 팝업으로 엽니다. 독 안에서는 순서를 바꿉니다",
                        "DockWindowDrop", true));
    rows.push_back(Pref(writer, L"모니터를 다시 연결하면 창 자리 되돌리기", L"모니터 구성마다 창 자리를 기억했다가, 같은 구성으로 돌아오면 그 자리에 놓습니다", "KeepWindowPlaces", false));
    rows.push_back(Pref(writer, L"방금 찍은 화면 캡처 보여 주기", L"캡처하면 오른쪽 아래에 6초 동안 작게 표시합니다. 클릭하면 화면에 고정하고, 오른쪽 클릭하면 닫습니다", "ShotShelf", false));
    rows.push_back(Pref(writer, L"클립보드에 이미지 기록", L"복사한 이미지를 메모리에만 보관합니다. 끄면 고정한 이미지도 지워집니다", "ClipboardImages", false));
    rows.push_back(Heading(L"마우스와 키보드"));
    Block middle = Combo(L"앱 가운데 클릭", {L"새 창 열기", L"창 닫기", L"사용 안 함"},
                         [writer] { return std::clamp(writer.prefs().Int("DockMiddleClick", 0), 0, 2); }, [writer](int value) { writer.Set("DockMiddleClick", value); });
    middle.detail = L"Shift를 누르고 클릭하면 새 창이 열리고, Ctrl을 누르고 클릭하면 마지막에 쓴 창이 열립니다. 창 미리보기를 가운데 클릭하면 그 창을 닫습니다";
    middle.size = 15;
    rows.push_back(middle);
    rows.push_back(Pref(writer, L"앱에서 휠로 창 전환", L"앱 아이콘 위에서 휠을 돌리면 그 앱의 창을 차례로 앞으로 가져옵니다. 데스크톱 전환 버튼 위에서는 가상 데스크톱을 바꿉니다", "DockWheelWindows", true));
    rows.push_back(Pref(writer, L"휠로 음량 조절", L"시계와 상태 아이콘 위에서 휠을 돌립니다. 가운데 클릭하면 음소거를 켜거나 끕니다. Ctrl을 누르고 앱 아이콘 위에서 돌리면 그 앱의 음량만 바뀝니다", "DockWheelVolume", true));
    rows.push_back(Pref(writer, L"Win+숫자로 앱 열기", L"Win+1은 작업표시줄의 첫 번째 앱, Win+0은 열 번째 앱입니다. Shift를 함께 누르면 새 창을 엽니다", "DockNumberKeys", true));
    rows.push_back(Pref(writer, L"Caps Lock · Num Lock 상태 알림", L"키를 누르면 켜졌는지 꺼졌는지 화면 아래에 잠깐 표시합니다", "LockKeyNotice", false));
    rows.push_back(Pref(writer, L"Ctrl 두 번으로 마우스 찾기", L"Ctrl 키를 빠르게 두 번 누르면 마우스 위치에 고리가 표시됩니다. 전체 화면 앱에서는 동작하지 않습니다", "FindMouse", false));
    rows.push_back(Pref(writer, L"마우스 클릭 표시", L"클릭한 자리에 고리를 잠깐 그립니다. 왼쪽 버튼은 파란색, 오른쪽 버튼은 주황색입니다. 화면을 녹화하거나 보여 줄 때 씁니다", "ShowClicks", false));
    rows.push_back(Pref(writer, L"Alt를 누르고 끌어 창 옮기기", L"창의 아무 곳이나 끌어 옮기고, 오른쪽 버튼으로 끌면 크기를 바꿉니다. Alt와 마우스를 직접 쓰는 프로그램에서는 그 동작을 쓸 수 없게 됩니다", "AltDragWindows", false));
    rows.push_back(Pref(writer, L"누른 단축키 표시", L"Ctrl, Alt, Win과 함께 누른 키와 기능 키를 화면 아래에 잠깐 표시합니다. 글자만 입력하는 것은 표시하지 않습니다", "ShowKeys", false));
    rows.push_back(Heading(L"화면 더 어둡게"));
    rows.push_back(Pref(writer, L"화면을 더 어둡게", L"모니터의 가장 낮은 밝기보다 더 어둡게 합니다. 화면 캡처에는 나타나지 않습니다. 빠른 설정에도 추가할 수 있습니다", "ScreenDarker", false));
    Block deeper = Combo(L"더 어두운 정도", {L"약하게", L"보통", L"진하게"}, [writer] { return std::clamp(writer.prefs().Int("ScreenDarkerLevel", 0), 0, 2); }, [writer](int value) { writer.Set("ScreenDarkerLevel", value); });
    deeper.size = 15;
    rows.push_back(deeper);
    rows.push_back(Heading(L"휴식 알림"));
    Block rest = Combo(L"오래 쓰면 쉬라고 알리기", {L"사용 안 함", L"30분마다", L"50분마다", L"90분마다"},
                       [writer] { const int now = writer.prefs().Int("BreakReminder", 0); return now >= 90 ? 3 : now >= 50 ? 2 : now > 0 ? 1 : 0; },
                       [writer](int value) { static const int minutes[] = {0, 30, 50, 90}; writer.Set("BreakReminder", minutes[std::clamp(value, 0, 3)]); if (value) otb_reminder_show(0, minutes[std::clamp(value, 0, 3)], rust::Lang()); });
    rest.detail = L"쉬지 않고 쓴 시간을 재서 화면 아래에 잠깐 알립니다. 5분 동안 쓰지 않으면 처음부터 다시 재고, 전체 화면 앱을 쓰는 동안에는 기다립니다";
    rest.size = 15;
    rows.push_back(rest);
    rows.push_back(Heading(L"뒤 창 어둡게"));
    rows.push_back(Pref(writer, L"사용 중인 창에 테두리 표시", L"지금 쓰는 창의 가장자리를 파란색으로 표시합니다. 빠른 설정에도 추가할 수 있습니다", "ActiveWindowEdge", false));
    rows.push_back(Pref(writer, L"사용 중인 창 뒤를 어둡게", L"지금 쓰는 창 하나만 밝게 두고 나머지 창과 바탕화면을 어둡게 합니다. 빠른 설정에도 추가할 수 있습니다", "DimOthers", false));
    Block dark = Combo(L"어두운 정도", {L"약하게", L"보통", L"진하게"}, [writer] { return std::clamp(writer.prefs().Int("DimOthersLevel", 1), 0, 2); }, [writer](int value) { writer.Set("DimOthersLevel", value); });
    dark.size = 15;
    rows.push_back(dark);
    rows.push_back(Heading(L"화면 모서리"));
    const std::pair<const wchar_t*, const char*> corners[] = {{L"왼쪽 위", "HotCornerTopLeft"}, {L"오른쪽 위", "HotCornerTopRight"}, {L"왼쪽 아래", "HotCornerBottomLeft"}, {L"오른쪽 아래", "HotCornerBottomRight"}};
    for (const auto& [title, key] : corners) {
        Block corner = Combo(title, {L"사용 안 함", L"바탕 화면 보기", L"전체 창 보기", L"시작 화면", L"검색", L"알림", L"빠른 설정", L"PC 잠그기", L"화면 끄기"},
                             [writer, key = std::string(key)] { return std::clamp(writer.prefs().Int(key.c_str(), 0), 0, 8); }, [writer, key = std::string(key)](int value) { writer.Set(key.c_str(), value); });
        if (key == corners[0].second) corner.detail = L"마우스를 모서리에 잠깐 대면 실행합니다. 전체 화면 앱에서는 동작하지 않습니다";
        corner.size = 15;
        rows.push_back(corner);
    }
    rows.push_back(Heading(L"로그인"));
    rows.push_back(Toggle(L"로그인 시 자동 시작", L"현재 사용자 로그인 작업으로 지연 없이 실행합니다",
                          [] { return toggles::On(L"startup") ? 1 : 0; },
                          [writer](int) {
                              toggles::Invoke(L"startup");
                              writer.context.status(toggles::On(L"startup") ? L"로그인 자동 시작을 켰습니다" : L"로그인 자동 시작을 껐습니다");
                          }));
}

static void AddIslandControls(auto& writer, auto& rows) {
    // CurrentDesktopStyle: 0 custom, 1 Windows, 2 Mac, 3 Dex (the card index).
    rows.back().get = [writer] {
        const Prefs& p = writer.prefs();
        bool island = p.Flag("DynamicIsland", false), top = p.Flag("TopStatusBar", false), duo = p.Flag("DuoStatusIcon", false);
        bool nowBar = p.Flag("ShowNowBar", true);
        if (p.Flag("DexDesktop", false)) return top && !island && !duo && nowBar ? 3 : 0;
        if (!island && !top && !duo && nowBar) return 1;
        if (island && !top && duo && p.Flag("LiquidGlass", false) && p.Flag("Blur", true) && !nowBar) return 2;
        return 0;
    };
}

Section Desktop(const Writer& w) {
    std::vector<Block> rows;
    rows.push_back(Heading(L"데스크톱 스타일"));
    rows.push_back(Block{Kind::DesktopStyle});
    rows.back().title = L"데스크톱 스타일";
    rows.back().detail = L"각 스타일은 여러 설정을 한 번에 맞추는 프리셋입니다. 설정을 하나라도 따로 바꾸면 '커스텀 데스크톱'이 선택됩니다";
    AddIslandControls(w, rows);
    auto current = rows.back().get;
    SaveIslandMode(w, rows, current);

    AddReplacementToggle(w, rows);

    AddDockEdgeRows(w, rows);
    rows.back().detail = L"화면 왼쪽·오른쪽 끝과 작업표시줄 사이의 간격입니다. 기본값은 12px입니다";
    rows.push_back(PrefSlider(w, L"윈도우 버튼과 앱 영역 간격", "desktops", "DockStartGap", 12, 0, 40, 1, L"px"));
    rows.back().detail = L"왼쪽 윈도우(앱 목록) 버튼과 앱이 모여 있는 작업표시줄 사이의 간격입니다. 기본값은 12px입니다";
    rows.push_back(Pref(w, L"미디어 플레이어를 트레이 왼쪽에 붙이기",
                        L"앱 아이콘을 왼쪽에 배치했을 때만 적용됩니다. 미디어 플레이어를 상태 캡슐 안, 숨겨진 아이콘 버튼 왼쪽에 작게 넣습니다", "MediaBesideTray", false));
    rows.back().visible = [w] { return w.prefs().Flag("DockAlignLeft", false); };
    rows.push_back(Pref(w, L"바탕화면 보기 버튼", L"시계 오른쪽 끝의 얇은 영역을 누르면 모든 창을 최소화하고 바탕화면을 표시합니다. 다시 누르면 복원합니다",
                        "ShowDesktopButton", false));
    rows.push_back(Pref(w, L"앱 목록 아이콘을 Windows 로고로", L"아이콘만 Windows 로고로 바꿉니다. 누르면 열리는 화면은 그대로입니다. 색은 작업표시줄 색과 반대로 표시합니다",
                        "StartIconWindows", false));
    rows.push_back(Pref(w, L"작업표시줄 윤곽선", L"시작 버튼·앱 모음·상태 영역 조각마다 얇은 테두리를 그려 주변과 구분합니다", "DockOutline", false));
    rows.push_back(Pref(w, L"앱 클릭 시 창 미리보기", L"창이 여러 개인 앱을 작업표시줄에서 누르면 창을 차례로 바꾸는 대신 창 미리보기를 엽니다", "ClickShowsPreview", true));
    rows.push_back(Pref(w, L"최대화한 창 모서리 둥글게",
                        L"최대화된 앱 창의 모서리를 윈도우 기본 둥근 모서리로 그립니다. 곡률은 윈도우가 정하며 일부 앱에서는 적용되지 않을 수 있습니다. 전체화면 창은 그대로 둡니다",
                        "RoundMaximizedWindows", true));
    rows.push_back(Heading(L"작업표시줄 버튼과 시계"));
    rows.push_back(Pref(w, L"상태 알약에 입력 언어 표시", L"오른쪽 아래 상태 알약에 한/A 입력 언어 버튼을 표시합니다", "DockInputLanguage", false));
    rows.push_back(Pref(w, L"상태 알약 충전 색상", L"충전 중 배터리 채움에 파란색 계열의 색상을 사용합니다", "DockChargingColor", false));
    AddDockSurfaceRows(w, rows);
    return ChooseDockColor(w, rows);
}

Section FluidPage(const Writer& w) {
    std::vector<Block> rows;
    rows.push_back(Heading(L"뒤쪽 글로우"));
    rows.push_back(Note(L"유리 뒤에서 번지는 빛의 색입니다. 패널, 카드 테두리, 다이나믹 아일랜드, 전체화면 미디어에 함께 적용됩니다. '배경에 맞춤'은 바탕화면의 주요 색을 따라갑니다.",
                        17, 6, 17, 6));
    Block glow{Kind::Glow};
    glow.options = {L"주황", L"분홍", L"보라", L"파랑", L"초록", L"없음", L"직접 선택", L"배경에 맞춤"};
    glow.get = [w] {
        int value = w.prefs().Int("FluidGlow", 0);
        return value < 0 || value > 7 ? 0 : value;
    };
    glow.text = [w] { return w.prefs().Text("FluidGlowColor", L"#FFFF8A3D"); };
    glow.set = [w](int choice) {
        if (choice == 6) {
            std::wstring value = PickColor(w.context, w.prefs().Text("FluidGlowColor", L"#FFFF8A3D"));
            if (value.empty()) return;
            w.Write(
                [value](Json& data) {
                    data.Set("FluidGlow", Json::Of(6.0));
                    data.Set("FluidGlowColor", Json::Of(value));
                },
                "FluidGlow");
            return;
        }
        if (w.prefs().Int("FluidGlow", 0) != choice) w.Set("FluidGlow", choice);
    };
    rows.push_back(glow);
    rows.push_back(Heading(L"움직임"));
    rows.push_back(PrefSlider(w, L"플루이드 애니메이션 속도", "desktops", "FluidSpeedPercent", 100, 50, 200, 10, L"%"));
    rows.push_back(Note(L"패널이 열리고 닫히는 속도, 조각이 갈라지는 속도 등 플루이드 움직임에 적용됩니다. 100%가 기본이고 클수록 빠릅니다.",
                        17, 0, 17, 6));
    rows.push_back(Heading(L"알림"));
    rows.push_back(Pref(w, L"알림 글로우를 앱 아이콘 색으로",
                        L"알림 팝업과 다이나믹 아일랜드 알림이 앱 아이콘의 주요 색으로 빛납니다. 끄면 위에서 고른 색을 씁니다. 글로우가 없음이면 적용되지 않습니다",
                        "FluidIconGlow", true));
    Section section{L"플루이드 UI", "brightness", std::move(rows)};
    section.visible = [w] { return update::EffectiveUi(w.prefs().Int("UIVersion", 85)) >= 100; };
    return section;
}

Section Island(const Writer& w) {
    std::vector<Block> rows;
    rows.push_back(Heading(L"다이나믹 아일랜드"));
    rows.push_back(Pref(w, L"다이나믹 아일랜드", L"미디어·새 알림과 충전·음량·밝기를 표시합니다. 위쪽 작업표시줄에서는 화면 아래에 표시합니다",
                        "DynamicIsland", false));
    Block squircle = Pref(w, L"삼성 헤드라인", L"아일랜드를 스퀘어클 모양과 움직임으로 바꿉니다. 다른 활동은 양옆의 괄호를 누르거나 휠을 돌려 넘깁니다", "SquircleIsland", false);
    squircle.visible = [w] { return w.prefs().Flag("DynamicIsland", false); };
    rows.push_back(squircle);
    rows.push_back(Heading(L"상단 상태 표시줄"));
    rows.push_back(Pref(w, L"상단 상태 표시줄",
                        L"Dex 스타일로 화면 위쪽에 시계·달력(왼쪽), 미디어·캡처·입력 언어·알림·빠른 설정(오른쪽)을 배치합니다. 다이나믹 아일랜드와 같은 두께의 위쪽 공간을 씁니다",
                        "TopStatusBar", false));
    rows.push_back(Pref(w, L"하단 독 + 보조 상단바", L"하단은 앱 전환에, 상단은 현재 앱·라이브 활동·위젯에 사용합니다", "CompanionTopBar", false));
    rows.push_back(Pref(w, L"전체화면 활동 카드", L"전체화면 플레이어 뒤에 진행 중인 활동을 카드로 겹쳐 두고, 밀어서 넘겨 봅니다", "FullscreenActivityHub", true));
    rows.push_back(Pref(w, L"전체화면 검은 띠",
                        L"브라우저·동영상 플레이어가 전체화면일 때 위쪽 안전 영역을 검게 채우고, 포인터를 올리면 상태 표시줄을 보여 줍니다. 게임에는 적용하지 않습니다",
                        "FullscreenBand", true));
    return {L"Dynamic Island와 상단바", "notification", std::move(rows)};
}

static Section AddDisplayRows(auto& writer, auto& rows) {
    rows.push_back(Heading(L"수치와 실행 표시"));
    rows.push_back(Pref(writer, L"밝기·음량 수치 표시", L"조절바 끝에 현재 값을 표시합니다", "SliderValueNumbers", false));
    rows.push_back(Pref(writer, L"호버 확대", L"마우스를 올린 앱 아이콘과 시작 버튼을 확대합니다", "Hover", true));
    rows.push_back(Pref(writer, L"실행 중인 앱 표시", L"아이콘 아래에 실행 상태를 표시합니다", "RunningDots", true));
    rows.push_back(Pref(writer, L"시계 초 표시", L"상태 캡슐 시계에 초를 표시합니다", "Seconds", true));
    rows.push_back(Heading(L"배경"));
    Block wallpaper{Kind::Wallpaper};
    wallpaper.title = L"배경 프리셋";
    wallpaper.detail = L"바탕화면과 잠금화면 사진을 한 쌍으로 저장해 두었다가 한 번에 적용합니다";
    wallpaper.options = {L"바탕화면 선택", L"현재 바탕화면 가져오기", L"잠금화면 선택", L"프리셋 적용", L"프리셋 지우기"};
    wallpaper.text = [writer] { return writer.prefs().Text("PresetDesktopWallpaper") + L"|" + writer.prefs().Text("PresetLockScreen"); };
    wallpaper.set = [writer](int button) {
        if (button == 0 || button == 2) {
            std::wstring file = PickFile(writer.context, button == 0 ? L"바탕화면 사진" : L"잠금화면 사진", kPictures);
            if (!file.empty()) writer.Set(button == 0 ? "PresetDesktopWallpaper" : "PresetLockScreen", file);
        } else if (button == 1) {
            wchar_t file[MAX_PATH] = {};
            if (!SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, file, 0) || GetFileAttributesW(file) == INVALID_FILE_ATTRIBUTES) {
                writer.context.status(L"현재 바탕화면 파일을 찾지 못했습니다");
                return;
            }
            writer.Set("PresetDesktopWallpaper", std::wstring(file));
        } else if (button == 3) {
            writer.Act("wallpaper-apply");
        } else {
            writer.Write(
                [](Json& data) {
                    data.Set("PresetDesktopWallpaper", Json());
                    data.Set("PresetLockScreen", Json());
                },
                "PresetDesktopWallpaper");
        }
    };
    rows.push_back(wallpaper);
    return {L"화면", "brightness", std::move(rows)};
}

static void AddDeviceKeys(auto& writer, auto& rows) {
    // StatusItemsSetting: the choices, at most four, in the order chosen.
    Block expander{Kind::Expander};
    expander.title = L"상태 영역 바로가기";
    expander.children.push_back(Note(L"시계 옆에 최대 4개를 추가합니다. 선택한 순서로 표시됩니다.", 0, 8, 0, 0));
    const wchar_t* const items[][2] = {{L"bluetooth", L"블루투스"}, {L"buds", L"Galaxy Buds"}, {L"calendar", L"달력"}, {L"capture", L"화면 캡처"},
                                       {L"manager", L"작업 관리자"}, {L"settings", L"One TaskBar 설정"}, {L"touch-keyboard", L"터치 키보드"},
                                       {L"cast", L"캐스트"}, {L"desktop", L"바탕화면 보기"}, {L"cpu", L"CPU 사용률"},
                                       {L"memory", L"메모리 사용률"}, {L"network", L"네트워크 속도"}};
    for (const auto& item : items) {
        std::wstring key = item[0];
        expander.children.push_back(Toggle(
            item[1], L"",
            [writer, key] {
                auto keys = writer.prefs().List("DockStatusItems");
                return std::find(keys.begin(), keys.end(), key) != keys.end() ? 1 : 0;
            },
            [writer, key](int value) {
                auto keys = writer.prefs().List("DockStatusItems");
                keys.erase(std::remove(keys.begin(), keys.end(), key), keys.end());
                if (value) {
                    if (keys.size() >= 4) keys.erase(keys.begin());
                    keys.push_back(key);
                }
                writer.Set("DockStatusItems", keys);
            }));
    }
    rows.push_back(expander);
}

Section Display(const Writer& w) {
    std::vector<Block> rows;
    rows.push_back(Heading(L"색 모드"));
    const std::vector<std::wstring> modes{L"Windows 따르기", L"라이트", L"다크"};
    rows.push_back(Chips(L"One TaskBar 색 모드", modes, 3, [w] { return std::clamp(w.prefs().Int("UITheme", 0), 0, 2); },
                         [w](int value) { w.Set("UITheme", value); }));
    rows.push_back(Pref(w, L"고대비로 표시", L"비치는 유리 대신 검은 바탕과 흰 선으로 그립니다. Windows 고대비 테마에서는 항상 이렇게 보입니다", "HighContrast", false));
    rows.push_back(Pref(w, L"작업표시줄 색 모드 분리", L"독의 색 모드를 패널·시작 메뉴와 다르게 설정합니다", "SeparateDockTheme", false));
    Block dock = Chips(L"작업표시줄 색 모드", modes, 3, [w] { return std::clamp(w.prefs().Int("DockTheme", 0), 0, 2); },
                       [w](int value) { w.Set("DockTheme", value); });
    dock.visible = [w] { return w.prefs().Flag("SeparateDockTheme", false); };
    rows.push_back(dock);
    rows.push_back(Heading(L"블러와 유리 효과"));
    rows.push_back(Pref(w, L"동적 블러", L"배경의 창과 화면 색을 캡슐에 반영합니다", "Blur", true));
    auto glass = [w] { return w.prefs().Int("UIVersion", 85) >= 95; };
    rows.push_back(Pref(w, L"리퀴드 글래스",
                        L"실시간 블러에 채도를 더하고 틴트를 얇게 해 배경이 더 투명하게 비치는 재질입니다. UI 9.5와 동적 블러가 켜져 있어야 하며 기본은 꺼짐입니다",
                        "LiquidGlass", false));
    rows.back().visible = glass;
    rows.push_back(Pref(w, L"리퀴드 글래스 굴절",
                        L"패널과 알림 팝업의 가장자리에서 뒤 화면이 휘어 보이게 합니다. 창이 뜨는 순간의 가장자리를 한 번 읽어 그리며, 독과 Now Bar는 제외됩니다. 리퀴드 글래스가 켜져 있어야 하고 기본은 꺼짐입니다",
                        "LiquidRefraction", false));
    rows.back().visible = glass;
    rows.push_back(Heading(L"앱 아이콘"));
    rows.push_back(Pref(w, L"스퀘어클 앱 아이콘", L"독·시작·앱·검색에 적용합니다. 이미 스퀘어클인 아이콘은 유지합니다", "SquircleIcons", false));
    rows.push_back(Buttons({L"아이콘 편집기"}, [w](int) { w.Act("icon-editor"); }, 15, 4, 15, 12));
    rows.push_back(Heading(L"상태 영역"));
    rows.push_back(Pref(w, L"듀오 스타일 상태 아이콘", L"배터리 원 게이지 · Wi-Fi · 음량 네 점을 하나로 표시합니다", "DuoStatusIcon", false));

    AddDeviceKeys(w, rows);

    return AddDisplayRows(w, rows);
}

Section MotionPage(const Writer& w) {
    std::vector<Block> rows;
    rows.push_back(Heading(L"화면 전환"));
    rows.push_back(Pref(w, L"부드러운 전환", L"패널 열기와 닫기 애니메이션을 사용합니다", "Animations", true));
    // one speed for every animation in the app (the frame clock's elapsed time is multiplied by it).
    rows.push_back(PrefSlider(w, L"애니메이션 속도", "motion", "FluidMotionSpeed", 100, 50, 200, 10, L"%"));
    rows.back().detail = L"시작·검색·빠른 설정 패널, 앱 실행 효과, Now Bar, 알림 팝업 등 앱의 모든 애니메이션 빠르기입니다. 100%가 기본이고 높을수록 빠릅니다";
    rows.push_back(Heading(L"충전 효과"));
    rows.push_back(Pref(w, L"충전 애니메이션", L"연결할 때 배터리 아이콘이 커졌다가 돌아옵니다", "ChargeAnimation", true));
    Block charge{Kind::Charge};
    charge.title = L"충전 효과 미리 보기";
    charge.set = [w](int) { w.Act("charge-preview"); };
    rows.push_back(charge);
    // the Fluid movements on their own switch.
    rows.push_back(Heading(L"플루이드 애니메이션"));
    rows.push_back(Chips(L"플루이드 애니메이션", {L"UI 따라가기", L"항상 켜기", L"항상 끄기"}, 3,
                         [w] { return std::clamp(w.prefs().Int("FluidMotion", 0), 0, 2); }, [w](int value) { w.Set("FluidMotion", value); }));
    rows.push_back(Note(L"패널이 링에서 펼쳐지는 효과, 요소가 차례로 나타나는 효과, 앱 등장 효과 같은 플루이드 전용 움직임입니다. "
                        L"항상 끄기는 플루이드 UI에서도 일반 열기·닫기를 쓰고, 항상 켜기는 이전 UI에서도 이 움직임을 씁니다.", 17, 2, 17, 10));
    rows.push_back(Pref(w, L"앱 실행 효과", L"독에서 앱을 켜거나 복원할 때 펼쳐지는 플루이드 실행 효과를 표시합니다. 끄면 지연 없이 바로 창을 엽니다",
                        prefs::kLaunchBloom));
    rows.push_back(Pref(w, L"앱 실행 효과의 배경 흐림", L"앱을 켤 때 펼쳐지는 유리 판 뒤를 흐리게 합니다. 끄면 흐림 없이 색 판만 보입니다",
                        prefs::kLaunchBloomBlur));
    rows.back().visible = [w] { return w.prefs().Flag(prefs::kLaunchBloom.key, prefs::kLaunchBloom.fallback); };
    rows.push_back(Heading(L"Now Bar와 미디어"));
    rows.push_back(Pref(w, L"미디어 앱 전환 애니메이션", L"재생 앱을 최소화하거나 복원할 때 미디어 캡슐로 연결합니다", "MediaWindowAnimation", true));
    rows.push_back(Choice(w, L"미디어 앱 전환 애니메이션 목적지", L"다이나믹 아일랜드가 켜져 있을 때 창이 들어가고 나오는 자리를 고릅니다. 꺼져 있으면 나우바로 갑니다",
                          "MediaFlightToIsland", true, L"나우바", L"다이나믹 아일랜드"));
    // the unplug bolt fade and number slide.
    rows.push_back(PrefSlider(w, L"애니메이션 전환 시간", "motion", "ChargeTransitionMs", 1000, 200, 2000, 100, L"ms"));
    rows.back().detail = L"충전기를 뽑았을 때 번개가 사라지고 숫자가 가운데로 오는 데 걸리는 시간입니다";
    return {L"전환과 움직임", "motion", std::move(rows)};
}

Section Panels(const Writer& w) {
    std::vector<Block> rows;
    rows.push_back(Heading(L"알림"));
    rows.push_back(Choice(w, L"알림센터", L"시계와 알림 버튼에서 열 화면", "NativeNotifications", false));
    rows.push_back(Pref(w, L"One Taskbar 알림 팝업", L"Windows 알림을 둥근 블러 카드로 표시합니다. 방해 금지와 앱별 배너 설정을 따릅니다",
                        "NotificationPopups", true));
    rows.push_back(PrefSlider(w, L"알림 팝업 표시 시간", "notification", prefs::kPopupSeconds.key, prefs::kPopupSeconds.fallback, prefs::kPopupSeconds.low, prefs::kPopupSeconds.high, 1, L"초"));
    rows.back().detail = L"알림 팝업이 자동으로 사라지기까지 머무는 시간입니다. 마우스를 올리면 잠시 유지됩니다";
    rows.back().visible = [w] { return w.prefs().Flag("NotificationPopups", true); };
    rows.push_back(Pref(w, L"알림 표시 점", L"독의 시계 위에 받은 알림 수를 작은 점으로 표시합니다. 알림센터를 열면 사라집니다", "NotificationBadge", true));
    rows.push_back(Pref(w, L"사용자 알림음", L"새 알림 팝업에 선택한 소리를 재생합니다. Windows 알림음은 Windows 설정에서 끌 수 있습니다",
                        "NotificationSoundEnabled", false));
    SoundBlocks(rows, w, "NotificationSoundFile", "NotificationSoundEnabled", L"알림음 선택", L"알림음 선택", "sound-notification");
    Block link = Buttons({L"Windows 알림 연결 · 권한 관리"}, [w](int) { w.Act("notification-access"); }, 12, 5, 12, 12);
    link.stretch = true;
    rows.push_back(link);
    rows.push_back(Heading(L"패널과 창 전환"));
    rows.push_back(Choice(w, L"빠른 설정", L"Wi-Fi·소리·배터리 버튼에서 열 화면", "NativeQuickSettings", false));
    rows.push_back(Toggle(L"빠른 설정 높이 자동 맞춤", L"배치된 위젯 행 수에 맞춰 빠른 설정 창 높이를 자동으로 조절합니다",
                          [w] { return w.prefs().Flag(prefs::kQuickAutoHeight, prefs::QuickAutoHeight(w.prefs().Int("UIVersion", 85))) ? 1 : 0; },
                          [w](int value) { w.Set(prefs::kQuickAutoHeight, value != 0); }));
    rows.back().visible = [w] { return w.prefs().Int("UIVersion", 85) >= 90 && !w.prefs().Flag("NativeQuickSettings", false); };
    rows.push_back(Choice(w, L"데스크톱 전환", L"독 버튼과 Win+Tab에서 열 화면", "NativeTaskView", false));
    rows.push_back(Chips(L"데스크톱 전환 배경", {L"기본 (테마)", L"실시간 화면 블러", L"바탕화면 블러"}, 3,
                         [w] { return Chosen(w, prefs::kOverviewBackground); },
                         [w](int value) { w.Set(prefs::kOverviewBackground.key, value); }));
    rows.back().detail = L"기본은 테마·플루이드 유리 배경, 실시간 화면 블러는 현재 화면을 순수 블러, 바탕화면 블러는 배경화면을 블러해 표시합니다";
    rows.back().visible = [w] { return !w.prefs().Flag("NativeTaskView", false); };
    rows.push_back(Choice(w, L"숨겨진 트레이 아이콘", L"상태 영역의 화살표에서 열 화면", "NativeTrayOverflow", false));
    rows.push_back(Pref(w, L"트레이 우클릭 시 Windows 창 숨기기", L"트레이 아이콘을 우클릭할 때 Windows 기본 트레이 창 없이 프로그램 메뉴만 띄웁니다",
                        prefs::kTrayMenuAlone));
    rows.back().visible = [w] { return !w.prefs().Flag("NativeTrayOverflow", false); };
    rows.push_back(Pref(w, L"8.5에서 주변 기기 연결 대신 Galaxy Buds 열기", L"Galaxy Buds 앱 설치가 필요합니다", "QuickGalaxyBuds", false));
    rows.back().visible = [w] { return w.prefs().Int("UIVersion", 85) < 90; };
    rows.push_back(Note(L"9.0에서는 주변 기기 연결과 Galaxy Buds를 각각 배치할 수 있습니다. 빠른 설정의 배치 편집 → 항목 추가에서 선택하세요.", 15, 12, 15, 12));
    rows.back().visible = [w] { return w.prefs().Int("UIVersion", 85) >= 90; };
    rows.push_back(Heading(L"입력"));
    rows.push_back(Pref(w, L"슬라이더 스크롤 조절", L"밝기·음량·재생 위치 위에서 휠이나 트랙패드 스크롤로 값을 바꿉니다. 기본은 꺼짐입니다",
                        "QuickSliderScroll", false));
    // Custom CardOutline.
    rows.push_back(Pref(w, L"패널 카드 윤곽선", L"빠른 설정 카드, 검색의 추천 앱·검색 기록 등에 얇은 테두리를 그려 배경과 구분합니다", "PanelOutline", false));
    return {L"패널 선택", "notification", std::move(rows)};
}

Section Launcher(const Writer& w) {
    std::vector<Block> rows;
    rows.push_back(Heading(L"시작과 검색"));
    rows.push_back(Pref(w, L"시작 화면에 휴대폰 영역 표시", L"끄면 휴대폰과 연결 영역 없이 시작 화면이 더 작게 열립니다", "StartPhonePanel", true));
    rows.push_back(Pref(w, L"시작 화면에 미디어 표시", L"시작 화면 왼쪽에 나우바의 큰 미디어 플레이어를 표시합니다", "StartMenuMedia", false));
    rows.push_back(Choice(w, L"세로 독 시작 화면 위치", L"작업표시줄을 왼쪽·오른쪽에 둘 때 시작·앱·검색 화면을 여는 세로 위치",
                          prefs::kSidePanelBottom.key, prefs::kSidePanelBottom.fallback, L"가운데", L"아래쪽"));
    rows.back().visible = [w] {
        const int edge = w.prefs().Int("DockEdge", 3);
        return edge == 0 || edge == 2;
    };

    rows.push_back(Choice(w, L"독의 시작 버튼", L"버튼 모양과 눌렀을 때 열 화면", "NativeStartButton", false, L"One Taskbar", L"Windows 시작"));
    rows.push_back(Choice(w, L"키보드 시작 키", L"Windows 키만 눌렀을 때 열 화면", "NativeStartKey", true, L"One Taskbar", L"Windows 시작"));
    rows.push_back(Choice(w, L"검색 버튼", L"독과 앱 화면의 검색 버튼에서 열 화면", "NativeSearch", false, L"런처 검색", L"Windows 검색"));
    rows.push_back(Heading(L"창 전환"));
    rows.push_back(Choice(w, L"Alt+Tab 창 전환", L"작업표시줄 대체 모드에서 사용할 창 전환 화면", "NativeAltTab", false, L"One Taskbar", L"Windows 기본"));
    auto ownSwitcher = [w] { return !w.prefs().Flag("NativeAltTab", false); };
    rows.push_back(Chips(L"창 전환 표시 모니터", {L"마우스 커서", L"활성 창", L"주 모니터"}, 3,
                         [w] { return Chosen(w, prefs::kSwitcherMonitor); },
                         [w](int value) { w.Set(prefs::kSwitcherMonitor.key, value); }));
    rows.back().detail = L"Alt+Tab 창 전환 화면을 띄울 모니터를 고릅니다";
    rows.back().visible = ownSwitcher;
    rows.push_back(Pref(w, L"커서 모니터 창만 표시", L"마우스 커서가 있는 모니터의 창만 Alt+Tab에 표시합니다. Win+Alt+Tab으로 모든 모니터 창을 봅니다",
                        prefs::kSwitcherPerMonitor));
    rows.back().visible = ownSwitcher;
    rows.push_back(Heading(L"앱 정리"));
    rows.push_back(Pref(w, L"Windows 시작 메뉴 폴더로 정리", L"앱 화면에서 Windows 시작 메뉴의 폴더별로 앱을 모읍니다", "GroupAppsByStartMenu", false));
    rows.push_back(Pref(w, L"앱 자동 폴더 정리", L"앱 화면에서 브라우저·게임·미디어처럼 비슷한 앱을 큰 폴더로 자동으로 묶습니다", "AutoFolderApps", false));
    rows.push_back(Pref(w, L"시작 화면 드래그 중 페이지 넘김", L"고정 앱을 끌면서 위·아래 가장자리에 머물거나 휠을 돌려 다른 페이지로 옮깁니다",
                        prefs::kDragTurnsPages));
    rows.push_back(Chips(L"드래그 이동·폴더 묶기 감도", {L"차분하게", L"보통", L"빠르게"}, 3,
                         [w] { return Chosen(w, prefs::kDragSpeed); },
                         [w](int value) { w.Set(prefs::kDragSpeed.key, value); }));
    rows.back().detail = L"시작 화면·모든 앱·독에서 아이콘을 옮기거나 폴더로 묶을 때의 반응 속도와 홀드 시간을 정합니다";
    MaterialBlocks(rows, w, false);
    return {L"시작과 검색", "search", std::move(rows)};
}

static Section AddDisplayProfile(auto& writer, auto& rows, auto& screens, auto& identity) {
    auto profile = [writer, identity] { return widgets::ReadDisplayStyle(writer.prefs().Snapshot(), identity()); };
    auto set = [writer, identity](const char* field, Json value) {
        const auto monitor = identity();
        writer.Write([monitor, field, value](Json& data) { widgets::SetDisplayStyle(data, monitor, field, value); }, "NativeWidgetDisplays");
    };
    rows.push_back(Toggle(L"이 디스플레이에 위젯 표시", L"다른 화면의 위젯 배치와 표시 여부는 바꾸지 않습니다",
                          [profile] { return profile().enabled ? 1 : 0; }, [set](int on) { set("Enabled", Json::Of(on != 0)); }));
    rows.push_back(Buttons({L"위젯 추가 및 배치 편집", L"위젯 정리", L"기본 배치로 바꾸기"}, [writer](int button) {
        writer.Act(button == 0 ? "widgets-add" : button == 1 ? "widgets-arrange" : "widgets-default");
    }, 12, 10, 12, 12));
    rows.back().enabled = [screens, identity] { return FindWidgetScreen(*screens, identity()) >= 0; };
    rows.push_back(Note(L"추가, 정리, 기본 배치와 아래 재질은 선택한 디스플레이에만 적용됩니다", 17, 0, 17, 10));
    rows.push_back(Pref(writer, L"바탕화면 우클릭 메뉴에 위젯 추가", L"Windows 11에서는 우클릭 후 ‘더 많은 옵션 표시’ 안에 나타납니다", "DesktopMenuEntry", true));
    rows.back().get = [writer] { return writer.context.host->state && writer.context.host->state("desktop-menu") ? 1 : 0; };
    rows.back().set = [writer](int value) { writer.Act("desktop-menu", value); };
    rows.push_back(Heading(L"위젯 재질"));
    auto version = [writer] { return writer.prefs().Int("UIVersion", 85); };
    rows.push_back(Toggle(L"글래스 재질", L"UI 9.5에서 위젯에 패널과 같은 글래스 재질을 씁니다. 끄면 아래 불투명도와 블러를 직접 정합니다",
                          [profile] { return profile().glass ? 1 : 0; }, [set](int on) { set("Glass", Json::Of(on != 0)); }));
    rows.back().visible = [version] { return version() >= 95; };
    auto manual = [profile, version] { return version() < 95 || !profile().glass; };
    rows.push_back(Slider(L"위젯 불투명도", "brightness", 10, 100, 5, L"%", [profile] { return profile().opacity; },
                          [set](int value) { set("Opacity", Json::Of(double(value))); }));
    rows.back().visible = manual;
    rows.push_back(Slider(L"위젯 블러", "photo", 0, 40, 2, L"", [profile] { return profile().blur; },
                          [set](int value) { set("Blur", Json::Of(double(value))); }));
    rows.back().visible = manual;
    // colour mode, outline and battery ring thickness.
    rows.push_back(Heading(L"위젯 색 모드"));
    rows.push_back(Chips(L"위젯 색 모드", {L"Windows 따르기", L"라이트", L"다크"}, 3, [writer] { return std::clamp(writer.prefs().Int("WidgetTheme", 0), 0, 2); },
                         [writer](int value) { writer.Set("WidgetTheme", value); }));
    rows.push_back(Pref(writer, L"위젯 윤곽선", L"모든 위젯 가장자리에 얇은 윤곽선을 둘러 배경화면과 구분되게 합니다", "WidgetOutline", false));
    rows.push_back(PrefSlider(writer, L"배터리 링 굵기", "battery", "WidgetRingThickness", 5, 2, 8, 1, L" px"));
    rows.back().detail = L"배터리 위젯의 원형 링 두께입니다. 충전 중인 PC는 작업표시줄 충전 아이콘과 같은 색으로 표시됩니다";
    rows.push_back(Note(L"위젯마다 배경을 없애려면 위젯을 오른쪽 클릭한 뒤 '배경 제거'를 누르세요.", 17, 6, 17, 6));
    return {L"바탕화면 위젯", "apps", std::move(rows)};
}

Section Widgets(const Writer& w) {
    std::vector<Block> rows;
    rows.push_back(Heading(L"위젯 배치"));
    rows.push_back(Pref(w, L"바탕화면 위젯 표시", L"모든 디스플레이의 위젯을 사용합니다. 아래에서 화면마다 따로 설정할 수 있습니다", "DesktopWidgets", false));
    auto screens = std::make_shared<std::vector<WidgetScreen>>(ReadWidgetScreens());
    std::vector<std::wstring> values{L""}, labels{loc::T(L"주 모니터")};
    for (size_t i = 0; i < screens->size(); ++i) {
        const auto& screen = (*screens)[i];
        values.push_back(screen.id);
        labels.push_back(loc::T(L"디스플레이") + L" " + std::to_wstring(i + 1) + L" · " + screen.device + L" · " +
                         std::to_wstring(screen.bounds.right - screen.bounds.left) + L" × " + std::to_wstring(screen.bounds.bottom - screen.bounds.top));
    }
    std::wstring saved = w.prefs().Text("WidgetSettingsMonitor");
    if (!saved.empty() && std::find(values.begin(), values.end(), saved) == values.end()) {
        values.push_back(saved);
        labels.push_back(loc::T(L"연결되지 않은 디스플레이"));
    }
    rows.push_back(TextCombo(w, L"설정할 디스플레이", "WidgetSettingsMonitor", L"", values, labels));
    auto identity = [w, screens] {
        std::wstring saved = w.prefs().Text("WidgetSettingsMonitor");
        return saved.empty() && !screens->empty() ? screens->front().id : saved;
    };
    return AddDisplayProfile(w, rows, screens, identity);
}

const std::vector<FullscreenFamily>& Families() { return FullscreenFamilies(); }

static void AddNotificationRows(auto& writer, auto& rows) {
    // test items, to try the layouts and animations without real activities.
    rows.push_back(Heading(L"테스트"));
    // 0 to 10.
    rows.push_back(PrefSlider(writer, L"테스트용 더미 Now Bar", "notification", "NowBarDummy", 0, 0, 10, 1, L"개"));
    rows.push_back(Pref(writer, L"더미 미디어 플레이어", L"재생 중인 미디어가 없을 때 테스트용 미디어 플레이어를 띄웁니다", "NowBarDummyMedia", false));
    rows.push_back(Note(L"다운로드·디스코드 통화·Claude·스팀·마이크·휴대폰 통화·집중 모드·버즈·방해 금지 순서로 가짜 항목을 띄웁니다. "
                        L"같은 종류의 실제 항목이 있으면 그 종류는 건너뜁니다. 펼쳤을 때의 버튼은 실제로 동작하지 않습니다.", 17, 2, 17, 10));
    rows.push_back(Heading(L"Now Bar 항목"));
    rows.push_back(Pref(writer, L"디스코드 통화 중", L"디스코드가 마이크를 쓰는 동안 통화 시간을 표시합니다", "LiveCall", true));
    rows.push_back(Pref(writer, L"Claude 답변 중", L"Claude 데스크톱 앱이 답을 쓰는 동안 채팅 이름과 생각한 시간을 표시합니다", "LiveClaude", true));
    rows.push_back(Pref(writer, L"Antigravity 응답 중", L"Antigravity 에이전트가 응답을 생성하는 동안 작업 이름과 경과 시간을 표시합니다", "LiveAntigravity", true));
    rows.push_back(Pref(writer, L"ChatGPT 답변 중", L"ChatGPT 앱이 응답을 생성하는 동안 대화 이름과 경과 시간을 표시합니다", "LiveChatGPT", true));
    rows.push_back(Pref(writer, L"빅스비", L"Windows용 빅스비가 열려 있거나 음성을 듣는 동안 라이브 액티비티로 표시합니다. 누르면 빅스비가 열립니다", "LiveBixby", true));
    rows.push_back(Pref(writer, L"Gemini 답변 중", L"Gemini 앱이 응답을 생성하는 동안 대화 이름과 경과 시간을 표시합니다", "LiveGemini", true));
    rows.push_back(Pref(writer, L"Strata 응답 중", L"데스크톱 앱이 응답하는 동안 경과 시간을 표시합니다", "LiveStrata", true));
    rows.push_back(Pref(writer, L"LM Studio 응답 중", L"데스크톱 앱이 응답하는 동안 경과 시간을 표시합니다", "LiveLMStudio", true));
    rows.push_back(Pref(writer, L"OpenCode 응답 중", L"데스크톱 앱이 응답하는 동안 경과 시간을 표시합니다", "LiveOpenCode", true));
    rows.push_back(Pref(writer, L"다운로드와 파일 복사", L"웨일·크롬·엣지의 다운로드와 파일 탐색기의 복사 진행률을 표시합니다", "LiveTransfer", true));
    rows.push_back(Pref(writer, L"마이크·카메라 사용 중", L"마이크나 카메라를 쓰는 앱을 표시합니다", "LivePrivacy", true));
    rows.push_back(Pref(writer, L"블루투스 기기 연결", L"Galaxy Buds의 연결·배터리 알림을 라이브 액티비티로 표시합니다 (일반 블루투스 기기 연결은 표시하지 않습니다)", "LiveBuds", true));
    rows.push_back(Pref(writer, L"방해 금지", L"방해 금지가 켜져 있는 동안 표시하고, 눌러서 바로 끌 수 있습니다", "LiveQuiet", true));
    rows.push_back(Pref(writer, L"휴대폰 통화", L"휴대폰과 연결 또는 삼성 전화로 PC에서 통화하는 동안 앱 아이콘과 통화 시간을 표시합니다", "LivePhone", true));
    rows.push_back(Pref(writer, L"스팀 다운로드", L"스팀이 게임을 받거나 업데이트하는 동안 진행률과 속도를 표시합니다", "LiveSteam", true));
    rows.push_back(Pref(writer, L"퀵 쉐어", L"퀵 쉐어의 송수신 진행 상태와 알림을 표시합니다 (갤럭시 커넥트·삼성 인터넷 도우미 알림은 일반 알림으로 처리됩니다)", "LiveQuickShare", true));
    rows.push_back(Pref(writer, L"Prism 오버라이드", L"Prism 앱이 찾은 내 다른 기기(폰 등)가 재생 중이면 기기 이름과 곡을 표시합니다. 누르면 Prism이 그 재생을 이 PC로 가져옵니다", "LivePrismOverride", true));
    rows.push_back(Note(L"집중 세션은 작업표시줄 오른쪽 상태 캡슐(시계 쪽)을 마우스 오른쪽 버튼으로 눌러 시작합니다.", 17, 2, 17, 10));
    rows.push_back(Heading(L"전체화면 미디어"));
    Block open = Buttons({L"전체화면 미디어 열기"}, [writer](int) { writer.Act("fullscreen-media"); }, 15, 8, 15, 12);
    open.stretch = true;
    rows.push_back(open);
    rows.push_back(PrefSlider(writer, L"전체화면 미디어 시계 크기", "focus", "FullscreenClockPercent", 100, 50, 200, 5, L"%"));
    rows.push_back(Heading(L"접힌 화면 위젯"));
    rows.push_back(Pref(writer, L"접힌 화면 위젯", L"전체화면 미디어를 접으면 시간 아래에 위젯을 표시합니다", "FullscreenWidgets", true));
    rows.push_back(Note(L"위젯은 접힌 화면에서 우클릭하거나 길게 누르면 그 자리에서 바로 편집됩니다. 끌어서 옮기고, 아래 막대로 크기를 바꾸거나 추가·제거할 수 있습니다. 왼쪽·오른쪽 아래 앱은 버튼을 눌러 선택하고 우클릭으로 바꿉니다.",
                        17, 10, 17, 10));
}

static void ReadFullscreenTiles(auto& writer, Block& sizes, auto& tiles, auto& family) {
    std::vector<std::wstring> labels{L"표시 안 함"}, tokens{L""};
    for (const auto& span : family.spans) {
        std::wstring label = span;
        label[1] = L'×';
        labels.push_back(label);
        tokens.push_back(std::wstring(family.key) + L":" + span);
    }
    std::wstring key = family.key;
    sizes.children.push_back(Combo(
        family.title, labels,
        [tiles, tokens] {
            auto saved = tiles();
            for (size_t i = 1; i < tokens.size(); ++i)
                if (std::find(saved.begin(), saved.end(), tokens[i]) != saved.end()) return int(i);
            return 0;
        },
        [writer, tiles, tokens, key](int index) {
            // SetFullscreenTile: a changed size keeps its place, a new tile goes last.
            auto current = tiles();
            auto at = std::find_if(current.begin(), current.end(),
                                   [&key](const std::wstring& token) { return token.substr(0, token.find(L':')) == key; });
            if (index == 0) {
                if (at != current.end()) current.erase(at);
            } else if (at != current.end()) {
                *at = tokens[size_t(index)];
            } else {
                current.push_back(tokens[size_t(index)]);
            }
            writer.Set("FullscreenTiles", current);
        }));
}

static void AddFullscreenActions(auto& writer, auto& rows) {
    rows.push_back(Heading(L"빠른 실행 버튼"));
    std::vector<std::wstring> values{L""}, labels{L"없음"};
    for (const auto& key : toggles::Order()) {
        const toggles::Spec* spec = toggles::Find(key);
        if (!spec) continue;
        values.push_back(key);
        labels.push_back(spec->title);
    }
    for (int slot = 0; slot < 2; ++slot) {
        auto actions = [writer] {
            auto saved = writer.prefs().List("FullscreenActions");
            // An empty saved list means none; only a missing one takes the defaults.
            if (!writer.prefs().Has("FullscreenActions")) saved = {L"capture", L"mute"};
            saved.resize(2);
            return saved;
        };
        rows.push_back(Combo(
            slot == 0 ? L"첫 번째 빠른 실행 버튼" : L"두 번째 빠른 실행 버튼", labels,
            [actions, values, slot] {
                auto at = std::find(values.begin(), values.end(), actions()[size_t(slot)]);
                return at == values.end() ? 0 : int(at - values.begin());
            },
            [writer, actions, values, slot](int index) {
                auto next = actions();
                next[size_t(slot)] = values[size_t(index)];
                // The second picker keeps slot 1 even when slot 0 is empty. Only trailing empty slots are omitted.
                while (!next.empty() && next.back().empty())
                    next.pop_back();
                writer.Set("FullscreenActions", next);
            }));
    }
}

static void AddNowBarRows(auto& writer, auto& rows) {
    rows.push_back(Heading(L"라이브 액티비티"));
    rows.push_back(Pref(writer, L"라이브 액티비티 표시", L"작업표시줄 옆에 재생 중인 미디어, 타이머, 스톱워치, 화면 녹화를 표시합니다", "ShowNowBar", true));
    rows.push_back(Note(L"타이머와 스톱워치는 Windows 시계 앱에서 시작·일시정지하면 표시됩니다. 화면 녹화는 캡처 도구, Xbox Game Bar, OBS, ShareX가 녹화 파일을 만드는 동안 표시됩니다.",
                        17, 6, 17, 10));
    rows.push_back(DisplayChoice(writer, L"라이브 액티비티 표시 모니터", "NowBarMonitor"));
    rows.push_back(Pref(writer, L"머물면 펼치기", L"미디어 위에 포인터를 잠시 올려 두면 플레이어가 펼쳐지고, 벗어나면 다시 접힙니다", "NowBarHoverOpen", true));
    rows.push_back(Pref(writer, L"로그인 코드", L"새 알림에 인증 코드가 있으면 남은 시간과 함께 표시합니다. 누르면 코드가 복사됩니다", "LiveLoginCodes", true));
    rows.push_back(Note(L"검색에 \"타이머 10분\", \"집중 25\", \"18% of 240\"처럼 입력하면 바로 시작하거나 계산합니다. 파일을 라이브 액티비티나 아일랜드에 끌어다 놓으면 보관함에 담깁니다.",
                        17, 6, 17, 10));
    rows.push_back(Heading(L"작업표시줄 위젯"));
    rows.push_back(Pref(writer, loc::Say(L"하단바 위젯 표시", L"Show lower bar widgets", L"下部バーのウィジェットを表示", L"显示底栏小组件"),
        loc::Say(L"꺼도 선택한 위젯과 순서는 유지됩니다.", L"Turning this off keeps your widgets and their order.",
                 L"オフにしてもウィジェットと並び順は保持されます。", L"关闭后保留小组件及其顺序。"),
        "ShowLowerBarWidgets", true));
    rows.push_back(Note(loc::Say(L"하단바의 위젯을 왼쪽이나 오른쪽으로 끌어 순서를 바꿀 수 있습니다.",
        L"Drag a widget left or right on the lower bar to reorder it.",
        L"下部バーのウィジェットを左右にドラッグすると並び替えられます。", L"在底栏左右拖动小组件即可重新排序。"),14,4,14,8));
    BarWidgetRows(writer, rows, "BarWidgets", L"system,weather,focus");
    if(writer.prefs().Flag("CompanionTopBar",false)){
        rows.push_back(Heading(L"상단 상태 표시줄 위젯"));
        rows.push_back(Note(loc::Say(L"왼쪽에는 날씨와 세계 시각, 오른쪽에는 CPU와 메모리가 표시됩니다. 공간이 좁으면 날씨가 접힙니다.",
            L"Weather and world time stay on the left; CPU and memory stay on the right. Weather is omitted when space is tight.",
            L"左側に天気と世界時計、右側にCPUとメモリが表示されます。狭い場合は天気を非表示にします。",
            L"左侧显示天气和世界时钟，右侧显示 CPU 和内存。空间不足时隐藏天气。"),14,4,14,8));
    }else{
        rows.push_back(Heading(L"상단 상태 표시줄 위젯"));
        rows.push_back(Note(loc::Say(L"왼쪽이나 오른쪽을 선택하세요. 상단바에서도 위젯을 끌어서 옮길 수 있어요.",
            L"Choose a side here, or drag the widget directly on the top bar.",L"左右を選ぶか、上部バーのウィジェットをドラッグします。",L"选择左侧或右侧，也可直接拖动顶栏小组件。"),14,4,14,8));
        BarWidgetRows(writer, rows, "TopBarWidgets", L"system,weather,world");
        Block localWidgets{Kind::Expander};
        localWidgets.title=loc::Say(L"일정 · 할 일 · 시스템",L"Calendar, tasks and system",L"予定・タスク・システム",L"日程、待办和系统");
        static const std::pair<const wchar_t*,const wchar_t*> localReference[]={{L"calendar",L"일정"},{L"todo",L"할 일"},{L"apps",L"CPU 사용량 높은 앱"},{L"screentime",L"화면 사용 시간"},{L"timeline",L"하루 타임라인"}};
        for(const auto& [id,title]:localReference)localWidgets.children.push_back(BarWidget(writer,"TopBarWidgets",L"system,weather,world",id,loc::T(title),
            loc::Say(L"이 PC에서 확인할 수 있는 정보만 표시",L"Shows what this PC can provide",L"このPCで確認できる情報のみ表示",L"只显示此电脑可提供的内容")));
        rows.push_back(std::move(localWidgets));
    }
}

static std::vector<std::wstring> CityColumn(const wchar_t* const cities::City::* column) {
    std::vector<std::wstring> values;
    for (const auto& city : cities::kAll) values.push_back(city.*column);
    return values;
}

static void AddBarWidgetRows(auto& writer, auto& rows) {
    rows.push_back(Heading(L"세계 시각"));
    rows.push_back(TextCombo(writer, L"세계 시각 도시", "BarWidgetZone", L"UTC", CityColumn(&cities::City::zone), CityColumn(&cities::City::name)));
    rows.push_back(Heading(L"Now Bar 표시 방식"));
    rows.push_back(Combo(L"라이브 액티비티 스타일", {L"새 나우바", L"기존 스타일", L"삼성 헤드라인"},
                         [writer] { const int v = writer.prefs().Int("NowBarStyle", 1); return v == 2 ? 2 : v == 0 ? 1 : 0; },
                         [writer](int value) { writer.Set("NowBarStyle", value == 2 ? 2 : value == 0 ? 1 : 0); }));
    rows.back().detail = L"새 나우바는 자동으로 흐르는 제목과 재생 중에만 나타나는 웨이브를 사용합니다";
    rows.push_back(Choice(writer, L"미디어 플레이어 펼침 스타일", L"큰 커버는 앨범 이미지를 위로 펼쳐 표시합니다", "NowBarLargeCover", false, L"기본", L"큰 커버"));
    rows.push_back(Pref(writer, L"측면 미디어 세로 캡슐", L"왼쪽·오른쪽 작업표시줄에서 커버와 재생 표시를 세로로 배치합니다", "NowBarSideCapsule", false));
    rows.push_back(Chips(L"여러 개일 때", {L"옆으로 나란히", L"한 칸에서 전환"}, 2,
                         [writer] { return std::clamp(writer.prefs().Int("NowBarStack", 0), 0, 1); }, [writer](int value) { writer.Set("NowBarStack", value); }));
    rows.push_back(Note(L"옆으로 나란히는 공간이 있는 만큼 옆에 이어 표시합니다. 한 칸에서 전환은 갤럭시처럼 한 자리에 하나씩 보여 주고, "
                        L"위아래로 끌거나 마우스 휠로 넘깁니다. 새 항목이 생기면 그 항목으로 넘어갑니다.", 17, 2, 17, 10));
    rows.push_back(Chips(L"Now Bar 모양", {L"공간이 모자랄 때 원형", L"항상 원형"}, 2,
                         [writer] { return std::clamp(writer.prefs().Int("NowBarRound", 0), 0, 1); }, [writer](int value) { writer.Set("NowBarRound", value); }));
    // only for the side-by-side display; "항상 원형" keeps the leftmost item open.
    rows.back().visible = [writer] { return writer.prefs().Int("NowBarStack", 0) == 0; };
    rows.back().detail = L"원형으로 줄어들 때도 아래에서 고른 항목 하나는 펼쳐 둡니다";
    // which one stays open among the rounds (side by side only).
    rows.push_back(Chips(L"우선 펼칠 Now Bar", {L"맨 왼쪽", L"가운데", L"맨 오른쪽"}, 3,
                         [writer] { return std::clamp(writer.prefs().Int("NowBarOpen", 0), 0, 2); }, [writer](int value) { writer.Set("NowBarOpen", value); }));
    rows.back().visible = [writer] { return writer.prefs().Int("NowBarStack", 0) == 0; };
    rows.back().detail = L"가운데는 화면 가운데에 오는 항목을 펼칩니다. 왼쪽 작업 표시줄이 길어 가운데에 닿지 못하면 맨 왼쪽 항목을 펼칩니다";
    const auto automatic = [writer] { return prefs::MediaWidthAuto(writer.prefs().Snapshot()); };
    rows.push_back(Toggle(L"미디어 플레이어 너비 자동", L"제목이 길면 늘어나고 짧으면 줄어듭니다. 끄면 너비를 직접 정합니다", [automatic] { return automatic() ? 1 : 0; },
                          [writer](int value) { writer.Set(prefs::kMediaWidthAuto, value != 0); }));
    rows.push_back(PrefSlider(writer, L"미디어 플레이어 너비", "play", prefs::kMediaWidth.key, prefs::kMediaWidth.fallback, prefs::kMediaWidth.low,
                              prefs::kMediaWidth.high, 10, L"px"));
    rows.back().visible = [automatic] { return !automatic(); };
    rows.back().detail = L"접힌 미디어 플레이어의 너비를 고정합니다. 제목이 길면 흘러가며 표시됩니다";
    rows.push_back(Pref(writer, L"나우바 윤곽선", L"미디어 플레이어와 다른 나우바 항목 가장자리에 얇은 윤곽선을 그립니다", "NowBarOutline", true));
}

static std::wstring Trimmed(std::wstring text) {
    while (!text.empty() && (text.front() == L' ' || text.front() == L'\t')) text.erase(text.begin());
    while (!text.empty() && (text.back() == L' ' || text.back() == L'\t')) text.pop_back();
    return text;
}

static void AddReminderRows(auto& writer, auto& rows) {
    rows.push_back(Heading(L"리마인더 · Google Tasks"));
    Block remStatus = Note(L"", 15, 4, 15, 6);
    remStatus.text = [] { return google_tasks::StatusText(); };
    remStatus.muted = false;
    rows.push_back(remStatus);
    rows.push_back(Buttons({L"새 리마인더 추가", L"지금 동기화"}, [writer](int button) {
        writer.Act(button == 0 ? "reminders-add" : "reminders-sync");
    }, 12, 2, 12, 6));
    rows.push_back(Buttons({L"Google Tasks 연결", L"연결 해제"}, [writer](int button) {
        writer.Act(button == 0 ? "reminders-connect" : "reminders-disconnect");
    }, 12, 2, 12, 8));
    rows.push_back(Note(L"Google Tasks와 양방향 동기화하려면 Google Cloud Console에서 데스크톱 앱 OAuth 2.0 클라이언트 ID를 발급받아 아래에 입력한 뒤 'Google Tasks 연결'을 누르세요. 토큰은 Windows DPAPI로 암호화해 로컬에만 저장됩니다.", 15, 2, 15, 6));
    Block clientId{Kind::Input};
    clientId.title = L"Client ID 저장";
    clientId.text = [writer] { return writer.prefs().Text("GoogleTasksClientId"); };
    clientId.submit = [writer](const std::wstring& value) {
        const std::wstring trimmed = Trimmed(value);
        writer.Set("GoogleTasksClientId", trimmed);
        writer.context.status(trimmed.empty() ? L"Client ID를 지웠습니다" : L"Google Tasks Client ID를 저장했습니다");
    };
    rows.push_back(clientId);
    Block clientSecret{Kind::Input};
    clientSecret.title = L"Client Secret 저장";
    clientSecret.text = [writer] { return writer.prefs().Text("GoogleTasksClientSecret"); };
    clientSecret.submit = [writer](const std::wstring& value) {
        const std::wstring trimmed = Trimmed(value);
        writer.Set("GoogleTasksClientSecret", trimmed);
        writer.context.status(trimmed.empty() ? L"Client Secret을 지웠습니다" : L"Google Tasks Client Secret을 저장했습니다");
    };
    rows.push_back(clientSecret);
}

static Section AddDualClockZone(auto& writer, auto& rows) {
    rows.push_back(Heading(L"시계"));
    rows.push_back(TextCombo(writer, L"듀얼 시계 도시", "DualClockZone", L"GMT Standard Time", CityColumn(&cities::City::zone), CityColumn(&cities::City::name)));
    rows.push_back(Heading(L"날씨 위치"));
    rows.push_back(Pref(writer, L"PC 위치 자동 사용", L"Windows 위치 서비스로 찾은 대략의 좌표로 날씨를 조회합니다. Windows 위치 권한이 켜져 있어야 합니다",
                        "WeatherAutoLocation", false));
    rows.push_back(Note(L"입력한 지역 이름과 좌표가 날씨 조회를 위해 날씨 제공 서비스로 전송됩니다. 자동 위치를 끄고 비워 두면 전송하지 않습니다.", 15, 0, 15, 6));
    Block input{Kind::Input};
    input.title = L"적용";
    input.text = [writer] { return writer.prefs().Text("WeatherPlace"); };
    // WeatherService.SetPlace looks the name up first; its line shows under the box.
    auto line = std::make_shared<std::wstring>();
    input.submit = [writer, line](const std::wstring& value) {
        if (!writer.context.host->place) return;
        writer.context.host->place(value, [writer, line](const std::wstring& result) {
            *line = result;
            writer.prefs().Load();
            writer.context.refresh();
        });
    };
    rows.push_back(input);
    Block found = Note(L"", 15, 4, 15, 4);
    found.text = [line] { return *line; };
    rows.push_back(found);

    AddReminderRows(writer, rows);
    return {L"라이브 액티비티", "play", std::move(rows)};
}

Section Media(const Writer& w) {
    std::vector<Block> rows;
    AddNowBarRows(w, rows);
    AddBarWidgetRows(w, rows);
    AddNotificationRows(w, rows);

    // The per-widget size list, folded behind a chip.
    Block sizes{Kind::Expander};
    sizes.title = L"위젯별 크기를 목록에서 고르기";
    sizes.detail = L"위젯별 크기 목록 접기";
    sizes.chip = true;
    const std::vector<std::wstring> defaults{L"weather:2x2", L"moon:1x1", L"rain:1x1", L"gauges:2x1", L"calendar:2x2", L"todo:2x2"};
    auto tiles = [w, defaults] {
        auto saved = w.prefs().List("FullscreenTiles");
        return w.prefs().Has("FullscreenTiles") ? saved : defaults;
    };
    for (const auto& family : Families()) {
        ReadFullscreenTiles(w, sizes, tiles, family);
    }
    rows.push_back(sizes);

    AddFullscreenActions(w, rows);

    rows.push_back(Heading(L"YouTube 커버"));
    rows.push_back(Toggle(
        L"YouTube 고화질 커버",
        std::wstring(w.prefs().Text("YouTubeArtworkTrack").empty() ? L"" : L"현재 영상만 허용됨 · ") +
            L"웨일·크롬·엣지·삼성 인터넷의 방문 기록에서 재생 중인 제목과 같은 YouTube 영상을 찾아, YouTube 이미지 서버에서 고화질 커버를 가져옵니다",
        [w] { return w.prefs().Flag("YouTubeHighResArtwork", false) ? 1 : 0; },
        [w](int value) {
            w.Write(
                [value](Json& data) {
                    data.Set("YouTubeHighResArtwork", Json::Of(value != 0));
                    data.Set("YouTubeArtworkTrack", Json());
                },
                "YouTubeHighResArtwork");
        }));
    return AddDualClockZone(w, rows);
}

Section ChargeSound(const Writer& w) {
    std::vector<Block> rows;
    rows.push_back(Heading(L"충전 연결음"));
    rows.push_back(Pref(w, L"충전 연결음", L"충전기를 새로 연결하면 선택한 소리 파일을 재생합니다", "ChargeSoundEnabled", false));
    SoundBlocks(rows, w, "ChargeSoundFile", "ChargeSoundEnabled", L"충전 연결음 선택", L"소리 파일 선택", "sound-charge");
    return {L"충전 소리", "volume", std::move(rows)};
}

static void AddBatteryAlerts(auto& writer, auto& rows) {
    const auto choice = [&](const wchar_t* title, const char* key, std::vector<int> marks, int kind) {
        std::vector<std::wstring> names{L"사용 안 함"};
        for (int mark : marks) names.push_back(std::to_wstring(mark) + L"%");
        Block block = Combo(title, names,
                            [writer, key = std::string(key), marks] {
                                const int now = writer.prefs().Int(key.c_str(), 0);
                                const auto at = std::find(marks.begin(), marks.end(), now);
                                return at == marks.end() ? 0 : int(at - marks.begin()) + 1;
                            },
                            [writer, key = std::string(key), marks, kind](int value) {
                                const int mark = value > 0 && value <= int(marks.size()) ? marks[size_t(value - 1)] : 0;
                                writer.Set(key.c_str(), mark);
                                if (mark) otb_reminder_show(kind, mark, rust::Lang());
                            });
        block.size = 15;
        block.visible = [] { static const bool there = otb_has_battery(); return there; };
        rows.push_back(block);
    };
    rows.push_back(Heading(L"배터리 알림"));
    rows.back().visible = [] { static const bool there = otb_has_battery(); return there; };
    choice(L"충전되면 알리기", "BatteryFullAlert", {80, 85, 90, 95, 100}, 1);
    choice(L"부족하면 알리기", "BatteryLowAlert", {30, 20, 15, 10}, 2);
}

static Section AddPowerControls(auto& writer, auto& rows) {
    AddBatteryAlerts(writer, rows);
    // external monitors' backlight through DDC/CI.
    rows.push_back(Heading(L"외장 모니터"));
    rows.push_back(Chips(L"외장 모니터 밝기 조절", {L"자동", L"항상 켜기", L"끄기"}, 3,
                         [writer] { return std::clamp(writer.prefs().Int("MonitorBrightnessMode", 0), 0, 2); },
                         [writer](int value) { writer.Set("MonitorBrightnessMode", value); }));
    rows.push_back(Note(L"빠른 설정 밝기 슬라이더와 밝기 단축키로 DDC/CI를 지원하는 외장 모니터의 실제 밝기도 바꿉니다. "
                        L"자동은 노트북처럼 내장 화면이 있으면 내장 화면만 조절합니다.", 17, 2, 17, 10));
    rows.push_back(Heading(L"관리자 권한 창"));
    rows.push_back(Toggle(L"관리자 권한 창 지원",
                          L"관리자 권한으로 실행한 게임에서도 Alt+Tab 창 전환이 되고, 최소화된 관리자 권한 창을 독에서 눌러 다시 켤 수 있습니다. 켜거나 끌 때 Windows 확인이 한 번 나옵니다. One TaskBar 본체는 일반 권한으로 실행되므로 알림 연결도 그대로 쓸 수 있습니다",
                          [writer] { return writer.context.host->state && writer.context.host->state("admin") ? 1 : 0; },
                          [writer](int value) { writer.Act("admin", value); }));
    // The helper is a copy in Program Files that only Windows' own prompt may replace.
    auto outdated = [] { return admin::Outdated(); };
    rows.push_back(Note(L"관리자 권한 도우미가 이전 버전입니다. 업데이트해야 관리자 권한 게임에서 Windows 키와 Alt+Tab이 제대로 동작합니다.", 15, 6, 15, 4));
    rows.back().visible = outdated;
    rows.push_back(Buttons({L"도우미 업데이트"}, [writer](int) { writer.Act("admin", 1); }, 12, 2, 12, 12));
    rows.back().visible = outdated;
    rows.push_back(Heading(L"전력 표시"));
    Block power{Kind::Power};
    power.title = L"배터리 없는 PC 전력 표시";
    power.detail = L"0: 숨김 · 1~9999 W: 이 PC의 최대 전력. 실시간 표시를 켜면 이 값을 기준으로 현재 사용량을 계산합니다";
    power.get = [writer] { return std::clamp(writer.prefs().Int("DesktopPowerWatts", 0), 0, 9999); };
    power.set = [writer](int value) { writer.Set("DesktopPowerWatts", value); };
    rows.push_back(power);
    // live power for PCs without a battery.
    rows.push_back(Pref(writer, L"PC 전력 실시간 표시",
                        L"배터리 없는 PC에서 위 최대 W를 기준으로 현재 사용량을 계산해 아이콘을 채웁니다. Energy Meter 센서가 있으면 그 값을, 없으면 CPU 사용률과 NVIDIA 그래픽카드 측정값으로 추정합니다",
                        "DesktopPowerLive", true));
    rows.push_back(Pref(writer, L"전력 5초 평균 표시", L"작업표시줄과 빠른 설정의 전력(W)을 5초마다 평균값으로 갱신합니다", "PowerAverage5s", false));
    rows.push_back(PrefSlider(writer, L"전력 보정 (W)", "bolt", "PowerCalibration", 0, -300, 300, 5, L" W"));
    rows.back().detail = L"추정값에 더하거나 뺄 값입니다. 전력계나 스마트 플러그의 실제 값과 맞을 때까지 조절하세요. 노트북은 배터리가 알려 주는 값을 그대로 씁니다";
    rows.push_back(Pref(writer, L"PC 배터리 영역을 충전 아이콘으로 표시",
                        L"배터리 없는 PC에서도 작업표시줄과 빠른 설정의 배터리 영역을 충전 중 모양(번개, 충전 색, 흰 숫자)으로 그립니다", "DesktopChargeIcon", false));
    return {L"PC 호환성", "computer", std::move(rows)};
}

Section Hardware(const Writer& w) {
    std::vector<Block> rows;
    rows.push_back(Heading(L"성능과 전력"));
    rows.push_back(Pref(w, L"가벼운 효과",
                        L"포인터를 따라 움직이는 유리 빛, 리퀴드 글래스, 미디어 전환의 배경 흐림을 끄고 파형·제목 갱신을 줄입니다. 사양이 낮은 PC는 자동으로 켜집니다",
                        "LightEffects", false));
    rows.back().visible = [w] { return w.prefs().Int("UIVersion", 85) >= 95; };
    rows.push_back(Pref(w, L"60Hz 모드", L"120Hz 화면에서도 애니메이션을 60프레임으로 제한해 발열과 전력 사용을 줄입니다. 앱을 다시 시작하면 적용됩니다", "Limit60Hz", false));
    // where the battery number shows watts instead of percent.
    rows.push_back(Heading(L"배터리 표시"));
    rows.push_back(Pref(w, L"작업표시줄 배터리를 출력(W)으로 표시", L"노트북에서 작업표시줄 배터리의 숫자를 퍼센트 대신 현재 충전·방전 전력(W)으로 보여 줍니다",
                        "DockPowerWatts", false));
    rows.push_back(Pref(w, L"빠른 설정 배터리를 출력(W)으로 표시", L"빠른 설정창의 배터리 숫자를 현재 전력(W)으로 보여 줍니다. 빠른 설정창의 배터리 옆 %/W 버튼으로도 바꿀 수 있습니다",
                        "QuickPowerWatts", false));
    rows.push_back(Pref(w, L"빠른 설정: 충전 중에만 충전 W 표시", L"켜면 빠른 설정 배터리가 충전기에 연결됐을 때만 현재 충전 와트를 보여 주고, 뽑으면 퍼센트로 돌아갑니다",
                        "QuickPowerChargeOnly", false));
    rows.push_back(Heading(L"블루투스와 Galaxy Buds"));
    rows.push_back(Pref(w, L"Galaxy Buds 연결 팝업", L"버즈 연결 정보를 오른쪽 아래에 표시합니다. 등록된 기기의 상태 변경만 감지합니다",
                        "BudsConnectionPopups", true));
    return AddPowerControls(w, rows);
}

Section Recovery(const Writer& w) {
    std::vector<Block> rows;
    rows.push_back(Heading(L"긴급 종료"));
    rows.push_back(Pref(w, L"긴급 종료 단축키", L"Ctrl + Shift + Tab + 1 · One TaskBar 종료 및 Windows 작업표시줄 복원", "EmergencyExit", true));
    rows.push_back(Buttons({L"One TaskBar 종료"}, [w](int) { w.Act("quit"); }));
    return {L"복구", "shield", std::move(rows)};
}

Block Info(const std::wstring& label, const std::wstring& value) {
    Block block{Kind::Info};
    block.title = label;
    block.detail = value;
    return block;
}

static void CheckReleaseAnswer(auto& writer, auto& rows) {
    // The update check's answer, kept while the app runs.
    static std::wstring answer;
    static bool asking = false;
    Block line = Note(L"", 15, 2, 15, 4);
    line.text = [] { return answer; };
    line.muted = false;
    rows.push_back(line);
    rows.push_back(Buttons({L"업데이트 확인", L"릴리스 페이지", L"피드백 보내기"}, [writer](int button) {
        if (button == 1) writer.Act("releases");
        if (button == 2) writer.Act("feedback", writer.prefs().Int("UIVersion", 95));
        if (button != 0 || asking || !writer.context.host->update) return;
        asking = true;
        answer = L"GitHub 릴리스를 확인하는 중…";
        writer.context.refresh();
        writer.context.host->update(writer.prefs().Flag("BetaUpdates", false), [writer](const std::wstring& text) {
            asking = false;
            answer = text;
            writer.context.refresh();
        });
    }, 12, 2, 12, 12));
    rows.push_back(Buttons({L"문제 보고서 저장"}, [writer](int) { writer.Act("fault-report"); }, 12, 2, 12, 12));
    // A newer release was found: the installed copy installs it itself.
    Block install = Buttons({L"업데이트 설치"}, [writer](int) {
        if (asking || !writer.context.host->install) return;
        asking = true;
        answer = L"업데이트를 내려받는 중 0%";
        writer.context.refresh();
        writer.context.host->install([writer](const std::wstring& text, bool done) {
            if (done) asking = false;
            answer = text;
            writer.context.refresh();
        });
    }, 12, 2, 12, 12);
    install.stretch = true;
    // Shown once a check has found a newer release that has a verified setup program.
    install.visible = [] { return update::Pending().Ready(); };
    rows.push_back(install);
}

static Section AddClassicRemoval(auto& writer, auto& rows) {
    // Only while an earlier C# installation is still beside this one.
    static bool classic = false;
    classic = maintenance::ClassicPresent();
    rows.push_back(Heading(L"이전 버전 정리"));
    Block old = Note(L"이전 C# 버전이 아직 설치되어 있습니다. 삭제해도 설정, 고정한 앱, 위젯 배치는 남습니다.", 15, 6, 15, 4);
    old.visible = [] { return classic && maintenance::ClassicPresent(); };
    rows.push_back(old);
    Block remove = Buttons({L"이전 C# 버전 삭제"}, [writer](int) { writer.Act("remove-classic"); }, 12, 2, 12, 12);
    remove.stretch = true;
    remove.visible = old.visible;
    rows.push_back(remove);
    return {L"소프트웨어 정보", "settings", std::move(rows)};
}

Section About(const Writer& w) {
    std::vector<Block> rows;
    rows.push_back(Heading(L"언어"));
    Block language = Chips(L"언어", {L"자동 (Windows 설정)", L"한국어", L"English", L"日本語", L"中文"}, 0,
                           [w] {
                               const std::wstring values[] = {L"auto", L"ko", L"en", L"ja", L"zh"};
                               std::wstring saved = w.prefs().Text("Language", L"auto");
                               for (int i = 0; i < 5; ++i)
                                   if (values[i] == saved) return i;
                               return 0;
                           },
                           [w](int index) {
                               const wchar_t* const values[] = {L"auto", L"ko", L"en", L"ja", L"zh"};
                               w.Set("Language", std::wstring(values[index]));
                           });
    language.detail = L"인터페이스 표시 언어를 고릅니다. 바꾸면 열려 있는 화면에 바로 적용됩니다.";
    language.bottom = 6;
    rows.push_back(language);
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring folder = exe;
    folder = folder.substr(0, folder.find_last_of(L'\\') + 1);
    std::wstring beta = update::Beta() ? L" Beta" : L"";
    rows.push_back(Heading(L"앱 정보"));
    rows.push_back(Info(L"현재 버전", L"One TaskBar " + update::Current() + beta));
    rows.push_back(Info(L"상세 버전", update::Detail() + beta + L" · " + update::Architecture() + L" · 빌드 " + TEXT(__DATE__)));
    rows.push_back(Info(L"개발", L"OneTaskBar contributors · GPL-3.0 라이선스"));
    rows.push_back(Info(L"저장소", L"github.com/Bundelldebug/OneTaskBar"));
    rows.push_back(Info(L"설치 위치", folder));
    rows.push_back(Heading(L"업데이트"));
    rows.push_back(Pref(w, L"베타 버전 받기", L"켜면 '업데이트 확인'이 베타(시험판) 릴리스도 찾습니다. 베타는 아직 다듬어지는 중일 수 있습니다", "BetaUpdates", false));
    rows.push_back(Note(L"업데이트는 직접 확인할 때만 GitHub에 접속합니다. 자동으로 확인하거나 정보를 보내지 않습니다.", 15, 10, 15, 4));
    CheckReleaseAnswer(w, rows);
    rows.push_back(Heading(L"백업"));
    rows.push_back(Note(L"설정, 고정한 앱, 앱 폴더, 위젯 배치, 저장한 창 배치와 상용구를 파일 하나로 저장합니다. 상용구는 암호화하지 않고 그대로 들어갑니다. 로그인 정보와 사용 기록은 넣지 않습니다.", 15, 6, 15, 4));
    rows.push_back(Buttons({L"설정 백업", L"설정 복원"}, [w](int button) { w.Act(button ? "backup-restore" : "backup-save"); }, 12, 2, 12, 12));
    return AddClassicRemoval(w, rows);
}

// Moves every block marked `missing` onto one page, under its own section's name, and drops headings left with nothing
// under them.
Section Gather(std::vector<Section>& sections) {
    std::vector<Block> gathered;
    gathered.push_back(Note(L"이 버전에서 아직 동작하지 않는 설정입니다. 바꾼 값은 저장되며, 기능이 구현되면 원래 위치로 돌아갑니다.", 17, 12, 17, 6));
    for (auto& section : sections) {
        std::vector<Block> kept, moved;
        for (auto& block : section.blocks) (block.missing ? moved : kept).push_back(std::move(block));
        for (size_t i = kept.size(); i-- > 0;)
            if (kept[i].kind == Kind::Heading && (i + 1 == kept.size() || kept[i + 1].kind == Kind::Heading))
                kept.erase(kept.begin() + std::ptrdiff_t(i));
        section.blocks = std::move(kept);
        if (moved.empty()) continue;
        gathered.push_back(Heading(section.name));
        for (auto& block : moved) gathered.push_back(std::move(block));
    }
    return {L"미구현 기능", "focus", std::move(gathered)};
}

// The groups of the old pages, put where they show on the screen. Each group is a heading and the blocks under it;
// a group moves whole, keeping its page's visibility (the Fluid groups stay Fluid only).
struct Place {
    const wchar_t* from;     // the old page
    const wchar_t* heading;  // the group's heading on it, or nullptr for every group of that page not listed
    int to;                  // the new page
    const wchar_t* rename = nullptr;
};

struct NewPage {
    const wchar_t* name;
    const char* icon;
    const wchar_t* summary;
    const wchar_t* keywords;
};

namespace {
struct PageOrder {
    enum { General, Taskbar, Top, Live, Media, Notices, Panels, Start, Widgets, Look, Motion, Power, Advanced, About, Count };
};
}

static void CollectVisibleBlocks(auto& places, auto& groups, size_t& sequence, auto& section) {
    auto visible = section.visible;
    std::vector<std::vector<Block>> split;
    for (auto& block : section.blocks) {
        if (block.kind == Kind::Heading || split.empty()) split.emplace_back();
        if (visible) {
            auto own = block.visible;
            block.visible = own ? std::function<bool()>([visible, own] { return visible() && own(); }) : visible;
        }
        split.back().push_back(std::move(block));
    }
    for (auto& blocks : split) {
        const std::wstring heading = blocks.front().kind == Kind::Heading ? blocks.front().title : L"";
        int to = PageOrder::About, order = int(std::size(places));
        for (int i = 0; i < int(std::size(places)); ++i) {
            const auto& place = places[i];
            if (section.name != place.from || (place.heading && heading != place.heading)) continue;
            to = place.to;
            order = i;
            if (place.rename && blocks.front().kind == Kind::Heading) blocks.front().title = place.rename;
            break;
        }
        groups.push_back({to, order, sequence++, std::move(blocks)});
    }
}

static std::vector<Section> OrderSections(auto& old, auto& pages, auto& places) {
    // Within a page the groups keep the order of this table, then their own order.
    struct Group {
        int to, order;
        size_t sequence;
        std::vector<Block> blocks;
    };
    std::vector<Group> groups;
    size_t sequence = 0;
    for (auto& section : old) {
        CollectVisibleBlocks(places, groups, sequence, section);
    }
    std::stable_sort(groups.begin(), groups.end(), [](const Group& a, const Group& b) {
        return a.to != b.to ? a.to < b.to : a.order != b.order ? a.order < b.order : a.sequence < b.sequence;
    });
    std::vector<Section> sections;
    for (int index = 0; index < PageOrder::Count; ++index) {
        Section section{pages[index].name, pages[index].icon, {}};
        section.summary = pages[index].summary;
        section.keywords = pages[index].keywords;
        for (auto& group : groups)
            if (group.to == index)
                for (auto& block : group.blocks) section.blocks.push_back(std::move(block));
        sections.push_back(std::move(section));
    }
    return sections;
}

static std::vector<Section> AssignPageGroups(auto& old, auto& pages) {
    static const Place places[] = {
        {L"데스크톱", L"로그인", PageOrder::General},
        {L"데스크톱", L"휴식 알림", PageOrder::General},
        {L"데스크톱", L"화면 더 어둡게", PageOrder::Look},
        {L"소프트웨어 정보", L"언어", PageOrder::General},
        {L"소프트웨어 정보", L"백업", PageOrder::General},
        {L"데스크톱", nullptr, PageOrder::Taskbar},
        {L"화면", L"수치와 실행 표시", PageOrder::Taskbar},
        {L"라이브 액티비티", L"작업표시줄 위젯", PageOrder::Taskbar},
        {L"Dynamic Island와 상단바", nullptr, PageOrder::Top},
        {L"라이브 액티비티", L"상단 상태 표시줄 위젯", PageOrder::Top},
        {L"라이브 액티비티", L"전체화면 미디어", PageOrder::Media},
        {L"라이브 액티비티", L"접힌 화면 위젯", PageOrder::Media},
        {L"라이브 액티비티", L"빠른 실행 버튼", PageOrder::Media},
        {L"라이브 액티비티", L"YouTube 커버", PageOrder::Media},
        {L"라이브 액티비티", L"세계 시각", PageOrder::Top},
        {L"라이브 액티비티", L"시계", PageOrder::Widgets},
        {L"라이브 액티비티", L"날씨 위치", PageOrder::Widgets},
        {L"라이브 액티비티", L"리마인더 · Google Tasks", PageOrder::Widgets},
        {L"라이브 액티비티", L"테스트", PageOrder::Live},
        {L"라이브 액티비티", nullptr, PageOrder::Live},
        {L"전환과 움직임", L"Now Bar와 미디어", PageOrder::Live, L"미디어 앱 전환"},
        {L"패널 선택", L"알림", PageOrder::Notices},
        {L"플루이드 UI", L"알림", PageOrder::Notices, L"알림 글로우"},
        {L"패널 선택", nullptr, PageOrder::Panels},
        {L"시작과 검색", nullptr, PageOrder::Start},
        {L"바탕화면 위젯", nullptr, PageOrder::Widgets},
        {L"화면", nullptr, PageOrder::Look},
        {L"플루이드 UI", L"뒤쪽 글로우", PageOrder::Look},
        {L"플루이드 UI", L"움직임", PageOrder::Motion, L"플루이드 속도"},
        {L"전환과 움직임", L"충전 효과", PageOrder::Power},
        {L"전환과 움직임", nullptr, PageOrder::Motion},
        {L"충전 소리", nullptr, PageOrder::Power},
        {L"PC 호환성", L"관리자 권한 창", PageOrder::Advanced},
        {L"PC 호환성", nullptr, PageOrder::Power},
        {L"복구", nullptr, PageOrder::Advanced},
        {L"소프트웨어 정보", L"이전 버전 정리", PageOrder::Advanced},
        {L"소프트웨어 정보", nullptr, PageOrder::About},
    };
    return OrderSections(old, pages, places);
}

std::vector<Section> Regroup(std::vector<Section> old) {
    static const NewPage pages[PageOrder::Count] = {
        {L"일반", "settings", L"자동 시작, 언어, 색 모드와 백업", L"일반 백업 복원 backup restore 로그인 자동 시작 언어 다크 라이트 색 모드 general startup language dark light theme"},
        {L"작업표시줄", "desktops", L"독 위치, 크기, 버튼과 시계", L"독 작업표시줄 바탕화면 데스크톱 스타일 위치 크기 여백 정렬 시계 버튼 배경 위젯 하단바 순서 재정렬 dock taskbar desktop style clock lower bar widgets reorder"},
        {L"상단바와 아일랜드", "notification", L"Dynamic Island와 상단 상태 표시줄", L"다이나믹 아일랜드 상단바 상단 상태 표시줄 검은 띠 dynamic island topbar status bar"},
        {L"라이브 액티비티", "play", L"Now Bar와 진행 중인 활동", L"나우바 라이브 액티비티 디스코드 Claude Antigravity ChatGPT Gemini Strata LM Studio OpenCode 빅스비 다운로드 방해 금지 스팀 통화 퀵쉐어 로그인 코드 now bar live activity"},
        {L"미디어와 전체화면", "headphones", L"전체화면 미디어와 YouTube 커버", L"미디어 음악 전체화면 접힌 화면 빠른 실행 유튜브 YouTube 커버 media music fullscreen cover"},
        {L"알림", "notification", L"알림센터, 팝업과 알림음", L"알림 알림센터 팝업 알림음 표시 점 글로우 notification popup sound badge"},
        {L"빠른 설정과 패널", "edit", L"빠른 설정, 트레이와 입력", L"빠른 설정 패널 트레이 데스크톱 전환 슬라이더 윤곽선 quick settings panel tray"},
        {L"시작과 검색", "search", L"시작 화면, 검색, 창 전환과 앱 정리", L"시작 검색 휴대폰 Alt+Tab 창 전환 앱 폴더 start search phone link apps folder alt tab"},
        {L"바탕화면 위젯", "apps", L"위젯 배치, 재질, 시계, 날씨와 리마인더", L"위젯 바탕화면 재질 시계 날씨 도시 위치 리마인더 구글 태스크 Google Tasks reminder tasks widget clock weather city location"},
        {L"모양", "photo", L"유리, 블러, 아이콘과 배경", L"모양 화면 블러 흐림 투명 리퀴드 글래스 굴절 글로우 아이콘 스퀘어클 배경 잠금화면 상태 영역 glass blur icon wallpaper glow look"},
        {L"움직임", "motion", L"애니메이션과 전환 속도", L"애니메이션 속도 플루이드 전환 앱 실행 효과 모션 animation motion transition speed"},
        {L"배터리와 기기", "battery", L"충전, 전력 표시, 블루투스와 모니터", L"배터리 충전 연결음 애니메이션 전력 와트 W 성능 60Hz 블루투스 버즈 Galaxy Buds 외장 모니터 밝기 battery charging power bluetooth monitor"},
        {L"고급", "shield", L"관리자 권한 창, 긴급 종료와 정리", L"고급 관리자 권한 긴급 종료 복구 이전 버전 정리 advanced administrator emergency recovery"},
        {L"정보", "settings", L"업데이트와 앱 정보", L"정보 업데이트 버전 저장소 about update version"},
    };
    return AssignPageGroups(old, pages);
}

static int MapSourcePages(auto& tree, auto& append, int& parent, bool& split, bool& reuseRoot, Section& source) {
    int page = parent;
    if (!reuseRoot && tree[size_t(parent)].name != source.name) {
        Section destination{source.name, source.icon, {}};
        destination.summary = std::move(source.summary);
        page = append(std::move(destination), parent);
    }
    tree[size_t(page)].keywords = std::move(source.keywords);
    if (!split) {
        tree[size_t(page)].blocks = std::move(source.blocks);
        return page;
    }
    for (size_t first = 0; first < source.blocks.size();) {
        size_t end = first + 1;
        while (end < source.blocks.size() && source.blocks[end].kind != Kind::Heading) ++end;
        const Block& heading = source.blocks[first];
        int child = page;
        if (heading.kind == Kind::Heading && heading.title != source.name && end > first + 1) {
            for (int entry : tree[size_t(page)].destinations)
                if (tree[size_t(entry)].name == heading.title) child = entry;
            if (child == page) {
                Section section{heading.title, source.icon, {}};
                section.visible = heading.visible;
                for (size_t n = first + 1; n < end; ++n) {
                    const auto& row = source.blocks[n];
                    if (row.kind == Kind::Note || row.title.empty() || row.title == heading.title) continue;
                    section.summaryParts.push_back(row.title);
                    if (section.summaryParts.size() == 2) break;
                }
                child = append(std::move(section), page);
            }
            ++first;
        }
        for (; first < end; ++first)
            tree[size_t(child)].blocks.push_back(std::move(source.blocks[first]));
    }
    return page;
}

static std::vector<Section> BuildApplicationTree(auto& writer, auto& tree, auto& append, auto& menu, const int& top) {
    for (int section : tree[size_t(top)].destinations) {
        if (tree[size_t(section)].name != L"상단 상태 표시줄 위젯") continue;
        auto& blocks = tree[size_t(section)].blocks;
        auto nested = std::find_if(blocks.begin(), blocks.end(), [](const Block& b) { return b.kind == Kind::Expander; });
        if (nested == blocks.end()) continue;
        Section child{L"일정 · 할 일 · 시스템", "apps", std::move(nested->children)};
        child.summary = L"일정, 할 일, 화면 사용 시간";
        blocks.erase(nested);
        append(std::move(child), section);
        break;
    }
    const int hover = menu(L"포인터로 열기", "desktops", L"포인터를 잠시 올려 열 항목을 선택하세요", top);
    auto& toggles = tree[size_t(hover)].blocks;
    for (const auto& [label, key] : std::initializer_list<std::pair<const wchar_t*, const char*>>{
             {L"상단바 홈", "TopBarHoverHome"}, {L"달력", "TopBarHoverCalendar"},
             {L"알림", "TopBarHoverNotifications"}, {L"클립보드", "TopBarHoverClipboard"},
             {L"소리 출력", "TopBarHoverOutput"}})
        toggles.push_back(Pref(writer, label, L"", key, false));
    return tree;
}

static void GroupLayoutPages(const int& layout, const int& panels, const int& events, const int& look, const int& devices,
    auto& group) {
    group(L"시작과 검색", layout);
    group(L"바탕화면 위젯", layout);
    group(L"알림", panels);
    group(L"빠른 설정과 패널", panels);
    group(L"라이브 액티비티", events);
    group(L"미디어와 전체화면", events);
    group(L"모양", look);
    group(L"움직임", look);
    group(L"배터리와 기기", devices, true, true);
}

static void CollectMissingPages(Section& missing, auto& tree, auto& append, const int& about, const int& version) {
    tree[size_t(version)].versionPicker = true;
    if (missing.blocks.size() > 1) {
        missing.summary = L"이 버전에서 지원하지 않는 설정";
        append(std::move(missing), about);
    }
}

// Move the existing controls, without changing their saved keys or callbacks.
std::vector<Section> Organize(std::vector<Section> pages, Section missing, const Writer& w) {
    std::vector<Section> tree;
    auto append = [&](Section section, int parent) {
        section.icon = IconOf(section.name, section.icon);
        int index = int(tree.size());
        section.parent = parent;
        tree.push_back(std::move(section));
        if (parent >= 0) tree[size_t(parent)].destinations.push_back(index);
        return index;
    };
    auto menu = [&](const wchar_t* name, const char* icon, const wchar_t* summary, int parent = -1) {
        Section section{name, icon, {}};
        section.summary = summary;
        return append(std::move(section), parent);
    };
    const int general = menu(L"일반", "settings", L"자동 시작, 언어, 고급 설정");
    const int layout = menu(L"화면 구성", "desktops", L"작업표시줄, 상단바, 시작 화면");
    const int panels = menu(L"알림 및 빠른 설정", "notification", L"알림센터, 팝업, 패널");
    const int events = menu(L"활동 및 미디어", "play", L"라이브 액티비티, 전체화면");
    const int look = menu(L"모양 및 움직임", "photo", L"테마, 유리 효과, 전환");
    const int devices = menu(L"배터리 및 기기", "battery", L"충전, Galaxy Buds, 모니터");
    const int about = menu(L"소프트웨어 정보", "settings", L"버전, 업데이트");

    auto group = [&](const wchar_t* name, int parent, bool split = true, bool reuseRoot = false) {
        auto it = std::find_if(pages.begin(), pages.end(), [name](const Section& s) { return s.name == name; });
        if (it == pages.end()) return parent;
        Section source = std::move(*it);
        return MapSourcePages(tree, append, parent, split, reuseRoot, source);
    };

    group(L"일반", general, false);
    group(L"고급", general);
    group(L"작업표시줄", layout);
    const int top = group(L"상단바와 아일랜드", layout);
    GroupLayoutPages(layout, panels, events, look, devices, group);
    group(L"정보", about, false, true);
    const int version = menu(L"UI 버전", "motion", L"인터페이스 선택 및 미리보기", look);
    CollectMissingPages(missing, tree, append, about, version);

    return BuildApplicationTree(w, tree, append, menu, top);
}

}  // namespace

std::vector<Section> BuildSections(const Context& context) {
    Writer w{context};
    std::vector<Section> old;
    old.push_back(Desktop(w));
    old.push_back(Island(w));
    old.push_back(Panels(w));
    old.push_back(Launcher(w));
    old.push_back(Widgets(w));
    old.push_back(Media(w));
    old.push_back(FluidPage(w));
    old.push_back(MotionPage(w));
    old.push_back(Display(w));
    old.push_back(Hardware(w));
    old.push_back(ChargeSound(w));
    old.push_back(Recovery(w));
    old.push_back(About(w));
    // Settings the native app does not act on are gathered first, under their old page's name.
    Section missing = Gather(old);
    return Organize(Regroup(std::move(old)), std::move(missing), w);
}

}  // namespace otb::settings
