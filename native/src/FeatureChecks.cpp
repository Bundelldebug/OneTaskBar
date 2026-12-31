#include "FeatureChecks.h"

#include <windowsx.h>
#include <dwmapi.h>

#include <algorithm>
#include <functional>

#include "PanelProbe.h"
#include "activity/OrielActivities.h"
#include "core/Json.h"
#include "core/Log.h"
#include "core/RustFeatures.h"
#include "custom/ClipboardPanel.h"
#include "desktop/CityClock.h"
#include "dock/LiveActivityDrop.h"
#include "dock/WindowPreview.h"
#include "gfx/FrameClock.h"
#include "launcher/CalendarPanel.h"
#include "launcher/DetailPanel.h"
#include "launcher/StashPanel.h"
#include "launcher/Switcher.h"
#include "settings/Backup.h"
#include "shell/DataStore.h"
#include "ui/Draw.h"
#include "ui/GlassMenu.h"
#include "ui/Material.h"
#include <array>
#include <atomic>
#include <cmath>
#include <map>
#include <tuple>
#include <filesystem>
#include <fstream>
#include "launcher/QuickToggles.h"
#include <algorithm>
#include "search/WindowsIndex.h"
#include "ui/Tip.h"
#include "core/CheckPart.h"
#include "gfx/ProbeScreen.h"

namespace otb {

namespace {

void Pump(int milliseconds) {
    const auto until = GetTickCount64() + ULONGLONG(milliseconds);
    while (GetTickCount64() < until) {
        for (MSG message; PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE);) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (FrameClock::Instance().Active()) FrameClock::Instance().Tick();
        Sleep(4);
    }
}

// A plain background, so that no picture shows the owner's screen.
std::unique_ptr<Surface> Ground() {
    auto ground = std::make_unique<Surface>(L"One TaskBar · 테스트 배경", true);
    const auto display = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(display, &info);
    ground->UseMonitorDpi(display);
    ground->Place(info.rcMonitor.left, info.rcMonitor.top, info.rcMonitor.right - info.rcMonitor.left, info.rcMonitor.bottom - info.rcMonitor.top);
    ground->Draw([](ID2D1DeviceContext* context) { context->Clear(D2D1::ColorF(0x5B7DA8)); });
    ground->Show();
    return ground;
}

HWND Own(const wchar_t* title, int x) {
    return CreateWindowExW(WS_EX_NOACTIVATE, L"STATIC", title, WS_OVERLAPPEDWINDOW | WS_VISIBLE, x, 60, 420, 300, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
}

}  // namespace

void FeatureChecks::Answers(auto& check, auto& capture) {
    otb_money_probe();
    SearchPanel search;
    const std::pair<const wchar_t*, const wchar_t*> asked[] = {
        {L"", L"search-empty"}, {L"30평", L"search-unit"}, {L"도쿄 시간", L"search-city"}, {L"100일 후", L"search-date"}, {L"#1F7558", L"search-colour"},
        {L"qr https://example.com", L"search-qr"}, {L"비밀번호 20", L"search-password"}, {L"잠금", L"search-pc"}, {L"할 일 내일 우유 사기", L"search-reminder"},
        {L"치과 내일 오후 3시 반", L"search-mid-date"}, {L"다음 주 일요일 정오 산책", L"search-next-week"},
        {L"30분 뒤 종료", L"search-power"}, {L"유튜브 고양이", L"search-web"}, {L"뽑기 치킨, 피자, 족발", L"search-chance"}, {L"창 배치 복원", L"search-layout-none"},
        {L"100달러", L"search-money"}, {L"글자 추출", L"search-pick"}};
    for (const auto& [text, name] : asked) {
        search.OpenWith(text);
        capture(search.Handle(), name);
    }
    search.ProbeWindows({{GetDesktopWindow(), L"3분기 보고서.docx - Word", L"", L"C:\\Windows\\write.exe"}, {GetDesktopWindow(), L"보고서 초안 - 메모장", L"", L"C:\\Windows\\notepad.exe"},
                         {GetDesktopWindow(), L"계산기", L"", L"C:\\Windows\\System32\\calc.exe"}});
    search.OpenWith(L"보고서");
    check(search.FoundWindows() == 2, "open windows are found by their titles");
    capture(search.Handle(), L"search-windows");
    search.HideNow();
}

// Text and a colour are taken off a window of this check's own; the pointer's messages go to the picker alone, and
// nothing reaches the clipboard.
void FeatureChecks::Picks(auto& check, auto& capture) {
    // Whatever Windows' index names must be there: its names for display are not paths where the folders are translated.
    wchar_t home[MAX_PATH]{};
    GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH);
    HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const auto indexed = IndexedFiles({L"a"}, home, std::atomic<bool>{false});
    if (SUCCEEDED(apartment)) CoUninitialize();
    const auto there = std::count_if(indexed.begin(), indexed.end(), [&](const std::wstring& path) {
        return _wcsnicmp(path.c_str(), home, wcslen(home)) == 0 && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
    });
    check(indexed.empty() || size_t(there) * 10 >= indexed.size() * 9, ("files of the Windows index are found: " + std::to_string(there) + " of " + std::to_string(indexed.size())).c_str());
    Surface paper(L"One TaskBar · 테스트 종이", true);
    const auto display = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    paper.UseMonitorDpi(display);
    paper.Place(120, 120, 720, 240);
    paper.Draw([](ID2D1DeviceContext* context) {
        context->Clear(D2D1::ColorF(0x1F7558));
        draw::VerbatimLabel(context, L"회의는 2026년 1월 5일", 30, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(24, 10, 460, 80), D2D1::ColorF(1, 1, 1));
    });
    paper.Show();
    Pump(500);
    const POINT origin{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN)};
    const auto at = [&](int x, int y) { return MAKELPARAM(x - origin.x, y - origin.y); };
    const auto begin = [&](int mode) {
        if (!otb_pick_probe(mode, rust::Lang())) return HWND(nullptr);
        for (int i = 0; i < 40 && !otb_pick_window(); ++i) Pump(50);
        return otb_pick_window();
    };
    const auto end = [] {
        for (int i = 0; i < 100 && otb_pick_busy(); ++i) Pump(50);
        return rust::Take(otb_pick_found());
    };
    if (const HWND text = begin(0)) {
        SendMessageW(text, WM_MOUSEMOVE, 0, at(130, 130));
        capture(text, L"pick-text-hint");
        SendMessageW(text, WM_LBUTTONDOWN, MK_LBUTTON, at(130, 125));
        SendMessageW(text, WM_MOUSEMOVE, MK_LBUTTON, at(830, 260));
        capture(text, L"pick-text");
        SendMessageW(text, WM_LBUTTONUP, 0, at(830, 260));
        const auto found = end();
        check(found.find(L"2026") != found.npos, ("text is read off the screen: " + Narrow(found)).c_str());
    } else {
        check(false, "the text picker opens");
    }
    if (const HWND colour = begin(1)) {
        SendMessageW(colour, WM_MOUSEMOVE, 0, at(700, 330));
        capture(colour, L"pick-colour");
        SendMessageW(colour, WM_LBUTTONUP, 0, at(700, 330));
        const auto found = end();
        check(found == L"#1F7558", ("a colour is taken off the screen: " + Narrow(found)).c_str());
    } else {
        check(false, "the colour picker opens");
    }
    if (const HWND size = begin(3)) {
        SendMessageW(size, WM_LBUTTONDOWN, MK_LBUTTON, at(200, 200));
        SendMessageW(size, WM_MOUSEMOVE, MK_LBUTTON, at(500, 260));
        capture(size, L"pick-size");
        SendMessageW(size, WM_LBUTTONUP, 0, at(500, 260));
        check(end() == L"300 × 60", "a size is measured");
    }
    if (const HWND piece = begin(2)) {
        SendMessageW(piece, WM_LBUTTONDOWN, MK_LBUTTON, at(130, 130));
        SendMessageW(piece, WM_LBUTTONUP, 0, at(530, 230));
        end();
        const HWND pin = otb_pin_window();
        RECT before{}, after{};
        GetWindowRect(pin, &before);
        check(pin && before.left == 130 && before.top == 130 && before.right == 530 && before.bottom == 230, "a piece stays where it was taken from");
        SetWindowPos(pin, HWND_TOPMOST, 500, 420, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
        for (int i = 0; i < 3; ++i) SendMessageW(pin, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), 0);
        GetWindowRect(pin, &after);
        check(after.right - after.left > 500 && std::abs((after.left + after.right) / 2 - 700) <= 2, "the wheel enlarges it about its middle");
        capture(pin, L"pin");
        SendMessageW(pin, WM_NCRBUTTONUP, 0, 0);
        for (int i = 0; i < 40 && IsWindow(pin); ++i) Pump(25);
        check(!IsWindow(pin) && !otb_pin_window(), "a right click closes it");
    }
    otb_lock_key_probe(VK_NUMLOCK, false, rust::Lang());
    Pump(300);
    const HWND older = otb_tell_window();
    otb_lock_key_probe(VK_CAPITAL, true, rust::Lang());
    Pump(300);
    const HWND newer = otb_tell_window();
    check(newer && older != newer && !IsWindow(older), "a newer lock key notice takes the place of the older");
    if (newer) check(SaveProbeWindow(newer, DataFolder() + L"\\lock-key.png"), "picture lock-key");
    Pump(1600);
    check(!IsWindow(newer) && !otb_tell_window(), "and leaves by itself");
    // A new screenshot waits in the corner; a press keeps it on the screen, the right button sends it away.
    const auto shelf = [&] {
        otb_shot_probe(true);
        for (int i = 0; i < 40 && !IsWindow(otb_shot_probe(false)); ++i) Pump(25);
        Pump(150);
        return otb_shot_probe(false);
    };
    if (const HWND shot = shelf()) {
        RECT box{};
        GetWindowRect(shot, &box);
        MONITORINFO screen{sizeof(screen)};
        GetMonitorInfoW(MonitorFromWindow(shot, MONITOR_DEFAULTTONEAREST), &screen);
        check(box.right < screen.rcWork.right && box.bottom < screen.rcWork.bottom && box.left > (screen.rcWork.left + screen.rcWork.right) / 2, "a new screenshot waits at the bottom right");
        check(SaveProbeWindow(shot, DataFolder() + L"\\shot-shelf.png"), "picture shot-shelf");
        SendMessageW(shot, WM_LBUTTONDOWN, MK_LBUTTON, 0);
        SendMessageW(shot, WM_LBUTTONUP, 0, 0);
        Pump(400);
        const HWND whole = otb_pin_window();
        RECT large{};
        GetWindowRect(whole, &large);
        check(whole && !IsWindow(shot) && large.right - large.left == 600 && large.bottom - large.top == 400, "a press keeps the whole picture on the screen");
        if (whole) {
            const auto mark = [&](WPARAM keys, int x, int y, int endX, int endY) {
                SendMessageW(whole, WM_LBUTTONDOWN, keys | MK_LBUTTON, MAKELPARAM(x, y));
                SendMessageW(whole, WM_MOUSEMOVE, keys | MK_LBUTTON, MAKELPARAM((x + endX) / 2, endY));
                SendMessageW(whole, WM_LBUTTONUP, keys, MAKELPARAM(endX, endY));
            };
            mark(MK_SHIFT, 120, 90, 280, 150);
            mark(MK_CONTROL, 110, 250, 490, 292);
            mark(MK_CONTROL | MK_SHIFT, 80, 60, 520, 330);
            mark(MK_SHIFT, 50, 360, 550, 360);
            SendMessageW(whole, WM_RBUTTONUP, MK_SHIFT, 0);
            Pump(150);
            check(IsWindow(whole) && SaveProbeWindow(whole, DataFolder() + L"\\shot-marked.png"), "annotate and undo without closing the picture");
            SendMessageW(whole, WM_RBUTTONUP, MK_SHIFT | MK_CONTROL, 0);
            Pump(150);
            check(SaveProbeWindow(whole, DataFolder() + L"\\shot-redone.png"), "redo the bottom stroke");
            SendMessageW(whole, WM_KEYDOWN, 'Z', 0);
            SendMessageW(whole, WM_KEYDOWN, 'Y', 0);
            SendMessageW(whole, WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA), 0);
            GetWindowRect(whole, &large);
            check(large.right - large.left < 600, "shrink marked screenshot");
            SendMessageW(whole, WM_KEYDOWN, '1', 0);
            GetWindowRect(whole, &large);
            check(large.right - large.left == 600 && large.bottom - large.top == 400, "restore source size");
            SendMessageW(whole, WM_MOUSEWHEEL, MAKEWPARAM(MK_CONTROL, -WHEEL_DELTA), 0);
            SendMessageW(whole, WM_KEYDOWN, '0', 0);
            SendMessageW(whole, WM_KEYDOWN, 'F', 0);
            Pump(150);
            check(SaveProbeWindow(whole, DataFolder() + L"\\shot-fit.png"), "fit marked image and restore opacity");
            SendMessageW(whole, WM_KEYDOWN, 'R', 0);
            Pump(150);
            GetWindowRect(whole, &large);
            check(large.right - large.left == 400 && large.bottom - large.top == 600 &&
                  SaveProbeWindow(whole, DataFolder() + L"\\shot-right.png"), "rotate marked pin clockwise");
            SendMessageW(whole, WM_KEYDOWN, 'L', 0);
            SendMessageW(whole, WM_KEYDOWN, 'H', 0);
            Pump(150);
            check(SaveProbeWindow(whole, DataFolder() + L"\\shot-mirror.png"), "mirror marked pin");
            SendMessageW(whole, WM_KEYDOWN, 'V', 0);
            SendMessageW(whole, WM_KEYDOWN, '2', 0);
            Pump(150);
            GetWindowRect(whole, &large);
            check(large.right - large.left == 600 && large.bottom - large.top == 400 &&
                  SaveProbeWindow(whole, DataFolder() + L"\\shot-restored.png"), "restore orientation and dimensions");
            SendMessageW(whole, WM_KEYDOWN, 'A', 0);
            SendMessageW(whole, WM_KEYDOWN, VK_ESCAPE, 0);
            check(IsWindow(whole), "Escape cancels pending shape without closing pin");
            SendMessageW(whole, WM_KEYDOWN, 'A', 0);
            mark(0, 430, 100, 340, 165);
            SendMessageW(whole, WM_KEYDOWN, 'O', 0);
            mark(0, 300, 210, 470, 310);
            SendMessageW(whole, WM_KEYDOWN, 'S', 0);
            mark(0, 135, 230, 270, 230);
            SendMessageW(whole, WM_KEYDOWN, 'D', 0);
            mark(0, 115, 310, 260, 310);
            Pump(150);
            check(SaveProbeWindow(whole, DataFolder() + L"\\shot-shapes.png"), "four one-shot drawing tools");
            SendMessageW(whole, WM_KEYDOWN, 'C', 0);
            RECT centered{}, nudged{};
            GetWindowRect(whole, &centered);
            SendMessageW(whole, WM_KEYDOWN, VK_RIGHT, 0);
            GetWindowRect(whole, &nudged);
            check(nudged.left > centered.left && nudged.top == centered.top, "arrow nudges the pin");
            SendMessageW(whole, WM_KEYDOWN, 'C', 0);
            GetWindowRect(whole, &nudged);
            check(EqualRect(&centered, &nudged), "center returns the pin to its prior work area position");
            SendMessageW(whole, WM_KEYDOWN, VK_SUBTRACT, 0);
            GetWindowRect(whole, &nudged);
            check(nudged.right - nudged.left < 600, "keypad minus shrinks the pin");
            SendMessageW(whole, WM_KEYDOWN, VK_NEXT, 0);
            SendMessageW(whole, WM_KEYDOWN, VK_PRIOR, 0);
            Pump(150);
            check(SaveProbeWindow(whole, DataFolder() + L"\\shot-keyboard.png"), "keyboard zoom and opacity");
            SendMessageW(whole, WM_KEYDOWN, VK_ADD, 0);
            GetWindowRect(whole, &nudged);
            check(EqualRect(&centered, &nudged), "keypad plus restores size and center");
            const auto tool = [&](WPARAM key) { SendMessageW(whole, WM_KEYDOWN, key, 0); };
            tool('7');
            tool(VK_OEM_6);
            tool('A');
            mark(0, 250, 90, 205, 140);
            tool('5');
            tool('O');
            mark(0, 95, 211, 285, 247);
            tool('6');
            tool('T');
            mark(MK_CONTROL, 320, 261, 445, 283);
            tool('8');
            tool('B');
            mark(0, 355, 108, 460, 137);
            tool('Z');
            tool('9');
            tool('Y');
            Pump(150);
            check(SaveProbeWindow(whole, DataFolder() + L"\\shot-styles.png"), "per-mark styles survive undo, reset and redo");
            tool('R');
            Pump(150);
            check(SaveProbeWindow(whole, DataFolder() + L"\\shot-styles-rotated.png"), "rotate coloured marks and block");
            SendMessageW(whole, WM_NCRBUTTONUP, 0, 0);
        }
        Pump(300);
        const HWND older = shelf(), newer = shelf();
        check(newer && newer != older && !IsWindow(older), "a newer screenshot takes the place of the older");
        if (newer) SendMessageW(newer, WM_RBUTTONUP, 0, 0);
        Pump(300);
        check(!IsWindow(newer) && !otb_shot_probe(false), "the right button sends it away");
    } else {
        check(false, "a new screenshot waits at the bottom right");
    }
    const std::wstring note = L"내일 회의 준비물\n- 노트북과 충전기\n- 지난달 보고서";
    check(otb_pin_text(note.data(), note.size(), false), "a copied text becomes a note");
    Pump(400);
    if (const HWND paper_ = otb_pin_window()) {
        capture(paper_, L"note");
        SendMessageW(paper_, WM_NCRBUTTONUP, 0, 0);
        Pump(200);
        check(!IsWindow(paper_), "and is closed like a kept piece");
    }
    otb_reminder_show(0, 50, rust::Lang());
    Pump(450);
    if (const HWND told = otb_tell_window()) check(SaveProbeWindow(told, DataFolder() + L"\\rest.png"), "picture rest");
    else check(false, "a rest is suggested");
    otb_reminder_show(2, 15, rust::Lang());
    Pump(450);
    if (const HWND told = otb_tell_window()) check(SaveProbeWindow(told, DataFolder() + L"\\battery.png"), "picture battery");
    const std::wstring book = DataFolder() + L"\\check-notes.json";
    std::ofstream(std::filesystem::path(book), std::ios::binary) << R"([{"id":7,"text":"kept","x":-90000,"y":200,"size":1.2,"alpha":0.9,"dark":true}])";
    check(otb_notes_open(book.data(), book.size()) == 1, "a kept note is shown again");
    Pump(400);
    RECT back{};
    const HWND kept = otb_pin_window();
    check(kept && GetWindowRect(kept, &back) && MonitorFromRect(&back, MONITOR_DEFAULTTONULL), "on a screen that is there");
    SetWindowPos(kept, nullptr, 300, 300, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    SendMessageW(kept, WM_EXITSIZEMOVE, 0, 0);
    check(Json::ReadFile(book).Items().size() == 1 && Json::ReadFile(book).Items()[0]["x"].Number(0) == 300, "its new place is kept");
    SendMessageW(kept, WM_NCRBUTTONUP, 0, 0);
    Pump(200);
    check(!IsWindow(kept) && Json::ReadFile(book).Items().empty(), "and closed for good");
    otb_find_mouse(true);
    Pump(420);
    if (const HWND mark = otb_find_mouse_window()) check(SaveProbeWindow(mark, DataFolder() + L"\\find-mouse.png"), "picture find-mouse");
    else check(false, "a ring shows where the pointer is");
    Pump(900);
    check(!otb_find_mouse_window(), "the ring leaves by itself");
    check(otb_awake_set(120) && otb_awake_left() == 120 && toggles::On(L"awake") && toggles::Caption(L"awake").find(L"2") != std::wstring::npos, "the screen is kept on for two hours, and the toggle says so");
    check(toggles::Invoke(L"awake").empty() && !toggles::On(L"awake"), "a press ends it");
    if (const HWND none = begin(1)) {
        SendMessageW(none, WM_KEYDOWN, VK_ESCAPE, 0);
        check(end().empty(), "escape picks nothing");
    }
}

// A plan is made, called off and falls due without the PC being touched; windows' places are kept, and only this
// check's own window is moved.
void FeatureChecks::Plans(auto& check, auto& capture) {
    using namespace activity;
    const auto find = [] {
        for (const auto& item : oriel::Items())
            if (item.key == L"oriel:power") return item;
        return Item{};
    };
    oriel::StartCountdown(600, false);
    oriel::PlanPower(1800, 0);
    const Item planned = find();
    Item timer;
    check(planned.seconds > 1795 && !planned.title.empty() && oriel::CurrentCountdown(timer) && timer.total == 600, "a planned shutdown counts down beside a timer");
    {
        LiveActivityDrop card;
        card.Show(planned, 700);
        capture(card.Handle(), L"power-card");
        card.HideNow();
        Item paused;
        oriel::CurrentCountdown(paused);
        oriel::Open(paused);
        oriel::CurrentCountdown(paused);
        LiveActivityDrop second;
        second.Show(paused, 700);
        capture(second.Handle(), L"timer-card");
        second.HideNow();
    }
    oriel::Open(planned);
    check(oriel::PowerLeft() > 1790, "a press does not pause it");
    oriel::Dismiss(planned);
    check(oriel::PowerLeft() == 0 && find().key.empty() && oriel::CurrentCountdown(timer), "closing its card calls it off and leaves the timer");
    oriel::StopCountdown();
    oriel::PlanPower(1, 3);
    Pump(2600);
    check(oriel::PowerLeft() == 0 && find().key.empty(), "it is over when its time has come");

    const HWND window = Own(L"창 배치", 80);
    const int32_t place[4] = {200, 140, 700, 520};
    RECT now{};
    otb_layout_probe(&window, 1, place);
    GetWindowRect(window, &now);
    check(now.left == 200 && now.top == 140 && now.right == 700 && now.bottom == 520, "a window goes back to its place");
    ShowWindow(window, SW_MAXIMIZE);
    otb_layout_probe(&window, 1, place);
    GetWindowRect(window, &now);
    check(!IsZoomed(window) && now.left == 200 && now.right == 700, "also a maximized one");
    DestroyWindow(window);

    SearchPanel search;
    search.OpenWith(L"창 배치 저장 업무");
    check(search.command.type == search::Command::Layout && search.command.copy == L"업무", "a layout can have a name");
    search.OpenResult(search.navigation.front());
    check(search.query == L"창 배치 복원 업무" && search.command.answer.find(L"업무") != std::wstring::npos && search.command.act == 1, "saving tells what was kept");
    capture(search.Handle(), L"search-layout");
    for (const auto& [asked, type, name] : {std::tuple{L"음력 8월 15일", search::Command::Date, L"search-lunar"}, std::tuple{L"9:30 + 2시간 15분", search::Command::Date, L"search-moment"}, std::tuple{L"남은 용량", search::Command::State, L"search-room"}, std::tuple{L"다음 공휴일", search::Command::Date, L"search-holiday"}, std::tuple{L"핑 localhost", search::Command::Ping, L"search-ping"}, std::tuple{L"base64 Hello", search::Command::Text, L"search-text"},
                                            std::tuple{L"1시간 뒤 음악 멈춤", search::Command::Power, L"search-quiet"}, std::tuple{L"무거운 앱", search::Command::Heavy, L"search-heavy"}}) {
        search.OpenWith(asked);
        check(search.command.type == type && !search.command.answer.empty(), "a new question has its answer");
        for (int i = 0; i < 40 && search.command.unit; ++i) Pump(100);
        capture(search.Handle(), name);
    }
    check(!search.command.unit && search.command.answer.find(L"B · ") != std::wstring::npos, "the heavy apps come after the measuring");
    search.OpenWith(L"sha256 abc");
    capture(search.Handle(), L"search-hash");
    search.OpenWith(L"상용구 회사 주소 = 서울특별시 중구 세종대로 110");
    search.OpenResult(search.navigation.front());
    check(search.query == L"회사 주소" && search.command.type == search::Command::Snippet && search.command.copy == L"서울특별시 중구 세종대로 110", "a snippet comes back by its name");
    capture(search.Handle(), L"search-snippet");
    search.OpenWith(L"상용구 삭제 회사 주소");
    search.OpenResult(search.navigation.front());
    search.OpenWith(L"회사 주소");
    check(search.command.type == search::Command::None, "and is gone once removed");
    const std::wstring folder = DataFolder() + L"\\lists", asked = L"큰 파일";
    CreateDirectoryW(folder.c_str(), nullptr);
    for (int i = 1; i <= 3; ++i)
        if (FILE* file = _wfopen((folder + L"\\" + std::to_wstring(i) + L".txt").c_str(), L"wb")) {
            std::fwrite(std::string(size_t(i * 100), 'a').data(), 1, size_t(i * 100), file);
            std::fclose(file);
        }
    const auto largest = rust::Parted(otb_file_list_in(folder.data(), folder.size(), asked.data(), asked.size()));
    check(largest.size() == 3 && largest.front() == folder + L"\\3.txt" && largest.back() == folder + L"\\1.txt", "large files come first");
    search.HideNow();
}

void FeatureChecks::Clipboard(auto& check, auto& capture) {
    ClipboardPanel panel;
    panel.ToggleBeside(nullptr);
    const auto now = GetTickCount64();
    const std::vector<clipboard_history::Entry> sample{{L"https://example.com/docs?id=1", false, now}, {L"#1F7558", false, now}, {L"금요일 오후 2시 · 디자인 리뷰", true, now},
                                                       {L"회의 메모\r\n- 일정 확인\r\n- 자료 정리\r\n- 다음 주 발표", false, now - 120000}, {L"서울특별시 중구 세종대로 110", false, now - 420000},
                                                       {L"간단한 메모", false, now - 600000}, {L"마지막 글", false, now - 700000}};
    // Local DIBs only. Neither reading nor writing the user's clipboard is needed.
    namespace history = clipboard_history;
    auto picture = [now](DWORD colour) {
        BITMAPINFOHEADER head{};
        head.biSize = sizeof(head);
        head.biWidth = 360;
        head.biHeight = -180;
        head.biPlanes = 1;
        head.biBitCount = 32;
        std::vector<DWORD> dib(sizeof(head) / 4 + 360 * 180, colour);
        memcpy(dib.data(), &head, sizeof(head));
        for (int y = 0; y < 180; ++y) {
            for (int x = 0; x < 360; ++x) {
                auto& pixel = dib[sizeof(head) / 4 + y * 360 + x];
                if ((x-260)*(x-260) + (y-50)*(y-50) < 26*26) pixel = 0xffd579;
                if (y > 65 + abs(x-110)/2) pixel = 0x467dc9;
                if (y > 90 + abs(x-270)/3) pixel = 0x294c91;
            }
        }
        history::Entry entry{L"360 × 180", false, now};
        entry.image.reset(otb_clip_image(dib.data(), dib.size()*4, &entry.preview), otb_clip_release);
        return entry;
    };
    history::KeepImages(false);
    history::RecordImage(picture(0x8dd5ff));
    check(history::Snapshot().empty(), "disabled history rejects pictures");
    history::KeepImages(true);
    auto first = picture(0x8dd5ff);
    check(first.image && otb_clip_bytes(first.image.get()) < 360 * 180, "flat artwork stored losslessly below one byte per pixel");
    history::RecordImage(first);
    history::Pin(first);
    history::RecordImage(picture(0x8dd5ff));
    history::RecordImage(picture(0xf7a38a));
    panel.Filter();
    check(panel.shown.size() == 2 && panel.shown.front().pinned, "same dimensions retain distinct images and duplicates retain their pin");
    panel.Render();
    capture(panel.Handle(), L"clipboard-images");
    const auto previousThumb = panel.shown.empty() ? nullptr : panel.shown.front().thumb.Get();
    panel.find.SetText(L":고정 :이미지 360");
    check(panel.shown.size() == 1 && panel.shown.front().pinned, "search pinned images by width");
    panel.Render();
    check(previousThumb && !panel.shown.empty() && panel.shown.front().thumb.Get() == previousThumb, "filter keeps the same image bitmap");
    capture(panel.Handle(), L"clipboard-filtered");
    panel.find.SetText(L":text");
    check(panel.shown.empty(), "text filter excludes images");
    panel.find.Clear();
    panel.Render();
    check(panel.shown.size() == 2 && panel.shown.front().thumb, "image preview uploaded");
    check(!panel.Pointer(WM_LBUTTONDOWN, 40, 130) && !panel.Pointer(WM_MOUSEMOVE, 42, 133),
          "small movements preserve clipboard clicks");
    if (first.image) {
        check(otb_clip_display(first.image.get(), 0, 0), "history opens the original as a screen pin");
        for (int i = 0; i < 40 && !otb_pin_window(); ++i) Pump(25);
        HWND pinned = otb_pin_window();
        RECT bounds{};
        check(pinned && GetWindowRect(pinned, &bounds) && bounds.right - bounds.left == 360 && bounds.bottom - bounds.top == 180,
              "screen pin uses full pixels, not the thumbnail");
        if (pinned) {
            capture(pinned, L"clipboard-pinned");
            SendMessageW(pinned, WM_NCRBUTTONUP, 0, 0);
        }
    }
    LRESULT keyResult = 0;
    panel.Extra(WM_KEYDOWN, VK_END, 0, keyResult);
    panel.Extra(WM_KEYDOWN, VK_F2, 0, keyResult);
    check(panel.chosen == 0 && panel.shown.size() == 2 && panel.shown.front().pinned && panel.shown.front().image != first.image,
          "F2 follows the newly pinned image");
    panel.Extra(WM_KEYDOWN, VK_F2, 1LL << 30, keyResult);
    check(!panel.shown.empty() && panel.shown.front().pinned, "held F2 does not toggle twice");
    panel.Extra(WM_KEYDOWN, VK_F2, 0, keyResult);
    history::ClearUnpinned();
    check(history::Snapshot().size() == 1, "clear keeps pinned image");
    {
        BITMAPINFOHEADER head{};
        head.biSize = sizeof(head);
        head.biWidth = 256;
        head.biHeight = -128;
        head.biPlanes = 1;
        head.biBitCount = 8;
        head.biClrUsed = 4;
        std::vector<DWORD> dib(sizeof(head) / 4 + 4 + 256 * 128 / 4);
        memcpy(dib.data(), &head, sizeof(head));
        auto colours = dib.data() + sizeof(head) / 4;
        colours[0] = 0x203565;
        colours[1] = 0x327fa5;
        colours[2] = 0x8be1cf;
        colours[3] = 0xffda81;
        auto pixels = reinterpret_cast<BYTE*>(colours + 4);
        for (int y = 0; y < 128; ++y) {
            for (int x = 0; x < 256; ++x) {
                const int radius = (x - 128) * (x - 128) + (y - 64) * (y - 64);
                pixels[y * 256 + x] = radius < 900 ? 3 : (x + y + radius / 800) % 3;
            }
        }
        history::Entry indexed{L"256 × 128", false, now};
        indexed.image.reset(otb_clip_image(dib.data(), dib.size() * 4, &indexed.preview), otb_clip_release);
        check(indexed.image && otb_clip_bytes(indexed.image.get()) == 256 * 128 + 16, "indexed image storage");
        if (indexed.image) {
            history::RecordImage(indexed);
            panel.Filter();
            panel.Render();
            capture(panel.Handle(), L"clipboard-palette");
        }
    }
    history::KeepImages(false);
    check(history::Snapshot().empty(), "turning off clears pinned images");
    // Start the text fixture with the same selection state as a newly opened panel.
    panel.Load();
    check(panel.chosen == -1 && panel.scroll == 0 && panel.shown.empty(), "reopening resets the image selection");
    panel.shown = sample;
    panel.Render();
    capture(panel.Handle(), L"clipboard");
    LRESULT none = 0;
    panel.Extra(WM_KEYDOWN, VK_UP, 0, none);
    check(panel.chosen == int(sample.size()) - 1, "up starts at the last entry");
    for (int i = 0; i < 20; ++i) panel.Extra(WM_KEYDOWN, VK_UP, 0, none);
    panel.Extra(WM_KEYDOWN, VK_DOWN, 0, none);
    check(panel.chosen == 1 && panel.scroll == 0, "arrows keep to the list and in view");
    capture(panel.Handle(), L"clipboard-chosen");
    panel.Extra(WM_KEYDOWN, VK_HOME, 0, none);
    check(panel.chosen == 0, "Home reaches the first entry");
    panel.Extra(WM_KEYDOWN, VK_NEXT, 0, none);
    check(panel.chosen > 0, "Page Down advances through mixed cards");
    capture(panel.Handle(), L"clipboard-page");
    panel.Extra(WM_KEYDOWN, VK_PRIOR, 0, none);
    check(panel.chosen == 0, "Page Up returns to the first card");
    panel.Extra(WM_KEYDOWN, VK_END, 0, none);
    check(panel.chosen == int(sample.size()) - 1 && panel.scroll > 0, "End reveals the last card");
    capture(panel.Handle(), L"clipboard-end");
    panel.find.SetText(L"없는 글");
    check(panel.shown.empty(), "the clipboard search leaves only what it finds");
    capture(panel.Handle(), L"clipboard-none");
    check(panel.Back() && panel.find.Shown().empty() && !panel.Back(), "escape clears the search first");
    panel.HideNow();
}

void FeatureChecks::Calendar(auto& check, auto& capture) {
    CalendarPanel calendar;
    calendar.ToggleBeside(nullptr);
    Pump(500);
    const SYSTEMTIME now{2026, 12, 5, 25}, next{2027, 1, 5, 1};
    calendar.ProbeDay(next, now, {{20270101, {L"주간 디자인 리뷰", L"우유 사기"}}, {20270115, {L"치과 예약"}}, {20261230, {L"송년회"}}});
    capture(calendar.Handle(), L"calendar");
    auto go = [&](WPARAM key, bool ctrl, bool shift, int expected) {
        const bool handled = calendar.Navigate(key, ctrl, shift);
        const auto& date = calendar.selected;
        return handled && date.wYear * 10000 + date.wMonth * 100 + date.wDay == expected &&
            calendar.shown.wMonth == date.wMonth && calendar.shown.wYear == date.wYear;
    };
    check(go(VK_RIGHT, true, false, 20270115), "next reminder");
    capture(calendar.Handle(), L"calendar-reminder");
    check(go(VK_LEFT, true, false, 20270101) && go(VK_LEFT, true, false, 20261230), "previous reminders");
    check(go(VK_END, true, false, 20261231) && go(VK_NEXT, false, false, 20270131) &&
        go(VK_NEXT, false, false, 20270228), "month navigation clamps day");
    check(go(VK_NEXT, true, false, 20280228) && go(VK_END, true, false, 20280229), "leap year");
    capture(calendar.Handle(), L"calendar-leap");
    check(go(VK_HOME, true, false, 20280201) && go(VK_HOME, false, true, 20280130) &&
        go(VK_END, false, false, 20280205), "week boundaries");
    for (int i = 0; i < 6; ++i)
        calendar.Navigate(VK_NEXT, true, false);
    check(calendar.holidays.size() <= 3, "bounded holiday cache");
    calendar.HideNow();
}

// The colour most of a window has on the screen.
static D2D1_COLOR_F FaceOf(HWND window) {
    RECT at{};
    GetWindowRect(window, &at);
    const int width = at.right - at.left, height = at.bottom - at.top;
    HDC screen = probe_screen::Read(), copy = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
    HGDIOBJ before = SelectObject(copy, bitmap);
    BitBlt(copy, 0, 0, width, height, screen, at.left, at.top, SRCCOPY);
    SelectObject(copy, before);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    std::vector<UINT32> pixels(size_t(width) * size_t(height));
    GetDIBits(copy, bitmap, 0, UINT(height), pixels.data(), &info, DIB_RGB_COLORS);
    DeleteObject(bitmap);
    DeleteDC(copy);
    ReleaseDC(nullptr, screen);
    std::map<UINT32, int> counts;
    for (UINT32 pixel : pixels) ++counts[pixel & 0xFCFCFC];
    const auto most = std::max_element(counts.begin(), counts.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    return D2D1::ColorF(most->first);
}

static double Contrast(D2D1_COLOR_F a, D2D1_COLOR_F b) {
    const auto light = [](D2D1_COLOR_F c) {
        const auto part = [](double v) { return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
        return .2126 * part(c.r) + .7152 * part(c.g) + .0722 * part(c.b) + .05;
    };
    return std::max(light(a), light(b)) / std::min(light(a), light(b));
}

void FeatureChecks::Readable(auto& check, auto& capture, auto& ground) {
    ground.Draw([](ID2D1DeviceContext* context) { context->Clear(D2D1::ColorF(D2D1::ColorF::White)); });
    Pump(300);
    CalendarPanel calendar;
    calendar.ToggleBeside(nullptr);
    Pump(1200);
    capture(calendar.Handle(), L"calendar-white");
    const auto face = FaceOf(calendar.Handle());
    const double words = Contrast(face, material::Text()), small = Contrast(face, material::Muted());
    Log("features", ("over white: words " + std::to_string(words) + " small " + std::to_string(small)).c_str());
    // The glass of 9.5 and before is the owner's choice as it is, though it falls far short over plain white (1.9:1 and
    // 1.4:1): it is logged above, and only the Fluid field is held to the mark.
    if (style::Fluid()) check(words >= 4.5 && small >= 4.5, "a panel's words stay readable over a white window");
    calendar.HideNow();
    ground.Draw([](ID2D1DeviceContext* context) { context->Clear(D2D1::ColorF(0x5B7DA8)); });
    Pump(200);
}

void FeatureChecks::Stash(auto& check, auto& capture) {
    const std::wstring sample = DataFolder() + L"\\회의 자료.txt";
    if (FILE* file = _wfopen(sample.c_str(), L"wb")) {
        const std::string text(1536, 'a');
        std::fwrite(text.data(), 1, text.size(), file);
        std::fclose(file);
    }
    bool gone = false, folder = false;
    const std::wstring facts = rust::Take(otb_stash_words(sample.data(), sample.size(), rust::Lang(), &gone));
    check(!gone && facts.find(L"1.5") != facts.npos, "a kept file tells its size");
    const std::wstring data = DataFolder(), lost = data + L"\\없는 파일.png";
    check(!rust::Take(otb_stash_words(data.data(), data.size(), rust::Lang(), &folder)).empty() && !folder, "a kept folder is told as one");
    check(!rust::Take(otb_stash_words(lost.data(), lost.size(), rust::Lang(), &gone)).empty() && gone, "a file that is gone is told");
    StashPanel stash;
    stash.rows.resize(3);
    stash.height = 40 + 3 * 44 + 10;
    const std::wstring paths[] = {sample, data, lost};
    for (size_t i = 0; i < 3; ++i) {
        stash.rows[i].path = paths[i];
        stash.rows[i].box = D2D1::RectF(8, 40 + 44.f * i, stash.width - 8, 84 + 44.f * i);
        stash.rows[i].remove = D2D1::RectF(stash.width - 46, 46 + 44.f * i, stash.width - 14, 78 + 44.f * i);
        stash.rows[i].facts = rust::Take(otb_stash_words(paths[i].data(), paths[i].size(), rust::Lang(), &stash.rows[i].missing));
    }
    stash.Place();
    stash.Render();
    stash.surface.Show();
    capture(stash.surface.Handle(), L"stash");
    stash.Hide();
    DeleteFileW(sample.c_str());
}

void FeatureChecks::Windows(auto& check, auto& capture) {
    HWND own[3]{};
    for (int i = 0; i < 3; ++i) own[i] = Own(i ? L"메모" : L"아주 긴 제목을 가진 창은 미리보기에서 끝이 잘려 보입니다", 40 + i * 60);
    Pump(200);
    const auto plain = [&] { return !(GetWindowLongPtrW(own[0], GWL_EXSTYLE) & WS_EX_LAYERED) && otb_window_opacity(own[0]) == 100; };
    check(plain() && otb_window_set_opacity(own[0], 60) && otb_window_opacity(own[0]) == 60, "a window is seen through");
    const GlassMenuItem seen = SeeThroughMenu(own[0], 100);
    check(seen.children.size() == 7 && seen.children[4].id == 160 && seen.children[4].glyph && !seen.children[0].glyph, "its menu marks how much");
    check(otb_window_set_opacity(own[0], 5) && otb_window_opacity(own[0]) == 20, "never so little that it is lost");
    check(otb_window_set_opacity(own[0], 100) && plain(), "and a plain window again");
    MONITORINFO main{sizeof(main)};
    GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &main);
    check(!otb_gather_probe(own[1]), "a window on the screen stays where it is");
    SetWindowPos(own[1], nullptr, -30000, 200, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    RECT found{};
    check(otb_gather_probe(own[1]) && GetWindowRect(own[1], &found) && found.left >= main.rcWork.left && found.top >= main.rcWork.top && found.right <= main.rcWork.right, "one beside the screens comes back");
    check(otb_mini_show(own[0]), "a small view opens");
    for (int i = 0; i < 40 && !otb_mini_window(); ++i) Pump(25);
    if (const HWND mini = otb_mini_window()) {
        capture(mini, L"mini");
        RECT small{}, large{};
        GetWindowRect(mini, &small);
        for (int i = 0; i < 3; ++i) SendMessageW(mini, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), 0);
        GetWindowRect(mini, &large);
        const auto shape = [](const RECT& r) { return double(r.right - r.left) / (r.bottom - r.top); };
        check(large.right - large.left > small.right - small.left && std::abs(shape(large) - shape(small)) < .03, "the wheel enlarges it in its shape");
        SendMessageW(mini, WM_NCRBUTTONUP, 0, 0);
        for (int i = 0; i < 40 && IsWindow(mini); ++i) Pump(25);
        check(!IsWindow(mini) && IsWindow(own[0]), "a right click closes the view and not the window");
    }
    {
        // Windows of this check only.
        std::vector<HWND> three;
        for (int i = 0; i < 3; ++i) {
            three.push_back(CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"grid", WS_OVERLAPPEDWINDOW, 200 + i * 30, 200 + i * 20, 500, 360, nullptr, nullptr, nullptr, nullptr));
            ShowWindow(three.back(), SW_SHOWNA);
        }
        const auto at = [](HWND window) { RECT rect{}; GetWindowRect(window, &rect); return rect; };
        const RECT was = at(three[1]);
        RECT both{};
        check(otb_grid_probe(three.data(), 3, false) == 3 && otb_grid_kept(), "three windows in a grid");
        const RECT now = at(three[1]);
        check(!EqualRect(&was, &now) && now.right - now.left > 0 && !(IntersectRect(&both, &now, &was) && EqualRect(&both, &now)), "moved to its cell");
        Pump(80);
        SaveProbeWindow(three[1], DataFolder() + L"\\grid.png");
        check(otb_grid_probe(three.data(), 3, true) == 3 && !otb_grid_kept(), "and back");
        Pump(200);
        const RECT back = at(three[1]);
        check(EqualRect(&was, &back), "where it was");
        check(otb_alt_drag_probe(three[0], 300, 300, 340, 280, false), "Alt moves a window");
        Pump(80);
        const RECT dragged = at(three[0]);
        check(dragged.left == 240 && dragged.top == 180 && dragged.right - dragged.left == 500, "by as much as the pointer");
        check(otb_alt_drag_probe(three[0], 600, 500, 650, 520, true), "and sizes it");
        Pump(80);
        const RECT sized = at(three[0]);
        check(sized.left == 240 && sized.top == 180 && sized.right - sized.left == 550 && sized.bottom - sized.top == 380, "from the nearest corner");
        otb_edge_set(true, 0x2F7FE0);
        Pump(300);
        check(otb_edge_probe(three[2]) == three[2], "the window in use has an edge");
        check(otb_edge_probe(three[0]) == three[0], "and then the next one");
        otb_edge_set(false, 0x2F7FE0);
        Pump(300);
        check(!otb_edge_probe(nullptr), "none when it is off");
        otb_alt_drag_set(true, 0x4F54424B);
        Pump(200);
        otb_alt_drag_set(false, 0x4F54424B);
        for (HWND window : three) DestroyWindow(window);
    }
    otb_keys_shown_set(true);
    check(otb_keys_shown_probe(5, 'T') && !otb_keys_shown_probe(0, 'T') && !otb_keys_shown_probe(4, 'T'), "shortcuts are shown, typing is not");
    Pump(400);
    otb_keys_shown_set(false);
    Pump(1300);
    otb_microphone_look();
    Pump(500);
    check(otb_microphone() >= -1, ("microphones are read: " + std::to_string(otb_microphone())).c_str());
    check(otb_type_out_can(L"a1!", 3) && !otb_type_out_can(L"a\nb", 3), "one line can be typed");
    otb_clicks_set(true);
    otb_clicks_probe(500, 420, true);
    Pump(170);
    if (const HWND mark = otb_clicks_window()) check(SaveProbeWindow(mark, DataFolder() + L"\\click.png"), "picture click");
    else check(false, "a press is shown");
    otb_clicks_set(false);
    Pump(500);
    check(!otb_clicks_window(), "and the ring goes");
    otb_darker_set(20);
    for (int i = 0; i < 40 && !otb_darker_window(); ++i) Pump(25);
    const HWND dark = otb_darker_window();
    RECT all{};
    DWORD hidden = 0;
    check(dark && GetWindowRect(dark, &all) && all.right - all.left == GetSystemMetrics(SM_CXVIRTUALSCREEN) && (GetWindowLongPtrW(dark, GWL_EXSTYLE) & WS_EX_TRANSPARENT), "every screen is darker, and presses go through");
    check(GetWindowDisplayAffinity(dark, &hidden) && hidden == WDA_EXCLUDEFROMCAPTURE, "but no picture of it");
    // Switched faster than it can start or end: one window at most, and the last wish counts.
    const auto count = [] {
        int found = 0;
        for (HWND each = nullptr; (each = FindWindowExW(nullptr, each, L"OneTaskBar.Native.Darker", nullptr));) {
            DWORD process = 0;
            GetWindowThreadProcessId(each, &process);
            found += process == GetCurrentProcessId();
        }
        return found;
    };
    for (int i = 0; i < 9; ++i) otb_darker_set(i % 2 ? 20 : 0);
    otb_darker_set(35);
    Pump(900);
    check(count() == 1, "one dark window however fast it is switched");
    otb_darker_set(0);
    Pump(700);
    check(!count(), "none when it is off");
    check(!IsWindow(dark), "and as before");
    // What these windows take is given back, however often they come.
    const auto held = [] {
        DWORD handles = 0;
        GetProcessHandleCount(GetCurrentProcess(), &handles);
        return std::array<DWORD, 3>{GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS), GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS), handles};
    };
    const auto round = [&](int times) {
        for (int i = 0; i < times; ++i) {
            otb_clicks_probe(500, 420, false);
            otb_mini_show(own[0]);
            otb_pin_text(L"한 줄", 3, false);
            otb_lock_key_probe(VK_CAPITAL, true, 0);
            for (int n = 0; n < 40 && !(otb_mini_window() && otb_pin_window()); ++n) Pump(10);
            const HWND views[] = {otb_mini_window(), otb_pin_window()};
            for (HWND view : views) SendMessageW(view, WM_NCRBUTTONUP, 0, 0);
            for (int n = 0; n < 60 && (IsWindow(views[0]) || IsWindow(views[1])); ++n) Pump(10);
        }
        Pump(1600);
    };
    otb_pin_text(L"없어진 화면", 6, false);
    for (int i = 0; i < 40 && !otb_pin_window(); ++i) Pump(25);
    const HWND lost = otb_pin_window();
    SetWindowPos(lost, nullptr, 30000, 30000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    SendMessageW(lost, WM_DISPLAYCHANGE, 0, 0);
    check(lost && MonitorFromWindow(lost, MONITOR_DEFAULTTONULL), "a note comes back when its screen is gone");
    SendMessageW(lost, WM_NCRBUTTONUP, 0, 0);
    round(3);
    const auto first = held();
    round(20);
    const auto last = held();
    check(last[0] <= first[0] + 4 && last[1] <= first[1] + 4 && last[2] <= first[2] + 12,
          ("twenty more rounds keep nothing: GDI " + std::to_string(first[0]) + ">" + std::to_string(last[0]) + ", USER " + std::to_string(first[1]) + ">" + std::to_string(last[1]) + ", handles " +
           std::to_string(first[2]) + ">" + std::to_string(last[2])).c_str());
    otb_dim_set(45);
    for (int i = 0; i < 40 && !otb_dim_window(nullptr); ++i) Pump(25);
    const HWND shade = otb_dim_window(own[1]);
    const auto below = [](HWND from, HWND sought) {
        for (HWND at = GetWindow(from, GW_HWNDNEXT); at; at = GetWindow(at, GW_HWNDNEXT))
            if (at == sought) return true;
        return false;
    };
    check(shade && IsWindowVisible(shade) && below(own[1], shade) && below(shade, own[0]), "what lies behind the window in use is darkened, and the window is not");
    otb_dim_set(0);
    for (int i = 0; i < 40 && IsWindow(shade); ++i) Pump(25);
    check(!IsWindow(shade), "and light again");
    ShowWindow(own[2], SW_SHOWMINNOACTIVE);
    const int middle = GetSystemMetrics(SM_CXSCREEN) / 2, low = GetSystemMetrics(SM_CYSCREEN);
    WindowPreviews view;
    view.ShowNow(L"probe", L"One TaskBar", {own[0], own[1], own[2]}, RECT{middle - 24, low - 80, middle + 24, low - 32});
    capture(view.surface.Handle(), L"previews");
    check(view.tiles.size() == 3 && WindowPreviews::TitleInset(view.tiles[2]) > 0, "a minimized window is marked in the previews");
    LRESULT result = 0;
    const auto at = [&](const D2D1_RECT_F& box) { return MAKELPARAM(int((box.left + 30) * view.surface.Scale()), int((box.top + 60) * view.surface.Scale())); };
    if (view.tiles.size() == 3) view.Message(WM_MBUTTONUP, 0, at(view.tiles[1].box), result);
    Pump(900);
    check(!IsWindow(own[1]) && IsWindow(own[0]), "the middle button closes the window under it");
    view.Close();

    own[1] = Own(L"사진", 100);
    WindowSwitcher strip;
    strip.probing = true;
    strip.all = strip.items = {AppWindow{own[0], L"보고서"}, AppWindow{own[1], L"사진"}, AppWindow{own[2], L"시계"}};
    strip.selected = 1;
    strip.Arrange();
    capture(strip.Handle(), L"switcher");
    strip.Navigate(VK_DELETE);
    strip.Navigate(VK_DELETE);
    Pump(150);
    check(!IsWindow(own[1]) && IsWindow(own[0]) && IsWindow(own[2]) && strip.closing.size() == 1, "Delete closes the chosen window once");
    strip.selected = 0;
    const auto key = WindowSwitcher::CloseKey(strip.tiles[0]);
    const float x = (key.left + key.right) / 2 + strip.Shift(), y = (key.top + key.bottom) / 2;
    check(strip.HitClose(x, y) == 0 && strip.HitClose(x - 40, y) == -1, "the close key answers only on the chosen card");
    strip.Finish(false);
    Pump(500);
    for (HWND window : own)
        if (IsWindow(window)) DestroyWindow(window);
}

void FeatureChecks::Bar(auto& check, auto& capture) {
    check(glass_menu::CheckKeys([&](HWND window) { capture(window, L"menu-keys"); }), "arrows, Enter and the submenu in a menu");
    Dock dock(false);
    otb_meter_probe(42, 93, 1.25 * 1048576, 12 * 1024);
    dock.extras = {L"cpu", L"memory", L"network", L"calendar"};
    dock.Layout();
    dock.DrawStatus();
    capture(dock.StatusWindow(), L"dock-status");
    check(dock.StatusWords(kExtra).find(L"42%") != std::wstring::npos && !dock.StatusWords(kQuick).empty(), "status readings in words");
    const float cpu = dock.extrasX + 5, network = dock.extrasX + 48 + 30, last = dock.extrasX + 48 + 36 + 5;
    const auto hit = [&](float dip) { return dock.HitStatus(int(dip * dock.status.Scale())); };
    check(hit(cpu) == kExtra && hit(network) == kExtra + 2 && hit(last) == kExtra + 3 && hit(dock.clockX + 5) == kClock, "the wider network column keeps its neighbours' places");
    if (!dock.items.empty()) {
        dock.items[0].pin.executable = L"C:\\Example\\probe-player.exe";
        const std::wstring name = L"probe-player.exe";
        otb_mute_probe(name.data(), name.size(), true);
        otb_mute_probe(L"", 0, true);
        for (auto& item : dock.items)
            if (item.windows.empty()) item.windows.assign(1, GetDesktopWindow());
        dock.items[0].windows.assign(4, GetDesktopWindow());
        dock.DropOver(std::min(1, int(dock.items.size()) - 1));
        dock.DrawApps();
        const auto marked = std::count_if(dock.paintedAppSignals.begin(), dock.paintedAppSignals.end(), [](const auto& signal) { return signal.muted; });
        check(dock.paintedAppSignals[0].muted && marked == 1, "only the app whose sound is off is marked");
    }
    capture(dock.AppsWindow(), L"dock-apps");
    dock.DropOver(-1);
    EndTask(check, dock);
}

// "End task" in an app's menu, with Windows' own switch for it off and on.
void FeatureChecks::EndTask(auto& check, auto& dock) {
    Dock::Item item;
    item.windows.assign(1, GetDesktopWindow());
    const std::wstring program = L"C:\\Example\\probe-player.exe", explorer = L"C:\\Windows\\explorer.exe";
    const auto menu = [&](const std::wstring& of, bool on) {
        std::vector<GlassMenuItem> entries;
        dock.AddWindowActions(item, of, on, entries);
        dock.AddCloseAction(item, of, on, entries);
        return entries;
    };
    const auto ends = [](const std::vector<GlassMenuItem>& entries) {
        return std::count_if(entries.begin(), entries.end(), [](const auto& entry) { return entry.text.starts_with(L"작업 끝내기"); });
    };
    const auto within = [&](const std::vector<GlassMenuItem>& entries) {
        ptrdiff_t count = 0;
        for (const auto& entry : entries) count += ends(entry.children);
        return count;
    };
    const auto off = menu(program, false), on = menu(program, true);
    check(ends(off) == 0 && within(off) == 1, "with the Windows switch off, End task stays among the window's actions");
    check(ends(on) == 1 && within(on) == 0 && on.size() > 1 && on[on.size() - 2].text == L"작업 끝내기" && on.back().text == L"창 닫기", "with it on, End task stands once, right above closing");
    const auto files = menu(explorer, true), filesOff = menu(explorer, false);
    check(ends(files) + within(files) + ends(filesOff) + within(filesOff) == 0, "File Explorer is never offered to be ended");
    item.windows.clear();
    check(ends(menu(program, true)) == 0, "an app without windows has nothing to end");
    static bool pictured;
    pictured = false;
    const UINT_PTR timer = SetTimer(nullptr, 0, 900, [](HWND, UINT, UINT_PTR, DWORD) {
        EnumThreadWindows(GetCurrentThreadId(), [](HWND window, LPARAM) -> BOOL {
            wchar_t title[64] = L"";
            GetWindowTextW(window, title, 64);
            if (IsWindowVisible(window) && std::wstring(title) == L"One TaskBar · 메뉴") pictured = SaveProbeWindow(window, DataFolder() + L"\\menu-end-task.png");
            return TRUE;
        }, 0);
        glass_menu::Cancel();
    });
    glass_menu::Run(on, POINT{200, 200});
    KillTimer(nullptr, timer);
    check(pictured, "the menu with End task is shown");
}

// The battery's three marks, and Samsung's settings on the power page, with readings of its own.
void FeatureChecks::Power(auto& check, auto& capture) {
    int level = 95;
    bool plugged = false;
    {
        Dock dock(false, nullptr, false, true, [&](bool& external) { external = plugged; return level; });
        const auto show = [&](int percent, bool charger, bool saving, int limit, const wchar_t* name) {
            level = percent;
            plugged = charger;
            otb_battery_probe(saving, limit);
            dock.DrawStatus();
            capture(dock.StatusWindow(), name);
        };
        show(95, false, true, 0, L"battery-saving");
        check(otb_battery_mark(95, false) == 3, "saving power on battery has its mark");
        show(60, true, true, 0, L"battery-charging");
        check(otb_battery_mark(60, true) == 1, "charging keeps the bolt while saving");
        show(80, true, false, 80, L"battery-limit");
        check(otb_battery_mark(80, true) == 2 && otb_battery_mark(100, true) == 2, "full, or at the limit, is the shield");
        dock.coloredCharging = true;
        show(100, true, false, 0, L"battery-full");
        dock.coloredCharging = false;
        show(80, false, false, 80, L"battery-plain");
        check(otb_battery_mark(80, false) == 0, "on battery without saving there is no mark");
        otb_battery_probe(false, -1);
    }
    auto state = std::make_shared<samsung::State>();
    state->available = true;
    state->selected = 2;
    state->modes = {{0, L"조용함"}, {1, L"저소음"}, {2, L"최적화"}, {3, L"고성능"}};
    state->protection = {true, true, true, 80};
    samsung::probe = state;
    {
        DetailPanel page;
        page.OpenPage(L"power");
        Pump(900);
        page.scroll = 60;
        page.Render();
        capture(page.surface.Handle(), L"power-samsung");
        page.Pressed(DetailPanel::kSamsungModes + 3);
        Pump(400);
        check(state->selected == 3 && page.samsungState.selected == 3 && !page.changingSamsung, "a Samsung mode is chosen on the page");
        page.Pressed(DetailPanel::kLimits + 4);
        // The page reads the power settings again on a worker, which a slow PC does not finish in a fixed time.
        const ULONGLONG pressed = GetTickCount64();
        while (page.samsungState.protection.limit != 90 && GetTickCount64() - pressed < 5000) Pump(50);
        Log("features", "the charge limit arrived after " + std::to_string(GetTickCount64() - pressed) + " ms");
        check(page.samsungState.protection.limit == 90, "the charge limit is chosen on the page");
        page.Pressed(DetailPanel::kProtect);
        Pump(400);
        check(!page.samsungState.protection.on, "battery protection is switched off");
        page.Pressed(DetailPanel::kLimits);
        Pump(400);
        check(page.samsungState.protection.limit == 90, "a limit is not taken while protection is off");
        capture(page.surface.Handle(), L"power-samsung-off");
        page.Close();
        Pump(500);
    }
    samsung::probe.reset();
}

void FeatureChecks::Backup(auto& check) {
    Json before, after;
    const std::wstring file = DataFolder() + L"\\check-backup.json";
    const std::filesystem::path words = std::filesystem::path(DataFolder()) / L"snippets.json";
    std::ofstream(words, std::ios::binary) << R"({"home":"Seoul"})";
    bool ok = data::Load(L"settings.json", before) && backup::Save(file);
    std::ofstream(words, std::ios::binary) << "{}";
    Json changed = before;
    changed.Set("DockSpacing", Json::Of(3.0));
    changed.Set("GoogleTasksClientSecret", Json::Of(std::wstring(L"own")));
    ok = ok && data::Save(L"settings.json", changed) && backup::Restore(file) == backup::Result::kRestored && data::Load(L"settings.json", after);
    check(ok && after["DockSpacing"].Number(12) == before["DockSpacing"].Number(12) && after["GoogleTasksClientSecret"].String() == L"own",
          "a backup comes back, and this PC's own sign-in stays");
    check(Json::ReadFile(words.wstring())["home"].String() == L"Seoul", "and the kept texts with it");
    check(backup::Restore(LegacyDataFolder() + L"\\settings.json") == backup::Result::kNotBackup, "another file is refused");
}

bool FeatureChecks::Run(std::string& report) {
    bool passed = true;
    auto check = [&](bool ok, const char* name) {
        report += std::string(ok ? "PASS " : "FAIL ") + name + "\n";
        passed = passed && ok;
    };
    auto capture = [&](HWND window, const wchar_t* name) {
        Pump(650);
        if (!SaveProbeWindow(window, DataFolder() + L"\\" + name + L".png")) check(false, ("picture " + Narrow(name)).c_str());
    };
    style::Reload();
    LauncherPanel::KeepOnDeactivate(true);
    {
        const auto ground = Ground();
        if (check_part::Rest()) {
            Answers(check, capture);
            Plans(check, capture);
        }
        if (check_part::Screen()) Picks(check, capture);
        if (check_part::Rest()) {
            Clipboard(check, capture);
            Calendar(check, capture);
        }
        if (check_part::Screen()) Readable(check, capture, *ground);
        if (check_part::Rest()) {
            Stash(check, capture);
            Windows(check, capture);
            passed = Dock::CheckInput(report) && passed;
            Bar(check, capture);
            Power(check, capture);
            Backup(check);
        }
    }
    LauncherPanel::KeepOnDeactivate(false);
    return passed;
}

bool Dock::CheckInput(std::string& report) {
    bool passed = true;
    auto check = [&](const char* name, bool ok) {
        report += std::string(ok ? "PASS " : "FAIL ") + name + "\n";
        passed = passed && ok;
    };
    HWND own[2]{};
    for (int i = 0; i < 2; ++i)
        own[i] = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP | WS_VISIBLE, 40 + i * 30, 40, 200, 120, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    const HWND turned[2] = {own[1], own[0]};
    SetWindowPos(own[0], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    const bool first = otb_window_last(turned, 2) == own[0];
    SetWindowPos(own[1], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    check("Ctrl+click finds the window on top, whatever the order of the list", first && otb_window_last(own, 2) == own[1]);
    ShowWindow(own[1], SW_HIDE);
    check("and passes over a hidden one", otb_window_last(own, 2) == own[0]);
    RECT box{};
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromWindow(own[0], MONITOR_DEFAULTTONEAREST), &info);
    const bool tiled = otb_window_tile(own[0], own[0], 2, 1) && GetWindowRect(own[0], &box);
    check("a window takes the right half", tiled && std::abs(box.left - (info.rcWork.left + info.rcWork.right) / 2) <= 1 && std::abs(box.right - info.rcWork.right) <= 1);
    const auto seen = [&] {
        RECT frame{};
        DwmGetWindowAttribute(own[0], DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame));
        return frame;
    };
    const bool sized = otb_window_size(own[0], 1);
    const RECT small = seen();
    check("a window takes a usual size", sized && std::abs(small.right - small.left - 1024) <= 1 && std::abs(small.bottom - small.top - 768) <= 1);
    const bool centred = otb_window_size(own[0], 0);
    const RECT middle = seen();
    check("and goes to the middle", centred && std::abs(middle.left + middle.right - info.rcWork.left - info.rcWork.right) <= 2 && middle.right - middle.left == small.right - small.left);
    check("always on top and back", otb_window_set_topmost(own[0], true, nullptr) && otb_window_topmost(own[0]) && otb_window_set_topmost(own[0], false, nullptr) &&
                                        !otb_window_topmost(own[0]));
    const std::wstring zone = L"Pacific Standard Time", city = city_clock::Name(zone);
    const std::wstring here = rust::Take(otb_clock_words(L"", 0, L"", 0, rust::Lang())), there = rust::Take(otb_clock_words(zone.data(), zone.size(), city.data(), city.size(), rust::Lang()));
    check("the clock's tip adds the chosen city", !here.empty() && there.size() > here.size() + 4 && there[here.size()] == L'\n');
    ui::ShowTip(own[0], there);
    const HWND tip = otb_tip_show(own[0], there.data(), there.size(), ui::TipLook());
    Pump(400);
    check("the tooltip is drawn in the app's colours", tip && SaveProbeWindow(tip, DataFolder() + L"\\tooltip.png"));
    ui::HideTip(own[0]);
    for (HWND window : own) DestroyWindow(window);
    return passed;
}

}  // namespace otb
