# 현재 상태 (인계)

고친 날: 2027-01-01, Claude Code. **지금 상태만 적습니다.** 덧붙이지 말고 해당 칸을 고쳐 씁니다(120줄 이하). 쓰는 법은 [AGENTS.md](../AGENTS.md)의 "인계"에, 지난 경과는 [HANDOFF-ARCHIVE.md](HANDOFF-ARCHIVE.md)에 있습니다.

## 한눈에

| 항목 | 값 |
| --- | --- |
| 브랜치 | `codex/release-9-5-0` |
| 마지막 앱 코드 | 너비 자동 모드와 매초 갱신(이 문서와 같은 커밋). 버전 표시는 `10.0.2 A1A4`. 소유자에게 보낸 A1A3 인스톨러에는 이 수정이 없음 |
| 이 PC에 설치된 앱 | `10.0.2 A1A2` (배포한 파일과 같음), SHA256 `C320CEB1C66FE372D9CDB29D5C841009D3E77EF4D99CAEB99C69E59C4A163E1A`, PID `21108`·`30144` |
| 공개된 최신 버전 | [v10.0.2-A1A2](https://github.com/Bundelldebug/OneTaskBar/releases/tag/v10.0.2-A1A2) (올린 파일의 해시 확인) |
| 원격 | `3443c86`까지 푸시. 그 뒤 커밋은 이 PC에만 있음 |
| 열린 이슈와 PR | 없음 |

## 진행 중인 일

- 소유자의 말(2027-01-01): "설정의 미디어 플레이어 크기를 자동 모드를 만들고, 이를 기본설정으로 해줘. 기존 설정된 파일들을 무시하지는 말고", "AI 앱이나 타이머, 스톱워치 앱에서 라이브 액티비티 … 초가 매번 갱신되는게 아니라 … 수정". 그 뒤 배포 승인: "GitHub에 배포 / 성능 비교와 전체 검사를 거쳐 A1A4를 설치하고 공개합니다".
- 끝난 것: `NowBarMediaWidthAuto`(저장된 너비가 없으면 켜짐, `NowBar::FoldedWidth`), 초 갱신(`activity::Advance`, `activity::NextLook`, `ActivityChips::RowWords`). 관련 검사 32번 실패 없음. 결과는 [VALIDATION.md](../VALIDATION.md) 맨 위. 실행 파일 `EF667FC3BF0A7587CC8119FAC6F6EE6342A2B39F601FDFB87F3EAD63499D9D0A`.
- 노트북의 짧은 플레이어는 그 PC에 저장된 너비 160 때문이었습니다(소유자 확인).
- **배포 중(A1A4):** 기록은 `.qa-data/ship-10-0-2-a1a4/`. 순서: x64와 ARM64 빌드 → A1A2와 성능 비교(`measure.ps1`) → `Test-All.ps1` 전체 → `Build-Package.ps1`(재고 검사한 파일 그대로) → `Apply-VerifiedNative.ps1` → 푸시, 태그 `v10.0.2-A1A4`, 릴리스에 여섯 파일 → 내려받아 해시 확인.
- 다음 한 단계: 위 폴더에 있는 결과를 보고, 없는 첫 단계부터 이어서 합니다. 측정이나 검사가 도중에 끊겼으면 설치된 앱이 실행 중인지 먼저 봅니다.
- 못 한 확인: 실제로 최소화한 AI 앱과 시계 앱에서의 초 갱신.

## 알려진 문제 (고치지 않음)

2026-12-31 감사 결과(`.qa-data/audit-1231/REPORT.md`) 가운데 이번 범위에서 남겨 둔 항목과 간헐 관찰:

- **10.0.2 A1A1 이하의 종료 결함**(충돌 `0x125240`, 멈춤)은 A1A2에서 고쳤습니다. 설치한 뒤 네 번 끄고 켜서 다시 나오지 않았습니다. 옛 버전에서 올릴 때는 마지막으로 한 번 나올 수 있습니다.
- **간헐/원인 미상:**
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

- DWM 합성기 사이클 수치(이번 `2f3b24a` 전후 측정은 앱 사이클/메모리/모션 기준).
- 실제 ARM64 PC, 실제 Windows 10 PC, 실제 마우스로 설정 창 가장자리·시작 타일·독 끌기, 다른 모니터·서로 다른 배율, 배터리 사용, 녹음 중·실제 브라우저 다운로드 표시.

## 건드리지 말 것

- `.gitignore`의 표시(줄바꿈 차이뿐), 추적되지 않은 `PORT_FROM_VELORABAR.md`, `native/.build-stable/`, `native/.build-tmp.pl`. 이전부터 있던 것이며 소유자의 말 없이 지우거나 커밋하지 않습니다.
- `PORT_FROM_VELORABAR.md`는 A1A9에서 반영한 옛 문서입니다. 다시 시작하지 않습니다.
- `.worktrees/`의 작업 폴더들은 지난 작업의 것입니다.
