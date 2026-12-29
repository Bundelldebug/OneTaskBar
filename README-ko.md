<div align="center">

<img src="assets/OneTaskBar.png" width="96" alt="One TaskBar 아이콘">

# One TaskBar

**Windows 11 작업표시줄을 독 · 시작 화면 · 빠른 설정 · 알림센터로 바꾸는 앱**

C++ · Rust · Win32 · DirectX

[![최신 버전](https://img.shields.io/github/v/release/Bundelldebug/OneTaskBar?label=%EC%B5%9C%EC%8B%A0%20%EB%B2%84%EC%A0%84)](https://github.com/Bundelldebug/OneTaskBar/releases/latest)
[![다운로드 수](https://img.shields.io/github/downloads/Bundelldebug/OneTaskBar/total?label=%EB%8B%A4%EC%9A%B4%EB%A1%9C%EB%93%9C)](https://github.com/Bundelldebug/OneTaskBar/releases)
[![라이선스](https://img.shields.io/github/license/Bundelldebug/OneTaskBar?label=%EB%9D%BC%EC%9D%B4%EC%84%A0%EC%8A%A4)](LICENSE)

[**다운로드**](https://github.com/Bundelldebug/OneTaskBar/releases/latest) · [이전 버전](https://github.com/Bundelldebug/OneTaskBar/releases) · [English](README.md)

<img src="docs/images/hero.jpg" alt="독, 시작 화면, 라이브 액티비티가 보이는 바탕화면">

</div>

> 화면은 실제 앱을 플루이드 UI로 캡처한 것이고, 일부는 이전 버전의 화면입니다. 배경 그림, 재생 곡, 알림, 최근 항목, Wi-Fi 이름, 창 제목, 복사한 글, 환율은 예시로 넣었습니다.

## 차례

[주요 기능](#주요-기능) · [설치](#설치) · [처음 사용하기](#처음-사용하기) · [단축키](#단축키) · [안전장치](#안전장치) · [개인정보와 네트워크](#개인정보와-네트워크) · [알려진 제한](#알려진-제한) · [빌드](#빌드)

## 주요 기능

### 독

- 화면 아래·위·왼쪽·오른쪽에 놓고, 크기 조절과 자동 숨기기를 할 수 있습니다.
- 앱을 다른 앱 아이콘 중앙에 놓으면 두 앱이 폴더로 묶입니다. 기존 앱 폴더 중앙에 놓으면 그 폴더로 이동합니다. 순서만 바꾸려면 아이콘 사이에 놓으세요.
- 앱 폴더는 시작 메뉴와 앱 화면처럼 작은 아이콘으로 내용을 보여줍니다. 폴더를 열어 앱 하나를 실행하거나 제목을 눌러 이름을 바꿀 수 있습니다. 개별 고정을 유지하려면 앱을 우클릭하고 **앱 폴더에 추가**에서 새 폴더나 기존 폴더를 선택하세요.
- 일반 폴더는 노란색 탭으로 구분됩니다. 애니메이션을 켜면 폴더 아이콘에서 내용이 펼쳐집니다.
- 앱을 고정하고 끌어서 순서를 바꿉니다. 실행 중인 앱은 창 수만큼 점으로 표시하고, 마우스를 올리면 창 미리보기가 뜹니다.
- 가운데 클릭이나 Shift+클릭으로 새 창을 열고, 앱 위에서 휠을 돌려 그 앱의 창을 바꿉니다. Ctrl을 누르고 돌리면 그 앱의 음량만 바뀝니다. 아이콘에 파일을 놓으면 그 앱으로 엽니다.
- 앱을 오른쪽 클릭하면 최근 항목, 앱 음소거, 창 나란히 배치, 작업 끝내기를 쓸 수 있습니다. 파일 탐색기에서는 최근 받은 파일이 바로 나옵니다.
- Windows 작업표시줄에 고정해 둔 알림 영역 아이콘, 배터리, Wi-Fi, 음량, 시계를 함께 보여줍니다. CPU·메모리 사용률과 네트워크 속도도 켤 수 있습니다.

### 시작 화면 · 모든 앱 · 검색

<table>
<tr>
<td width="33%"><img src="docs/images/start.jpg" alt="시작 화면"></td>
<td width="33%"><img src="docs/images/apps.jpg" alt="모든 앱"></td>
<td width="33%"><img src="docs/images/search.jpg" alt="검색"></td>
</tr>
<tr>
<td align="center">고정 앱과 최근 항목</td>
<td align="center">모든 앱</td>
<td align="center">검색</td>
</tr>
</table>

- 앱 폴더를 만들고, 앱을 숨기고, Windows 시작 메뉴 폴더대로 묶을 수 있습니다.
- 앱, 파일(Windows 검색 색인), Windows 설정을 한 번에 찾습니다. 초성 검색과 한/영 전환을 잊고 친 검색어도 알아듣습니다.
- 열린 창을 제목으로 찾아 바로 엽니다.
- 물어보면 바로 답합니다. 환율 말고는 모두 PC 안에서 계산합니다.

| 입력 | 결과 |
| --- | --- |
| `18% of 240`, `30평` | 계산, 단위 변환 |
| `도쿄 시간`, `100일 후` | 도시 시각, 날짜 계산 |
| `#1F7558` | 색상 보기와 코드 변환 |
| `qr https://example.com` | QR 코드 |
| `비밀번호 20` | 20자 비밀번호 만들기 |
| `100달러`, `5000엔 원으로` | 환율(유럽중앙은행 기준) |
| `유튜브 고양이`, `지도 강남역`, `번역 hello` | 그 사이트에서 검색 |
| `큰 파일`, `최근 파일`, `받은 파일` | 파일 목록 |
| `상용구 주소 = …`, 이후 `주소` | 자주 쓰는 글 저장하고 복사 |
| `주사위 2`, `뽑기 치킨, 피자`, `로또` | 주사위, 추첨 |
| `타이머 10분`, `할 일 내일 우유 사기` | 타이머, 리마인더 추가 |
| `30분 뒤 종료`, `오후 11시에 절전` | 전원 예약, `종료 취소`로 취소 |
| `내 ip`, `잠금`, `절전`, `포트 3000` | 이 PC의 IP 주소, PC 명령, 포트를 쓰는 프로그램 |

<table>
<tr>
<td width="50%"><img src="docs/images/search-answer.jpg" alt="검색에서 만든 QR 코드"></td>
<td width="50%"><img src="docs/images/search-windows.jpg" alt="제목으로 찾은 열린 창"></td>
</tr>
<tr>
<td align="center">바로 답하기</td>
<td align="center">열린 창 찾기</td>
</tr>
</table>

<table>
<tr>
<td width="50%"><img src="docs/images/search-money.jpg" alt="환율"></td>
<td width="50%"><img src="docs/images/search-power.jpg" alt="전원 예약"></td>
</tr>
<tr>
<td align="center">환율</td>
<td align="center">전원 예약</td>
</tr>
</table>

- 휴대폰과 연결 영역은 설정에서 끌 수 있습니다.

### 창 관리와 화면 도구

<table>
<tr>
<td width="50%"><img src="docs/images/screen-text.jpg" alt="화면의 글자 복사"></td>
<td width="50%"><img src="docs/images/screen-colour.jpg" alt="화면의 색 추출"></td>
</tr>
<tr>
<td align="center">화면의 글자 복사</td>
<td align="center">화면의 색 추출</td>
</tr>
</table>

- 독의 시작 버튼을 오른쪽 클릭하면 열린 창을 바둑판으로 정렬하고, 창 배치를 저장해 두었다가 복원하고, 화면 밖으로 나간 창을 가져옵니다.
- 같은 메뉴에서 화면의 글자를 복사하고, 색을 뽑고, 크기를 재고, 화면 조각을 항상 위에 고정합니다. 글자 인식은 PC 안에서 합니다.
- 앱 메뉴에서 창을 작은 화면으로 띄우거나 투명도를 바꿉니다.
- 설정에서 켜면 Alt를 누른 채 창의 아무 곳이나 끌어 옮기고, 사용 중인 창에 테두리를 표시하고, 뒤의 창을 어둡게 할 수 있습니다.
- 화면 모서리에 동작을 정하고, Ctrl 두 번으로 마우스를 찾고, 클릭과 단축키를 화면에 표시할 수 있습니다. 모두 기본으로 꺼져 있습니다.

### 빠른 설정

<table>
<tr>
<td width="33%"><img src="docs/images/quick-settings.jpg" alt="빠른 설정"></td>
<td width="33%"><img src="docs/images/quick-toggles.jpg" alt="펼친 토글"></td>
<td width="33%"><img src="docs/images/quick-edit.jpg" alt="배치 편집"></td>
</tr>
<tr>
<td align="center">한눈에 보기</td>
<td align="center">토글 펼치기</td>
<td align="center">배치 편집</td>
</tr>
</table>

- Wi-Fi, 블루투스, 방해 금지, 전원 절약, 밝기, 음량을 바로 조절합니다.
- 소리 출력 기기 선택, 앱별 음량, 전원 모드 화면이 있습니다.
- 방해 금지와 화면 유지는 오른쪽 클릭해 정한 시간만 켤 수 있습니다. 마이크 모두 끄기와 화면 더 어둡게도 추가할 수 있습니다.
- 항목을 옮기고 크기를 바꾸고 숨기거나 추가할 수 있습니다. 타일을 오른쪽 클릭하면 그 기능의 Windows 설정이 열립니다.

### 클립보드와 보관함

<table>
<tr>
<td width="50%"><img src="docs/images/clipboard.jpg" alt="클립보드 기록"></td>
<td width="50%"><img src="docs/images/calendar.jpg" alt="할 일이 표시된 달력"></td>
</tr>
<tr>
<td align="center">클립보드 기록</td>
<td align="center">달력</td>
</tr>
</table>

- 클립보드 기록은 빠른 설정 위쪽 버튼으로 엽니다. 입력해서 찾고 방향키와 Enter로 붙여넣습니다. 최근 40개를 메모리에만 두며, 앱을 끄면 사라집니다.
- 기록을 오른쪽 클릭하면 한 줄로, 추적 정보를 떼고, 또는 키보드로 입력하듯 붙여넣습니다. 화면에 메모로 붙여 둘 수도 있습니다.
- 라이브 액티비티에 파일을 끌어다 놓으면 보관함에 모아 두었다가 다른 곳으로 꺼낼 수 있습니다.

### 알림센터와 달력

<img src="docs/images/notifications.jpg" width="520" alt="알림센터와 달력">

- 앱별로 알림을 묶고, 펼치고, 밀어서 지웁니다. 새 알림은 화면 아래에 잠깐 나타납니다.
- 달력은 공휴일, 주차, 할 일이 있는 날을 보여주고, 날짜를 오른쪽 클릭하면 리마인더를 추가합니다.
- Windows 알림을 읽으려면 [알림 연결](#처음-사용하기)이 필요합니다.

### 라이브 액티비티 · Now Bar · 다이나믹 아일랜드

<table>
<tr>
<td width="34%"><img src="docs/images/now-bar.jpg" alt="펼친 Now Bar"></td>
<td width="33%"><img src="docs/images/island-media.jpg" alt="아일랜드 미디어"><br><img src="docs/images/island-timer.jpg" alt="아일랜드 타이머"></td>
<td width="33%"><img src="docs/images/fullscreen-media.jpg" alt="전체화면 미디어"></td>
</tr>
<tr>
<td align="center">Now Bar</td>
<td align="center">다이나믹 아일랜드</td>
<td align="center">전체화면 미디어</td>
</tr>
</table>

<img src="docs/images/live-activities.jpg" width="620" alt="재생, 화면 녹화, 타이머가 나란히 있는 라이브 액티비티">

- 재생 중인 미디어, Windows 시계 앱의 타이머·스톱워치, 화면 녹화를 독 옆에 보여줍니다.
- Claude·ChatGPT·Gemini 등의 답변, 다운로드와 파일 복사, 디스코드 통화, 스팀 다운로드, 로그인 코드도 표시합니다. 항목마다 끌 수 있습니다.
- 다이나믹 아일랜드(선택 사항, 스퀴클 모양 포함)는 미디어, 알림, 음량·밝기·충전을 화면 위에 표시합니다.
- 전체화면 미디어 화면에는 위젯과 빠른 실행 버튼을 놓을 수 있습니다.

### Dex 스타일

<img src="docs/images/dex.jpg" alt="상단 상태 표시줄과 전체 폭 작업표시줄을 쓰는 Dex 스타일">

위에는 상태 표시줄, 아래에는 화면 전체 폭의 작업표시줄을 두는 배치입니다. 설정의 데스크톱 스타일에서 고릅니다.

### 바탕화면 위젯과 설정

<table>
<tr>
<td width="40%"><img src="docs/images/widget-gallery.jpg" alt="위젯 고르기"></td>
<td width="60%"><img src="docs/images/settings.jpg" alt="설정 창"></td>
</tr>
<tr>
<td align="center">위젯</td>
<td align="center">설정</td>
</tr>
</table>

- 시계, 달력, 날씨, 할 일, 플레이어, 사진, 시스템 성능, 네트워크, 저장공간, 즐겨찾는 앱 등 22종의 위젯을 놓습니다. 여러 개를 골라 한 번에 옮기고, 위젯마다 색을 정하고, 클릭해서 원하는 앱을 열 수 있습니다.
- UI 8.5 · 9.0 · 9.5 · 플루이드, 밝은/어두운 모드, 터치 조작을 지원합니다.
- 설정, 고정 앱, 앱 폴더, 위젯 배치, 상용구, 창 배치를 파일 하나로 백업하고 복원합니다. 상용구는 암호화되지 않습니다.
- 오래 쓰면 쉬라고 알려 주고, 배터리가 찼거나 부족할 때 알려 줍니다(기본 꺼짐).
- 한국어, 영어, 일본어, 중국어를 고를 수 있습니다.
- Galaxy Buds 연결 알림, 삼성 설정 바로가기 같은 삼성 기능은 PC에 설치된 삼성 앱을 사용합니다. 삼성 PC가 아니어도 앱은 쓸 수 있습니다.

## 설치

**필요한 것:** Windows 11이 설치된 x64 또는 ARM64(스냅드래곤 X 같은 Windows on Arm) PC. Windows 10 버전 2004 이상에도 설치할 수 있지만 충분히 확인하지 못했고, Windows 알림 연결은 Windows 11에서만 됩니다.

1. [최신 릴리스](https://github.com/Bundelldebug/OneTaskBar/releases/latest)에서 내 PC에 맞는 설치 파일을 받아 실행합니다. x64는 `OneTaskBar-Setup.exe`, ARM64는 `OneTaskBar-Setup-arm64.exe`입니다(10.0.1 A1A3부터 네이티브 지원).
2. 현재 사용자에게만 설치합니다(`%LOCALAPPDATA%\OneTaskBar\App\Native`). 설치에는 관리자 권한이 필요 없습니다.

> **서명되지 않은 빌드입니다.** Windows SmartScreen이나 조직 정책이 경고하거나 차단할 수 있습니다. 보안 기능을 끄지 마세요. 릴리스의 `SHA256SUMS`로 파일을 확인할 수 있습니다.

**설치 없이 쓰기:** 포터블 ZIP을 모두 풀고 실행합니다. Windows 알림 연결은 설치판에서만 됩니다.

```powershell
.\OneTaskBarNative.exe --replace
```

```powershell
.\OneTaskBarNative.exe --stop
```

**이전 C# 버전에서 넘어오기:** 설정, 고정 앱, 위젯을 이어서 씁니다. 설치 화면의 `이전 C# 버전 삭제` 또는 설정 → 소프트웨어 정보에서 이전 버전을 지울 수 있고, 설정 데이터는 남습니다.

**제거:** Windows 설정의 앱 목록에서 One TaskBar를 제거하거나 설치 폴더의 `Uninstall.cmd`를 실행합니다. 끝나면 결과를 알려 주고, 설정과 백업은 남깁니다.

## 처음 사용하기

- **설정 열기:** 빠른 설정 위쪽의 집 모양 버튼을 누릅니다.
- **알림 연결(선택):** 알림센터의 `Windows 알림 연결` 버튼이나 설정 → 패널 선택에서 연결합니다. 관리자 승인이 한 번 필요합니다.
- **Windows 기본 화면 함께 쓰기:** 시작 버튼, Windows 키, 검색, Alt+Tab, 작업 보기, 알림센터는 설정에서 Windows 기본 화면을 고를 수 있습니다.

## 단축키

| 단축키 | 기능 |
| --- | --- |
| Windows 키 | 시작 화면 |
| Win+S | 검색 |
| Win+1 ~ Win+0 | 독의 첫 번째 ~ 열 번째 앱 (Shift를 함께 누르면 새 창) |
| Alt+Tab | 창 전환. 이름을 입력해 찾고 Delete로 창 닫기 |
| Win+Tab | 바탕화면 한눈에 보기 |
| Ctrl+Shift+Tab+1 | One TaskBar를 끄고 Windows 작업표시줄 복원 |
| Ctrl+F / F3 (설정 창) | 설정 검색 |

Windows 키, Win+숫자, 검색, Alt+Tab, 작업 보기는 설정에 따라 Windows 기본 동작을 할 수 있습니다.

## 안전장치

- 별도의 감시 프로세스가 앱이 꺼지면 Windows 작업표시줄을 되돌립니다.
- 긴급 종료 단축키(Ctrl+Shift+Tab+1)는 설정에서 끌 수 있습니다. Windows 보안 화면에서는 동작하지 않습니다.

## 개인정보와 네트워크

설정, 고정 앱, 검색 기록, 로그는 이 PC에 저장합니다. 사용 정보를 수집하는 서버는 없습니다. 인터넷에 접속하는 경우는 다음과 같습니다.

- **업데이트 확인·설치:** GitHub 릴리스
- **환율:** 검색창에 환율을 물을 때만 frankfurter.dev에서 유럽중앙은행 기준 환율을 받습니다. 물어본 내용은 보내지 않습니다.
- **날씨 위젯:** 위치를 설정했을 때 Open-Meteo(직접 키를 넣으면 The Weather Channel)에 대략적인 좌표를 보냅니다.
- **YouTube 고화질 커버(기본 꺼짐):** 삼성 브라우저의 로컬 기록에서 재생 중인 영상을 찾아 `i.ytimg.com`에서 그림을 받습니다.
- **Google Tasks(선택):** 직접 연결했을 때만 리마인더를 Google과 동기화합니다.
- **Prism 연동:** Prism 앱이 내 다른 기기의 재생을 알려 주면 앨범 커버를 음악 서비스의 이미지 서버에서 받습니다. 설정에서 끌 수 있습니다.

## 알려진 제한

- 다중 모니터, 서로 다른 배율의 모니터, 서드파티 앱의 고정 알림 영역 아이콘은 실제 장치에서 확인하지 못했습니다.
- 관리자 권한으로 실행한 게임이나 앱 위에서 단축키를 쓰려면 설정에서 관리자 권한 창 지원을 켜야 합니다.
- 설치·업데이트·삭제 전 과정은 모든 환경에서 확인되지 않았습니다.
- 문제가 있으면 [이슈](https://github.com/Bundelldebug/OneTaskBar/issues)로 알려 주세요. 사용한 버전, Windows 버전, 재현 방법을 함께 적어 주시면 좋습니다.

## 빌드

앱 소스는 [`native/`](native/)에 있습니다. MinGW-w64(WinLibs의 `g++`, `cmake`, `ninja`)와 Rust(`stable-x86_64-pc-windows-gnu`)가 필요합니다. 화면은 C++, 새 기능의 계산과 처리는 [`native/rust/otb_core`](native/rust/otb_core)의 Rust 코드가 맡습니다.

```powershell
rustup toolchain install stable-x86_64-pc-windows-gnu
```

```powershell
./native/Build-Native.ps1
```

결과물은 `native/out/OneTaskBarNative.exe`입니다. 루트의 `src/`는 이전 C#(.NET Framework) 버전의 소스입니다.

## 라이선스

[GNU GPL 3.0](LICENSE) (10.0.0 A1C7까지는 MIT) · [타사 저작권 고지](THIRD_PARTY_NOTICES.txt)

Microsoft, 삼성, Apple과 관계없는 개인 프로젝트입니다. 화면에 보이는 앱 아이콘과 상표는 각 소유자의 것이며, 앱은 PC에 설치된 앱에서 아이콘을 읽어 표시합니다.
