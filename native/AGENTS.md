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
./native/tools/Test-All.ps1 -Report .qa-data/<새 폴더>                    # 전체 검사와 실사용 세션, 약 8분
./native/tools/Test-All.ps1 -Report .qa-data/<새 폴더> -Modes loc,options -NoSessions
./native/tools/Test-All.ps1 -Report .qa-data/<새 폴더> -OneByOne -NoSessions   # 모두 진짜 화면에서 차례로, 약 24분. 결과가 의심스럽거나 유리를 사진으로 볼 때
```

- 화면 픽셀을 보고 판정하는 검사는 진짜 화면에서 차례로 돌고, 나머지는 각자 숨은 데스크톱에서 나란히 돕니다(목록은 `Test-All.ps1` 위쪽). 화면 픽셀은 `probe_screen::Read()`로만 읽습니다. 숨은 데스크톱에서 부르면 코드 86으로 실패하므로, 새 검사가 86이면 `$screen`에 넣거나 `check_part`로 나눕니다.
- 숨은 데스크톱의 사진(`probe_screen::Open()`)은 배경이 까맣고 흐림이 없습니다. 유리와 바탕 비침은 이 사진으로 판단하지 않습니다.
- **평소에는 관련 검사만** `-Modes … -NoSessions`로 돌립니다(대개 30초 안팎). 전체 검사는 배포 전이나 여러 곳에 걸친 변경을 마칠 때 한 번만 돌리고, 나중에 다시 돌릴 것이 분명하면 먼저 돌리지 않습니다.
- 진짜 화면을 쓰는 검사 중 자리가 겹치지 않는 것은 `$places`의 줄끼리 함께 돕니다. 새로 넣을 때는 창 자리가 겹치지 않는지 보고 세 번 돌려 봅니다.
- `Test-All.ps1`은 한 번에 하나만 돌리고, 빌드와 동시에 돌리지 않습니다. 보고서는 `summary.json`부터 보고 실패한 것만 자세히 읽습니다.
- 실패하면 사진을 먼저 봅니다. 소유자의 창이나 포인터가 가렸을 수 있지만, 확인하기 전에는 그렇게 단정하지 않습니다.
- 데이터 사본은 `%LOCALAPPDATA%\OneTaskBar\Data`의 `*.json`으로 만들고 `ONETASKBAR_DATA_FOLDER`로 넘깁니다. C#의 `OneTaskBar.exe`가 실행 중이면 네이티브 앱은 데이터를 쓰지 않습니다.
- 검사에서 설정 페이지는 번호 대신 `SettingsWindow::SectionIndex`로 이름을 찾습니다. 창 크기를 가정하지 않습니다.
- `native.log`와 `native-panel-*.png`는 `%LOCALAPPDATA%\OneTaskBar\Native`에 있습니다. 예전 사진이 남으므로 파일 시각을 봅니다.

## 성능 측정

판단은 메인 지침 3번대로 평소 쓰는 상태로 합니다. 쉬는 상태와 음악 재생을 둘 다 재고, 한쪽만으로 판단하지 않습니다. 둘 다 데이터 사본, UI 95, 닫힌 패널로 재며, 음악 쪽은 음악 막대의 모양을 정해진 것으로 바꿉니다. AI가 답하는 중은 `Test-NativeSession.ps1 -Mode Runtime -Scenario Fresh -Answering`으로 잽니다.

```powershell
# 실사용 조건: 쉬는 상태와 음악 재생. 바꾸기 전과 후를 번갈아 세 번. 앱을 잠시 바꿔 끼웠다가 되돌립니다.
./native/tools/Measure-Work.ps1 -Executable <파일> -Report .qa-data/<새 폴더>
./native/tools/Measure-Work.ps1 -Music -Executable <파일> -Report .qa-data/<새 폴더>
# 선택: 가장 무거운 조건(약 30분). 소유자가 원하거나 무거울 때의 문제를 찾을 때만 씁니다.
pwsh -File native/tools/Measure-Worst.ps1 -Programs <옛 파일 폴더>,<새 파일 폴더> -Report .qa-data/<새 폴더>
# 부하: 가장 무거운 UI, 패널을 모두 쓴 뒤, 위젯과 음악
./native/tools/Test-NativeSession.ps1 -Mode Runtime -Scenario Used -UIVersion 100 -DesktopProfile Desktop -WidgetProfile Primary -MediaProfile Reference -Seconds 60 -Executable native/out/OneTaskBarNative.exe -Report .qa-data/<새 폴더>
# 움직임: 늦은 프레임, 가장 긴 프레임, 잃은 시간
./native/tools/Measure-Motions.ps1 -UIVersion 100 -Report .qa-data/<새 폴더>
```

- `Measure-Worst.ps1`이 만들지 못한 조건은 끝에 `not measured`로 나옵니다. "못 잼"으로 옮겨 적습니다. `answer`는 누른 뒤 첫 시계 신호까지라서, 움직임이 없는 장면(`quick-edit`, `popup-second`, `rest-*`)에서는 반응 시간이 아니라 다음 1초 신호까지의 시간입니다. 그때는 `motion-scenes.json`의 `callMs`를 봅니다.
- `Test-NativeSession.ps1`에 주는 파일 이름은 `OneTaskBarNative.exe`여야 합니다. 비교할 파일은 이름을 바꾸지 말고 폴더로 나눕니다.
- 프로세서는 사이클로 센 `cyclesOneCorePercent`로 비교합니다. `cpuOneCorePercent`는 약 16 ms 단위라 짧은 측정에서 크게 흔들립니다.
- `[loop]`, `[work]`, `[stall]`, `[clock]` 줄로 시간이 어디에 쓰였는지 찾은 뒤에 고칩니다.
- Windows PowerShell 5.1을 PowerShell 7이나 bash에서 시작할 때는 `PSModulePath`를 비웁니다.

## 코드 주의점

- 파일마다 LF와 CRLF가 다릅니다. 그대로 유지하고, 스크립트로 고쳤으면 실제로 바뀌었는지 봅니다. heredoc과 `perl -e`는 역슬래시를 반으로 줄이곤 합니다.
- `FrameClock::Tick`은 단계 목록을 복사하므로 `mutable` 람다의 상태가 사라집니다. 상태는 멤버에 두고, 애니메이션마다 열쇠를 하나씩 씁니다.
- 끝나지 않는 움직임은 `SetTimer` 대신 `frame_timer`(`gfx/FrameTimer.h`)로 화면 주사율에 맞추고, 시각은 `FrameClock::Milliseconds()`에서 읽습니다. `GetTickCount64`는 약 16 ms씩 뛰어 초당 64번만 움직입니다. 매번 큰 패널 전체를 그리는 것은 예외입니다(`ui/MediaCard.cpp`).
- 색은 `gfx/Colours.h`에 이름을 붙여 한 번만 적습니다(`native/tools/Test-Colours.ps1`이 확인). 그러데이션의 색 표는 `CreateGradientStopCollection` 대신 `gradient::Stops`(`gfx/GradientStops.h`)로 받습니다. 매번 만들면 패널 그리기의 3분의 1 이상을 씁니다.
- 화면을 한 번 읽을 때마다 크기와 상관없이 약 6 ms를 기다립니다. 여러 곳을 볼 때는 한 번에 읽고, 움직이는 동안에는 `dock_look::RunSample`로 화면 스레드 밖에서 읽습니다.
- 끝나야 하는 움직임이 20초 넘게 돌면 `native.log`의 `[clock] animating for` 줄에 시작한 함수 이름이 나옵니다. 창을 숨길 때 그 창의 움직임을 모두 멈춥니다.
- 바뀌지 않은 갱신은 메모리를 새로 잡거나 애니메이션을 다시 시작하지 않습니다. 타이머, 배경, 이미지 캐시는 주인이 사라질 때 놓습니다.
- 앞으로 건너뛰는 픽셀 반복은 소수 경계에서도 반드시 나아가야 합니다.
- 자체 어두운 배경이 있는 면(Now Bar, 커버 색 카드)은 모든 모드에서 밝은 글자를 씁니다. `material::Text()`는 플루이드 밝은 모드에서 어두워집니다.
- 화면 문구는 `loc::T`, 값이 들어가는 문구는 `loc::Fill`과 표의 `{}`, 날짜는 `loc::Date`를 씁니다. 새 문구는 `src/ui/LocNative.cpp`에 세 언어를 모두 넣습니다. `LocTables.cpp`는 생성된 파일입니다.
- 앱이 실제로 따르지 않는 설정은 `src/settings/SettingsPages.cpp`에서 `rows.back().missing = true;`로 표시해 "미구현 기능" 페이지에 둡니다. 구현하면 표시를 뺍니다.
