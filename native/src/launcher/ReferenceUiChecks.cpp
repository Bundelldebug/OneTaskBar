#include "launcher/LauncherPanel.h"
#include "launcher/AppDrawer.h"
#include "launcher/QuickPanel.h"
#include "launcher/NoticePanel.h"
#include "dock/CompanionCapture.h"
#include "launcher/DetailPanel.h"
#include "launcher/SearchPanel.h"
#include "launcher/ReferenceShellChecks.h"
#include "dock/TopBar.h"
#include "dock/MediaDrop.h"

#include <dwmapi.h>
#include <filesystem>
#include <fstream>
#include <set>

#include "PanelProbe.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "shell/DataStore.h"
#include "ui/Style.h"
#include "gfx/ProbeScreen.h"

namespace otb {
namespace {
void PumpReferenceUi(DWORD milliseconds, bool advance = true) {
    ULONGLONG end = GetTickCount64() + milliseconds;
    do {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if ((message.message >= WM_MOUSEFIRST && message.message <= WM_MOUSELAST) ||
                (message.message >= WM_KEYFIRST && message.message <= WM_KEYLAST) ||
                (message.message >= WM_POINTERUPDATE && message.message <= WM_POINTERLEAVE) || message.message == WM_TOUCH) continue;
            DispatchMessageW(&message);
        }
        if (advance && FrameClock::Instance().Active() && !FrameClock::Instance().Early()) FrameClock::Instance().Tick();
        Sleep(4);
    } while (GetTickCount64() < end);
}
}

struct ReferenceUiChecks {
private:
    static void CheckWifiPage(auto& check, auto& shot) {
        class OfflineDetail : public DetailPanel { void Load() override {} };
        OfflineDetail detail;
        detail.page = L"wifi";
        detail.radio.known = detail.radio.wifiOn = true;
        WifiNetwork network;
        network.name = L"Reference Wi-Fi";
        network.connected = network.secure = true;
        network.signal = 90;
        detail.networks.push_back(network);
        detail.FromTop(2);
        detail.Open();
        PumpReferenceUi(650);
        size_t radioCount = 0;
        bool details = false, done = false, connected = false;
        for (const auto& spot : detail.spots) {
            radioCount += spot.id == DetailPanel::kRadio;
            details |= spot.id == DetailPanel::kSystemSettings;
            done |= spot.id == DetailPanel::kBack && spot.rect.top > detail.height - 130;
            connected |= spot.id == DetailPanel::kRows;
        }
        check(L"DeX connection has one radio and reachable network/details/done targets", radioCount == 1 && details && done && connected);
        check(L"Connection retains original density with the reference contents", detail.ReferenceConnection() && std::abs(detail.surface.Scale() - GetDpiForWindow(detail.Handle()) / 96.f) < .01f && detail.height == 696);
        check(L"DeX connection captured without a real scan", shot(detail, L"dex-wifi"));
        int returned = 0;
        detail.back = [&] { ++returned; };
        detail.Pressed(DetailPanel::kBack);
        check(L"DeX connection Done returns through the existing callback", returned == 1);
        detail.HideNow();
    }

    static void CheckDrawerRows(auto& check, auto& shot) {
        AppDrawer drawer;
        drawer.Open();
        PumpReferenceUi(650);
        PopulateDrawerApps(drawer);
        drawer.Refit();
        PumpReferenceUi(400);
        check(L"Two DeX rows fit a compact drawer with 208 DIP search", drawer.height == 300 &&
              drawer.searchField.drawn.right - drawer.searchField.drawn.left == 208);
        for (int n = 17; n <= 64; ++n)
            drawer.tiles.push_back({L"fixture-app-" + std::to_wstring(n), L"Fixture " + std::to_wstring(n)});
        drawer.Refilter();
        drawer.Refit();
        PumpReferenceUi(400);
        check(L"Eight rows grow to the 604 DIP limit and scroll", drawer.height == 604 && drawer.scrollMax > 0);
        check(L"DeX drawer captured", shot(drawer, L"dex-apps"));
        ShowWindow(drawer.Handle(), SW_HIDE);
        drawer.Toggle();
        PumpReferenceUi(650);
        check(L"An externally hidden launcher reopens on the first request",
              drawer.Visible() && IsWindowVisible(drawer.Handle()));
        drawer.HideNow();
    }

    static void CheckFinderSelection(auto& check, auto& shot, SearchPanel& search) {
        check(L"Finder keeps the284x38 bottom field", search.fieldBox.right - search.fieldBox.left == 284 && search.fieldBox.bottom - search.fieldBox.top == 38);
        size_t appCount = 0;
        size_t firstRow = 0;
        float firstRowTop = -1;
        bool topic = false;
        for (const auto& item : search.items) {
            appCount += item.kind == SearchPanel::kApp;
            if (item.kind == SearchPanel::kApp) {
                if (firstRowTop < 0) firstRowTop = item.rect.top;
                firstRow += item.rect.top == firstRowTop;
            }
            topic |= item.kind == SearchPanel::kSetting;
        }
        check(L"Reference Finder retains up to12 recent apps without empty-query topic cards", appCount == search.apps.size() && appCount <= 12 && !topic);
        check(L"Finder keeps seven recent apps per row when space permits", firstRow == std::min<size_t>(7, appCount));
        const auto* layout = search.items.data();
        search.Render();
        check(L"Unchanged Finder caret/selection redraw reuses its card layout", !search.layoutDirty && search.items.data() == layout);
        check(L"DeX Finder captured", shot(search, L"dex-finder"));
        search.Navigate(VK_DOWN);
        check(L"Finder keyboard navigation still reaches its first result", search.navigation.empty() || search.selected == search.navigation.front());
        search.field.SetText(L"Wi-Fi");
        search.filesReady = true;
        search.layoutDirty = true;
        search.Render();
        check(L"Typed reference Finder still exposes matching Windows settings", !search.query.empty() && !search.settings.empty());
        check(L"DeX Finder results captured", shot(search, L"dex-finder-query"));
        search.HideNow();
        check(L"Hiding Finder retires scrolling and pending file work", !FrameClock::Instance().Running(&search.offset) && search.field.Focused() == false &&
              (!search.fileCancel || search.fileCancel->load()));
        CheckDrawerRows(check, shot);
    }

    static void CheckPickerAdds(auto& check, auto& shot, QuickPanel& quick) {
        bool pickerOnly = true;
        for (const auto& spot : quick.spots)
            if (spot.id == QuickPanel::kEdit || spot.id == QuickPanel::kAddItem) pickerOnly = false;
        check(L"Picker replaces the entire board and footer", pickerOnly && quick.pickBox.top == 0 &&
              quick.pickBox.bottom == quick.height && !quick.pickable.empty());
        if (!quick.pickable.empty()) {
            const auto key = quick.pickable.front();
            int last = 0;
            for (const auto& slot : quick.board.Items())
                if (!slot.hidden) last = std::max(last, slot.y + slot.rows);
            quick.Pressed(QuickPanel::kPick);
            PumpReferenceUi(600);
            const auto* item = quick.board.Find(key);
            check(L"Picker appends the chosen item below all existing rows", !quick.picking && quick.editing &&
                  item && !item->hidden && item->y == last && quick.scroll + quick.viewHeight >= quick.boardHeight - 1);
            check(L"New last row captured", shot(quick, L"added"));
        }
    }

    static void CheckQuickLayout(auto& check, auto& shot, QuickPanel& quick, RECT& quickBounds) {
        HDC quickScreen = probe_screen::Read();
        COLORREF quickOutside = GetPixel(quickScreen, quickBounds.left + 2, (quickBounds.top + quickBounds.bottom) / 2);
        ReleaseDC(nullptr, quickScreen);
        check(L"Quick layout refresh cannot flash a full-size plate", quickOutside == RGB(0x93, 0xBD, 0xC5));
        float beforeClose = quick.referencePhase.value;
        quick.Close();
        check(L"Closing during arrival preserves the current pose", quick.referencePhase.value == beforeClose);
        quick.StepMotion(.025);
        float beforeReopen = quick.referencePhase.value;
        quick.Open();
        check(L"Reopening reverses from the drawn pose", quick.reference && quick.referencePhase.value == beforeReopen && quick.referencePhase.to == 1);
        PumpReferenceUi(700);
        check(L"Settled Quick has exact bounds and retires its animation", quick.referencePhase.value == 1 &&
              quick.referenceShape.left == 0 && quick.referenceShape.bottom == quick.height && !FrameClock::Instance().Running(&quick));
        check(L"Quick retains its home action", std::any_of(quick.spots.begin(), quick.spots.end(), [](const auto& spot) { return spot.id == QuickPanel::kHome; }));
        check(L"Settled Quick frame captured", shot(quick, L"quick"));
        quick.ProbeEdit(1);
        PumpReferenceUi(400);
        bool addAtBottom = false, doneAtTop = false;
        for (const auto& spot : quick.spots) {
            if (spot.id == QuickPanel::kAddItem) addAtBottom = spot.rect.top > quick.height - 60;
            if (spot.id == QuickPanel::kEdit) doneAtTop = spot.rect.bottom < quick.boardTop;
        }
        check(L"Editor exposes Done above the board and Add below it", addAtBottom && doneAtTop && quick.boardTop == quick.kEditorTop);
        check(L"Editor frame clock retires at rest", !FrameClock::Instance().Running(&quick.editorMotion));
        check(L"Board editor captured", shot(quick, L"editor"));
        quick.ProbeEdit(2);
        PumpReferenceUi(450);
        check(L"Toggle editing remains inside the board viewport", quick.contents && quick.expanded && quick.memberRects.size() > 0);
        check(L"Toggle editor captured", shot(quick, L"members"));
        quick.ProbeEdit(3);
        PumpReferenceUi(350);
        check(L"Add picker retains its searchable visible hit target", quick.picking && quick.searchBox.right > quick.searchBox.left && quick.pickBox.bottom <= quick.height);
        check(L"Add picker captured", shot(quick, L"picker"));
        CheckPickerAdds(check, shot, quick);
        quick.HideNow();
        check(L"Hidden Quick releases editor and sheet motion", !FrameClock::Instance().Running(&quick) && !FrameClock::Instance().Running(&quick.editorMotion));
    }

    static void CheckWideGrid(Json& settings, auto& check, auto& shot, AppDrawer& drawer) {
        std::set<int> firstRow;
        float firstTop = 0;
        for (const auto& spot : drawer.spots) {
            if (spot.id < AppDrawer::kTiles) continue;
            if (firstRow.empty()) firstTop = spot.rect.top;
            if (std::abs(spot.rect.top - firstTop) < 1) firstRow.insert(int(spot.rect.left));
        }
        check(L"Wide apps grid fits eight independent columns", firstRow.size() == 8);
        auto search = drawer.searchField.drawn;
        check(L"Floating search is compact and stays below the grid", search.right - search.left == 208 && search.bottom - search.top == 34 && search.top == drawer.height - 48);
        check(L"Settled apps captured", shot(drawer, L"apps"));
        RECT bounds{};
        GetWindowRect(drawer.Handle(), &bounds);
        drawer.width = 304;
        drawer.height = drawer.frameHeight = 440;
        float scale = drawer.surface.Scale();
        drawer.surface.Place(bounds.left, bounds.top, int(304 * scale), int(440 * scale));
        drawer.DrawReferencePose();
        drawer.Render();
        firstRow.clear();
        for (const auto& spot : drawer.spots) {
            if (spot.id < AppDrawer::kTiles) continue;
            if (firstRow.empty()) firstTop = spot.rect.top;
            if (std::abs(spot.rect.top - firstTop) < 1) firstRow.insert(int(spot.rect.left));
        }
        check(L"Constrained apps grid reduces columns without horizontal overflow", firstRow.size() == 3 &&
              std::all_of(drawer.spots.begin(), drawer.spots.end(), [&](const auto& spot) { return spot.rect.left >= 0 && spot.rect.right <= drawer.width; }));
        check(L"Narrow apps captured", shot(drawer, L"apps-narrow"));
        drawer.Close();
        PumpReferenceUi(400);
        check(L"Closed apps hide and retire shared motion", !drawer.surface.Visible() && !FrameClock::Instance().Running(&drawer));
        settings.Set("Animations", Json::Of(false));
        data::Save(L"settings.json", settings);
        drawer.Open();
        check(L"Disabled motion presents exact final geometry immediately", drawer.referencePhase.value == 1 && drawer.referenceShape.top == 0);
        drawer.HideNow();
    }

    static void CheckFoldedQuick(auto& check, auto& shot, MONITORINFO& monitor, QuickPanel& quick) {
        quick.media.active = false;
        quick.player.Update(quick.Handle(), true, quick.media);
        quick.ResizeReference();
        quick.Render();
        PumpReferenceUi(700);
        float scale = GetDpiForWindow(quick.Handle()) / 96.f;
        RECT folded{};
        GetWindowRect(quick.Handle(), &folded);
        check(L"Reference Quick retains its original380DIP width", std::abs(quick.surface.Scale() / scale - 1.f) < .01f &&
              std::abs((folded.right - folded.left) / scale - 380) < 1);
        check(L"DeX Quick aligns beneath the thin band with18DIP right margin", std::abs((folded.top - monitor.rcMonitor.top) / scale - 34) < 1 &&
              std::abs((monitor.rcMonitor.right - folded.right) / scale - 18) < 1);
        check(L"DeX top band and panel anchor use26 and34DIP", TopBar::Height() == 26 && TopBar::PanelTop() == 34);
        check(L"DeX folded Quick captured", shot(quick, L"dex-quick"));
        float foldedHeight = quick.height;
        quick.ProbeExpand();
        float target = quick.heightMotion.to;
        PumpReferenceUi(65);
        check(L"Expanding toggles animates rather than snaps the containing sheet", quick.heightMotion.Moving() && quick.height > foldedHeight && quick.height < target);
        check(L"DeX sheet expansion captured", shot(quick, L"dex-growing"));
        float beforeReverse = quick.height;
        quick.ProbeExpand();
        check(L"Sheet resize reversal begins at its current height", quick.heightMotion.value == beforeReverse);
        PumpReferenceUi(650);
        RECT returned{};
        GetWindowRect(quick.Handle(), &returned);
        check(L"Reversed sheet settles and retires the resize callback", std::abs(quick.height - foldedHeight) < 1 &&
              !FrameClock::Instance().Running(&quick.heightMotion) && returned.top == folded.top && returned.right == folded.right);
        quick.media = MediaCard::Sample();
        quick.player.Update(quick.Handle(), true, quick.media);
        quick.ResizeReference();
        PumpReferenceUi(450);
        check(L"Active media grows the sheet by one presented row", std::abs(quick.height - foldedHeight - 70) < 1);
        check(L"DeX media Quick captured", shot(quick, L"dex-media"));
        quick.HideNow();
        check(L"Hiding retires the containing-sheet resize", !FrameClock::Instance().Running(&quick.heightMotion));
    }

    static void CheckOutputConnection(Json& settings, auto& check, auto& shot, int& edge) {
        settings.Set("DockEdge", Json::Of(double(edge)));
        data::Save(L"settings.json", settings);
        style::Reload();
        class OfflineDetail : public DetailPanel { void Load() override {} };
        OfflineDetail connection;
        connection.page = edge % 2 ? L"wifi" : L"bluetooth";
        connection.radio.known = connection.radio.wifiOn = connection.radio.bluetoothOn = true;
        connection.Open();
        PumpReferenceUi(650);
        check(L"All desktop modes use the reference connection controls and density", connection.ReferenceConnection() &&
              std::abs(connection.surface.Scale() - GetDpiForWindow(connection.Handle()) / 96.f) < .01f);
        check(L"Other-mode connection captured", shot(connection, (L"normal-connection-" + std::to_wstring(edge)).c_str()));
        connection.HideNow();
        OfflineDetail output;
        output.media = MediaCard::Sample();
        output.outputs = {{L"fixture-speaker", L"스피커 (Pebble V3)", true}, {L"fixture-airpods", L"AirPods Pro 2", false}};
        output.volume = 38;
        output.OpenPage(L"sound");
        PumpReferenceUi(650);
        check(L"Other desktop modes use the inset output list and current-device volume", output.ReferenceOutput() && output.volumeRect.right > output.volumeRect.left);
        check(L"Other-mode output captured", shot(output, (L"normal-output-" + std::to_wstring(edge)).c_str()));
        output.HideNow();
    }

    static void CheckSelectedOutput(Json& settings, auto& check, auto& shot, auto& detail, auto& player, D2D1_RECT_F& mediaBefore) {
        check(L"DeX selected-output frame captured", shot(detail, L"dex-output"));
        detail.Wheel(-720);
        bool fixed = false;
        for (const auto& spot : detail.spots) {
            if (spot.id == DetailPanel::kMediaApp) fixed = spot.rect.top == mediaBefore.top && spot.rect.bottom == mediaBefore.bottom;
            if (spot.id >= DetailPanel::kOutputs) fixed = fixed && spot.rect.top >= 146;
        }
        check(L"Endpoint scrolling leaves the player fixed and clips row targets", detail.scroll > 0 && fixed && detail.volumeRect.right == 0);
        check(L"DeX scrolled-output frame captured", shot(detail, L"dex-output-scrolled"));
        detail.Pressed(DetailPanel::kAppVolumes);
        PumpReferenceUi(100);
        check(L"Reference output settings opens the existing per-app volume controls", detail.appsPage && !detail.ReferenceOutput());
        detail.Pressed(DetailPanel::kBack);
        check(L"Per-app volume Back returns to the reference output list", !detail.appsPage && detail.ReferenceOutput() && detail.Visible());
        detail.Pressed(DetailPanel::kBack);
        PumpReferenceUi(700);
        check(L"Output Back restores the same player and releases its lease", !detail.Visible() && player.Visible() && !player.outputOrigin->Active());
        settings.Set("Animations", Json::Of(false));
        data::Save(L"settings.json", settings);
        style::Reload();
        player.Pressed(MediaDrop::kOutput);
        check(L"Disabled motion presents the reference output at its source immediately", detail.Visible() && detail.FromActivity() && player.outputOrigin->Active() &&
              !detail.budded && detail.appear == 1 && detail.rise < 0);
        PumpReferenceUi(80);
        check(L"Disabled-motion output retires its initial delivery callback", !FrameClock::Instance().Running(&detail));
        detail.HideNow();
        check(L"Disabled-motion destination retirement restores the source", player.Visible() && !player.outputOrigin->Active());
        settings.Set("Animations", Json::Of(true));
        data::Save(L"settings.json", settings);
        style::Reload();
        player.Pressed(MediaDrop::kOutput);
        PumpReferenceUi(650);
        player.HideNow();
        detail.HideNow();
        check(L"Retired topbar source cannot be restored by a late destination close", !player.outputOrigin && !player.Visible() && !detail.Visible());
    }

    static void CheckRetiredFinder(Json& settings, auto& check, auto& shot, MONITORINFO& monitor) {
        {
            SearchPanel search;
            RECT source{monitor.rcMonitor.left + 720, monitor.rcMonitor.bottom - 42, monitor.rcMonitor.left + 840, monitor.rcMonitor.bottom};
            search.sourceBounds = [source] { return source; };
            search.OpenWith(L"");
            PumpReferenceUi(700);
            const float dpi = GetDpiForWindow(search.Handle()) / 96.f;
            RECT bounds{};
            GetWindowRect(search.Handle(), &bounds);
            check(L"DeX Finder uses the536x448 reference sheet", search.ReferenceSearch() && search.width == 536 && search.height == 448);
            check(L"Finder follows its own dock source rather than the monitor centre", std::abs((bounds.left + bounds.right - source.left - source.right) / dpi) < 2);
            CheckFinderSelection(check, shot, search);
        }
        settings.Set("DexDesktop", Json::Of(false));
        settings.Set("Animations", Json::Of(true));
        data::Save(L"settings.json", settings);
        style::Reload();
        {
            QuickPanel retired;
            retired.Open();
            PumpReferenceUi(650);
            check(L"Quick controls captured before idle retirement", shot(retired, L"quick-before-retirement"));
            retired.HideNow();
            PumpReferenceUi(4200);
            check(L"Idle hidden panel releases both drawing buffers", retired.surface.PixelWidth() == 0 && retired.surface.PixelHeight() == 0);
            retired.Open();
            PumpReferenceUi(650);
            check(L"Same-place reopening recreates the controls and drawing buffers", retired.Visible() && retired.surface.PixelWidth() > 0 && !retired.spots.empty());
            check(L"Quick controls captured after idle retirement", shot(retired, L"quick-after-retirement"));
            retired.HideNow();
        }
        for (int edge : {3, 1, 0, 2}) {
            CheckOutputConnection(settings, check, shot, edge);
        }
    }

    static void CheckAnchoredNotices(Json& settings, bool& passed, auto& check, const RECT& speaker, const RECT& bell, QuickPanel& quick,
        NoticePanel& notice) {
        RECT pixels = notice.panelScreen;
        MapWindowPoints(nullptr, notice.Handle(), reinterpret_cast<POINT*>(&pixels), 2);
        check(L"Anchored notifications captured over an isolated matte",
            companion_capture::Save(notice.Handle(),pixels,DataFolder()+L"\\reference-status-notices.png"));
        notice.HideNow();
        quick.FromStatusCapsule(speaker);
        quick.Open();
        FrameClock::Instance().Stop(&quick);
        quick.StepMotion(.18);
        quick.Close();
        quick.StepMotion(.03);
        quick.FromTop(0);
        quick.Open();
        FrameClock::Instance().Stop(&quick);
        check(L"An immediate lower-dock opening does not inherit the top capsule",
            quick.Visible() && !quick.statusActive && quick.topSide == 0);
        quick.HideNow();

        Json reduced = settings;
        reduced.Set("Animations", Json::Of(false));
        const bool reducedSaved = data::Save(L"settings.json", reduced);
        notice.FromStatusCapsule(bell);
        notice.Open();
        FrameClock::Instance().Stop(&notice);
        RECT reducedAt{};
        check(L"Reduced motion opens the complete pane and closes it immediately",
            reducedSaved && notice.VisibleFootprint(reducedAt) &&
            EqualRect(&reducedAt, &notice.panelScreen) && !notice.statusMotion.moving);
        notice.Close();
        check(L"No reduced-motion compact viewport remains after close", !notice.VisibleFootprint(reducedAt));
        passed = data::Save(L"settings.json", settings) && passed;
        style::Reload();
    }

    static void CheckQuickGrowth(auto& check, const RECT& speaker, QuickPanel& quick) {
        RECT compact{}, opening{};
        quick.VisibleFootprint(compact);
        check(L"Quick grows from the exact speaker capsule footprint",
              quick.statusActive && std::abs(compact.top - speaker.top) <= 1 &&
              std::abs(compact.bottom - speaker.bottom) <= 1 &&
              std::abs(compact.left - speaker.left) <= 1 && std::abs(compact.right - speaker.right) <= 1);
        quick.StepMotion(.06);
        quick.VisibleFootprint(opening);
        const RECT quickAt = quick.panelScreen;
        const POINT hiddenControl{quickAt.left + 4, quickAt.bottom - 4};
        check(L"The opening outline grows downward without an invisible input panel",
              opening.top >= compact.top && opening.top < quickAt.top &&
              opening.bottom > compact.bottom && opening.bottom < quickAt.bottom &&
              quick.statusMotion.Ink() < .05 && !quick.VisibleAt(hiddenControl));
        RECT openingCrop = opening;
        MapWindowPoints(nullptr, quick.Handle(), reinterpret_cast<POINT*>(&openingCrop), 2);
        check(L"The growing speaker pane reached composition over an owned matte",
            companion_capture::Save(quick.Handle(), openingCrop, DataFolder()+L"\\reference-status-opening.png"));
        const double incoming = quick.statusMotion.value;
        quick.Replace();
        RECT refit{};
        quick.VisibleFootprint(refit);
        check(L"Status refits preserve the exact in-flight viewport and spring phase",
              incoming > 0 && incoming < 1 && quick.statusMotion.value == incoming && EqualRect(&opening, &refit));
        quick.Close();
        quick.StepMotion(.02);
    }

    static bool SetReferenceVersion(Json& original, Json& settings, bool& passed, Json& checks, auto& check, Surface& background) {
        passed = RunReferenceShellChecks(checks) && passed;
        settings.Set("Animations", Json::Of(false));
        for (int version : {85, 90, 100}) {
            settings.Set("UIVersion", Json::Of(double(version)));
            data::Save(L"settings.json", settings);
            AppDrawer drawer;
            drawer.Open();
            check((L"Selected UI " + std::to_wstring(version) + L" respects its effective style gate").c_str(), drawer.reference == (style::Version() == 95));
            drawer.HideNow();
        }
        LauncherPanel::KeepOnDeactivate(false);
        background.Hide();
        check(L"Copied settings restored", data::Save(L"settings.json", original));
        style::Reload();
        Json report = Json::Object();
        report.Set("passed", Json::Of(passed));
        report.Set("checks", std::move(checks));
        report.Set("scope", Json::Of(std::wstring(L"Owned UI9.5 geometry, real intermediate/settled frames, reversal, editing/search targets, lifecycle and version gates; no global input or live data edits")));
        std::ofstream(std::filesystem::path(DataFolder()) / L"reference-motion.json", std::ios::binary) << report.Serialize();
        return passed;
    }

    static bool CheckReferenceShape(LauncherPanel& panel) {
        RECT bounds{};
        GetWindowRect(panel.Handle(), &bounds);
        HDC screen = probe_screen::Read();
        float scale = panel.surface.Scale();
        auto shape = panel.referenceShape;
        COLORREF color = GetPixel(screen, bounds.left + int((shape.left + shape.right) * .5f * scale),
                                  bounds.top + int((panel.originY + (shape.top + shape.bottom) * .5f) * scale));
        ReleaseDC(nullptr, screen);
        return color != CLR_INVALID && color != RGB(0x93, 0xBD, 0xC5);
    }

    static void SetDesktopFixture(Json& settings, auto& check, auto& shot, MONITORINFO& monitor) {
        settings.Set("DexDesktop", Json::Of(false));
        data::Save(L"settings.json", settings);
        style::Reload();
        settings.Set("Animations", Json::Of(true));
        settings.Set("DexDesktop", Json::Of(true));
        data::Save(L"settings.json", settings);
        style::Reload();
        {
            QuickPanel quick;
            quick.ProbeMedia();
            quick.FromTop(2);
            quick.Open();
            quick.board.Reset();
            CheckFoldedQuick(check, shot, monitor, quick);
        }
        {
            CheckWifiPage(check, shot);
        }
    }

    static void CheckDetailOutline(auto& check, auto& shot, auto& detail, RECT& source, const float& dpi) {
        // At .28 the spring can already overshoot. Check both the expanding
        // face and the overshoot, when the inner content is capped at full size.
        detail.bloom = .28;
        detail.ShowUnfoldFrame();
        const auto peak = detail.activityContentPose;
        check(L"Output content stays within its final bounds during overshoot",
              peak.top >= 0 && peak.bottom <= detail.height + .01f && peak.bottom > peak.top);
        detail.bloom = .21;
        detail.ShowUnfoldFrame();
        const auto outline = detail.unfold->Shape();
        const auto pose = detail.activityContentPose;
        check(L"Source outline and destination content share DeX density", outline.right - outline.left > detail.width * .95f && outline.bottom - outline.top > detail.height * .85f);
        BOOL insetInside = FALSE;
        if (auto cut = detail.unfold->Cut()) {
            const float scale = (pose.right - pose.left) / detail.width;
            cut->FillContainsPoint(D2D1::Point2F((pose.left + pose.right) / 2, pose.bottom - 20 * scale), nullptr, &insetInside);
        }
        Log("detail-pose", "outline " + std::to_string(outline.top) + ".." + std::to_string(outline.bottom) +
            ", pose " + std::to_string(pose.top) + ".." + std::to_string(pose.bottom) + ", inset " + std::to_string(insetInside));
        check(L"The complete rounded black card fits inside its intermediate outline", pose.bottom > pose.top && pose.bottom - pose.top < detail.height && insetInside);
        check(L"DeX output inset-card intermediate frame captured", shot(detail, L"dex-output-middle"));
        detail.Animate();
        PumpReferenceUi(700);
        RECT destination{};
        GetWindowRect(detail.Handle(), &destination);
        check(L"Output retains380DIP while keeping the chip centre and source top", std::abs((destination.right - destination.left) / dpi - 380) < 1 &&
              std::abs((destination.left + destination.right - source.left - source.right) / 2.f) < 1 && destination.top == source.top);
        check(L"DeX output has the reference glass plate and selected volume row", detail.ReferenceOutput() && detail.volumeRect.right > detail.volumeRect.left && detail.scroll == 0);
    }

    static void MakeOutputFixture(auto& detail) {
        detail.media = MediaCard::Sample();
        detail.volume = 38;
        detail.outputs = {{L"fixture-speaker", L"스피커 (Pebble V3)", true},
                          {L"fixture-airpods", L"AirPods Pro 2", false},
                          {L"fixture-buds", L"Galaxy Buds3 Pro", false},
                          {L"fixture-dac", L"USB DAC", false}};
        for (int i = 0; i < 9; ++i) {
            detail.outputs.push_back({L"fixture-display-" + std::to_wstring(i), L"디스플레이 " + std::to_wstring(i + 1), false});
        }
    }

    static void CheckDrawerOrigin(auto& check, auto& shot, auto& presented, AppDrawer& drawer) {
        drawer.StepMotion(.06);
        check(L"Apps grow from a smaller bottom-anchored outline", drawer.reference && drawer.referenceShape.top > 0 &&
              drawer.referenceShape.bottom == drawer.height && drawer.referenceShape.right - drawer.referenceShape.left < drawer.width);
        check(L"Apps intermediate captured", shot(drawer, L"apps-opening"));
        check(L"Intermediate apps actually reached composition", presented(drawer));
        HDC screen = probe_screen::Read();
        RECT initialBounds{};
        GetWindowRect(drawer.Handle(), &initialBounds);
        COLORREF outside = GetPixel(screen, (initialBounds.left + initialBounds.right) / 2, initialBounds.top + 20);
        ReleaseDC(nullptr, screen);
        check(L"Arriving icons remain clipped inside the growing plate", outside == RGB(0x93, 0xBD, 0xC5));
        drawer.Animate();
        PumpReferenceUi(650);
        drawer.Refit();  // it opened for the apps this PC has
        PumpReferenceUi(500);
        check(L"Apps fit two dense rows without an empty lower page", drawer.width == 656 && drawer.height == 300);
    }

    static void CheckQuickPixels(auto& check, QuickPanel& quick) {
        quick.StepMotion(.40);
        RECT quickPixels = quick.panelScreen;
        MapWindowPoints(nullptr, quick.Handle(), reinterpret_cast<POINT*>(&quickPixels), 2);
        check(L"Anchored quick settings captured over an isolated matte",
            companion_capture::Save(quick.Handle(),quickPixels,DataFolder()+L"\\reference-status-quick.png"));
        quick.Close();
        quick.StepMotion(.28);
        RECT gone{};
        check(L"Status panel retires its compact viewport rather than leaving a closing rectangle",
              !quick.VisibleFootprint(gone) && !IsWindowVisible(quick.Handle()));
    }

    static void PopulateDrawerApps(AppDrawer& drawer) {
        // The copied preferences have no real app catalog. Seed this geometry
        // probe with inert fixtures instead of counting the user's installed apps.
        drawer.tiles.clear();
        for(int n=1;n<=16;++n)
            drawer.tiles.push_back({L"fixture-app-"+std::to_wstring(n),L"Fixture "+std::to_wstring(n)});
        drawer.Refilter();
        drawer.Render();
    }

    static void CheckQuickArrival(auto& check, auto& shot, QuickPanel& quick) {
        quick.StepMotion(.08);
        auto opening = quick.referenceShape;
        float beforeRefresh = quick.referencePhase.value;
        quick.Replace();
        check(L"Asynchronous layout refresh preserves the in-flight pose", quick.referencePhase.value == beforeRefresh &&
              quick.referenceShape.left == opening.left && quick.referenceShape.bottom == opening.bottom);
        check(L"Quick outline leads contents at a real intermediate frame", quick.reference && quick.referencePhase.value > 0 &&
              quick.referencePhase.value < 1 && opening.bottom - opening.top < quick.height && opening.left > 0 && opening.top == 0);
        check(L"Intermediate Quick frame captured", shot(quick, L"quick-opening"));
    }

    static void SetUiFixture(Json& settings) {
        settings.Set("UIVersion", Json::Of(95.0));
        settings.Set("UITheme", Json::Of(1.0));
        settings.Set("Animations", Json::Of(true));
        settings.Set("FluidMotion", Json::Of(0.0));
        settings.Set("FluidMotionSpeed", Json::Of(100.0));
        settings.Set("LightEffects", Json::Of(false));
        settings.Set("DexDesktop", Json::Of(false));
        settings.Set("PanelsUseDockColor", Json::Of(false));
    }

    static void ResolveReferenceMonitor(MONITORINFO& monitor, Surface& background) {
        background.Place(monitor.rcMonitor.left, monitor.rcMonitor.top,
                         monitor.rcMonitor.right - monitor.rcMonitor.left, monitor.rcMonitor.bottom - monitor.rcMonitor.top);
        background.Draw([&](ID2D1DeviceContext* context) {
            context->Clear(D2D1::ColorF(0x93BDC5));
        });
        background.Show();
        PumpReferenceUi(120, false);
    }

    static void CheckBellOrigin(auto& check, const RECT& bell, NoticePanel& notice) {
        RECT bellOrigin{}, bellRest{};
        notice.VisibleFootprint(bellOrigin);
        notice.StepMotion(.40);
        notice.VisibleFootprint(bellRest);
        check(L"Notifications begin at their own bell and settle to their normal panel size",
            notice.statusActive && std::abs(bellOrigin.top - bell.top) <= 1 && std::abs(bellOrigin.bottom - bell.bottom) <= 1 &&
            std::abs(bellOrigin.left - bell.left) <= 1 &&
            std::abs(bellOrigin.right - bell.right) <= 1 && EqualRect(&bellRest, &notice.panelScreen) && !notice.statusMotion.moving);
    }

    static void CheckPlayerMonitor(MONITORINFO& monitor, auto& player) {
        player.anchorCenter = monitor.rcMonitor.left + (monitor.rcMonitor.right - monitor.rcMonitor.left) * .73f;
        player.anchorRight = player.anchorCenter + 50;
        player.FromTop(3);
        player.Play(MediaCard::Sample());
        PumpReferenceUi(650);
    }

    static void FindSettingsSpot(auto& check, auto& detail, D2D1_RECT_F& mediaBefore) {
        bool settingsKey = false;
        for (const auto& spot : detail.spots) {
            if (spot.id == DetailPanel::kMediaApp) mediaBefore = spot.rect;
            settingsKey |= spot.id == DetailPanel::kAppVolumes;
        }
        check(L"DeX output back, settings and fixed player remain reachable", settingsKey && mediaBefore.right > mediaBefore.left);
    }

    static void CheckTopOutput(auto& check, auto& shot, auto& detail, auto& player) {
        player.openOutput = [&](const Bud& origin) { detail.OpenOutput(origin); };
        player.Pressed(MediaDrop::kOutput);
        check(L"Topbar output starts a real source-sheet transition", detail.FromActivity() && detail.budded && player.outputOrigin && player.outputOrigin->Active());
        PumpReferenceUi(90);
        check(L"DeX output opening captured", shot(detail, L"dex-output-opening"));
    }

public:

private:
    static void CheckStatusMotion(Json& settings, bool& passed, auto& check, MONITORINFO& monitor) {
        const LONG mid=monitor.rcMonitor.left+(monitor.rcMonitor.right-monitor.rcMonitor.left)*2/3;
        const LONG y=monitor.rcMonitor.top+8;
        const RECT bell{mid,y,mid+34,y+34}, speaker{mid+36,y,mid+70,y+34};
        QuickPanel quick;
        quick.ProbeMedia();
        quick.FromStatusCapsule(speaker);
        quick.Open();
        FrameClock::Instance().Stop(&quick);
        CheckQuickGrowth(check, speaker, quick);
        const double reverseAt = quick.statusMotion.value, speed = quick.statusMotion.velocity;
        const double ink = quick.statusMotion.Ink();
        quick.FromStatusCapsule(speaker);
        quick.Open();
        FrameClock::Instance().Stop(&quick);
        check(L"Status panel reverses from its actual viewport, velocity, and ink",
              quick.statusMotion.value == reverseAt && quick.statusMotion.velocity == speed &&
              quick.statusMotion.Ink() == ink && quick.statusMotion.goal == 1);
        CheckQuickPixels(check, quick);
        NoticePanel notice;
        notice.ProbeSample(false);
        notice.FromStatusCapsule(bell);
        notice.Open();
        FrameClock::Instance().Stop(&notice);
        CheckBellOrigin(check, bell, notice);
        CheckAnchoredNotices(settings, passed, check, speaker, bell, quick, notice);
    }

    static bool ExerciseDesktopPlayers(Json& original, Json& settings, bool& passed, Json& checks, auto& check, auto& shot,
        MONITORINFO& monitor, Surface& background, auto& presented) {
        // The dense reference app list is DeX only since A1A9 (other modes keep the original list).
        settings.Set("DexDesktop", Json::Of(true));
        data::Save(L"settings.json", settings);
        style::Reload();
        {
            AppDrawer drawer;
            drawer.Open();
            PopulateDrawerApps(drawer);
            FrameClock::Instance().Stop(&drawer);
            CheckDrawerOrigin(check, shot, presented, drawer);
            CheckWideGrid(settings, check, shot, drawer);
        }
        SetDesktopFixture(settings, check, shot, monitor);
        {
            class OfflineOutput : public DetailPanel { void Load() override {} };
            OfflineOutput detail;
            MakeOutputFixture(detail);
            MediaDrop player;
            CheckPlayerMonitor(monitor, player);
            RECT source{};
            GetWindowRect(player.Handle(), &source);
            const float dpi = GetDpiForWindow(player.Handle()) / 96.f;
            check(L"DeX player is centred beneath its actual chip", std::abs((source.left + source.right) / 2.f - player.anchorCenter) < 1 &&
                  std::abs((source.top - monitor.rcMonitor.top) / dpi - 34) < 1);
            CheckTopOutput(check, shot, detail, player);
            FrameClock::Instance().Stop(&detail);
            CheckDetailOutline(check, shot, detail, source, dpi);
            D2D1_RECT_F mediaBefore{};
            FindSettingsSpot(check, detail, mediaBefore);
            CheckSelectedOutput(settings, check, shot, detail, player, mediaBefore);
        }
        CheckRetiredFinder(settings, check, shot, monitor);
        return SetReferenceVersion(original, settings, passed, checks, check, background);
    }

    static void CheckIntermediateQuick(auto& check, auto& shot, auto& presented) {
        QuickPanel quick;
        quick.ProbeMedia();
        quick.FromTop(2);
        quick.Open();
        FrameClock::Instance().Stop(&quick);
        CheckQuickArrival(check, shot, quick);
        check(L"Intermediate Quick actually reached composition", presented(quick));
        RECT quickBounds{};
        GetWindowRect(quick.Handle(), &quickBounds);
        CheckQuickLayout(check, shot, quick, quickBounds);
    }

public:

    static bool Run() {
        if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
        Json original;
        data::Load(L"settings.json", original);
        Json settings = original;
        SetUiFixture(settings);
        bool passed = data::Save(L"settings.json", settings);
        style::Reload();
        Json checks = Json::Array();
        auto check = [&](const wchar_t* name, bool ok) {
            Json row = Json::Object();
            row.Set("name", Json::Of(std::wstring(name)));
            row.Set("passed", Json::Of(ok));
            checks.Push(std::move(row));
            passed = passed && ok;
        };
        auto shot = [&](LauncherPanel& panel, const wchar_t* name) {
            // Composition commits through its dispatcher. Dispatch without advancing the intentionally frozen pose.
            PumpReferenceUi(120, false);
            DwmFlush();
            return SaveProbeWindow(panel.Handle(), DataFolder() + L"\\reference95-" + name + L".png");
        };
        LauncherPanel::KeepOnDeactivate(true);
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &monitor);
        Surface background(L"One TaskBar reference95 owned background", false, false);
        ResolveReferenceMonitor(monitor, background);
        auto presented = [&](LauncherPanel& panel) {
            return CheckReferenceShape(panel);
        };
        {
            CheckStatusMotion(settings, passed, check, monitor);
        }
        {
            CheckIntermediateQuick(check, shot, presented);
        }
        return ExerciseDesktopPlayers(original, settings, passed, checks, check, shot, monitor, background, presented);
    }
};

bool LauncherPanel::CheckReferenceMotion() { return ReferenceUiChecks::Run(); }
}  // namespace otb
