# One TaskBar

Windows 11(x64, ARM64)용 독, 시작·검색·앱 화면, 빠른 설정, 알림, 위젯 앱입니다. Win32 + DirectX(C++)로 만들었습니다.

## 설치

x64 PC에서는 `OneTaskBar-Setup.exe`, ARM64(Windows on Arm) PC에서는 `OneTaskBar-Setup-arm64.exe`를 실행합니다. 현재 사용자에게 `%LOCALAPPDATA%\OneTaskBar\App\Native`에 설치하며 관리자 권한은 필요하지 않습니다.
이전 C# 버전을 쓰고 있었다면 설정·고정 앱·위젯을 그대로 이어 씁니다. 설치할 때 데이터는 `%LOCALAPPDATA%\OneTaskBar\Backups`에 백업합니다.

- Windows 알림 연결은 선택 항목이며 관리자 승인이 한 번 필요합니다. 설치 후에도 알림센터의 `Windows 알림 연결` 버튼이나 설정 → 패널 선택에서 다시 연결할 수 있습니다.
- 이전 C# 버전은 설치 화면의 `이전 C# 버전 삭제` 또는 설정 → 소프트웨어 정보에서 삭제합니다. 설정 데이터는 남습니다.
- 서명되지 않은 빌드입니다. Windows SmartScreen이 경고하거나 차단할 수 있습니다. 보안 기능을 끄지 마세요.
- 포터블 ZIP은 압축을 풀고 `OneTaskBarNative.exe --replace`로 실행합니다. 종료는 `OneTaskBarNative.exe --stop`입니다. 포터블에서는 Windows 알림 연결을 쓸 수 없습니다.

## 제거

설치 폴더의 `Uninstall.cmd`를 실행합니다. 관리자 권한 창 지원이나 바탕화면 메뉴 항목을 켰다면 먼저 설정에서 끄세요. 설정 데이터는 남습니다.

## English

One TaskBar for Windows 11 (x64 and ARM64), written in C++. Run `OneTaskBar-Setup.exe`, or `OneTaskBar-Setup-arm64.exe`
on a Windows on Arm PC; it installs for the current user and keeps
the settings of an earlier C# installation. The build is unsigned, so Windows may warn about or block it. Connecting
Windows notifications is optional, asks for administrator approval once, and can be done again later from the
notification centre or the settings. The earlier C# version can be removed during setup or from the About settings page.

GNU GPL 3.0. See `LICENSE` and `THIRD_PARTY_NOTICES.txt`.
