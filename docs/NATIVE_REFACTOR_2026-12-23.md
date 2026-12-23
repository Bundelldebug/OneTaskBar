# One TaskBar C++ 앱 리팩터링

2026-12-23 · `codex/release-9-5-0` · 기준 `e557580`

동작은 그대로 두고 읽기와 고치기를 쉽게 하는 작업이다. 공개 함수의 이름과 시그니처, 설정 키, 외부 의존성은 바꾸지 않는다.

## 삭제 전 목록

목록을 먼저 커밋하고(`e52ff98`) 다음 커밋에서 지웠다. 어디서도 쓰이지 않는다는 것을 소스 전체(`.cpp`, `.h`, `.inc`, `tests`)에서 이름을 찾고 컴파일러 경고로 확인했다.

| 파일 | 지울 항목 | 근거 | 위험도 |
| --- | --- | --- | --- |
| [ActivityChips.cpp](../native/src/launcher/ActivityChips.cpp) | `ReadItems` | 비공개 함수, 호출 없음 | 낮음 |
| [ActivityChips.cpp](../native/src/launcher/ActivityChips.cpp) | `PaintCardActions`의 `orange`, 매개변수 `x`, `key`, `orb` | 값을 읽지 않음 (비공개 함수) | 낮음 |
| [AppMenu.cpp](../native/src/launcher/AppMenu.cpp) | `ExecuteAppMenuChoice`의 매개변수 `elevated` | 값을 읽지 않음 (파일 내부 함수) | 낮음 |
| [AssistantActivities.cpp](../native/src/custom/AssistantActivities.cpp) | `HasDictationText`의 매개변수 `agent` | 값을 읽지 않음 (파일 내부 함수) | 낮음 |
| [Material.cpp](../native/src/ui/Material.cpp) | `FluidEdge` | 헤더에 없고 호출 없음 | 낮음 |
| [StartMenu.h](../native/src/launcher/StartMenu.h) | `CheckOutputReturn` 선언 | 본문이 없는 선언, 호출하면 링크되지 않음 | 낮음 |
| [Weather.cpp](../native/src/system/Weather.cpp) | `IID_PositionOperation` | 읽지 않는 상수 | 낮음 |

## 쓰이지 않지만 남긴 공개 함수

공개 함수의 이름과 시그니처를 유지하라는 규칙 때문에 지우지 않았다. 앱 안에서는 호출되지 않는다.

`activity::Any`, `maintenance::CanInstallUpdate`, `ConnectedDevices`, `custom::EnableApprovalMode`, `optics::Flare`, `optics::TileShadow`, `style::FluidPace`, `Icons::InvalidateSource`, `draw::KeptTexts`, `winupdate::RefreshNow`, `winupdate::SetProbePending`, `ai_usage::SetProbeEntries`, `data::SetStatusItem`, `RunBudsProbe`, `Surface::Resample`, `NowBar::CompactWidth`, `Island::SafeAreaBlack`, `BarWidgets::WorldCapsule`, `companion_look::RibbonGlass`. `HomeFace::HitAction`, `HitMedia`, `StashY`는 `native/tests`의 검사만 쓴다. COM·WinRT 인터페이스의 빈 자리는 순서를 맞추는 데 필요하므로 죽은 코드가 아니다.

## 파일별 내역

40줄을 넘던 함수 93개를 나눴고 지금은 0개다(Ctags 기준, 빈 줄과 주석 포함). 괄호 안은 나누기 전 줄 수다. 헤더(`.h`)에는 새 내부 함수의 선언만 늘었다. 위험도 높음은 창 순서, 키 입력, 스레드처럼 순서가 중요한 곳, 중간은 분기와 배치, 낮음은 그리기 조각과 검사 코드다.

### 시작

| 파일 | 무엇을 바꿨는지 | 왜 바꿨는지 | 위험도 |
| --- | --- | --- | --- |
| [ShellSession.cpp](../native/src/ShellSession.cpp) | 분리 `ConnectDockButtons` (46)<br>새 함수 `ConnectStartButton` | 시작 버튼 연결을 따로 읽게 | 낮음 |

### 핵심

| 파일 | 무엇을 바꿨는지 | 왜 바꿨는지 | 위험도 |
| --- | --- | --- | --- |
| [ThreadLocalChecks.cpp](../native/src/core/ThreadLocalChecks.cpp) | 분리 `CheckThreadLifetime` (42)<br>새 함수 `WriteLifetimeReport` | 보고서 쓰기를 검사와 분리 | 낮음 |

### 라이브 활동 감지

| 파일 | 무엇을 바꿨는지 | 왜 바꿨는지 | 위험도 |
| --- | --- | --- | --- |
| [AssistantActivities.cpp](../native/src/custom/AssistantActivities.cpp) | 이름 `HasDictationText`→`HasAnsweringButton`<br>삭제 매개변수 `agent` | 하는 일과 다른 이름 수정 | 낮음 |
| [LiveSources.cpp](../native/src/custom/LiveSources.cpp) | 이름 `ClearInactiveTransfers`→`WatchSources`, `AddTransferDetails`→`AddClaudeItem`, `UpdateAssistantStatus`→`ReadClaude` | 하는 일과 다른 이름 수정 | 낮음 |

### 바탕화면 위젯과 미디어 이동

| 파일 | 무엇을 바꿨는지 | 왜 바꿨는지 | 위험도 |
| --- | --- | --- | --- |
| [MediaFlight.cpp](../native/src/desktop/MediaFlight.cpp) | 분리 `Begin` (53)<br>새 함수 `PlaceHost` | 날아가는 창의 자리 계산을 재생 순서와 분리 | 중간 |
| [WidgetChecks.cpp](../native/src/desktop/WidgetChecks.cpp) | 분리 `Check` (70)<br>새 함수 `CheckDesktopChild`, `CheckLostTarget` | 검사 단계를 나눠 실패 지점을 찾기 쉽게 | 낮음 |
| [WidgetExtraTiles.cpp](../native/src/desktop/WidgetExtraTiles.cpp) | 분리 `DrawAiUsage` (55)<br>새 함수 `DrawAiUsageRow` | 한 줄 그리기를 목록 계산과 분리 | 낮음 |
| [WidgetPresent.cpp](../native/src/desktop/WidgetPresent.cpp) | 분리 `Present` (43)<br>새 함수 `DrewNothing`<br>이름 `SetWidgetCorners`→`ComposeWidget` | 빈 그림 판정과 합성에 뜻이 맞는 이름 | 낮음 |
| [WidgetTodoTile.cpp](../native/src/desktop/WidgetTodoTile.cpp) | 분리 `DrawTodo` (61)<br>새 함수 `DrawTodoHeader`, `DrawTodoRow` | 머리글, 한 줄, 목록을 분리 | 낮음 |

### 작업표시줄과 상단바

| 파일 | 무엇을 바꿨는지 | 왜 바꿨는지 | 위험도 |
| --- | --- | --- | --- |
| [BarWidgetStudio.cpp](../native/src/dock/BarWidgetStudio.cpp) | 분리 `DrawStudioDetails` (92), `HandleStudioAction` (66)<br>새 함수 `DrawStudioAiUsage`, `DrawStudioMedia`, `DrawStudioReminders`, `PressStudioAiUsage`, `PressStudioFocus`, `PressStudioReminder` | 위젯 종류별 누르기와 그리기를 분리 | 중간 |
| [BarWidgets.cpp](../native/src/dock/BarWidgets.cpp) | 분리 `DrawStorageLabel` (51), `FollowCompanionLane` (42), `PlaceStudioBounds` (46)<br>새 함수 `CuratedStageChanged`, `DrawReminderCard`, `FitStudioHost`<br>이름 `DrawStorageLabel`→`DrawCardContents`, `DrawCardLabel`→`DrawWeatherCard`, `DrawTrackInk`→`DrawBatteryCard`, `DrawEmptyCard`→`DrawWorldCard`, `DrawActivityTrack`→`DrawFocusCard` | 배치 규칙과 종류별 카드를 분리하고 그리는 내용과 맞는 이름 사용 | 중간 |
| [Dock.cpp](../native/src/dock/Dock.cpp) | 분리 `AppMenu` (45), `AppsMessage` (59), `ClickStatus` (56), `Conceal` (48), `DrawPinnedItem` (52), `HandleAppTimers` (49), `MatchPinnedApps` (68), `PaintWirelessStatus` (41), `SampleLuminance` (46), `StatusMessage` (41)<br>새 함수 `DrawAttention`, `FullscreenAppChanged`, `HandleAppDelays`, `NameRunningApp`, `OwnerById`, `OwnerByProgram`, `OwnerRunning`, `PaintQuickStatus`, `RunShortcut`, `WatchCover` | 창 찾기, 전체화면, 지연 타이머, 상태 버튼을 분리하고 상단바와 겹치던 코드를 합침 | 높음 |
| [DockDisplayChecks.cpp](../native/src/dock/DockDisplayChecks.cpp) | 분리 `CheckStandaloneStatus` (115)<br>새 함수 `CheckBorderless`, `CheckFullscreenExits`, `CheckLeftOverlay`, `CheckRevealedDock`, `CheckWindowedCover`, `ShowCover` | 전체화면 검사를 상황별로 분리 | 낮음 |
| [TopBar.cpp](../native/src/dock/TopBar.cpp) | 분리 `DrawDexCapture` (45), `HandleTopAction` (54), `Luminance` (46), `PlaceTopPill` (41)<br>새 함수 `DrawTopGlyph`, `PlaceTopWindows` | 같은 버튼 그리기와 밝기 재기 중복 제거 | 중간 |
| [TopBarLiveChecks.cpp](../native/src/dock/TopBarLiveChecks.cpp) | 분리 `CheckClockSources` (61)<br>새 함수 `CheckLoadingCard`, `WriteLiveReport` | 검사와 보고서 분리 | 낮음 |
| [TopBarOutputChecks.cpp](../native/src/dock/TopBarOutputChecks.cpp) | 분리 `CheckExistingAudioRoute` (41)<br>새 함수 `PressAt` | 반복되던 누르기를 하나로 | 낮음 |
| [UpdateMenu.h](../native/src/dock/UpdateMenu.h) | 새 함수 `Ask`, `Do` | 작업표시줄과 상단바에 똑같이 있던 업데이트 메뉴를 한 곳에 | 중간 |
| [WidgetPlacementChecks.cpp](../native/src/dock/WidgetPlacementChecks.cpp) | 분리 `CheckMonitorPlacement` (42)<br>새 함수 `CheckCuratedLanes` | 검사 단계 분리 | 낮음 |
| [WindowPreview.cpp](../native/src/dock/WindowPreview.cpp) | 분리 `BuildPreviewPage` (86), `UpdateThumbnails` (68)<br>새 함수 `DesiredWidths`, `FillGroupTile`, `PlaceThumbnail`, `PlaceTileThumbnails`, `PlaceTiles`, `ThumbnailPlace` | 크기 계산, 창 묶음 채우기, 미리보기 붙이기를 분리 | 중간 |
| [WindowPreviewMotion.cpp](../native/src/dock/WindowPreviewMotion.cpp) | 분리 `MatchMorphBounds` (52)<br>새 함수 `MatchGroupTile` | 창 묶음의 이어 붙이기를 분리 | 중간 |

### 화면 합성

| 파일 | 무엇을 바꿨는지 | 왜 바꿨는지 | 위험도 |
| --- | --- | --- | --- |
| [Surface.cpp](../native/src/gfx/Surface.cpp) | 분리 `CreateSurfaceWindow` (43)<br>새 함수 `CreateTarget` | 창에 화면 합성을 잇는 부분을 분리 | 중간 |

### 아일랜드

| 파일 | 무엇을 바꿨는지 | 왜 바꿨는지 | 위험도 |
| --- | --- | --- | --- |
| [Island.cpp](../native/src/island/Island.cpp) | 분리 `UpdateClocks` (43)<br>새 함수 `UpdateBars` | 재생 막대와 시계 타이머를 분리 | 중간 |

### 시작, 검색, 빠른 설정, 알림

| 파일 | 무엇을 바꿨는지 | 왜 바꿨는지 | 위험도 |
| --- | --- | --- | --- |
| [ActivityChips.cpp](../native/src/launcher/ActivityChips.cpp) | 분리 `DrawChipFace` (50), `PaintCardActions` (43), `Refresh` (42)<br>새 함수 `DrawChipLoading`, `DrawRecordingCard`, `RetireRow`<br>이름 `CollectChipMedia`→`MarkNewItems`<br>삭제 `ReadItems`, 안 읽는 값 4개 | 녹화 카드, 로딩 막대, 줄 정리를 분리 | 중간 |
| [ActivityClockChecks.cpp](../native/src/launcher/ActivityClockChecks.cpp) | 분리 `CheckClockRelease` (46)<br>새 함수 `CheckHoldRelease` | 길게 누르기 검사를 분리 | 낮음 |
| [AppDrawerReference.cpp](../native/src/launcher/AppDrawerReference.cpp) | 분리 `DrawReferenceColumns` (41)<br>새 함수 `DrawReferenceFooter` | 검색창 줄을 격자와 분리 | 낮음 |
| [AppMenu.cpp](../native/src/launcher/AppMenu.cpp) | 분리 `ResolvePackagedAppExecutable` (83), `RunAppMenu` (47)<br>새 함수 `ManifestProgram`, `ManifestText`, `OnDock`, `PackageFolder`, `WindowsOf`<br>삭제 매개변수 `elevated` | 패키지 폴더 찾기, 목록 읽기, 실행 파일 고르기를 분리 | 중간 |
| [DetailPanel.cpp](../native/src/launcher/DetailPanel.cpp) | 분리 `SelectVolumeApp` (41)<br>새 함수 `ChoosePlan`<br>이름 `SelectVolumeApp`→`PressChoice` | 전원 관리 옵션 선택을 분리하고 이름 수정 | 낮음 |
| [FluidUnfold.cpp](../native/src/launcher/FluidUnfold.cpp) | 분리 `ApplyArrivalShape` (61), `Frame` (41), `UpdatePanelShape` (45)<br>새 함수 `DrawArrivalSearchBar`, `DrawPlainSearchBar`, `Grooved`<br>이름 변수 `at2`→`ringAt` | 패널 모양 계산과 검색창 그리기를 분리 | 중간 |
| [LauncherPanel.cpp](../native/src/launcher/LauncherPanel.cpp) | 분리 `BeginUnfold` (63), `Close` (42), `OpenReplacing` (53), `Place` (41), `PlacePanelSurface` (45), `StepUnfold` (51)<br>새 함수 `CarrySearchBar`, `ClearOwnMotion`, `CloseStatusFace`, `HideOutlineSoon`, `LogOpening`, `OpenFromStatusOf`, `PlaceWindow`, `TakeSearchBarOf` | 패널 열기, 바꾸기, 닫기의 단계를 분리 | 높음 |
| [NoticeBanners.cpp](../native/src/launcher/NoticeBanners.cpp) | 분리 `AnimateBannerSurface` (42), `Paint` (43), `Present` (47)<br>새 함수 `BannerPicture`, `GlideFrom`, `Park`, `ReadStill`<br>이름 `PaintBannerIcon`→`PaintBannerContents` | 팝업의 정지 그림, 이동, 정리를 분리 | 중간 |
| [NoticePanel.cpp](../native/src/launcher/NoticePanel.cpp) | 분리 `RefreshNoticeCount` (44)<br>새 함수 `TellNewest` | 새 알림 전달을 개수 갱신과 분리 | 낮음 |
| [QuickEdit.cpp](../native/src/launcher/QuickEdit.cpp) | 분리 `DrawPickerSearch` (50)<br>새 함수 `DrawPickItem` | 항목 하나 그리기를 목록과 분리 | 낮음 |
| [QuickPanel.cpp](../native/src/launcher/QuickPanel.cpp) | 분리 `Content` (44), `PowerMenu` (45), `SelectBoardItem` (51)<br>새 함수 `AddPicked`, `DrawQuickClock`, `EndWindows`, `PowerItems`<br>이름 `DrawConnectionLevel`→`DrawFooterBattery` | 시계, 전원 메뉴, 항목 추가를 분리 | 중간 |
| [ReferenceUiChecks.cpp](../native/src/launcher/ReferenceUiChecks.cpp) | 분리 `CheckFinderSelection` (53), `CheckQuickLayout` (55)<br>새 함수 `CheckDrawerRows`, `CheckPickerAdds` | 화면별 검사 분리 | 낮음 |
| [StartMenuChecks.cpp](../native/src/launcher/StartMenuChecks.cpp) | 분리 `CheckPhoneRow` (54)<br>새 함수 `CheckMediaPane`, `PhoneRow` | 검사와 결과 기록 분리 | 낮음 |

### 설정 창

| 파일 | 무엇을 바꿨는지 | 왜 바꿨는지 | 위험도 |
| --- | --- | --- | --- |
| [SettingsActions.cpp](../native/src/settings/SettingsActions.cpp) | 분리 `ApplyWidgetAction` (70)<br>새 함수 `ApplyReminderAction` | 리마인더 동작을 따로 | 낮음 |
| [SettingsArt.cpp](../native/src/settings/SettingsArt.cpp) | 분리 `PageHeroPreview` (84), `SectionPreview` (45)<br>새 함수 `DrawControlsMock`, `DrawDesktopMock`, `DrawLauncherMock`, `DrawNoticeMock`, `DrawPlayerMock`, `DrawSectionSketch`, `MockDot`, `PageHint` | 페이지별 미리보기 그림을 함수 하나씩으로 | 낮음 |
| [SettingsNavigationChecks.cpp](../native/src/settings/SettingsNavigationChecks.cpp) | 분리 `CheckVersionPreview` (41)<br>새 함수 `CheckSearchReturn` | 검사 단계 분리 | 낮음 |
| [SettingsPages.cpp](../native/src/settings/SettingsPages.cpp) | 분리 `AddDualClockZone` (64)<br>새 함수 `AddReminderRows`, `Trimmed` | 리마인더 설정과 공백 정리 중복 제거 | 낮음 |
| [SettingsWindow.cpp](../native/src/settings/SettingsWindow.cpp) | 분리 `Page` (48)<br>새 함수 `PaintHero`, `SummaryText` | 설명글과 미리보기를 본문 배치와 분리 | 낮음 |

### 창, 아이콘, 단축키

| 파일 | 무엇을 바꿨는지 | 왜 바꿨는지 | 위험도 |
| --- | --- | --- | --- |
| [AdminSupport.cpp](../native/src/shell/AdminSupport.cpp) | 분리 `Hook` (47)<br>새 함수 `ReleaseUnanswered` | 도우미가 답을 못 받은 경우를 분리 | 높음 |
| [AppControl.cpp](../native/src/shell/AppControl.cpp) | 분리 `Message` (43)<br>새 함수 `Resumed` | 절전 복귀 처리를 분리 | 중간 |
| [ExecutableIcon.h](../native/src/shell/ExecutableIcon.h) | 분리 `ExecutableIcon` (58)<br>새 함수 `DecodeIconResource` | 아이콘 해독을 자료 찾기와 분리 | 낮음 |
| [Icons.cpp](../native/src/shell/Icons.cpp) | 분리 `DecodeIconBitmap` (73), `Get` (46), `LoadRaw` (41)<br>새 함수 `AnswersFromCache`, `ReadPackageLogo`, `ReadShellIcon`, `ReadShellPicture`, `WindowIcon` | 창, 셸, 패키지에서 아이콘 읽기를 하나씩 분리 | 중간 |
| [SnapGroups.cpp](../native/src/shell/SnapGroups.cpp) | 분리 `Detect` (79), `Observe` (42)<br>새 함수 `AllConnected`, `ChooseTiles`, `MakeGroup`, `Remember`, `SnapCandidates`, `SnappedOn` | 붙은 창 찾기의 단계를 분리 | 중간 |
| [StartKey.cpp](../native/src/shell/StartKey.cpp) | 분리 `Check` (73), `Take` (52)<br>새 함수 `CheckHelperKeys`, `CheckOwnKeys`, `GiveChord` | 눌림 판정과 검사를 분리 | 높음 |

### 시스템 정보

| 파일 | 무엇을 바꿨는지 | 왜 바꿨는지 | 위험도 |
| --- | --- | --- | --- |
| [AiUsage.cpp](../native/src/system/AiUsage.cpp) | 분리 `ScanChatGPT` (78), `ScanClaude` (48)<br>새 함수 `FillFiveHours`, `FillWeek`, `ReadClaudeTotals`, `ReadCodexTotals` | 기록 읽기와 표시값 채우기를 분리 | 낮음 |
| [GoogleTasks.cpp](../native/src/system/GoogleTasks.cpp) | 분리 `BeginConnect` (110), `PerformSync` (51), `PromptProc` (48)<br>새 함수 `AwaitAuthCode`, `Connect`, `CreatePromptControls`, `FinishConnect`, `MergeWithLocal`, `OpenConsentPage`, `ReadAuthCode`, `ReadRemoteItems` | 로그인, 합치기, 입력창을 단계별로 분리 | 중간 |
| [MediaSession.cpp](../native/src/system/MediaSession.cpp) | 분리 `MediaSession` (62), `SubscribeToSession` (53)<br>새 함수 `BeginSession`, `FollowManager`, `JoinWatchers` | 세션 시작과 감시 연결을 분리 | 높음 |
| [TrayIcons.cpp](../native/src/system/TrayIcons.cpp) | 분리 `ReadTrayItem` (72), `TraySession` (41)<br>새 함수 `FillMissingPictures`, `FindPrograms`, `RunNext` | 프로그램 찾기와 빈 그림 채우기를 분리 | 중간 |
| [TrayPixels.cpp](../native/src/system/TrayPixels.cpp) | 분리 `Read` (62)<br>새 함수 `Prepare`, `Uniform` | 비트맵 준비와 빈 그림 판정을 분리 | 낮음 |
| [Weather.cpp](../native/src/system/Weather.cpp) | 삭제 `IID_PositionOperation` | 쓰이지 않는 코드 제거 | 낮음 |

### 공용 그리기

| 파일 | 무엇을 바꿨는지 | 왜 바꿨는지 | 위험도 |
| --- | --- | --- | --- |
| [IconShapeChecks.cpp](../native/src/ui/IconShapeChecks.cpp) | 분리 `CheckAppIdentity` (50)<br>새 함수 `CheckUnthemed` | 검사 단계 분리 | 낮음 |
| [LiveSourceView.cpp](../native/src/ui/LiveSourceView.cpp) | 분리 `CollectActions` (62), `SourceCard` (66)<br>새 함수 `CollectPrivacyActions`, `DrawActionButton`, `DrawStatusTag`, `OpenAction` | 종류별로 되풀이되던 버튼 목록과 그리기를 합침 | 중간 |
| [Material.cpp](../native/src/ui/Material.cpp) | 삭제 `FluidEdge` | 쓰이지 않는 코드 제거 | 낮음 |
| [Readability.cpp](../native/src/ui/Readability.cpp) | 분리 `Around` (61) | 밝기 재는 비트맵을 공용 코드로 | 중간 |
| [ScreenLuminance.cpp](../native/src/ui/ScreenLuminance.cpp) | 새 함수 `PrepareScratch`, `ScreenLuminance` | 작업표시줄, 상단바, 패널에 세 벌 있던 화면 밝기 재기를 한 곳에 | 중간 |

## 검사 결과

작업 전 `A1D0C7AC…`과 작업 후 `E21ABA54…`에 같은 검사를 돌렸다. 개별 검사 1,542개의 결과가 모두 같다. 격리 실행 71개 중 작업 전 68개, 작업 후 69개가 통과했다. 양쪽에서 똑같이 실패한 `reference-motion` 2개는 A1A3부터 알려진 앱 목록 높이 검사다. `native/tests`의 독립 프로그램 5개도 양쪽 모두 통과했다. 자세한 내용과 돌리지 않은 검사는 [검증 기록](../VALIDATION.md)에 있다.
