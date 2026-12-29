#include "system/WifiScan.h"

#include <wlanapi.h>

#include <algorithm>
#include <map>
#include <mutex>

#include "core/Log.h"
#include "ui/Loc.h"

namespace otb {

namespace {

// WifiLink.GenerationFor: HT 4, VHT 5, HE 6, EHT 7.
int GenerationFor(int phy) { return phy == 7 ? 4 : phy == 8 ? 5 : phy == 10 ? 6 : phy == 11 ? 7 : 0; }

std::wstring FromUtf8(const std::string& bytes) {
    if (bytes.empty()) return L"";
    int length = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), int(bytes.size()), nullptr, 0);
    std::wstring text(length, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, bytes.data(), int(bytes.size()), text.data(), length);
    return text;
}

std::wstring Escape(const std::wstring& text) {
    std::wstring out;
    for (wchar_t c : text) {
        if (c == L'&') out += L"&amp;";
        else if (c == L'<') out += L"&lt;";
        else if (c == L'>') out += L"&gt;";
        else if (c == L'"') out += L"&quot;";
        else if (c == L'\'') out += L"&apos;";
        else out += c;
    }
    return out;
}

std::wstring ErrorText(DWORD code) {
    wchar_t* buffer = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0,
                   reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
    std::wstring text = buffer ? buffer : L"";
    LocalFree(buffer);
    while (!text.empty() && (text.back() == L'\n' || text.back() == L'\r' || text.back() == L' ')) text.pop_back();
    return text.empty() ? loc::Fill(L"오류 {}", {std::to_wstring(code)}) : text;
}

static std::vector<WifiNetwork> AddWifiNetwork(auto& all) {
    // C#: one entry per name (the connected one, else one with a profile), the connected first, then by signal.
    std::map<std::wstring, WifiNetwork> best;
    for (const auto& network : all) {
        auto found = best.find(network.name);
        if (found == best.end()) {
            best[network.name] = network;
            continue;
        }
        const auto& held = found->second;
        bool better = network.connected != held.connected ? network.connected : (!network.profile.empty() && held.profile.empty());
        if (better) found->second = network;
    }
    std::vector<WifiNetwork> result;
    for (auto& entry : best) result.push_back(entry.second);
    std::stable_sort(result.begin(), result.end(), [](const WifiNetwork& a, const WifiNetwork& b) {
        if (a.connected != b.connected) return a.connected;
        return a.signal > b.signal;
    });
    return result;
}

std::vector<WifiNetwork> ReadNetworks(HANDLE client, const std::vector<GUID>& adapters) {
    std::vector<WifiNetwork> all;
    for (const GUID& adapter : adapters) {
        WLAN_AVAILABLE_NETWORK_LIST* list = nullptr;
        if (WlanGetAvailableNetworkList(client, &adapter, 0, nullptr, &list) != ERROR_SUCCESS || !list) continue;
        for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
            const auto& item = list->Network[i];
            ULONG length = std::min<ULONG>(32, item.dot11Ssid.uSSIDLength);
            if (!length) continue;
            WifiNetwork network;
            network.ssid.assign(reinterpret_cast<const char*>(item.dot11Ssid.ucSSID), length);
            network.name = FromUtf8(network.ssid);
            network.profile = item.strProfileName;
            network.adapter = adapter;
            network.signal = std::clamp(int(item.wlanSignalQuality), 0, 100);
            network.secure = item.bSecurityEnabled != FALSE;
            network.authentication = int(item.dot11DefaultAuthAlgorithm);
            network.connected = (item.dwFlags & WLAN_AVAILABLE_NETWORK_CONNECTED) != 0;
            for (ULONG p = 0; p < std::min<ULONG>(8, item.uNumberOfPhyTypes); ++p)
                network.generation = std::max(network.generation, GenerationFor(int(item.dot11PhyTypes[p])));
            all.push_back(network);
        }
        WlanFreeMemory(list);
    }
    return AddWifiNetwork(all);
}

struct ScanWait {
    std::mutex gate;
    std::map<GUID, int, bool (*)(const GUID&, const GUID&)> results{[](const GUID& a, const GUID& b) { return memcmp(&a, &b, sizeof(GUID)) < 0; }};
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ~ScanWait() { CloseHandle(done); }
    void Check() {
        for (const auto& entry : results)
            if (entry.second == 0) return;
        SetEvent(done);
    }
};

void WINAPI ScanNotice(WLAN_NOTIFICATION_DATA* data, void* context) {
    // ACM notices 7 (scan complete) and 8 (scan failed).
    if (!data || !(data->NotificationSource & WLAN_NOTIFICATION_SOURCE_ACM)) return;
    if (data->NotificationCode != wlan_notification_acm_scan_complete && data->NotificationCode != wlan_notification_acm_scan_fail) return;
    auto* wait = static_cast<ScanWait*>(context);
    std::lock_guard<std::mutex> lock(wait->gate);
    auto found = wait->results.find(data->InterfaceGuid);
    if (found == wait->results.end()) return;
    found->second = data->NotificationCode == wlan_notification_acm_scan_complete ? 1 : -1;
    wait->Check();
}

}  // namespace

static WifiSnapshot WaitForWifiScan(auto& cancel, auto& snapshot, HANDLE& client, auto& adapters) {
    if (adapters.empty()) {
        WlanCloseHandle(client, nullptr);
        snapshot.notice = L"Wi-Fi 어댑터를 찾지 못했습니다.";
        return snapshot;
    }
    ScanWait wait;
    for (const GUID& adapter : adapters) wait.results[adapter] = 0;
    DWORD previous = 0;
    bool registered = WlanRegisterNotification(client, WLAN_NOTIFICATION_SOURCE_ACM, FALSE, ScanNotice, &wait, nullptr, &previous) == ERROR_SUCCESS;
    for (const GUID& adapter : adapters)
        if (WlanScan(client, &adapter, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
            std::lock_guard<std::mutex> lock(wait.gate);
            wait.results[adapter] = -1;
        }
    {
        std::lock_guard<std::mutex> lock(wait.gate);
        wait.Check();
    }
    bool signaled = false;
    for (int waited = 0; registered && waited < 4500 && !cancel; waited += 100)
        if (WaitForSingleObject(wait.done, 100) == WAIT_OBJECT_0) {
            signaled = true;
            break;
        }
    if (registered) WlanRegisterNotification(client, WLAN_NOTIFICATION_SOURCE_NONE, FALSE, nullptr, nullptr, nullptr, &previous);
    bool success = signaled;
    {
        std::lock_guard<std::mutex> lock(wait.gate);
        for (const auto& entry : wait.results)
            if (entry.second != 1) success = false;
    }
    if (!cancel) snapshot.networks = ReadNetworks(client, adapters);
    if (!success) snapshot.notice = L"재검색을 완료하지 못해 Windows의 마지막 네트워크 목록을 표시합니다.";
    WlanCloseHandle(client, nullptr);
    return snapshot;
}

WifiSnapshot ScanWifi(const std::atomic<bool>& cancel) {
    WifiSnapshot snapshot;
    HANDLE client = nullptr;
    DWORD version = 0;
    if (WlanOpenHandle(2, nullptr, &version, &client) != ERROR_SUCCESS) {
        snapshot.notice = L"Wi-Fi 어댑터를 찾지 못했습니다.";
        return snapshot;
    }
    WLAN_INTERFACE_INFO_LIST* interfaces = nullptr;
    std::vector<GUID> adapters;
    if (WlanEnumInterfaces(client, nullptr, &interfaces) == ERROR_SUCCESS && interfaces) {
        for (DWORD i = 0; i < interfaces->dwNumberOfItems; ++i) adapters.push_back(interfaces->InterfaceInfo[i].InterfaceGuid);
        WlanFreeMemory(interfaces);
    }
    return WaitForWifiScan(cancel, snapshot, client, adapters);
}

static void ConnectNamedNetwork(auto& network, const std::wstring& password, HANDLE& client, DWORD& code, GUID& adapter,
    std::wstring& profile) {
    std::wstring auth = network.secure ? (network.authentication == 9 ? L"WPA3SAE" : L"WPA2PSK") : L"open";
    std::wstring encryption = network.secure ? L"AES" : L"none";
    profile = network.name;
    std::wstring key = network.secure ? L"<sharedKey><keyType>passPhrase</keyType><protected>false</protected><keyMaterial>" + Escape(password) +
                                            L"</keyMaterial></sharedKey>"
                                      : L"";
    wchar_t hex[3];
    std::wstring ssidHex;
    for (unsigned char c : network.ssid) {
        swprintf(hex, 3, L"%02X", c);
        ssidHex += hex;
    }
    std::wstring xml = L"<?xml version=\"1.0\"?><WLANProfile xmlns=\"http://www.microsoft.com/networking/WLAN/profile/v1\"><name>" + Escape(profile) +
                       L"</name><SSIDConfig><SSID><hex>" + ssidHex + L"</hex><name>" + Escape(network.name) +
                       L"</name></SSID></SSIDConfig><connectionType>ESS</connectionType><connectionMode>auto</connectionMode><MSM><security><authEncryption><authentication>" +
                       auth + L"</authentication><encryption>" + encryption + L"</encryption><useOneX>false</useOneX></authEncryption>" + key +
                       L"</security></MSM></WLANProfile>";
    DWORD reason = 0;
    code = WlanSetProfile(client, &adapter, WLAN_PROFILE_USER, xml.c_str(), nullptr, TRUE, nullptr, &reason);
    SecureZeroMemory(xml.data(), xml.size() * sizeof(wchar_t));
}

std::wstring ConnectWifi(const WifiNetwork& network, const std::wstring& password) {
    HANDLE client = nullptr;
    DWORD version = 0;
    DWORD code = WlanOpenHandle(2, nullptr, &version, &client);
    if (code != ERROR_SUCCESS) return ErrorText(code);
    std::wstring error;
    GUID adapter = network.adapter;
    if (network.connected) {
        code = WlanDisconnect(client, &adapter, nullptr);
        if (code != ERROR_SUCCESS) error = ErrorText(code);
        WlanCloseHandle(client, nullptr);
        return error;
    }
    std::wstring profile = network.profile;
    if (profile.empty()) {
        // DOT11_AUTH_ALGO_RSNA_PSK (7) and WPA3-SAE (9) can be made from a passphrase; others need a Windows profile.
        if (network.secure && network.authentication != 7 && network.authentication != 9) {
            WlanCloseHandle(client, nullptr);
            return L"이 네트워크는 Windows에 저장된 연결 프로필이 필요합니다.";
        }
        ConnectNamedNetwork(network, password, client, code, adapter, profile);
        if (code != ERROR_SUCCESS) {
            WlanCloseHandle(client, nullptr);
            return ErrorText(code);
        }
    }
    WLAN_CONNECTION_PARAMETERS parameters{};
    parameters.wlanConnectionMode = wlan_connection_mode_profile;
    parameters.strProfile = profile.c_str();
    parameters.dot11BssType = dot11_BSS_type_any;
    code = WlanConnect(client, &adapter, &parameters, nullptr);
    if (code != ERROR_SUCCESS) error = ErrorText(code);
    WlanCloseHandle(client, nullptr);
    return error;
}

}  // namespace otb
