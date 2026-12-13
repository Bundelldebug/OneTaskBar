#include "system/OutputDevices.h"
#include "system/BudsModel.h"
#include "core/ThreadLocal.h"
#include <array>
#include <cwctype>
#include <initializer_list>

namespace otb {
static void AppendGenericOutputs(auto& profiles) {
    profiles.insert(profiles.end(), {
        {"unknown", L"Audio output", OutputType::Unknown, nullptr, L""},
        {"earphones", L"Earphones", OutputType::Earphones, "output-earphones", L""},
        {"headphones", L"Headphones", OutputType::Headphones, "output-headphones", L""},
        {"speakers", L"Speakers", OutputType::Speakers, "output-speakers", L""},
        {"built-in", L"Built-in speakers", OutputType::Speakers, nullptr, L""},
        {"dac", L"DAC", OutputType::Dac, "output-dac", L""},
        {"display", L"Display audio", OutputType::Display, "computer", L""},
        {"buds", L"Galaxy Buds", OutputType::Buds, "earbuds", L""},
        {"pebble", L"Creative Pebble", OutputType::Speakers, "output-pebble", L"https://asia.creative.com/p/speakers/creative-pebble"},
    });
}

static void AppendSpeakerModels(auto& profiles) {
    profiles.insert(profiles.end(), {
        {"pebble-v2", L"Creative Pebble V2", OutputType::Speakers, "output-pebble", L"https://asia.creative.com/p/speakers/creative-pebble-v2"},
        {"pebble-v3", L"Creative Pebble V3", OutputType::Speakers, "output-pebble", L"https://asia.creative.com/p/speakers/creative-pebble-v3"},
        {"pebble-plus", L"Creative Pebble Plus", OutputType::Speakers, "output-pebble-plus", L"https://asia.creative.com/p/speakers/creative-pebble-plus"},
        {"pebble-se", L"Creative Pebble SE", OutputType::Speakers, "output-pebble-rgb", L"https://asia.creative.com/p/speakers/creative-pebble-se"},
        {"pebble-pro", L"Creative Pebble Pro", OutputType::Speakers, "output-pebble-rgb", L"https://asia.creative.com/p/speakers/creative-pebble-pro"},
        {"pebble-x", L"Creative Pebble X", OutputType::Speakers, "output-pebble-x", L"https://asia.creative.com/p/speakers/creative-pebble-x"},
        {"pebble-x-plus", L"Creative Pebble X Plus", OutputType::Speakers, "output-pebble-x-plus", L"https://asia.creative.com/p/speakers/creative-pebble-x-plus"},
        {"pebble-nova", L"Creative Pebble Nova", OutputType::Speakers, "output-pebble-nova", L"https://asia.creative.com/p/speakers/creative-pebble-nova"},
        {"edifier", L"Edifier", OutputType::Speakers, "output-bookshelf", L""},
        {"edifier-r1280dbs", L"Edifier R1280DBs", OutputType::Speakers, "output-bookshelf", L"https://us.edifier.com/products/r1280dbs"},
        {"edifier-r1280db", L"Edifier R1280DB", OutputType::Speakers, "output-bookshelf", L"https://us.edifier.com/products/r1280db"},
        {"edifier-r1280t", L"Edifier R1280T", OutputType::Speakers, "output-bookshelf", L"https://us.edifier.com/products/r1280t"},
        {"edifier-r1700bt", L"Edifier R1700BT", OutputType::Speakers, "output-bookshelf-sloped", L"https://us.edifier.com/products/r1700bt"},
        {"edifier-r1700bts", L"Edifier R1700BTs", OutputType::Speakers, "output-bookshelf-sloped", L"https://us.edifier.com/products/r1700bts"},
        {"edifier-r1850db", L"Edifier R1850DB", OutputType::Speakers, "output-bookshelf-sloped", L"https://us.edifier.com/products/r1850db-bookshelf-speakers-bookshelf-speakers-with-subwoofer-out"},
        {"edifier-r2000db", L"Edifier R2000DB", OutputType::Speakers, "output-bookshelf-sloped", L"https://us.edifier.com/products/r2000db"},
        {"edifier-mr3", L"Edifier MR3", OutputType::Speakers, "output-monitor-speakers", L"https://us.edifier.com/products/mr3"},
        {"edifier-mr4", L"Edifier MR4", OutputType::Speakers, "output-monitor-speakers", L"https://us.edifier.com/products/mr4"},
        {"edifier-mr5", L"Edifier MR5", OutputType::Speakers, "output-monitor-speakers", L"https://us.edifier.com/products/mr5"},
        {"edifier-m60", L"Edifier M60", OutputType::Speakers, "output-m60", L"https://us.edifier.com/products/m60"},
        {"edifier-g2000", L"Edifier G2000", OutputType::Speakers, "output-g2000", L"https://us.edifier.com/products/g2000"},
    });
}

static void AppendHeadsetModels(auto& profiles) {
    profiles.insert(profiles.end(), {
        {"airpods", L"AirPods", OutputType::Earphones, "output-airpods", L""},
        {"airpods-2", L"AirPods (2nd generation)", OutputType::Earphones, "output-airpods", L"https://support.apple.com/en-us/111856"},
        {"airpods-3", L"AirPods (3rd generation)", OutputType::Earphones, "output-airpods-short", L"https://support.apple.com/en-us/111863"},
        {"airpods-4", L"AirPods 4", OutputType::Earphones, "output-airpods-short", L"https://www.apple.com/airpods-4/"},
        {"airpods-4-anc", L"AirPods 4 with Active Noise Cancellation", OutputType::Earphones, "output-airpods-short", L"https://www.apple.com/airpods-4/"},
        {"airpods-5", L"AirPods 5", OutputType::Earphones, "output-airpods-short", L"https://www.apple.com/airpods-5/"},
        {"airpods-5-wireless", L"AirPods 5 with Wireless Charging Case", OutputType::Earphones, "output-airpods-short", L"https://www.apple.com/airpods-5/"},
        {"airpods-pro", L"AirPods Pro", OutputType::Earphones, "output-airpods-pro", L"https://support.apple.com/en-us/111861"},
        {"airpods-pro-2", L"AirPods Pro 2", OutputType::Earphones, "output-airpods-pro", L"https://support.apple.com/en-us/111851"},
        {"airpods-pro-3", L"AirPods Pro 3", OutputType::Earphones, "output-airpods-pro", L"https://www.apple.com/airpods-pro/"},
        {"airpods-max", L"AirPods Max", OutputType::Headphones, "output-airpods-max", L"https://support.apple.com/en-us/111858"},
        {"airpods-max-2", L"AirPods Max 2", OutputType::Headphones, "output-airpods-max", L"https://www.apple.com/airpods-max/"},
        {"fiio-k11", L"FiiO K11", OutputType::Dac, "output-fiio-k11", L"https://www.fiio.com/k11"},
        {"fiio-k7", L"FiiO K7", OutputType::Dac, "output-dac", L"https://www.fiio.com/k7"},
        {"ifi-zen-dac", L"iFi ZEN DAC", OutputType::Dac, "output-zen-dac", L"https://ifi-audio.com/products/zen-dac/"},
        {"topping-dx3-pro", L"Topping DX3 Pro+", OutputType::Dac, "output-dac", L"https://www.toppingaudio.com/product-item/dx3-pro"},
    });
}

const std::vector<OutputProfile>& OutputProfiles() {
    static const auto profiles = [] {
        std::vector<OutputProfile> entries;
        entries.reserve(46);
        AppendGenericOutputs(entries);
        AppendSpeakerModels(entries);
        AppendHeadsetModels(entries);
        return entries;
    }();
    return profiles;
}

const OutputProfile& OutputProfileById(const std::string& id) {
    for (const auto& profile : OutputProfiles())
        if (id == profile.id)
            return profile;
    return OutputProfiles().front();
}

namespace {
std::wstring Fold(const std::wstring& text) {
    std::wstring result;
    result.reserve(text.size());
    for (wchar_t c : text)
        if (iswalnum(c))
            result += wchar_t(towlower(c));
    for (const auto& pair : {std::pair{L"에어팟", L"airpods"}, {L"페블", L"pebble"}, {L"에디파이어", L"edifier"}, {L"프로", L"pro"}, {L"맥스", L"max"}}) {
        size_t at = result.find(pair.first);
        if (at != std::wstring::npos)
            result.replace(at, wcslen(pair.first), pair.second);
    }
    return result;
}
bool Has(const std::wstring& text, std::initializer_list<const wchar_t*> words) {
    for (const auto* word : words)
        if (text.find(word) != std::wstring::npos)
            return true;
    return false;
}
static const char * MatchAudioBrand(const std::wstring& name, std::wstring& folded) {
    if (Has(folded, {L"fiio"}) && Has(folded, {L"k11"}))
        return "fiio-k11";
    if (Has(folded, {L"fiio"}) && Has(folded, {L"k7"}))
        return "fiio-k7";
    if (Has(folded, {L"zendac"}))
        return "ifi-zen-dac";
    if (Has(folded, {L"topping"}) && Has(folded, {L"dx3pro"}))
        return "topping-dx3-pro";
    if (Has(folded, {L"dac", L"digitaltoanalog", L"디지털아날로그"}))
        return "dac";
    if (Has(folded, {L"pixelbuds", L"jabra", L"neobuds"}))
        return "earphones";
    if (IsBudsName(name))
        return "buds";
    if (Has(folded, {L"headphone", L"headset", L"wh1000", L"whch", L"quietcomfort", L"bose700", L"momentum4", L"beats", L"overear", L"헤드폰", L"헤드셋"}))
        return "headphones";
    if (Has(folded, {L"earphone", L"earbud", L"earpods", L"pixelbuds", L"wf1000", L"jabraelite", L"이어폰", L"이어버드"}))
        return "earphones";
    if (Has(folded, {L"hdmi", L"displayport", L"monitor", L"nvidia", L"amdhigh", L"displayaudio", L"모니터", L"디스플레이"}))
        return "display";
    if (Has(folded, {L"speaker", L"스피커"}))
        return Has(folded, {L"usb", L"bluetooth", L"external", L"외장", L"블루투스"}) ? "speakers" : "built-in";
    return "unknown";
}

static void MatchEdifierModel(std::wstring& folded, auto& best, size_t& longest) {
    for (const auto& profile : OutputProfiles()) {
        std::string id = profile.id;
        if (id.rfind("edifier-", 0) != 0)
            continue;
        std::wstring model(id.begin() + 8, id.end());
        size_t at = folded.find(model);
        if (at == std::wstring::npos)
            continue;
        std::wstring suffix = folded.substr(at + model.size());
        bool boundary = suffix.empty();
        for (const auto* ending : {L"stereo", L"handsfree", L"audio", L"speaker", L"오디오", L"스피커"})
            boundary = boundary || suffix.rfind(ending, 0) == 0;
        if (boundary && model.size() > longest) {
            best = &profile;
            longest = model.size();
        }
    }
}

static const char * MatchSpeakerProfile(const std::wstring& name, std::wstring& folded) {
    if (Has(folded, {L"pebble"})) {
        if (Has(folded, {L"nova"}))
            return "pebble-nova";
        if (Has(folded, {L"xplus"}))
            return "pebble-x-plus";
        if (Has(folded, {L"pebblex"}))
            return "pebble-x";
        if (Has(folded, {L"pro"}))
            return "pebble-pro";
        if (Has(folded, {L"v3"}))
            return "pebble-v3";
        if (Has(folded, {L"v2"}))
            return "pebble-v2";
        if (Has(folded, {L"plus"}))
            return "pebble-plus";
        if (Has(folded, {L"pebblese"}))
            return "pebble-se";
        return "pebble";
    }
    if (Has(folded, {L"edifier"})) {
        if (Has(folded, {L"neobuds", L"earbud", L"earphone"}))
            return "earphones";
        if (Has(folded, {L"wh950", L"w820", L"headphone", L"headset"}))
            return "headphones";
        const OutputProfile* best = nullptr;
        size_t longest = 0;
        MatchEdifierModel(folded, best, longest);
        return best ? best->id : "edifier";
    }
    return MatchAudioBrand(name, folded);
}

const char* Identify(const std::wstring& name) {
    std::wstring folded = Fold(name);
    if (Has(folded, {L"airpods"})) {
        if (Has(folded, {L"max2", L"a3454"}))
            return "airpods-max-2";
        if (Has(folded, {L"max", L"a3184", L"a2096"}))
            return "airpods-max";
        if (Has(folded, {L"pro3", L"a3063", L"a3064", L"a3065"}))
            return "airpods-pro-3";
        if (Has(folded, {L"pro2", L"a3047", L"a3048", L"a3049", L"a2931", L"a2699", L"a2698"}))
            return "airpods-pro-2";
        if (Has(folded, {L"pro"}))
            return "airpods-pro";
        if (Has(folded, {L"airpods5", L"a3531", L"a3532", L"a3533", L"a3439", L"a3440", L"a3441"}))
            return Has(folded, {L"wireless", L"무선충전", L"a3439", L"a3440", L"a3441"}) ? "airpods-5-wireless" : "airpods-5";
        if (Has(folded, {L"airpods4", L"a3056", L"a3055", L"a3057", L"a3053", L"a3050", L"a3054"}))
            return Has(folded, {L"anc", L"noisecancellation", L"노이즈캔슬링", L"a3056", L"a3055", L"a3057"}) ? "airpods-4-anc" : "airpods-4";
        if (Has(folded, {L"airpods3", L"3rdgeneration", L"a2565", L"a2564"}))
            return "airpods-3";
        if (Has(folded, {L"airpods2", L"2ndgeneration", L"a2032", L"a2031"}))
            return "airpods-2";
        return "airpods";
    }
    return MatchSpeakerProfile(name, folded);
}
}

const OutputProfile& OutputProfileFor(const std::wstring& name) {
    struct Entry { std::wstring name; const OutputProfile* profile = nullptr; };
    struct Cache {
        std::array<Entry, 16> entries;
        size_t next = 0;
    };
    static ThreadLocal<Cache> caches;
    auto& cache = caches.Get();
    for (const auto& entry : cache.entries)
        if (entry.profile && entry.name == name)
            return *entry.profile;
    Entry& entry = cache.entries[cache.next++ % cache.entries.size()];
    entry.name = name;
    entry.profile = &OutputProfileById(Identify(name));
    return *entry.profile;
}
}
