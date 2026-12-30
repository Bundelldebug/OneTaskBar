# native 작업법

메인 지침은 [../AGENTS.md](../AGENTS.md)입니다. 이 파일에는 `native/`의 명령과 주의점만 둡니다. 구조, 빌드 준비, COM과 WinRT에서 겪은 일은 [README.md](README.md)에 있습니다.

## 빌드와 적용

```powershell
./native/Build-Native.ps1                        # native/out/OneTaskBarNative.exe
./native/Build-Native.ps1 -Architecture arm64    # native/out/arm64/ (이 PC에서는 실행할 수 없음)
./native/tools/Apply-VerifiedNative.ps1 -Report .qa-data/<새 폴더>   # 백업, 교체, 해시와 실행 확인, 실패하면 되돌림
```

- 컴파일러와 Rust GNU 도구는 `F:/AI/otb-toolchain`에 있습니다. Rust 검사: `rust/otb_core`에서 `cargo +stable-x86_64-pc-windows-gnu test --offline --release`.
- 버전은 `Build-Native.ps1`, `CMakeLists.txt`, `packaging/Build-Package.ps1`, `.github/workflows/windows-build.yml` 네 곳에 있습니다. 함께 바꿉니다.
- 배포에는 x64와 ARM64가 모두 들어갑니다. `packaging/Build-Package.ps1`을 `-Architecture`마다 한 번 실행하고, 여섯 파일을 한 릴리스에 올립니다.
- 적용 뒤 `OneTaskBarNative` 프로세스가 둘(앱과 보호 프로세스)이고 실행 파일이 `%LOCALAPPDATA%\OneTaskBar\App\Native`의 것인지, 해시가 맞는지 봅니다. 에이전트 앱은 이 폴더 대신 자기만의 사본에 쓸 수 있습니다. 그때는 우회하지 말고 소유자에게 실행을 부탁합니다.
- 패키지로 실행되는 앱의 레지스트리 쓰기는 그 앱만 봅니다. 밖에서 대신 쓰지 않습니다. `--desktop-menu`와 `--admin-*`도 실행하지 않습니다.

## 검사

```powershell
./native/tools/Test-All.ps1 -Report .qa-data/<새 폴더>                    # 전체 검사와 실사용 세션, 약 25분
./native/tools/Test-All.ps1 -Report .qa-data/<새 폴더> -Modes loc,options -NoSessions
```

- 창을 띄우는 검사끼리, 또는 빌드와 동시에 돌리지 않습니다. 보고서는 `summary.json`부터 보고 실패한 것만 자세히 읽습니다.
- 실패하면 사진을 먼저 봅니다. 소유자의 창이나 포인터가 가렸을 수 있지만, 확인하기 전에는 그렇게 단정하지 않습니다.
- 데이터 사본은 `%LOCALAPPDATA%\OneTaskBar\Data`의 `*.json`으로 만들고 `ONETASKBAR_DATA_FOLDER`로 넘깁니다. C#의 `OneTaskBar.exe`가 실행 중이면 네이티브 앱은 데이터를 쓰지 않습니다.
- 검사에서 설정 페이지는 번호 대신 `SettingsWindow::SectionIndex`로 이름을 찾습니다. 창 크기를 가정하지 않습니다.
- `native.log`와 `native-panel-*.png`는 `%LOCALAPPDATA%\OneTaskBar\Native`에 있습니다. 예전 사진이 남으므로 파일 시각을 봅니다.

## 성능 측정

**`Measure-Work.ps1`과 `Test-All.ps1`의 기본값은 가장 불리한 조건이 아닙니다.** `-Music` 없이 재면 쉬는 상태이고, 둘 다 UI 95와 닫힌 패널로 잽니다. 그 값만으로 최적화나 배포를 판단하지 않습니다.

```powershell
# 부하: 가장 무거운 UI, 패널을 모두 쓴 뒤, 위젯과 음악
./native/tools/Test-NativeSession.ps1 -Mode Runtime -Scenario Used -UIVersion 100 -DesktopProfile Desktop -WidgetProfile Primary -MediaProfile Reference -Seconds 60 -Executable native/out/OneTaskBarNative.exe -Report .qa-data/<새 폴더>
# 움직임: 늦은 프레임, 가장 긴 프레임, 잃은 시간
./native/tools/Measure-Motions.ps1 -UIVersion 100 -Report .qa-data/<새 폴더>
```

- 이 명령도 메인 지침의 불리한 조건을 다 만들지는 못합니다. 빠진 조건은 따로 만들어 재거나 "못 잼"으로 적습니다.
- `Test-NativeSession.ps1`에 주는 파일 이름은 `OneTaskBarNative.exe`여야 합니다. 비교할 파일은 이름을 바꾸지 말고 폴더로 나눕니다.
- 프로세서는 사이클로 센 `cyclesOneCorePercent`로 비교합니다. `cpuOneCorePercent`는 약 16 ms 단위라 짧은 측정에서 크게 흔들립니다.
- `[loop]`, `[work]`, `[stall]`, `[clock]` 줄로 시간이 어디에 쓰였는지 찾은 뒤에 고칩니다.
- Windows PowerShell 5.1을 PowerShell 7이나 bash에서 시작할 때는 `PSModulePath`를 비웁니다.

## 코드 주의점

- 파일마다 LF와 CRLF가 다릅니다. 그대로 유지하고, 스크립트로 고쳤으면 실제로 바뀌었는지 봅니다. heredoc과 `perl -e`는 역슬래시를 반으로 줄이곤 합니다.
- `FrameClock::Tick`은 단계 목록을 복사하므로 `mutable` 람다의 상태가 사라집니다. 상태는 멤버에 두고, 애니메이션마다 열쇠를 하나씩 씁니다.
- 끝나지 않는 움직임은 `SetTimer` 대신 `frame_timer`(`gfx/FrameTimer.h`)로 화면 주사율에 맞추고, 시각은 `FrameClock::Milliseconds()`에서 읽습니다. `GetTickCount64`는 약 16 ms씩 뛰어 초당 64번만 움직입니다. 매번 큰 패널 전체를 그리는 것은 예외입니다(`ui/MediaCard.cpp`).
- 바뀌지 않은 갱신은 메모리를 새로 잡거나 애니메이션을 다시 시작하지 않습니다. 타이머, 배경, 이미지 캐시는 주인이 사라질 때 놓습니다.
- 앞으로 건너뛰는 픽셀 반복은 소수 경계에서도 반드시 나아가야 합니다.
- 자체 어두운 배경이 있는 면(Now Bar, 커버 색 카드)은 모든 모드에서 밝은 글자를 씁니다. `material::Text()`는 플루이드 밝은 모드에서 어두워집니다.
- 화면 문구는 `loc::T`, 값이 들어가는 문구는 `loc::Fill`과 표의 `{}`, 날짜는 `loc::Date`를 씁니다. 새 문구는 `src/ui/LocNative.cpp`에 세 언어를 모두 넣습니다. `LocTables.cpp`는 생성된 파일입니다.
- 앱이 실제로 따르지 않는 설정은 `src/settings/SettingsPages.cpp`에서 `rows.back().missing = true;`로 표시해 "미구현 기능" 페이지에 둡니다. 구현하면 표시를 뺍니다.
