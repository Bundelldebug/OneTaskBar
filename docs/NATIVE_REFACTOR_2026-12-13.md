# One TaskBar C++ 앱 및 테스트 리팩터링

2026-12-13 · `codex/release-9-5-0` · 기준 `f036440` · 앱 `46860ed` · 독립 테스트 `28a7a6a`

C++ 코드와 테스트의 변경 파일 289개를 디렉터리별로 정리했다. 파일 링크는 현재 소스를 가리킨다. 괄호 안의 숫자는 변경 전 함수의 물리적 줄 수다. 선언 첫 줄부터 닫는 중괄호까지 빈 줄과 주석을 포함했다. 같은 함수 안의 긴 람다는 별도로 표시했다.

## 범위와 판단 기준

- 긴 일반 함수 428개와 긴 중첩 람다 태그 37개를 확인했다. 최종 Ctags 검사에서 40줄 초과는 0개다. Clang으로 수정한 번역 단위의 함수와 람다도 교차 점검했다.
- 공개 함수명과 시그니처, 기존 설정 키, 테스트 명령 순서와 테스트의 오류 코드를 보존했다. 외부 의존성, 빌드 구성, C# 앱과 설치본은 바꾸지 않았다.
- 높음은 실행 순서, 소유권, 스레드, 콜백 및 창 수명에 영향을 줄 수 있는 변경이다. 중간은 조건 분기, 그리기, 배치 및 상태 전환 중심이다. 낮음은 내부 선언, 미사용 항목 삭제와 격리 검사 중심이다. 위험도는 회귀 가능성과 영향 범위를 뜻한다.
- 검증 결과와 중간 실패는 [검증 기록](../VALIDATION.md#native-cpp-refactor-2026-12-13)에 있다. 삭제 전 목록은 [인수인계 기록](HANDOFF.md#inventory-recorded-before-removal)과 `6bcfea7`에 남겼고, `2d45dd6`에서 삭제했다.

## 삭제 전 목록과 처리 결과

| 파일 | 삭제한 항목 | 근거 | 위험도 |
| --- | --- | --- | --- |
| [NotificationActivityPolicy.cpp](../native/src/activity/NotificationActivityPolicy.cpp) | ContainsInsensitive | 익명 네임스페이스 내부에서 참조 없음 | 낮음 |
| [Dock.cpp](../native/src/dock/Dock.cpp) | White, Hex, TextWidth, DrawBattery | 익명 네임스페이스 내부에서 참조 없음 | 낮음 |
| [QuickPanel.cpp](../native/src/launcher/QuickPanel.cpp) | Argb | 익명 네임스페이스 내부에서 참조 없음 | 낮음 |
| [SearchData.cpp](../native/src/search/SearchData.cpp) | Escape | 익명 네임스페이스 내부에서 참조 없음 | 낮음 |
| [CompanionHomeContent.h](../native/src/dock/CompanionHomeContent.h) | 람다 film, nav | 호출 또는 전달된 적 없는 지역 람다 | 낮음 |
| [ActivityChips.cpp](../native/src/launcher/ActivityChips.cpp) | 지역 변수 right | 계산 후 읽지 않는 지역 값 | 낮음 |
| [FluidUnfold.cpp](../native/src/launcher/FluidUnfold.cpp) | 지역 변수 base | 계산 후 읽지 않는 지역 값 | 낮음 |
| [FluidLook.cpp](../native/src/ui/FluidLook.cpp) | 지역 변수 middle | 계산 후 읽지 않는 지역 값 | 낮음 |

## 파일별 내역

분리한 원본 함수와 새로 생긴 내부 함수의 대표 이름을 표에 적었다. 새 함수가 네 개 이상이면 첫 세 개와 나머지 개수를 함께 표시했다. 아래의 펼침 목록에서 생략한 보조 함수 이름을 확인할 수 있다.

### 시작과 실행 모드 · 5개

| 파일 | 무엇을 바꿨는지 | 이유 | 위험도 |
| --- | --- | --- | --- |
| [PanelProbe.cpp](../native/src/PanelProbe.cpp) | 분리 `SaveScreen` (56), `RunFlightTest` (236), `RunIslandTest` (59), `RunLaunchTest` (58), `RunChipsTest` (77), `RunDockEdgesTest` (51), `RunFullscreenTest` (59), `RunPanelProbe` (351)<br>추가 `EncodeScreenCapture`, `DrawFlightFixture`, `CheckFlightTarget` 외 33개 | 창 캡처, 동작별 검사 및 실패 위치를 추적 | 중간 |
| [ProbeCommands.cpp](../native/src/ProbeCommands.cpp) | 시작 코드에서 분리한 새 파일<br>추가 `ProbeActivation`, `ProbeWallpaper`, `ProbeRows` 외 75개<br>사용하는 헤더만 포함하도록 정리 | 시작 경로에서 검사 모드별 실행과 종료 코드를 분리 | 중간 |
| [ShellSession.cpp](../native/src/ShellSession.cpp) | 시작 코드에서 분리한 새 파일<br>추가 `ReloadPopupPolicy`, `ReloadStartKeys`, `WindowsOwns` 외 55개<br>설정 조회 중복 제거와 소유권 순서 보존<br>사용하는 헤더만 포함하도록 정리 | 메시지 루프와 창·콜백의 소유 관계 및 종료 순서를 한 곳에서 관리 | 높음 |
| [StartupCommands.h](../native/src/StartupCommands.h) | 새 내부 선언<br>선언 `RunProbeCommand`, `RunDockProbe`, `ReloadPopupPolicy` 외 2개 | 분리한 시작 코드가 공유하는 내부 선언을 한 곳에서 관리 | 낮음 |
| [main.cpp](../native/src/main.cpp) | 분리 `RunProbe` (86), `wWinMain` (2249)<br>내부 람다 2개 분리<br>추가 `CheckGlassPanel`, `CheckIslandWidth`, `ProcessHandoff` 외 5개<br>사용하는 헤더만 포함하도록 정리 | 시작 명령, 기존 인스턴스 전달, 그래픽 초기화와 종료 순서를 드러냄 | 높음 |

### 활동 및 시계 · 8개

| 파일 | 무엇을 바꿨는지 | 이유 | 위험도 |
| --- | --- | --- | --- |
| [Activities.cpp](../native/src/activity/Activities.cpp) | 분리 `Watching` (65), `Procedure` (68), `StopRecording` (52), `SelfTest` (73)<br>추가 `PollActivityClock`, `WaitForActivityChange`, `HandleClockUpdate` 외 2개 | 활동 판정과 화면 상태 갱신을 따로 추적 | 중간 |
| [ClockApp.cpp](../native/src/activity/ClockApp.cpp) | 분리 `Read` (58)<br>추가 `ReadTimerState` | 활동 판정과 화면 상태 갱신을 따로 추적 | 중간 |
| [ClockControlChecks.cpp](../native/src/activity/ClockControlChecks.cpp) | 분리 `Check` (77)<br>추가 `CheckClockActions`, `CheckControlSelection` | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [ClockControls.cpp](../native/src/activity/ClockControls.cpp) | 분리 `Read` (49), `Invoke` (50)<br>추가 `ReadClockElements`, `InvokeClockControl` | 활동 판정과 화면 상태 갱신을 따로 추적 | 중간 |
| [ClockFlight.cpp](../native/src/activity/ClockFlight.cpp) | 분리 `Extend` (59)<br>추가 `ResolveClockOwner` | 활동 판정과 화면 상태 갱신을 따로 추적 | 중간 |
| [NotificationActivities.cpp](../native/src/activity/NotificationActivities.cpp) | 분리 `ObserveNotifications` (83)<br>추가 `ReconcileNotificationActivity`, `AddNotificationActivity` | 활동 판정과 화면 상태 갱신을 따로 추적 | 중간 |
| [NotificationActivityChecks.cpp](../native/src/activity/NotificationActivityChecks.cpp) | 분리 `CheckNotifications` (283)<br>추가 `CheckNoticeArtwork`, `CheckActivityVisibility`, `CheckSamsungSources` 외 6개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [NotificationActivityPolicy.cpp](../native/src/activity/NotificationActivityPolicy.cpp) | 미사용 ContainsInsensitive 삭제 | 호출이 없는 내부 문자열 비교 함수를 정리 | 낮음 |

### 핵심 자료 처리 · 3개

| 파일 | 무엇을 바꿨는지 | 이유 | 위험도 |
| --- | --- | --- | --- |
| [Json.cpp](../native/src/core/Json.cpp) | 분리 `Value` (57), `ReadFile` (53)<br>추가 `ParseLiteral`, `ReadAndCacheFile` | JSON 읽기, 캐시 재사용 및 직렬화 경계를 확인 | 중간 |
| [Json.h](../native/src/core/Json.h) | 선언 `ReadAndCacheFile` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [ThreadLocalChecks.cpp](../native/src/core/ThreadLocalChecks.cpp) | 분리 `CheckThreadLifetime` (69)<br>추가 `CheckThreadStorage`, `CheckUnusedStorage` | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |

### 사용자 기능과 실시간 정보 · 8개

| 파일 | 무엇을 바꿨는지 | 이유 | 위험도 |
| --- | --- | --- | --- |
| [AssistantActivities.cpp](../native/src/custom/AssistantActivities.cpp) | 분리 `Answering` (68), `AssistantItems` (78)<br>추가 `HasActiveComposer`, `HasDictationText`, `UpdateAssistantSession` 외 1개<br>이름 명확화 | 자료 수집과 표시 상태 변경을 분리 | 중간 |
| [BixbyActivities.cpp](../native/src/custom/BixbyActivities.cpp) | 분리 `BixbyItems` (44)<br>추가 `FindBixbyWindow` | 자료 수집과 표시 상태 변경을 분리 | 중간 |
| [ClipboardPanel.cpp](../native/src/custom/ClipboardPanel.cpp) | 분리 `Content` (47)<br>추가 `DrawClipboardCards`<br>이름 명확화 | 자료 수집과 표시 상태 변경을 분리 | 중간 |
| [ClipboardPanel.h](../native/src/custom/ClipboardPanel.h) | 선언 `DrawClipboardCards` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [LiveSources.cpp](../native/src/custom/LiveSources.cpp) | 분리 `Capturing` (50), `BrowserDownloads` (90), `SteamDownloads` (57), `TaskbarAlerts` (53), `ReadDiscord` (42), `Work` (539), `OpenLive` (45), `DiscordButton` (55), `RunLive` (45)<br>추가 `InspectCaptureSession`, `ReadDownloadEntry`, `ParseDownloadName` 외 29개 | 자료원별 만료 시점과 전송 상태를 각각 추적 | 높음 |
| [Look.cpp](../native/src/custom/Look.cpp) | 분리 `Enumerate` (41)<br>추가 `AddLookEntry` | 자료 수집과 표시 상태 변경을 분리 | 중간 |
| [Power.cpp](../native/src/custom/Power.cpp) | 분리 `ReadNvidia` (61)<br>추가 `ReadNvidiaProcess` | 자료 수집과 표시 상태 변경을 분리 | 중간 |
| [SamsungActivities.cpp](../native/src/custom/SamsungActivities.cpp) | 분리 `ReadSignals` (47), `SamsungItems` (46)<br>추가 `ReadSamsungElement`, `UpdateSamsungSession` | 자료 수집과 표시 상태 변경을 분리 | 중간 |

### 바탕 화면 및 전체 화면 · 30개

| 파일 | 무엇을 바꿨는지 | 이유 | 위험도 |
| --- | --- | --- | --- |
| [AppPicker.cpp](../native/src/desktop/AppPicker.cpp) | 분리 `Message` (59)<br>추가 `SelectPickerRow`, `TrackPickerRow`<br>이름 명확화 | 화면 전환과 위젯의 배치·그리기 단계를 구분 | 중간 |
| [AppPicker.h](../native/src/desktop/AppPicker.h) | 선언 `SelectPickerRow`, `TrackPickerRow` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [DesktopWidgets.cpp](../native/src/desktop/DesktopWidgets.cpp) | 분리 `Start` (106), `Procedure` (112)<br>추가 `ReadWidgetProfile`, `PrepareScreenWidgets`, `CreateWidgetSlot` 외 7개<br>이름 명확화 | 화면 전환과 위젯의 배치·그리기 단계를 구분 | 높음 |
| [DesktopWidgets.h](../native/src/desktop/DesktopWidgets.h) | 선언 `ReadWidgetProfile`, `PrepareScreenWidgets`, `CreateWidgetSlot` 외 35개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [FullscreenCorners.cpp](../native/src/desktop/FullscreenCorners.cpp) | 분리 `Draw` (60), `Message` (54)<br>추가 `DrawCornerApps`, `HandleCornerSelection`<br>이름 명확화 | 화면 전환과 위젯의 배치·그리기 단계를 구분 | 중간 |
| [FullscreenCorners.h](../native/src/desktop/FullscreenCorners.h) | 선언 `HandleCornerSelection`, `DrawCornerApps`<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [FullscreenMedia.cpp](../native/src/desktop/FullscreenMedia.cpp) | 분리 `Open` (48), `Paint` (278), `Message` (126)<br>내부 람다 1개 분리<br>추가 `PrepareMediaSurface`, `DrawZoomLayer`, `DrawGlassCard` 외 21개<br>이름 명확화 | 화면 전환과 위젯의 배치·그리기 단계를 구분 | 높음 |
| [FullscreenMedia.h](../native/src/desktop/FullscreenMedia.h) | 선언 `DrawZoomLayer`, `DrawGlassCard`, `DrawChannelFace` 외 22개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [FullscreenMediaHub.cpp](../native/src/desktop/FullscreenMediaHub.cpp) | 분리 `DrawHub` (54)<br>추가 `DrawHubTile`<br>이름 명확화 | 화면 전환과 위젯의 배치·그리기 단계를 구분 | 중간 |
| [FullscreenTiles.cpp](../native/src/desktop/FullscreenTiles.cpp) | 분리 `Place` (41), `Draw` (87), `Chooser` (44), `Activate` (50), `Message` (94)<br>추가 `FindFreeCells`, `DrawTileEntry`, `FitTileCells` 외 4개<br>이름 명확화 | 화면 전환과 위젯의 배치·그리기 단계를 구분 | 중간 |
| [FullscreenTiles.h](../native/src/desktop/FullscreenTiles.h) | 선언 `DrawTileEntry`, `FitTileCells`, `AddTileChoice` 외 4개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [Holidays.cpp](../native/src/desktop/Holidays.cpp) | 분리 `HolidaysFor` (68)<br>추가 `AddCalendarHolidays`, `AddSubstituteDays` | 화면 전환과 위젯의 배치·그리기 단계를 구분 | 중간 |
| [MediaFlight.cpp](../native/src/desktop/MediaFlight.cpp) | 분리 `Capture` (56), `Frame` (85)<br>내부 람다 1개 분리<br>추가 `CopyCapturePixels`, `SetBitmapFormat`, `RenderPictureRows` 외 2개 | 화면 전환과 위젯의 배치·그리기 단계를 구분 | 중간 |
| [MediaFlight.h](../native/src/desktop/MediaFlight.h) | 선언 `CopyCapturePixels`, `SetBitmapFormat`, `RenderPictureRows` 외 2개 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [Wallpaper.cpp](../native/src/desktop/Wallpaper.cpp) | 분리 `FilePath` (49), `Read` (75)<br>추가 `FindWallpaperPath`, `ScaleWallpaper`, `ComposeBackground` | 화면 전환과 위젯의 배치·그리기 단계를 구분 | 중간 |
| [Wallpaper.h](../native/src/desktop/Wallpaper.h) | 선언 `ScaleWallpaper`, `ComposeBackground` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [WidgetActionTiles.cpp](../native/src/desktop/WidgetActionTiles.cpp) | 분리 `DrawPlayer` (56)<br>추가 `DrawPlayerArt`<br>이름 명확화 | 화면 전환과 위젯의 배치·그리기 단계를 구분 | 중간 |
| [WidgetBudsChecks.cpp](../native/src/desktop/WidgetBudsChecks.cpp) | 분리 `CheckBuds` (92)<br>추가 `CaptureBudsScenes`, `ReadBudsImage`, `CheckBudsGauges` | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [WidgetChecks.cpp](../native/src/desktop/WidgetChecks.cpp) | 분리 `Check` (154)<br>추가 `RecordWidgetCost`, `VerifySelection`, `CaptureWidgetPicker` 외 2개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [WidgetClockTiles.cpp](../native/src/desktop/WidgetClockTiles.cpp) | 분리 `DrawGauges` (63), `DrawDual` (51)<br>추가 `DrawGaugeStops`, `DrawClockHalf`<br>이름 명확화 | 화면 전환과 위젯의 배치·그리기 단계를 구분 | 중간 |
| [WidgetDeviceTiles.cpp](../native/src/desktop/WidgetDeviceTiles.cpp) | 분리 `DrawCare` (42)<br>추가 `DrawCareSettings`<br>이름 명확화 | 화면 전환과 위젯의 배치·그리기 단계를 구분 | 중간 |
| [WidgetDisplayChecks.cpp](../native/src/desktop/WidgetDisplayChecks.cpp) | 분리 `CheckDisplays` (116)<br>추가 `RecordDisplayFixture`, `CheckMonitorSettings`, `CheckDisplayStyles` | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [WidgetEditing.cpp](../native/src/desktop/WidgetEditing.cpp) | 분리 `Menu` (70), `ShowGallery` (44), `EditTest` (65), `WriteDefault` (47)<br>추가 `ApplyEditChoice`, `FindGalleryScreen`, `CheckCreatedWidget` 외 1개 | 화면 전환과 위젯의 배치·그리기 단계를 구분 | 중간 |
| [WidgetExtraTiles.cpp](../native/src/desktop/WidgetExtraTiles.cpp) | 분리 `DrawSystem` (51), `DrawApps` (43)<br>추가 `DrawSystemMetrics`, `DrawAppPin`<br>이름 명확화 | 화면 전환과 위젯의 배치·그리기 단계를 구분 | 중간 |
| [WidgetGallery.cpp](../native/src/desktop/WidgetGallery.cpp) | 분리 `Render` (48), `Message` (79)<br>내부 람다 1개 분리<br>추가 `DrawGalleryCard`, `FindGalleryItem`, `TrackGallerySelection` 외 1개<br>이름 명확화 | 화면 전환과 위젯의 배치·그리기 단계를 구분 | 중간 |
| [WidgetGallery.h](../native/src/desktop/WidgetGallery.h) | 선언 `DrawGalleryCard`, `FindGalleryItem`, `TrackGallerySelection` 외 1개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [WidgetPresent.cpp](../native/src/desktop/WidgetPresent.cpp) | 분리 `Paint` (276), `Present` (66)<br>내부 람다 1개 분리<br>추가 `ApplyWidgetEffect`, `DrawWidgetShadow`, `FillWidgetBackground` 외 12개<br>이름 명확화 | 화면 전환과 위젯의 배치·그리기 단계를 구분 | 중간 |
| [WidgetSelection.cpp](../native/src/desktop/WidgetSelection.cpp) | 분리 `DragGroup` (47)<br>추가 `MoveSelectedWidgets` | 화면 전환과 위젯의 배치·그리기 단계를 구분 | 중간 |
| [WidgetTiles.cpp](../native/src/desktop/WidgetTiles.cpp) | 분리 `DrawCalendar` (65)<br>추가 `ResolveCalendarMonth`, `DrawTodayHighlight`, `HandleCalendarNavigation` 외 1개<br>이름 명확화<br>CalendarLayout으로 치수 묶음 | 달력 치수와 날짜별 그리기 책임을 구분 | 중간 |
| [WidgetTiles.h](../native/src/desktop/WidgetTiles.h) | 선언 `DrawPlayerArt`, `CaptureBudsScenes`, `ReadBudsImage` 외 10개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |

### 작업 표시줄과 상단 바 · 60개

| 파일 | 무엇을 바꿨는지 | 이유 | 위험도 |
| --- | --- | --- | --- |
| [BarWidgetPlacement.cpp](../native/src/dock/BarWidgetPlacement.cpp) | 분리 `LayoutStudioStrip` (172), `ShapeCompactGlass` (49), `TrackDrag` (47), `EndDrag` (43), `DragMessage` (59)<br>추가 `PushNeighborPills`, `PackAvailableSpans`, `ApplyPillPositions` 외 9개<br>이름 명확화 | 좌우 재배치 후보와 가림 영역 계산을 구분 | 중간 |
| [BarWidgetStudio.cpp](../native/src/dock/BarWidgetStudio.cpp) | 분리 `StudioPress` (55), `StudioContent` (120)<br>추가 `HandleStudioAction`, `DrawStudioForecast`, `DrawStudioHistory` 외 6개<br>이름 명확화 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [BarWidgets.cpp](../native/src/dock/BarWidgets.cpp) | 분리 `Read` (48), `PillText` (42), `Place` (117), `DrawCompactFace` (45), `Message` (123), `Open` (140), `RenderCard` (142), `Check` (352)<br>내부 람다 1개 분리<br>추가 `ReadSystemPower`, `FormatStorageUsage`, `HideInactiveStrip` 외 44개<br>이름 명확화 | 날씨 데이터가 마지막 참조까지 살아 있도록 테스트 준비와 확인 단계를 구분 | 중간 |
| [BarWidgets.h](../native/src/dock/BarWidgets.h) | 선언 `ShapeGlassFringe`, `TrackWidgetLane`, `SaveDragOrder` 외 87개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 중간 |
| [CompanionCapture.h](../native/src/dock/CompanionCapture.h) | 분리 `Save` (66)<br>추가 `PaintCaptureBackdrop`, `WaitForCaptureFrame`<br>이름 명확화 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [CompanionChecks.cpp](../native/src/dock/CompanionChecks.cpp) | 분리 `CheckCompanion` (858)<br>추가 `CheckDockReference`, `CheckCompactControlSpacing`, `CheckThemeAction` 외 55개<br>이름 명확화<br>Settle의 ms를 milliseconds로 변경 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 중간 |
| [CompanionHomeContent.h](../native/src/dock/CompanionHomeContent.h) | 분리 `Paint` (116)<br>추가 `PaintHomeNotices`, `PaintHomeSliders`, `PaintHomeConnections` 외 2개<br>이름 명확화<br>미사용 람다 film, nav 삭제 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [DexChecks.cpp](../native/src/dock/DexChecks.cpp) | 분리 `CheckDex` (147)<br>추가 `CheckOverflowGeometry`, `PopulateDexPins`, `CheckWorkAreaRestored` 외 6개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [Dock.cpp](../native/src/dock/Dock.cpp) | 분리 `Refresh` (89), `Layout` (136), `DrawApps` (197), `PaintStatusInk` (127), `AppMenu` (75), `Click` (43), `ClickItem` (60), `AppsMessage` (194), `StartMessage` (91), `StatusMessage` (158), `ReadSettings` (56)<br>내부 람다 1개 분리<br>추가 `MatchPinnedApps`, `ApplyRuntimeOrder`, `MeasureStatusClock` 외 45개<br>이름 명확화<br>미사용 White, Hex, TextWidth, DrawBattery 삭제 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 높음 |
| [Dock.h](../native/src/dock/Dock.h) | 선언 `CheckOverflowGeometry`, `PopulateDexPins`, `CheckWorkAreaRestored` 외 81개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [DockAlignmentChecks.cpp](../native/src/dock/DockAlignmentChecks.cpp) | 분리 `CheckAlignment` (184)<br>추가 `CheckDockGeometry`, `CheckAlignedMedia`, `ApplyAlignmentSettings` 외 4개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [DockAppbar.cpp](../native/src/dock/DockAppbar.cpp) | 분리 `Reserve` (50)<br>추가 `ReserveAppBarEdge` | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [DockAutoHide.cpp](../native/src/dock/DockAutoHide.cpp) | 분리 `SetAutoHide` (42), `Present` (43)<br>추가 `ConfigureAutoHideEdge`, `AnimatePresence`<br>이름 명확화 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [DockDex.cpp](../native/src/dock/DockDex.cpp) | 분리 `LayoutDex` (48), `DrawDexBar` (41)<br>추가 `ReserveDexBand`, `PlaceDexMonitor`, `DrawDexSearch` | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [DockDisplayChecks.cpp](../native/src/dock/DockDisplayChecks.cpp) | 분리 `CheckParts` (131)<br>추가 `CheckStandaloneStatus`, `SetDisplayFixture`, `CheckLegacyRouting` 외 1개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [DockDisplays.cpp](../native/src/dock/DockDisplays.cpp) | 분리 `Rebuild` (156)<br>추가 `CreatePrimaryDock`, `ConnectDisplayBar`, `ConnectDisplayChips` 외 1개 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [DockDisplays.h](../native/src/dock/DockDisplays.h) | 선언 `CheckDockGeometry`, `CheckAlignedMedia`, `ApplyAlignmentSettings` 외 14개 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [DockDrag.cpp](../native/src/dock/DockDrag.cpp) | 분리 `DragEnd` (47)<br>추가 `CommitPinDrop`<br>이름 명확화 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [DockOverflow.cpp](../native/src/dock/DockOverflow.cpp) | 분리 `Message` (89)<br>추가 `TrackOverflowPointer`, `DragOverflowItem`, `CheckOverflowBounds` 외 2개<br>이름 명확화 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [DockOverflow.h](../native/src/dock/DockOverflow.h) | 선언 `TrackOverflowPointer`, `DragOverflowItem`, `CheckOverflowBounds` 외 2개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [DockPowerChecks.cpp](../native/src/dock/DockPowerChecks.cpp) | 분리 `CheckPower` (106)<br>추가 `CheckPowerClock`, `SamplePowerPixel`, `CheckDisconnectState` 외 1개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [DockRowChecks.cpp](../native/src/dock/DockRowChecks.cpp) | 분리 `CheckRowMotion` (179)<br>추가 `CheckPendingLaunch`, `PrepareMotionTiles`, `CreateRowWindows` 외 9개<br>이름 명확화 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [DockSides.cpp](../native/src/dock/DockSides.cpp) | 분리 `LayoutSide` (59), `DrawSideStatus` (95)<br>내부 람다 1개 분리<br>추가 `PlaceSideDock`, `DrawSideClock`, `DrawSideWifi` 외 1개<br>이름 명확화 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [DockWorkAreaChecks.cpp](../native/src/dock/DockWorkAreaChecks.cpp) | 분리 `CheckWorkArea` (93)<br>추가 `CheckReservationReuse`, `CheckRegistrationCount` | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [FullscreenBand.cpp](../native/src/dock/FullscreenBand.cpp) | 분리 `Show` (49)<br>추가 `AnimateCurtain`, `CreateCurtain`<br>이름 명확화 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [FullscreenBand.h](../native/src/dock/FullscreenBand.h) | 선언 `AnimateCurtain`, `CreateCurtain` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [LowerWidgetChecks.cpp](../native/src/dock/LowerWidgetChecks.cpp) | 분리 `CheckLower` (203)<br>추가 `CheckLowerDock`, `CheckLowerLane`, `SendWidgetPointer` 외 9개<br>이름 명확화 | 설정 복원 시점과 페이지 전환 검사 순서를 유지 | 중간 |
| [PinnedTrayChecks.cpp](../native/src/dock/PinnedTrayChecks.cpp) | 분리 `Hosts` (65), `Check` (174)<br>추가 `CheckNormalTray`, `CheckDexTray`, `CheckTrayNameChange` 외 7개 | 업데이트 폭주, 멈춘 공급자, 아이콘 표시 검사를 구분 | 중간 |
| [PinnedTrayView.cpp](../native/src/dock/PinnedTrayView.cpp) | 분리 `Draw` (43), `Message` (57)<br>추가 `DrawTrayArtwork`, `ActivateTrayCell` | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [PinnedTrayView.h](../native/src/dock/PinnedTrayView.h) | 선언 `ActivateTrayCell`, `DrawTrayArtwork` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [ReferenceLocalWidgets.views.inc](../native/src/dock/ReferenceLocalWidgets.views.inc) | 분리 `Draw` (63), `Press` (46)<br>추가 `DrawWidgetRows`, `DrawRowText`, `DrawWidgetCell` 외 10개<br>이름 명확화<br>달력·할 일·스크린 타임 입력 처리 분리 | 달력 편집·추가와 할 일 완료·복원, 로컬 기록 제어 및 화면 출력을 구분 | 중간 |
| [TopBar.cpp](../native/src/dock/TopBar.cpp) | 분리 `Layout` (64), `DrawRight` (103), `Press` (81), `Message` (174)<br>내부 람다 1개 분리<br>추가 `PlaceTopPill`, `DrawTopNetwork`, `DrawNoticeCapsule` 외 17개<br>이름 명확화 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 높음 |
| [TopBar.h](../native/src/dock/TopBar.h) | 선언 `CheckDockReference`, `CheckCompactControlSpacing`, `CheckThemeAction` 외 159개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [TopBarActivities.cpp](../native/src/dock/TopBarActivities.cpp) | 분리 `ReadActivities` (42), `PressActivity` (55)<br>추가 `UpdateActivitySlots`, `OpenActivityDrop`<br>이름 명확화 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [TopBarArtwork.cpp](../native/src/dock/TopBarArtwork.cpp) | 분리 `PrepareArtwork` (46)<br>추가 `ReconcileNoticeIcons` | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [TopBarArtworkChecks.cpp](../native/src/dock/TopBarArtworkChecks.cpp) | 분리 `CheckArtwork` (102)<br>추가 `CheckArtworkBeforeOpen`, `CheckOwnedArtwork` | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [TopBarCompanion.cpp](../native/src/dock/TopBarCompanion.cpp) | 분리 `DrawGlance` (53), `PaintGlanceFace` (112), `GlanceMessage` (90)<br>추가 `AdvanceCompactSpace`, `DrawGlanceShape`, `DrawSourceMedia` 외 7개<br>이름 명확화 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [TopBarCompanionDispatch.cpp](../native/src/dock/TopBarCompanionDispatch.cpp) | 분리 `UpdateCompanionOffsets` (100)<br>내부 람다 1개 분리<br>추가 `ResolveBlockedSpace`, `OffsetSideGroup`, `MoveCompanionSlot` | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [TopBarFinder.cpp](../native/src/dock/TopBarFinder.cpp) | 분리 `ReserveFinder` (51)<br>추가 `StartFinderAnimation` | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [TopBarFixed.cpp](../native/src/dock/TopBarFixed.cpp) | 분리 `UpdateFixedWings` (68)<br>추가 `UpdateWingWindow`<br>이름 명확화 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [TopBarFixedChecks.cpp](../native/src/dock/TopBarFixedChecks.cpp) | 분리 `CheckFixedControls` (92)<br>추가 `CheckWingOverlap`, `CheckFixedSource`, `CheckStatusRoute` 외 1개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [TopBarFullscreenChecks.cpp](../native/src/dock/TopBarFullscreenChecks.cpp) | 분리 `CheckFullscreenScene` (121)<br>추가 `CreateFullscreenSource`, `CheckFullscreenExit`, `CheckFullscreenInput` 외 4개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [TopBarHomeNotices.cpp](../native/src/dock/TopBarHomeNotices.cpp) | 분리 `MeasureHomeNotices` (58), `DrawHomeNotices` (56)<br>추가 `CountHomeRows`, `DrawHomeNoticeRow`<br>이름 명확화 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [TopBarHomeStack.cpp](../native/src/dock/TopBarHomeStack.cpp) | 분리 `SyncHomeStack` (45), `DrawHomeStack` (64)<br>추가 `SyncSourceOrder`, `DrawStackItem`<br>이름 명확화 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [TopBarInlineNotice.cpp](../native/src/dock/TopBarInlineNotice.cpp) | 분리 `InlineMessage` (41)<br>추가 `OpenInlineApp`<br>이름 명확화 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [TopBarLiveChecks.cpp](../native/src/dock/TopBarLiveChecks.cpp) | 분리 `CheckLiveCards` (111)<br>추가 `CheckRetainedSource`, `CheckClockSources`, `CheckDexTimer` | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [TopBarOutputChecks.cpp](../native/src/dock/TopBarOutputChecks.cpp) | 분리 `CheckOutput` (88)<br>추가 `CheckExistingAudioRoute`, `CheckOutputCard` | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [TopBarPowerChecks.cpp](../native/src/dock/TopBarPowerChecks.cpp) | 분리 `CheckPower` (151)<br>추가 `CheckRestoredBattery`, `SavePowerFrame`, `FinishTopPowerReport` 외 8개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [TopBarReference.cpp](../native/src/dock/TopBarReference.cpp) | 분리 `LayoutReference` (60), `ShowReferenceHome` (51), `DrawReferenceHome` (137), `ReferenceHomeMessage` (205)<br>내부 람다 1개 분리<br>추가 `ArrangeReferenceSlots`, `AnimateReferenceHome`, `DrawHomeFrame` 외 17개<br>이름 명확화 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [TopBarSourceChecks.cpp](../native/src/dock/TopBarSourceChecks.cpp) | 분리 `CheckSourceSatellites` (131)<br>추가 `CheckSatelliteDrop`, `CheckSatelliteFaces`, `CheckSatelliteMotion` 외 2개<br>이름 명확화 | 모든 이전 영역을 비교한 뒤 현재 영역을 한 번만 추가하는 순서를 표시 | 낮음 |
| [TopBarSourceDrag.cpp](../native/src/dock/TopBarSourceDrag.cpp) | 분리 `SourcePointer` (70)<br>추가 `MoveDraggedSource`, `HitTestSource`, `StopSourceDrag`<br>이름 명확화 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [TopBarSources.cpp](../native/src/dock/TopBarSources.cpp) | 분리 `LayoutSatellites` (82)<br>추가 `PlaceSatellite`, `CreateSatelliteFace`, `PaintSatellite` 외 1개<br>이름 명확화 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [TrayPanel.cpp](../native/src/dock/TrayPanel.cpp) | 분리 `Present` (43), `Render` (43), `Message` (138)<br>내부 람다 1개 분리<br>추가 `AnimateTray`, `DrawTrayImages`, `ReleaseSession` 외 6개<br>이름 명확화 | 아이콘 렌더링과 팝업 애니메이션을 구분 | 중간 |
| [TrayPanel.h](../native/src/dock/TrayPanel.h) | 선언 `DrawTrayImages`, `ReleaseSession`, `UpdateTrayItems` 외 6개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [WidgetPlacementChecks.cpp](../native/src/dock/WidgetPlacementChecks.cpp) | 분리 `CheckPlacement` (304)<br>추가 `CheckWorldReversal`, `PrepareWorldFixture`, `CheckFocusRegion` 외 7개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [WindowDrop.cpp](../native/src/dock/WindowDrop.cpp) | 분리 `Update` (55), `ArrangeWindowTo` (57)<br>추가 `PlanDropArea`, `AnimateWindowDrop`<br>이름 명확화 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 높음 |
| [WindowDrop.h](../native/src/dock/WindowDrop.h) | 선언 `PlanDropArea`<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [WindowPreview.cpp](../native/src/dock/WindowPreview.cpp) | 분리 `Rebuild` (67), `UpdateThumbnails` (43), `Render` (54), `Message` (80)<br>내부 람다 2개 분리<br>추가 `BuildPreviewPage`, `ApplyThumbnailProperties`, `DrawPreviewTile` 외 3개<br>이름 명확화 | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |
| [WindowPreview.h](../native/src/dock/WindowPreview.h) | 선언 `BuildPreviewPage`, `ApplyThumbnailProperties`, `DrawPreviewTile` 외 4개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [WindowPreviewMotion.cpp](../native/src/dock/WindowPreviewMotion.cpp) | 분리 `StartMorph` (59)<br>추가 `MatchMorphBounds` | 위치 계산과 표시·입력 동작의 변경 범위를 축소 | 중간 |

### 렌더링과 프레임 처리 · 5개

| 파일 | 무엇을 바꿨는지 | 이유 | 위험도 |
| --- | --- | --- | --- |
| [FrameClock.cpp](../native/src/gfx/FrameClock.cpp) | 분리 `Tick` (52), `RunMessageLoop` (46)<br>추가 `AdvanceActiveSteps`, `DispatchTimedMessage`<br>지연 그리기가 끝날 때까지 단계 복사본 유지 | 프레임 진행과 지연 그리기를 구분하고 콜백 복사본을 그리기 완료까지 유지 | 높음 |
| [FrameClock.h](../native/src/gfx/FrameClock.h) | 선언 `AdvanceActiveSteps` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [Surface.cpp](../native/src/gfx/Surface.cpp) | 분리 `Surface` (43), `Procedure` (41)<br>추가 `CreateSurfaceWindow`, `ApplySuggestedBounds`<br>이름 명확화 | 프레임 실행 순서와 그래픽 자원 수명을 확인 | 높음 |
| [Surface.h](../native/src/gfx/Surface.h) | 선언 `ApplySuggestedBounds`, `CreateSurfaceWindow`, `CheckCardColor` 외 8개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [SurfaceQualityChecks.cpp](../native/src/gfx/SurfaceQualityChecks.cpp) | 분리 `CheckQuality` (197)<br>추가 `CheckCardColor`, `CheckSurfaceDpi`, `CheckNativePane` 외 6개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |

### 아일랜드 · 10개

| 파일 | 무엇을 바꿨는지 | 이유 | 위험도 |
| --- | --- | --- | --- |
| [Island.cpp](../native/src/island/Island.cpp) | 분리 `Rearrange` (41), `Message` (133), `Press` (134), `Present` (50), `Render` (76)<br>내부 람다 1개 분리<br>추가 `MeasureIslandContent`, `RefreshIslandSurface`, `UpdateContentKind` 외 14개<br>이름 명확화 | 표시 상태별 분기와 제스처 처리를 구분 | 높음 |
| [Island.h](../native/src/island/Island.h) | 선언 `MeasureIslandContent`, `RefreshIslandSurface`, `UpdateContentKind` 외 56개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [IslandDeck.cpp](../native/src/island/IslandDeck.cpp) | 분리 `DrawDeckCaption` (43), `RenderDeck` (86)<br>추가 `CacheDeckCaption`, `PaintDeckDepth`, `RestoreDeckSource` | 표시 상태별 분기와 제스처 처리를 구분 | 중간 |
| [IslandGestures.cpp](../native/src/island/IslandGestures.cpp) | 분리 `GestureMessage` (74)<br>추가 `TrackHeldContent`, `ApplyGestureScale`<br>이름 명확화 | 표시 상태별 분기와 제스처 처리를 구분 | 중간 |
| [IslandMac.cpp](../native/src/island/IslandMac.cpp) | 분리 `DrawLevel` (57), `DrawMediaCard` (83), `DrawActivityCard` (46)<br>추가 `BlendLevelColors`, `DrawLevelTrack`, `DrawMediaTip` 외 2개 | 표시 상태별 분기와 제스처 처리를 구분 | 중간 |
| [IslandOrderChecks.cpp](../native/src/island/IslandOrderChecks.cpp) | 분리 `CheckOrder` (120)<br>추가 `CheckIslandThumbnail`, `CheckCompactIsland`, `CheckQueuedOrder` | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [IslandPill.cpp](../native/src/island/IslandPill.cpp) | 분리 `RenderPill` (63), `PillCompact` (48), `DrawDashboard` (106), `PressDashboard` (56), `PillHover` (55)<br>추가 `DrawPillContent`, `DrawCompactItem`, `DrawDashboardNotes` 외 4개<br>이름 명확화 | 표시 상태별 분기와 제스처 처리를 구분 | 중간 |
| [IslandReferenceChecks.cpp](../native/src/island/IslandReferenceChecks.cpp) | 분리 `CheckReference` (247)<br>추가 `CheckBookSymbol`, `CheckDeckCaching`, `MakeNotificationRow` 외 12개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [IslandSafeArea.cpp](../native/src/island/IslandSafeArea.cpp) | 분리 `UpdateSafeArea` (64)<br>추가 `UpdateCurtainBounds` | 표시 상태별 분기와 제스처 처리를 구분 | 중간 |
| [IslandSquircle.cpp](../native/src/island/IslandSquircle.cpp) | 분리 `RenderSquircle` (112), `SquircleCard` (91)<br>추가 `DrawCurrentSource`, `DrawSquircleContent`, `RenderWholeSquircle` 외 3개<br>이름 명확화 | 표시 상태별 분기와 제스처 처리를 구분 | 중간 |

### 시작 메뉴와 패널 · 57개

| 파일 | 무엇을 바꿨는지 | 이유 | 위험도 |
| --- | --- | --- | --- |
| [ActivityChips.cpp](../native/src/launcher/ActivityChips.cpp) | 분리 `Refresh` (132), `LayoutChips` (221), `PlaceWindow` (41), `Paint` (414), `AnimateCard` (55), `StepMotions` (100), `Message` (287)<br>내부 람다 2개 분리<br>추가 `CollectChipMedia`, `ReadChipOrder`, `ReconcileRunningItems` 외 54개<br>이름 명확화<br>미사용 지역 변수 right 삭제 | 칩 배치, 펼침과 접힘, 그리기 완료 시 알림 시점을 구분 | 높음 |
| [ActivityChips.h](../native/src/launcher/ActivityChips.h) | 선언 `StepCardSpring`, `RemoveDepartedChips`, `StepChipAppearance` 외 57개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [ActivityClockChecks.cpp](../native/src/launcher/ActivityClockChecks.cpp) | 분리 `CheckClock` (103)<br>추가 `CheckChipRefresh`, `CheckClockBox`, `CheckClockRelease` | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [ActivityOutputChecks.cpp](../native/src/launcher/ActivityOutputChecks.cpp) | 분리 `CheckActivityOutput` (141)<br>추가 `CheckOutputSource`, `CheckStaleLease`, `SetOutputFixture` 외 2개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [AppDrawer.cpp](../native/src/launcher/AppDrawer.cpp) | 분리 `Content` (85), `Pressed` (43)<br>추가 `DrawAppColumns`, `DrawDrawerHeader`, `HandleDrawerAction`<br>이름 명확화 | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [AppDrawer.h](../native/src/launcher/AppDrawer.h) | 선언 `DrawAppColumns`, `DrawDrawerHeader`, `HandleDrawerAction` 외 2개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [AppDrawerReference.cpp](../native/src/launcher/AppDrawerReference.cpp) | 분리 `DrawReferenceGrid` (68)<br>추가 `DrawReferenceCell`, `DrawReferenceColumns`<br>이름 명확화 | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [AppMenu.cpp](../native/src/launcher/AppMenu.cpp) | 분리 `RunAppMenu` (57)<br>추가 `ExecuteAppMenuChoice` | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [AppUninstall.cpp](../native/src/launcher/AppUninstall.cpp) | 분리 `FindUninstallCommand` (42)<br>추가 `FindUninstallEntry` | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [BudsPopup.cpp](../native/src/launcher/BudsPopup.cpp) | 분리 `Picture` (53), `Show` (43), `Present` (55), `Paint` (56)<br>내부 람다 2개 분리<br>추가 `RenderBudsPicture`, `ReadBluetoothEntry`, `PlaceBudsPopup` 외 2개<br>이름 명확화 | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [BudsPopup.h](../native/src/launcher/BudsPopup.h) | 선언 `ReadBluetoothEntry`, `PlaceBudsPopup`, `DrawModelBitmap` 외 3개 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [BudsPopupChecks.cpp](../native/src/launcher/BudsPopupChecks.cpp) | 분리 `Check` (73)<br>추가 `CheckSyntheticBuds`, `CheckRetainedModel` | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [CalendarOriginChecks.cpp](../native/src/launcher/CalendarOriginChecks.cpp) | 분리 `CheckTopOrigin` (91)<br>추가 `CheckAnimatedCalendar`, `ReadCalendarFrame`, `CheckInstantCalendar` 외 2개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [CalendarPanel.cpp](../native/src/launcher/CalendarPanel.cpp) | 분리 `Content` (76)<br>내부 람다 1개 분리<br>추가 `DrawCalendarCell`, `DrawCalendarGrid`<br>이름 명확화 | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [CalendarPanel.h](../native/src/launcher/CalendarPanel.h) | 선언 `CheckAnimatedCalendar`, `ReadCalendarFrame`, `CheckInstantCalendar` 외 4개 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [DetailOutputReference.cpp](../native/src/launcher/DetailOutputReference.cpp) | 분리 `DrawReferenceOutput` (120)<br>추가 `DrawOutputSummary`, `DrawOutputSlider`, `DrawOutputList`<br>이름 명확화 | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [DetailPanel.cpp](../native/src/launcher/DetailPanel.cpp) | 분리 `CheckHomeGeometry` (44), `Load` (46), `Lines` (129), `Content` (340), `Pointer` (49), `Pressed` (108), `Extra` (150)<br>내부 람다 1개 분리<br>추가 `CheckHomeFrame`, `LoadSamsungApp`, `AddLevelText` 외 42개<br>이름 명확화 | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [DetailPanel.h](../native/src/launcher/DetailPanel.h) | 선언 `CheckOutputSource`, `CheckStaleLease`, `SetOutputFixture` 외 51개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [DetailReference.cpp](../native/src/launcher/DetailReference.cpp) | 분리 `DrawReferenceConnection` (46)<br>추가 `DrawRescanControl` | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [FluidUnfold.cpp](../native/src/launcher/FluidUnfold.cpp) | 분리 `Frame` (87)<br>추가 `ApplyArrivalShape`, `UpdatePanelShape`<br>이름 명확화<br>미사용 지역 변수 base 삭제 | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [FluidUnfold.h](../native/src/launcher/FluidUnfold.h) | 선언 `ApplyArrivalShape`, `UpdatePanelShape` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [FolderMenu.cpp](../native/src/launcher/FolderMenu.cpp) | 분리 `RunTileMenu` (59)<br>추가 `ApplyTileMenuChoice` | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [Hud.cpp](../native/src/launcher/Hud.cpp) | 분리 `Show` (41)<br>추가 `PlaceHudOnScreen` | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [Hud.h](../native/src/launcher/Hud.h) | 선언 `PlaceHudOnScreen` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [LauncherField.cpp](../native/src/launcher/LauncherField.cpp) | 분리 `Draw` (42)<br>추가 `DrawSearchText` | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [LauncherField.h](../native/src/launcher/LauncherField.h) | 선언 `DrawSearchText` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [LauncherPanel.cpp](../native/src/launcher/LauncherPanel.cpp) | 분리 `Place` (109), `DrawGlass` (45), `BeginUnfold` (60), `OpenReplacing` (47), `Open` (142), `Close` (63), `HideNow` (42), `StepMotion` (96), `StepArrival` (61), `DrawOrb` (53), `Element` (98), `Message` (165)<br>추가 `FindStatusAnchor`, `ResolveReplacementScreen`, `TrackPanelScreen` 외 38개<br>이름 명확화 | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 높음 |
| [LauncherPanel.h](../native/src/launcher/LauncherPanel.h) | 선언 `DrawTimedOrb`, `CreateElementShape`, `ResolveElementRect` 외 40개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [LinkedAppsChecks.cpp](../native/src/launcher/LinkedAppsChecks.cpp) | 분리 `CheckConnections` (114)<br>추가 `CheckQuickShare`, `CheckWorkerLifetime`, `CheckLogTail` | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [LoadingChecks.cpp](../native/src/launcher/LoadingChecks.cpp) | 분리 `CheckLoading` (81)<br>추가 `CheckLoadingRing`, `ExerciseLoadingFixture` | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [NoticeBanners.cpp](../native/src/launcher/NoticeBanners.cpp) | 분리 `Show` (61), `Paint` (70), `Animate` (50), `CheckHomeRoute` (73)<br>추가 `PrepareBanner`, `PaintBannerFace`, `PaintBannerIcon` 외 4개<br>이름 명확화 | 면과 테두리 그리기의 독립적인 조건을 명확히 표시 | 중간 |
| [NoticeBanners.h](../native/src/launcher/NoticeBanners.h) | 선언 `PrepareBanner`, `PaintBannerFace`, `PaintBannerIcon` 외 4개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [NoticePanel.cpp](../native/src/launcher/NoticePanel.cpp) | 분리 `Content` (144), `Pressed` (81), `Extra` (97)<br>내부 람다 1개 분리<br>추가 `DrawNoticeTime`, `DrawNoticeGroups`, `DrawNoticeTone` 외 9개<br>이름 명확화 | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [NoticePanel.h](../native/src/launcher/NoticePanel.h) | 선언 `DrawNoticeTime`, `DrawNoticeGroups`, `DrawNoticeTone` 외 10개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [NoticeSwipe.cpp](../native/src/launcher/NoticeSwipe.cpp) | 분리 `SwipePointer` (54)<br>추가 `UpdateSwipeDrag` | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [NowBar.cpp](../native/src/launcher/NowBar.cpp) | 분리 `FitAlone` (54), `Refresh` (170), `DockLine` (53), `Retarget` (70), `Place` (109), `Paint` (250), `Message` (218)<br>내부 람다 3개 분리<br>추가 `FitPopupCover`, `UpdateDeparture`, `MeasureFoldedBox` 외 31개<br>이름 명확화 | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [NowBar.h](../native/src/launcher/NowBar.h) | 선언 `FitPopupCover`, `UpdateDeparture`, `MeasureFoldedBox` 외 49개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [NowBarOrderChecks.cpp](../native/src/launcher/NowBarOrderChecks.cpp) | 분리 `CheckOrder` (120)<br>추가 `CheckAnimatedExpansion`, `SampleCoverPhase`, `CheckInitialCover` 외 1개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [NowBarReferenceChecks.cpp](../native/src/launcher/NowBarReferenceChecks.cpp) | 분리 `CheckReference` (253)<br>추가 `CheckInterruptedOpen`, `CheckInteractiveMotion`, `SetReferenceStyle` 외 11개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [Overview.cpp](../native/src/launcher/Overview.cpp) | 분리 `Pack` (46), `Read` (48), `Render` (131), `Execute` (43), `Message` (100)<br>내부 람다 1개 분리<br>추가 `FitWindowBoxes`, `ArrangeRows`, `ReadDesktopPage` 외 10개<br>이름 명확화 | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [Overview.h](../native/src/launcher/Overview.h) | 선언 `ReadDesktopPage`, `DrawOverviewCard`, `DrawWindowImage` 외 8개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [QuickClassic.cpp](../native/src/launcher/QuickClassic.cpp) | 분리 `DrawClassic` (144)<br>추가 `DrawClassicConnections`, `DrawClassicVolume`, `DrawClassicSliderSection` 외 4개 | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [QuickEdit.cpp](../native/src/launcher/QuickEdit.cpp) | 분리 `DrawPicker` (65), `EditPointer` (58)<br>추가 `DrawPickerSearch`, `HandleToggleDrag` | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [QuickPanel.cpp](../native/src/launcher/QuickPanel.cpp) | 분리 `Content` (123), `DrawBoard` (50), `DrawToggles` (98), `Shortcut` (45), `Pressed` (135), `Pointer` (48), `Wheel` (46), `Extra` (122)<br>추가 `DrawFooterPill`, `PlaceQuickFooter`, `DrawMiddleAction` 외 23개<br>이름 명확화<br>미사용 Argb 삭제 | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [QuickPanel.h](../native/src/launcher/QuickPanel.h) | 선언 `CheckQuickShare`, `CheckWorkerLifetime`, `CheckLogTail` 외 35개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [ReferenceShellChecks.cpp](../native/src/launcher/ReferenceShellChecks.cpp) | 분리 `SafeArea` (80), `OverviewMotion` (54)<br>추가 `CheckMaximizedTarget`, `CheckIslandInsets`, `CheckOverviewCache` | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [ReferenceUiChecks.cpp](../native/src/launcher/ReferenceUiChecks.cpp) | 분리 `Run` (553)<br>추가 `CheckWifiPage`, `CheckFinderSelection`, `CheckQuickLayout` 외 25개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [SearchPanel.cpp](../native/src/launcher/SearchPanel.cpp) | 분리 `LayoutCards` (147), `Content` (237), `Navigate` (44), `Extra` (45)<br>추가 `LayoutCardRows`, `PlaceCardLabels`, `PlaceCardPictures` 외 17개<br>이름 명확화 | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [SearchPanel.h](../native/src/launcher/SearchPanel.h) | 선언 `LayoutCardRows`, `PlaceCardLabels`, `PlaceCardPictures` 외 26개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [SearchReferenceChecks.cpp](../native/src/launcher/SearchReferenceChecks.cpp) | 분리 `CheckCompanionPalette` (149)<br>추가 `CaptureSearchInk`, `PumpSearchFrames`, `CheckSearchOrigin` 외 6개<br>이름 명확화 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [StartMenu.cpp](../native/src/launcher/StartMenu.cpp) | 분리 `Content` (110), `DrawPhone` (116), `Pressed` (95)<br>추가 `DrawStartHeader`, `DrawFolderBack`, `DrawUserFooter` 외 8개<br>이름 명확화 | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [StartMenu.h](../native/src/launcher/StartMenu.h) | 선언 `DrawStartHeader`, `DrawFolderBack`, `DrawUserFooter` 외 9개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [StartMenuChecks.cpp](../native/src/launcher/StartMenuChecks.cpp) | 분리 `CheckPhoneSetting` (73)<br>추가 `CheckPhoneRow` | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [StashPanel.cpp](../native/src/launcher/StashPanel.cpp) | 분리 `Message` (81)<br>추가 `InvokeStashAction`, `MoveStashFile`<br>이름 명확화 | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [StashPanel.h](../native/src/launcher/StashPanel.h) | 선언 `InvokeStashAction`, `MoveStashFile`<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [Switcher.cpp](../native/src/launcher/Switcher.cpp) | 분리 `Arrange` (62), `Render` (69), `Message` (56), `CheckMotion` (58)<br>내부 람다 2개 분리<br>추가 `ShapeSwitcher`, `DrawSwitcherTile`, `SelectSwitcherItem` 외 1개<br>이름 명확화 | 패널 상태별 분기와 그리기·입력 처리의 경계를 정리 | 중간 |
| [Switcher.h](../native/src/launcher/Switcher.h) | 선언 `ShapeSwitcher`, `DrawSwitcherTile`, `SelectSwitcherItem` 외 1개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |

### 검색 · 5개

| 파일 | 무엇을 바꿨는지 | 이유 | 위험도 |
| --- | --- | --- | --- |
| [RecentApps.cpp](../native/src/search/RecentApps.cpp) | 분리 `Prepare` (48)<br>추가 `NormalizeRecentAlias` | 후보 선택과 결과 생성을 각각 검토 | 중간 |
| [RecentAppsChecks.cpp](../native/src/search/RecentAppsChecks.cpp) | 분리 `Check` (130)<br>추가 `CheckStandaloneApps`, `CheckShellAliases`, `CheckUnknownSchema` 외 3개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [SearchCommand.cpp](../native/src/search/SearchCommand.cpp) | 분리 `CheckCommands` (57)<br>추가 `CheckCommandResult`<br>이름 명확화 | 후보 선택과 결과 생성을 각각 검토 | 중간 |
| [SearchData.cpp](../native/src/search/SearchData.cpp) | 분리 `FindFiles` (59)<br>추가 `AddMatchingFile`<br>미사용 Escape 삭제 | 후보 선택과 결과 생성을 각각 검토 | 중간 |
| [SettingsCatalog.cpp](../native/src/search/SettingsCatalog.cpp) | 분리 `Build` (87)<br>추가 `AppendCommonSettings`, `AppendWindowsSettings`, `AppendAccessibilityAndRecovery` 외 2개 | 후보 선택과 결과 생성을 각각 검토 | 중간 |

### 설정 · 16개

| 파일 | 무엇을 바꿨는지 | 이유 | 위험도 |
| --- | --- | --- | --- |
| [IconStudio.cpp](../native/src/settings/IconStudio.cpp) | 분리 `Render` (122), `Save` (49), `Export` (45), `Message` (55)<br>내부 람다 1개 분리<br>추가 `DrawIconTrack`, `DrawIconEditor`, `DrawIconList` 외 4개<br>이름 명확화 | 항목 생성과 설정 반영을 따로 검토 | 중간 |
| [IconStudio.h](../native/src/settings/IconStudio.h) | 선언 `DrawIconTrack`, `DrawIconEditor`, `DrawIconList` 외 4개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [ServiceChecks.cpp](../native/src/settings/ServiceChecks.cpp) | 분리 `CheckServices` (68)<br>추가 `CheckNotificationService` | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [SettingsActions.cpp](../native/src/settings/SettingsActions.cpp) | 분리 `SettingsAction` (46)<br>추가 `ApplyWidgetAction` | 항목 생성과 설정 반영을 따로 검토 | 중간 |
| [SettingsArt.cpp](../native/src/settings/SettingsArt.cpp) | 분리 `VersionPreview` (52)<br>추가 `DrawVersionCard` | 항목 생성과 설정 반영을 따로 검토 | 중간 |
| [SettingsBlocks.cpp](../native/src/settings/SettingsBlocks.cpp) | 분리 `Cards` (47), `One` (42), `Chips` (48)<br>추가 `DrawTimeCard`, `DrawBlockText`, `DrawChipOptions`<br>이름 명확화 | 항목 생성과 설정 반영을 따로 검토 | 중간 |
| [SettingsBlocks.h](../native/src/settings/SettingsBlocks.h) | 선언 `DrawTimeCard`, `DrawBlockText`, `DrawChipOptions`<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [SettingsChecks.cpp](../native/src/settings/SettingsChecks.cpp) | 분리 `CheckStore` (69), `CheckRows` (187)<br>내부 람다 2개 분리<br>추가 `CheckOpenReader`, `CheckBlockKind`, `CheckWeatherPlace` 외 12개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [SettingsMotionChecks.cpp](../native/src/settings/SettingsMotionChecks.cpp) | 분리 `CheckMotion` (135)<br>추가 `CheckMotionSpeed`, `CheckSearchTransition`, `SaveSettingsFrame` 외 4개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [SettingsNavigation.cpp](../native/src/settings/SettingsNavigation.cpp) | 분리 `RefreshMatches` (78), `Left` (91), `Destinations` (54)<br>추가 `MatchSearchTerm`, `AddSearchHit`, `DrawNavigationRow` 외 2개 | 항목 생성과 설정 반영을 따로 검토 | 중간 |
| [SettingsNavigationChecks.cpp](../native/src/settings/SettingsNavigationChecks.cpp) | 분리 `ProbeNavigation` (143)<br>추가 `CheckVersionPreview`, `CheckRemovedService`, `FindControlBounds` 외 4개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [SettingsPages.cpp](../native/src/settings/SettingsPages.cpp) | 분리 `BarWidget` (53), `Desktop` (180), `Display` (91), `Widgets` (59), `Media` (225), `Hardware` (48), `About` (81), `Regroup` (101), `Organize` (105)<br>내부 람다 1개 분리<br>추가 `AddWidgetKinds`, `SaveIslandMode`, `AddDockEdgeRows` 외 23개<br>이름 명확화 | 항목 생성과 설정 반영을 따로 검토 | 중간 |
| [SettingsProbe.cpp](../native/src/settings/SettingsProbe.cpp) | 분리 `ProbeWindow` (116)<br>추가 `CheckPageScroll`, `CheckContrastCache`, `CheckFieldRadius` | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [SettingsWindow.cpp](../native/src/settings/SettingsWindow.cpp) | 분리 `Open` (46), `ProbeControls` (156), `Animate` (66), `Render` (43), `Message` (184)<br>내부 람다 1개 분리<br>추가 `RestorePageScroll`, `ProbeSearchSuggestions`, `ProbeTouchSlider` 외 16개<br>이름 명확화 | 항목 생성과 설정 반영을 따로 검토 | 중간 |
| [SettingsWindow.h](../native/src/settings/SettingsWindow.h) | 선언 `CheckMotionSpeed`, `CheckSearchTransition`, `SaveSettingsFrame` 외 37개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [SettingsWindowChecks.cpp](../native/src/settings/SettingsWindowChecks.cpp) | 분리 `CheckLowerWidgetPreferences` (53), `CheckWindow` (97)<br>추가 `CheckLowerWidgetVisibility`, `CaptureSettingsScene`, `CheckRetainedLayout` | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |

### Windows 셸 연동 · 15개

| 파일 | 무엇을 바꿨는지 | 이유 | 위험도 |
| --- | --- | --- | --- |
| [AppControl.cpp](../native/src/shell/AppControl.cpp) | 분리 `Message` (62)<br>추가 `TrackTrayUsage`, `DispatchShellControl`<br>이름 명확화 | 시스템 호출과 앱 상태 처리의 경계를 명확히 표시 | 높음 |
| [AppControl.h](../native/src/shell/AppControl.h) | 선언 `TrackTrayUsage`, `DispatchShellControl`<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [AppWindows.cpp](../native/src/shell/AppWindows.cpp) | 분리 `LaunchApp` (45)<br>추가 `LaunchResolvedApp` | 시스템 호출과 앱 상태 처리의 경계를 명확히 표시 | 중간 |
| [DataStore.cpp](../native/src/shell/DataStore.cpp) | 분리 `Save` (44), `MoveTile` (43), `ReconcileAppScreen` (43), `ApplyGroups` (54)<br>추가 `WriteDataFile`, `MoveTileInList`, `ReconcileFolderChildren` 외 1개 | 시스템 호출과 앱 상태 처리의 경계를 명확히 표시 | 중간 |
| [Icons.cpp](../native/src/shell/Icons.cpp) | 분리 `LoadRaw` (79), `TrimIconPadding` (48), `Get` (42)<br>추가 `DecodeIconBitmap`, `LoadFactoryImage`, `MeasureIconPadding` 외 1개 | 시스템 호출과 앱 상태 처리의 경계를 명확히 표시 | 중간 |
| [Icons.h](../native/src/shell/Icons.h) | 선언 `FindCachedBitmap` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [PackageIdentity.cpp](../native/src/shell/PackageIdentity.cpp) | 분리 `HandToShell` (53)<br>추가 `PassArgumentsToExplorer` | 시스템 호출과 앱 상태 처리의 경계를 명확히 표시 | 중간 |
| [PackageLogo.cpp](../native/src/shell/PackageLogo.cpp) | 분리 `PackageLogoFile` (58)<br>추가 `SelectLogoVariant` | 시스템 호출과 앱 상태 처리의 경계를 명확히 표시 | 중간 |
| [PhoneCompanion.cpp](../native/src/shell/PhoneCompanion.cpp) | 분리 `Parse` (92)<br>추가 `ParsePhoneRoutes`, `ReadPhoneConnection` | 시스템 호출과 앱 상태 처리의 경계를 명확히 표시 | 중간 |
| [Pins.cpp](../native/src/shell/Pins.cpp) | 분리 `TaskbarPins` (60)<br>추가 `ReadTaskbarLink` | 시스템 호출과 앱 상태 처리의 경계를 명확히 표시 | 중간 |
| [SamsungSelect.cpp](../native/src/shell/SamsungSelect.cpp) | 분리 `Check` (64)<br>추가 `CheckSelectionLayer` | 시스템 호출과 앱 상태 처리의 경계를 명확히 표시 | 중간 |
| [StartData.cpp](../native/src/shell/StartData.cpp) | 분리 `ReadRecentItems` (50)<br>추가 `ResolveRecentLinks` | 시스템 호출과 앱 상태 처리의 경계를 명확히 표시 | 중간 |
| [StartKey.cpp](../native/src/shell/StartKey.cpp) | 분리 `Switch` (52), `Hook` (56)<br>추가 `PostSwitchKey`, `TrackHeldKey`, `HandleTabChord` | 시스템 호출과 앱 상태 처리의 경계를 명확히 표시 | 높음 |
| [StartKey.h](../native/src/shell/StartKey.h) | 선언 `TrackHeldKey`, `HandleTabChord` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [WindowActivationChecks.cpp](../native/src/shell/WindowActivationChecks.cpp) | 분리 `Check` (150)<br>추가 `CheckBackgroundActivation`, `CheckFrameActivation`, `CheckSlowWindow` 외 1개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |

### 장치 및 서비스 · 30개

| 파일 | 무엇을 바꿨는지 | 이유 | 위험도 |
| --- | --- | --- | --- |
| [AppVolumes.cpp](../native/src/system/AppVolumes.cpp) | 분리 `AppVolumes` (55)<br>추가 `ReadVolumeControl` | Windows 응답·오류 경로와 상태 갱신을 구분 | 중간 |
| [AudioWatcher.cpp](../native/src/system/AudioWatcher.cpp) | 분리 `CheckCache` (47)<br>추가 `ExerciseCacheReader` | Windows 응답·오류 경로와 상태 갱신을 구분 | 높음 |
| [AudioWatcher.h](../native/src/system/AudioWatcher.h) | 선언 `ExerciseCacheReader` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [BluetoothDevices.cpp](../native/src/system/BluetoothDevices.cpp) | 분리 `ScanBluetooth` (63)<br>추가 `AddBluetoothDevice` | Windows 응답·오류 경로와 상태 갱신을 구분 | 중간 |
| [Brightness.cpp](../native/src/system/Brightness.cpp) | 분리 `Work` (44)<br>추가 `ApplyWantedBrightness` | Windows 응답·오류 경로와 상태 갱신을 구분 | 중간 |
| [DeviceLevels.cpp](../native/src/system/DeviceLevels.cpp) | 분리 `ReadConnectedLevelsNow` (82)<br>추가 `CollectBluetoothLevels`, `MatchLevelKey`, `MatchDeviceName` | Windows 응답·오류 경로와 상태 갱신을 구분 | 중간 |
| [DoNotDisturb.cpp](../native/src/system/DoNotDisturb.cpp) | 분리 `Work` (42)<br>추가 `UpdateQuietState` | Windows 응답·오류 경로와 상태 갱신을 구분 | 중간 |
| [LiveNotification.cpp](../native/src/system/LiveNotification.cpp) | 분리 `Parse` (53)<br>추가 `ReadLiveProgress`, `ReadToastName` | Windows 응답·오류 경로와 상태 갱신을 구분 | 중간 |
| [LiveNotification.h](../native/src/system/LiveNotification.h) | 선언 `ReadLiveProgress`, `ReadToastName` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [LiveNotificationWatch.cpp](../native/src/system/LiveNotificationWatch.cpp) | 분리 `Run` (54)<br>추가 `ConsumeNotificationEntry` | Windows 응답·오류 경로와 상태 갱신을 구분 | 중간 |
| [LiveNotificationWatch.h](../native/src/system/LiveNotificationWatch.h) | 선언 `ConsumeNotificationEntry` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [MediaSession.cpp](../native/src/system/MediaSession.cpp) | 분리 `ReadPlayback` (83), `ReadProperties` (88), `Attach` (63)<br>내부 람다 1개 분리<br>추가 `ReadPlaybackControls`, `ReadTimeline`, `ReadProperties` 외 4개 | Windows 응답·오류 경로와 상태 갱신을 구분 | 높음 |
| [NotificationActivation.cpp](../native/src/system/NotificationActivation.cpp) | 분리 `Parse` (42), `StoredText` (56)<br>추가 `ParseToastPayload`, `ReadStoredXml` | 알림 활성화 단계와 실패 시 반환 경로를 구분 | 높음 |
| [NotificationCenterRoute.cpp](../native/src/system/NotificationCenterRoute.cpp) | 분리 `Open` (60)<br>추가 `OpenNotificationRoot` | Windows 응답·오류 경로와 상태 갱신을 구분 | 중간 |
| [NotificationFeed.cpp](../native/src/system/NotificationFeed.cpp) | 분리 `ReadLogo` (43), `ReadPictures` (44), `ReadAll` (82)<br>내부 람다 1개 분리<br>추가 `ReadAppLogo`, `ResolvePictureEntry`, `ReadToastContent` 외 1개<br>이름 명확화 | 알림 수신과 상태 변경·해제 순서를 구분 | 높음 |
| [NotificationImages.cpp](../native/src/system/NotificationImages.cpp) | 분리 `Resolve` (46)<br>추가 `ResolveLocalImage` | Windows 응답·오류 경로와 상태 갱신을 구분 | 중간 |
| [OutputDeviceChecks.cpp](../native/src/system/OutputDeviceChecks.cpp) | 분리 `CheckOutputDevices` (208)<br>추가 `CheckMutedOutput`, `CheckDeviceProfiles`, `CheckOutputSymbols` 외 4개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [OutputDevices.cpp](../native/src/system/OutputDevices.cpp) | 분리 `OutputProfiles` (51), `Identify` (92)<br>추가 `AppendGenericOutputs`, `AppendSpeakerModels`, `AppendHeadsetModels` 외 3개 | Windows 응답·오류 경로와 상태 갱신을 구분 | 중간 |
| [PinnedTray.cpp](../native/src/system/PinnedTray.cpp) | 분리 `Run` (110)<br>추가 `ReconcileTrayEntry`, `HashTrayEntry`, `PerformTrayAction` 외 3개 | 작업 스레드의 항목 갱신과 게시 조건을 구분 | 높음 |
| [PinnedTray.h](../native/src/system/PinnedTray.h) | 선언 `CheckTrayNameChange`, `FinishTrayReport`, `CheckStalledTray` 외 5개 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [PinnedTrayRead.cpp](../native/src/system/PinnedTrayRead.cpp) | 분리 `Read` (69), `Activate` (48)<br>추가 `ReadElementBounds`, `ResolveTrayParent`, `InvokeTrayMenu`<br>이름 명확화 | Windows 응답·오류 경로와 상태 갱신을 구분 | 중간 |
| [Radios.cpp](../native/src/system/Radios.cpp) | 분리 `Radios` (52)<br>추가 `CollectRadios` | Windows 응답·오류 경로와 상태 갱신을 구분 | 중간 |
| [Radios.h](../native/src/system/Radios.h) | 선언 `CollectRadios` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [SamsungPerformance.cpp](../native/src/system/SamsungPerformance.cpp) | 분리 `Exchange` (45)<br>추가 `DecodePerformanceReply` | Windows 응답·오류 경로와 상태 갱신을 구분 | 중간 |
| [TrayIcons.cpp](../native/src/system/TrayIcons.cpp) | 분리 `Wake` (50), `Read` (55)<br>추가 `FindTrayWindow`, `ReadTrayItem` | Windows 응답·오류 경로와 상태 갱신을 구분 | 높음 |
| [TrayPixels.cpp](../native/src/system/TrayPixels.cpp) | 분리 `RemoveBackground` (77)<br>추가 `ClassifyBackground`, `FloodBackground` | Windows 응답·오류 경로와 상태 갱신을 구분 | 중간 |
| [Weather.cpp](../native/src/system/Weather.cpp) | 분리 `Locate` (42), `Parse` (49)<br>추가 `ReadLocation`, `ParseForecastTime`, `ReadWeatherRow` | Windows 응답·오류 경로와 상태 갱신을 구분 | 중간 |
| [Weather.h](../native/src/system/Weather.h) | 선언 `ParseForecastTime`, `ReadWeatherRow` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [WifiScan.cpp](../native/src/system/WifiScan.cpp) | 분리 `ReadNetworks` (44), `ScanWifi` (50), `ConnectWifi` (54)<br>추가 `AddWifiNetwork`, `WaitForWifiScan`, `ConnectNamedNetwork` | Windows 응답·오류 경로와 상태 갱신을 구분 | 중간 |
| [YouTubeArtwork.cpp](../native/src/system/YouTubeArtwork.cpp) | 분리 `Query` (46), `Download` (41)<br>추가 `QueryVideoRecord`, `ReadArtworkResponse` | Windows 응답·오류 경로와 상태 갱신을 구분 | 중간 |

### 공통 화면 구성 요소 · 35개

| 파일 | 무엇을 바꿨는지 | 이유 | 위험도 |
| --- | --- | --- | --- |
| [ArtworkPalette.cpp](../native/src/ui/ArtworkPalette.cpp) | 분리 `Read` (46)<br>추가 `SelectPaletteColor` | 좌표 계산·그리기·입력 처리 순서를 쉽게 검토 | 중간 |
| [ArtworkPalette.h](../native/src/ui/ArtworkPalette.h) | 선언 `SelectPaletteColor` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [BatteryPill.cpp](../native/src/ui/BatteryPill.cpp) | 분리 `DrawBatteryPill` (143)<br>추가 `DrawBatteryDigits`, `MakeChargeBrush`, `MeasureChargeBounds` 외 6개<br>BatteryPaint로 공통 상태 묶음 | 배터리와 데스크톱 전력 표시에 쓰는 공통 그리기 상태를 묶음 | 중간 |
| [BlurIn.cpp](../native/src/ui/BlurIn.cpp) | 분리 `Draw` (68)<br>추가 `DrawBlurLayer` | 좌표 계산·그리기·입력 처리 순서를 쉽게 검토 | 중간 |
| [BudsSymbol.cpp](../native/src/ui/BudsSymbol.cpp) | 분리 `Draw` (49)<br>추가 `LoadBudsSymbol` | 좌표 계산·그리기·입력 처리 순서를 쉽게 검토 | 중간 |
| [BudsSymbol.h](../native/src/ui/BudsSymbol.h) | 선언 `LoadBudsSymbol` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [Fluid.cpp](../native/src/ui/Fluid.cpp) | 분리 `Extract` (42)<br>추가 `WeighColorBuckets` | 좌표 계산·그리기·입력 처리 순서를 쉽게 검토 | 중간 |
| [FluidArrival.cpp](../native/src/ui/FluidArrival.cpp) | 분리 `Content` (46)<br>추가 `DrawArrivalSheet` | 좌표 계산·그리기·입력 처리 순서를 쉽게 검토 | 중간 |
| [FluidArrival.h](../native/src/ui/FluidArrival.h) | 선언 `DrawArrivalSheet` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [FluidLook.cpp](../native/src/ui/FluidLook.cpp) | 분리 `Membrane` (45)<br>추가 `BuildMembraneEdge`<br>미사용 지역 변수 middle 삭제 | 좌표 계산·그리기·입력 처리 순서를 쉽게 검토 | 중간 |
| [GlassMenu.cpp](../native/src/ui/GlassMenu.cpp) | 분리 `Message` (72), `Run` (70)<br>추가 `PressMenuRow`, `TrackMenuLevel`, `OpenPendingSubmenu` 외 2개 | 좌표 계산·그리기·입력 처리 순서를 쉽게 검토 | 중간 |
| [Glyphs.cpp](../native/src/ui/Glyphs.cpp) | 분리 `SvgPath` (74), `Draw` (391)<br>추가 `ReadPathCommand`, `ReadPathNumber`, `DrawCheckMark` 외 20개<br>이름 명확화 | 좌표 계산·그리기·입력 처리 순서를 쉽게 검토 | 중간 |
| [IconShape.cpp](../native/src/ui/IconShape.cpp) | 분리 `RenderTile` (46)<br>추가 `RenderIconLight` | 좌표 계산·그리기·입력 처리 순서를 쉽게 검토 | 중간 |
| [IconShapeChecks.cpp](../native/src/ui/IconShapeChecks.cpp) | 분리 `Check` (203)<br>추가 `CheckIconCorners`, `CheckAutomaticFolder`, `CheckIconRequest` 외 4개 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [LiveActivityView.cpp](../native/src/ui/LiveActivityView.cpp) | 분리 `Icon` (66), `BudsPicture` (47), `BudsCard` (129), `ExternalCard` (86), `ClockCard` (52)<br>추가 `ResolveActivityArtwork`, `FindBudsArtworkBounds`, `DrawBudsArt` 외 5개 | 좌표 계산·그리기·입력 처리 순서를 쉽게 검토 | 중간 |
| [LiveSourceView.cpp](../native/src/ui/LiveSourceView.cpp) | 분리 `SourceCard` (56)<br>추가 `DrawSourceActions`, `DrawSourceBar` | 활동별로 필요한 표시와 명령을 구분 | 중간 |
| [Loc.cpp](../native/src/ui/Loc.cpp) | 분리 `Join` (42)<br>추가 `JoinTimeUnits` | 좌표 계산·그리기·입력 처리 순서를 쉽게 검토 | 중간 |
| [Marquee.cpp](../native/src/ui/Marquee.cpp) | 분리 `Draw` (59)<br>추가 `DrawScrollingText` | 좌표 계산·그리기·입력 처리 순서를 쉽게 검토 | 중간 |
| [Marquee.h](../native/src/ui/Marquee.h) | 선언 `DrawScrollingText`, `ExerciseTitleCache` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [MarqueeChecks.cpp](../native/src/ui/MarqueeChecks.cpp) | 분리 `CheckCache` (47)<br>추가 `ExerciseTitleCache` | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [MediaArtworkChecks.cpp](../native/src/ui/MediaArtworkChecks.cpp) | 분리 `CheckArtwork` (74)<br>추가 `RenderArtworkFixture`, `CheckLargeArtwork` | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [MediaCard.cpp](../native/src/ui/MediaCard.cpp) | 분리 `Draw` (279), `DrawRippleSurface` (46)<br>추가 `DrawCoverSymbol`, `PrepareWave`, `DrawTimelineLeg` 외 19개<br>이름 명확화<br>PlayerFrame과 PlayerRows로 인자 묶음 | 미디어 카드의 프레임과 행 좌표를 묶어 긴 인자 목록을 줄임 | 중간 |
| [MediaCard.h](../native/src/ui/MediaCard.h) | 선언 `RenderArtworkFixture`, `CheckLargeArtwork`, `DrawCoverSymbol` 외 23개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [MediaCardClassic.cpp](../native/src/ui/MediaCardClassic.cpp) | 분리 `DrawClassic` (85)<br>추가 `DrawClassicRoute`, `DrawClassicControl`<br>이름 명확화 | 좌표 계산·그리기·입력 처리 순서를 쉽게 검토 | 중간 |
| [MediaLogo.h](../native/src/ui/MediaLogo.h) | 선언 `DrawLogoGallery`, `CheckMissingLogo` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [MediaLogoChecks.cpp](../native/src/ui/MediaLogoChecks.cpp) | 분리 `Check` (73)<br>추가 `DrawLogoGallery`, `CheckMissingLogo` | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [OutputIcons.cpp](../native/src/ui/OutputIcons.cpp) | 분리 `Draw` (42)<br>추가 `DrawOutputSymbol` | 좌표 계산·그리기·입력 처리 순서를 쉽게 검토 | 중간 |
| [PillSlider.cpp](../native/src/ui/PillSlider.cpp) | 분리 `DrawGlassSlider` (67)<br>추가 `DrawGlassTrack`, `DrawGlassThumb` | 좌표 계산·그리기·입력 처리 순서를 쉽게 검토 | 중간 |
| [Refraction.cpp](../native/src/ui/Refraction.cpp) | 분리 `Still` (74)<br>추가 `SampleRim`, `ApplyVibrance`, `BlendPixelWeights` 외 2개<br>이름 명확화 | 좌표 계산·그리기·입력 처리 순서를 쉽게 검토 | 중간 |
| [Style.cpp](../native/src/ui/Style.cpp) | 분리 `Reload` (41)<br>추가 `ReadMotionSettings` | 좌표 계산·그리기·입력 처리 순서를 쉽게 검토 | 중간 |
| [TextField.cpp](../native/src/ui/TextField.cpp) | 분리 `Message` (109), `Draw` (57)<br>추가 `HandleComposition`, `HandleTextCharacter`, `ApplyCaretMove` 외 3개<br>이름 명확화 | 좌표 계산·그리기·입력 처리 순서를 쉽게 검토 | 중간 |
| [TextField.h](../native/src/ui/TextField.h) | 선언 `HandleComposition`, `HandleTextCharacter`, `ApplyCaretMove` 외 3개<br>이름 명확화 | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |
| [TouchChecks.cpp](../native/src/ui/TouchChecks.cpp) | 분리 `CheckTouch` (184)<br>내부 람다 1개 분리<br>추가 `CheckHeldDrag`, `SendHeldPointer`, `MakeTouchSample` 외 6개<br>이름 명확화 | 검사 준비·동작·결과 확인을 나눠 실패 지점을 추적 | 낮음 |
| [TouchInput.cpp](../native/src/ui/TouchInput.cpp) | 분리 `Feed` (76)<br>추가 `EmitLastSample`, `ResolveTouchMode` | 좌표 계산·그리기·입력 처리 순서를 쉽게 검토 | 중간 |
| [TouchInput.h](../native/src/ui/TouchInput.h) | 선언 `EmitLastSample`, `ResolveTouchMode` | 관련 구현에서만 쓰는 보조 함수의 선언을 정리 | 낮음 |

### 독립 테스트 · 2개

| 파일 | 무엇을 바꿨는지 | 이유 | 위험도 |
| --- | --- | --- | --- |
| [CompanionHomeControls.cpp](../native/tests/CompanionHomeControls.cpp) | 분리 `main` (53)<br>추가 `CheckScaleAndRoutes`, `CheckRevealProgress`, `CheckSliders` 외 1개<br>이름 명확화 | 배치·배율·슬라이더·전환 조건별 오류 코드와 성공 반환을 명시 | 중간 |
| [MaximizedSafeArea.cpp](../native/tests/MaximizedSafeArea.cpp) | 분리 `main` (51)<br>추가 `CheckClientBounds`, `CheckOwnedWindow`, `CheckScopeAndAttempts` 외 1개<br>이름 명확화<br>Check의 v를 passed로 변경 | 영역 등록, 재시도, 실제 테스트 창의 위치 검증을 구분 | 중간 |

### 변경 기록

| 파일 | 무엇을 바꿨는지 | 이유 | 위험도 |
| --- | --- | --- | --- |
| [HANDOFF.md](HANDOFF.md) | 작업 범위, 삭제 전 목록, 중간 실패와 검증 경로 | 같은 체크아웃에서 후속 작업을 이어갈 수 있게 기록 | 낮음 |
| [VALIDATION.md](../VALIDATION.md) | 전후 실행 파일 해시, 검사 결과와 미검증 범위 | 재검증할 때 각 빌드와 결과를 식별 | 낮음 |
| 이 문서 | 변경 파일과 원래 함수, 이유와 위험도 | 파일별 검토와 위험도별 검토 지원 | 낮음 |

<details>
<summary>위 표에서 생략한 내부 함수와 선언 이름</summary>

| 파일 | 네 번째 이후의 이름 |
| --- | --- |
| [PanelProbe.cpp](../native/src/PanelProbe.cpp) | `CheckFlightCorners`, `CheckSourceRemoval`, `CheckKeyedRoutes`, `PlaceFlightChips`, `ConfigureFlightIsland`, `MakeFlightActivity`, `BuildFlightRoutes`, `ExerciseWindowFlights`, `ExerciseIslandActivities`, `ExerciseLaunchAnimation`, `ExerciseLiveChips`, `DescribeChipRow`, `ExerciseDockDisplays`, `ExerciseFullscreenMedia`, `SamplePanelMemory`, `CaptureNotificationPanel`, `CheckConnectionPanel`, `CaptureWindowPreviews`, `CheckQuickPanel`, `CaptureTrayPanel`, `CaptureQuickPages`, `SamplePanelPower`, `CheckPanelPins`, `CaptureBluetoothDetails`, `CheckSearchResults`, `CheckNoticeStack`, `StressPanels`, `CapturePowerDetails`, `CaptureSoundDetails`, `CaptureWifiScan`, `CheckDrawerRecents`, `CheckAppArrivals`, `RunPanelScenarios` |
| [ProbeCommands.cpp](../native/src/ProbeCommands.cpp) | `ProbeServices`, `ProbeStartPhone`, `ProbePinnedTray`, `ProbePowerCadence`, `ProbeNowbarReference`, `ProbeDockAlignment`, `ProbeClockControls`, `ProbeClockInspect`, `ProbePrism`, `ProbeLiveNotifications`, `ProbeIslandReference`, `ProbeActivityOutput`, `ProbeDockRowMotion`, `ProbeWorkArea`, `ProbeDisplayParts`, `ProbeCoreFeatures`, `ProbeAiSelect`, `ProbeLinkedApps`, `ProbeLoading`, `ProbeRecentApps`, `ProbeWidgetDisplays`, `ProbeDex`, `ProbeRenderQuality`, `ProbeMediaArt`, `ProbeMediaLogo`, `ProbeTopbarOutput`, `ProbeSourceSatellites`, `ProbeCompanionToastRoute`, `ProbeFixedCapsules`, `ProbeCompanion`, `ProbeTopbarArt`, `ProbeDockPower`, `ProbeTopbarPower`, `ProbeLiveCards`, `ProbeIcons`, `ProbeDesktopFeatures`, `ProbeTouch`, `ProbeOptions`, `ProbeNotice`, `CheckQuickOrder`, `CheckQuickLayout`, `CheckDockOrder`, `CheckTileOrder`, `CheckStartFolders`, `CheckSavedData`, `ProbeStartData`, `ProbeBuds`, `ProbeDockEdges`, `ProbeThreadLifetime`, `ProbeReferenceMotion`, `ProbeReferenceUi`, `ProbePanelsAndData`, `ProbeFullscreen`, `ProbeFlight`, `ProbeOutputDevices`, `ProbeNowbarOrder`, `ProbeNowbarInk`, `ProbeHud`, `ProbeLoc`, `ProbeLaunch`, `ProbeActivity`, `ProbeBarWidgets`, `ProbeOriel`, `ProbeChips`, `ProbeIslandOrder`, `ProbeIsland`, `ProbeBand`, `ProbeDrop`, `ProbeWidgets`, `ProbeApps`, `ProbeUpdateCheck`, `ProbeDownload`, `ProbeStartupCheck`, `ProbeWindowsAndServices`, `RunProbeCommand` |
| [ShellSession.cpp](../native/src/ShellSession.cpp) | `BudFactory`, `OpenAppsAction`, `SearchAction`, `CloseOtherPanels`, `SettingsOpener`, `CreateLaunchers`, `ConnectLaunchers`, `ConnectDockButtons`, `CreateQuickAndNotices`, `CreateBanners`, `WatchNotifications`, `ConnectCalendar`, `CreateNowBar`, `CreateActivities`, `ConnectActivityMotion`, `ConnectDesktop`, `ConnectUpperWidgets`, `ConnectTopDock`, `ConnectTopCalendar`, `ConnectCompanionPanels`, `ConnectCompanionWidgets`, `ConnectTopNotices`, `ConnectTopQuick`, `ConnectHomeDetail`, `ConnectTopTray`, `RefreshTopBar`, `ConnectDesktopChanges`, `ConnectSystemKeys`, `ConnectTrayAction`, `ConnectFullscreenBand`, `ConnectFullscreenWindows`, `ConnectOverview`, `ConnectSwitcher`, `ConnectAutoHideAndHud`, `ApplyDesktopStyle`, `ApplyWidgetSettings`, `ApplyAppearance`, `ApplyShellPolicy`, `ApplySettings`, `CreateSettings`, `ConnectSettingsState`, `ConnectSettingsActions`, `ConnectDockNotices`, `ConnectShortcuts`, `ConnectDockQuick`, `ConfigureMediaTarget`, `ConfigureClockFlights`, `CreateMediaFlight`, `SetUpDock`, `ConnectRuntimeState`, `Pump`, `DisconnectPanels`, `DisconnectMedia`, `Run`, `RunShell` |
| [StartupCommands.h](../native/src/StartupCommands.h) | `ReloadStartKeys`, `RunShell` |
| [main.cpp](../native/src/main.cpp) | `MaintenanceCommand`, `ExistingInstance`, `ShowGlassDemo`, `RunWithGraphics`, `RunApplication` |
| [Activities.cpp](../native/src/activity/Activities.cpp) | `FindRecordingWindow`, `CheckClockSamples` |
| [NotificationActivityChecks.cpp](../native/src/activity/NotificationActivityChecks.cpp) | `CheckSharedNotifications`, `CheckBudsNotifications`, `CheckPendingFeed`, `VerifyFilteredItems`, `MakeSenderFixture`, `CheckLiveToast` |
| [AssistantActivities.cpp](../native/src/custom/AssistantActivities.cpp) | `AppendAssistantActivity` |
| [LiveSources.cpp](../native/src/custom/LiveSources.cpp) | `ParseSteamGame`, `InspectTaskbarButton`, `ReadDiscordControls`, `AddQuietMode`, `AddPrivacyIndicators`, `AddDiscordCall`, `AddCallActivity`, `CreateSampleActivity`, `AddSampleActivities`, `AddSteamActivity`, `ReadQuietMode`, `AddTransferProgress`, `UpdateAssistantStatus`, `AddFileOperation`, `CollectDownloads`, `AddFocusSession`, `PublishChanges`, `CollectAssistantActivity`, `InspectTaskbar`, `AddTransferDetails`, `RememberMicrophoneUse`, `CollectGameActivity`, `CollectClaudeActivity`, `ReadCaptureDevices`, `CollectLiveItems`, `ClearInactiveTransfers`, `FindLiveWindow`, `FindDiscordAction`, `DispatchLiveAction` |
| [DesktopWidgets.cpp](../native/src/desktop/DesktopWidgets.cpp) | `HandleWidgetTimer`, `UpdateWidgetVisibility`, `HandleWidgetPointer`, `UpdateWidgetPress`, `HandleWidgetDrag`, `ReleaseWidgetPress`, `HandleWidgetEvents` |
| [DesktopWidgets.h](../native/src/desktop/DesktopWidgets.h) | `HandleWidgetTimer`, `UpdateWidgetVisibility`, `HandleWidgetPointer`, `UpdateWidgetPress`, `HandleWidgetDrag`, `ReleaseWidgetPress`, `RecordWidgetCost`, `VerifySelection`, `CaptureWidgetPicker`, `CheckWidgetKinds`, `VerifyWidgetScreens`, `RecordDisplayFixture`, `CheckMonitorSettings`, `CheckDisplayStyles`, `ApplyEditChoice`, `FindGalleryScreen`, `CheckCreatedWidget`, `WriteDefaultSlot`, `SetWidgetCorners`, `ApplyWidgetEffect`, `DrawWidgetShadow`, `FillWidgetBackground`, `PrepareDrawingContext`, `DrawWidgetHeader`, `DrawSelectionState`, `DrawWidgetContent`, `DrawCardHitArea`, `DrawLiftFilm`, `DrawWallpaperLayer`, `DrawWidgetFace`, `DrawSelectionOutline`, `MoveSelectedWidgets`, `HandleWidgetEvents`, `PaintWidgetMaterial`, `PaintWidgetLayers` |
| [FullscreenMedia.cpp](../native/src/desktop/FullscreenMedia.cpp) | `DrawChannelFace`, `DrawMediaCover`, `DrawPlaybackPill`, `DrawHeaderTransition`, `DrawCloseAndLock`, `DrawRoundedArt`, `DrawExpandedMedia`, `DrawZoomPill`, `FillBackdrop`, `DrawSheetOutline`, `DrawSideArea`, `DrawFoldedDate`, `PaintMediaScene`, `HandleOutputDevice`, `HandleTileCommand`, `HandleMediaApp`, `HandleSeekRelease`, `HandleVisibleMessage`, `DispatchTileActions`, `DispatchMediaPointer`, `DispatchMediaKeys` |
| [FullscreenMedia.h](../native/src/desktop/FullscreenMedia.h) | `DrawMediaCover`, `DrawPlaybackPill`, `DrawHeaderTransition`, `DrawCloseAndLock`, `DrawRoundedArt`, `DrawExpandedMedia`, `DrawZoomPill`, `FillBackdrop`, `DrawSheetOutline`, `DrawSideArea`, `DrawFoldedDate`, `HandleOutputDevice`, `HandleTileCommand`, `HandleMediaApp`, `HandleSeekRelease`, `HandleVisibleMessage`, `PrepareMediaSurface`, `DrawHubTile`, `PaintMediaScene`, `DispatchTileActions`, `DispatchMediaPointer`, `DispatchMediaKeys` |
| [FullscreenTiles.cpp](../native/src/desktop/FullscreenTiles.cpp) | `AddTileChoice`, `ActivateEntry`, `ResolveTileClick`, `HandleTileHold` |
| [FullscreenTiles.h](../native/src/desktop/FullscreenTiles.h) | `ActivateEntry`, `ResolveTileClick`, `HandleTileHold`, `FindFreeCells` |
| [MediaFlight.cpp](../native/src/desktop/MediaFlight.cpp) | `DrawCapturedBitmap`, `ShapeFlightRow` |
| [MediaFlight.h](../native/src/desktop/MediaFlight.h) | `DrawCapturedBitmap`, `ShapeFlightRow` |
| [WidgetChecks.cpp](../native/src/desktop/WidgetChecks.cpp) | `CheckWidgetKinds`, `VerifyWidgetScreens` |
| [WidgetEditing.cpp](../native/src/desktop/WidgetEditing.cpp) | `WriteDefaultSlot` |
| [WidgetGallery.cpp](../native/src/desktop/WidgetGallery.cpp) | `HandleGalleryPointer` |
| [WidgetGallery.h](../native/src/desktop/WidgetGallery.h) | `HandleGalleryPointer` |
| [WidgetPresent.cpp](../native/src/desktop/WidgetPresent.cpp) | `PrepareDrawingContext`, `DrawWidgetHeader`, `DrawSelectionState`, `DrawWidgetContent`, `DrawCardHitArea`, `DrawLiftFilm`, `DrawWallpaperLayer`, `DrawWidgetFace`, `DrawSelectionOutline`, `PaintWidgetMaterial`, `PaintWidgetLayers`, `SetWidgetCorners` |
| [WidgetTiles.cpp](../native/src/desktop/WidgetTiles.cpp) | `DrawCalendarDays` |
| [WidgetTiles.h](../native/src/desktop/WidgetTiles.h) | `CheckBudsGauges`, `DrawGaugeStops`, `DrawClockHalf`, `DrawCareSettings`, `DrawSystemMetrics`, `DrawAppPin`, `ResolveCalendarMonth`, `DrawTodayHighlight`, `HandleCalendarNavigation`, `DrawCalendarDays` |
| [BarWidgetPlacement.cpp](../native/src/dock/BarWidgetPlacement.cpp) | `ClipOverflowPills`, `SplitAllowedSpan`, `ChoosePackingDirection`, `SubtractFixedControls`, `PlaceRestingPills`, `ShapeGlassFringe`, `TrackWidgetLane`, `SaveDragOrder`, `HandleStripDrag` |
| [BarWidgetStudio.cpp](../native/src/dock/BarWidgetStudio.cpp) | `DrawStudioFocus`, `DrawStudioNames`, `DrawStudioBattery`, `DrawStudioClock`, `DrawStudioTimer`, `DrawStudioDetails` |
| [BarWidgets.cpp](../native/src/dock/BarWidgets.cpp) | `FitVisiblePills`, `FindFreeLane`, `DrawSystemPill`, `UpdatePillAnimation`, `CheckCardPointer`, `SelectWidgetSample`, `BeginWidgetPress`, `SetWidgetSamples`, `EndWidgetHover`, `HitTestPills`, `DispatchStripEvents`, `PositionStudioCard`, `MeasureStudioLane`, `PlaceStudioBounds`, `RetargetStudioPill`, `RememberStudioAnchor`, `StartStudioMotion`, `DrawStudioLayer`, `DrawCpuHistory`, `DrawCardMedia`, `DrawCardLabel`, `DrawActivityTrack`, `DrawTrackInk`, `DrawEmptyCard`, `DrawStorageLabel`, `CheckWorldRate`, `CheckWorldColor`, `CheckWorldLayout`, `CheckSystemStrip`, `CheckNeighborMotion`, `CheckRetraction`, `CaptureStudioCrest`, `PumpWidgetFrames`, `CheckWidgetKinds`, `CheckFocusCard`, `CheckRestingStrip`, `FinishWidgetReport`, `CheckUpperMedia`, `CheckLowerSystem`, `CheckSystemCard`, `CheckWeatherPills`, `CheckSystemPills`, `CheckForecast`, `CheckUpperWidgetStudio` |
| [BarWidgets.h](../native/src/dock/BarWidgets.h) | `HandleStripDrag`, `PushNeighborPills`, `PackAvailableSpans`, `ApplyPillPositions`, `ClipOverflowPills`, `SplitAllowedSpan`, `ChoosePackingDirection`, `SubtractFixedControls`, `PlaceRestingPills`, `DrawStudioLayer`, `DrawCpuHistory`, `DrawCardMedia`, `DrawCardLabel`, `DrawActivityTrack`, `DrawTrackInk`, `DrawEmptyCard`, `DrawStorageLabel`, `CheckWorldRate`, `CheckWorldColor`, `CheckWorldLayout`, `CheckSystemStrip`, `CheckNeighborMotion`, `CheckRetraction`, `CaptureStudioCrest`, `PumpWidgetFrames`, `CheckWidgetKinds`, `CheckFocusCard`, `CheckRestingStrip`, `FinishWidgetReport`, `CheckUpperMedia`, `CheckLowerSystem`, `CheckSystemCard`, `ReadSystemPower`, `FormatStorageUsage`, `HideInactiveStrip`, `FitVisiblePills`, `FindFreeLane`, `DrawSystemPill`, `UpdatePillAnimation`, `CheckCardPointer`, `SelectWidgetSample`, `BeginWidgetPress`, `SetWidgetSamples`, `EndWidgetHover`, `HitTestPills`, `PositionStudioCard`, `MeasureStudioLane`, `PlaceStudioBounds`, `RetargetStudioPill`, `RememberStudioAnchor`, `StartStudioMotion`, `DrawStudioForecast`, `DrawStudioHistory`, `DrawStudioFocus`, `DrawStudioNames`, `DrawStudioBattery`, `HandleStudioAction`, `CheckLowerDock`, `CheckLowerPager`, `CheckLowerLane`, `SendWidgetPointer`, `CheckOverflowPage`, `SetLowerFixture`, `CheckClickThreshold`, `CheckWorldReorder`, `CheckMasterSwitch`, `CheckWorldAndUptime`, `CheckWorldReversal`, `PrepareWorldFixture`, `CheckFocusRegion`, `CheckBilateralPills`, `CheckWeatherPlacement`, `CheckFixedDrag`, `CheckWorldOrder`, `CheckWeatherShift`, `CheckMonitorPlacement`, `CheckWorldFocus`, `CheckWeatherPills`, `CheckSystemPills`, `CheckForecast`, `CheckUpperWidgetStudio`, `DispatchStripEvents`, `DrawStudioClock`, `DrawStudioTimer`, `DrawStudioDetails`, `ExerciseLowerWidgets`, `CheckLowerControls` |
| [CompanionChecks.cpp](../native/src/dock/CompanionChecks.cpp) | `CheckDetailFootprint`, `CheckExpandedNoticeItem`, `CapturePausedMedia`, `CheckHomePose`, `CheckActiveMonitor`, `CheckNoticeGroups`, `CheckDetailOrientation`, `CheckControlDrag`, `CheckLiveBackdrop`, `SendHomePointer`, `SampleFrameSpan`, `CheckCompanionCalendar`, `CheckRetiredControls`, `CheckWeekdayClock`, `CheckIdleDock`, `CheckHomeClick`, `CheckFixtureRegion`, `CheckUpperPacing`, `CheckOpeningSpring`, `CheckExpandedColors`, `ConnectReferenceWidgets`, `CheckSampleNotices`, `CheckHomeTargets`, `CheckNarrowDisplay`, `CheckExpandedMedia`, `SetUpHomeSample`, `CreateFixtureNotices`, `CheckCompactParts`, `CheckHomeMount`, `CheckPlayerSample`, `CheckOpeningPosition`, `CheckMigratedStatus`, `CheckRoundedRegion`, `CheckLiveMaterial`, `CheckClockStack`, `CheckHomeClose`, `CheckLargePlayer`, `CaptureDarkHome`, `CheckExpandedBounds`, `CheckIntermediateNotice`, `CheckHomeStackMotion`, `CheckQuickPlate`, `CheckNoticeSpacing`, `CheckCapsuleDrop`, `CheckCompanionTheme`, `CheckNoticeChanges`, `CheckCompanionConcealment`, `CaptureMediaFixture`, `CheckPlayerContraction`, `CheckNetworkFixture`, `CheckShiftedWidgets`, `CheckHomeDetails`, `CheckCompanionScene`, `CheckCompanionHosts`, `CheckExpandedHome` |
| [CompanionHomeContent.h](../native/src/dock/CompanionHomeContent.h) | `PaintHomeHeader`, `PaintHomeSections` |
| [DexChecks.cpp](../native/src/dock/DexChecks.cpp) | `CheckPlannedRow`, `CheckDexHits`, `CheckDexPosition`, `CheckLowerBounds`, `CheckDesktopCapture`, `ExerciseDexScale` |
| [Dock.cpp](../native/src/dock/Dock.cpp) | `PlaceStartPiece`, `MeasureStatusLimit`, `PositionDockBand`, `PlaceSearchPiece`, `ScaleDockPieces`, `ReserveMediaSpace`, `ResolveDockMonitor`, `DrawPinnedItem`, `DrawLauncherButtons`, `DrawAppIndicator`, `DrawAppBadge`, `DrawAppMotion`, `DrawDexOverflow`, `PaintWirelessStatus`, `PaintStatusTime`, `PaintStatusPress`, `PaintStatusDot`, `AddApplicationActions`, `AddPinnedActions`, `ActivateDockProcess`, `ActivateItemWindow`, `TrackOverflowHover`, `ReleaseAppPress`, `UpdateWindowAttention`, `RefreshFlashingApps`, `RefreshVisibleApps`, `UpdatePreviewItems`, `HandleAppShortcuts`, `HandleAppTimers`, `HandleAppHover`, `HandleAppButtons`, `OpenStartMenu`, `TrackStartBounds`, `SendStartKeys`, `HandleStartPointer`, `ShowStatusMenu`, `UpdateBatteryState`, `TrackStatusHover`, `ReleaseStatusPress`, `RefreshPinnedStatus`, `UpdateInputLabel`, `UpdateWifiStatus`, `HandleStatusTimers`, `HandleStatusPointer`, `LoadDockOptions` |
| [Dock.h](../native/src/dock/Dock.h) | `CheckPlannedRow`, `CheckDexHits`, `CheckDexPosition`, `CheckLowerBounds`, `PaintWirelessStatus`, `PaintStatusTime`, `PaintStatusPress`, `PaintStatusDot`, `AddApplicationActions`, `AddPinnedActions`, `ActivateDockProcess`, `ActivateItemWindow`, `TrackOverflowHover`, `ReleaseAppPress`, `UpdateWindowAttention`, `RefreshFlashingApps`, `RefreshVisibleApps`, `UpdatePreviewItems`, `OpenStartMenu`, `TrackStartBounds`, `SendStartKeys`, `ShowStatusMenu`, `UpdateBatteryState`, `TrackStatusHover`, `ReleaseStatusPress`, `RefreshPinnedStatus`, `UpdateInputLabel`, `UpdateWifiStatus`, `LoadDockOptions`, `MatchPinnedApps`, `ApplyRuntimeOrder`, `MeasureStatusClock`, `PlaceStartPiece`, `MeasureStatusLimit`, `PositionDockBand`, `PlaceSearchPiece`, `ScaleDockPieces`, `ReserveMediaSpace`, `ResolveDockMonitor`, `DrawPinnedItem`, `DrawLauncherButtons`, `DrawAppIndicator`, `DrawAppBadge`, `DrawAppMotion`, `DrawDexOverflow`, `ReserveAppBarEdge`, `AnimatePresence`, `ConfigureAutoHideEdge`, `ReserveDexBand`, `PlaceDexMonitor`, `DrawDexSearch`, `CommitPinDrop`, `CheckPowerClock`, `SamplePowerPixel`, `CheckDisconnectState`, `CheckPowerChanges`, `CheckPendingLaunch`, `PrepareMotionTiles`, `CreateRowWindows`, `PumpRowMotion`, `FinishRowReport`, `CheckAppPositions`, `RestoreRowSettings`, `CheckLeftAlignedResize`, `CheckInterruptedResize`, `CheckButtonMovement`, `CheckWidthGrowth`, `DrawSideClock`, `DrawSideWifi`, `DrawSideBluetooth`, `PlaceSideDock`, `CheckDesktopCapture`, `ExerciseDexScale`, `HandleAppShortcuts`, `HandleAppTimers`, `HandleAppHover`, `HandleAppButtons`, `HandleStartPointer`, `HandleStatusTimers`, `HandleStatusPointer`, `CheckSettledRow` |
| [DockAlignmentChecks.cpp](../native/src/dock/DockAlignmentChecks.cpp) | `PrepareAlignmentFixture`, `CheckChipPlacement`, `CountMediaSlots`, `CheckStartAlignment` |
| [DockDisplayChecks.cpp](../native/src/dock/DockDisplayChecks.cpp) | `CheckStatusPolicy` |
| [DockDisplays.cpp](../native/src/dock/DockDisplays.cpp) | `CreateDisplayEntry` |
| [DockDisplays.h](../native/src/dock/DockDisplays.h) | `PrepareAlignmentFixture`, `CheckChipPlacement`, `CountMediaSlots`, `CheckStartAlignment`, `CheckStandaloneStatus`, `SetDisplayFixture`, `CheckLegacyRouting`, `CheckStatusPolicy`, `CreatePrimaryDock`, `ConnectDisplayBar`, `ConnectDisplayChips`, `CreateDisplayEntry`, `CheckReservationReuse`, `CheckRegistrationCount` |
| [DockOverflow.cpp](../native/src/dock/DockOverflow.cpp) | `ReleaseOverflowItem`, `HandleOverflowEvents` |
| [DockOverflow.h](../native/src/dock/DockOverflow.h) | `ReleaseOverflowItem`, `HandleOverflowEvents` |
| [DockPowerChecks.cpp](../native/src/dock/DockPowerChecks.cpp) | `CheckPowerChanges` |
| [DockRowChecks.cpp](../native/src/dock/DockRowChecks.cpp) | `PumpRowMotion`, `FinishRowReport`, `CheckAppPositions`, `RestoreRowSettings`, `CheckLeftAlignedResize`, `CheckInterruptedResize`, `CheckButtonMovement`, `CheckWidthGrowth`, `CheckSettledRow` |
| [DockSides.cpp](../native/src/dock/DockSides.cpp) | `DrawSideBluetooth` |
| [LowerWidgetChecks.cpp](../native/src/dock/LowerWidgetChecks.cpp) | `CheckOverflowPage`, `SetLowerFixture`, `CheckClickThreshold`, `CheckWorldReorder`, `CheckMasterSwitch`, `CheckWorldAndUptime`, `ExerciseLowerWidgets`, `CheckLowerControls`, `CheckLowerPager` |
| [PinnedTrayChecks.cpp](../native/src/dock/PinnedTrayChecks.cpp) | `FinishTrayReport`, `CheckStalledTray`, `CheckTrayPress`, `CheckTrayRead`, `PumpTrayView`, `CheckPeerFilter`, `ExerciseClassicTray` |
| [ReferenceLocalWidgets.views.inc](../native/src/dock/ReferenceLocalWidgets.views.inc) | `DrawTimerRows`, `DrawCalendarRows`, `DrawTaskRows`, `DrawProcessorRows`, `ToggleTaskCompletion`, `PressTaskRow`, `EditCalendarEntry`, `AddCalendarEntry`, `PressCalendar`, `PressScreenTime` |
| [TopBar.cpp](../native/src/dock/TopBar.cpp) | `DrawActivityTitle`, `DrawTopChevron`, `DrawDexCapture`, `PressDropTarget`, `PrepareCompanionPanel`, `OpenCalendarCapsule`, `HandleTopAction`, `UpdateCompanionTime`, `ResolveTopPiece`, `UpdateInputLanguage`, `RefreshPinnedTray`, `TrackTopPiece`, `UpdateChargeVisibility`, `HandleTopPointer`, `HandleTopTimer`, `HandleTopSystemEvent`, `HandleTopDeviceEvent` |
| [TopBar.h](../native/src/dock/TopBar.h) | `CheckDetailFootprint`, `CheckExpandedNoticeItem`, `CapturePausedMedia`, `CheckHomePose`, `CheckActiveMonitor`, `CheckNoticeGroups`, `CheckDetailOrientation`, `CheckControlDrag`, `CheckLiveBackdrop`, `SendHomePointer`, `SampleFrameSpan`, `CheckCompanionCalendar`, `CheckRetiredControls`, `CheckWeekdayClock`, `CheckIdleDock`, `CheckHomeClick`, `CheckFixtureRegion`, `CheckUpperPacing`, `CheckOpeningSpring`, `CheckExpandedColors`, `ConnectReferenceWidgets`, `CheckSampleNotices`, `CheckHomeTargets`, `CheckNarrowDisplay`, `CheckExpandedMedia`, `SetUpHomeSample`, `CreateFixtureNotices`, `CheckCompactParts`, `CheckHomeMount`, `CheckPlayerSample`, `CheckOpeningPosition`, `CheckMigratedStatus`, `CheckRoundedRegion`, `CheckLiveMaterial`, `CheckClockStack`, `CheckHomeClose`, `CheckLargePlayer`, `CaptureDarkHome`, `CheckExpandedBounds`, `CheckIntermediateNotice`, `PlaceTopPill`, `DrawTopNetwork`, `DrawNoticeCapsule`, `DrawActivityTitle`, `DrawTopChevron`, `DrawDexCapture`, `PressDropTarget`, `PrepareCompanionPanel`, `OpenCalendarCapsule`, `HandleTopAction`, `UpdateCompanionTime`, `ResolveTopPiece`, `UpdateInputLanguage`, `RefreshPinnedTray`, `TrackTopPiece`, `UpdateChargeVisibility`, `UpdateActivitySlots`, `OpenActivityDrop`, `ReconcileNoticeIcons`, `CheckArtworkBeforeOpen`, `CheckOwnedArtwork`, `AdvanceCompactSpace`, `DrawGlanceShape`, `DrawSourceMedia`, `DrawGlanceIcon`, `DrawGlanceCover`, `SelectGlanceSource`, `TrackHomeSlider`, `DismissGlancePreview`, `HandleCompanionGlance`, `ResolveBlockedSpace`, `OffsetSideGroup`, `MoveCompanionSlot`, `StartFinderAnimation`, `UpdateWingWindow`, `CheckWingOverlap`, `CheckFixedSource`, `CheckStatusRoute`, `CheckFlippedWing`, `CreateFullscreenSource`, `CheckFullscreenExit`, `CheckFullscreenInput`, `SetFullscreenFixture`, `CheckInterruptedTransition`, `CheckFullscreenFootprint`, `CountHomeRows`, `DrawHomeNoticeRow`, `SyncSourceOrder`, `DrawStackItem`, `OpenInlineApp`, `CheckRetainedSource`, `CheckClockSources`, `CheckDexTimer`, `CheckExistingAudioRoute`, `CheckOutputCard`, `CheckRestoredBattery`, `SavePowerFrame`, `FinishTopPowerReport`, `CheckExternalPower`, `PreparePowerFixture`, `MeasurePowerAnimation`, `CheckPowerBar`, `CheckUnplugAnimation`, `CheckRealClock`, `CheckConcealedPower`, `AnimateReferenceHome`, `DrawHomeFrame`, `AnimateNoticeSpace`, `PopulateHomeState`, `DrawHomeControls`, `ApplyHomeShape`, `CompleteHomeSlider`, `UpdateNoticeSwipe`, `CommitHomeVolume`, `InvokeHomeAction`, `ReleaseNoticeSwipe`, `BeginHomeInput`, `PressHomeSlider`, `BeginNoticeSwipe`, `ApplyLiveLevel`, `ArrangeReferenceSlots`, `CheckSatelliteDrop`, `CheckSatelliteFaces`, `MoveDraggedSource`, `HitTestSource`, `StopSourceDrag`, `PlaceSatellite`, `CreateSatelliteFace`, `PaintSatellite`, `MoveSatellite`, `CheckHomeStackMotion`, `CheckQuickPlate`, `CheckNoticeSpacing`, `CheckCapsuleDrop`, `CheckCompanionTheme`, `CheckNoticeChanges`, `CheckCompanionConcealment`, `CaptureMediaFixture`, `CheckPlayerContraction`, `CheckNetworkFixture`, `CheckShiftedWidgets`, `CheckHomeDetails`, `CheckCompanionScene`, `CheckCompanionHosts`, `CheckExpandedHome`, `HandleTopPointer`, `HandleTopTimer`, `HandleTopSystemEvent`, `HandleTopDeviceEvent`, `HandleGlancePointer`, `ExerciseFullscreenPresentation`, `ExerciseTopPower`, `HandleHomePointer`, `ReleaseHomePress`, `PressHomeControl`, `ResolveHomeHit`, `CheckSatelliteMotion`, `CheckPausedMedia`, `CheckSourceArrival` |
| [TopBarCompanion.cpp](../native/src/dock/TopBarCompanion.cpp) | `DrawGlanceIcon`, `DrawGlanceCover`, `SelectGlanceSource`, `TrackHomeSlider`, `DismissGlancePreview`, `HandleCompanionGlance`, `HandleGlancePointer` |
| [TopBarFixedChecks.cpp](../native/src/dock/TopBarFixedChecks.cpp) | `CheckFlippedWing` |
| [TopBarFullscreenChecks.cpp](../native/src/dock/TopBarFullscreenChecks.cpp) | `SetFullscreenFixture`, `CheckInterruptedTransition`, `CheckFullscreenFootprint`, `ExerciseFullscreenPresentation` |
| [TopBarPowerChecks.cpp](../native/src/dock/TopBarPowerChecks.cpp) | `CheckExternalPower`, `PreparePowerFixture`, `MeasurePowerAnimation`, `CheckPowerBar`, `CheckUnplugAnimation`, `CheckRealClock`, `CheckConcealedPower`, `ExerciseTopPower` |
| [TopBarReference.cpp](../native/src/dock/TopBarReference.cpp) | `AnimateNoticeSpace`, `PopulateHomeState`, `DrawHomeControls`, `ApplyHomeShape`, `CompleteHomeSlider`, `UpdateNoticeSwipe`, `CommitHomeVolume`, `InvokeHomeAction`, `ReleaseNoticeSwipe`, `BeginHomeInput`, `PressHomeSlider`, `BeginNoticeSwipe`, `ApplyLiveLevel`, `HandleHomePointer`, `ReleaseHomePress`, `PressHomeControl`, `ResolveHomeHit` |
| [TopBarSourceChecks.cpp](../native/src/dock/TopBarSourceChecks.cpp) | `CheckPausedMedia`, `CheckSourceArrival` |
| [TopBarSources.cpp](../native/src/dock/TopBarSources.cpp) | `MoveSatellite` |
| [TrayPanel.cpp](../native/src/dock/TrayPanel.cpp) | `UpdateTrayItems`, `TrackTrayHover`, `DispatchPendingClick`, `DragTrayItem`, `HandleTrayUpdate`, `HandleTrayPointer` |
| [TrayPanel.h](../native/src/dock/TrayPanel.h) | `TrackTrayHover`, `DispatchPendingClick`, `DragTrayItem`, `AnimateTray`, `HandleTrayUpdate`, `HandleTrayPointer` |
| [WidgetPlacementChecks.cpp](../native/src/dock/WidgetPlacementChecks.cpp) | `CheckBilateralPills`, `CheckWeatherPlacement`, `CheckFixedDrag`, `CheckWorldOrder`, `CheckWeatherShift`, `CheckMonitorPlacement`, `CheckWorldFocus` |
| [WindowPreview.cpp](../native/src/dock/WindowPreview.cpp) | `TrackPreviewClose`, `SwitchPreviewPage`, `HandlePreviewEvents` |
| [WindowPreview.h](../native/src/dock/WindowPreview.h) | `TrackPreviewClose`, `SwitchPreviewPage`, `MatchMorphBounds`, `HandlePreviewEvents` |
| [Surface.h](../native/src/gfx/Surface.h) | `CheckSurfaceDpi`, `CheckNativePane`, `CheckSharedBounds`, `CheckForegroundIsolation`, `CheckRoundedViewport`, `CheckSurfaceRadius`, `CheckPaneBounds`, `ExerciseSurfaceScale` |
| [SurfaceQualityChecks.cpp](../native/src/gfx/SurfaceQualityChecks.cpp) | `CheckSharedBounds`, `CheckForegroundIsolation`, `CheckRoundedViewport`, `CheckSurfaceRadius`, `CheckPaneBounds`, `ExerciseSurfaceScale` |
| [Island.cpp](../native/src/island/Island.cpp) | `ApplyIslandSetting`, `UpdatePendingMedia`, `UpdateWindowPosition`, `ReleaseHeldSource`, `HandleAudioEvent`, `HandleIslandWindow`, `HandleIslandUpdate`, `PressIslandItem`, `ControlIslandMedia`, `PressIslandActivity`, `InvokeLiveAction`, `AnimateIslandSpring`, `DrawIslandContent`, `DrawIslandCircle` |
| [Island.h](../native/src/island/Island.h) | `ApplyIslandSetting`, `UpdatePendingMedia`, `UpdateWindowPosition`, `ReleaseHeldSource`, `HandleAudioEvent`, `PressIslandItem`, `ControlIslandMedia`, `PressIslandActivity`, `InvokeLiveAction`, `AnimateIslandSpring`, `DrawIslandContent`, `DrawIslandCircle`, `CacheDeckCaption`, `PaintDeckDepth`, `RestoreDeckSource`, `TrackHeldContent`, `ApplyGestureScale`, `BlendLevelColors`, `DrawLevelTrack`, `DrawMediaTip`, `DrawMediaControls`, `DrawActivityShape`, `CheckIslandThumbnail`, `CheckCompactIsland`, `CheckQueuedOrder`, `DrawPillContent`, `DrawCompactItem`, `DrawDashboardNotes`, `DrawDashboardDate`, `DrawDashboardWeek`, `SelectDashboardAction`, `UpdatePillHover`, `CheckBookSymbol`, `CheckDeckCaching`, `MakeNotificationRow`, `CheckCardOrigin`, `CheckClockHold`, `FinishReferenceReport`, `CheckClockHit`, `CheckCompactSwipe`, `CheckItemBounds`, `SetNotificationAccess`, `CheckRetiredSender`, `PopulateNotifications`, `VerifyIslandOrder`, `UpdateCurtainBounds`, `DrawCurrentSource`, `DrawSquircleContent`, `RenderWholeSquircle`, `DrawOutputCard`, `DrawMediaTransport`, `DrawSquircleLayer`, `HandleIslandWindow`, `HandleIslandUpdate`, `CheckCompactHost`, `ExerciseIslandFixture` |
| [IslandMac.cpp](../native/src/island/IslandMac.cpp) | `DrawMediaControls`, `DrawActivityShape` |
| [IslandPill.cpp](../native/src/island/IslandPill.cpp) | `DrawDashboardDate`, `DrawDashboardWeek`, `SelectDashboardAction`, `UpdatePillHover` |
| [IslandReferenceChecks.cpp](../native/src/island/IslandReferenceChecks.cpp) | `CheckCardOrigin`, `CheckClockHold`, `FinishReferenceReport`, `CheckClockHit`, `CheckCompactSwipe`, `CheckItemBounds`, `SetNotificationAccess`, `CheckRetiredSender`, `PopulateNotifications`, `VerifyIslandOrder`, `CheckCompactHost`, `ExerciseIslandFixture` |
| [IslandSquircle.cpp](../native/src/island/IslandSquircle.cpp) | `DrawOutputCard`, `DrawMediaTransport`, `DrawSquircleLayer` |
| [ActivityChips.cpp](../native/src/launcher/ActivityChips.cpp) | `RestoreOpenActivity`, `UpdateWideMotion`, `ArrangeExpandedRow`, `CenterChipRow`, `BuildChipPlan`, `MapChipIndices`, `PlaceMediaSlot`, `UpdateVisibleChips`, `CollectRowMedia`, `ResolveMediaItem`, `MakeRowToken`, `UpdateChipVisibility`, `ArrangeChipSequence`, `ArrangeVisibleChips`, `MeasureChipHost`, `DrawChipArrival`, `DrawFoldingOrb`, `DrawRestingChips`, `DrawChipClose`, `DrawCopyKey`, `ComputeKeyGrowth`, `PaintCardActions`, `PaintChipContents`, `DrawKeyBloom`, `DrawCardBackground`, `DrawChipSymbol`, `DrawChipFace`, `UpdateCardScrolling`, `DrawDepartingChips`, `DrawChipTransition`, `PrepareKeyOrbit`, `PaintKeyOrbit`, `DrawKeyDisc`, `PaintSpecialCard`, `PaintRevealedActions`, `PaintExpandedChip`, `StepCardSpring`, `RemoveDepartedChips`, `StepChipAppearance`, `AdvanceChipMotion`, `ApplyRowOrder`, `TrackHeldDrag`, `SelectChip`, `FinishHeldPull`, `UpdateHeldPosition`, `OpenChipSource`, `DispatchLiveAction`, `ActivateOpenItem`, `ReleasePressedChip`, `HandleChipPress`, `HandleChipMove`, `HandleChipRelease`, `HandleChipTimer`, `HitChip` |
| [ActivityChips.h](../native/src/launcher/ActivityChips.h) | `AdvanceChipMotion`, `ApplyRowOrder`, `TrackHeldDrag`, `SelectChip`, `FinishHeldPull`, `UpdateHeldPosition`, `OpenChipSource`, `DispatchLiveAction`, `ActivateOpenItem`, `ReleasePressedChip`, `CollectChipMedia`, `ReadChipOrder`, `ReconcileRunningItems`, `RestoreOpenActivity`, `UpdateWideMotion`, `ArrangeExpandedRow`, `CenterChipRow`, `ArrangeVisibleChips`, `BuildChipPlan`, `MapChipIndices`, `PlaceMediaSlot`, `UpdateVisibleChips`, `CollectRowMedia`, `ResolveMediaItem`, `MakeRowToken`, `UpdateChipVisibility`, `MeasureChipHost`, `DrawChipArrival`, `DrawFoldingOrb`, `DrawRestingChips`, `DrawChipClose`, `DrawCopyKey`, `ComputeKeyGrowth`, `PaintCardActions`, `PaintChipContents`, `DrawKeyBloom`, `DrawCardBackground`, `DrawChipSymbol`, `DrawChipFace`, `UpdateCardScrolling`, `DrawDepartingChips`, `DrawChipTransition`, `PrepareKeyOrbit`, `PaintKeyOrbit`, `DrawKeyDisc`, `CheckChipRefresh`, `CheckClockBox`, `CheckClockRelease`, `HandleChipPress`, `HandleChipMove`, `HandleChipRelease`, `HandleChipTimer`, `HitChip`, `ArrangeChipSequence`, `PaintSpecialCard`, `PaintRevealedActions`, `PaintExpandedChip` |
| [ActivityOutputChecks.cpp](../native/src/launcher/ActivityOutputChecks.cpp) | `CheckBottomOutput`, `CheckOwnOutput` |
| [AppDrawer.h](../native/src/launcher/AppDrawer.h) | `DrawReferenceCell`, `DrawReferenceColumns` |
| [BudsPopup.cpp](../native/src/launcher/BudsPopup.cpp) | `DrawModelBitmap`, `DrawBudsHero` |
| [BudsPopup.h](../native/src/launcher/BudsPopup.h) | `DrawBudsHero`, `CheckSyntheticBuds`, `CheckRetainedModel` |
| [CalendarOriginChecks.cpp](../native/src/launcher/CalendarOriginChecks.cpp) | `CaptureSettledCalendar`, `CheckCalendarOrigin` |
| [CalendarPanel.h](../native/src/launcher/CalendarPanel.h) | `CaptureSettledCalendar`, `DrawCalendarCell`, `DrawCalendarGrid`, `CheckCalendarOrigin` |
| [DetailPanel.cpp](../native/src/launcher/DetailPanel.cpp) | `MeasureDetailCard`, `AddOutputRows`, `AddRegisteredPeers`, `AddWifiRows`, `DrawBudsBox`, `DrawVolumeBox`, `DrawNetworkBox`, `DrawModeChoice`, `DrawPasswordField`, `DrawPeerBox`, `DrawVolumeSlider`, `DrawDetailHeader`, `DrawDetailRow`, `DrawPhoneBox`, `DrawDetailLines`, `DrawConnectedDevice`, `DrawCurrentOutput`, `DrawConnectionBody`, `DrawLineAt`, `DrawSelectedLine`, `DrawIndexedLine`, `DrawConnectedNetwork`, `MeasureDetailList`, `DrawConnectionRows`, `DrawConnectionPanel`, `DrawMediaRows`, `DrawDeviceRows`, `DrawVisibleLine`, `ReleaseDetailPointer`, `SelectVolumeApp`, `SelectDevice`, `HandleDetailNavigation`, `HandleDetailAction`, `CompletePeerScan`, `HandleConnectionError`, `RefreshPowerDetails`, `HandlePowerError`, `ShowPeerActions`, `ResolveVolumeHit`, `HandleDetailVisibility`, `HandleScanResult`, `HandleOutputEvent` |
| [DetailPanel.h](../native/src/launcher/DetailPanel.h) | `CheckBottomOutput`, `CheckOwnOutput`, `DrawOutputSummary`, `DrawOutputSlider`, `DrawOutputList`, `SelectVolumeApp`, `SelectDevice`, `CompletePeerScan`, `HandleConnectionError`, `RefreshPowerDetails`, `HandlePowerError`, `ShowPeerActions`, `ResolveVolumeHit`, `CheckHomeFrame`, `LoadSamsungApp`, `AddLevelText`, `MeasureDetailCard`, `AddOutputRows`, `AddRegisteredPeers`, `AddWifiRows`, `DrawBudsBox`, `DrawVolumeBox`, `DrawNetworkBox`, `DrawModeChoice`, `DrawPasswordField`, `DrawPeerBox`, `DrawVolumeSlider`, `DrawDetailHeader`, `DrawDetailRow`, `DrawPhoneBox`, `DrawDetailLines`, `DrawConnectedDevice`, `DrawCurrentOutput`, `DrawConnectionBody`, `DrawLineAt`, `DrawSelectedLine`, `DrawIndexedLine`, `DrawConnectedNetwork`, `MeasureDetailList`, `DrawConnectionRows`, `DrawConnectionPanel`, `ReleaseDetailPointer`, `DrawRescanControl`, `HandleDetailNavigation`, `HandleDetailAction`, `HandleDetailVisibility`, `HandleScanResult`, `HandleOutputEvent`, `DrawMediaRows`, `DrawDeviceRows`, `DrawVisibleLine` |
| [LauncherPanel.cpp](../native/src/launcher/LauncherPanel.cpp) | `PlaceTallPanel`, `MirrorPanelFoot`, `FitPreferredBounds`, `ResolveButtonWorkArea`, `DrawGlassShape`, `BeginBudRing`, `ReplacePanelBounds`, `StartPanelRise`, `ReopenSurface`, `PlacePanelSurface`, `RevealPanelSurface`, `UpdateStatusButton`, `FoldToSource`, `AnimatePanelClose`, `HidePanelSurface`, `StepPanelRise`, `StepSurfaceMotion`, `AimArrivalRing`, `DrawTimedOrb`, `CreateElementShape`, `ResolveElementRect`, `DrawElementHead`, `StartHeldMotion`, `ResolveParentBounds`, `SelectElementMotion`, `PaintElementRim`, `ApplyParentShape`, `HandlePanelRelease`, `ResetPanelHover`, `AdvanceStatusMotion`, `CheckPanelCursor`, `CapturePanelPress`, `StopPanelTimers`, `ReleasePanelPress`, `RoutePanelMessage`, `HandlePanelState`, `HandlePanelHover`, `HandlePanelButtons` |
| [LauncherPanel.h](../native/src/launcher/LauncherPanel.h) | `DrawElementHead`, `StartHeldMotion`, `ResolveParentBounds`, `SelectElementMotion`, `PaintElementRim`, `HandlePanelRelease`, `ResetPanelHover`, `AdvanceStatusMotion`, `CheckPanelCursor`, `CapturePanelPress`, `StopPanelTimers`, `ReleasePanelPress`, `RoutePanelMessage`, `DrawGlassShape`, `BeginBudRing`, `ReplacePanelBounds`, `StartPanelRise`, `ReopenSurface`, `PlacePanelSurface`, `RevealPanelSurface`, `UpdateStatusButton`, `FoldToSource`, `AnimatePanelClose`, `HidePanelSurface`, `StepPanelRise`, `StepSurfaceMotion`, `FindStatusAnchor`, `ResolveReplacementScreen`, `TrackPanelScreen`, `PlaceTallPanel`, `MirrorPanelFoot`, `FitPreferredBounds`, `ResolveButtonWorkArea`, `AimArrivalRing`, `CheckLoadingRing`, `ExerciseLoadingFixture`, `ApplyParentShape`, `HandlePanelState`, `HandlePanelHover`, `HandlePanelButtons` |
| [NoticeBanners.cpp](../native/src/launcher/NoticeBanners.cpp) | `AnimateBannerSurface`, `CheckOrdinaryBanner`, `CheckIslandRoute`, `ExerciseHomeFeed` |
| [NoticeBanners.h](../native/src/launcher/NoticeBanners.h) | `AnimateBannerSurface`, `CheckOrdinaryBanner`, `CheckIslandRoute`, `ExerciseHomeFeed` |
| [NoticePanel.cpp](../native/src/launcher/NoticePanel.cpp) | `DrawWindowsList`, `DrawQuickAccess`, `DrawNoticeCount`, `ApplyFeedCommand`, `SelectNoticeGroup`, `RefreshNoticeCount`, `HandleNoticeBounds`, `HandleNotificationEvent`, `HandleNoticeSurface` |
| [NoticePanel.h](../native/src/launcher/NoticePanel.h) | `DrawWindowsList`, `DrawQuickAccess`, `DrawNoticeCount`, `ApplyFeedCommand`, `SelectNoticeGroup`, `RefreshNoticeCount`, `HandleNoticeBounds`, `UpdateSwipeDrag`, `HandleNotificationEvent`, `HandleNoticeSurface` |
| [NowBar.cpp](../native/src/launcher/NowBar.cpp) | `StopBarMotion`, `RefreshSampleMedia`, `ResolveMediaBesideTray`, `NotifyMediaChange`, `ComputeDockLine`, `RetargetExpansion`, `ShapeGlow`, `ReadCoverPalette`, `ApplyShapeTone`, `DrawFoldingShape`, `DrawPlaybackRing`, `DrawRoundedCover`, `StepCoverSwap`, `DrawTransportTitle`, `DrawPageDots`, `DrawSideShape`, `ApplyShapeClip`, `DrawCurrentSurface`, `ToggleSessionExpansion`, `TrackDragResistance`, `UpdateStackDrag`, `ResolveExpandedBounds`, `ShowMediaMenu`, `OpenOutputPicker`, `UpdateBarPosition`, `BeginMediaPress`, `HandleWindowEvents`, `HandleMediaPress`, `HandleMediaMove`, `HandleMediaRelease`, `HandleMediaTimer` |
| [NowBar.h](../native/src/launcher/NowBar.h) | `StopBarMotion`, `RefreshSampleMedia`, `ResolveMediaBesideTray`, `NotifyMediaChange`, `ComputeDockLine`, `RetargetExpansion`, `ShapeGlow`, `ReadCoverPalette`, `ApplyShapeTone`, `DrawFoldingShape`, `DrawPlaybackRing`, `DrawRoundedCover`, `StepCoverSwap`, `DrawTransportTitle`, `DrawPageDots`, `DrawSideShape`, `ApplyShapeClip`, `DrawCurrentSurface`, `ToggleSessionExpansion`, `TrackDragResistance`, `UpdateStackDrag`, `ResolveExpandedBounds`, `ShowMediaMenu`, `OpenOutputPicker`, `UpdateBarPosition`, `BeginMediaPress`, `CheckAnimatedExpansion`, `SampleCoverPhase`, `CheckInitialCover`, `CheckCompactCanvas`, `CheckInterruptedOpen`, `CheckInteractiveMotion`, `SetReferenceStyle`, `CaptureReferenceOrigin`, `MeasureReferenceBox`, `SetBarFixture`, `CheckExpansionState`, `CheckTitleCenter`, `CheckRibbonResume`, `CheckUnsupportedAction`, `CheckPausedPixels`, `PlaceReferenceBar`, `CheckPlayingRibbon`, `HandleWindowEvents`, `HandleMediaPress`, `HandleMediaMove`, `HandleMediaRelease`, `HandleMediaTimer`, `ExerciseRibbonFrames` |
| [NowBarOrderChecks.cpp](../native/src/launcher/NowBarOrderChecks.cpp) | `CheckCompactCanvas` |
| [NowBarReferenceChecks.cpp](../native/src/launcher/NowBarReferenceChecks.cpp) | `CaptureReferenceOrigin`, `MeasureReferenceBox`, `SetBarFixture`, `CheckExpansionState`, `CheckTitleCenter`, `CheckRibbonResume`, `CheckUnsupportedAction`, `CheckPausedPixels`, `PlaceReferenceBar`, `CheckPlayingRibbon`, `ExerciseRibbonFrames` |
| [Overview.cpp](../native/src/launcher/Overview.cpp) | `DrawOverviewCard`, `DrawWindowImage`, `DrawDesktopStrip`, `DrawOverviewAction`, `ExecuteDesktopCommand`, `SelectWindowCard`, `ActivateOverviewHit`, `TrackOverviewHit`, `MoveWindowSelection`, `DispatchOverviewInput` |
| [Overview.h](../native/src/launcher/Overview.h) | `DrawDesktopStrip`, `DrawOverviewAction`, `ExecuteDesktopCommand`, `SelectWindowCard`, `ActivateOverviewHit`, `TrackOverviewHit`, `MoveWindowSelection`, `DispatchOverviewInput` |
| [QuickClassic.cpp](../native/src/launcher/QuickClassic.cpp) | `DrawClassicDevices`, `MeasureClassicBoard`, `DrawClassicLabel`, `DrawClassicSections` |
| [QuickPanel.cpp](../native/src/launcher/QuickPanel.cpp) | `BuildQuickTools`, `DrawQuickTool`, `DrawConnectionLevel`, `DrawBoardSlot`, `DrawToggleFace`, `ApplyToggleOpacity`, `LayoutToggleCell`, `DrawDraggedToggle`, `DrawToggleMembers`, `ResolveShortcut`, `SelectBoardItem`, `SelectVisibleItem`, `SelectQuickKey`, `HandleHeaderPress`, `HandleShortcutPress`, `HandleSoundPointer`, `ScrollToggleGroup`, `HitTestQuickAction`, `DragQuickScroll`, `UpdateClockTimer`, `UpdateLinkedState`, `HandleQuickEvents`, `HandleQuickDeviceChange` |
| [QuickPanel.h](../native/src/launcher/QuickPanel.h) | `DrawClassicConnections`, `DrawClassicVolume`, `DrawClassicSliderSection`, `DrawClassicDevices`, `MeasureClassicBoard`, `DrawClassicLabel`, `DrawPickerSearch`, `HandleToggleDrag`, `HitTestQuickAction`, `DragQuickScroll`, `UpdateClockTimer`, `UpdateLinkedState`, `DrawFooterPill`, `PlaceQuickFooter`, `DrawMiddleAction`, `BuildQuickTools`, `DrawQuickTool`, `DrawConnectionLevel`, `DrawBoardSlot`, `DrawToggleFace`, `ApplyToggleOpacity`, `LayoutToggleCell`, `DrawDraggedToggle`, `ResolveShortcut`, `SelectBoardItem`, `SelectVisibleItem`, `SelectQuickKey`, `HandleSoundPointer`, `ScrollToggleGroup`, `DrawClassicSections`, `HandleQuickEvents`, `HandleQuickDeviceChange`, `DrawToggleMembers`, `HandleHeaderPress`, `HandleShortcutPress` |
| [ReferenceUiChecks.cpp](../native/src/launcher/ReferenceUiChecks.cpp) | `CheckWideGrid`, `CheckFoldedQuick`, `CheckOutputConnection`, `CheckSelectedOutput`, `CheckRetiredFinder`, `CheckAnchoredNotices`, `CheckQuickGrowth`, `SetReferenceVersion`, `CheckReferenceShape`, `SetDesktopFixture`, `CheckDetailOutline`, `MakeOutputFixture`, `CheckDrawerOrigin`, `CheckQuickPixels`, `PopulateDrawerApps`, `CheckQuickArrival`, `SetUiFixture`, `ResolveReferenceMonitor`, `CheckBellOrigin`, `CheckPlayerMonitor`, `FindSettingsSpot`, `CheckTopOutput`, `CheckStatusMotion`, `ExerciseDesktopPlayers`, `CheckIntermediateQuick` |
| [SearchPanel.cpp](../native/src/launcher/SearchPanel.cpp) | `FitCardColumns`, `DrawCloseAction`, `DrawThumbnailMark`, `DrawResultMark`, `DrawSearchField`, `DrawWindowItem`, `DrawReferenceEdge`, `DrawEditChip`, `ApplyResultInset`, `DrawSearchChip`, `DrawImageChip`, `DrawChipBackground`, `DrawCardRows`, `DrawRecentRows`, `DrawSearchItem`, `MoveSearchSelection`, `ActivateSelectedResult` |
| [SearchPanel.h](../native/src/launcher/SearchPanel.h) | `FitCardColumns`, `DrawCloseAction`, `DrawThumbnailMark`, `DrawResultMark`, `DrawSearchField`, `DrawWindowItem`, `DrawReferenceEdge`, `DrawEditChip`, `ApplyResultInset`, `DrawSearchChip`, `DrawImageChip`, `DrawChipBackground`, `MoveSearchSelection`, `ActivateSelectedResult`, `CaptureSearchInk`, `PumpSearchFrames`, `CheckSearchOrigin`, `CheckSearchDrawing`, `CheckSearchSample`, `CheckFinderOrigin`, `CheckFinderReturn`, `DrawCardRows`, `DrawRecentRows`, `DrawSearchItem`, `CheckUpperFinder`, `ExerciseCompanionSearch` |
| [SearchReferenceChecks.cpp](../native/src/launcher/SearchReferenceChecks.cpp) | `CheckSearchDrawing`, `CheckSearchSample`, `CheckFinderOrigin`, `CheckFinderReturn`, `CheckUpperFinder`, `ExerciseCompanionSearch` |
| [StartMenu.cpp](../native/src/launcher/StartMenu.cpp) | `DrawStartPage`, `DrawPhoneBody`, `DrawPhoneStatus`, `DrawPhoneFrame`, `SelectStartTile`, `FindPhoneRoute`, `ActivatePhoneScreen`, `HandleStartNavigation` |
| [StartMenu.h](../native/src/launcher/StartMenu.h) | `DrawStartPage`, `DrawPhoneBody`, `DrawPhoneStatus`, `DrawPhoneFrame`, `SelectStartTile`, `FindPhoneRoute`, `ActivatePhoneScreen`, `CheckPhoneRow`, `HandleStartNavigation` |
| [Switcher.cpp](../native/src/launcher/Switcher.cpp) | `CheckSwitcherStrip` |
| [Switcher.h](../native/src/launcher/Switcher.h) | `CheckSwitcherStrip` |
| [RecentAppsChecks.cpp](../native/src/search/RecentAppsChecks.cpp) | `CheckEmptyRequest`, `CheckObservedApps`, `WriteRecentFixture` |
| [SettingsCatalog.cpp](../native/src/search/SettingsCatalog.cpp) | `AppendControlPanelTools`, `AppendSystemConsoles` |
| [IconStudio.cpp](../native/src/settings/IconStudio.cpp) | `SaveDraftIdentity`, `ExportIconImages`, `HandleIconPress`, `HandleScaleChange` |
| [IconStudio.h](../native/src/settings/IconStudio.h) | `SaveDraftIdentity`, `ExportIconImages`, `HandleIconPress`, `HandleScaleChange` |
| [SettingsChecks.cpp](../native/src/settings/SettingsChecks.cpp) | `RecordNumberFailure`, `CheckPickerCancellation`, `CheckRowVisibility`, `ExercisePicker`, `CheckExtraRows`, `CheckCancelledKeys`, `ReadStoredSettings`, `CheckRuntimeReason`, `CheckUnchangedWrites`, `VerifyNumberValue`, `FinishRowsReport`, `WalkSectionRows` |
| [SettingsMotionChecks.cpp](../native/src/settings/SettingsMotionChecks.cpp) | `RestoreMotionFixture`, `CheckFluidArrival`, `CheckPageTransition`, `CheckSettledTargets` |
| [SettingsNavigation.cpp](../native/src/settings/SettingsNavigation.cpp) | `DrawPaletteSearch`, `DrawDestinationRow` |
| [SettingsNavigationChecks.cpp](../native/src/settings/SettingsNavigationChecks.cpp) | `CheckListedPage`, `PumpNavigation`, `HandleFluidPointer`, `CheckMultiwordSearch` |
| [SettingsPages.cpp](../native/src/settings/SettingsPages.cpp) | `AddDockSurfaceRows`, `ChooseDockColor`, `AddReplacementToggle`, `AddIslandControls`, `AddDisplayRows`, `AddDeviceKeys`, `AddDisplayProfile`, `AddNotificationRows`, `ReadFullscreenTiles`, `AddFullscreenActions`, `AddNowBarRows`, `AddBarWidgetRows`, `AddDualClockZone`, `AddPowerControls`, `CheckReleaseAnswer`, `AddClassicRemoval`, `CollectVisibleBlocks`, `OrderSections`, `AssignPageGroups`, `MapSourcePages`, `BuildApplicationTree`, `GroupLayoutPages`, `CollectMissingPages` |
| [SettingsWindow.cpp](../native/src/settings/SettingsWindow.cpp) | `ProbeVersionSwitch`, `ProbeTextInput`, `MapControlBox`, `FindSectionBlock`, `AnimatePageMotion`, `DrawWindowChrome`, `HandleComboView`, `ActivateSettingsSpot`, `ApplyScrollStep`, `FocusSettingsField`, `TrackSettingsPointer`, `HandleHeaderPress`, `RouteControlInput`, `HandleWindowPointer`, `HandleWindowActions`, `HandleTextAndDisplay` |
| [SettingsWindow.h](../native/src/settings/SettingsWindow.h) | `RestoreMotionFixture`, `CheckFluidArrival`, `CheckPageTransition`, `DrawNavigationRow`, `DrawPaletteSearch`, `DrawDestinationRow`, `MatchSearchTerm`, `AddSearchHit`, `CheckVersionPreview`, `CheckRemovedService`, `FindControlBounds`, `CheckListedPage`, `PumpNavigation`, `HandleFluidPointer`, `CheckMultiwordSearch`, `ProbeSearchSuggestions`, `ProbeTouchSlider`, `ProbeVersionSwitch`, `ProbeTextInput`, `MapControlBox`, `FindSectionBlock`, `AnimatePageMotion`, `DrawWindowChrome`, `HandleComboView`, `ActivateSettingsSpot`, `ApplyScrollStep`, `FocusSettingsField`, `TrackSettingsPointer`, `HandleHeaderPress`, `RouteControlInput`, `RestorePageScroll`, `CaptureSettingsScene`, `CheckRetainedLayout`, `CheckSettledTargets`, `HandleWindowPointer`, `HandleWindowActions`, `HandleTextAndDisplay` |
| [DataStore.cpp](../native/src/shell/DataStore.cpp) | `BuildGroupedRows` |
| [Icons.cpp](../native/src/shell/Icons.cpp) | `FindCachedBitmap` |
| [WindowActivationChecks.cpp](../native/src/shell/WindowActivationChecks.cpp) | `CheckModalOwner` |
| [MediaSession.cpp](../native/src/system/MediaSession.cpp) | `RefreshChangedTrack`, `CompleteArtworkRequest`, `ApplyMediaProperties`, `SubscribeToSession` |
| [NotificationFeed.cpp](../native/src/system/NotificationFeed.cpp) | `CollectNotificationItems` |
| [OutputDeviceChecks.cpp](../native/src/system/OutputDeviceChecks.cpp) | `CaptureOutputGallery`, `CheckIconInk`, `CheckArtworkCache`, `CheckBuiltinFallback` |
| [OutputDevices.cpp](../native/src/system/OutputDevices.cpp) | `MatchAudioBrand`, `MatchEdifierModel`, `MatchSpeakerProfile` |
| [PinnedTray.cpp](../native/src/system/PinnedTray.cpp) | `CollectVisibleEntries`, `ReadCurrentTray`, `ReadTraySource` |
| [PinnedTray.h](../native/src/system/PinnedTray.h) | `CheckTrayPress`, `CheckTrayRead`, `PumpTrayView`, `CheckPeerFilter`, `ExerciseClassicTray` |
| [BatteryPill.cpp](../native/src/ui/BatteryPill.cpp) | `DrawBatteryFill`, `DrawWattCharge`, `DrawWattLabel`, `DrawPowerReading`, `PaintDesktopPower`, `PaintBatteryState` |
| [GlassMenu.cpp](../native/src/ui/GlassMenu.cpp) | `PumpMenuEvents`, `CreateMenuSurface` |
| [Glyphs.cpp](../native/src/ui/Glyphs.cpp) | `DrawWifiMark`, `DrawSettingsMark`, `DrawVolumeMark`, `DrawAppGrid`, `DrawPowerSymbol`, `DrawRepeatMark`, `DrawClockMark`, `DrawControlDots`, `DrawSkipMark`, `DrawBoltPath`, `PrepareGlyphTransform`, `DrawConnectivity`, `DrawNavigation`, `DrawDesktop`, `DrawPhone`, `DrawUtilities`, `DrawAccessories`, `DrawSharing`, `DrawPreferences`, `DrawPlayback` |
| [IconShapeChecks.cpp](../native/src/ui/IconShapeChecks.cpp) | `CaptureIconScene`, `CheckMissingIcon`, `CheckAppIdentity`, `CheckIconRules` |
| [LiveActivityView.cpp](../native/src/ui/LiveActivityView.cpp) | `DrawBudsChip`, `DrawBudsDetails`, `DrawExternalHero`, `DrawProgressTrack`, `DrawClockProgress` |
| [MediaCard.cpp](../native/src/ui/MediaCard.cpp) | `DrawFoldKey`, `DrawStillCover`, `SelectPlayerTone`, `PreparePosterSurface`, `DrawSmallCover`, `DrawTrackTitle`, `CalculateRowHeights`, `DrawMediaBackground`, `SetRowPositions`, `DrawTransportFace`, `RevealControl`, `DrawTransportKeys`, `DrawTimeLabels`, `MeasureTimeline`, `DrawPlaybackActions`, `DrawOutputAndTimeline`, `LayoutPlayerRows`, `PaintPlayerRows`, `DrawRippleShape` |
| [MediaCard.h](../native/src/ui/MediaCard.h) | `PrepareWave`, `DrawTimelineLeg`, `DrawFoldKey`, `DrawStillCover`, `SelectPlayerTone`, `PreparePosterSurface`, `DrawSmallCover`, `DrawTrackTitle`, `CalculateRowHeights`, `DrawMediaBackground`, `SetRowPositions`, `DrawTransportFace`, `RevealControl`, `DrawTransportKeys`, `DrawTimeLabels`, `MeasureTimeline`, `DrawRippleShape`, `DrawClassicRoute`, `DrawClassicControl`, `DrawPlaybackActions`, `DrawOutputAndTimeline`, `LayoutPlayerRows`, `PaintPlayerRows` |
| [Refraction.cpp](../native/src/ui/Refraction.cpp) | `ApplyPixelCoverage`, `RenderRefractionDepth` |
| [TextField.cpp](../native/src/ui/TextField.cpp) | `HandleTextInput`, `EditSelection`, `DrawTextLayout` |
| [TextField.h](../native/src/ui/TextField.h) | `DrawTextLayout`, `HandleTextInput`, `EditSelection` |
| [TouchChecks.cpp](../native/src/ui/TouchChecks.cpp) | `CheckSystemMouse`, `RouteTouchMessage`, `CheckSecondContact`, `DrawTouchSurface`, `CheckSingleTap`, `CheckVerticalPan` |
| [CompanionHomeControls.cpp](../native/tests/CompanionHomeControls.cpp) | `CheckLayout` |
| [MaximizedSafeArea.cpp](../native/tests/MaximizedSafeArea.cpp) | `CheckWindowPlacement` |

</details>
