# 현재 상태 (인계)

고친 날: 2026-12-31, Claude Code. **지금 상태만 적습니다.** 덧붙이지 말고 해당 칸을 고쳐 씁니다(120줄 이하). 쓰는 법은 [AGENTS.md](../AGENTS.md)의 "인계"에, 지난 경과는 [HANDOFF-ARCHIVE.md](HANDOFF-ARCHIVE.md)에 있습니다.

## 한눈에

| 항목 | 값 |
| --- | --- |
| 브랜치 | `codex/release-9-5-0` |
| 마지막 앱 코드 | `8e0a435` (버전 표시는 아직 `10.0.2 A1A1`, 배포하지 않음) |
| 이 PC에 설치된 앱 | `10.0.2 A1A1` (배포한 파일과 같음), SHA256 `22D45A1A30FA7D0B4EBA78F9DF9421C305C43FAC2B757CB6B5639D083EAAFD80`, PID `3696`·`26476` |
| 공개된 최신 버전 | [v10.0.2-A1A1](https://github.com/Bundelldebug/OneTaskBar/releases/tag/v10.0.2-A1A1) (릴리스 직후 확인) |
| 원격 | `codex/release-9-5-0` `1cffbe7`까지 푸시. 그 뒤 커밋은 이 PC에만 있음 |
| 열린 이슈와 PR | 없음 |

## 진행 중인 일

- 없음. 소유자의 2026-12-31 요청 세 가지(헤드라인 제목 겹침, 긴 제목이 좁게 나옴, 전체 최적화)는 `d53f02d`, `aa3eb5a`, `8e0a435`로 커밋했습니다. 기록은 [VALIDATION.md](../VALIDATION.md) 맨 위에 있습니다.
- **설치, 푸시, 배포는 하지 않았습니다.** 소유자가 말하지 않아서입니다. 설치하라고 하면 다음 한 단계: `./native/tools/Apply-VerifiedNative.ps1 -Report .qa-data/<새 폴더>`. `native/out`의 `99B8759EEC40340AE146A56FAE6DFFBC0BC49C5568A5780D89E8D9640D155F5F`가 검사한 파일입니다. 배포하려면 전체 검사와 ARM64 빌드가 먼저입니다.

## 알려진 문제 (고치지 않음)

2026-12-31 감사 결과(`.qa-data/audit-1231/REPORT.md`) 가운데 이번 범위에서 남겨 둔 항목과 간헐 관찰:

- **설치되고 배포된 10.0.2 A1A1의 종료 결함:** 끌 때 충돌(`0x125240`)하거나 멈춥니다. `8e0a435`에서 고쳤고 아직 배포하지 않았습니다. 멈추면 `--stop`이 듣지 않습니다. 고친 파일을 설치한 상태의 종료는 아직 보지 못했습니다.
- **간헐/원인 미상:**
  - 새 파일이 AI 답변 중 측정 세 번 모두 조금 높고(3.80/3.44/3.43 → 5.39/3.56/3.56), 플레이어 움직임의 늦은 프레임이 쌍마다 1~2개 많음. 원인 모름.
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
