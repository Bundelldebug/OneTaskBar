#include "settings/SettingsChecks.h"
#include "shell/DataStore.h"
#include "system/SoundFile.h"
#include "system/Weather.h"
#include "core/Log.h"

#include <mmsystem.h>
#include <filesystem>
#include <fstream>
#include <vector>

namespace otb::settings {
static bool CheckNotificationService(Json& original, const std::wstring& file, bool& sounds, Json& cases, auto& record) {
    for (const char* key : {"Notification", "Charge"}) {
        std::string enabled = std::string(key) + "SoundEnabled", path = std::string(key) + "SoundFile";
        std::wstring alias = L"otb" + Widen(path);
        Json fixture = original;
        fixture.Set(enabled, Json::Of(false));
        fixture.Set(path, Json::Of(file));
        bool disabled = data::Save(L"settings.json", fixture);
        sound::PlayChosen(enabled.c_str(), path.c_str());
        disabled = mciGetDeviceIDW(alias.c_str()) == 0 && disabled;
        fixture.Set(enabled, Json::Of(true));
        bool enabledSaved = data::Save(L"settings.json", fixture);
        sound::PlayChosen(enabled.c_str(), path.c_str());
        bool played = enabledSaved && mciGetDeviceIDW(alias.c_str()) != 0;
        mciSendStringW((L"close " + alias).c_str(), nullptr, 0, nullptr);
        sounds = disabled && played && sounds;
        record((Widen(path) + L": disabled stays silent; enabled opens a real silent WAV").c_str(), disabled && played);
    }
    bool missing = !sound::Play(file + L".not-present", L"otbFixtureMissing");
    record(L"Missing preview sound is rejected", missing);
    DeleteFileW(file.c_str());
    bool restored = data::Save(L"settings.json", original);
    std::wstring place;
    double latitude = 0, longitude = 0;
    // A fixed public query, never the owner's location or API key.
    // The provider matches two-character names exactly; its indexed Korean name is 서울특별시.
    bool location = Weather::FindPlace(L"서울특별시", place, latitude, longitude) && latitude > 37 && latitude < 38 && longitude > 126 && longitude < 128;
    record(L"Unicode place input resolves Seoul through the actual geocoder", location);
    Json report = Json::Object();
    report.Set("cases", std::move(cases));
    report.Set("settingsRestored", Json::Of(restored));
    report.Set("soundFixture", Json::Of(std::wstring(L"0.1 s of silence; no volume or output device change")));
    bool passed = sounds && missing && restored && location;
    report.Set("passed", Json::Of(passed));
    std::ofstream(std::filesystem::path(DataFolder()) / L"services.json", std::ios::binary) << report.Serialize();
    return passed;
}

bool CheckServices() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return false;
    Json original;
    if (!data::Load(L"settings.json", original))
        return false;
    const std::wstring file = DataFolder() + L"\\소리-검사.wav";
    const unsigned samples = 2205, bytes = samples * 2;
    std::vector<BYTE> wave(44 + bytes, 0);
    auto text = [&](size_t at, const char* value) {
        for (int i = 0; i < 4; ++i)
            wave[at + i] = BYTE(value[i]);
    };
    auto number = [&](size_t at, unsigned value, int count) {
        for (int i = 0; i < count; ++i)
            wave[at + i] = BYTE(value >> (i * 8));
    };
    text(0, "RIFF"); number(4, 36 + bytes, 4); text(8, "WAVE"); text(12, "fmt "); number(16, 16, 4);
    number(20, 1, 2); number(22, 1, 2); number(24, 22050, 4); number(28, 44100, 4); number(32, 2, 2); number(34, 16, 2);
    text(36, "data"); number(40, bytes, 4);
    {
        std::ofstream output(std::filesystem::path(file), std::ios::binary);
        output.write(reinterpret_cast<const char*>(wave.data()), wave.size());
    }
    bool sounds = true;
    Json cases = Json::Array();
    auto record = [&](const wchar_t* title, bool passed) {
        Json test = Json::Object();
        test.Set("name", Json::Of(std::wstring(title)));
        test.Set("passed", Json::Of(passed));
        cases.Push(std::move(test));
    };
    return CheckNotificationService(original, file, sounds, cases, record);
}
}
