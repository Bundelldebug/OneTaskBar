#include "settings/SettingsWindow.h"

#include <imm.h>
#include <windowsx.h>

#include <algorithm>
#include <cwctype>
#include <memory>

#include "core/Log.h"
#include "shell/Pins.h"
#include "gfx/FrameClock.h"
#include "settings/SettingsArt.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Style.h"
#include "system/SoftwareUpdate.h"

namespace otb {

using namespace settings;

namespace {

// DIPs, measured from the C# window (1000 x 740, margin 28 24 28 20).
constexpr float kWidth = 1000, kHeight = 740, kLeft = 28, kRight = 28, kListRight = 328, kPageLeft = 350, kBody = 104, kBodyBottom = 720,
                kListBottom = 664, kEntry = 64, kCard = 30;
constexpr UINT_PTR kBlink = 1;
// Owners of the window's own controls.
const char kCloseKey = 0, kExitKey = 0, kEntryKey = 0, kVersionKey = 0, kSearchKey = 0, kDropKey = 0;
constexpr int kVersions[] = {85, 90, 95, 100};
const wchar_t* const kVersionNames[] = {L"8.5", L"9.0", L"9.5", L"플루이드 베타"};
const wchar_t* const kVersionNotes[] = {
    L"묶음 중심의 기본 빠른 설정입니다. 밝기·음량과 보조 버튼이 같은 줄에 표시됩니다.",
    L"항목별 이동·크기 조절과 독립된 보조 버튼을 지원합니다. 미디어에 웨이브 재생바가 표시됩니다.",
    L"9.0의 배치를 유지하면서 실시간 배경 블러와 유리 가장자리 굴절·반사를 적용합니다.",
    L"베타 · 9.5 다음 인터페이스입니다. 모든 패널의 유리 아래에 따뜻한 빛이 고이고 테두리가 빛을 받으며, 다이나믹 아일랜드가 스프링처럼 늘어났다 "
    L"돌아옵니다. 리퀴드 글래스가 항상 켜집니다."};
constexpr UINT32 kColors[] = {0x3478FD, 0xEF741D, 0x7868CF, 0x55AF39, 0x6D63B9, 0xDA9B20, 0x3B92CC, 0x5DA540, 0x7868CF};
int VersionIndex(int version) {
    version = update::EffectiveUi(version);
    return version >= 100 ? 3 : version >= 95 ? 2 : version >= 90 ? 1 : 0;
}

bool SystemDark() {
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD,
                 nullptr, &light, &size);
    return light == 0;
}

std::wstring Lower(std::wstring text) {
    for (auto& c : text) c = wchar_t(std::towlower(c));
    return text;
}

void CollectWords(const std::vector<Block>& blocks, std::wstring& into) {
    for (const auto& block : blocks) {
        into += L'\n' + block.title + L'\n' + block.detail;
        for (const auto& option : block.options) into += L'\n' + option;
        CollectWords(block.children, into);
    }
}

void PushOpacity(ID2D1DeviceContext* context, float opacity) {
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), opacity),
                       nullptr);
}

}  // namespace

SettingsWindow::SettingsWindow() : surface(L"One TaskBar 설정", false) {
    // An ordinary window, unlike the panels: it takes the keyboard and others may cover it.
    LONG_PTR style = GetWindowLongPtrW(surface.Handle(), GWL_EXSTYLE);
    SetWindowLongPtrW(surface.Handle(), GWL_EXSTYLE, style & ~LONG_PTR(WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_TOOLWINDOW));
    surface.OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); });
    surface.TouchScroll([this] { return dragging ? input::TouchScroll::None : input::TouchScroll::Pixels; });
    search.changed = [this] { Search(); };
    search.redraw = [this] { Render(); };
    host.changed = [this](const std::string& key) {
        Log("settings", "changed " + key);
        if (changed) changed(key);
        style::Reload();
        Animate();
    };
    host.action = [this](const std::string& name, int value) { return action ? action(name, value) : std::wstring(); };
    host.state = [this](const std::string& name) { return state && state(name); };
    host.place = [this](const std::wstring& text, std::function<void(const std::wstring&)> done) {
        if (place) place(text, std::move(done));
    };
    host.update = [this](bool betas, std::function<void(const std::wstring&)> done) {
        if (update) update(betas, std::move(done));
    };
    host.install = [this](std::function<void(const std::wstring&, bool)> report) {
        if (install) install(std::move(report));
    };
}

SettingsWindow::~SettingsWindow() {
    FrameClock::Instance().Stop(this);
    KillTimer(surface.Handle(), kBlink);
    surface.OnMessage({});
    surface.Hide();
    paintCache.Clear();
    MSG pending;
    while (PeekMessageW(&pending, surface.Handle(), WM_APP + 41, WM_APP + 41, PM_REMOVE))
        delete reinterpret_cast<std::function<void()>*>(pending.lParam);
}

void SettingsWindow::Open() {
    style::Reload();
    prefs.Load();
    status.clear();
    if (!surface.Visible()) {
        Context context;
        context.prefs = &prefs;
        context.host = &host;
        context.status = [this](const std::wstring& text) {
            status = text;
            Render();
        };
        context.refresh = [this] { Render(); };
        context.window = [this] { return surface.Handle(); };
        focused = nullptr;
        view = ViewState{};
        spots.clear();
        sections = BuildSections(context);
        query.clear();
        search.Focus(surface.Handle(), false);
        search.SetText(L"");
        page = 0;
        previous = -1;
        pageScroll = Tween{};
        pageScroll.value = pageScroll.from = pageScroll.to = 0;
        listScroll = pageScroll;
        Place();
        preparing = true;
        Render();
        preparing = false;
        surface.Show();
    }
    SetWindowPos(surface.Handle(), HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetForegroundWindow(surface.Handle());
    Render();
}

void SettingsWindow::Reload() {
    if (!surface.Visible()) return;
    prefs.Load();
    Animate();
}

void SettingsWindow::Post(std::function<void()> work) {
    auto* held = new std::function<void()>(std::move(work));
    if (!PostMessageW(surface.Handle(), WM_APP + 41, 0, reinterpret_cast<LPARAM>(held))) delete held;
}

void SettingsWindow::Hide() {
    Focus(nullptr);
    view.combo = nullptr;
    view.presses.clear();
    surface.Hide();
    FrameClock::Instance().Stop(this);
    running = false;
    paintCache.Clear();
}

bool SettingsWindow::ProbePage(int index, float scroll) {
    if (index < 0 || index >= int(sections.size()) || !SectionShown(index)) return false;
    page = index;
    previous = -1;
    Render();
    float limit = std::max(0.f, pageExtent - (kBodyBottom - kBody));
    pageScroll.value = pageScroll.from = pageScroll.to = std::min(scroll, limit);
    Render();
    return true;
}

Json SettingsWindow::ProbeControls() {
    Json checks = Json::Array();
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return checks;
    auto record = [&](const wchar_t* name, bool passed) {
        Json check = Json::Object();
        check.Set("name", Json::Of(std::wstring(name)));
        check.Set("passed", Json::Of(passed));
        checks.Push(std::move(check));
    };
    auto click = [&](Key key) {
        auto found = std::find_if(spots.begin(), spots.end(), [key](const Spot& spot) { return spot.key == key; });
        if (found == spots.end())
            return false;
        D2D1_RECT_F box = found->rect;
        LPARAM point = MAKELPARAM(int((box.left + box.right) * .5f * surface.Scale()), int((box.top + box.bottom) * .5f * surface.Scale()));
        SendMessageW(surface.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, point);
        SendMessageW(surface.Handle(), WM_LBUTTONUP, 0, point);
        Render();
        return true;
    };
    auto block = [&](int section, Kind kind, const wchar_t* title) -> Block* {
        for (auto& item : sections[size_t(section)].blocks)
            if (item.kind == kind && item.title == title)
                return &item;
        return nullptr;
    };
    int savedUi = prefs.Int("UIVersion", 85);
    ProbePage(0, 0);
    bool dropdown = click({&kVersionKey, 0}) && view.combo == &kVersionKey &&
                    view.comboOptions.size() == (update::FluidAvailable() ? 4u : 3u);
    record(L"Version dropdown opens with only available choices", dropdown);
    bool chosen = dropdown && click({&kDropKey, 10});
    record(L"Version dropdown selection is saved through pointer messages", chosen && prefs.Int("UIVersion", 85) == 85);
    prefs.Edit([savedUi](Json& data) { data.Set("UIVersion", Json::Of(double(savedUi))); });
    style::Reload();

    ProbePage(4, 0);
    Block* animations = block(4, Kind::Toggle, L"부드러운 전환");
    int before = animations && animations->get ? animations->get() : -1;
    bool toggled = animations && click({animations, 0});
    record(L"Toggle click changes the saved setting", toggled && animations->get() == 1 - before);
    if (animations)
        animations->set(before);
    Block* charge = block(4, Kind::Charge, L"충전 효과 미리 보기");
    record(L"Charge preview starts from its actual button", charge && click({charge, 1}) && ChargePreviewRunning());

    prefs.Edit([](Json& data) { data.Set("WidgetGlass", Json::Of(false)); });
    ProbePage(7, 100000);
    Block* slider = block(7, Kind::Slider, L"위젯 불투명도");
    record(L"Slider release commits its value", slider && click({slider, 0}) && prefs.Int("WidgetOpacity", 100) == 55);

    auto contact = [&](UINT message, float x, float y, ULONGLONG time) {
        POINT at{int(x * surface.Scale()), int(y * surface.Scale())};
        ClientToScreen(surface.Handle(), &at);
        input::TouchInput::For(surface.Handle())->Feed({message, 1, POINTER_FLAG_PRIMARY | POINTER_FLAG_INCONTACT, at, time});
    };
    auto sliderSpot = std::find_if(spots.begin(), spots.end(), [&](const Spot& spot) { return spot.key == Key{slider, 0}; });
    bool touched = slider && sliderSpot != spots.end();
    if (touched) {
        D2D1_RECT_F box = sliderSpot->rect;
        float y = (box.top + box.bottom) / 2;
        contact(WM_POINTERDOWN, box.left + (box.right - box.left) * .2f, y, 100);
        contact(WM_POINTERUPDATE, box.left + (box.right - box.left) * .8f, y, 150);
        contact(WM_POINTERUP, box.left + (box.right - box.left) * .8f, y, 180);
    }
    int opacity = prefs.Int("WidgetOpacity", 100);
    record(L"Touch slider drags and commits through the actual control", touched && opacity > 60 && opacity < 100 &&
           Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["WidgetOpacity"].Number() == opacity && !dragging);

    bool scrolled = false;
    for (int section = 0; section < int(sections.size()); ++section) {
        if (!ProbePage(section, 0) || pageExtent - (kBodyBottom - kBody) < 140)
            continue;
        std::string before = Json::ReadFile(LegacyDataFolder() + L"\\settings.json").Serialize();
        contact(WM_POINTERDOWN, kPageLeft + 60, kBody + 220, 300);
        contact(WM_POINTERUPDATE, kPageLeft + 60, kBody + 80, 350);
        contact(WM_POINTERUP, kPageLeft + 60, kBody + 80, 380);
        scrolled = pageScroll.to > 0 && before == Json::ReadFile(LegacyDataFolder() + L"\\settings.json").Serialize();
        break;
    }
    record(L"Touch scroll changes the viewport without activating a row", scrolled);

    ProbePage(8, 100000);
    Block* input = block(8, Kind::Input, L"저장");
    auto field = view.fields.find(input);
    bool entered = input && field != view.fields.end() && field->second.box;
    if (entered) {
        field->second.box->SetText(L"");
        Focus(field->second.box.get());
        for (wchar_t character : std::wstring(L"native-ui-fixture"))
            SendMessageW(surface.Handle(), WM_CHAR, character, 0);
        SendMessageW(surface.Handle(), WM_KEYDOWN, VK_RETURN, 0);
    }
    record(L"Masked text field commits on Enter", entered && prefs.Text("WeatherChannelKey") == L"native-ui-fixture");
    search.SetText(L"");
    Focus(&search);
    for (wchar_t character : std::wstring(L"미디어"))
        SendMessageW(surface.Handle(), WM_CHAR, character, 0);
    record(L"Search text navigates to the matching section", query == L"미디어" && page == 8);
    Focus(nullptr);
    search.SetText(L"");
    Search();
    return checks;
}

void SettingsWindow::Place() {
    HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    float s = surface.Scale();
    int w = std::min(int(kWidth * s + .5f), int(info.rcWork.right - info.rcWork.left));
    int h = std::min(int(kHeight * s + .5f), int(info.rcWork.bottom - info.rcWork.top));
    surface.Place(info.rcWork.left + (info.rcWork.right - info.rcWork.left - w) / 2, info.rcWork.top + (info.rcWork.bottom - info.rcWork.top - h) / 2, w, h);
    // Surface places panels above everything; this one is an ordinary window.
    SetWindowPos(surface.Handle(), HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    surface.SetInputArea(D2D1::RectF(0, 0, kWidth, kHeight));
}

bool SettingsWindow::SectionShown(int index) const {
    return index >= 0 && index < int(sections.size()) && (!sections[size_t(index)].visible || sections[size_t(index)].visible());
}

std::vector<int> SettingsWindow::Matches() const {
    std::vector<int> matches;
    std::wstring wanted = Lower(query);
    for (int i = 0; i < int(sections.size()); ++i) {
        if (!SectionShown(i)) continue;
        if (!wanted.empty()) {
            std::wstring words = sections[size_t(i)].name;
            CollectWords(sections[size_t(i)].blocks, words);
            if (Lower(words).find(wanted) == std::wstring::npos) continue;
        }
        matches.push_back(i);
    }
    return matches;
}

void SettingsWindow::Search() {
    std::wstring next = search.Shown();
    while (!next.empty() && next.front() == L' ') next.erase(next.begin());
    while (!next.empty() && next.back() == L' ') next.pop_back();
    if (next != query) {
        query = next;
        listScroll.value = listScroll.from = listScroll.to = 0;
        auto matches = Matches();
        // The first match opens.
        if (!query.empty() && !matches.empty() && std::find(matches.begin(), matches.end(), page) == matches.end()) {
            Choose(matches.front());
            return;
        }
    }
    Render();
}

void SettingsWindow::Choose(int index) {
    if (index == page || !SectionShown(index)) {
        Render();
        return;
    }
    if (focused && focused != &search) Focus(nullptr);
    forward = index >= page;
    previous = style::Animations() ? page : -1;
    previousScroll = pageScroll.value;
    turning = 0;
    page = index;
    status.clear();
    view.combo = nullptr;
    pageScroll.value = pageScroll.from = pageScroll.to = 0;
    pageScroll.duration = pageScroll.elapsed = 0;
    Animate();
}

// Runs the frame clock while anything moves, drawing each frame.
void SettingsWindow::Animate() {
    Render();
    if (running) return;
    running = true;
    FrameClock::Instance().Run(this, [this](double seconds) {
        bool moving = false;
        for (auto& [block, tween] : view.toggles) {
            tween.Step(seconds);
            moving = moving || tween.Moving();
        }
        for (auto& [key, press] : view.presses) {
            press.Step(seconds);
            moving = moving || press.Moving();
        }
        pageScroll.Step(seconds);
        listScroll.Step(seconds);
        moving = moving || pageScroll.Moving() || listScroll.Moving();
        if (previous >= 0) {
            turning += seconds;
            if (turning >= .26) previous = -1;
            else moving = true;
        }
        Render();
        // Drawing may have started a switch moving.
        for (auto& [block, tween] : view.toggles) moving = moving || tween.Moving();
        moving = moving || ChargePreviewRunning();
        running = moving;
        return moving;
    });
}

void SettingsWindow::Render() {
    if (!surface.Visible() && !preparing)
        return;
    int theme = prefs.Int("UITheme", 0);
    palette = PaletteFor(theme == 2 || (theme == 0 && SystemDark()));
    // The page the version change took away (the Fluid one).
    if (!sections.empty() && !SectionShown(page)) page = 0;
    surface.Draw([this](ID2D1DeviceContext* context) {
        PaintScope cached(paintCache, context, paintCacheEnabled);
        spots.clear();
        D2D1_RECT_F all = D2D1::RectF(0, 0, kWidth, kHeight);
        Fill(context, all, 28, palette.surface);
        Stroke(context, all, 28, palette.stroke, 1);
        draw::Label(context, L"설정", 32, DWRITE_FONT_WEIGHT_BOLD, Align::Leading,
                    D2D1::RectF(35, 36, 300, 82), palette.text, false);

        BlockPainter painter(context, palette, view, spots, all);
        D2D1_RECT_F close = D2D1::RectF(935, 41, 971, 77);
        Key closeKey{&kCloseKey, 1};
        painter.Button(close, closeKey, [&] {
            if (hover == closeKey) Fill(context, close, 18, palette.accentLight);
            glyphs::Draw(context, "close", palette.text, D2D1::Point2F(953, 59), 19);
        }, [this] { Hide(); });
        if (!status.empty())
            Words(context, status, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(33, 82, kWidth - 33, 101), palette.muted);

        Left(context);
        Right(context);
        DropDown(context);
    });
}

void SettingsWindow::Left(ID2D1DeviceContext* context) {
    D2D1_RECT_F area = D2D1::RectF(kLeft, kBody, kListRight + 2, kListBottom);
    float right = listExtent > kListBottom - kBody ? 319.f : 323.f;
    context->PushAxisAlignedClip(area, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    BlockPainter painter(context, palette, view, spots, area);
    float y = kBody - listScroll.value;
    auto matches = Matches();
    if (query.empty()) {
        Words(context, L"UI 버전", 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(43, y, right, y + 19), palette.muted);
        y += 26;
        int version = update::EffectiveUi(prefs.Int("UIVersion", 85));
        int chosen = VersionIndex(version);
        float words = 301 - 195;
        float text = Paragraph(nullptr, kVersionNotes[chosen], 13, 0, 0, words, palette.text);
        float row = std::max(12 + 132.f, 12 + 17 + 7 + text);
        float tall = 4 + 12 + 44 + row + 14 + 4;
        Fill(context, D2D1::RectF(kLeft, y, right, y + tall), kCard, palette.card);
        D2D1_RECT_F combo = D2D1::RectF(47, y + 16, right - 18, y + 60);
        std::vector<std::wstring> names(std::begin(kVersionNames), std::begin(kVersionNames) + (update::FluidAvailable() ? 4 : 3));
        painter.ComboBox(combo, &kVersionKey, names, chosen, [this](int index) {
            if (index < 0 || index >= (update::FluidAvailable() ? 4 : 3)) return;
            if (VersionIndex(prefs.Int("UIVersion", 85)) == index) return;
            int next = kVersions[index];
            if (!prefs.Edit([next](Json& data) { data.Set("UIVersion", Json::Of(double(next))); })) {
                status = L"설정을 저장하지 못했습니다";
                Render();
                return;
            }
            host.changed("UIVersion");
        });
        float top = y + 60;
        VersionPreview(context, version, D2D1::RectF(47, top + 12 + (row - 12 - 132) / 2, 177, 0));
        float cy = top + (row - 12 - 17 - 7 - text) / 2 + 12;
        Words(context, L"미리보기", 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(195, cy, 301, cy + 17), palette.muted);
        Paragraph(context, kVersionNotes[chosen], 13, 195, cy + 24, words, palette.text);
        y += tall + 14;
    }

    // The category cards, three to a card.
    for (size_t start = 0; start < matches.size(); start += 3) {
        size_t end = std::min(matches.size(), start + 3);
        float tall = float(end - start) * kEntry + 8;
        Fill(context, D2D1::RectF(kLeft, y, right, y + tall), kCard, palette.card);
        float top = y + 4;
        for (size_t i = start; i < end; ++i, top += kEntry) {
            int index = matches[i];
            const Section& section = sections[size_t(index)];
            D2D1_RECT_F shade = D2D1::RectF(kLeft + 8, top + 2, right - 6, top + kEntry - 2);
            Key key{&kEntryKey, index + 1};
            // The circle's colour goes by the place among the shown categories.
            int order = 0;
            for (int other = 0; other < index; ++other)
                if (SectionShown(other)) ++order;
            if (i > start) Fill(context, D2D1::RectF(kLeft + 20, top - .3f, right - 20, top + .3f), 0, palette.stroke);
            painter.Button(D2D1::RectF(kLeft + 4, top, right - 4, top + kEntry), key, [&] {
                if (index == page || hover == key) Fill(context, shade, 22, palette.accentLight);
                float cx = shade.left + 12 + 19, cy = top + kEntry / 2;
                Disc(context, cx, cy, 19, Rgb(kColors[order % 9]));
                glyphs::Draw(context, section.icon, palette.white, D2D1::Point2F(cx, cy), 21);
                Words(context, section.name, 17, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                      D2D1::RectF(shade.left + 64, top, right - 8, top + kEntry), palette.text);
            }, [this, index] { Choose(index); });
        }
        y += tall + 14;
    }

    std::wstring wanted = Lower(query);
    bool exits = wanted.empty() || Lower(L"종료 Windows 작업표시줄 복원").find(wanted) != std::wstring::npos;
    if (exits) {
        float tall = 82;
        D2D1_RECT_F exit = D2D1::RectF(kLeft, y, right, y + tall);
        Key key{&kExitKey, 2};
        painter.Button(exit, key, [&] {
            Fill(context, exit, kCard, hover == key ? palette.accentLight : palette.card);
            glyphs::Draw(context, "power", palette.red, D2D1::Point2F(exit.left + 42, exit.top + tall / 2), 23);
            Words(context, L"One TaskBar 종료", 17, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                  D2D1::RectF(exit.left + 65, exit.top + 19, exit.right - 8, exit.top + 43), palette.red);
            Words(context, L"Windows 작업표시줄을 복원합니다", 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                  D2D1::RectF(exit.left + 65, exit.top + 46, exit.right - 8, exit.top + 64), palette.muted);
        }, [] { PostQuitMessage(0); });
        y += tall;
    } else if (matches.empty()) {
        Words(context, L"검색 결과가 없습니다", 16, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(kLeft, y + 20, right, y + 44), palette.muted);
        y += 64;
    }
    listExtent = y + listScroll.value - kBody;
    context->PopAxisAlignedClip();
    Edges(context, D2D1::RectF(kLeft, kBody, right, kListBottom), listScroll.value, listExtent);

    // The search pill.
    D2D1_RECT_F pill = D2D1::RectF(kLeft, 674, 323, kBodyBottom);
    Fill(context, pill, 23, palette.card);
    Stroke(context, pill, 23, palette.stroke, .7f);
    glyphs::Draw(context, "search", palette.muted, D2D1::Point2F(pill.left + 30, 697), 18);
    D2D1_RECT_F box = D2D1::RectF(77, 687, query.empty() ? 310.f : 284.f, 708);
    search.Draw(context, box, 15, palette.text, L"설정 검색", palette.muted);
    BlockPainter foot(context, palette, view, spots, D2D1::RectF(0, 0, kWidth, kHeight));
    Spot spot{pill, {&kSearchKey, 1}, nullptr};
    spot.field = &search;
    foot.AddSpot(spot);
    if (!query.empty()) {
        D2D1_RECT_F clear = D2D1::RectF(287, 683, 315, 711);
        foot.Button(clear, {&kSearchKey, 2}, [&] { glyphs::Draw(context, "close", palette.muted, D2D1::Point2F(301, 697), 15); }, [this] {
            search.SetText(L"");
            Search();
        });
    }
}

float SettingsWindow::Page(ID2D1DeviceContext* context, int index, float scroll, std::vector<Spot>& into) {
    const Section& section = sections[size_t(index)];
    D2D1_RECT_F area = D2D1::RectF(kPageLeft, kBody, kWidth - kRight, kBodyBottom);
    float right = pageExtent > kBodyBottom - kBody ? 963.f : 967.f;
    float y = kBody - scroll;
    Words(context, section.name, 28, DWRITE_FONT_WEIGHT_BOLD, Align::Leading, D2D1::RectF(kPageLeft + 8, y, right, y + 36), palette.text);
    float top = y + 48;
    // The card is as tall as its blocks: measure them first.
    std::vector<Spot> unused;
    BlockPainter measure(nullptr, palette, view, unused, area);
    float bottom = measure.Column(section.blocks, kPageLeft + 4, right - 4, top + 4) + 4;
    Fill(context, D2D1::RectF(kPageLeft, top, right, bottom), kCard, palette.card);
    BlockPainter painter(context, palette, view, into, area);
    painter.Column(section.blocks, kPageLeft + 4, right - 4, top + 4);
    return bottom + scroll - kBody;
}

void SettingsWindow::Right(ID2D1DeviceContext* context) {
    if (sections.empty()) return;
    D2D1_RECT_F area = D2D1::RectF(kPageLeft - 2, kBody, kWidth - kRight + 2, kBodyBottom);
    context->PushAxisAlignedClip(area, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    if (previous >= 0) {
        // SettingsPageMotion: the new page slides in 48 from the side it comes from while the old one leaves by 24.
        float move = float(SpringPosition(std::min(1.0, turning / .26), 1)), fade = float(SpringPosition(std::min(1.0, turning / .18), 1));
        float side = forward ? 1.f : -1.f;
        std::vector<Spot> unused;
        context->SetTransform(D2D1::Matrix3x2F::Translation(-24 * side * move, 0) * before);
        PushOpacity(context, 1 - fade);
        Page(context, previous, previousScroll, unused);
        context->PopLayer();
        context->SetTransform(D2D1::Matrix3x2F::Translation(48 * side * (1 - move), 0) * before);
        PushOpacity(context, fade);
        pageExtent = Page(context, page, pageScroll.value, spots);
        context->PopLayer();
        context->SetTransform(before);
    } else {
        pageExtent = Page(context, page, pageScroll.value, spots);
    }
    context->PopAxisAlignedClip();
    Edges(context, D2D1::RectF(kPageLeft, kBody, pageExtent > kBodyBottom - kBody ? 963.f : 967.f, kBodyBottom), pageScroll.value, pageExtent);
}

// ScrollEdges: an 18 DIP fade at an edge with more beyond it, and the 4 DIP scroll bar.
void SettingsWindow::Edges(ID2D1DeviceContext* context, const D2D1_RECT_F& at, float offset, float extent) {
    float view_ = at.bottom - at.top, limit = extent - view_;
    if (limit <= .5f) return;
    D2D1_COLOR_F clear = palette.surface;
    clear.a = 0;
    if (offset > .5f)
        Gradient(context, D2D1::RectF(at.left, at.top, at.right, at.top + 18), 0, D2D1::Point2F(at.left, at.top), D2D1::Point2F(at.left, at.top + 18),
                 palette.surface, clear);
    if (offset < limit - .5f)
        Gradient(context, D2D1::RectF(at.left, at.bottom - 18, at.right, at.bottom), 0, D2D1::Point2F(at.left, at.bottom - 18),
                 D2D1::Point2F(at.left, at.bottom), clear, palette.surface);
    float thumb = std::max(40.f, view_ * view_ / extent), top = at.top + (view_ - thumb) * std::clamp(offset / limit, 0.f, 1.f);
    Fill(context, D2D1::RectF(at.right + 4, top, at.right + 8, top + thumb), 2, palette.accentLight);
}

void SettingsWindow::DropDown(ID2D1DeviceContext* context) {
    if (!view.combo) return;
    D2D1_RECT_F all = D2D1::RectF(0, 0, kWidth, kHeight);
    BlockPainter painter(context, palette, view, spots, all);
    // A press anywhere else only closes it.
    painter.AddSpot({all, {&kDropKey, 0}, [this] {
                         view.combo = nullptr;
                         Render();
                     }});
    int count = int(view.comboOptions.size());
    float content = float(count) * 42, tall = std::min(320.f, content) + 10;
    float top = view.comboBox.bottom + 5;
    if (top + tall > kHeight - 8) top = std::max(8.f, view.comboBox.top - 5 - tall);
    D2D1_RECT_F card = D2D1::RectF(view.comboBox.left, top, view.comboBox.right, top + tall);
    Fill(context, card, 14, palette.card);
    Stroke(context, card, 14, palette.stroke, 1);
    painter.AddSpot({card, {&kDropKey, 1}, nullptr});
    view.comboScroll = std::clamp(view.comboScroll, 0.f, std::max(0.f, content - (tall - 10)));
    D2D1_RECT_F inside = D2D1::RectF(card.left, card.top + 5, card.right, card.bottom - 5);
    context->PushAxisAlignedClip(inside, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    BlockPainter rows(context, palette, view, spots, inside);
    for (int i = 0; i < count; ++i) {
        float y = inside.top + float(i) * 42 - view.comboScroll;
        if (y + 42 < inside.top || y > inside.bottom) continue;
        D2D1_RECT_F item = D2D1::RectF(card.left + 6, y + 2, card.right - 6, y + 40);
        Key key{&kDropKey, i + 10};
        bool selected = i == view.comboSelected;
        if (selected) Fill(context, item, 10, palette.accent);
        else if (hover == key) Fill(context, item, 10, palette.accentLight);
        Words(context, view.comboOptions[size_t(i)], 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
              D2D1::RectF(item.left + 12, item.top, item.right - 12, item.bottom), selected ? palette.white : palette.text);
        rows.AddSpot({item, key, [this, i] {
                          auto pick = view.comboPick;
                          view.combo = nullptr;
                          if (pick) pick(i);
                          Animate();
                      }});
    }
    context->PopAxisAlignedClip();
}

const Spot* SettingsWindow::HitTest(float x, float y) const {
    for (auto spot = spots.rbegin(); spot != spots.rend(); ++spot)
        if (x >= spot->rect.left && x < spot->rect.right && y >= spot->rect.top && y < spot->rect.bottom) return &*spot;
    return nullptr;
}

void SettingsWindow::Hover(const Spot* spot) {
    Key next = spot ? spot->key : Key{nullptr, 0};
    if (next == hover) return;
    auto old = view.presses.find(hover);
    if (old != view.presses.end()) old->second.Leave();
    hover = next;
    if (spot && spot->button) view.presses[next].Enter();
    Animate();
}

// Focus moves to `field`; a box that applies on leaving does so now.
void SettingsWindow::Focus(TextField* field) {
    if (field == focused) return;
    TextField* old = focused;
    focused = field;
    if (old) {
        old->Focus(surface.Handle(), false);
        for (auto& [owner, entry] : view.fields)
            if (entry.box.get() == old && entry.commitOnLeave && entry.commit) {
                auto commit = entry.commit;
                commit(old->Committed());
            }
    }
    if (field) {
        field->redraw = [this] { Render(); };
        field->Focus(surface.Handle(), true);
        SetTimer(surface.Handle(), kBlink, TextField::BlinkMilliseconds(), nullptr);
    } else {
        KillTimer(surface.Handle(), kBlink);
    }
    Render();
}

bool SettingsWindow::FieldMessage(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (!focused) return false;
    if (message == WM_KEYDOWN && (w == VK_RETURN || w == VK_ESCAPE || w == VK_TAB) && !focused->Composing()) {
        if (focused == &search) {
            if (w == VK_RETURN) {
                auto matches = Matches();
                if (!matches.empty()) Choose(matches.front());
            } else if (w == VK_ESCAPE) {
                if (search.Committed().empty()) {
                    Focus(nullptr);
                } else {
                    search.SetText(L"");
                    Search();
                }
            }
        } else {
            if (w == VK_RETURN) {
                for (auto& [owner, entry] : view.fields)
                    if (entry.box.get() == focused && entry.commit) {
                        auto commit = entry.commit;
                        commit(focused->Committed());
                        break;
                    }
            }
            Focus(nullptr);
        }
        return true;
    }
    return focused->Message(surface.Handle(), message, w, l, result);
}

bool SettingsWindow::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    float s = surface.Scale();
    float x = GET_X_LPARAM(l) / s, y = GET_Y_LPARAM(l) / s;
    result = 0;
    switch (message) {
    case WM_MOUSEACTIVATE:
        result = MA_ACTIVATE;
        return true;
    case WM_NCHITTEST: {
        // The header drags the window (DragSettingsHeader).
        POINT at{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        ScreenToClient(surface.Handle(), &at);
        float px = at.x / s, py = at.y / s;
        result = py <= 92 && !view.combo && !HitTest(px, py) ? HTCAPTION : HTCLIENT;
        return true;
    }
    case WM_SETCURSOR: {
        if (LOWORD(l) != HTCLIENT) return false;
        POINT at;
        GetCursorPos(&at);
        ScreenToClient(surface.Handle(), &at);
        const Spot* spot = HitTest(at.x / s, at.y / s);
        SetCursor(LoadCursorW(nullptr, spot && spot->field ? IDC_IBEAM : IDC_ARROW));
        result = TRUE;
        return true;
    }
    case WM_MOUSEMOVE: {
        if (!tracking) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, surface.Handle(), 0};
            TrackMouseEvent(&track);
            tracking = true;
        }
        if (dragging) {
            dragging(x, false);
            Render();
            return true;
        }
        Hover(HitTest(x, y));
        return true;
    }
    case WM_MOUSELEAVE:
        tracking = false;
        Hover(nullptr);
        return true;
    case WM_CANCELMODE:
        dragging = nullptr;
        if (auto press = view.presses.find(down); press != view.presses.end())
            press->second.Up(false);
        down = Key{nullptr, 0};
        if (GetCapture() == surface.Handle())
            ReleaseCapture();
        Animate();
        return true;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        SetFocus(surface.Handle());
        const Spot* spot = HitTest(x, y);
        TextField* field = spot ? spot->field : nullptr;
        down = spot ? spot->key : Key{nullptr, 0};
        if (spot && spot->drag) dragging = spot->drag;
        bool button = spot && spot->button;
        Key key = down;
        // Moving the focus redraws, which rebuilds the spots: nothing of `spot` is used after this.
        Focus(field);
        SetCapture(surface.Handle());
        if (button) view.presses[key].Down();
        if (dragging) dragging(x, false);
        Animate();
        return true;
    }
    case WM_LBUTTONUP: {
        Key was = down;
        down = Key{nullptr, 0};
        ReleaseCapture();
        if (dragging) {
            auto release = dragging;
            dragging = nullptr;
            release(x, true);
            Animate();
            return true;
        }
        const Spot* spot = HitTest(x, y);
        auto press = view.presses.find(was);
        if (press != view.presses.end()) press->second.Up(spot && spot->key == was);
        if (spot && spot->key == was && spot->click) {
            auto click = spot->click;  // the click redraws, which rebuilds the spots
            click();
        }
        if (surface.Visible()) Animate();
        return true;
    }
    case WM_MOUSEWHEEL: {
        POINT at{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        ScreenToClient(surface.Handle(), &at);
        float px = at.x / s, step = -GET_WHEEL_DELTA_WPARAM(w) / float(WHEEL_DELTA) * 48;
        if (view.combo) {
            view.comboScroll += step;
            Render();
            return true;
        }
        bool list = px < kPageLeft - 10;
        Tween& scroll = list ? listScroll : pageScroll;
        float limit = std::max(0.f, (list ? listExtent - (kListBottom - kBody) : pageExtent - (kBodyBottom - kBody)));
        float next = std::clamp(scroll.to + step, 0.f, limit);
        if (next != scroll.to) {
            scroll.Start(next, .135, 1);
            Animate();
        }
        return true;
    }
    case WM_TIMER:
        if (w == kBlink) {
            Render();
            return true;
        }
        return false;
    case WM_KEYDOWN:
        if (FieldMessage(message, w, l, result)) return true;
        if (w == VK_ESCAPE) {
            if (view.combo) {
                view.combo = nullptr;
                Render();
            } else {
                Hide();
            }
        }
        return true;
    case WM_CHAR:
    case WM_IME_STARTCOMPOSITION:
    case WM_IME_COMPOSITION:
    case WM_IME_ENDCOMPOSITION:
    case WM_IME_CHAR:
        return FieldMessage(message, w, l, result);
    case WM_APP + 41: {
        std::unique_ptr<std::function<void()>> work(reinterpret_cast<std::function<void()>*>(l));
        if (*work) (*work)();
        return true;
    }
    case WM_APP + 40:
        // --panel-probe and tools: show page w scrolled by l.
        ProbePage(int(w), float(l));
        return true;
    case WM_CLOSE:
        Hide();
        return true;
    default:
        return false;
    }
}

}  // namespace otb
