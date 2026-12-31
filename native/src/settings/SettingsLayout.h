#pragma once
#include <windows.h>
#include "system/SoftwareUpdate.h"

namespace otb::settings::layout {
inline constexpr float kWidth = 1000, kHeight = 740, kMinWidth = 820, kMinHeight = 580, kLeft = 28, kRight = 28,
                       kListRight = 328, kPageLeft = 350, kBody = 104, kSearchBottom = 150,
                       kListTop = 162, kEntry = 56, kCard = 30;
// Around the page: the room under it, its right edge with and without a scroll bar, the window's corners.
inline constexpr float kBottomMargin = 20, kContentRight = 33, kContentRightScrolling = 37, kWindowCorner = 28;
// The strip that moves the window, and its round buttons: from the right edge to the last one, and between them.
inline constexpr float kDragStrip = 92, kChromeTop = 41, kChromeSize = 36, kChromeRight = 29, kChromeGap = 8;
inline constexpr UINT kProbeMessage = WM_APP + 40, kWorkMessage = WM_APP + 41;
inline constexpr UINT_PTR kBlink = 1;
inline constexpr char kCloseKey = 0, kMaximizeKey = 0, kMinimizeKey = 0, kExitKey = 0, kEntryKey = 0, kVersionKey = 0, kSearchKey = 0,
                      kDropKey = 0, kPreviewKey = 0, kBackKey = 0, kDestinationKey = 0;
inline constexpr int kVersions[] = {85, 90, 95, 100};
inline constexpr const wchar_t* kVersionNames[] = {L"8.5", L"9.0", L"9.5", L"10.0 플루이드"};
inline constexpr const wchar_t* kVersionNotes[] = {
    L"묶음 중심의 기본 빠른 설정입니다. 밝기·음량과 보조 버튼이 같은 줄에 표시됩니다.",
    L"항목별 이동·크기 조절과 독립된 보조 버튼을 지원합니다. 미디어에 웨이브 재생바가 표시됩니다.",
    L"9.0의 배치를 유지하면서 실시간 배경 블러와 유리 가장자리 굴절·반사를 적용합니다.",
    L"10.0 정식 플루이드 인터페이스입니다. 모든 패널의 유리 아래에 따뜻한 빛이 고이고 테두리가 빛을 받으며, 다이나믹 아일랜드가 스프링처럼 늘어났다 "
    L"돌아옵니다. 리퀴드 글래스가 항상 켜집니다."};
inline int VersionIndex(int version) {
    version = update::EffectiveUi(version);
    return version >= 100 ? 3 : version >= 95 ? 2 : version >= 90 ? 1 : 0;
}
}  // namespace otb::settings::layout
