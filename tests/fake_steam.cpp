// 假的 steam_api64.dll：给 JureiNetTest.dll 在游戏外跑用。两个进程各加载一份，
// 用本机 UDP 互相转发 P2P 包；房间固定两个人；回调由宿主程序调 FakeRunCallbacks 发出。
// 身份从环境变量读：FAKE_ID（SteamID）、FAKE_PORT（本机端口）、FAKE_PEER_ID / FAKE_PEER_PORT
#include <winsock2.h>
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using u64 = std::uint64_t;
#define API extern "C" __declspec(dllexport)

namespace {
u64 g_id = 0, g_peer = 0;
int g_port = 0, g_peerPort = 0;
SOCKET g_sock = INVALID_SOCKET;
std::mutex g_mx;
struct Pkt { u64 from; int ch; std::vector<char> data; };
std::deque<Pkt> g_in;
std::map<int, void*> g_cbs;           // 回调号 → CCallbackBase*
std::deque<std::pair<int, std::vector<char>>> g_pending;
unsigned g_rng = 777;
const u64 kLobby = 0x0186000000ABCDEFull;
int g_dummy[4];

u64 EnvU64(const char* k) { const char* v = std::getenv(k); return v ? std::strtoull(v, nullptr, 0) : 0; }

void Rx()
{
    static char buf[65536];
    for (;;) {
        const int n = recv(g_sock, buf, sizeof(buf), 0);
        if (n < 12) { if (n == SOCKET_ERROR) return; continue; }
        Pkt p;
        std::memcpy(&p.from, buf, 8);
        std::memcpy(&p.ch, buf + 8, 4);
        p.data.assign(buf + 12, buf + n);
        std::lock_guard<std::mutex> lk(g_mx);
        g_in.push_back(std::move(p));
    }
}

void Init()
{
    g_id = EnvU64("FAKE_ID");
    g_peer = EnvU64("FAKE_PEER_ID");
    g_port = (int)EnvU64("FAKE_PORT");
    g_peerPort = (int)EnvU64("FAKE_PEER_PORT");
    WSADATA w;
    WSAStartup(MAKEWORD(2, 2), &w);
    g_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons((u_short)g_port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(g_sock, (sockaddr*)&a, sizeof(a));
    int rcv = 1 << 22;
    setsockopt(g_sock, SOL_SOCKET, SO_RCVBUF, (const char*)&rcv, sizeof(rcv));
    std::thread(Rx).detach();
}

template <class T> void Push(int id, const T& v)
{
    std::vector<char> d(sizeof(T));
    std::memcpy(d.data(), &v, sizeof(T));
    g_pending.emplace_back(id, d);
}
} // namespace

// 宿主调：进房间 + 一个会话请求
API void FakeEnterLobby()
{
    struct { u64 lobby; std::uint32_t perm; bool locked; std::uint32_t resp; } e{kLobby, 0, false, 1};
    std::lock_guard<std::mutex> lk(g_mx);
    Push(504, e);
    Push(1202, g_peer);
}
// 宿主调：在「游戏线程」里分发回调。按 MSVC 的排法 Run(void*) 在第 2 格
API void FakeRunCallbacks()
{
    std::deque<std::pair<int, std::vector<char>>> evs;
    {
        std::lock_guard<std::mutex> lk(g_mx);
        evs.swap(g_pending);
    }
    for (auto& e : evs) {
        auto it = g_cbs.find(e.first);
        if (it == g_cbs.end()) continue;
        void** vt = *reinterpret_cast<void***>(it->second);
        auto run = reinterpret_cast<void (*)(void*, void*)>(vt[1]);
        auto size = reinterpret_cast<int (*)(void*)>(vt[2]);
        if (size(it->second) != (int)e.second.size()) std::printf("fake: 回调 %d 大小不对（%d / %d）\n", e.first, size(it->second), (int)e.second.size());
        run(it->second, e.second.data());
    }
}

API int SteamAPI_GetHSteamUser() { return 1; }
#ifndef FAKE_OLD_SDK
API void* SteamAPI_SteamNetworking_v006() { return &g_dummy[0]; }
API void* SteamAPI_SteamMatchmaking_v009() { return &g_dummy[1]; }
API void* SteamAPI_SteamUser_v020() { return &g_dummy[2]; }
API void* SteamAPI_SteamFriends_v017() { return &g_dummy[3]; }
#endif
// 旧版 SDK（怪猎带的 steam_api64.dll）：SteamClient() + 按版本号取接口。FAKE_OLD_SDK 编出来的只有这一套
int g_client;
API void* SteamClient() { return &g_client; }
API int SteamAPI_GetHSteamPipe() { return 1; }
static void* OldIf(void* c, int user, int pipe, const char* ver, const char* want, int i)
{
    if (c != &g_client || user != 1 || pipe != 1 || std::strcmp(ver, want) != 0) {
        std::printf("fake: 取接口参数不对（%s）\n", ver);
        return nullptr;
    }
    return &g_dummy[i];
}
API void* SteamAPI_ISteamClient_GetISteamNetworking(void* c, int u, int p, const char* v) { return OldIf(c, u, p, v, "SteamNetworking006", 0); }
API void* SteamAPI_ISteamClient_GetISteamMatchmaking(void* c, int u, int p, const char* v) { return OldIf(c, u, p, v, "SteamMatchMaking009", 1); }
API void* SteamAPI_ISteamClient_GetISteamUser(void* c, int u, int p, const char* v) { return OldIf(c, u, p, v, "SteamUser021", 2); }
API void* SteamAPI_ISteamClient_GetISteamFriends(void* c, int u, int p, const char* v) { return OldIf(c, u, p, v, "SteamFriends017", 3); }
API void SteamAPI_RegisterCallback(void* cb, int id)
{
    std::lock_guard<std::mutex> lk(g_mx);
    g_cbs[id] = cb;
    reinterpret_cast<std::uint8_t*>(cb)[8] |= 1;
    std::memcpy(reinterpret_cast<char*>(cb) + 12, &id, 4);
}

API bool SteamAPI_ISteamNetworking_SendP2PPacket(void*, u64 to, const void* d, std::uint32_t n, int type, int ch)
{
    if (to != g_peer) return false;
    g_rng = g_rng * 1103515245u + 12345u;
    if (type == 0 && ((g_rng >> 8) % 100) < 3) return true;    // 不可靠包丢 3%
    std::vector<char> b(12 + n);
    std::memcpy(b.data(), &g_id, 8);
    std::memcpy(b.data() + 8, &ch, 4);
    std::memcpy(b.data() + 12, d, n);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons((u_short)g_peerPort);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return sendto(g_sock, b.data(), (int)b.size(), 0, (sockaddr*)&a, sizeof(a)) == (int)b.size();
}
API bool SteamAPI_ISteamNetworking_IsP2PPacketAvailable(void*, std::uint32_t* size, int ch)
{
    std::lock_guard<std::mutex> lk(g_mx);
    for (auto& p : g_in) if (p.ch == ch) { *size = (std::uint32_t)p.data.size(); return true; }
    return false;
}
API bool SteamAPI_ISteamNetworking_ReadP2PPacket(void*, void* dst, std::uint32_t cap, std::uint32_t* got, u64* from, int ch)
{
    std::lock_guard<std::mutex> lk(g_mx);
    for (auto it = g_in.begin(); it != g_in.end(); ++it) {
        if (it->ch != ch) continue;
        const std::uint32_t n = (std::uint32_t)it->data.size() < cap ? (std::uint32_t)it->data.size() : cap;
        std::memcpy(dst, it->data.data(), n);
        *got = n;
        *from = it->from;
        g_in.erase(it);
        return true;
    }
    return false;
}
API bool SteamAPI_ISteamNetworking_AcceptP2PSessionWithUser(void*, u64 who) { std::printf("fake %llX: 接受会话 %llX\n", g_id, who); return true; }
struct St { std::uint8_t a, c, e, relay; std::int32_t q, qp; std::uint32_t ip; std::uint16_t port; };
API bool SteamAPI_ISteamNetworking_GetP2PSessionState(void*, u64, St* s) { std::memset(s, 0, sizeof(*s)); s->a = 1; return true; }

API int SteamAPI_ISteamMatchmaking_GetNumLobbyMembers(void*, u64 lobby) { return lobby == kLobby ? 2 : 0; }
API u64 SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex(void*, u64 lobby, int i) { return lobby != kLobby ? 0 : i == 0 ? (g_id < g_peer ? g_id : g_peer) : (g_id < g_peer ? g_peer : g_id); }
API u64 SteamAPI_ISteamMatchmaking_GetLobbyOwner(void*, u64) { return g_id < g_peer ? g_id : g_peer; }
API int SteamAPI_ISteamMatchmaking_GetLobbyMemberLimit(void*, u64) { return 4; }
API int SteamAPI_ISteamMatchmaking_GetLobbyDataCount(void*, u64) { return 1; }
API bool SteamAPI_ISteamMatchmaking_GetLobbyDataByIndex(void*, u64, int, char* k, int, char* v, int)
{
    std::strcpy(k, "mode");
    std::strcpy(v, "test");
    return true;
}
API u64 SteamAPI_ISteamUser_GetSteamID(void*) { return g_id; }
API int SteamAPI_ISteamFriends_GetFriendCount(void*, int) { return 0; }
API u64 SteamAPI_ISteamFriends_GetFriendByIndex(void*, int, int) { return 0; }
API bool SteamAPI_ISteamFriends_GetFriendGamePlayed(void*, u64, void*) { return false; }
API const char* SteamAPI_ISteamFriends_GetFriendPersonaName(void*, u64 id) { return (id & 1) ? "甲" : "乙"; }

BOOL APIENTRY DllMain(HMODULE, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) Init();
    return TRUE;
}
