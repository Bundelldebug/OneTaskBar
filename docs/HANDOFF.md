# 현재 상태 (인계)

고친 날: 2026-12-31, Antigravity. **지금 상태만 적습니다.** 덧붙이지 말고 해당 칸을 고쳐 씁니다(120줄 이하). 쓰는 법은 [AGENTS.md](../AGENTS.md)의 "인계"에, 지난 경과는 [HANDOFF-ARCHIVE.md](HANDOFF-ARCHIVE.md)에 있습니다.

## 한눈에

| 항목 | 값 |
| --- | --- |
| 브랜치 | `codex/release-9-5-0` |
| 마지막 앱 코드 | 37544d2, 10.0.2 A1A1 (최적화·배포 진행 중) |
| 이 PC에 설치된 앱 | 10.0.1 A1A5 (배포한 파일과 같음), SHA256 `4ED2E3836D8FDC9E3E1E22DE66BAA091D813C973E315EA9FDBCFD1F2311A4258` |
| 공개된 최신 버전 | [v10.0.1-A1A5](https://github.com/Bundelldebug/OneTaskBar/releases/tag/v10.0.1-A1A5), 태그는 1933eb8. 올린 여섯 파일의 해시를 확인함 |
| 원격 | `main`과 이 브랜치 모두 1933eb8까지 푸시됨. 그 뒤는 기록·10.0.2 작업 커밋(미푸시) |
| 열린 이슈와 PR | 없음. 11과 46은 A1A5 배포 뒤 댓글을 달고 닫음 |

## 진행 중인 일

- **소유자 요청(2026-12-31):** 감사 보고서(`.qa-data/audit-1231/REPORT.md`) 수정 작업 진행, 버전 **`10.0.2 A1A1`**. **설치된 앱은 아직 건드리지 않음.**
- **끝난 것:**
  - **묶음 1 (`7d17b40`, SHA256 `583A3E39...`):** 버전 4곳 `10.0.2 A1A1` 갱신. `WM_APP+3` 분리, `WindowPreview` 타이머 4 공유, `Loc` 뮤텍스·`loc::Copy`·단건 제거(백그라운드 3곳), `SettingsWindow::Poster()`(`SettingsActions` UAF 방지), `NoticePanel`/`FolderPanel`/`Dock` `FrameClock::Stop`, `TileDrag` OOB, `DockOverflow`/`TrayPanel` `hooked` 해제, `LiveSources` `background::Run`·`StopPrismOverride` 순서, `Power.cpp` `flowCached` 락, `ScreenLuminance` `GdiFlush`, `main.cpp` `Stop*()` 순서, `SettingsArt` 해제·`restTimer`, `CoInitializeEx` 검사 보강. Rust `pin`/`mini`/`pick` `RefCell<T>`, `clip_image` 널 방어, `power_plan` MTA, `tips` DPI별 `HFONT`, `app_mute`/`screens` `saturating_sub`, `clip` `biSize>=40`·픽셀 상한. 검증: Rust `163 passed, 0 failed, 5 ignored`, `.qa-data/fix-10-0-2-b1` 10건 통과.
  - **묶음 2 (`04fb4da`, `native/out/OneTaskBarNative.exe` SHA256 `C4B3C73BDA1AF7A51F7DCB454DE9D913064C8EC2E1E6B6FBC4E2210ACDF30500`):** `Dock` 충전 해제 중 재연결 시 `unplugAt`·`kBoltTimer` 중지, `NowBarOutput`/`NowBar` `&waveFrames`·`&mediaWidth`·`kRingTimer` 정리, `Island` `WM_SHOWWINDOW` 숨김 시 `kBars`/`kScroll`/`kClock`/`headlinePlayer` 정지 및 `IsWindowVisible` 가드, `SearchPanel` `kMoneyTimer`·`DetailPanel` `kBlinkTimer`/`kReloadTimer`/`kSpinTimer` 해제, `DetailPanel` `blurEnabled` 캐시, `Fluid` 배경화면 디코딩 5초 백오프, `LiveSources` `"stop"` 단어 경계·받아쓰기/녹음 제외·Discord 종료 버튼명 통합·`MicrophoneMuted` 오프스레드화, `AntigravityWriting` 파일 시각 간격 기반 판정, `AdminSupport` `SetResult` 반환·SID 토큰 경계 검사, `CompanionFullscreen` `allowOwnProcess`(기본 `false`), `SettingsNavigationChecks` 언어 저장·복원, `SettingsWindow` 포커스 화면 안 복귀, `SettingsPages` 중복 2줄 제거, CI `widgets` 타임아웃 240초.
  - **묶음 2 검사 결과 (`.qa-data/fix-10-0-2-b2`):** `options`, `rows`, `activity`, `nowbar-order`, `nowbar-reference`, `island-reference`, `dock-power`, `live-cards`, `notice` **17건 모두 통과(failed 0)**. `--companion-test` **rc=0, FAIL 0건(203줄)**. 영어 `--options-test` **`passed=True` (controls 16, navigation 26, 실패 0)**.
- **남은 것 / 바로 실행할 다음 한 단계:** 소유자 확인 후 (1) 눈에 보일 수 있는 움직임 최적화(규칙 4: `MediaCard` 180 FPS 물결, `WaveReel` 예산 폴백, `NowBar` 긴 제목 마퀴, `Island` 180 FPS, `ActivityChips` 열린 카드 폴백), (2) 묶음 3(`clicks.rs` 스레드·창 재사용, `AdminSupport` 비동기 `ShowWindow`, 남은 안전성/안티패턴·`auto&` 정리, CI `windows` 실패 판정), (3) 전체 검사·실사용 측정·ARM64 빌드·적용.

**이전 상태 메모(A1A4~A1A5):**
- Setup `Wacatac.B!ml` 감지는 A1A5에서 소유자가 정상 다운로드 확인(2026-12-31). 재발 시 [DEFENDER_REPORT.md](DEFENDER_REPORT.md)대로 제출.
- 최적화 기준: 최악 조건 대신 실사용 조건으로 측정, 사람이 알아볼 수 없는 변화 허용([AGENTS.md](../AGENTS.md) 규칙 3·4).
- 검사 시간이 기므로 고치는 동안에는 관련 검사만, 긴 측정·전체 검사는 다 고친 뒤 마지막에 한 번만 돌림.

## 알려진 문제 (고치지 않음)

2026-12-29 및 2026-12-31 감사 결과. 상세 근거는 `.qa-data/audit-1231/REPORT.md`.

- **음악 재생 CPU 급등(실사용 8.6~21%, 37.7→180 fps):** `Island` 숨김 시 공회전은 `04fb4da`에서 해소. 보이는 상태의 `WaveReel.cpp:69` 예산 초과 폴백, 비-`referenceStyle` 긴 곡명 마퀴 180 FPS, `MediaCard.cpp` 180 FPS 베지어 재그리기, `Island.cpp` 180 FPS 전체 렌더, `ActivityChips.cpp` 열린 카드 폴백은 규칙 4 검토 후 진행 예정.
- **페인트 중 디스크 I/O·동기 작업 및 `LiveSources`:** `WidgetClockTiles.cpp:316`, `NotificationActivities.cpp:177-180`, `Refraction`/`QuickPanel`/`BarWidgets`/`NoticeBanners` 매 페인트 업로드·캡처, `LiveSources` `EnumWindows` 중복·Electron 전체 UIA 순회(간헐 9~11% 급등).
- **묶음 3 예정 — 검사·안티패턴:** `companion` 등 5개 모드 `Test-All.ps1` 누락, CI `windows` 실패 시 초록색 종료(`windows-build.yml:208`), `AdminSupport.cpp` 동기 `ShowWindow`, `clicks.rs` 클릭마다 스레드+창 생성, `SettingsPages` `FluidSpeedPercent`↔`FluidMotionSpeed` 이름 역전·3단계 재구성, `PanelProbe.tmp`, `band`/`drop`/`hud`/`island`/`launch`/`chips` 판정 부재.
- **원인 미상 유지:** `native.log` 아이콘 준비 메시지(`0x80e1`) 2.4초 멈춤 1회(2026-12-30), `buds` 간헐 실패 1회, `dock-row-motion` 간헐 실패. (별도 `WM_LBUTTONUP` 1.36~7.78초 멈춤은 `AdminSupport.cpp` 동기 `ShowWindow` 후보.)
- **남은 안전성·메모리 항목(묶음 1·2 외):** `LiveSources` `DoNotDisturb` 동시 접근, `CrashLog.cpp` 무검증 `RSP`·힙 할당, `dim.rs`/`darker.rs` 창 실패 시 고착, `screens.rs` 재활용 `HWND`, `backup.rs` 롤백, `ai_scan.rs` 오버플로우, `report.rs`, `pick.rs` `GetDC`, `access.rs`/`lunar.rs` 누수, `wifi_share.rs` 평문 잔존, `DoNotDisturb.cpp:125` `CoInitializeEx`, `Power.cpp` 파이프 대기 순서, `QuickPanel`/`StartMenu` 숨김 정리.
- `TrayContextHideOverflow`(PR 42)는 기본 꺼짐, 이 PC에서만 켜서 동작 확인(2026-12-30).

## 새 지침에 어긋나는 기존 코드

- **남은 고정값:** 개별 글자 위치/크기, `Text.cpp:37` `ko-kr` 고정, `pick.rs`/`tips.rs` `"Malgun Gothic"` 고정, `holidays.rs` 공휴일 한국어 고정, `loc::Say` 80회+ 및 동적 한국어 연결, `SearchData.cpp:176` `\\Downloads` 고정. 아일랜드 주 모니터 고정은 의도한 동작.
- **프로덕션/테스트 혼입:** `CMakeLists.txt:39` `GLOB_RECURSE`, 앱 코드 내 `ONETASKBAR_*` 분기, Rust `otb_*_probe`, `auto&` 축약 템플릿 625개+`static` 291개.
- **측정 도구:** `Measure-Work.ps1`은 AI 응답 중 미생성. `Test-NativeSession.ps1 -Answering`은 활동 3개라 칩이 접힘.

## 확인하지 못한 것

- `10.0.2 A1A1` 묶음 1·2는 ARM64 빌드, 전체 검사(`Test-All.ps1` 세션 포함), 실사용 측정, 설치 적용을 아직 하지 않음.
- 실제 마우스로 설정 창 가장자리, 시작 화면 타일, 독 앱 끌기. 세로 독, 다른 프로그램 트레이 메뉴.
- 여러 모니터·서로 다른 배율, 배터리 사용, 실제 ARM PC, 실제 Windows 10 PC(이슈 11, Server 2022에서만 확인).
- 이슈 46: Windows 설정을 실제로 켠 상태에서 독 우클릭. 녹음 중·실제 브라우저 다운로드 표시, 듀얼 시계·날씨 링크 언어, 터치 키보드 단추, 다른 모니터에서 설정 열기.

## 건드리지 말 것

- `.gitignore`의 표시(줄바꿈 차이뿐), 추적되지 않은 `PORT_FROM_VELORABAR.md`, `native/.build-stable/`, `native/.build-tmp.pl`. 이전부터 있던 것이며 소유자의 말 없이 지우거나 커밋하지 않습니다.
- `PORT_FROM_VELORABAR.md`는 A1A9에서 반영한 옛 문서입니다. 다시 시작하지 않습니다.
- `.worktrees/`의 작업 폴더들은 지난 작업의 것입니다.
