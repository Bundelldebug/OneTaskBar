# Lunetra

기본 모니터에 상단 상태 표시줄과 하단 앱 표시줄을 제공하는 Windows용 데스크톱 앱입니다. Rust가 창 목록, 전환, 앱 실행, 아이콘 추출, 배치와 설정 저장을 처리합니다. WebView2가 실행 파일에 포함한 HTML, CSS, JavaScript를 표시합니다. 별도 웹 서버나 실행 중 글꼴 다운로드가 필요 없습니다.

## 미리 보기 빌드

Windows 10 버전 2004 이상 또는 Windows 11 x64와 Microsoft Edge WebView2 Runtime이 필요합니다. 기존 버전이 실행 중이면 설정의 종료 버튼 또는 Ctrl+Alt+Shift+L로 종료한 뒤, 로컬 ZIP을 풀고 `Lunetra.exe`를 실행하세요. 로컬 빌드에서는 `out/Lunetra-0.4.0-x64-Local/Lunetra.exe`를 사용하세요. 이전 버전이 실행 중일 때 `out/Lunetra.exe`는 갱신되지 않을 수 있습니다. 서명하지 않은 개발 빌드입니다. 첫 실행 때 디자인 화면이 열립니다.

- 실행하면 기본 모니터의 Windows 작업 표시줄을 일시적으로 숨깁니다. 설정 → 작업 표시줄에서 대체 기능을 끌 수 있습니다. 보조 모니터는 그대로 둡니다.
- 달 버튼 또는 Ctrl+Alt+Space로 앱을 찾으세요. 열린 창, 최근 항목 12개 중 일부, 사용자 및 공용 시작 메뉴의 .lnk 파일과 설정 바로 가기를 검색합니다. 초성과 두벌식 입력을 지원합니다.
- 앱을 클릭하면 창을 전환합니다. 활성 창을 다시 클릭하면 최소화합니다. 같은 실행 파일의 창은 묶어서 표시합니다. 고정 아이콘을 드래그해 순서를 바꾸고 오른쪽 클릭으로 고정을 해제하세요. 마우스를 올리면 Windows가 제공하는 창 미리보기가 표시됩니다.
- 하단 왼쪽에는 작업 보기와 위젯이 있습니다. 위젯에서는 타이머, 스톱워치, CPU와 메모리 사용량, 재생 제어와 고정 앱을 이용할 수 있습니다. 타이머는 위젯을 닫아도 앱이 실행되는 동안 계속됩니다. 오른쪽에서는 가상 데스크톱과 바탕 화면을 전환합니다.
- 상단 시계는 달력, 종은 Lunetra 알림 센터, 상태 아이콘은 빠른 설정을 엽니다. 상단바를 끄면 아래쪽에 알림과 빠른 설정 버튼이 생깁니다. 설정 → 작업 표시줄에서 원래 표시줄을 10초 동안 복구할 수 있습니다.
- 설정 → 작업 표시줄 → 시계에서 12시간제와 24시간제를 고릅니다. 오전과 오후 표시는 12시간제에 적용합니다. 날짜와 요일, 초 표시는 각각 끌 수 있습니다.
- 재생 앱이 Windows에 곡 정보를 제공하면 상단 중앙에 제목이 나타납니다. 누르면 앨범 배경, 곡명, 아티스트, 이전·다음 곡, 재생 및 일시 정지 버튼이 펼쳐집니다. 진행 막대는 재생 위치 변경을 지원하는 미디어에서만 조작할 수 있습니다. 접기 버튼이나 Esc로 닫으세요.
- 빠른 설정에서 Wi-Fi와 Bluetooth 전환, 주 화면 또는 내장 패널 밝기, 음소거와 음량, 재생, 오디오 출력 선택, 앱별 음량, 전원 관리 옵션을 조절합니다. 소리와 전원 타일을 누르면 아래에 세부 설정이 펼쳐집니다. 무선 장치 전환에는 Windows 권한이 필요할 수 있습니다.
- 무선 타일의 왼쪽 아이콘은 전원을 켜고 끕니다. 이름을 누르면 상세 화면이 열립니다. Wi-Fi에서는 연결 상태와 신호, 보안 방식, 주파수를 확인하고 연결하거나 끊을 수 있습니다. Windows가 요구하는 [위치 및 Wi-Fi 권한](https://learn.microsoft.com/en-us/windows/win32/nativewifi/wi-fi-access-location-changes)이 필요할 수 있습니다. 입력한 암호는 연결 요청에만 사용하고 프로필에 저장하지 않습니다. 숨김 네트워크와 추가 인증서가 필요한 기업용 네트워크의 신규 등록은 지원하지 않습니다.
- Bluetooth 화면에서 연결된 기기, 페어링된 기기, 검색된 주변 기기를 구분합니다. 기기를 선택해 [페어링](https://learn.microsoft.com/en-us/windows/apps/develop/devices-sensors/pair-devices)하거나 등록을 해제합니다. Windows가 확인 창을 표시할 수 있습니다. 장치 발견과 페어링은 하드웨어 및 Windows 버전에 따라 달라집니다. 목록은 직접 새로고침할 수 있습니다.
- 설치된 MSIX에서 알림 센터 → 알림 연결을 선택하면 [Windows 알림 권한](https://learn.microsoft.com/en-us/windows/apps/develop/notifications/app-notifications/notification-listener)을 요청합니다. 연결한 동안 현재 알림 중 읽을 수 있는 최신 80개를 앱별로 묶고 8초마다 갱신합니다. 카드를 옆으로 밀거나 ×를 누르면 **Windows 알림 센터에서도 지워집니다**. 모두 지우기는 확인 후 화면의 앱 알림만 지웁니다. 연결 해제는 앱의 조회를 중단하며 Windows 권한은 그대로 둡니다.
- [Windows Update 재시작 상태](https://learn.microsoft.com/en-us/windows/win32/api/wuapi/nf-wuapi-isysteminformation-get_rebootrequired)를 시작할 때와 1분 간격으로 확인합니다. 다시 시작이 필요하면 상단에 주황색 표시가 생깁니다. 빠른 설정 → 업데이트에서는 [오프라인 조회](https://learn.microsoft.com/en-us/windows/win32/api/wuapi/nf-wuapi-iupdatesearcher-get_online)로 마지막 Windows 검색 기준의 숨기지 않은 미설치 소프트웨어 업데이트 개수도 확인합니다. 업데이트 다운로드, 설치와 재시작은 실행하지 않습니다.
- 디자인 → 배경화면 색상 사용은 기본으로 켜집니다. 12초마다 배경화면 경로와 수정 시각을 확인하고 바뀐 이미지를 64×48로 축소해 대표색을 추출합니다. 읽을 수 없으면 시스템 색상이나 기존 팔레트를 사용합니다. 팔레트를 직접 고르면 자동 적용이 꺼집니다.
- 자동 숨기기를 켜면 포인터를 화면 가장자리에 대서 하단 바를 불러옵니다. 상단바를 끄면 앱 표시줄을 위로 옮길 수 있습니다.
- 설정창에서 Ctrl+F로 앱을 검색합니다. Esc로 창을 닫습니다. 설정 하단의 종료 또는 Ctrl+Alt+Shift+L로 앱을 종료하고 원래 표시줄을 복구합니다. 다른 프로그램이 동일 단축키를 사용하는 경우 설정의 종료 버튼을 사용하세요.
- 설정과 고정 목록은 사용자별 `%LOCALAPPDATA%\Lunetra\profile.json`에 저장합니다. MSIX에서는 Windows가 저장 경로를 가상화할 수 있습니다. 앱 정보의 초기화는 고정 목록을 보존합니다.

## 동작 범위와 복구

작업 표시줄을 대체하는 동안 Windows Explorer 프로세스와 사용자 자동 숨김 설정은 유지합니다. 두 화면에서 준비 신호를 받은 후 AppBar API로 위아래 공간을 요청합니다. Windows가 이미 예약한 공간은 제외합니다. 별도 복구 프로세스가 앱 종료나 연결 끊김, 10초 이상 응답 정지 시 자신이 숨긴 창을 복구합니다. 긴 시스템 대화 상자 등으로 복구되면 대체 설정을 껐다 켜세요. 두 프로세스가 동시에 강제 종료되어 문제가 계속되면 작업 관리자에서 Windows 탐색기를 다시 시작하세요.

- 다른 작업 표시줄 대체 프로그램과 동시 실행은 검증하지 않았습니다. Explorer가 예약하던 공간은 자동 숨김을 켜도 남을 수 있습니다. 바로 가기와 일부 패키지 앱은 실행 중인 창과 따로 표시됩니다.
- 관리자 창 전환, 보호된 창 미리보기, 미디어 재생, 무선 장치와 밝기 제어는 장치와 권한에 따라 제한됩니다. 밝기는 WMI 내장 패널을 우선하고, 지원되는 경우 기본 모니터의 DDC/CI를 사용합니다. 출력 전환은 비공개 Windows PolicyConfig 인터페이스를 사용하므로 Windows 버전과 Store 심사 환경에서 별도 검증이 필요합니다.
- 창 제목, 미디어 제목, 최근 항목, 배경화면 및 알림은 로컬에서 처리합니다. 앱은 알림 본문을 프로필에 기록하지 않습니다. 알림 센터는 현재 알림을 반영하며 별도 이력을 유지하지 않습니다. 휴대용 EXE에는 MSIX 패키지 ID가 없어 타사 알림 연결을 보장하지 않습니다. 업데이트와 집중 타이머는 연결 없이 사용할 수 있습니다.
- 작업 보기는 현재 데스크톱의 열린 창 목록입니다. 시스템의 알림 배너와 키보드 단축키는 유지합니다. 빠른 설정 팝업에서 클립보드 기록을 요청하면 최대 25개 항목의 미리보기를 일시적으로 표시합니다. Windows에서 기록 기능이 켜져 있어야 합니다. 주 화면 복사는 화면 전체를 클립보드에 넣어 현재 내용을 교체합니다. 앱은 캡처 파일을 저장하지 않습니다.
- 이 버전의 위젯은 버튼으로 여는 패널입니다. 바탕 화면 자유 배치, 영구 알림 보관함, 시스템 트레이 아이콘 직접 호스팅, 전체 화면 미디어, 다중 모니터 대체, 언어 선택은 개발 범위에 남아 있습니다.

## 빌드와 확인

Windows x64 MSVC Rust, Visual Studio C++ 빌드 도구, Windows SDK 및 PowerShell 7을 사용합니다. 이 디렉터리에서 실행하세요.

```powershell
cargo test --locked --release
cargo build --locked --release
$check = Start-Process -FilePath (Resolve-Path target/release/lunetra.exe) -ArgumentList '--verify' -WindowStyle Hidden -PassThru -Wait
if ($check.ExitCode) { throw (Get-Content target/verification/result.txt) }
./Package.ps1
```

`--verify`는 네 화면을 숨긴 채 별도 WebView2 프로필을 사용합니다. 화면 밖에 만든 테스트 창에서 표시줄 복구 프로세스를 검사합니다. 실제 사용자 창, 배경화면, 알림과 시작 메뉴 목록을 읽지 않습니다. 별도의 선택 검사인 `cargo test --locked --release probe_readonly -- --ignored --nocapture`는 알림 접근이나 장치 변경 없이 로컬 장치와 업데이트 API 사용 가능 여부를 확인합니다. 시스템 기본 앱의 아이콘만 테스트에 사용합니다. 선택 사항인 `node tests/ui.cjs`는 Playwright 모듈과 Edge가 필요합니다. 화면별 동작과 좁은 창의 배치, 100~200% 배율을 확인하고 target 폴더에 화면 이미지를 만듭니다. `./tests/Measure-Idle.ps1`은 창 목록과 미디어 연동을 끈 숨김 환경에서 두 바와 WebView2 자식 프로세스의 CPU 및 메모리를 측정합니다.

## Microsoft Store 준비

`Package.ps1`의 기본 결과는 `out/`의 휴대용 ZIP 및 임시 ID로 만든 서명 전 MSIX입니다. ZIP에 동봉한 Notices 폴더를 유지하세요. Store용 빌드에서는 Partner Center의 제품 ID 페이지에서 받은 값을 사용합니다.

```powershell
./Package.ps1 -IdentityName $name -Publisher $publisher -PublisherDisplayName $display
```

- 제품명 예약과 상표 확인, 판매자 계정, 가격, 시장, 개인정보 처리방침과 지원 연락처는 별도로 정해야 합니다. 유료 다운로드 방식으로 배포할 계획이며 앱 자체 결제나 라이선스 확인은 구현하지 않았습니다.
- 심사 시 `runFullTrust` 사용 목적을 설명해야 합니다. 사용자가 선택한 앱을 실행하고, 열려 있는 데스크톱 창을 열거하고, 창 전환과 최소화를 수행합니다. 관리자 권한은 요청하지 않습니다.
- MSIX는 미디어 제어를 위한 `globalMediaControl`, 알림 접근용 `userNotificationListener`, 무선 장치용 `radios`, `wiFiControl`, `bluetooth`와 기본 비활성인 시작 앱 항목을 선언합니다. 사용자가 Windows 시작 앱 설정에서 켤 수 있습니다. ZIP에는 시작 앱이 자동 등록되지 않습니다.
- 제출 전 실제 ID로 패키지를 만든 뒤 설치, 업데이트, 제거, WebView2 런타임, 접근성, 창 전환, DPI, 전체 화면, 장시간 유휴 부하와 Windows App Certification Kit를 확인하세요.
- [MSIX 제출 요구 사항](https://learn.microsoft.com/en-us/windows/apps/publish/publish-your-app/msix/app-package-requirements)과 [Win32 앱 배포 안내](https://learn.microsoft.com/en-us/windows/apps/distribute-through-store/how-to-distribute-your-win32-app-through-microsoft-store)를 참고하세요.

## 디자인 출처

[Googlebook 작업 표시줄](https://support.google.com/googlebook/answer/16976881?hl=en)과 [상태 표시줄 알림](https://support.google.com/googlebook/answer/17051558?hl=en)의 탐색 방식을 참고했습니다. [Material 3 Expressive](https://m3.material.io/blog/building-with-m3-expressive)의 [플로팅 툴바](https://m3.material.io/components/toolbars/overview), [탐색 레일](https://m3.material.io/components/navigation-rail/overview), [연결형 버튼](https://m3.material.io/components/button-groups/overview), [스위치](https://m3.material.io/components/switch/overview)를 데스크톱에 맞춰 적용했습니다. [모션 사양](https://m3.material.io/styles/motion/overview/specs)의 웹 변환 곡선을 컴포넌트의 형태와 색상에 구분해 사용합니다. 버튼의 물결 효과와 모양 변화, 탐색 표시 이동, 빠른 설정의 순차 등장, 알림 삭제와 재배치, 팝업 퇴장에 적용합니다. 실제 창의 위치는 중간에 방향을 바꿀 수 있는 감쇠 스프링으로 이동합니다. 시스템의 애니메이션 끄기와 앱의 동작 줄이기를 따릅니다.

Roboto의 라틴 문자와 [Material Symbols Rounded](https://developers.google.com/fonts/docs/material_symbols)의 일부 아이콘을 내장했습니다. 한국어는 맑은 고딕을 사용합니다. 서체와 아이콘 고지는 `assets/`에 있습니다. 패키징 시 Cargo 의존성의 고지도 포함합니다.
