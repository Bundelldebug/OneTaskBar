# 현재 상태 (인계)

고친 날: 2027-01-01, Claude Code. **지금 상태만 적습니다.** 덧붙이지 말고 해당 칸을 고쳐 씁니다(120줄 이하). 쓰는 법은 [AGENTS.md](../AGENTS.md)의 "인계"에, 지난 경과는 [HANDOFF-ARCHIVE.md](HANDOFF-ARCHIVE.md)에 있습니다.

## 한눈에

| 항목 | 값 |
| --- | --- |
| 브랜치 | `codex/release-9-5-0` |
| 마지막 앱 코드 | `27a56ee` (`10.0.2 A1A4`) |
| 이 PC에 설치된 앱 | `10.0.2 A1A4`, SHA256 `5B1EFCC8AF27945F80C86768D12DE042698BC59316B167D20474F6511B91FD5E`, PID `34900`·`47752` |
| 공개된 최신 버전 | [v10.0.2-A1A4](https://github.com/Bundelldebug/OneTaskBar/releases/tag/v10.0.2-A1A4) (올린 파일의 해시 확인). A1A3은 소유자에게 인스톨러로만 보냈고 공개하지 않음 |
| 원격 | 이 문서의 커밋까지 푸시. `main`은 그대로 |
| 열린 이슈와 PR | 없음 |

## 진행 중인 일

- 없음. A1A4(너비 자동 모드, 매초 갱신, 좁은 화면의 플레이어)를 설치하고 공개했습니다. 결과는 [VALIDATION.md](../VALIDATION.md) 맨 위.
- 노트북에는 너비 160이 저장되어 있어, 소유자가 그 PC에서 "미디어 플레이어 너비 자동"을 켜야 자동이 됩니다.
- 다음 한 단계: 새 요청을 기다립니다. 새 버전을 스스로 시작하지 않습니다.

## 알려진 문제 (고치지 않음)

2026-12-31 감사 결과(`.qa-data/audit-1231/REPORT.md`) 가운데 이번 범위에서 남겨 둔 항목과 간헐 관찰:

- **10.0.2 A1A1 이하의 종료 결함**(충돌 `0x125240`, 멈춤)은 A1A2에서 고쳤습니다. 설치한 뒤 네 번 끄고 켜서 다시 나오지 않았습니다. 옛 버전에서 올릴 때는 마지막으로 한 번 나올 수 있습니다.
- **간헐/원인 미상:**
  - 음악 재생 중 메모리가 60초에 약 10 MB 오름(A1A2 12.4, A1A4 9.5, 한 번씩 잼). 원인 모름, 더 길게는 재지 않음.
  - A1A4는 음악 재생 때 A1A2보다 프로세서를 한 코어의 0.1~0.24% 더 씀(세 번 모두). 칩을 매초 그리는 몫으로 보이지만 확인하지 않음.
  - 플레이어 움직임의 늦은 프레임이 `d53f02d` 뒤로 쌍마다 1~2개 많음. 원인 모름. (AI 답변 중에 높던 값은 A1A2 측정에서 다시 나오지 않음)
  - `rows-95` 개발 중 1회 `0xC0000374`(`4ACEB1CA`, `37544d2` 이전). 이후 3회 모두 exit 0, 원인 모름.
  - `reference-motion-95` 1회 실패(`Two DeX rows fit a compact drawer with 208 DIP search`, `ship-10-0-2-a1a1-r3`). 단독 재실행 2/2 통과, 타이밍 추정.
  - `buds-95` 외부 클릭 닫힘(`ship-10-0-2-a1a1-r2`). `r3`에서 통과.
  - 이전 기록 유지: `native.log` 아이콘 준비 메시지(`0x80e1`) 2.4초 멈춤 1회(2026-12-30), `dock-row-motion` 간헐 실패.
- **남은 최적화 후보(규칙 4 검토 필요):** `MediaCard.cpp` 180 FPS 베지어 물결, `Island.cpp` 180 FPS 전체 렌더, `ActivityChips.cpp` 열린 카드 폴백.
- **구조/안티패턴:** `CMakeLists.txt:39` `GLOB_RECURSE`(프로덕션에 테스트 포함), 앱 코드 내 `ONETASKBAR_*` 분기, Rust `otb_*_probe`, `auto&` 축약 템플릿, `SettingsPages` `FluidSpeedPercent`↔`FluidMotionSpeed` 이름 역전 및 3단계 재구성, CI `windows` 실패 시 초록색 종료, `companion` 등 5개 모드 `Test-All.ps1` 누락, `band`/`drop`/`hud`/`island`/`launch`/`chips` 판정 부재, `PanelProbe.tmp`.
- `TrayContextHideOverflow`(PR 42)는 기본 꺼짐.

## 새 지침에 어긋나는 기존 코드

- `Text.cpp:37` `ko-kr` 고정, `pick.rs`/`tips.rs` `"Malgun Gothic"` 고정, `holidays.rs` 공휴일 한국어 고정, `loc::Say` 분산 및 일부 UI 동적 한국어 연결(`ClipboardPanel` 등). 아일랜드 주 모니터 고정은 의도한 동작.

## 확인하지 못한 것

- 실제로 최소화한 AI 앱과 시계 앱에서의 초 갱신, 소유자의 노트북에서의 A1A4.
- DWM 합성기 사이클 수치(이번 `2f3b24a` 전후 측정은 앱 사이클/메모리/모션 기준).
- 실제 ARM64 PC, 실제 Windows 10 PC, 실제 마우스로 설정 창 가장자리·시작 타일·독 끌기, 다른 모니터·서로 다른 배율, 배터리 사용, 녹음 중·실제 브라우저 다운로드 표시.

## 건드리지 말 것

- `.gitignore`의 표시(줄바꿈 차이뿐), 추적되지 않은 `PORT_FROM_VELORABAR.md`, `native/.build-stable/`, `native/.build-tmp.pl`. 이전부터 있던 것이며 소유자의 말 없이 지우거나 커밋하지 않습니다.
- `PORT_FROM_VELORABAR.md`는 A1A9에서 반영한 옛 문서입니다. 다시 시작하지 않습니다.
- `.worktrees/`의 작업 폴더들은 지난 작업의 것입니다.
