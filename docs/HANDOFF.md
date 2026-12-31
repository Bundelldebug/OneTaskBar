# 현재 상태 (인계)

고친 날: 2026-12-31, Antigravity. **지금 상태만 적습니다.** 덧붙이지 말고 해당 칸을 고쳐 씁니다(120줄 이하). 쓰는 법은 [AGENTS.md](../AGENTS.md)의 "인계"에, 지난 경과는 [HANDOFF-ARCHIVE.md](HANDOFF-ARCHIVE.md)에 있습니다.

## 한눈에

| 항목 | 값 |
| --- | --- |
| 브랜치 | `codex/release-9-5-0` |
| 마지막 앱 코드 | 7d17b40, 10.0.2 A1A1 (진행 중, 미배포) |
| 이 PC에 설치된 앱 | 10.0.1 A1A5 (배포한 파일과 같음), SHA256 `4ED2E3836D8FDC9E3E1E22DE66BAA091D813C973E315EA9FDBCFD1F2311A4258` |
| 공개된 최신 버전 | [v10.0.1-A1A5](https://github.com/Bundelldebug/OneTaskBar/releases/tag/v10.0.1-A1A5), 태그는 1933eb8. 올린 여섯 파일의 해시를 확인함 |
| 원격 | `main`과 이 브랜치 모두 1933eb8까지 푸시됨. 그 뒤는 기록·10.0.2 작업 커밋(미푸시) |
| 열린 이슈와 PR | 없음. 11과 46은 A1A5 배포 뒤 댓글을 달고 닫음 |

## 진행 중인 일

- **소유자 요청(2026-12-31):** 감사 보고서(`.qa-data/audit-1231/REPORT.md`) 수정 작업 시작, 버전 **`10.0.2 A1A1`**.
- **기준 커밋:** `97e5256` (직전 배포 앱 코드 `bd65c4b`). **설치된 앱은 아직 건드리지 않음.**
- **끝난 것 (묶음 1, 커밋 `7d17b40`, `native/out/OneTaskBarNative.exe` SHA256 `583A3E39C065BB48AB6FBE5170B4916FB440742A751E061E0599A7B10D5C3AD4`):**
  - 버전 4곳 `10.0.2 A1A1`로 갱신(`Build-Native.ps1`, `CMakeLists.txt`, `Build-Package.ps1`, `windows-build.yml`).
  - C++: `ClockCommand.h` `WM_APP+3` 분리(충돌 해소), `WindowPreview` `kRebuildTimer=4` 공유, `Loc` 뮤텍스·`loc::Copy`·단건 캐시 제거(백그라운드 `SamsungActivities`/`Weather`/`GoogleTasks` 적용), `SettingsWindow::Poster()` 수명 보호(`SettingsActions` UAF 방지), `NoticePanel`/`FolderPanel`/`Dock` `FrameClock::Stop` 보강, `FolderPanel` 빈 문자열·숨김 가드, `TileDrag` OOB 가드, `DockOverflow`/`TrayPanel` 전역 `hooked` 해제, `LiveSources` `background::Run` 전환(스레드 누수 해소)·`StopPrismOverride` 순서 교정, `Power.cpp` `flowCached` 락 안 읽기, `ScreenLuminance` `GdiFlush()`, `main.cpp` `Stop*()` COM 해제 전 실행, `SettingsArt` 캐시 해제·`restTimer` 정리, `CoInitializeEx` 결과 검사 보강.
  - Rust: `pin.rs`/`mini.rs`/`pick.rs` `RefCell<T>`로 `WndProc` 재진입 `&mut` UB 해소, `clip_image.rs` 포인터 널 방어, `power_plan.rs` `quiet()` COM MTA 초기화, `tips.rs` DPI별 `HFONT` 캐시, `app_mute.rs`/`screens.rs` `saturating_sub` 및 `reading` 레이스 수정, `clip.rs` `biSize>=40` 및 총 픽셀 상한 검증.
  - **검사 결과:** Rust `163 passed, 0 failed, 5 ignored`(신규 널/DIB 테스트 포함). x64 빌드 성공. 대상 프로브 `.qa-data/fix-10-0-2-b1`: `loc`, `activity`, `clock-controls`, `thread-lifetime`, `notice`, `options` 총 10건 **모두 통과(failed 0)**.
- **남은 것 / 바로 실행할 다음 한 단계:** 묶음 2 수정 시작 — CPU 폭주·무한 애니메이션(`WaveReel`, `NowBar` 마퀴, `MediaCard`, `Island` 숨김/180fps, `Dock` `unplugAt`, `NowBarOutput`, `ActivityChips`, 페인트 중 디스크 I/O·블러, `LiveSources` `"stop"` 오탐/Discord 버튼명/`AntigravityWriting`/`MicrophoneMuted`). 그다음 묶음 3(검사 신뢰도·`AdminSupport`·`clicks.rs`·`SettingsPages`·`PanelProbe.tmp`).

**이전 상태 메모(A1A4~A1A5):**
- Setup `Wacatac.B!ml` 감지는 A1A5에서 소유자가 정상 다운로드 확인(2026-12-31). 재발 시 [DEFENDER_REPORT.md](DEFENDER_REPORT.md)대로 제출.
- 최적화 기준: 최악 조건 대신 실사용 조건으로 측정, 사람이 알아볼 수 없는 변화 허용([AGENTS.md](../AGENTS.md) 규칙 3·4).
- 검사 시간이 기므로 고치는 동안에는 관련 검사만, 긴 측정·전체 검사는 다 고친 뒤 마지막에 한 번만 돌림.

## 알려진 문제 (고치지 않음)

2026-12-29 및 2026-12-31 감사 결과. 상세 근거는 `.qa-data/audit-1231/REPORT.md`.

- **묶음 2 예정 — 음악 재생 CPU 급등(실사용 8.6~21%, 37.7→180 fps):** `WaveReel.cpp:69` 180Hz+고DPI 예산 초과 폴백, 비-`referenceStyle` 긴 곡명 마퀴 180 FPS 폴백, `MediaCard.cpp` 180 FPS 베지어 재그리기, `Island.cpp` 180 FPS 전체 렌더·숨김 시 미정지, `ActivityChips.cpp` 열린 카드 180 FPS 폴백.
- **묶음 2 예정 — 끝나지 않는 애니메이션:** `Dock.cpp:1686-1699` 충전 해제 중 재연결 시 `unplugAt` 미초기화(`kBoltTimer`), `NowBarOutput.cpp:16-24` 출력 선택기 열 때 `&waveFrames` 미정지.
- **묶음 2 예정 — 페인트 중 디스크 I/O·동기 작업 및 `LiveSources`:** `DetailPanel`/`WidgetClockTiles`/`Fluid`/`NotificationActivities`, `LiveSources` `"stop"` 오탐·Discord 종료 버튼명 불일치·`AntigravityWriting`·`MicrophoneMuted` 중복, `EnumWindows` 중복·Electron 전체 UIA 순회(간헐 9~11% 급등).
- **묶음 3 예정 — 검사·안티패턴:** 영어 설정 키보드 검사 2줄 실패(`SettingsNavigationChecks.cpp`, 포커스 스크롤 버그 동반), `companion` 1줄 실패(`CompanionFullscreen.cpp:9-11`) 및 5개 모드 목록 누락, CI `widgets` 100초 타임아웃 및 실패 시 초록색 종료(`windows-build.yml:196`), `AdminSupport.cpp` 한국어 판정·동기 `ShowWindow`·SID 경계, `clicks.rs` 클릭마다 스레드+창 생성, `SettingsPages` 중복/키 역전, `PanelProbe.tmp`.
- **판정 없는 검사 모드 확인:** `band`, `drop`, `hud`, `island`, `launch`, `chips`(및 `nowbar-ink`, `compositor`, `start-data`)는 `void` 함수로 무조건 `return 0`.
- **원인 미상 유지:** `native.log` 아이콘 준비 메시지(`0x80e1`) 2.4초 멈춤 1회(2026-12-30), `buds` 간헐 실패 1회, `dock-row-motion` 간헐 실패. (별도 `WM_LBUTTONUP` 1.36~7.78초 멈춤은 `AdminSupport.cpp` 동기 `ShowWindow` 후보.)
- **남은 안전성·메모리 항목(묶음 1 외):** `LiveSources` `DoNotDisturb` 동시 접근, `CrashLog.cpp` 무검증 `RSP`·힙 할당, `dim.rs`/`darker.rs` 창 실패 시 고착, `screens.rs` 재활용 `HWND`, `backup.rs` 롤백, `ai_scan.rs` 오버플로우, `report.rs`, `pick.rs` `GetDC`, `access.rs`/`lunar.rs` 누수, `wifi_share.rs` 평문 잔존, `DoNotDisturb.cpp:125` `CoInitializeEx`, `Power.cpp` 파이프 대기 순서.
- `TrayContextHideOverflow`(PR 42)는 기본 꺼짐, 이 PC에서만 켜서 동작 확인(2026-12-30).

## 새 지침에 어긋나는 기존 코드

- **남은 고정값:** 개별 글자 위치/크기, `Text.cpp:37` `ko-kr` 고정, `pick.rs`/`tips.rs` `"Malgun Gothic"` 고정, `holidays.rs` 공휴일 한국어 고정, `loc::Say` 80회+ 및 동적 한국어 연결, `SearchData.cpp:176` `\\Downloads` 고정. 아일랜드 주 모니터 고정은 의도한 동작.
- **프로덕션/테스트 혼입:** `CMakeLists.txt:39` `GLOB_RECURSE`, 앱 코드 내 `ONETASKBAR_*` 분기, Rust `otb_*_probe`, `auto&` 축약 템플릿 625개+`static` 291개.
- **측정 도구:** `Measure-Work.ps1`은 AI 응답 중 미생성. `Test-NativeSession.ps1 -Answering`은 활동 3개라 칩이 접힘.

## 확인하지 못한 것

- `10.0.2 A1A1` 묶음 1은 ARM64 빌드, 전체 검사(`Test-All.ps1` 세션 포함), 실사용 측정, 설치 적용을 아직 하지 않음.
- 실제 마우스로 설정 창 가장자리, 시작 화면 타일, 독 앱 끌기. 세로 독, 다른 프로그램 트레이 메뉴.
- 여러 모니터·서로 다른 배율, 배터리 사용, 실제 ARM PC, 실제 Windows 10 PC(이슈 11, Server 2022에서만 확인).
- 이슈 46: Windows 설정을 실제로 켠 상태에서 독 우클릭. 녹음 중·실제 브라우저 다운로드 표시, 듀얼 시계·날씨 링크 언어, 터치 키보드 단추, 다른 모니터에서 설정 열기.

## 건드리지 말 것

- `.gitignore`의 표시(줄바꿈 차이뿐), 추적되지 않은 `PORT_FROM_VELORABAR.md`, `native/.build-stable/`, `native/.build-tmp.pl`. 이전부터 있던 것이며 소유자의 말 없이 지우거나 커밋하지 않습니다.
- `PORT_FROM_VELORABAR.md`는 A1A9에서 반영한 옛 문서입니다. 다시 시작하지 않습니다.
- `.worktrees/`의 작업 폴더들은 지난 작업의 것입니다.
