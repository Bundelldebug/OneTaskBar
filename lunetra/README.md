# Lunetra

Windows용 플로팅 작업 표시줄입니다. Rust가 창 목록, 전환, 앱 실행, 아이콘 추출, 배치와 설정 저장을 처리합니다. WebView2가 실행 파일에 포함한 HTML, CSS, JavaScript를 표시합니다. 별도 웹 서버나 실행 중 글꼴 다운로드가 필요 없습니다.

## 미리 보기 빌드

Windows 10 버전 2004 이상 또는 Windows 11 x64와 Microsoft Edge WebView2 Runtime이 필요합니다. 로컬 ZIP을 풀고 `Lunetra.exe`를 실행하세요. 서명하지 않은 개발 빌드입니다. 첫 실행 때 디자인 화면이 열립니다.

- 달 버튼으로 열린 창과 시작 메뉴의 바로 가기를 검색합니다. 검색 결과 옆의 핀으로 앱을 고정합니다.
- 앱을 클릭해 창을 전환합니다. 활성 창을 다시 클릭하면 최소화합니다. 앱이 많으면 휠로 목록을 이동합니다.
- 시계를 누르면 소리, 네트워크, Bluetooth 등 Windows 설정 바로 가기가 열립니다.
- 톱니바퀴나 바의 오른쪽 클릭으로 설정을 엽니다. 고정 앱 화면에서 실행 파일과 바로 가기를 추가하고 순서를 변경할 수 있습니다.
- 설정에서 Ctrl+F로 앱을 찾습니다. Esc는 설정창을 닫습니다. 앱을 완전히 끝내려면 왼쪽 아래의 종료를 누릅니다.
- 설정과 고정 목록은 사용자별 `%LOCALAPPDATA%\Lunetra\profile.json`에 저장합니다. MSIX에서는 Windows가 저장 경로를 가상화할 수 있습니다. 앱 정보의 초기화는 고정 목록을 보존합니다.

기본 모니터의 작업 영역 위에 표시합니다. 바가 다른 창과 겹칠 수 있으며 화면 공간을 예약하거나 Windows 기본 작업 표시줄을 숨기지 않습니다. 실행 파일 경로로 창을 연결하므로 바로 가기나 패키지 앱의 실행 아이콘이 따로 나타날 수 있습니다. 관리자 권한으로 실행 중인 창은 Windows의 창 전환 제한을 받을 수 있습니다. 검색 범위는 열린 창과 사용자 및 공용 시작 메뉴의 .lnk 파일입니다.

## 빌드와 확인

Windows x64 MSVC Rust, Visual Studio C++ 빌드 도구, Windows SDK 및 PowerShell 7을 사용합니다. 이 디렉터리에서 실행하세요.

```powershell
cargo test --locked --release
cargo build --locked --release
$check = Start-Process -FilePath (Resolve-Path target/release/lunetra.exe) -ArgumentList '--verify' -WindowStyle Hidden -PassThru -Wait
if ($check.ExitCode) { throw (Get-Content target/verification/result.txt) }
./Package.ps1
```

`--verify`는 두 창을 숨긴 채 별도 WebView2 프로필을 사용합니다. 실제 사용자 창과 시작 메뉴 목록을 읽지 않습니다. 시스템 기본 앱의 아이콘만 테스트에 사용합니다. 선택 사항인 `node tests/ui.cjs`는 Playwright 모듈과 Edge가 필요합니다. 화면별 동작과 좁은 창의 배치를 확인하고 `target/light.png`, `target/dark.png`를 만듭니다.

## Microsoft Store 준비

`Package.ps1`의 기본 결과는 `out/`의 휴대용 ZIP 및 임시 ID로 만든 서명 전 MSIX입니다. ZIP에 동봉한 Notices 폴더를 유지하세요. Store용 빌드에서는 Partner Center의 제품 ID 페이지에서 받은 값을 사용합니다.

```powershell
./Package.ps1 -IdentityName $name -Publisher $publisher -PublisherDisplayName $display
```

- 제품명 예약과 상표 확인, 판매자 계정, 가격, 시장, 개인정보 처리방침과 지원 연락처는 별도로 정해야 합니다. 유료 다운로드 방식으로 배포할 계획이며 앱 자체 결제나 라이선스 확인은 구현하지 않았습니다.
- 심사 시 `runFullTrust` 사용 목적을 설명해야 합니다. 사용자가 선택한 앱을 실행하고, 열려 있는 데스크톱 창을 열거하고, 창 전환과 최소화를 수행합니다. 관리자 권한은 요청하지 않습니다.
- 제출 전 실제 ID로 패키지를 만든 뒤 설치, 업데이트, 제거, WebView2 런타임, 접근성, 창 전환, DPI, 전체 화면, 장시간 유휴 부하와 Windows App Certification Kit를 확인하세요.
- [MSIX 제출 요구 사항](https://learn.microsoft.com/en-us/windows/apps/publish/publish-your-app/msix/app-package-requirements)과 [Win32 앱 배포 안내](https://learn.microsoft.com/en-us/windows/apps/distribute-through-store/how-to-distribute-your-win32-app-through-microsoft-store)를 참고하세요.

## 디자인 출처

[Material 3 Expressive](https://m3.material.io/blog/building-with-m3-expressive)의 [플로팅 툴바](https://m3.material.io/components/toolbars/overview), [탐색 레일](https://m3.material.io/components/navigation-rail/overview), [연결형 버튼](https://m3.material.io/components/button-groups/overview), [스위치](https://m3.material.io/components/switch/overview)를 데스크톱에 맞춰 적용했습니다. [모션 사양](https://m3.material.io/styles/motion/overview/specs)의 웹 변환 곡선을 컴포넌트의 형태와 색상에 구분해 사용합니다. 실제 창의 위치는 중간에 방향을 바꿀 수 있는 감쇠 스프링으로 이동합니다. 시스템의 애니메이션 끄기와 앱의 동작 줄이기를 따릅니다.

Roboto의 라틴 문자와 [Material Symbols Rounded](https://developers.google.com/fonts/docs/material_symbols)의 일부 아이콘을 내장했습니다. 한국어는 맑은 고딕을 사용합니다. 서체와 아이콘 고지는 `assets/`에 있습니다. 패키징 시 Cargo 의존성의 고지도 포함합니다.
