#include "system/GoogleTasks.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <dpapi.h>
#include <shellapi.h>
#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "core/Background.h"
#include "core/Json.h"
#include "core/Log.h"
#include "shell/DataStore.h"
#include "system/ReminderSync.h"
#include "ui/Loc.h"

namespace otb::google_tasks {
namespace {

constexpr wchar_t kTokenFile[] = L"google-tasks-token.dat";

std::mutex syncGate;
std::atomic<bool> syncing{false};
std::wstring lastStatus;

struct Tokens {
    std::string access;
    std::string refresh;
    long long expiresAt = 0;  // unix seconds
};

std::string Base64Url(const unsigned char* data, size_t len) {
    static constexpr char kTab[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve((len + 2) / 3 * 4);
    for (size_t i = 0; i < len; i += 3) {
        unsigned v = unsigned(data[i]) << 16;
        if (i + 1 < len) v |= unsigned(data[i + 1]) << 8;
        if (i + 2 < len) v |= unsigned(data[i + 2]);
        out.push_back(kTab[(v >> 18) & 63]);
        out.push_back(kTab[(v >> 12) & 63]);
        if (i + 1 < len) out.push_back(kTab[(v >> 6) & 63]);
        if (i + 2 < len) out.push_back(kTab[v & 63]);
    }
    return out;
}

std::string UrlEncode(const std::string& raw) {
    std::string out;
    char hex[4];
    for (unsigned char c : raw) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(char(c));
        } else {
            snprintf(hex, sizeof(hex), "%%%02X", c);
            out += hex;
        }
    }
    return out;
}

std::string UrlDecode(const std::string& raw) {
    std::string out;
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '%' && i + 2 < raw.size()) {
            char hex[3] = {raw[i + 1], raw[i + 2], 0};
            out.push_back(char(strtol(hex, nullptr, 16)));
            i += 2;
        } else if (raw[i] == '+') {
            out.push_back(' ');
        } else {
            out.push_back(raw[i]);
        }
    }
    return out;
}

std::string Sha256Base64Url(const std::string& input) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    unsigned char digest[32]{};
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0) {
        if (BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0) {
            BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(input.data())), ULONG(input.size()), 0);
            BCryptFinishHash(hash, digest, sizeof(digest), 0);
            BCryptDestroyHash(hash);
        }
        BCryptCloseAlgorithmProvider(alg, 0);
    }
    return Base64Url(digest, sizeof(digest));
}

std::wstring TokenPath() { return DataFolder() + L"\\" + kTokenFile; }

bool SaveTokens(const Tokens& t) {
    Json obj = Json::Object();
    obj.Set("access", Json::Of(Widen(t.access)));
    obj.Set("refresh", Json::Of(Widen(t.refresh)));
    obj.Set("expiresAt", Json::Of(double(t.expiresAt)));
    std::string plain = obj.Serialize();
    DATA_BLOB in{DWORD(plain.size()), reinterpret_cast<BYTE*>(plain.data())};
    DATA_BLOB out{};
    if (!CryptProtectData(&in, L"OneTaskBar.GoogleTasks", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return false;
    std::ofstream f(std::filesystem::path(TokenPath()), std::ios::binary | std::ios::trunc);
    bool ok = bool(f);
    if (ok) f.write(reinterpret_cast<const char*>(out.pbData), std::streamsize(out.cbData));
    LocalFree(out.pbData);
    return ok;
}

bool LoadTokens(Tokens& t) {
    std::ifstream f(std::filesystem::path(TokenPath()), std::ios::binary);
    if (!f) return false;
    std::string enc((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (enc.empty()) return false;
    DATA_BLOB in{DWORD(enc.size()), reinterpret_cast<BYTE*>(enc.data())};
    DATA_BLOB out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return false;
    std::string plain(reinterpret_cast<const char*>(out.pbData), out.cbData);
    LocalFree(out.pbData);
    Json obj = Json::Parse(plain);
    t.access = Narrow(obj["access"].String());
    t.refresh = Narrow(obj["refresh"].String());
    t.expiresAt = (long long)obj["expiresAt"].Number(0);
    return !t.refresh.empty() || !t.access.empty();
}

void ReadOAuthConfig(std::string& clientId, std::string& clientSecret) {
    Json s = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    clientId = Narrow(Trim(s["GoogleTasksClientId"].String()));
    clientSecret = Narrow(Trim(s["GoogleTasksClientSecret"].String()));
}

bool HttpRequest(const wchar_t* method, const wchar_t* host, const wchar_t* path,
                 const std::wstring& extraHeaders, const std::string& body,
                 DWORD& statusCode, std::string& response) {
    statusCode = 0;
    response.clear();
    HINTERNET session = WinHttpOpen(L"OneTaskBar-GoogleTasks/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return false;
    WinHttpSetTimeouts(session, 12000, 12000, 12000, 18000);
    HINTERNET conn = WinHttpConnect(session, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET req = conn ? WinHttpOpenRequest(conn, method, path, nullptr, WINHTTP_NO_REFERER,
                                              WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    bool ok = false;
    if (req) {
        const wchar_t* hdr = extraHeaders.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : extraHeaders.c_str();
        DWORD hdrLen = extraHeaders.empty() ? 0 : DWORD(extraHeaders.size());
        LPVOID data = body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data());
        DWORD dataLen = DWORD(body.size());
        if (WinHttpSendRequest(req, hdr, hdrLen, data, dataLen, dataLen, 0) && WinHttpReceiveResponse(req, nullptr)) {
            DWORD sz = sizeof(statusCode);
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &sz, WINHTTP_NO_HEADER_INDEX);
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(req, &avail) && avail > 0 && response.size() < 2 * 1024 * 1024) {
                std::string chunk(avail, '\0');
                DWORD read = 0;
                if (!WinHttpReadData(req, chunk.data(), avail, &read) || read == 0) break;
                response.append(chunk.data(), read);
            }
            ok = true;
        }
        WinHttpCloseHandle(req);
    }
    if (conn) WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session);
    return ok;
}

bool EnsureAccessToken(Tokens& t) {
    if (!LoadTokens(t)) return false;
    long long now = (long long)std::time(nullptr);
    if (!t.access.empty() && t.expiresAt > now + 60) return true;
    if (t.refresh.empty()) return false;
    std::string clientId, clientSecret;
    ReadOAuthConfig(clientId, clientSecret);
    if (clientId.empty()) return false;
    std::string form = "client_id=" + UrlEncode(clientId) +
                       "&refresh_token=" + UrlEncode(t.refresh) +
                       "&grant_type=refresh_token";
    if (!clientSecret.empty()) form += "&client_secret=" + UrlEncode(clientSecret);
    DWORD code = 0;
    std::string resp;
    if (!HttpRequest(L"POST", L"oauth2.googleapis.com", L"/token",
                     L"Content-Type: application/x-www-form-urlencoded\r\n", form, code, resp) || code != 200)
        return false;
    Json j = Json::Parse(resp);
    std::string nextAccess = Narrow(j["access_token"].String());
    if (nextAccess.empty()) return false;
    t.access = nextAccess;
    t.expiresAt = now + (long long)j["expires_in"].Number(3500);
    SaveTokens(t);
    return true;
}

// One request to the Tasks API with this token.
Send Signed(const Tokens& tokens) {
    return [header = L"Authorization: Bearer " + Widen(tokens.access) + L"\r\nContent-Type: application/json\r\n"](
               const wchar_t* method, const std::wstring& path, const std::string& body, DWORD& code, std::string& response) {
        return HttpRequest(method, L"tasks.googleapis.com", path.c_str(), header, body, code, response);
    };
}

void SendPendingSoon() {
    background::Run("GoogleTasks.SendPending", [] {
        Tokens tokens;
        if (EnsureAccessToken(tokens)) SendPending(Signed(tokens));
    });
}

std::wstring PerformSync() {
    Tokens tok;
    if (!EnsureAccessToken(tok)) {
        return loc::Copy(L"Google Tasks에 연결되어 있지 않습니다");
    }
    const SyncOutcome outcome = Synchronize(Signed(tok));
    if (outcome.done) return loc::Fill(L"Google Tasks 동기화 완료 ({}개)", {std::to_wstring(outcome.count)});
    if (outcome.code != 200) return loc::Fill(L"Google Tasks 동기화 실패 (HTTP {})", {std::to_wstring(outcome.code)});
    return outcome.damaged ? loc::Copy(L"Google이 보낸 목록이 온전하지 않아 아무것도 바꾸지 않았습니다")
                           : loc::Copy(L"할 일 파일을 읽거나 쓸 수 없어 아무것도 바꾸지 않았습니다");
}

// Simple native Win32 input dialog for adding a reminder title & optional YYYY-MM-DD due date.
struct PromptData {
    std::wstring title;
    std::wstring due;
    bool accepted = false;
    HWND editTitle = nullptr, editDue = nullptr;
};

static void CreatePromptControls(HWND hwnd, PromptData* d) {
    HFONT font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    auto mk = [&](const wchar_t* cls, const wchar_t* text, DWORD st, int x, int y, int w_, int h_, int id) {
        HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | st, x, y, w_, h_, hwnd,
                                 reinterpret_cast<HMENU>(INT_PTR(id)), nullptr, nullptr);
        SendMessageW(c, WM_SETFONT, WPARAM(font), TRUE);
        return c;
    };
    mk(L"STATIC", loc::T(L"할 일 내용").c_str(), 0, 16, 14, 300, 18, 100);
    d->editTitle = mk(L"EDIT", L"", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, 16, 36, 308, 26, 101);
    mk(L"STATIC", loc::T(L"마감일 (선택, 예: 2026-12-20)").c_str(), 0, 16, 72, 300, 18, 102);
    d->editDue = mk(L"EDIT", d->due.c_str(), WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, 16, 94, 160, 26, 103);
    mk(L"BUTTON", loc::T(L"추가").c_str(), WS_TABSTOP | BS_DEFPUSHBUTTON, 174, 134, 72, 28, IDOK);
    mk(L"BUTTON", loc::T(L"취소").c_str(), WS_TABSTOP, 252, 134, 72, 28, IDCANCEL);
    SetFocus(d->editTitle);
}

LRESULT CALLBACK PromptProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    auto* d = reinterpret_cast<PromptData*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(l);
        d = reinterpret_cast<PromptData*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(d));
        CreatePromptControls(hwnd, d);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(w) == IDOK && d) {
            wchar_t t[256]{}, due[64]{};
            GetWindowTextW(d->editTitle, t, ARRAYSIZE(t));
            GetWindowTextW(d->editDue, due, ARRAYSIZE(due));
            d->title = Trim(t);
            d->due = Trim(due);
            d->accepted = !d->title.empty();
            DestroyWindow(hwnd);
            return 0;
        }
        if (LOWORD(w) == IDCANCEL) {
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

}  // namespace

std::vector<Reminder> List() { return ReadLocal(); }

bool Add(const std::wstring& title, const std::wstring& dueIso) {
    std::wstring clean = Trim(title);
    if (clean.empty()) return false;
    const Reminder added{MakeId(), L"", clean, Trim(dueIso), false};
    if (!ChangeLocal([&added](std::vector<Reminder>& items) {
            items.insert(items.begin(), added);
            return true;
        }))
        return false;
    if (Connected()) SendPendingSoon();
    return true;
}

bool Complete(const std::wstring& id) {
    const auto items = ReadLocal();
    const auto found = std::find_if(items.begin(), items.end(), [&id](const Reminder& r) { return r.id == id; });
    if (found == items.end()) return false;
    // Noted for Google first: should the app end in between, the reminder does not come back with the next sync.
    const bool shared = !found->googleId.empty();
    if (shared && !QueueCompletion(found->googleId)) return false;
    if (!ChangeLocal([&id](std::vector<Reminder>& now) { return std::erase_if(now, [&id](const Reminder& r) { return r.id == id; }) > 0; }))
        return false;
    if (shared) SendPendingSoon();
    return true;
}

bool CompleteAt(int index) {
    auto items = List();
    if (index < 0 || size_t(index) >= items.size()) return false;
    return Complete(items[size_t(index)].id);
}

bool PromptAdd(HWND owner, const std::wstring& dueIso) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = PromptProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = L"OneTaskBar.ReminderPrompt";
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassW(&wc);
        registered = true;
    }
    PromptData data;
    data.due = dueIso;
    RECT scr{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &scr, 0);
    int w = 356, h = 210;
    int x = (scr.left + scr.right - w) / 2, y = (scr.top + scr.bottom - h) / 2;
    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST, L"OneTaskBar.ReminderPrompt",
                               loc::T(L"새 리마인더").c_str(), WS_POPUP | WS_CAPTION | WS_SYSMENU,
                               x, y, w, h, owner, nullptr, GetModuleHandleW(nullptr), &data);
    if (!dlg) return false;
    ShowWindow(dlg, SW_SHOW);
    SetForegroundWindow(dlg);
    MSG msg{};
    while (IsWindow(dlg)) {
        if (GetMessageW(&msg, nullptr, 0, 0) <= 0) {
            // The app is ending: the message loop outside has to hear it too.
            PostQuitMessage(int(msg.wParam));
            DestroyWindow(dlg);
            return false;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            DestroyWindow(dlg);
            continue;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            SendMessageW(dlg, WM_COMMAND, IDOK, 0);
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return data.accepted && Add(data.title, data.due);
}

bool Connected() {
    Tokens t;
    return LoadTokens(t);
}

std::wstring StatusText() {
    std::lock_guard lock(syncGate);
    if (!lastStatus.empty()) return lastStatus;
    return Connected() ? loc::T(L"Google Tasks 연결됨") : loc::T(L"Google Tasks 미연결");
}

void SyncAsync(std::function<void(std::wstring)> onDone) {
    bool expected = false;
    if (!syncing.compare_exchange_strong(expected, true)) {
        if (onDone) onDone(loc::T(L"이미 동기화 중입니다"));
        return;
    }
    background::Run("GoogleTasks.SyncAsync", [cb = std::move(onDone)] {
        struct Busy {
            ~Busy() { syncing = false; }
        };
        std::wstring result;
        {
            Busy busy;
            result = PerformSync();
            std::lock_guard lock(syncGate);
            lastStatus = result;
        }
        if (cb) cb(result);
    });
}

static void OpenConsentPage(const std::string& clientId, const std::string& redirectUri, const std::string& challenge) {
    std::string authUrl = "https://accounts.google.com/o/oauth2/v2/auth?client_id=" + UrlEncode(clientId) +
                          "&redirect_uri=" + UrlEncode(redirectUri) +
                          "&response_type=code&scope=" + UrlEncode("https://www.googleapis.com/auth/tasks") +
                          "&code_challenge=" + UrlEncode(challenge) +
                          "&code_challenge_method=S256&access_type=offline&prompt=consent";
    ShellExecuteW(nullptr, L"open", Widen(authUrl).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

static std::string ReadAuthCode(SOCKET client) {
    std::string authCode;
    char reqBuf[4096]{};
    int n = recv(client, reqBuf, sizeof(reqBuf) - 1, 0);
    if (n > 0) {
        std::string req(reqBuf, size_t(n));
        size_t cpos = req.find("code=");
        if (cpos != std::string::npos) {
            cpos += 5;
            size_t cend = req.find_first_of("& \r\n", cpos);
            authCode = UrlDecode(req.substr(cpos, cend == std::string::npos ? std::string::npos : cend - cpos));
        }
    }
    return authCode;
}

// The one-time code becomes the kept tokens, and the first sync follows. Returns what to tell the owner.
static std::wstring FinishConnect(const std::string& authCode, const std::string& verifier, const std::string& redirectUri,
                                  const std::string& clientId, const std::string& clientSecret) {
    std::wstring result;
    if (authCode.empty()) {
        result = loc::Copy(L"Google 로그인이 취소되었거나 시간 초과되었습니다");
    } else {
        std::string form = "code=" + UrlEncode(authCode) +
                           "&client_id=" + UrlEncode(clientId) +
                           "&redirect_uri=" + UrlEncode(redirectUri) +
                           "&code_verifier=" + UrlEncode(verifier) +
                           "&grant_type=authorization_code";
        if (!clientSecret.empty()) form += "&client_secret=" + UrlEncode(clientSecret);
        DWORD httpCode = 0;
        std::string resp;
        if (HttpRequest(L"POST", L"oauth2.googleapis.com", L"/token",
                        L"Content-Type: application/x-www-form-urlencoded\r\n", form, httpCode, resp) && httpCode == 200) {
            Json j = Json::Parse(resp);
            Tokens t;
            t.access = Narrow(j["access_token"].String());
            t.refresh = Narrow(j["refresh_token"].String());
            t.expiresAt = (long long)std::time(nullptr) + (long long)j["expires_in"].Number(3500);
            if (!t.access.empty() && SaveTokens(t)) {
                result = PerformSync();
            } else {
                result = loc::Copy(L"Google Tasks 토큰을 저장하지 못했습니다");
            }
        } else {
            result = loc::Fill(L"Google 토큰 교환 실패 (HTTP {})", {std::to_wstring(httpCode)});
        }
    }
    return result;
}

// Waits two minutes at most for the browser to come back with the one-time code; empty without one.
static std::string AwaitAuthCode(SOCKET srv) {
    fd_set rfds{};
    FD_ZERO(&rfds);
    FD_SET(srv, &rfds);
    timeval tv{120, 0};
    std::string authCode;
    if (select(0, &rfds, nullptr, nullptr, &tv) > 0) {
        SOCKET cli = accept(srv, nullptr, nullptr);
        if (cli != INVALID_SOCKET) {
            authCode = ReadAuthCode(cli);
            const char* html = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\n\r\n"
                               "<html><body style='font-family:sans-serif;text-align:center;margin-top:60px'>"
                               "<h2>One TaskBar · Google Tasks 연결 완료</h2><p>이 브라우저 창을 닫으셔도 됩니다.</p></body></html>";
            send(cli, html, int(strlen(html)), 0);
            closesocket(cli);
        }
    }
    return authCode;
}

static void Connect(const std::string& clientId, const std::string& clientSecret, const std::function<void(std::wstring)>& cb) {
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        if (cb) cb(loc::Copy(L"로컬 OAuth 수신 소켓을 시작하지 못했습니다"));
        return;
    }
    SOCKET srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (srv == INVALID_SOCKET || bind(srv, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || listen(srv, 1) != 0) {
        if (srv != INVALID_SOCKET) closesocket(srv);
        WSACleanup();
        if (cb) cb(loc::Copy(L"OAuth 리다이렉트 포트를 열지 못했습니다"));
        return;
    }
    int addrLen = sizeof(addr);
    getsockname(srv, reinterpret_cast<sockaddr*>(&addr), &addrLen);
    int port = ntohs(addr.sin_port);
    std::string redirectUri = "http://127.0.0.1:" + std::to_string(port);

    unsigned char rnd[32]{};
    BCryptGenRandom(nullptr, rnd, sizeof(rnd), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    std::string verifier = Base64Url(rnd, sizeof(rnd));
    std::string challenge = Sha256Base64Url(verifier);

    OpenConsentPage(clientId, redirectUri, challenge);

    const std::string authCode = AwaitAuthCode(srv);
    closesocket(srv);
    WSACleanup();

    const std::wstring result = FinishConnect(authCode, verifier, redirectUri, clientId, clientSecret);
    {
        std::lock_guard lock(syncGate);
        lastStatus = result;
    }
    if (cb) cb(result);
}

void BeginConnect(std::function<void(std::wstring)> onDone) {
    std::string clientId, clientSecret;
    ReadOAuthConfig(clientId, clientSecret);
    if (clientId.empty()) {
        std::wstring msg = loc::T(L"먼저 Google Cloud OAuth 클라이언트 ID를 입력해 주세요");
        {
            std::lock_guard lock(syncGate);
            lastStatus = msg;
        }
        if (onDone) onDone(msg);
        return;
    }
    background::Run("GoogleTasks.BeginConnect", [clientId, clientSecret, cb = std::move(onDone)] {
        Connect(clientId, clientSecret, cb);
    });
}

void Disconnect() {
    DeleteFileW(TokenPath().c_str());
    // Names from this account mean nothing to the next one: a sync with it would take the reminders for deleted.
    Unlink();
    std::lock_guard lock(syncGate);
    lastStatus = loc::T(L"Google Tasks 연결이 해제되었습니다");
}

}  // namespace otb::google_tasks
