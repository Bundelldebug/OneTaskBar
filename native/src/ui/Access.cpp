#include "ui/Access.h"

#include <map>

#include "core/RustFeatures.h"
#include "ui/Loc.h"

namespace otb::access {
namespace {

struct Offered {
    std::function<std::vector<Part>()> read;
    std::function<void(int)> press;
    // A reader asks for every part and every word on its own: the parts are read once for a moment.
    std::vector<Part> parts;
    ULONGLONG at = 0;
};
constexpr ULONGLONG kMoment = 150;
std::map<HWND, Offered> offered;
bool asked = false;
Naming* naming = nullptr;

UINT PressMessage() {
    static const UINT message = RegisterWindowMessageW(L"OneTaskBar.Access.Press");
    return message;
}

void Read(HWND window, void* into, OtbAccessAdd add) {
    const auto found = offered.find(window);
    if (found == offered.end() || !found->second.read) return;
    auto& kept = found->second;
    const ULONGLONG now = GetTickCount64();
    if (!kept.at || now - kept.at > kMoment) {
        kept.parts = kept.read();
        kept.at = GetTickCount64();
    }
    for (const Part& part : kept.parts) add(into, part.id, part.kind, part.state, &part.at, part.name.data(), part.name.size());
}

bool Press(HWND window, int32_t id) { return offered.count(window) && PostMessageW(window, PressMessage(), WPARAM(id), 0); }

}  // namespace

void Offer(HWND window, std::function<std::vector<Part>()> read, std::function<void(int)> press) {
    static const bool ready = [] { return otb_access_set(&Read, &Press), true; }();
    if (ready && window) offered[window] = {std::move(read), std::move(press), {}, 0};
}

void Withdraw(HWND window) {
    if (offered.erase(window) && asked) otb_access_end(window);
}

bool Message(HWND window, UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (message != WM_GETOBJECT && message != PressMessage()) return false;
    const auto found = offered.find(window);
    if (found == offered.end()) return false;
    if (message == WM_GETOBJECT) {
        if (static_cast<long>(static_cast<DWORD>(l)) != -25 /* UiaRootObjectId */) return false;
        asked = true;
        result = otb_access_answer(window, w, l);
        return result != 0;
    }
    result = 0;
    found->second.at = 0;
    const auto press = found->second.press;  // the press may close the window
    if (press) press(int(w));
    return true;
}

void Tell(HWND window, int id) {
    const auto found = offered.find(window);
    if (!asked || found == offered.end()) return;
    found->second.at = 0;
    otb_access_tell(window, id);
}

bool Asked() { return asked; }
void Ask() { asked = true; }

Naming::Naming() : outer(naming) { naming = this; }
Naming::~Naming() { naming = outer; }

std::wstring Naming::Name() const { return !words.empty() ? words : MarkName(mark); }

void Said(const std::wstring& text) {
    if (!naming || text.empty()) return;
    if (!naming->words.empty()) naming->words += L", ";
    naming->words += text;
}

void Marked(const std::string& mark) {
    if (naming && naming->mark.empty()) naming->mark = mark;
}

std::wstring MarkName(const std::string& mark) {
    static const std::map<std::string, const wchar_t*> names = {
        {"back", L"뒤로"}, {"close", L"닫기"}, {"home", L"One TaskBar 설정"}, {"settings", L"설정"}, {"power", L"전원"}, {"edit", L"편집"}, {"search", L"검색"},
        {"dock-search", L"검색"}, {"more", L"더 보기"}, {"play", L"재생"}, {"pause", L"일시정지"}, {"next", L"다음"}, {"previous", L"이전"}, {"shuffle", L"임의 재생"},
        {"repeat", L"반복"}, {"folder", L"탐색기에서 열기"}, {"lock", L"잠금"}, {"user", L"사용자"}, {"apps", L"모든 앱"}, {"refresh", L"새로 고침"}, {"down", L"아래로"}, {"up", L"위로"},
        {"clipboard", L"클립보드"}, {"volume", L"음량"}, {"mute", L"음소거"}, {"brightness", L"밝기"}, {"battery", L"배터리"}, {"bluetooth", L"블루투스"}, {"wifi", L"Wi-Fi"},
        {"samsung", L"삼성 설정"}, {"notification", L"알림"}, {"dnd", L"방해 금지"}, {"calendar", L"달력"}, {"delete", L"삭제"}, {"add", L"추가"}, {"check", L"완료"},
    };
    const auto found = names.find(mark);
    return found == names.end() ? std::wstring() : loc::T(found->second);
}

}  // namespace otb::access
