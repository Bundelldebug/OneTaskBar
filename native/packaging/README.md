# One TaskBar (C++)

Windows 11 x64용 독, 시작·검색·앱 화면, 빠른 설정, 알림, 위젯 앱입니다. Win32 + DirectX로 다시 만든 버전입니다.

## 설치

`OneTaskBar-Setup.exe`를 실행합니다. 현재 사용자에게 `%LOCALAPPDATA%\OneTaskBar\App\Native`에 설치하며 관리자 권한은 필요하지 않습니다.
이전 C# 버전을 쓰고 있었다면 설정·고정 앱·위젯을 그대로 이어 씁니다. 설치할 때 데이터는 `%LOCALAPPDATA%\OneTaskBar\Backups`에 백업합니다.

- Windows 알림 연결은 선택 항목이며 관리자 승인이 한 번 필요합니다.
- 서명되지 않은 빌드입니다. Windows SmartScreen이 경고하거나 차단할 수 있습니다. 보안 기능을 끄지 마세요.
- 포터블 ZIP은 압축을 풀고 `OneTaskBarNative.exe --replace`로 실행합니다. 종료는 `OneTaskBarNative.exe --stop`입니다.

## 제거

설치 폴더의 `Uninstall.cmd`를 실행합니다. 관리자 권한 창 지원이나 바탕화면 메뉴 항목을 켰다면 먼저 설정에서 끄세요. 설정 데이터는 남습니다.

## English

One TaskBar rebuilt in C++ for Windows 11 x64. Run `OneTaskBar-Setup.exe`; it installs for the current user and keeps the
settings of an earlier C# installation. The build is unsigned, so Windows may warn about or block it. Connecting Windows
notifications is optional and asks for administrator approval once.

MIT License. See `LICENSE` and `THIRD_PARTY_NOTICES.txt`.
