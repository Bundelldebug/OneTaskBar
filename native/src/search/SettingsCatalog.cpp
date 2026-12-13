#include "search/SettingsCatalog.h"

#include <windows.h>
#include <shellapi.h>

#include "core/Log.h"

namespace otb {

namespace {

SearchSetting Simple(const wchar_t* name, const wchar_t* keywords, const wchar_t* icon, const wchar_t* uri) {
    return SearchSetting{name, keywords, icon, uri ? uri : L"", L"", L""};
}
SearchSetting Page(const wchar_t* name, const wchar_t* keywords, const wchar_t* icon, const wchar_t* page) {
    return SearchSetting{name, std::wstring(keywords) + L" Windows 설정 settings", icon, std::wstring(L"ms-settings:") + page, L"", L""};
}
SearchSetting Command(const wchar_t* name, const wchar_t* keywords, const wchar_t* icon, const wchar_t* executable, const std::wstring& arguments) {
    return SearchSetting{name, std::wstring(keywords) + L" 제어판 control panel", icon, L"", executable, arguments};
}
SearchSetting Panel(const wchar_t* name, const wchar_t* keywords, const wchar_t* icon, const wchar_t* canonical, const wchar_t* page = nullptr) {
    return Command(name, keywords, icon, L"control.exe", std::wstring(L"/name Microsoft.") + canonical + (page ? std::wstring(L" /page ") + page : L""));
}
std::wstring SystemPath(const wchar_t* file) {
    wchar_t folder[MAX_PATH];
    GetSystemDirectoryW(folder, MAX_PATH);
    return std::wstring(folder) + L"\\" + file;
}
SearchSetting Console(const wchar_t* name, const wchar_t* keywords, const wchar_t* icon, const wchar_t* file) {
    return Command(name, keywords, icon, L"mmc.exe", L"\"" + SystemPath(file) + L"\"");
}

static void AppendCommonSettings(auto& settings) {
    settings.insert(settings.end(), {
        Simple(L"알림", L"notification 방해금지 집중", L"focus", L"ms-settings:notifications"),
        Simple(L"디스플레이", L"밝기 화면 해상도 배율 display brightness", L"window", L"ms-settings:display"),
        Simple(L"소리", L"음량 음소거 volume sound 오디오", L"volume", L"ms-settings:sound"),
        Simple(L"화면 꾸미기", L"배경 테마 색상 wallpaper theme", L"window", L"ms-settings:personalization"),
        Simple(L"성능 및 전원", L"배터리 power battery 절전", L"battery", L"ms-settings:powersleep"),
        Simple(L"Wi-Fi", L"와이파이 인터넷 무선 네트워크 network", L"wifi", L"ms-settings:network-wifi"),
        Simple(L"블루투스", L"bluetooth 기기 연결 장치", L"bluetooth", L"ms-settings:bluetooth"),
        Simple(L"앱", L"프로그램 application 설치 제거", L"apps", L"ms-settings:appsfeatures"),
        Simple(L"키보드", L"keyboard 입력 언어 터치", L"window", L"ms-settings:typing"),
        Simple(L"One TaskBar 설정", L"런처 독 시작 검색", L"home", nullptr),
        Page(L"고급 디스플레이", L"새로 고침 빈도 주사율 모니터 refresh rate HDR", L"window", L"display-advanced"),
        Page(L"야간 모드", L"블루라이트 night light 색온도", L"brightness", L"nightlight"),
        Page(L"저장소", L"디스크 공간 임시 파일 정리 storage sense", L"folder", L"storagesense"),
        Page(L"클립보드", L"복사 붙여넣기 기록 동기화 clipboard history", L"window", L"clipboard"),
    });
}

static void AppendWindowsSettings(auto& settings) {
    settings.insert(settings.end(), {
        Page(L"시스템 정보", L"PC 사양 컴퓨터 이름 RAM 프로세서 about device specs", L"window", L"about"),
        Page(L"멀티태스킹", L"창 맞춤 스냅 가상 데스크톱 multitasking snap", L"window", L"multitasking"),
        Page(L"기본 앱", L"파일 연결 브라우저 default apps 확장자", L"apps", L"defaultapps"),
        Page(L"시작 프로그램", L"로그인 자동 시작 startup apps 부팅", L"apps", L"startupapps"),
        Page(L"선택적 기능", L"Windows 기능 optional features 언어 팩", L"apps", L"optionalfeatures"),
        Page(L"이더넷", L"유선랜 인터넷 Ethernet IP DNS", L"ethernet", L"network-ethernet"),
        Page(L"VPN", L"가상 사설망 네트워크 vpn", L"wifi", L"network-vpn"),
        Page(L"프록시", L"인터넷 proxy 서버", L"wifi", L"network-proxy"),
        Page(L"모바일 핫스팟", L"인터넷 공유 테더링 mobile hotspot", L"wifi", L"network-mobilehotspot"),
        Page(L"비행기 모드", L"무선 airplane mode", L"wifi", L"network-airplanemode"),
        Page(L"프린터 및 스캐너", L"인쇄 printer scanner 장치 추가", L"window", L"printers"),
        Page(L"마우스", L"커서 포인터 mouse 스크롤", L"mouse", L"mousetouchpad"),
        Page(L"터치패드", L"트랙패드 제스처 touchpad trackpad", L"mouse", L"devices-touchpad"),
        Page(L"배경 화면", L"바탕화면 사진 wallpaper background", L"window", L"personalization-background"),
        Page(L"색 및 테마 모드", L"강조 색상 다크 라이트 color dark light", L"window", L"colors"),
        Page(L"잠금 화면", L"잠금화면 lock screen 배경", L"window", L"lockscreen"),
        Page(L"Windows 작업표시줄", L"taskbar 작업 표시줄 정렬 숨기기", L"window", L"taskbar"),
        Page(L"Windows 시작 메뉴", L"start 추천 항목 시작 화면", L"apps", L"personalization-start"),
        Page(L"테마", L"테마 바탕화면 theme 소리", L"window", L"themes"),
        Page(L"사용자 정보", L"계정 사진 프로필 account your info", L"window", L"yourinfo"),
        Page(L"로그인 옵션", L"암호 PIN 지문 얼굴 Windows Hello sign in", L"window", L"signinoptions"),
    });
}

static void AppendAccessibilityAndRecovery(auto& settings) {
    settings.insert(settings.end(), {
        Page(L"다른 사용자", L"계정 추가 가족 other users", L"window", L"otherusers"),
        Page(L"날짜 및 시간", L"시계 시간대 date time timezone", L"window", L"dateandtime"),
        Page(L"언어 및 지역", L"한국어 영어 language region 키보드 언어", L"keyboard", L"regionlanguage"),
        Page(L"접근성 디스플레이", L"텍스트 크기 애니메이션 접근성 accessibility", L"window", L"easeofaccess-display"),
        Page(L"돋보기", L"화면 확대 magnifier zoom", L"search", L"easeofaccess-magnifier"),
        Page(L"내레이터", L"화면 읽기 narrator 스크린 리더", L"volume", L"easeofaccess-narrator"),
        Page(L"접근성 키보드", L"고정키 필터키 화상 키보드 sticky filter keys", L"keyboard", L"easeofaccess-keyboard"),
        Page(L"대비 테마", L"고대비 high contrast 접근성", L"window", L"easeofaccess-highcontrast"),
        Page(L"위치 권한", L"위치 정보 location 개인정보 privacy", L"window", L"privacy-location"),
        Page(L"카메라 권한", L"웹캠 webcam camera 개인정보 privacy", L"window", L"privacy-webcam"),
        Page(L"마이크 권한", L"녹음 microphone 개인정보 privacy", L"volume", L"privacy-microphone"),
        Page(L"Windows 보안", L"백신 Defender 바이러스 방화벽 security", L"window", L"windowsdefender"),
        Page(L"Windows 업데이트", L"업데이트 update 보안 패치", L"window", L"windowsupdate"),
        Page(L"복구", L"PC 초기화 고급 시작 recovery reset", L"window", L"recovery"),
        Page(L"정품 인증", L"제품 키 라이선스 activation license", L"window", L"activation"),
        Page(L"문제 해결", L"troubleshoot 진단 복구 도구", L"settings", L"troubleshoot"),
        Console(L"하드 디스크 파티션 만들기 및 포맷", L"디스크 관리 파티션 관리 하드디스크 볼륨 축소 확장 disk management partition diskmgmt", L"folder",
                L"diskmgmt.msc"),
        Panel(L"덮개를 닫을 때의 작동 설정", L"노트북 덮개 닫기 전원 단추 lid close closing laptop power button", L"battery", L"PowerOptions",
              L"pageGlobalSettings"),
    });
}

static void AppendControlPanelTools(auto& settings) {
    settings.insert(settings.end(), {
        Panel(L"전원 옵션", L"전원 관리 옵션 전력 절전 power options plans", L"battery", L"PowerOptions"),
        Panel(L"전원 관리 옵션 편집", L"절전 모드 시간 디스플레이 끄기 plan settings", L"battery", L"PowerOptions", L"pagePlanSettings"),
        Panel(L"프로그램 및 기능", L"프로그램 제거 삭제 변경 uninstall programs features", L"apps", L"ProgramsAndFeatures"),
        Command(L"Windows 기능 켜기/끄기", L"Hyper-V 가상화 WSL Windows features", L"apps", L"optionalfeatures.exe", L""),
        Command(L"네트워크 연결", L"어댑터 설정 변경 IP DNS 속성 ncpa network adapter connections", L"wifi", L"control.exe", L"ncpa.cpl"),
        Panel(L"네트워크 및 공유 센터", L"네트워크 상태 공유 설정 network sharing center", L"wifi", L"NetworkAndSharingCenter"),
        Command(L"소리 제어판", L"재생 녹음 출력 입력 장치 사운드 속성 mmsys sound", L"volume", L"control.exe", L"mmsys.cpl"),
        Panel(L"마우스 속성", L"포인터 단추 휠 속도 mouse properties", L"mouse", L"Mouse"),
        Panel(L"키보드 속성", L"반복 속도 지연 keyboard properties", L"keyboard", L"Keyboard"),
        Panel(L"날짜 및 시간 제어판", L"인터넷 시간 동기화 date time clock", L"window", L"DateAndTime"),
        Panel(L"국가 또는 지역", L"날짜 시간 형식 로캘 유니코드 region locale", L"keyboard", L"RegionAndLanguage"),
        Panel(L"사용자 계정", L"계정 유형 관리자 암호 UAC user accounts", L"window", L"UserAccounts"),
        Panel(L"자격 증명 관리자", L"저장된 암호 credential manager", L"window", L"CredentialManager"),
        Panel(L"글꼴", L"글꼴 설치 삭제 font fonts", L"window", L"Fonts"),
        Panel(L"파일 탐색기 옵션", L"폴더 옵션 숨김 파일 확장명 표시 file explorer folder options", L"folder", L"FolderOptions"),
    });
}

static void AppendSystemConsoles(auto& settings) {
    settings.insert(settings.end(), {
        Panel(L"인덱싱 옵션", L"검색 색인 index indexing options", L"search", L"IndexingOptions"),
        Panel(L"인터넷 옵션", L"브라우저 보안 연결 internet options", L"wifi", L"InternetOptions"),
        Panel(L"저장소 공간", L"저장소 풀 드라이브 storage spaces", L"folder", L"StorageSpaces"),
        Panel(L"파일 히스토리", L"파일 백업 이전 버전 file history backup", L"folder", L"FileHistory"),
        Command(L"고급 시스템 설정", L"성능 환경 변수 사용자 프로필 시작 및 복구 sysdm environment variables advanced system", L"window", L"control.exe",
                L"sysdm.cpl,,3"),
        Console(L"장치 관리자", L"드라이버 하드웨어 장치 device manager devmgmt", L"settings", L"devmgmt.msc"),
        Console(L"컴퓨터 관리", L"로컬 사용자 디스크 관리 computer management compmgmt", L"window", L"compmgmt.msc"),
        Console(L"서비스", L"Windows 서비스 자동 시작 services", L"settings", L"services.msc"),
        Console(L"이벤트 뷰어", L"Windows 로그 오류 기록 event viewer eventvwr", L"window", L"eventvwr.msc"),
        Console(L"작업 스케줄러", L"예약 작업 자동 실행 task scheduler taskschd", L"window", L"taskschd.msc"),
        Console(L"성능 모니터", L"시스템 모니터 리소스 performance monitor perfmon", L"window", L"perfmon.msc"),
        Console(L"고급 보안이 포함된 Windows 방화벽", L"방화벽 인바운드 아웃바운드 규칙 firewall", L"window", L"wf.msc"),
    });
}

std::vector<SearchSetting> Build() {
    std::vector<SearchSetting> settings;
    settings.reserve(83);
    AppendCommonSettings(settings);
    AppendWindowsSettings(settings);
    AppendAccessibilityAndRecovery(settings);
    AppendControlPanelTools(settings);
    AppendSystemConsoles(settings);
    return settings;
}

}  // namespace

std::function<void()> openAppSettings;

const std::vector<SearchSetting>& SearchSettings() {
    static const std::vector<SearchSetting> settings = Build();
    return settings;
}

void SearchSetting::Open() const {
    if (AppSettings()) {
        if (openAppSettings) openAppSettings();
        return;
    }
    std::wstring file = executable.empty() ? uri : SystemPath(executable.c_str());
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", file.c_str(), arguments.empty() ? nullptr : arguments.c_str(), nullptr,
                                                SW_SHOWNORMAL)) <= 32)
        Log("settings-open", "failed: " + Narrow(name));
}

}  // namespace otb
