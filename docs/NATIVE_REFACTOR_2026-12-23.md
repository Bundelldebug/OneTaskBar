# One TaskBar C++ 앱 리팩터링

2026-12-23 · `codex/release-9-5-0` · 기준 `e557580`

동작은 그대로 두고 읽기와 고치기를 쉽게 하는 작업이다. 공개 함수의 이름과 시그니처, 설정 키, 외부 의존성은 바꾸지 않는다.

## 삭제 전 목록

어디서도 쓰이지 않는다는 것을 소스 전체(`.cpp`, `.h`, `.inc`, `tests`)에서 이름을 찾고 컴파일러 경고로 확인했다.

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
