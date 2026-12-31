#include "launcher/SearchPanel.h"
#include "gfx/Colours.h"
#include "search/RecentApps.h"
#include "ui/FluidLook.h"
#include "ui/QuickLook.h"
#include "ui/Style.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <thread>

#include "activity/OrielActivities.h"
#include "core/Background.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "launcher/AppMenu.h"
#include "search/SearchText.h"
#include "shell/AppWindows.h"
#include "system/GoogleTasks.h"
#include "shell/Icons.h"
#include "shell/IconLoader.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "shell/AdminSupport.h"
#include "ui/GlassMenu.h"
#include "ui/TouchInput.h"
#include "ui/Material.h"
#include "core/RustFeatures.h"
#include "ui/Loc.h"

namespace otb {

using draw::Label;
using draw::TextHeight;
using draw::TextWidth;

namespace {

// DIPs, from the C# SearchWindow: root margin 24 20 24 16, header 36 (4 in, 12 below), the field 44 high with 10 above,
// max(220, min(620, width - 76)) wide; cards min(1000, width - 84) wide, the card face radius 28, padding 16, 12 apart,
// the title 17 semibold with 16 below.
constexpr float kLeft = 24, kTop = 20, kBottom = 16, kHeader = 36, kHeaderGap = 12, kFieldHeight = 44, kFieldGap = 10;
constexpr float kCardRadius = 28, kCardPadding = 16, kCardGap = 12, kTitleSize = 17, kTitleGap = 16;
constexpr UINT_PTR kBlinkTimer = 77, kFileTimer = 78, kMoneyTimer = 79;
constexpr UINT kFilesMessage = WM_APP + 61;
constexpr int kAnswerId = 9500;
constexpr int kAppIds = 2000, kSettingIds = 3000, kRecentIds = 4000, kRecentRemoveIds = 5000, kWebId = 6000, kFileIds = 7000, kPictureIds = 8000, kWindowIds = 9000, kTryIds = 10000;

struct FileResult {
    unsigned generation;
    std::vector<FoundFile> files;
};

}  // namespace

SearchPanel::SearchPanel() : LauncherPanel(L"One TaskBar · search", 32), field(120) {
    field.changed = [this] {
        Rebuild();
        Render();
        ResizeToResults();
    };
    field.redraw = [this] {
        if (surface.Visible()) Render();
    };
}

SearchPanel::~SearchPanel() {
    FrameClock::Instance().Stop(&offset);
    FrameClock::Instance().Stop(&heightMotion);
    if (fileCancel) *fileCancel = true;
}

void SearchPanel::Leaving() {
    openedFrom = nullptr;
    FrameClock::Instance().Stop(&heightMotion);
    field.Focus(surface.Handle(), false);
    KillTimer(surface.Handle(), kBlinkTimer);
    KillTimer(surface.Handle(), kFileTimer);
    KillTimer(surface.Handle(), kMoneyTimer);
    FrameClock::Instance().Stop(&offset);
    if (fileCancel) {
        *fileCancel = true;
    }
    ++fileGeneration;
}

void SearchPanel::PaintBorrowedStatusInk(ID2D1DeviceContext* c,const D2D1_RECT_F& box,float compact,float alpha)const{
    if(paintFinder){const float x=(box.left+box.right-compact)*.5f;paintFinder(c,{x,box.top,x+compact,box.top+compact},alpha);}
}
void SearchPanel::OpenFromUpperFinder(const RECT& source){
    if(IsRectEmpty(&source))return;
    if(Visible()){Close();return;}
    companionSlot=source;FromStatusCapsule(source);Open();
}
void SearchPanel::CompanionResumed(){
    // A click on the closing seam reverses LauncherPanel directly, without reloading the catalog.
    if(!field.Focused()){field.Focus(surface.Handle(),true);SetTimer(surface.Handle(),kBlinkTimer,TextField::BlinkMilliseconds(),nullptr);}
}
void SearchPanel::OpenWith(const std::wstring& text, LauncherPanel* from) {
    if (Visible()) {
        field.SetText(text);
        return;
    }
    companionSlot = style::companionBar && companionBounds ? companionBounds() : RECT{};
    if (FromCompanionHome()) {
        // Opening from Start/Apps is a handoff to the top seam, not a replacement at the bottom.
        openedFrom = nullptr;
        if (from) from->HideNow();
        FromTop(3);
        Open();
    } else if (from) {
        openedFrom = from;
        OpenReplacing(*from);
    } else {
        openedFrom = nullptr;
        Open();
    }
    if (!text.empty()) field.SetText(text);
}

bool SearchPanel::Back() {
    if (field.Shown().empty() && openedFrom) {
        LauncherPanel* target = openedFrom;
        openedFrom = nullptr;
        target->OpenReplacing(*this);
        return true;
    }
    return false;
}

void SearchPanel::AppsChanged() {
    if (!surface.Visible()) return;
    catalog = LoadCatalog();
    recent::Prepare(catalog, ListAppWindows());
    Rebuild();
    Render();
    ResizeToResults();
}

void SearchPanel::Load() {
    if (opened) opened();
    catalog = LoadCatalog();
    recent::Prepare(catalog, ListAppWindows());
    open = ListAppWindows(true);  // the other desktops' too
    field.Clear();
    FrameClock::Instance().Stop(&heightMotion);
    shownHeight = 0;
    selected = -1;
    scroll = scrollTarget = 0;
    offset = Tween{};
    offset.value = 0;
    field.Focus(surface.Handle(), true);
    SetTimer(surface.Handle(), kBlinkTimer, TextField::BlinkMilliseconds(), nullptr);
    Rebuild();
}

namespace {
std::wstring ProgramStem(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    const std::wstring file = slash == std::wstring::npos ? path : path.substr(slash + 1);
    return file.substr(0, file.find_last_of(L'.'));
}
}  // namespace

void SearchPanel::Rebuild() {
    icon_loader::Forget(surface.Handle());
    layoutDirty = true;
    std::wstring now = field.Shown();
    size_t first = now.find_first_not_of(L" \t"), last = now.find_last_not_of(L" \t");
    std::wstring trimmed = first == std::wstring::npos ? L"" : now.substr(first, last - first + 1);
    bool changed = trimmed != query;
    query = trimmed;
    command = search::ParseCommand(query);
    if ((command.type == search::Command::Money || command.type == search::Command::Heavy || command.type == search::Command::Ping) && command.unit) SetTimer(surface.Handle(), kMoneyTimer, 150, nullptr);
    else KillTimer(surface.Handle(), kMoneyTimer);
    qr.assign(command.type == search::Command::Qr ? 64 * 64 : 0, 0);
    qrSide = qr.empty() ? 0 : otb_qr_make(command.copy.data(), command.copy.size(), qr.data(), qr.size());
    selected = -1;
    settings.clear();
    windows.clear();
    if (query.empty()) {
        apps = RecommendApps(catalog, 12);
        const auto& all = SearchSettings();
        for (size_t i = 0; i < all.size() && i < 6; ++i) settings.push_back(&all[i]);
    } else {
        apps = MatchApps(catalog, query);
        for (const auto& window : open)
            if (windows.size() < 6 && searchtext::Matches(window.title + L" " + ProgramStem(window.executable), query)) windows.push_back(window);
        for (const auto& setting : SearchSettings())
            if (searchtext::Matches(setting.name + L" " + setting.keywords, query)) settings.push_back(&setting);
        // "구글 드라이브" is an app here before it is a question for a site.
        if (command.type == search::Command::Web && !apps.empty()) command = {};
    }
    if (changed) {
        // Files are looked for 260 ms after the question stops changing, on a worker thread.
        files.clear();
        filesReady = filesFailed = false;
        if (fileCancel) *fileCancel = true;
        ++fileGeneration;
        KillTimer(surface.Handle(), kFileTimer);
        // A complete calculator/timer command has exactly two results (answer, web); it
        // must not kick off an unrelated disk search or jump when stale results arrive.
        if (!query.empty() && !(FromCompanionHome() && command.type != search::Command::None)) SetTimer(surface.Handle(), kFileTimer, 260, nullptr);
        scroll = scrollTarget = 0;
        offset = Tween{};
        offset.value = 0;
    }
}

void SearchPanel::StartFileSearch() {
    KillTimer(surface.Handle(), kFileTimer);
    if (query.empty() || (FromCompanionHome() && command.type != search::Command::None)) return;
    fileCancel = std::make_shared<std::atomic<bool>>(false);
    auto cancel = fileCancel;
    unsigned generation = fileGeneration;
    HWND target = surface.Handle();
    std::wstring text = query;
    background::Run("SearchPanel.StartFileSearch", [cancel, generation, target, text] {
        auto* result = new FileResult{generation, FindFiles(text, *cancel)};
        if (*cancel || !PostMessageW(target, kFilesMessage, 0, reinterpret_cast<LPARAM>(result))) delete result;
    });
}

void SearchPanel::LayoutCardRows(float& width, const float& padding, const float& titleGap, float& titleHeight,
    auto& card) {
    // Recent searches: chips 34 high (radius 17), the question at 13 pt and a small remove key.
    card(L"최근 검색", [&](float top) {
        if (!history.Items().empty()) {
            // "모두 삭제" at the right of the title (Paint.Action: 13 pt, 8 and 2 padding).
            float action = TextWidth(L"모두 삭제", 13, DWRITE_FONT_WEIGHT_NORMAL) + 16 + 1.3f;
            float head = top - titleGap - titleHeight;
            items.push_back(Item{kClearRecent, kClearHistory, D2D1::RectF(width - padding - action, head, width - padding, head + 22), L"모두 삭제"});
        }
        if (history.Items().empty()) {
            items.push_back(Item{kText, 0, D2D1::RectF(padding, top, width - padding, top + 18), L"검색 결과를 열면 여기에 최근 검색이 표시됩니다",
                                 L"muted12"});
            return top + 18;
        }
        float x = padding, rowTop = top;
        for (size_t i = 0; i < history.Items().size(); ++i) {
            const auto& text = history.Items()[i];
            float label = std::min(260.f, TextWidth(text, 13, DWRITE_FONT_WEIGHT_NORMAL) + 16);
            float chip = label + 24 + 5;
            if (x + chip > width - padding && x > padding) {
                x = padding;
                rowTop += 42;
            }
            items.push_back(Item{kRecent, kRecentIds + int(i), D2D1::RectF(x, rowTop, x + chip, rowTop + 34), text, L"", int(i)});
            items.push_back(Item{kRecentRemove, kRecentRemoveIds + int(i), D2D1::RectF(x + label, rowTop + 5, x + label + 24, rowTop + 29), L"", L"", int(i)});
            navigation.push_back(kRecentIds + int(i));
            x += chip + 8;
        }
        return rowTop + 34 + 8;
    });
    // What the search answers by itself, to press or to copy the wording of.
    card(L"바로 답하는 질문", [&](float top) {
        constexpr float kRow = 34;
        float x = padding, rowTop = top;
        int index = 0;
        for (std::wstring text; !(text = search::Example(size_t(index))).empty();) {
            const float chip = std::max(48.f, TextWidth(text, 13, DWRITE_FONT_WEIGHT_NORMAL) + 26);
            if (x + chip > width - padding && x > padding) {
                x = padding;
                rowTop += kRow + 8;
            }
            items.push_back(Item{kTry, kTryIds + index, D2D1::RectF(x, rowTop, x + chip, rowTop + kRow), text});
            navigation.push_back(kTryIds + index++);
            x += chip + 8;
        }
        return rowTop + kRow;
    });
}

static std::wstring FileFacts(const FoundFile& file) {
    return rust::Take(otb_file_words(file.facts, file.path.data(), file.path.size(), rust::Lang()));
}

float SearchPanel::PlaceCardLabels(float& width, const float& padding, auto& ordinary, float& top) {
    if (!filesReady) {
        items.push_back(Item{kText, 0, D2D1::RectF(padding, top, width - padding, top + 18),
                             filesFailed ? L"파일 검색을 사용할 수 없습니다. 앱과 설정은 계속 검색할 수 있습니다" : L"파일과 사진을 찾고 있습니다…",
                             L"muted12"});
        return top + 18;
    }
    if (files.empty()) {
        items.push_back(Item{kText, 0, D2D1::RectF(padding, top, width - padding, top + 18), L"일치하는 파일이 없습니다", L"muted13"});
        return top + 18;
    }
    float rowTop = top;
    for (int i : ordinary) {
        items.push_back(Item{kFile, kFileIds + i, D2D1::RectF(padding, rowTop + 2, width - padding, rowTop + 2 + 52), files[i].name,
                             FileFacts(files[i]), i});
        navigation.push_back(kFileIds + i);
        rowTop += 56;
        items.push_back(Item{kSeparator, 0, D2D1::RectF(padding, rowTop, width - padding, rowTop + .5f)});
        rowTop += .5f;
    }
    return rowTop;
}

void SearchPanel::PlaceCardPictures(float& width, const float& padding, auto& card) {
    std::vector<int> ordinary, pictures;
    for (size_t i = 0; i < files.size(); ++i) {
        if (files[i].picture && pictures.size() < 8) pictures.push_back(int(i));
        else ordinary.push_back(int(i));
    }
    // "내 파일": rows with a 31 icon in a 40 column, the name at 14 pt and the folder at 10, hairlines between.
    bool filesCard = !(ordinary.empty() && !pictures.empty() && filesReady);
    if (filesCard && (!FromCompanionHome() || command.type == search::Command::None))
        card(L"내 파일", [&](float top) {
            return PlaceCardLabels(width, padding, ordinary, top);
        });
    if (!pictures.empty() && !(FromCompanionHome() && command.type != search::Command::None))
        card(L"사진", [&](float top) {
            float x = padding, rowTop = top + 8;
            for (int i : pictures) {
                if (x + 126 > width - padding && x > padding) {
                    x = padding;
                    rowTop += 98 + 5 + 18 + 8;
                }
                items.push_back(Item{kPicture, kPictureIds + i, D2D1::RectF(x, rowTop, x + 126, rowTop + 98 + 5 + 16), files[i].name, files[i].path, i});
                navigation.push_back(kPictureIds + i);
                x += 136;
            }
            return rowTop + 98 + 5 + 16;
        });
    // The web: one row (padding 15 11) with the search glyph and the question at 14 pt.
    card(L"웹", [&](float top) {
        bool site = LooksLikeSite(query);
        items.push_back(Item{kWeb, kWebId, D2D1::RectF(padding, top, width - padding, top + 41), site ? query + L" 열기" : L"웹에서 " + query + L" 검색"});
        navigation.push_back(kWebId);
        return top + 41;
    });
}

void SearchPanel::FitCardColumns(float& width, const bool& reference, const float& padding, const float& titleGap,
    const float& rowHeight, float& inner, float& y, float& titleHeight, auto& card) {
    // Apps: 88 x 96 cells in 3 padding and 2 margin, a 44 icon and the name at 12 pt.
    if (!apps.empty() && (!FromCompanionHome() || command.type == search::Command::None))
        card(query.empty() ? L"추천 앱" : L"검색된 앱", [&](float top) {
            const int across = reference ? std::clamp(int(inner / 68), 1, 7) : std::max(1, int(inner / 98));
            const float pitch = reference ? inner / across : 98.f;
            const size_t count = apps.size();
            for (size_t i = 0; i < count; ++i) {
                float x = padding + (i % across) * pitch + 2, cy = top + (i / across) * rowHeight + 2;
                items.push_back(Item{kApp, kAppIds + int(i), D2D1::RectF(x, cy, x + pitch - 4, cy + rowHeight - 4), apps[i]->name, L"", int(i)});
                navigation.push_back(kAppIds + int(i));
            }
            return top + ((count + across - 1) / across) * rowHeight;
        });
    if (!windows.empty())
        card(L"열린 창", [&](float top) {
            for (size_t i = 0; i < windows.size(); ++i) {
                items.push_back(Item{kWindow, kWindowIds + int(i), D2D1::RectF(padding, top, width - padding, top + 52), windows[i].title,
                                     ProgramStem(windows[i].executable), int(i)});
                navigation.push_back(kWindowIds + int(i));
                top += 56;
            }
            return top - 4;
        });
    if (query.empty()) {
        LayoutCardRows(width, padding, titleGap, titleHeight, card);
    }
    // Settings: chips with an 18 glyph, 7, the name at 13 pt; padding 13 9, 8 and 7 apart.
    if (!settings.empty() && !(reference && query.empty()) && !(FromCompanionHome() && command.type != search::Command::None))
        card(query.empty() ? L"주제별 설정" : L"설정 및 제어판", [&](float top) {
            float x = padding, rowTop = top;
            for (size_t i = 0; i < settings.size(); ++i) {
                float chip = std::min(width - 2 * padding, 13 + 18 + 7 + TextWidth(settings[i]->name, 13, DWRITE_FONT_WEIGHT_NORMAL) + 16);
                if (x + chip > width - padding && x > padding) {
                    x = padding;
                    rowTop += 36 + 7;
                }
                items.push_back(Item{kSetting, kSettingIds + int(i), D2D1::RectF(x, rowTop, x + chip, rowTop + 36), settings[i]->name, L"", int(i)});
                navigation.push_back(kSettingIds + int(i));
                x += chip + 8;
            }
            return rowTop + 36 + 7;
        });
    if (!query.empty()) {
        PlaceCardPictures(width, padding, card);
    }
    contentHeight = y;
}

void SearchPanel::LayoutCards(float width) {
    if (!layoutDirty && layoutWidth == width) {
        return;
    }
    layoutDirty = false;
    layoutWidth = width;
    const bool reference = ReferenceSearch();
    const float padding = reference ? 12.f : kCardPadding;
    const float titleSize = reference ? 13.f : kTitleSize;
    const float titleGap = reference ? 10.f : kTitleGap;
    const float rowHeight = reference ? 86.f : 106.f;
    items.clear();
    navigation.clear();
    float y = 0, inner = width - padding * 2;
    float titleHeight = std::max(22.f, TextHeight(L"가", titleSize, DWRITE_FONT_WEIGHT_SEMI_BOLD, 400, 60));
    auto card = [&](const std::wstring& title, const std::function<float(float top)>& body) {
        float top = y;
        items.push_back(Item{kTitle, 0, D2D1::RectF(padding, top + padding, width - padding, top + padding + titleHeight), title});
        float bodyTop = top + padding + titleHeight + titleGap;
        float bodyBottom = body(bodyTop);
        float bottom = bodyBottom + padding;
        items.insert(items.begin(), Item{kCard, 0, D2D1::RectF(0, top, width, bottom)});
        y = bottom + kCardGap;
    };
    // Oriel's answers: a sum, a timer or a focus session, first (Enter takes it).
    if (command.type != search::Command::None)
        card(AnswerTitle(), [&](float top) {
            items.push_back(Item{kAnswer, kAnswerId, D2D1::RectF(padding, top, width - padding, top + (qrSide ? 200 : 56)), command.answer, AnswerHint()});
            navigation.push_back(kAnswerId);
            return top + (qrSide ? 200 : 56);
        });
    FitCardColumns(width, reference, padding, titleGap, rowHeight, inner, y, titleHeight, card);
}

void SearchPanel::DrawCloseAction(ID2D1DeviceContext*& context, const D2D1_COLOR_F& ink, float& right) {
    // Header: "검색" (19 semibold), the "앱 화면" pill 62 from the right, a 40 close key.
    float headerLeft = kLeft + 4, headerRight = right - 4;
    Label(context, L"검색", 19, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(headerLeft, kTop, headerRight, kTop + kHeader), ink, false);
    D2D1_RECT_F close = D2D1::RectF(headerRight - 40, kTop, headerRight, kTop + kHeader);
    Press(context, kClose, close, [&] {
        // Paint.Button's own face: #1CFFFFFF, corners 18.
        Com<ID2D1SolidColorBrush> face;
        context->CreateSolidColorBrush(material::Wash(0x1C / 255.f), face.Put());
        context->FillRoundedRectangle(D2D1::RoundedRect(close, 18, 18), face.Get());
        glyphs::Draw(context, "close", ink, D2D1::Point2F(close.left + 20, kTop + kHeader / 2), 19);
    }, 18);
    std::wstring back = L"앱 화면";
    float pill = TextWidth(back, 13, DWRITE_FONT_WEIGHT_NORMAL) + 24;
    D2D1_RECT_F screen = D2D1::RectF(headerRight - 62 - pill, kTop, headerRight - 62, kTop + kHeader);
    Press(context, kAppScreen, screen, [&] {
        material::Card(context, screen, kHeader / 2);
        Label(context, back, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, screen, ink, false);
    }, kHeader / 2);
}

void SearchPanel::DrawThumbnailMark(ID2D1DeviceContext*& context, const D2D1_COLOR_F& ink, auto& item, D2D1_RECT_F& bounds,
    bool& chosen, bool& over, const bool& lightRef) {
    D2D1_RECT_F thumb = D2D1::RectF(bounds.left, bounds.top, bounds.left + 126, bounds.top + 98);
    if (auto* picture = Icons::Thumbnail(context, item.detail, 220, surface.Handle())) {
        draw::Cover(context, picture, thumb, 15);
    } else {
        Com<ID2D1SolidColorBrush> blank;
        context->CreateSolidColorBrush(material::Wash(0x24 / 255.f), blank.Put());
        context->FillRoundedRectangle(D2D1::RoundedRect(thumb, 15, 15), blank.Get());
    }
    if (chosen || over) {
        Com<ID2D1SolidColorBrush> mark;
        context->CreateSolidColorBrush(chosen ? (lightRef ? D2D1::ColorF(colour::kBlue, .92f) : D2D1::ColorF(colour::kFieldFocus, .95f))
                                              : (lightRef ? D2D1::ColorF(colour::kBarDarkInk, .30f) : D2D1::ColorF(colour::kWhite, .45f)),
                                       mark.Put());
        if (mark) context->DrawRoundedRectangle(D2D1::RoundedRect(draw::Inset(thumb, 1.f, 1.f), 14, 14), mark.Get(), chosen ? 2.f : 1.2f);
    }
    Label(context, item.text, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(bounds.left, thumb.bottom + 5, bounds.left + 126, thumb.bottom + 21),
          ink, false);
}

void SearchPanel::DrawResultMark(ID2D1DeviceContext*& context, D2D1_RECT_F& bounds, bool& chosen, bool& over,
    const bool& lightRef, float& radius) {
    if (!chosen && !over) return;
    Com<ID2D1SolidColorBrush> mark;
    if (chosen) {
        context->CreateSolidColorBrush(lightRef ? D2D1::ColorF(colour::kBlue, .18f) : D2D1::ColorF(colour::kMarkBlue, .24f), mark.Put());
        if (mark) {
            context->FillRoundedRectangle(D2D1::RoundedRect(bounds, radius, radius), mark.Get());
            mark->SetColor(lightRef ? D2D1::ColorF(colour::kBlue, .92f) : D2D1::ColorF(colour::kFieldFocus, .95f));
            context->DrawRoundedRectangle(D2D1::RoundedRect(draw::Inset(bounds, 1.f, 1.f), std::max(1.f, radius - 1.f), std::max(1.f, radius - 1.f)), mark.Get(), 2.f);
        }
    } else {
        context->CreateSolidColorBrush(lightRef ? D2D1::ColorF(colour::kBarDarkInk, .08f) : D2D1::ColorF(colour::kWhite, .11f), mark.Put());
        if (mark) context->FillRoundedRectangle(D2D1::RoundedRect(bounds, radius, radius), mark.Get());
    }
}

void SearchPanel::DrawSearchField(ID2D1DeviceContext*& context, const bool& reference, const D2D1_COLOR_F& ink,
    D2D1_COLOR_F& soft, const float& fieldHeight, float& fieldTop, D2D1_RECT_F& box, auto& brush) {
    if (style::Fluid()) {
        brush->SetColor(fluid_look::Card());
        D2D1_RECT_F shown = !FromCompanionHome() && !MorphedFromSheet() && Arrived() < .5 ? fluid_look::Typing(box, Arrived()) : box;
        float round = std::min(22.f, (shown.right - shown.left) / 2);
        context->FillRoundedRectangle(D2D1::RoundedRect(shown, round, round), brush.Get());
        fluid_look::Rim(context, shown, round, 1.6f, .08f, field.Focused() ? 1.f : .6f);
    } else {
        context->FillRoundedRectangle(D2D1::RoundedRect(box, 22, 22), brush.Get());
        brush->SetColor(field.Focused() ? D2D1::ColorF(colour::kFieldFocus) : D2D1::ColorF(colour::kFieldEdge, 0x50 / 255.f));
        context->DrawRoundedRectangle(D2D1::RoundedRect(draw::Inset(box, .5f, .5f), 21.5f, 21.5f), brush.Get(), 1);
    }
    // While the field widens out of its upright capsule, its words come out with it.
    bool growing = !FromCompanionHome() && !MorphedFromSheet() && style::FluidMotion() && Arrived() < .5;
    if (growing) context->PushAxisAlignedClip(D2D1::RectF(box.left + 4, box.top, std::max(box.left + 4, fluid_look::Typing(box, Arrived()).right - 12), box.bottom), D2D1_ANTIALIAS_MODE_ALIASED);
    if (!reference) {
        glyphs::Draw(context, "search", ink, D2D1::Point2F(box.left + 14 + 13, fieldTop + fieldHeight / 2), 18);
    }
    bool typed = !field.Shown().empty();
    field.Draw(context, D2D1::RectF(box.left + (reference ? 16.f : 46.f), fieldTop, box.right - 10 - 30, fieldTop + fieldHeight), 14, ink,
               reference ? L"무엇을 찾고 있나요?" : L"앱, 설정 및 파일 검색", soft);
    if (growing) context->PopAxisAlignedClip();
    Spot(kField, box);
    if (typed) {
        D2D1_RECT_F clear = D2D1::RectF(box.right - 10 - 28, fieldTop + 9, box.right - 10 - 2, fieldTop + 35);
        Press(context, kField + 1, clear, [&] {
            glyphs::Draw(context, "close", ink, D2D1::Point2F((clear.left + clear.right) / 2, fieldTop + fieldHeight / 2), 15);
        });
    }
}

// The part of a name the question matched, on a tint behind the text. A part the line cuts off gets none.
void SearchPanel::MarkMatch(ID2D1DeviceContext* context, const std::wstring& text, float size, DWRITE_FONT_WEIGHT weight, const D2D1_RECT_F& line,
                            const D2D1_COLOR_F& ink) const {
    if (query.empty()) return;
    int length = 0;
    const size_t at = rust::Find(text, query, &length);
    if (at == std::wstring::npos) return;
    // Up to the match's end less the match: a space before it would not count at the end of a text.
    const float end = TextWidth(text.substr(0, at + size_t(length)), size, weight), start = end - TextWidth(text.substr(at, size_t(length)), size, weight);
    if (line.left + end > line.right || (TextWidth(text, size, weight) > line.right - line.left && line.left + end > line.right - 16)) return;
    const float middle = (line.top + line.bottom) / 2, half = size * .72f;
    Com<ID2D1SolidColorBrush> mark;
    context->CreateSolidColorBrush(ink.r < .5f ? D2D1::ColorF(colour::kBlue, .22f) : D2D1::ColorF(colour::kMarkBlue, .32f), mark.Put());
    if (mark) context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(line.left + start - 2, middle - half, line.left + end + 2, middle + half), 5, 5), mark.Get());
}

const wchar_t* SearchPanel::AnswerTitle() const {
    using search::Command;
    switch (command.type) {
    case Command::Sum: return command.unit ? L"단위 변환" : L"계산";
    case Command::Timer: return L"타이머";
    case Command::Pc: return L"이 PC";
    case Command::Date: return L"날짜와 시간";
    case Command::Reminder: return L"리마인더";
    case Command::Colour: return L"색상";
    case Command::Password: return L"새 비밀번호";
    case Command::Address: return L"이 PC의 IP 주소";
    case Command::Qr: return L"QR 코드";
    case Command::Power: return command.act == 5 ? L"재생 예약" : L"전원 예약";
    case Command::Web: return L"사이트에서 검색";
    case Command::Chance: return L"뽑기";
    case Command::Money: return L"환율";
    case Command::Snippet: return L"상용구";
    case Command::Port: return L"포트";
    case Command::Text: return L"글 변환";
    case Command::Heavy: return L"많이 쓰는 앱";
    case Command::State: return L"이 PC";
    case Command::Close: return L"앱 닫기";
    case Command::Ping: return L"응답 시간";
    case Command::Layout: return command.act ? L"창 배치 복원" : L"창 배치 저장";
    default: return L"집중";
    }
}

const wchar_t* SearchPanel::AnswerHint() const {
    using search::Command;
    switch (command.type) {
    case Command::Timer:
    case Command::Focus: return L"Enter: 시작";
    case Command::Pc: return L"Enter: 실행";
    case Command::Reminder: return L"Enter: 추가";
    case Command::Qr: return L"Enter: 그림 복사";
    case Command::Power: return command.seconds > 0 ? L"Enter: 예약" : L"Enter: 실행";
    case Command::Web: return L"Enter: 열기";
    case Command::Snippet:
        return command.act == Command::CopySnippet ? L"Enter: 복사" : command.act == Command::RemoveSnippet ? L"Enter: 삭제" : command.act == Command::ListSnippets ? L"" : L"Enter: 저장";
    case Command::Heavy: return L"Enter: 작업 관리자";
    case Command::Close: return L"Enter: 닫기";
    case Command::Money: return command.value > 0 ? L"Enter: 결과 복사" : L"";
    case Command::Layout: return command.act ? L"Enter: 복원" : L"Enter: 저장";
    default: return L"Enter: 결과 복사";
    }
}

void SearchPanel::DrawOpenWindow(ID2D1DeviceContext* context, const D2D1_COLOR_F& ink, const D2D1_COLOR_F& soft, float scale, const Item& item,
                                 const D2D1_RECT_F& bounds) {
    const float cy = (bounds.top + bounds.bottom) / 2;
    if (auto* icon = Icons::Get(context, windows[item.index].executable, int(31 * scale + .5f), L"", false, surface.Handle()))
        context->DrawBitmap(icon, D2D1::RectF(bounds.left + 4.5f, cy - 15.5f, bounds.left + 35.5f, cy + 15.5f), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    else
        glyphs::Draw(context, "window", ink, D2D1::Point2F(bounds.left + 20, cy), 27);
    const auto line = D2D1::RectF(bounds.left + 48, cy - 21, bounds.right - 8, cy + 2);
    MarkMatch(context, item.text, 14, DWRITE_FONT_WEIGHT_NORMAL, line, ink);
    draw::VerbatimLabel(context, item.text, 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, line, ink);
    draw::VerbatimLabel(context, item.detail, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(bounds.left + 48, cy + 1, bounds.right - 8, cy + 19), soft);
}

void SearchPanel::DrawWindowItem(ID2D1DeviceContext*& context, const D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, float& scale,
    auto& item, D2D1_RECT_F& bounds, auto& highlight) {
    highlight(18);
    float cy = (bounds.top + bounds.bottom) / 2;
    const auto& file = files[item.index];
    if (auto* icon = Icons::Get(context, file.path, int(31 * scale + .5f), L"", false, surface.Handle()))
        context->DrawBitmap(icon, D2D1::RectF(bounds.left + 4.5f, cy - 15.5f, bounds.left + 35.5f, cy + 15.5f), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    else
        glyphs::Draw(context, "window", ink, D2D1::Point2F(bounds.left + 20, cy), 27);
    // A file's own name and place, never the app's words for them in another language.
    const auto line = D2D1::RectF(bounds.left + 48, cy - 21, bounds.right - 8, cy + 2);
    MarkMatch(context, item.text, 14, DWRITE_FONT_WEIGHT_NORMAL, line, ink);
    draw::VerbatimLabel(context, item.text, 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, line, ink);
    draw::VerbatimLabel(context, item.detail, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(bounds.left + 48, cy + 1, bounds.right - 8, cy + 19), soft);
}

void SearchPanel::DrawReferenceEdge(ID2D1DeviceContext*& context, const bool& reference, const D2D1_COLOR_F& ink,
    float& scale, auto& item, D2D1_RECT_F& bounds, auto& highlight) {
    highlight(18);
    const CatalogApp* app = apps[item.index];
    float cx = (bounds.left + bounds.right) / 2;
    const float edge = reference ? 40.f : 44.f;
    D2D1_RECT_F icon = D2D1::RectF(cx - edge / 2, bounds.top + 7, cx + edge / 2, bounds.top + 7 + edge);
    const int pixels = int(edge * scale + .5f);
    auto* bitmap = Icons::Get(context, app->Source(), pixels, app->appId, true, surface.Handle());
    if (!bitmap && !app->launchTarget.empty() && !app->appId.empty() && app->appId.find(L':') == std::wstring::npos)
        bitmap = Icons::Get(context, L"shell:AppsFolder\\" + app->appId, pixels, app->appId, true, surface.Handle());
    if (!bitmap) bitmap = Icons::Stock(context);
    if (bitmap)
        context->DrawBitmap(bitmap, icon, 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    Label(context, item.text, reference ? 10.f : 12.f, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(bounds.left + 3, icon.bottom + 9, bounds.right - 3, icon.bottom + 9 + (reference ? 20.f : 34.f)),
          ink, !reference, true);
}

void SearchPanel::DrawEditChip(ID2D1DeviceContext*& context, const D2D1_COLOR_F& ink, D2D1_COLOR_F& soft,
    const D2D1_COLOR_F& inactive, auto& item, D2D1_RECT_F& bounds, auto& highlight) {
    Com<ID2D1SolidColorBrush> chip;
    context->CreateSolidColorBrush(inactive, chip.Put());
    context->FillRoundedRectangle(D2D1::RoundedRect(bounds, 18, 18), chip.Get());
    highlight(18);
    if (qrSide) {
        DrawQr(context, D2D1::RectF(bounds.left + 8, bounds.top + 8, bounds.left + 192, bounds.top + 192));
        draw::VerbatimLabel(context, item.text, 16, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(bounds.left + 212, bounds.top + 20, bounds.right - 20, bounds.bottom - 56), ink, true);
        Label(context, item.detail, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Trailing, D2D1::RectF(bounds.left + 212, bounds.bottom - 44, bounds.right - 20, bounds.bottom - 12), soft, false);
        return;
    }
    static const char* const tasks[] = {"lock", "moon", "power", "folder", "close", "smart-select", "dock-theme", "pin", "screenshot"};
    const char* glyph = command.type == search::Command::Power ? (command.act == 5 ? "pause" : "power") : command.type == search::Command::Text ? "edit" : command.type == search::Command::Heavy || command.type == search::Command::State ? "task-manager" : command.type == search::Command::Close ? "close" : command.type == search::Command::Web ? "internet" : command.type == search::Command::Chance ? "shuffle" : command.type == search::Command::Money ? "repeat" : command.type == search::Command::Snippet ? "clipboard" : command.type == search::Command::Layout ? "window" : command.type == search::Command::Pc ? tasks[command.task] : command.type == search::Command::Date ? "calendar" : command.type == search::Command::Reminder ? "notification" : command.type == search::Command::Password ? "lock" : command.type == search::Command::Address || command.type == search::Command::Port || command.type == search::Command::Ping ? "network" : command.type == search::Command::Sum ? "edit" : command.type == search::Command::Timer ? "timer" : "focus";
    const auto center = D2D1::Point2F(bounds.left + 26, (bounds.top + bounds.bottom) / 2);
    if (command.type == search::Command::Colour) {
        Com<ID2D1SolidColorBrush> swatch;
        context->CreateSolidColorBrush(D2D1::ColorF(UINT32(command.colour)), swatch.Put());
        const auto face = D2D1::RoundedRect(D2D1::RectF(center.x - 14, center.y - 14, center.x + 14, center.y + 14), 9, 9);
        context->FillRoundedRectangle(face, swatch.Get());
        swatch->SetColor(material::Wash(.5f));
        context->DrawRoundedRectangle(face, swatch.Get(), 1);
    } else {
        glyphs::Draw(context, glyph, ink, center, 20.f);
    }
    // A long one (a hash, several apps) in two smaller lines instead of cut off.
    const D2D1_RECT_F words = D2D1::RectF(bounds.left + 16 + 20 + 12, bounds.top, bounds.right - 130, bounds.bottom);
    const bool lengthy = TextWidth(item.text, 20, DWRITE_FONT_WEIGHT_SEMI_BOLD) > words.right - words.left;
    Label(context, item.text, lengthy ? 14.f : 20.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, words, ink, lengthy);
    Label(context, item.detail, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Trailing, D2D1::RectF(bounds.right - 140, bounds.top, bounds.right - 16, bounds.bottom), soft, false);
}

// Black on white whatever the theme, on whole pixels: what a camera reads best.
void SearchPanel::DrawQr(ID2D1DeviceContext* context, const D2D1_RECT_F& box) const {
    const float scale = surface.Scale();
    Com<ID2D1SolidColorBrush> black;
    context->CreateSolidColorBrush(D2D1::ColorF(colour::kWhite), black.Put());
    context->FillRoundedRectangle(D2D1::RoundedRect(box, 14, 14), black.Get());
    black->SetColor(D2D1::ColorF(colour::kBlack));
    const int module = std::max(1, int((box.right - box.left) * scale) / (qrSide + 8));
    const float side = module * qrSide / scale, step = module / scale;
    const float left = std::round((box.left + (box.right - box.left - side) / 2) * scale) / scale, top = std::round((box.top + (box.bottom - box.top - side) / 2) * scale) / scale;
    const auto before = context->GetAntialiasMode();
    context->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    for (int y = 0; y < qrSide; ++y)
        for (int x = 0; x < qrSide; ++x) {
            if (!qr[size_t(y) * qrSide + x]) continue;
            int end = x;
            while (end < qrSide && qr[size_t(y) * qrSide + end]) ++end;
            context->FillRectangle(D2D1::RectF(left + x * step, top + y * step, left + end * step, top + (y + 1) * step), black.Get());
            x = end;
        }
    context->SetAntialiasMode(before);
}

void SearchPanel::ApplyResultInset(ID2D1DeviceContext*& context, const bool& reference, const D2D1_COLOR_F& ink) {
    float right = width - kLeft;
    if (!reference) {
    DrawCloseAction(context, ink, right);

    }
}

void SearchPanel::DrawSearchChip(ID2D1DeviceContext*& context, const D2D1_COLOR_F& ink, const D2D1_COLOR_F& inactive,
    D2D1_RECT_F& bounds, auto& highlight) {
    Com<ID2D1SolidColorBrush> chip;
    context->CreateSolidColorBrush(inactive, chip.Put());
    context->FillRoundedRectangle(D2D1::RoundedRect(bounds, 18, 18), chip.Get());
    highlight(18);
    glyphs::Draw(context, "search", ink, D2D1::Point2F(bounds.left + 15 + 9, (bounds.top + bounds.bottom) / 2), 18);
}

void SearchPanel::DrawImageChip(ID2D1DeviceContext*& context, const D2D1_COLOR_F& ink, const D2D1_COLOR_F& inactive,
    auto& item, D2D1_RECT_F& bounds, auto& highlight) {
    Com<ID2D1SolidColorBrush> chip;
    context->CreateSolidColorBrush(inactive, chip.Put());
    context->FillRoundedRectangle(D2D1::RoundedRect(bounds, 18, 18), chip.Get());
    highlight(18);
    glyphs::Draw(context, Narrow(settings[item.index]->icon), ink, D2D1::Point2F(bounds.left + 13 + 9, (bounds.top + bounds.bottom) / 2), 18);
}

void SearchPanel::DrawChipBackground(ID2D1DeviceContext*& context, const D2D1_COLOR_F& ink, const D2D1_COLOR_F& inactive,
    auto& item, D2D1_RECT_F& bounds, auto& highlight, auto& chip) {
    context->CreateSolidColorBrush(inactive, chip.Put());
    context->FillRoundedRectangle(D2D1::RoundedRect(bounds, 17, 17), chip.Get());
    highlight(17);
    Label(context, item.text, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(bounds.left + 12, bounds.top, bounds.right - 24 - 5 - 4, bounds.bottom),
          ink, false);
}

bool SearchPanel::DrawCardRows(auto& item, ID2D1DeviceContext*& context, const bool& reference, const bool& upperFinder,
    const D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, auto& brush, float& scale, D2D1_RECT_F& bounds, auto& highlight) {
    switch (item.kind) {
    case kCard:
        if(upperFinder){
            brush->SetColor(quick_look::FlatCard());
            context->FillRoundedRectangle(D2D1::RoundedRect(bounds,kCardRadius,kCardRadius),brush.Get());
            material::GlassEdge(context,bounds,kCardRadius);
        } else if (reference) {
            brush->SetColor(style::Dark() ? D2D1::ColorF(colour::kKeyDark, .7f) : D2D1::ColorF(colour::kWhite, .65f));
            context->FillRoundedRectangle(D2D1::RoundedRect(bounds, 18, 18), brush.Get());
        } else {
            material::Film(context, bounds, kCardRadius);
        }
        break;
    case kTitle:
        Label(context, item.text, reference ? 13.f : kTitleSize, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, bounds, ink, false, true);
        break;
    case kText:
        Label(context, item.text, item.detail == L"muted13" ? 13.f : 12.f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, bounds, soft, true, true);
        break;
    case kSeparator: {
        Com<ID2D1SolidColorBrush> line;
        context->CreateSolidColorBrush(material::Wash(0x24 / 255.f), line.Put());
        context->FillRectangle(bounds, line.Get());
        break;
    }
    case kApp:
        Press(context, item.id, bounds, [&] {
            DrawReferenceEdge(context, reference, ink, scale, item, bounds, highlight);
        });
        break;
    default: return false;
    }
    return true;
}

bool SearchPanel::DrawRecentRows(auto& item, ID2D1DeviceContext*& context, const D2D1_COLOR_F& ink, D2D1_COLOR_F& soft,
    const D2D1_COLOR_F& inactive, D2D1_RECT_F& bounds, auto& highlight) {
    switch (item.kind) {
    case kSetting:
        Press(context, item.id, bounds, [&] {
            DrawImageChip(context, ink, inactive, item, bounds, highlight);
            Label(context, item.text, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(bounds.left + 13 + 18 + 7, bounds.top, bounds.right, bounds.bottom),
                  ink, false);
        }, 18);
        break;
    case kRecent:
        Press(context, item.id, bounds, [&] {
            Com<ID2D1SolidColorBrush> chip;
            DrawChipBackground(context, ink, inactive, item, bounds, highlight, chip);
        }, 17);
        break;
    case kTry:
        Press(context, item.id, bounds, [&] {
            Com<ID2D1SolidColorBrush> chip;
            context->CreateSolidColorBrush(ink.r < .5f ? D2D1::ColorF(colour::kBarDarkInk, .07f) : D2D1::ColorF(colour::kWhite, .12f), chip.Put());
            context->FillRoundedRectangle(D2D1::RoundedRect(bounds, 17, 17), chip.Get());
            highlight(17);
            draw::VerbatimLabel(context, item.text, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, bounds, ink);
        }, 17);
        break;
    case kClearRecent:
        Press(context, item.id, bounds, [&] {
            material::Rim(context, bounds, (bounds.bottom - bounds.top) / 2);
            Label(context, item.text, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, bounds, ink, false);
        }, (bounds.bottom - bounds.top) / 2);
        break;
    case kRecentRemove:
        Press(context, item.id, bounds, [&] {
            glyphs::Draw(context, "close", ink, D2D1::Point2F((bounds.left + bounds.right) / 2, (bounds.top + bounds.bottom) / 2), 11);
        });
        break;
    case kAnswer:
        Press(context, item.id, bounds, [&] {
            DrawEditChip(context, ink, soft, inactive, item, bounds, highlight);
        }, 18);
        break;
    default: return false;
    }
    return true;
}

void SearchPanel::DrawSearchItem(ID2D1DeviceContext*& context, const bool& reference, const bool& upperFinder,
    const D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, const D2D1_COLOR_F& inactive, auto& brush, float& top, float& bottom,
    float& left, float& scale) {
    for (const auto& item : items) {
        D2D1_RECT_F r = D2D1::RectF(left + item.rect.left, top + item.rect.top - scroll, left + item.rect.right, top + item.rect.bottom - scroll);
        if (r.bottom < top - 4 || r.top > bottom + 4) continue;
        bool chosen = item.id && item.id == selected;
        bool over = item.id && item.id == Hovered();
        const bool lightRef = upperFinder ? style::Day() : reference && !style::Dark();
        auto highlight = [&](float radius) {
            DrawResultMark(context, r, chosen, over, lightRef, radius);
        };
        if (!DrawCardRows(item, context, reference, upperFinder, ink, soft, brush, scale, r, highlight) &&
            !DrawRecentRows(item, context, ink, soft, inactive, r, highlight)) {
            switch (item.kind) {
            case kWeb:
                Press(context, item.id, r, [&] {
                    DrawSearchChip(context, ink, inactive, r, highlight);
                    Label(context, item.text, 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(r.left + 15 + 18 + 9, r.top, r.right - 15, r.bottom),
                          ink, false);
                }, 18);
                break;
            case kFile:
                Press(context, item.id, r, [&] {
                    DrawWindowItem(context, ink, soft, scale, item, r, highlight);
                });
                break;
            case kWindow:
                Press(context, item.id, r, [&] {
                    highlight(18);
                    DrawOpenWindow(context, ink, soft, scale, item, r);
                });
                break;
            case kPicture:
                Press(context, item.id, r, [&] {
                    DrawThumbnailMark(context, ink, item, r, chosen, over, lightRef);
                });
                break;
            }
        }
    }
}

void SearchPanel::DrawSharedBar(ID2D1DeviceContext* context, const D2D1_RECT_F& at) {
    const bool reference = ReferenceSearch();
    const auto ink = reference && !style::Dark() ? D2D1::ColorF(colour::kSheetInk) : material::Text();
    auto soft = reference ? ink : material::Muted();
    if (reference) soft.a = .58f;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(reference ? (style::Dark() ? D2D1::ColorF(colour::kKeyDark) : D2D1::ColorF(colour::kWhite, .94f)) : material::Wash(0x20 / 255.f), brush.Put());
    D2D1_RECT_F box = at;
    float top = at.top;
    DrawSearchField(context, reference, ink, soft, at.bottom - at.top, top, box, brush);
}

void SearchPanel::Content(ID2D1DeviceContext* context) {
    const bool reference = ReferenceSearch();
    const bool upperFinder=IsOwnedStatusFace();
    // Upper Finder borrows Quick's text and tiles; standalone DeX keeps its reference palette.
    const auto ink = reference && !upperFinder && !style::Dark() ? D2D1::ColorF(colour::kSheetInk) : material::Text();
    auto soft = reference && !upperFinder ? ink : material::Muted();
    if (reference && !upperFinder) {
        soft.a = .58f;
    }
    const auto inactive=upperFinder?quick_look::FlatInactive():D2D1::ColorF(colour::kBlack,0x2A/255.f);
    const float fieldHeight = reference ? 38.f : kFieldHeight;
    ApplyResultInset(context, reference, ink);
    // The field at the bottom: #20FFFFFF, its stroke turning #8DB7FF while it has the keyboard.
    float fieldWidth = reference ? std::min(284.f, width - 48) : std::max(220.f, std::min(620.f, width - 76));
    float fieldTop = height - (reference ? 8.f : kBottom) - fieldHeight;
    D2D1_RECT_F box = D2D1::RectF((width - fieldWidth) / 2, fieldTop, (width + fieldWidth) / 2, fieldTop + fieldHeight);
    fieldBox = box;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(upperFinder ? quick_look::FlatInactive() : reference ? (style::Dark() ? D2D1::ColorF(colour::kKeyDark) : D2D1::ColorF(colour::kWhite, .94f)) : material::Wash(0x20 / 255.f), brush.Put());
    if (!BarCarried()) DrawSearchField(context, reference, ink, soft, fieldHeight, fieldTop, box, brush);

    // The cards, scrolled between the header and the field.
    float cardsWidth = reference ? width - 24 : std::max(240.f, std::min(1000.f, width - 84));
    float top = reference ? 12.f : kTop + kHeader + kHeaderGap;
    float bottom = fieldTop - (reference ? 14.f : kFieldGap);
    viewer.Bar(reference ? 2.f : 17.f);
    LayoutCards(cardsWidth);
    float left = (width - viewer.Taken(bottom - top, contentHeight) - cardsWidth) / 2;
    float maxScroll = std::max(0.f, contentHeight - (bottom - top));
    scroll = std::clamp(offset.value, 0.f, maxScroll);
    const size_t scrolled = SpotCount();
    const D2D1_RECT_F scrolledView = D2D1::RectF(0, top, width - (reference ? 12.f : kLeft), bottom);
    viewer.Begin(context, scrolledView, scroll, contentHeight);
    float scale = surface.Scale();
    DrawSearchItem(context, reference, upperFinder, ink, soft, inactive, brush, top, bottom, left, scale);
    viewer.End(context);
    ClipSpots(scrolled, scrolledView);
}

void SearchPanel::Launch(const std::function<void()>& action, const std::wstring& fallback) {
    history.Add(!query.empty() ? query : fallback);
    Close();
    action();
}

void SearchPanel::OpenResult(int id) {
    if (id >= kAppIds && id < kSettingIds) {
        const CatalogApp* app = apps[id - kAppIds];
        std::wstring appId = app->launchTarget.empty() ? app->appId : L"", target = app->launchTarget;
        Launch([appId, target] { LaunchApp(appId, target); }, app->name);
    } else if (id >= kSettingIds && id < kRecentIds) {
        const SearchSetting* setting = settings[id - kSettingIds];
        Launch([setting] { setting->Open(); }, setting->name);
    } else if (id >= kRecentIds && id < kRecentRemoveIds) {
        std::wstring text = history.Items()[id - kRecentIds];
        field.SetText(text);
    } else if (id >= kRecentRemoveIds && id < kWebId) {
        history.Remove(history.Items()[id - kRecentRemoveIds]);
        ResetPresses();
        Render();
    } else if (id == kAnswerId) {
        const search::Command chosen = command;
        if (chosen.type == search::Command::Money && chosen.value <= 0) return;
        if (chosen.type == search::Command::Snippet) {
            using search::Command;
            if (chosen.act == Command::ListSnippets) return;
            if (chosen.act == Command::CopySnippet) return Launch([text = chosen.copy] { shell::CopyText(text); }, chosen.due);
            // Stays open: the name then shows what is kept under it, or the names that are left.
            if (search::RunSnippet(chosen)) field.SetText(chosen.act == Command::RemoveSnippet ? loc::Say(L"상용구", L"snippet", L"定型文", L"短语") : chosen.due);
            return;
        }
        if (chosen.type == search::Command::Sum || chosen.type == search::Command::Money) {
            std::wstring text = search::FormatNumber(chosen.value);
            text.erase(std::remove(text.begin(), text.end(), L','), text.end());
            Launch([text] { shell::CopyText(text); }, query);
        } else if (chosen.type == search::Command::Qr) {
            Launch([text = chosen.copy] { otb_qr_copy(text.data(), text.size()); }, query);
        } else if (chosen.type == search::Command::Date || chosen.type == search::Command::Colour || chosen.type == search::Command::Address ||
                   chosen.type == search::Command::Chance || chosen.type == search::Command::Port || chosen.type == search::Command::Text || chosen.type == search::Command::State || chosen.type == search::Command::Ping) {
            Launch([text = chosen.copy] { shell::CopyText(text); }, query);
        } else if (chosen.type == search::Command::Close) {
            Launch([path = chosen.copy] { otb_close_app(path.data(), path.size()); }, query);
        } else if (chosen.type == search::Command::Heavy) {
            Launch([] { shell::Open(L"taskmgr.exe"); }, query);
        } else if (chosen.type == search::Command::Password) {
            Launch([text = chosen.copy] { shell::CopyText(text, true); }, query);
        } else if (chosen.type == search::Command::Reminder) {
            Launch([title = chosen.copy, due = chosen.due] {
                if (!google_tasks::Add(title, due)) Log("search", "reminder not saved");
            }, query);
        } else if (chosen.type == search::Command::Power) {
            Launch([chosen] {
                if (chosen.seconds > 0) activity::oriel::PlanPower(chosen.seconds, chosen.act);
                else activity::oriel::CancelPower();
            }, query);
        } else if (chosen.type == search::Command::Web) {
            Launch([page = chosen.copy] { shell::Open(page); }, query);
        } else if (chosen.type == search::Command::Layout && !chosen.act) {
            // Stays open and tells what was kept: nothing else would show that it worked.
            search::RunLayout(chosen);
            field.SetText(loc::Say(L"창 배치 복원", L"restore window layout", L"ウィンドウ配置を復元", L"恢复窗口布局") + (chosen.copy.empty() ? L"" : L" " + chosen.copy));
        } else if (chosen.type == search::Command::Layout) {
            Launch([chosen] { search::RunLayout(chosen); }, query);
        } else if (chosen.type == search::Command::Pc) {
            Launch([task = chosen.task] {
                if (task >= search::Command::PickText) otb_pick_start(task - search::Command::PickText, rust::Lang());
                else otb_pc_task(task);
            }, query);
        } else if (chosen.type != search::Command::None) {
            Launch([chosen] { activity::oriel::StartCountdown(chosen.seconds, chosen.type == search::Command::Focus); }, query);
        }
    } else if (id >= kTryIds) {
        for (const auto& item : items)
            if (item.id == id) {
                const std::wstring text = item.text;
                field.SetText(text);
                return;
            }
    } else if (id == kWebId) {
        std::wstring address = WebAddress(query);
        Launch([address] { shell::Open(address); }, query);
    } else if (id >= kWindowIds && id < kWindowIds + int(windows.size())) {
        const AppWindow window = windows[id - kWindowIds];
        Launch([window] {
            if (SameWindowInstance(window.handle, window.executable, window.started)) ActivateWindow(window.handle);
        }, query);
    } else if (id >= kFileIds && id < kPictureIds + 1000) {
        int index = id >= kPictureIds ? id - kPictureIds : id - kFileIds;
        if (index < int(files.size())) {
            std::wstring path = files[index].path;
            Launch([path] { shell::Open(path); }, files[index].name);
        }
    }
}

void SearchPanel::Pressed(int id) {
    layoutDirty = true;
    switch (id) {
    case kClearHistory:
        history.Clear();
        selected = -1;
        ResetPresses();
        Render();
        return;
    case kClose:
        Close();
        return;
    case kAppScreen:
        if (appScreen) appScreen();
        return;
    case kField:
        field.Focus(surface.Handle(), true);
        selected = -1;
        Render();
        return;
    case kField + 1:
        field.Clear();
        field.Focus(surface.Handle(), true);
        return;
    default:
        OpenResult(id);
    }
}

void SearchPanel::FileMenu(const FoundFile& file) {
    enum { kOpen = 1, kFolder, kPath };
    POINT at;
    input::PointerPosition(&at);
    const std::wstring path = file.path, name = file.name;
    const int choice = glass_menu::Run({{kOpen, L"열기", "window"}, {kFolder, L"파일 위치 열기", "folder"}, {kPath, L"경로 복사", "clipboard"}}, at);
    if (choice == kOpen) Launch([path] { shell::Open(path); }, name);
    else if (choice == kFolder) Launch([path] { shell::ShowInFolder(path); }, name);
    else if (choice == kPath) Launch([path] { shell::CopyText(path); }, name);
}

void SearchPanel::WindowMenu(const AppWindow& found) {
    enum { kShow = 1, kEnd };
    POINT at;
    input::PointerPosition(&at);
    const AppWindow window = found;
    const int choice = glass_menu::Run({{kShow, L"열기", "window"}, {}, {kEnd, L"창 닫기", "close"}}, at);
    if (!choice || !SameWindowInstance(window.handle, window.executable, window.started)) return;
    if (choice == kShow) {
        Launch([window] { ActivateWindow(window.handle); }, query);
        return;
    }
    admin::Close(window.handle);
    std::erase_if(open, [&](const AppWindow& other) { return other.handle == window.handle; });
    Rebuild();
    ResetPresses();
    Render();
    ResizeToResults();
}

void SearchPanel::Context(int id) {
    if (id >= kFileIds && id < kWindowIds + 1000) {
        const bool prior = keepOnDeactivate;
        keepOnDeactivate = true;
        const size_t index = size_t(id >= kWindowIds ? id - kWindowIds : id >= kPictureIds ? id - kPictureIds : id - kFileIds);
        if (id >= kWindowIds) {
            if (index < windows.size()) WindowMenu(windows[index]);
        } else if (index < files.size()) {
            FileMenu(files[index]);
        }
        keepOnDeactivate = prior;
        return;
    }
    if (id < kAppIds || id >= kSettingIds) return;
    const size_t index = size_t(id - kAppIds);
    if (index >= apps.size()) return;
    const CatalogApp* app = apps[index];
    StartTile tile;
    tile.key = !app->appId.empty() ? app->appId : app->launchTarget;
    tile.name = app->name;
    tile.appId = app->appId;
    tile.target = app->launchTarget;
    tile.executable = app->launchTarget;
    selected = id;
    Render();
    const bool prior = keepOnDeactivate;
    keepOnDeactivate = true;
    RunAppMenu(tile, {});
    keepOnDeactivate = prior;
}

void SearchPanel::MoveSearchSelection(WPARAM& key, auto& rectOf) {
    if (selected < 0) {
        if (key == VK_DOWN) selected = navigation.front();
        Render();
        return;
    }
    D2D1_RECT_F from = rectOf(selected);
    float x = (from.left + from.right) / 2, y = (from.top + from.bottom) / 2;
    bool horizontal = key == VK_LEFT || key == VK_RIGHT, positive = key == VK_RIGHT || key == VK_DOWN;
    int best = -1;
    float bestScore = 1e9f;
    for (int id : navigation) {
        if (id == selected) continue;
        D2D1_RECT_F r = rectOf(id);
        float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
        float along = horizontal ? cx - x : cy - y, across = horizontal ? cy - y : cx - x;
        if (positive ? along <= 1 : along >= -1) continue;
        float score = std::abs(along) + std::abs(across) * 2;
        if (score < bestScore) {
            bestScore = score;
            best = id;
        }
    }
    if (best >= 0) {
        selected = best;
        // Keep it in view.
        D2D1_RECT_F r = rectOf(best);
        float view = ViewHeight();
        if (r.top < scroll) ScrollTo(r.top - 8);
        else if (r.bottom > scroll + view) ScrollTo(r.bottom - view + 8);
    } else if (key == VK_UP) {
        selected = -1;
        field.Focus(surface.Handle(), true);
    }
    Render();
}

void SearchPanel::Navigate(WPARAM key) {
    // SearchNavigation: Down from the field to the first result; then the nearest result in the arrow's direction;
    // Up past the first row goes back to the field.
    if (navigation.empty()) return;
    auto rectOf = [&](int id) {
        for (const auto& item : items)
            if (item.id == id) return item.rect;
        return D2D1::RectF();
    };
    return MoveSearchSelection(key, rectOf);
}

void SearchPanel::ScrollTo(float target) {
    float view = ViewHeight();
    scrollTarget = std::clamp(target, 0.f, std::max(0.f, contentHeight - view));
    offset.Start(scrollTarget, .135, 1);
    FrameClock::Instance().Run(&offset, [this](double seconds) {
        offset.Step(seconds);
        Render();
        return offset.Moving();
    });
}

bool SearchPanel::Pointer(UINT message, float x, float y) {
    float at = offset.value;
    if (!viewer.Pointer(message, x, y, at)) return false;
    if (message == WM_LBUTTONDOWN) {
        FrameClock::Instance().Stop(&offset);
        SetCapture(surface.Handle());
    } else if (message == WM_LBUTTONUP) {
        ReleaseCapture();
    }
    offset = Tween{};
    offset.value = at;
    scrollTarget = at;
    Render();
    return true;
}

void SearchPanel::Wheel(int delta) {
    float step = -delta / 120.f * 3 * 16;
    float from = offset.Moving() && (step > 0) == (scrollTarget > offset.value) ? scrollTarget : offset.value;
    ScrollTo(from + step);
}

bool SearchPanel::ActivateSelectedResult(WPARAM& wParam) {
    if (wParam == VK_RETURN) {
        if (selected >= 0) OpenResult(selected);
        else if (!navigation.empty()) OpenResult(navigation.front());
        return true;
    }
    if (wParam == VK_DOWN || wParam == VK_UP || ((wParam == VK_LEFT || wParam == VK_RIGHT) && selected >= 0)) {
        Navigate(wParam);
        return true;
    }
    return false;
}

bool SearchPanel::Extra(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    HWND window = surface.Handle();
    switch (message) {
    case WM_TIMER:
        if (w == kBlinkTimer) {
            if (surface.Visible() && field.Focused()) Render();
            else if (!surface.Visible()) KillTimer(window, kBlinkTimer);
            return true;
        }
        if (w == kMoneyTimer) {
            if (otb_money_loading()) return true;
            Rebuild();
            Render();
            return true;
        }
        if (w == kFileTimer) {
            StartFileSearch();
            return true;
        }
        return false;
    case kFilesMessage: {
        std::unique_ptr<FileResult> found(reinterpret_cast<FileResult*>(l));
        if (found->generation != fileGeneration) return true;
        files = std::move(found->files);
        filesReady = true;
        layoutDirty = true;
        Render();
        ResizeToResults();
        return true;
    }
    case WM_KEYDOWN:
        if (!field.Composing()) {
            if (ActivateSelectedResult(w)) return true;
        }
        if (selected >= 0) {
            selected = -1;
            Render();
        }
        return field.Message(window, message, w, l, result);
    default:
        return field.Message(window, message, w, l, result);
    }
}

}  // namespace otb
