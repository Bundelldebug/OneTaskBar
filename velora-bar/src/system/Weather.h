#pragma once
#include <windows.h>

#include <string>
#include <vector>

namespace otb {

// C# WeatherService, for the weather widget. Optional: nothing is sent until the C# settings hold a place
// (WeatherPlace with its coordinates) or WeatherAutoLocation (Windows' location service, subject to the user's privacy
// setting, held only for the request). Requests carry only those rounded coordinates, run only while a weather widget
// is shown (Request), and are spaced at least 30 minutes apart (10 after a failure, 5 when no position was found).
// Open-Meteo supplies the built-in forecast without an account or API key.
// The work runs on its own thread; `notify` gets `message` when a new report or problem is there.
struct ForecastDay { SYSTEMTIME date{}; double low=0, high=0; int rain=-1, code=-1; };
struct WeatherReport {
    std::vector<ForecastDay> days;
    bool rainKnown=false;
    double temperature = 0;
    int code = 0, rainPercent = 0;
    bool day = true;
    std::wstring summary;
};

class Weather {
public:
    static Weather& Instance();
    // Asks for a report when one is due; `notify`/`message` are posted when it arrives.
    void Request(HWND notify, UINT message);
    // The current report (valid false before the first), the problem text, the place name; all copies.
    bool Current(WeatherReport& report) const;
    std::wstring Problem() const;
    std::wstring PlaceName() const;
    bool Configured() const;
    // WeatherService.SetPlace: Open-Meteo's place search (blocking; call on a worker). The name found and where it is.
    static bool FindPlace(const std::wstring& name, std::wstring& found, double& latitude, double& longitude);
    // Forgets the report, so the next Request asks again.
    void Reset();

    static std::wstring Describe(int code);
    // Parses Open-Meteo's answer (current + hourly precipitation chances) as C# WeatherService.Parse; `now` local.
    static bool Parse(const std::string& json, const SYSTEMTIME& now, WeatherReport& report);

private:
    Weather() = default;
    void Fetch(HWND notify, UINT message);

    static void ParseForecastTime(auto& rainAt, std::wstring& rainText, std::wstring& text, auto& at);
    static void ReadWeatherRow(auto& report, auto& dates, auto& lows, auto& highs, auto& rain, auto& codes);
};

}  // namespace otb
