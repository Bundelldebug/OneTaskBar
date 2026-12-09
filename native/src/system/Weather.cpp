#include "system/Weather.h"
#include "ui/Loc.h"

#include <winhttp.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <mutex>
#include <thread>

#include "core/Json.h"
#include "core/Log.h"
#include "shell/Pins.h"
#include "system/WinRt.h"

namespace otb {

namespace winrt {

// Windows.Devices.Geolocation by hand (MinGW has no projection).
struct IGeolocatorStatics : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE RequestAccessAsync(IAsyncOperation** operation) = 0;
};
struct IGeolocator : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_DesiredAccuracy(int* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_DesiredAccuracy(int value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_MovementThreshold(double* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_MovementThreshold(double value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ReportInterval(UINT32* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_ReportInterval(UINT32 value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_LocationStatus(int* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetGeopositionAsync(IAsyncOperation** operation) = 0;
};
struct IGeoposition : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Coordinate(IInspectable** value) = 0;
};
struct IGeocoordinate : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Latitude(double* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Longitude(double* value) = 0;
};
// IAsyncOperation<GeolocationAccessStatus>: its result is an enum, not an object.
struct IAsyncOperationEnum : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE put_Completed(IUnknown* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Completed(IUnknown** handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResults(int* result) = 0;
};

const IID IID_GeolocatorStatics = {0x9a8e7571, 0x2df5, 0x4591, {0x9f, 0x87, 0xeb, 0x5f, 0xd8, 0x94, 0xe9, 0xb7}};
const IID IID_Geolocator = {0xa9c3bf62, 0x4524, 0x4989, {0x8a, 0xa9, 0xde, 0x01, 0x9d, 0x2e, 0x55, 0x1f}};
const IID IID_Geoposition = {0xc18d0454, 0x7d41, 0x4ff7, {0xa9, 0x57, 0x9d, 0xff, 0xb4, 0xef, 0x7f, 0x5b}};
const IID IID_Geocoordinate = {0xee21a3aa, 0x976a, 0x4c70, {0x80, 0x3d, 0x08, 0x3e, 0xa5, 0x5b, 0xcb, 0xc4}};
// From native/tools/PinterfaceIid.ps1.
const IID IID_AccessOperation = {0xde2b24d0, 0xb726, 0x57b1, {0xa7, 0xc5, 0xe5, 0xa1, 0x39, 0x32, 0xb7, 0xde}};
const IID IID_AccessCompleted = {0xf3524c93, 0xe5c7, 0x5b88, {0xbe, 0xdb, 0xd3, 0xe6, 0x37, 0xcf, 0xf2, 0x71}};
const IID IID_PositionOperation = {0xee73ecf0, 0x099d, 0x57e5, {0x84, 0x07, 0x5b, 0x32, 0xe5, 0xaf, 0x1c, 0xc4}};
const IID IID_PositionCompleted = {0x7668a704, 0x244e, 0x5e12, {0x8d, 0xcb, 0x92, 0xa3, 0x29, 0x9e, 0xba, 0x26}};

}  // namespace winrt

namespace {

std::mutex lock;
WeatherReport current;
bool hasReport = false, busy = false;
std::wstring problem;
// the name of the place Windows located (reverse geocoded), shown instead of "현재 위치".
std::wstring locatedName;
double namedLatitude = 1000, namedLongitude = 1000;
ULONGLONG nextAt = 0;

struct Settings {
    std::wstring place, key;
    double latitude = 0, longitude = 0;
    bool autoLocation = false;
};

Settings ReadSettings() {
    Json json = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    Settings settings;
    settings.place = json["WeatherPlace"].String();
    settings.key = json["WeatherChannelKey"].String();
    settings.latitude = json["WeatherLatitude"].Number();
    settings.longitude = json["WeatherLongitude"].Number();
    settings.autoLocation = json["WeatherAutoLocation"].Bool(false);
    auto blank = [](const std::wstring& text) { return text.find_first_not_of(L" \t\r\n") == std::wstring::npos; };
    if (blank(settings.place)) settings.place.clear();
    if (blank(settings.key)) settings.key.clear();
    return settings;
}

void SetProblem(const std::wstring& text) {
    std::lock_guard<std::mutex> guard(lock);
    problem = text;
}

// Waits on a system thread's completion (this is a worker thread).
template <typename Operation>
bool Wait(Operation* operation, const IID& handler) {
    if (!operation) return false;
    // Shared with the handler, which may still run after a timeout.
    struct State {
        HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        int status = 0;
        ~State() { CloseHandle(done); }
    };
    auto state = std::make_shared<State>();
    Com<IUnknown> completion(new winrt::Completion(handler, [state](winrt::IAsyncOperation*, int status) {
        state->status = status;
        SetEvent(state->done);
    }));
    return SUCCEEDED(operation->put_Completed(completion.Get())) && WaitForSingleObject(state->done, 30000) == WAIT_OBJECT_0 && state->status == winrt::kCompleted;
}

// Windows' own location service (C# Locate): asks for access, then one position.
bool Locate(double& latitude, double& longitude) {
    auto statics = winrt::Statics<winrt::IGeolocatorStatics>(L"Windows.Devices.Geolocation.Geolocator", winrt::IID_GeolocatorStatics);
    Com<winrt::IAsyncOperation> accessCall;
    if (!statics || FAILED(statics->RequestAccessAsync(accessCall.Put()))) {
        SetProblem(L"현재 위치를 찾지 못했습니다");
        return false;
    }
    Com<winrt::IAsyncOperationEnum> access;
    accessCall->QueryInterface(winrt::IID_AccessOperation, access.PutVoid());
    int status = 0;
    if (!Wait(access.Get(), winrt::IID_AccessCompleted) || FAILED(access->GetResults(&status)) || status != 1) {
        SetProblem(L"Windows 설정에서 위치 권한을 켜 주세요");
        Log("weather", "location access " + std::to_string(status));
        return false;
    }
    HSTRING_HEADER header;
    HSTRING name;
    const wchar_t* className = L"Windows.Devices.Geolocation.Geolocator";
    WindowsCreateStringReference(className, UINT32(wcslen(className)), &header, &name);
    Com<IInspectable> instance;
    Com<winrt::IGeolocator> locator;
    Com<winrt::IAsyncOperation> positionCall;
    if (FAILED(RoActivateInstance(name, instance.Put())) || FAILED(instance->QueryInterface(winrt::IID_Geolocator, locator.PutVoid())) ||
        FAILED(locator->GetGeopositionAsync(positionCall.Put())) || !Wait(positionCall.Get(), winrt::IID_PositionCompleted)) {
        SetProblem(L"현재 위치를 찾지 못했습니다");
        return false;
    }
    Com<IInspectable> result;
    Com<winrt::IGeoposition> position;
    Com<IInspectable> coordinateObject;
    Com<winrt::IGeocoordinate> coordinate;
    if (FAILED(positionCall->GetResults(result.Put())) || !result || FAILED(result->QueryInterface(winrt::IID_Geoposition, position.PutVoid())) ||
        FAILED(position->get_Coordinate(coordinateObject.Put())) || !coordinateObject ||
        FAILED(coordinateObject->QueryInterface(winrt::IID_Geocoordinate, coordinate.PutVoid())) || FAILED(coordinate->get_Latitude(&latitude)) ||
        FAILED(coordinate->get_Longitude(&longitude))) {
        SetProblem(L"현재 위치를 찾지 못했습니다");
        return false;
    }
    latitude = std::round(latitude * 100) / 100;
    longitude = std::round(longitude * 100) / 100;
    return true;
}

// HTTPS GET with a 10 s limit (C# Download); empty on failure.
std::string Download(const std::wstring& host, const std::wstring& path) {
    std::string body;
    HINTERNET session = WinHttpOpen(L"One TaskBar", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return body;
    WinHttpSetTimeouts(session, 10000, 10000, 10000, 10000);
    HINTERNET connection = WinHttpConnect(session, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET request = connection ? WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    DWORD code = 0, size = sizeof(code);
    if (request && WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(request, nullptr) &&
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX) && code == 200) {
        DWORD available = 0;
        while (WinHttpQueryDataAvailable(request, &available) && available > 0 && body.size() < 262144) {
            std::string chunk(available, '\0');
            DWORD read = 0;
            if (!WinHttpReadData(request, chunk.data(), available, &read) || read == 0) break;
            body.append(chunk.data(), read);
        }
    }
    if (request) WinHttpCloseHandle(request);
    if (connection) WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
    return body;
}

std::wstring Number(double value, int decimals) {
    wchar_t text[32];
    swprintf(text, 32, decimals == 3 ? L"%.3f" : L"%.2f", value);
    std::wstring result = text;
    // Trim like .NET's "0.###".
    while (!result.empty() && result.back() == L'0') result.pop_back();
    if (!result.empty() && result.back() == L'.') result.pop_back();
    return result;
}

std::wstring Escape(const std::wstring& text) {
    int length = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()), nullptr, 0, nullptr, nullptr);
    std::string utf8(length, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()), utf8.data(), length, nullptr, nullptr);
    std::wstring result;
    for (unsigned char c : utf8) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            result += wchar_t(c);
        } else {
            wchar_t part[4];
            swprintf(part, 4, L"%%%02X", c);
            result += part;
        }
    }
    return result;
}

// Minutes since 2000-01-01 for "yyyy-MM-ddTHH:mm" (local), or -1.
long long Minutes(const std::wstring& text) {
    int y, mo, d, h, mi;
    if (swscanf(text.c_str(), L"%d-%d-%dT%d:%d", &y, &mo, &d, &h, &mi) != 5) return -1;
    SYSTEMTIME time{};
    time.wYear = WORD(y);
    time.wMonth = WORD(mo);
    time.wDay = WORD(d);
    time.wHour = WORD(h);
    time.wMinute = WORD(mi);
    FILETIME file;
    if (!SystemTimeToFileTime(&time, &file)) return -1;
    return (LONGLONG(ULARGE_INTEGER{{file.dwLowDateTime, file.dwHighDateTime}}.QuadPart) / 600000000LL);
}

long long Minutes(const SYSTEMTIME& now) {
    FILETIME file;
    SystemTimeToFileTime(&now, &file);
    return LONGLONG(ULARGE_INTEGER{{file.dwLowDateTime, file.dwHighDateTime}}.QuadPart) / 600000000LL;
}

bool Wet(int code) { return (code >= 51 && code <= 67) || (code >= 80 && code <= 82) || code >= 95; }

bool ParseWeatherChannel(const std::string& currentJson, const std::string& hourlyJson, const SYSTEMTIME& now, WeatherReport& report) {
    Json current = Json::Parse(currentJson), hourly = Json::Parse(hourlyJson);
    if (current["temperature"].Type() != Json::Kind::Number) return false;
    report.temperature = current["temperature"].Number();
    report.code = Weather::CodeFromIcon(int(current["iconCode"].Number()));
    report.day = current["dayOrNight"].String() != L"N";
    report.summary = current["wxPhraseLong"].String();
    const auto& times = hourly["validTimeLocal"].Items();
    const auto& chances = hourly["precipChance"].Items();
    long long nowMinutes = Minutes(now);
    int seen = 0;
    for (size_t i = 0; i < times.size() && i < chances.size() && seen < 6; ++i) {
        long long at = Minutes(times[i].String());
        if (chances[i].Type() != Json::Kind::Number || at < 0 || at + 60 <= nowMinutes) continue;
        report.rainKnown=true;
        report.rainPercent = std::max(report.rainPercent, int(chances[i].Number()));
        ++seen;
    }
    if (report.summary.empty()) report.summary = Weather::Describe(report.code);
    return true;
}

}  // namespace

Weather& Weather::Instance() {
    static Weather weather;
    return weather;
}

bool Weather::Configured() const {
    Settings settings = ReadSettings();
    return settings.autoLocation || !settings.place.empty();
}

std::wstring Weather::PlaceName() const {
    Settings settings = ReadSettings();
    if (!settings.autoLocation) return settings.place;
    std::lock_guard<std::mutex> guard(lock);
    return locatedName.empty() ? L"현재 위치" : locatedName;
}

bool Weather::Current(WeatherReport& report) const {
    std::lock_guard<std::mutex> guard(lock);
    if (hasReport) report = current;
    return hasReport;
}

std::wstring Weather::Problem() const {
    std::lock_guard<std::mutex> guard(lock);
    return problem;
}

void Weather::Request(HWND notify, UINT message) {
    {
        std::lock_guard<std::mutex> guard(lock);
        ULONGLONG now = GetTickCount64();
        if (busy || (nextAt && now < nextAt)) return;
        if (!Configured()) return;
        busy = true;
        nextAt = now + 30 * 60 * 1000ULL;
    }
    std::thread([this, notify, message] { Fetch(notify, message); }).detach();
}

void Weather::Fetch(HWND notify, UINT message) {
    RoInitialize(RO_INIT_MULTITHREADED);
    Settings settings = ReadSettings();
    double latitude = settings.latitude, longitude = settings.longitude;
    bool ok = true;
    if (settings.autoLocation && !Locate(latitude, longitude)) {
        std::lock_guard<std::mutex> guard(lock);
        nextAt = GetTickCount64() + 5 * 60 * 1000ULL;
        ok = false;
    }
    // the located coordinates named once per place (BigDataCloud's free client lookup, rounded coordinates
    // only); the widget shows that name instead of "현재 위치".
    if (ok && settings.autoLocation) {
        bool moved;
        {
            std::lock_guard<std::mutex> guard(lock);
            moved = std::abs(latitude - namedLatitude) > .005 || std::abs(longitude - namedLongitude) > .005 || locatedName.empty();
        }
        if (moved) {
            std::string body = Download(L"api.bigdatacloud.net", L"/data/reverse-geocode-client?latitude=" + Number(latitude, 2) +
                                                                       L"&longitude=" + Number(longitude, 2) + L"&localityLanguage=ko");
            Json place = Json::Parse(body);
            std::wstring locality = place["locality"].String(), city = place["city"].String(), region = place["principalSubdivision"].String();
            std::wstring name = !locality.empty() && !city.empty() && locality != city ? locality + L", " + city
                              : !city.empty() ? city : !locality.empty() ? locality : region;
            if (!name.empty()) {
                std::lock_guard<std::mutex> guard(lock);
                locatedName = name;
                namedLatitude = latitude;
                namedLongitude = longitude;
            }
        }
    }
    if (ok) {
        SetProblem(L"");
        SYSTEMTIME now;
        GetLocalTime(&now);
        WeatherReport report;
        bool got = false;
        if (!settings.key.empty()) {
            std::wstring query = L"?geocode=" + Number(latitude, 2) + L"," + Number(longitude, 2) + L"&format=json&units=m&language=ko-KR&apiKey=" + Escape(settings.key);
            std::string currentJson = Download(L"api.weather.com", L"/v3/wx/observations/current" + query);
            std::string hourlyJson = currentJson.empty() ? std::string() : Download(L"api.weather.com", L"/v3/wx/forecast/hourly/2day" + query);
            // Only that it failed is logged: the request holds the key.
            got = !hourlyJson.empty() && ParseWeatherChannel(currentJson, hourlyJson, now, report);
            if (!got) Log("weather", "weather channel failed");
        }
        if (!got) {
            std::wstring path = L"/v1/forecast?latitude=" + Number(latitude, 3) + L"&longitude=" + Number(longitude, 3) +
                                L"&current=temperature_2m,weather_code,is_day&hourly=precipitation_probability&daily=temperature_2m_min,temperature_2m_max,precipitation_probability_max,weather_code&forecast_days=7&timezone=auto";
            got = Parse(Download(L"api.open-meteo.com", path), now, report);
        }
        std::lock_guard<std::mutex> guard(lock);
        if (got) {
            current = report;
            hasReport = true;
        } else {
            nextAt = GetTickCount64() + 10 * 60 * 1000ULL;
            Log("weather", "no report");
        }
    }
    {
        std::lock_guard<std::mutex> guard(lock);
        busy = false;
    }
    if (notify) PostMessageW(notify, message, 0, 0);
    RoUninitialize();
}

std::wstring Weather::Describe(int code) {
    if (code == 0) return L"맑음";
    if (code <= 2) return L"대체로 맑음";
    if (code == 3) return L"흐림";
    if (code == 45 || code == 48) return L"안개";
    if (code >= 51 && code <= 57) return L"이슬비";
    if (code >= 61 && code <= 67) return L"비";
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) return L"눈";
    if (code >= 80 && code <= 82) return L"소나기";
    if (code >= 95) return L"뇌우";
    return L"날씨 정보";
}

int Weather::CodeFromIcon(int icon) {
    if (icon <= 4 || icon == 37 || icon == 38 || icon == 47) return 95;
    if ((icon >= 13 && icon <= 16) || (icon >= 41 && icon <= 43) || icon == 46) return 71;
    if ((icon >= 5 && icon <= 12) || (icon >= 17 && icon <= 18) || icon == 35 || icon == 39 || icon == 40 || icon == 45) return 61;
    if (icon >= 19 && icon <= 22) return 45;
    if (icon >= 23 && icon <= 28) return 3;
    if (icon == 29 || icon == 30) return 2;
    return 0;
}

bool Weather::Parse(const std::string& json, const SYSTEMTIME& now, WeatherReport& report) {
    Json root = Json::Parse(json);
    const Json& present = root["current"];
    if (present["temperature_2m"].Type() != Json::Kind::Number) return false;
    report.temperature = present["temperature_2m"].Number();
    report.code = int(present["weather_code"].Number());
    report.day = present["is_day"].Number() != 0;
    const auto& times = root["hourly"]["time"].Items();
    const auto& chances = root["hourly"]["precipitation_probability"].Items();
    long long nowMinutes = Minutes(now), rainAt = -1;
    int next = 0, seen = 0;
    std::wstring rainText;
    for (size_t i = 0; i < times.size() && i < chances.size() && seen < 12; ++i) {
        std::wstring text = times[i].String();
        long long at = Minutes(text);
        if (chances[i].Type() != Json::Kind::Number || at < 0 || at + 60 <= nowMinutes) continue;
        int chance = int(chances[i].Number());
        if (seen < 6) next = std::max(next, chance);
        if (chance >= 50 && rainAt < 0) {
            rainAt = at;
            int hour = 0, minute = 0;
            swscanf(text.c_str() + std::min<size_t>(text.size(), 11), L"%d:%d", &hour, &minute);
            wchar_t clock[32];
            swprintf(clock, 32, L"%ls %d:%02d", loc::T(hour < 12 ? L"오전" : L"오후").c_str(), hour % 12 == 0 ? 12 : hour % 12, minute);
            rainText = clock;
        }
        ++seen;
    }
    report.rainKnown = seen > 0;
    report.rainPercent = next;
    report.days.clear();
    const auto& daily = root["daily"];
    const auto& dates = daily["time"].Items(); const auto& lows=daily["temperature_2m_min"].Items();
    const auto& highs=daily["temperature_2m_max"].Items(); const auto& rain=daily["precipitation_probability_max"].Items();
    const auto& codes=daily["weather_code"].Items();
    for(size_t i=0;i<std::min({dates.size(),lows.size(),highs.size(),size_t(7)});++i){
        if(lows[i].Type()!=Json::Kind::Number || highs[i].Type()!=Json::Kind::Number || lows[i].Number()>highs[i].Number())continue;
        int y=0,m=0,d=0; ForecastDay row; FILETIME ft{};
        if(swscanf(dates[i].String().c_str(),L"%d-%d-%d",&y,&m,&d)!=3)continue;
        row.date.wYear=WORD(y);row.date.wMonth=WORD(m);row.date.wDay=WORD(d);
        if(!SystemTimeToFileTime(&row.date,&ft)||!FileTimeToSystemTime(&ft,&row.date))continue;
        row.low=lows[i].Number();row.high=highs[i].Number();
        if(i<rain.size() && rain[i].Type()==Json::Kind::Number && rain[i].Number()>=0 && rain[i].Number()<=100)row.rain=int(rain[i].Number());
        if(i<codes.size() && codes[i].Type()==Json::Kind::Number && codes[i].Number()>=0 && codes[i].Number()<=99)row.code=int(codes[i].Number());
        report.days.push_back(row);
    }
    report.summary = rainAt >= 0 && !Wet(report.code) ? rainText + L" 이후에 비가 내릴 가능성이 있습니다" : Describe(report.code);
    return true;
}

}  // namespace otb

namespace otb {

bool Weather::FindPlace(const std::wstring& name, std::wstring& found, double& latitude, double& longitude) {
    std::string body = Download(L"geocoding-api.open-meteo.com", L"/v1/search?count=1&language=ko&name=" + Escape(name));
    Json json = Json::Parse(body);
    const auto& results = json["results"].Items();
    if (results.empty()) return false;
    const Json& first = results.front();
    found = first["name"].String();
    latitude = first["latitude"].Number(1000);
    longitude = first["longitude"].Number(1000);
    return !found.empty() && latitude <= 90 && longitude <= 360;
}

void Weather::Reset() {
    std::lock_guard<std::mutex> guard(lock);
    hasReport = false;
    problem.clear();
    nextAt = 0;
}

}  // namespace otb
