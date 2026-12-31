# 현재 상태 (인계)

고친 날: 2026-12-31, Antigravity. **지금 상태만 적습니다.** 덧붙이지 말고 해당 칸을 고쳐 씁니다(120줄 이하). 쓰는 법은 [AGENTS.md](../AGENTS.md)의 "인계"에, 지난 경과는 [HANDOFF-ARCHIVE.md](HANDOFF-ARCHIVE.md)에 있습니다.

## 한눈에

| 항목 | 값 |
| --- | --- |
| 브랜치 | `codex/release-9-5-0` |
| 마지막 앱 코드 | bd65c4b, 10.0.1 A1A5 |
| 이 PC에 설치된 앱 | 배포한 파일과 같음, SHA256 `4ED2E3836D8FDC9E3E1E22DE66BAA091D813C973E315EA9FDBCFD1F2311A4258` |
| 공개된 최신 버전 | [v10.0.1-A1A5](https://github.com/Bundelldebug/OneTaskBar/releases/tag/v10.0.1-A1A5), 태그는 1933eb8. 올린 여섯 파일의 해시를 확인함 |
| 원격 | `main`과 이 브랜치 모두 1933eb8까지 푸시됨. 그 뒤는 이 문서의 기록 커밋뿐 |
| 열린 이슈와 PR | 없음. 11과 46은 A1A5 배포 뒤 댓글을 달고 닫음 |

## 진행 중인 일

- **소유자 요청(2026-12-31):** 문제점 발견 작업 시작(코딩이 이상하게 된 곳 위주, 이후 교차 작업 예정).
- **기준 커밋:** `d5f0425` (앱 코드 `bd65c4b`). **앱 소스는 아직 수정하지 않음.**
- **끝난 것:** C++(`native/src/` 647파일)·Rust(`native/rust/otb_core/src/` 78파일)·빌드/CI 스크립트 정적 감사와 `native.log`/기존 `.qa-data/` 분석. 상세 목록(`파일:줄`, 원인, 수정 방향)은 `.qa-data/audit-1231/REPORT.md`에 저장함.
- **핵심 발견 요약:**
  - `WM_APP + 2` 충돌로 시계 제어 결과 수신 코드 영구 도달 불가(`Activities.cpp:29` vs `ClockCommand.h:10`).
  - 기계적 분할 흔적(`auto&` 축약 템플릿 625개+`static` 291개), 프로덕션 exe에 테스트/프로브 76파일(14.3%) 및 `ONETASKBAR_*` 분기 혼입.
  - 치명 안전성/동시성: Rust `WndProc` 재진입 `&mut` UB(`pin.rs`, `mini.rs`, `pick.rs`), 백그라운드 `loc::T()` 레이스, `SettingsActions`/`NoticePanel`/`FolderPanel`/`Dock`/`DockOverflow`/`TrayPanel` UAF, `TileDrag`/`FolderPanel` OOB, `LiveSources` 종료 레이스·스레드 핸들 누수·`MicrophoneMuted` UI 스레드 동기 COM 중복, `Power.cpp` `flowCached` 레이스.
  - `AdminSupport.cpp`: 한국어 문구 비교로 성공 판정, 동기 `ShowWindow`(클릭 멈춤 유력 원인), SID 접두사 비교. `clicks.rs`: 클릭마다 OS 스레드+창 생성.
  - 기존 "원인 모름" 6건 규명(아래 "알려진 문제"에 반영).
- **남은 것 / 바로 실행할 다음 한 단계:** 소유자가 우선순위를 고르면 묶음별로 수정 시작(권장 1순위: `.qa-data/audit-1231/REPORT.md` 6절 1번 치명 버그·UB 묶음 — `WM_APP+2` 충돌, `loc::T` 레이스, Rust `&mut` UB, C++ UAF/OOB).

**이전 상태 메모(A1A4~A1A5):**
- Setup의 `Wacatac.B!ml` 감지는 A1A5에서 소유자가 정상 다운로드 확인(2026-12-31). 재발 시 [DEFENDER_REPORT.md](DEFENDER_REPORT.md)대로 제출.
- 최적화 기준: 최악 조건 대신 실사용 조건으로 측정, 사람이 알아볼 수 없는 변화 허용([AGENTS.md](../AGENTS.md) 규칙 3·4).
- A1A4~A1A5: AI 칩 빛/독 바쁜 막대/도는 음반을 DirectComposition 이동으로 전환(`gfx/MovingPicture`, `gfx/RunningLight`), 접힌 칩 프레임 중지. 음악 막대 물결은 반투명 겹침 우려로 미이전. 쉬는 상태 CPU 0.5~0.9%는 흔들림 폭 안.
- 검사 시간이 기므로 고치는 동안에는 관련 검사만, 긴 측정·전체 검사는 마지막에 한 번만 돌림.

## 알려진 문제 (고치지 않음)

2026-12-29 및 2026-12-31 감사 결과. 상세 근거는 `.qa-data/audit-1231/REPORT.md`.

- **음악 재생 CPU 급등(실사용 8.6~21%, A1A3 37.7→A1A4 180 fps) 원인 규명:** `WaveReel.cpp:69` 180Hz+고DPI 예산 초과 폴백, 비-`referenceStyle` 긴 곡명 마퀴 180 FPS 폴백, `MediaCard.cpp` 180 FPS 베지어 재그리기, `Island.cpp` 180 FPS 전체 렌더·숨김 시 미정지, `ActivityChips.cpp` 열린 카드 180 FPS 폴백.
- **끝나지 않는 애니메이션(`[clock] animating for`) 추가 원인:** `Dock.cpp:1686-1699` 충전 해제 중 재연결 시 `unplugAt` 미초기화(`kBoltTimer` 180 FPS), `NowBarOutput.cpp:16-24` 출력 선택기 열 때 `&waveFrames` 미정지.
- **영어 설정 키보드 검사 2줄 실패 원인 규명:** 메모리에서만 한국어 전환 후 첫 `VK_SPACE`가 `loc::Reload(en)`를 일으켜 줄바꿈 증가로 `LivePrismOverride`가 뷰포트 아래로 밀림(`SettingsNavigationChecks.cpp:202-252`, 실제 UI 포커스 스크롤 버그 포함).
- **`companion` 검사 1줄 실패·목록 누락 원인 규명:** `CompanionFullscreen.cpp:9-11`의 같은 프로세스 제외로 `TopBarFullscreenChecks.cpp:10-22`가 항상 실패. 5개 모드가 `Test-All.ps1`에 없음.
- **CI `widgets` 시간 초과·초록색 표시 원인 규명:** `WidgetChecks.cpp` 최소 108~113초 소요 vs CI 타임아웃 100초(`windows-build.yml:196`, 실패 시 `throw` 없음).
- **실사용 간헐 CPU 9~11% 급등 원인:** `LiveSources.cpp`의 `EnumWindows` 중복·Electron 전체 UIA 순회·타이머 비분산(COM/UIA MTA 워커 급등). `"stop"` 오탐(`desktop`/`stopwatch`), Discord 종료 버튼명 불일치, `AntigravityWriting` 타이밍 결함 포함.
- **판정 없는 검사 모드 확인:** `band`, `drop`, `hud`, `island`, `launch`, `chips`(및 `nowbar-ink`, `compositor`, `start-data`)는 `void` 함수로 무조건 `return 0`.
- **원인 미상 유지:** `native.log`의 아이콘 준비 메시지(`0x80e1`) 2.4초 멈춤 1회(2026-12-30), `buds` 간헐 실패 1회, `dock-row-motion` 간헐 실패. (별도 `WM_LBUTTONUP` 1.36~7.78초 멈춤은 `AdminSupport.cpp` 동기 `ShowWindow` 후보.)
- 가장 긴 한 프레임(63~69 ms)은 패널 열기 호출 자체(화면 읽기·첫 그리기·창 띄우기).
- `TrayContextHideOverflow`(PR 42)는 기본 꺼짐, 이 PC에서만 켜서 동작 확인(2026-12-30).

## 새 지침에 어긋나는 기존 코드

- **남은 고정값:** 개별 글자 위치/크기, `Text.cpp:37` `ko-kr` 고정, `pick.rs`/`tips.rs` `"Malgun Gothic"` 고정, `holidays.rs` 공휴일 한국어 고정, `loc::Say` 80회+ 및 동적 한국어 연결, `SearchData.cpp:176` `\\Downloads` 고정. 아일랜드 주 모니터 고정은 의도한 동작.
- **프로덕션/테스트 혼입:** `CMakeLists.txt:39` `GLOB_RECURSE`, 앱 코드 내 `ONETASKBAR_*` 분기, Rust `otb_*_probe`.
- **측정 도구:** `Measure-Work.ps1`은 AI 응답 중 미생성. `Test-NativeSession.ps1 -Answering`은 활동 3개라 칩이 접힘.

## 확인하지 못한 것

- 2026-12-31 감사는 정적 분석이며, 수정·재빌드·런타임 재현/측정은 아직 하지 않음.
- 실제 마우스로 설정 창 가장자리, 시작 화면 타일, 독 앱 끌기. 세로 독, 다른 프로그램 트레이 메뉴.
- 여러 모니터·서로 다른 배율, 배터리 사용, 실제 ARM PC, 실제 Windows 10 PC(이슈 11, Server 2022에서만 확인).
- 이슈 46: Windows 설정을 실제로 켠 상태에서 독 우클릭. 새 Setup을 이 PC에서 직접 실행.
- 녹음 중 표시·실제 브라우저 다운로드 표시, 듀얼 시계·날씨 링크 언어, 터치 키보드 단추, 다른 모니터에서 설정 열기.
- 9C1AEB73에서 빛의 늦은 프레임·가장 긴 프레임, 칩 없는 쉬는 상태 미측정.

## 건드리지 말 것

- `.gitignore`의 표시(줄바꿈 차이뿐), 추적되지 않은 `PORT_FROM_VELORABAR.md`, `native/.build-stable/`, `native/.build-tmp.pl`. 이전부터 있던 것이며 소유자의 말 없이 지우거나 커밋하지 않습니다.
- `PORT_FROM_VELORABAR.md`는 A1A9에서 반영한 옛 문서입니다. 다시 시작하지 않습니다.
- `.worktrees/`의 작업 폴더들은 지난 작업의 것입니다.
