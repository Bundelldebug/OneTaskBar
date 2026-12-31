# Defender가 설치 파일을 잘못 지울 때

Defender를 끄거나 예외로 등록하지 않습니다. 잘못된 감지라면 Microsoft에 파일을 보내 다시 검사받는 것이 정식 방법입니다. 로그인이 필요해서 소유자가 직접 해야 합니다.

1. Windows 보안 → 바이러스 및 위협 방지 → **보호 기록**에서 지워진 파일 이름과 감지 이름을 확인합니다.
2. [Microsoft 파일 제출](https://www.microsoft.com/en-us/wdsi/filesubmission)을 열고 **Software developer**를 고릅니다.
3. GitHub 릴리스에서 받은 `OneTaskBar-Setup.exe`를 올립니다. Defender가 받는 것을 막으면 해시와 릴리스 주소를 적습니다.
4. 감지 이름에 보호 기록의 이름(예: `Trojan:Script/Wacatac.B!ml`)을 적고, 잘못 감지되었다는 항목을 고릅니다.
5. 설명에 아래 글을 붙입니다. 버전과 해시는 그 릴리스의 값으로 바꿉니다.

```text
One TaskBar is an open-source (GPL-3.0) taskbar and widget app for Windows.
Source: https://github.com/Bundelldebug/OneTaskBar
File: OneTaskBar-Setup.exe, version <version>, SHA-256 <hash from SHA256SUMS.txt>
Download: https://github.com/Bundelldebug/OneTaskBar/releases/tag/<tag>

The setup is unsigned. It installs for the current user into %LOCALAPPDATA%\OneTaskBar, registers an
uninstall entry, shortcuts and an optional sign-in task, and starts the app. It downloads nothing.
We believe this is a false positive and ask for a review.
```

새 버전은 파일이 달라지므로 다시 감지되면 새로 제출해야 합니다. 오래가는 해결책은 코드 서명입니다([CODE_SIGNING.md](CODE_SIGNING.md)).
