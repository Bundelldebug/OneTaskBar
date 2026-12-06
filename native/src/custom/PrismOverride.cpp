#include "custom/PrismOverride.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <bcrypt.h>
#include <shlwapi.h>
#include <wincrypt.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cwctype>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "core/Log.h"
#include "ui/Loc.h"

namespace otb::custom {
namespace {

using Bytes = std::vector<unsigned char>;

constexpr unsigned short kDiscoveryPort = 48392;
constexpr const char* kMulticast = "239.255.77.83";
constexpr long long kMaxSkewMs = 30000;
constexpr ULONGLONG kOfflineMs = 35000;
constexpr int kPbkdf2Iterations = 10000;
constexpr size_t kMinPasskey = 6;

Bytes ToBytes(const std::string& text) { return Bytes(text.begin(), text.end()); }

BCRYPT_ALG_HANDLE HmacAlgorithm() {
    static BCRYPT_ALG_HANDLE handle = [] {
        BCRYPT_ALG_HANDLE opened = nullptr;
        if (BCryptOpenAlgorithmProvider(&opened, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0) return BCRYPT_ALG_HANDLE(nullptr);
        return opened;
    }();
    return handle;
}

Bytes Hmac(const Bytes& key, const Bytes& data) {
    BCRYPT_HASH_HANDLE hash = nullptr;
    Bytes out(32);
    if (!HmacAlgorithm() || BCryptCreateHash(HmacAlgorithm(), &hash, nullptr, 0, const_cast<PUCHAR>(key.data()), ULONG(key.size()), 0) != 0) return {};
    const bool ok = BCryptHashData(hash, const_cast<PUCHAR>(data.data()), ULONG(data.size()), 0) == 0 && BCryptFinishHash(hash, out.data(), ULONG(out.size()), 0) == 0;
    BCryptDestroyHash(hash);
    return ok ? out : Bytes{};
}

// Single-block PBKDF2-HMAC-SHA256 (32 bytes), as Prism's OverrideService does it.
Bytes Pbkdf2(const Bytes& password, const Bytes& salt, int iterations) {
    Bytes first = salt;
    first.insert(first.end(), {0, 0, 0, 1});
    Bytes u = Hmac(password, first);
    if (u.empty()) return {};
    Bytes t = u;
    for (int i = 1; i < iterations; ++i) {
        u = Hmac(password, u);
        if (u.empty()) return {};
        for (size_t j = 0; j < t.size(); ++j) t[j] ^= u[j];
    }
    return t;
}

BCRYPT_ALG_HANDLE AesAlgorithm() {
    static BCRYPT_ALG_HANDLE handle = [] {
        BCRYPT_ALG_HANDLE opened = nullptr;
        if (BCryptOpenAlgorithmProvider(&opened, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0) return BCRYPT_ALG_HANDLE(nullptr);
        BCryptSetProperty(opened, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_CBC)), sizeof(BCRYPT_CHAIN_MODE_CBC), 0);
        return opened;
    }();
    return handle;
}

bool AesCbc(const Bytes& key, const Bytes& iv, const Bytes& in, bool encrypt, Bytes& out) {
    if (key.size() != 32 || iv.size() != 16 || !AesAlgorithm()) return false;
    BCRYPT_KEY_HANDLE symmetric = nullptr;
    if (BCryptGenerateSymmetricKey(AesAlgorithm(), &symmetric, nullptr, 0, const_cast<PUCHAR>(key.data()), ULONG(key.size()), 0) != 0) return false;
    Bytes vector = iv;
    ULONG need = 0;
    auto run = [&](PUCHAR target, ULONG room, ULONG* written) {
        vector = iv;
        return encrypt ? BCryptEncrypt(symmetric, const_cast<PUCHAR>(in.data()), ULONG(in.size()), nullptr, vector.data(), ULONG(vector.size()), target, room, written, BCRYPT_BLOCK_PADDING)
                       : BCryptDecrypt(symmetric, const_cast<PUCHAR>(in.data()), ULONG(in.size()), nullptr, vector.data(), ULONG(vector.size()), target, room, written, BCRYPT_BLOCK_PADDING);
    };
    bool ok = run(nullptr, 0, &need) == 0;
    if (ok) {
        out.assign(need, 0);
        ULONG written = 0;
        ok = run(out.data(), ULONG(out.size()), &written) == 0;
        if (ok) out.resize(written);
    }
    BCryptDestroyKey(symmetric);
    return ok;
}

bool FromBase64(const std::string& text, Bytes& out) {
    DWORD size = 0;
    if (!CryptStringToBinaryA(text.c_str(), DWORD(text.size()), CRYPT_STRING_BASE64, nullptr, &size, nullptr, nullptr) || size == 0) return false;
    out.assign(size, 0);
    if (!CryptStringToBinaryA(text.c_str(), DWORD(text.size()), CRYPT_STRING_BASE64, out.data(), &size, nullptr, nullptr)) return false;
    out.resize(size);
    return true;
}

std::string ToBase64(const Bytes& data) {
    DWORD size = 0;
    CryptBinaryToStringA(data.data(), DWORD(data.size()), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, nullptr, &size);
    std::string text(size, '\0');
    CryptBinaryToStringA(data.data(), DWORD(data.size()), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, text.data(), &size);
    text.resize(size);
    return text;
}

bool Same(const Bytes& a, const Bytes& b) {
    if (a.size() != b.size() || a.empty()) return false;
    unsigned char difference = 0;
    for (size_t i = 0; i < a.size(); ++i) difference |= a[i] ^ b[i];
    return difference == 0;
}

std::string Hex(const Bytes& data, size_t count) {
    static const char digits[] = "0123456789abcdef";
    std::string text;
    for (size_t i = 0; i < count && i < data.size(); ++i) {
        text += digits[data[i] >> 4];
        text += digits[data[i] & 15];
    }
    return text;
}

std::string Lower(std::string text) {
    for (auto& c : text) c = char(std::tolower((unsigned char)c));
    return text;
}

std::string Trim(const std::string& text) {
    size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

struct Keys {
    std::string tag;
    Bytes encryption, mac;
};

// The beacon key set for one account id and the passkey ("prism-override-v2|<account>").
bool Derive(const std::string& account, const std::string& passkey, Keys& keys) {
    const std::string id = Lower(Trim(account));
    if (id.empty() || Trim(passkey).size() < kMinPasskey) return false;
    const Bytes master = Pbkdf2(ToBytes(Trim(passkey)), ToBytes("prism-override-v2|" + id), kPbkdf2Iterations);
    if (master.empty()) return false;
    keys.tag = Hex(Hmac(master, ToBytes("tag")), 8);
    keys.encryption = Hmac(master, ToBytes("beacon-enc"));
    keys.mac = Hmac(master, ToBytes("beacon-mac"));
    return !keys.tag.empty() && !keys.encryption.empty() && !keys.mac.empty();
}

long long NowMs() {
    FILETIME time{};
    GetSystemTimeAsFileTime(&time);
    const unsigned long long ticks = (unsigned long long)time.dwHighDateTime << 32 | time.dwLowDateTime;
    return (long long)(ticks / 10000ull) - 11644473600000ll;
}

struct Beacon {
    std::wstring id, name, platform, source, title, artist;
    bool playing = false;
};

// An encrypted beacon envelope: {"t":"b","v":2,"tag":..,"iv":..,"ct":..,"mac":..}; the MAC covers "b2|tag|iv|ct".
bool Decode(const std::string& text, const std::map<std::string, Keys>& keys, std::set<std::string>* nonces, std::deque<std::string>* order, Beacon& out) {
    const Json envelope = Json::Parse(text);
    if (envelope["t"].String() != L"b" || int(envelope["v"].Number(0)) != 2) return false;
    const std::string tag = Narrow(envelope["tag"].String()), iv = Narrow(envelope["iv"].String()), ct = Narrow(envelope["ct"].String()), mac = Narrow(envelope["mac"].String());
    const auto found = keys.find(tag);
    if (found == keys.end() || iv.empty() || ct.empty() || mac.empty()) return false;
    Bytes expected, given, ivBytes, cipher, plain;
    expected = Hmac(found->second.mac, ToBytes("b2|" + tag + "|" + iv + "|" + ct));
    if (!FromBase64(mac, given) || !Same(expected, given)) return false;
    if (!FromBase64(iv, ivBytes) || !FromBase64(ct, cipher) || !AesCbc(found->second.encryption, ivBytes, cipher, false, plain)) return false;
    const Json inner = Json::Parse(std::string(plain.begin(), plain.end()));
    const long long sent = (long long)inner["ts"].Number(0);
    const std::string nonce = Narrow(inner["nonce"].String());
    if (nonce.size() < 8 || std::llabs(NowMs() - sent) > kMaxSkewMs) return false;
    if (nonces) {
        if (!nonces->insert(nonce).second) return false;
        order->push_back(nonce);
        while (order->size() > 256) {
            nonces->erase(order->front());
            order->pop_front();
        }
    }
    out.id = inner["id"].String();
    out.name = inner["name"].String();
    out.platform = inner["plat"].String();
    out.source = inner["src"].String();
    out.title = inner["title"].String();
    out.artist = inner["artist"].String();
    out.playing = inner["playing"].Bool(false);
    return !out.id.empty();
}

struct Peer {
    Beacon beacon;
    ULONGLONG seen = 0;
};

class Listener {
public:
    ~Listener() { Stop(); }

    bool Start(const std::string& accounts, const std::string& passkey) {
        Stop();
        std::map<std::string, Keys> derived;
        size_t from = 0;
        while (from <= accounts.size()) {
            size_t comma = accounts.find_first_of(",;\n", from);
            std::string account = accounts.substr(from, comma == std::string::npos ? std::string::npos : comma - from);
            Keys keys;
            if (Derive(account, passkey, keys)) derived[keys.tag] = keys;
            if (comma == std::string::npos) break;
            from = comma + 1;
        }
        if (derived.empty()) return false;
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return false;
        SOCKET socketHandle = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (socketHandle == INVALID_SOCKET) {
            WSACleanup();
            return false;
        }
        BOOL reuse = TRUE;
        setsockopt(socketHandle, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(kDiscoveryPort);
        address.sin_addr.s_addr = htonl(INADDR_ANY);
        if (bind(socketHandle, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
            Log("prism", "the beacon port is not free (error " + std::to_string(WSAGetLastError()) + ")");
            closesocket(socketHandle);
            WSACleanup();
            return false;
        }
        in_addr group{};
        inet_pton(AF_INET, kMulticast, &group);
        localAddresses.clear();
        auto join = [&](in_addr interfaceAddress) {
            ip_mreq request{};
            request.imr_multiaddr = group;
            request.imr_interface = interfaceAddress;
            setsockopt(socketHandle, IPPROTO_IP, IP_ADD_MEMBERSHIP, reinterpret_cast<const char*>(&request), sizeof(request));
        };
        in_addr any{};
        any.s_addr = htonl(INADDR_ANY);
        join(any);
        ULONG size = 0;
        GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, nullptr, &size);
        std::vector<unsigned char> buffer(size);
        auto* adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
        if (size && GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, adapters, &size) == NO_ERROR) {
            for (auto* adapter = adapters; adapter; adapter = adapter->Next) {
                if (adapter->OperStatus != IfOperStatusUp || adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
                for (auto* unicast = adapter->FirstUnicastAddress; unicast; unicast = unicast->Next) {
                    if (unicast->Address.lpSockaddr->sa_family != AF_INET) continue;
                    const in_addr local = reinterpret_cast<sockaddr_in*>(unicast->Address.lpSockaddr)->sin_addr;
                    localAddresses.insert(local.s_addr);
                    join(local);
                }
            }
        }
        DWORD timeout = 500;
        setsockopt(socketHandle, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
        stopping = false;
        sock = socketHandle;
        thread = std::thread([this, derived, socketHandle] { Run(derived, socketHandle); });
        Log("prism", "listening for Prism Override beacons (" + std::to_string(derived.size()) + " account key(s))");
        return true;
    }

    void Stop() {
        stopping = true;
        if (thread.joinable()) thread.join();
        if (sock != INVALID_SOCKET) {
            closesocket(sock);
            sock = INVALID_SOCKET;
            WSACleanup();
        }
        std::lock_guard<std::mutex> lock(gate);
        peers.clear();
    }

    bool Running() const { return thread.joinable(); }

    std::vector<Peer> Active() {
        std::lock_guard<std::mutex> lock(gate);
        std::vector<Peer> list;
        const ULONGLONG now = GetTickCount64();
        for (auto it = peers.begin(); it != peers.end();) {
            if (now - it->second.seen > kOfflineMs * 2) {
                it = peers.erase(it);
                continue;
            }
            if (now - it->second.seen <= kOfflineMs && it->second.beacon.playing) list.push_back(it->second);
            ++it;
        }
        std::sort(list.begin(), list.end(), [](const Peer& a, const Peer& b) { return a.seen > b.seen; });
        return list;
    }

private:
    void Run(std::map<std::string, Keys> keys, SOCKET handle) {
        std::set<std::string> nonces;
        std::deque<std::string> order;
        std::vector<char> data(2048);
        while (!stopping) {
            sockaddr_in from{};
            int length = sizeof(from);
            int got = recvfrom(handle, data.data(), int(data.size()), 0, reinterpret_cast<sockaddr*>(&from), &length);
            if (got <= 0) continue;
            Beacon beacon;
            if (!Decode(std::string(data.data(), size_t(got)), keys, &nonces, &order, beacon)) continue;
            // this PC's own Prism announces itself too: its player is the media capsule already.
            if (beacon.platform == L"windows" && (localAddresses.count(from.sin_addr.s_addr) || (ntohl(from.sin_addr.s_addr) >> 24) == 127)) continue;
            std::lock_guard<std::mutex> lock(gate);
            peers[beacon.id] = Peer{std::move(beacon), GetTickCount64()};
        }
    }

    std::thread thread;
    std::atomic<bool> stopping{false};
    SOCKET sock = INVALID_SOCKET;
    std::mutex gate;
    std::map<std::wstring, Peer> peers;
    std::set<unsigned long> localAddresses;
};

Listener& TheListener() {
    static Listener listener;
    return listener;
}

std::wstring PrismProgram() {
    wchar_t base[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH)) return {};
    const std::wstring path = std::wstring(base) + L"\\Programs\\Prism\\Prism.exe";
    return PathFileExistsW(path.c_str()) ? path : std::wstring{};
}

}  // namespace

std::vector<activity::Item> PrismOverrideItems(const Json& settings) {
    static std::string running;
    const bool wanted = settings["LivePrismOverride"].Bool(false);
    const std::string accounts = Narrow(settings["PrismOverrideAccount"].String());
    const std::string passkey = Narrow(settings["PrismOverridePasskey"].String());
    auto& listener = TheListener();
    if (!wanted || Trim(accounts).empty() || Trim(passkey).size() < kMinPasskey) {
        if (listener.Running()) listener.Stop();
        running.clear();
        return {};
    }
    const std::string signature = accounts + "\n" + passkey;
    if (!listener.Running() || signature != running) {
        running = signature;
        if (!listener.Start(accounts, passkey)) {
            running.clear();
            return {};
        }
    }
    std::vector<activity::Item> items;
    const std::wstring program = PrismProgram();
    for (const auto& peer : listener.Active()) {
        activity::Item item;
        item.kind = activity::Kind::PrismOverride;
        item.running = false;
        item.title = peer.beacon.name.empty() ? L"Prism" : peer.beacon.name;
        item.detail = peer.beacon.title;
        if (!peer.beacon.artist.empty()) item.detail += (item.detail.empty() ? L"" : L" · ") + peer.beacon.artist;
        if (item.detail.empty()) item.detail = loc::Say(L"재생 중", L"Playing", L"再生中", L"正在播放");
        item.key = L"prism|" + peer.beacon.id + L"|" + peer.beacon.title;
        item.icon = item.launchTarget = program;
        items.push_back(std::move(item));
        if (items.size() == 2) break;
    }
    return items;
}

void StopPrismOverride() { TheListener().Stop(); }

bool PrismOverrideSelfTest(const std::wstring& account, const std::wstring& passkey, std::wstring& title, bool& playing) {
    Keys keys;
    title = L"stage derive";
    if (!Derive(Narrow(account), Narrow(passkey), keys)) return false;
    // a beacon built the way Prism's EncryptBeacon does
    const std::string inner = "{\"id\":\"android-test\",\"name\":\"Galaxy Test\",\"plat\":\"android\",\"ff\":\"phone\",\"port\":48393,\"src\":\"spotify\","
                              "\"playing\":true,\"title\":\"Test Song\",\"artist\":\"Test Artist\",\"ts\":" + std::to_string(NowMs()) + ",\"nonce\":\"0123456789abcdef\"}";
    Bytes iv(16), cipher;
    for (size_t i = 0; i < iv.size(); ++i) iv[i] = (unsigned char)(i * 7 + 3);
    title = L"stage encrypt";
    if (!AesCbc(keys.encryption, iv, ToBytes(inner), true, cipher)) return false;
    const std::string ivText = ToBase64(iv), cipherText = ToBase64(cipher);
    const std::string mac = ToBase64(Hmac(keys.mac, ToBytes("b2|" + keys.tag + "|" + ivText + "|" + cipherText)));
    const std::string envelope = "{\"t\":\"b\",\"v\":2,\"tag\":\"" + keys.tag + "\",\"iv\":\"" + ivText + "\",\"ct\":\"" + cipherText + "\",\"mac\":\"" + mac + "\"}";
    std::map<std::string, Keys> known{{keys.tag, keys}};
    std::set<std::string> nonces;
    std::deque<std::string> order;
    Beacon beacon;
    title = L"stage decode";
    if (!Decode(envelope, known, &nonces, &order, beacon)) return false;
    title = L"stage replay";
    if (Decode(envelope, known, &nonces, &order, beacon)) return false;  // the replay must be refused
    // a changed byte of the cipher text fails the MAC
    std::string broken = envelope;
    const size_t at = broken.find(cipherText);
    broken[at] = broken[at] == 'A' ? 'B' : 'A';
    Beacon again;
    title = L"stage tamper";
    if (Decode(broken, known, nullptr, nullptr, again)) return false;
    title = beacon.title;
    playing = beacon.playing;
    return beacon.name == L"Galaxy Test";
}

}  // namespace otb::custom
