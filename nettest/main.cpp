// ============================================================================
//  JureiNetTest —— 联机通道测试
//
//  在 Steam P2P 的一个游戏不读的通道上，和同房间里也装了本插件的玩家互发数据，
//  每 10 秒记一次往返延迟、丢包、抖动（见 netcore.h）。为「参与者的操作传给房主」探路。
//
//  只调 Steam 的公开接口（steam_api64.dll 的 flat API），不读写游戏内存，
//  不碰游戏自己的通道，不关任何会话。日志：plugins\JureiNetTest\JureiNetTest.log
// ============================================================================
#include "netcore.h"

#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace {

const char* kVersion = "0.1.0";
constexpr net::u32 kAppId = 582010;

HMODULE g_module = nullptr;
volatile LONG g_stop = 0;

// ---------------------------------------------------------------------------
//  日志（和咒灵操术同样的格式）
// ---------------------------------------------------------------------------
std::wstring g_logPath;
std::mutex g_logMx;

void Log(const char* fmt, ...)
{
    char body[1200];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);
    SYSTEMTIME st;
    ::GetLocalTime(&st);
    char line[1300];
    const int n = std::snprintf(line, sizeof(line), "%02u:%02u:%02u.%03u %s\r\n",
                                st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, body);
    std::lock_guard<std::mutex> lk(g_logMx);
    if (g_logPath.empty()) return;
    HANDLE h = ::CreateFileW(g_logPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr,
                             OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD wr = 0;
    ::WriteFile(h, line, static_cast<DWORD>(n > 0 && n < (int)sizeof(line) ? n : (int)std::strlen(line)), &wr, nullptr);
    ::CloseHandle(h);
}

net::u64 NowUs()
{
    static LARGE_INTEGER f = [] { LARGE_INTEGER x; ::QueryPerformanceFrequency(&x); return x; }();
    LARGE_INTEGER c;
    ::QueryPerformanceCounter(&c);
    return static_cast<net::u64>(c.QuadPart / f.QuadPart * 1000000 + c.QuadPart % f.QuadPart * 1000000 / f.QuadPart);
}

// ---------------------------------------------------------------------------
//  Steam flat API
// ---------------------------------------------------------------------------
using u64 = net::u64;

struct P2PSessionState {     // P2PSessionState_t（8 字节对齐）
    std::uint8_t active, connecting, error, relay;
    std::int32_t bytesQueued, packetsQueued;
    std::uint32_t ip;
    std::uint16_t port;
};
struct FriendGameInfo {      // FriendGameInfo_t
    u64 gameId;
    std::uint32_t ip;
    std::uint16_t port, queryPort;
    u64 lobby;
};
static_assert(sizeof(FriendGameInfo) == 24, "FriendGameInfo_t");

struct Api {
    int (*getUser)() = nullptr;
    void* (*netIf)() = nullptr;
    void* (*mmIf)() = nullptr;
    void* (*userIf)() = nullptr;
    void* (*friendsIf)() = nullptr;
    void (*registerCb)(void*, int) = nullptr;

    bool (*send)(void*, u64, const void*, std::uint32_t, int, int) = nullptr;
    bool (*avail)(void*, std::uint32_t*, int) = nullptr;
    bool (*read)(void*, void*, std::uint32_t, std::uint32_t*, u64*, int) = nullptr;
    bool (*accept)(void*, u64) = nullptr;
    bool (*state)(void*, u64, P2PSessionState*) = nullptr;

    int (*numMembers)(void*, u64) = nullptr;
    u64 (*member)(void*, u64, int) = nullptr;
    u64 (*owner)(void*, u64) = nullptr;
    int (*memberLimit)(void*, u64) = nullptr;
    int (*dataCount)(void*, u64) = nullptr;
    bool (*dataByIndex)(void*, u64, int, char*, int, char*, int) = nullptr;

    u64 (*steamId)(void*) = nullptr;

    int (*friendCount)(void*, int) = nullptr;
    u64 (*friendByIndex)(void*, int, int) = nullptr;
    bool (*friendGame)(void*, u64, FriendGameInfo*) = nullptr;
    const char* (*persona)(void*, u64) = nullptr;

    void* net = nullptr;
    void* mm = nullptr;
    void* user = nullptr;
    void* friends = nullptr;
} S;

template <class F>
bool Sym(HMODULE m, const char* name, F& f, std::string& missing)
{
    f = reinterpret_cast<F>(::GetProcAddress(m, name));
    if (!f) missing += std::string(missing.empty() ? "" : "、") + name;
    return f != nullptr;
}

bool LoadApi(HMODULE m, std::string& missing)
{
    bool ok = true;
    ok &= Sym(m, "SteamAPI_GetHSteamUser", S.getUser, missing);
    ok &= Sym(m, "SteamAPI_SteamNetworking_v006", S.netIf, missing);
    ok &= Sym(m, "SteamAPI_SteamMatchmaking_v009", S.mmIf, missing);
    ok &= Sym(m, "SteamAPI_SteamUser_v020", S.userIf, missing);
    ok &= Sym(m, "SteamAPI_SteamFriends_v017", S.friendsIf, missing);
    ok &= Sym(m, "SteamAPI_RegisterCallback", S.registerCb, missing);
    ok &= Sym(m, "SteamAPI_ISteamNetworking_SendP2PPacket", S.send, missing);
    ok &= Sym(m, "SteamAPI_ISteamNetworking_IsP2PPacketAvailable", S.avail, missing);
    ok &= Sym(m, "SteamAPI_ISteamNetworking_ReadP2PPacket", S.read, missing);
    ok &= Sym(m, "SteamAPI_ISteamNetworking_AcceptP2PSessionWithUser", S.accept, missing);
    ok &= Sym(m, "SteamAPI_ISteamNetworking_GetP2PSessionState", S.state, missing);
    ok &= Sym(m, "SteamAPI_ISteamMatchmaking_GetNumLobbyMembers", S.numMembers, missing);
    ok &= Sym(m, "SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex", S.member, missing);
    ok &= Sym(m, "SteamAPI_ISteamMatchmaking_GetLobbyOwner", S.owner, missing);
    ok &= Sym(m, "SteamAPI_ISteamMatchmaking_GetLobbyMemberLimit", S.memberLimit, missing);
    ok &= Sym(m, "SteamAPI_ISteamMatchmaking_GetLobbyDataCount", S.dataCount, missing);
    ok &= Sym(m, "SteamAPI_ISteamMatchmaking_GetLobbyDataByIndex", S.dataByIndex, missing);
    ok &= Sym(m, "SteamAPI_ISteamUser_GetSteamID", S.steamId, missing);
    ok &= Sym(m, "SteamAPI_ISteamFriends_GetFriendCount", S.friendCount, missing);
    ok &= Sym(m, "SteamAPI_ISteamFriends_GetFriendByIndex", S.friendByIndex, missing);
    ok &= Sym(m, "SteamAPI_ISteamFriends_GetFriendGamePlayed", S.friendGame, missing);
    ok &= Sym(m, "SteamAPI_ISteamFriends_GetFriendPersonaName", S.persona, missing);
    return ok;
}

// ---------------------------------------------------------------------------
//  回调：自己拼一个 CCallbackBase（虚表指针 + 8 处 flags + 12 处回调号）。
//  MSVC 会把两个重载的 Run 倒序排，所以前两格都按 Run(void* param) 处理。
//  回调在游戏线程里（它调 SteamAPI_RunCallbacks 时）跑，这里只把事件放进队列。
// ---------------------------------------------------------------------------
struct Event {
    int id;
    std::uint8_t data[32];
};
std::mutex g_evMx;
std::deque<Event> g_events;

struct CallbackObj {
    const void* const* vtbl;
    std::uint8_t flags;
    int id;
    int size;
};
static_assert(offsetof(CallbackObj, flags) == 8 && offsetof(CallbackObj, id) == 12, "CCallbackBase");

void CbRun(CallbackObj* self, void* param)
{
    Event e{};
    e.id = self->id;
    std::memcpy(e.data, param, static_cast<std::size_t>(self->size) < sizeof(e.data) ? self->size : sizeof(e.data));
    std::lock_guard<std::mutex> lk(g_evMx);
    if (g_events.size() < 256) g_events.push_back(e);
}
int CbSize(CallbackObj* self) { return self->size; }

const void* const kCbVtbl[3] = {reinterpret_cast<const void*>(&CbRun), reinterpret_cast<const void*>(&CbRun),
                                reinterpret_cast<const void*>(&CbSize)};

enum : int {
    kLobbyEnter = 504,          // LobbyEnter_t，24 字节
    kLobbyChatUpdate = 506,     // LobbyChatUpdate_t，32 字节
    kSessionRequest = 1202,     // P2PSessionRequest_t，8 字节
    kSessionFail = 1203,        // P2PSessionConnectFail_t，16 字节
};
CallbackObj g_cbs[4] = {
    {kCbVtbl, 0, kLobbyEnter, 24},
    {kCbVtbl, 0, kLobbyChatUpdate, 32},
    {kCbVtbl, 0, kSessionRequest, 8},
    {kCbVtbl, 0, kSessionFail, 16},
};

u64 Rd64(const std::uint8_t* p) { u64 v; std::memcpy(&v, p, 8); return v; }
std::uint32_t Rd32(const std::uint8_t* p) { std::uint32_t v; std::memcpy(&v, p, 4); return v; }

// ---------------------------------------------------------------------------
//  名字、房间
// ---------------------------------------------------------------------------
u64 g_self = 0;
std::map<u64, std::string> g_names;

std::string Short(u64 id)
{
    char b[16];
    std::snprintf(b, sizeof(b), "%06llX", static_cast<unsigned long long>(id & 0xFFFFFF));
    return b;
}

std::string Name(u64 id)
{
    auto it = g_names.find(id);
    if (it != g_names.end()) return it->second;
    const char* p = S.persona(S.friends, id);
    if (!p || !*p || std::strcmp(p, "[unknown]") == 0) return "玩家" + Short(id);
    std::string n = std::string(p) + "（" + Short(id) + "）";
    g_names[id] = n;
    return n;
}

struct Lobby {
    bool in = false;
    std::set<u64> members;
    u64 owner = 0;
};
std::map<u64, Lobby> g_lobbies;          // 候选房间：回调或好友那里看到的
std::map<u64, u64> g_pendingAccept;      // 会话请求：发起人 → 收到的时间

void DumpLobbyData(u64 lobby)
{
    const int n = S.dataCount(S.mm, lobby);
    for (int i = 0; i < n && i < 40; ++i) {
        char k[256] = {}, v[1024] = {};
        if (!S.dataByIndex(S.mm, lobby, i, k, sizeof(k), v, sizeof(v))) continue;
        v[120] = 0;
        Log("房间：数据 %s = %s", k, v);
    }
}

void RefreshLobbies(net::Node& node, u64 now)
{
    std::set<u64> all;
    for (auto it = g_lobbies.begin(); it != g_lobbies.end();) {
        const u64 id = it->first;
        Lobby& lb = it->second;
        const int n = S.numMembers(S.mm, id);
        std::set<u64> mem;
        for (int i = 0; i < n && i < 64; ++i) {
            const u64 m = S.member(S.mm, id, i);
            if (m) mem.insert(m);
        }
        const bool in = mem.count(g_self) != 0;
        if (!in) {
            if (lb.in) Log("房间：离开 %s", Short(id).c_str());
            it = g_lobbies.erase(it);
            continue;
        }
        mem.erase(g_self);
        const u64 owner = S.owner(S.mm, id);
        if (!lb.in) {
            Log("房间：进入 %s，%d/%d 人，房主 %s", Short(id).c_str(), n, S.memberLimit(S.mm, id),
                owner == g_self ? "自己" : Name(owner).c_str());
            DumpLobbyData(id);
        } else {
            for (u64 m : mem)
                if (!lb.members.count(m)) Log("房间：%s 加入 %s", Name(m).c_str(), Short(id).c_str());
            for (u64 m : lb.members)
                if (!mem.count(m)) Log("房间：%s 离开 %s", Name(m).c_str(), Short(id).c_str());
            if (owner != lb.owner)
                Log("房间：%s 的房主换成 %s", Short(id).c_str(), owner == g_self ? "自己" : Name(owner).c_str());
        }
        lb.in = true;
        lb.members = mem;
        lb.owner = owner;
        all.insert(mem.begin(), mem.end());
        ++it;
    }
    node.SetMembers(all, now);

    for (auto it = g_pendingAccept.begin(); it != g_pendingAccept.end();) {
        if (node.Knows(it->first)) {
            const bool ok = S.accept(S.net, it->first);
            Log("会话：接受 %s 的连接请求%s", Name(it->first).c_str(), ok ? "" : "（失败）");
            it = g_pendingAccept.erase(it);
        } else if (now - it->second > 10000000) {
            Log("会话：%s 不在房间里，未接受其连接请求", Name(it->first).c_str());
            it = g_pendingAccept.erase(it);
        } else {
            ++it;
        }
    }
}

// 兜底：插件装上前就已经在房间里（收不到进房回调）时，从正在玩怪猎的好友那里找房间
void ScanFriends()
{
    const int n = S.friendCount(S.friends, 0x04);   // k_EFriendFlagImmediate
    for (int i = 0; i < n && i < 2000; ++i) {
        const u64 f = S.friendByIndex(S.friends, i, 0x04);
        FriendGameInfo gi{};
        if (!S.friendGame(S.friends, f, &gi)) continue;
        if ((gi.gameId & 0xFFFFFF) != kAppId || !gi.lobby) continue;
        g_lobbies.emplace(gi.lobby, Lobby{});
    }
}

void DrainEvents(u64 now)
{
    std::deque<Event> evs;
    {
        std::lock_guard<std::mutex> lk(g_evMx);
        evs.swap(g_events);
    }
    for (const Event& e : evs) {
        switch (e.id) {
        case kLobbyEnter: {
            const u64 lobby = Rd64(e.data);
            const std::uint32_t resp = Rd32(e.data + 16);
            if (resp != 1) Log("房间：进入 %s 失败（代码 %u）", Short(lobby).c_str(), resp);
            else g_lobbies.emplace(lobby, Lobby{});
            break;
        }
        case kLobbyChatUpdate:
            g_lobbies.emplace(Rd64(e.data), Lobby{});
            break;
        case kSessionRequest: {
            const u64 from = Rd64(e.data);
            g_pendingAccept.emplace(from, now);
            break;
        }
        case kSessionFail:
            Log("会话：与 %s 连接失败（错误 %u）", Name(Rd64(e.data)).c_str(), e.data[8]);
            break;
        default:
            break;
        }
    }
}

// ---------------------------------------------------------------------------
//  主循环
// ---------------------------------------------------------------------------
DWORD WINAPI Worker(LPVOID)
{
    wchar_t path[MAX_PATH] = {};
    ::GetModuleFileNameW(g_module, path, MAX_PATH);
    std::wstring dir(path);
    dir = dir.substr(0, dir.find_last_of(L"\\/") + 1) + L"JureiNetTest\\";
    ::CreateDirectoryW(dir.c_str(), nullptr);
    {
        std::lock_guard<std::mutex> lk(g_logMx);
        g_logPath = dir + L"JureiNetTest.log";
        ::DeleteFileW(g_logPath.c_str());
    }
    Log("联机测试 %s：启动", kVersion);

    // 等游戏初始化 Steam
    const ULONGLONG t0 = ::GetTickCount64();
    bool loaded = false;
    for (;;) {
        if (g_stop) return 0;
        HMODULE m = ::GetModuleHandleW(L"steam_api64.dll");
        if (m && !loaded) {
            std::string missing;
            if (!LoadApi(m, missing)) { Log("Steam：缺少接口 %s", missing.c_str()); return 0; }
            loaded = true;
        }
        if (loaded && S.getUser() != 0) {
            S.net = S.netIf();
            S.mm = S.mmIf();
            S.user = S.userIf();
            S.friends = S.friendsIf();
            if (S.net && S.mm && S.user && S.friends) break;
        }
        if (::GetTickCount64() - t0 > 300000) { Log("Steam：等待 300 秒仍未初始化，停止"); return 0; }
        ::Sleep(500);
    }
    g_self = S.steamId(S.user);
    for (CallbackObj& cb : g_cbs) S.registerCb(&cb, cb.id);
    Log("Steam：接口就绪，本机 %s，通道 %d", Name(g_self).c_str(), net::kChannel);

    net::Env env;
    env.send = [](u64 to, const net::Bytes& d, bool reliable) {
        return S.send(S.net, to, d.data(), static_cast<std::uint32_t>(d.size()), reliable ? 2 : 0, net::kChannel);
    };
    env.name = [](u64 id) { return Name(id); };
    env.session = [](u64 id, bool& relay, int& queued) {
        P2PSessionState st{};
        if (!S.state(S.net, id, &st)) return false;
        relay = st.relay != 0;
        queued = st.bytesQueued;
        return true;
    };
    env.log = [](const std::string& s) { Log("%s", s.c_str()); };

    LARGE_INTEGER seed;
    ::QueryPerformanceCounter(&seed);
    net::Node node(env, static_cast<net::u32>(seed.QuadPart ^ (g_self * 2654435761u)) | 1u, kVersion);

    // 1 ms 一轮：高精度定时器（没有就用 Sleep(1)）
    HANDLE timer = ::CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /*HIGH_RESOLUTION*/, TIMER_ALL_ACCESS);
    if (!timer) Log("定时器：不支持高精度定时器，改用 Sleep");

    u64 nextRefresh = 0, nextScan = 0;
    std::vector<std::uint8_t> buf(2048);
    int badReads = 0;
    while (!g_stop) {
        const u64 now = NowUs();
        DrainEvents(now);
        if (now >= nextScan) { ScanFriends(); nextScan = now + 5000000; }
        if (now >= nextRefresh) { RefreshLobbies(node, now); nextRefresh = now + 1000000; }

        std::uint32_t size = 0;
        for (int k = 0; k < 256 && S.avail(S.net, &size, net::kChannel); ++k) {
            if (size > buf.size()) buf.resize(size);
            std::uint32_t got = 0;
            u64 from = 0;
            if (!S.read(S.net, buf.data(), static_cast<std::uint32_t>(buf.size()), &got, &from, net::kChannel)) {
                if (badReads++ < 5) Log("链路：读取失败（%u 字节）", size);
                break;
            }
            node.OnPacket(from, buf.data(), got, NowUs());
        }
        node.Update(NowUs());

        if (timer) {
            LARGE_INTEGER due;
            due.QuadPart = -10000;   // 1 ms
            ::SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
            ::WaitForSingleObject(timer, 50);
        } else {
            ::Sleep(1);
        }
    }
    return 0;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        ::DisableThreadLibraryCalls(module);
        HANDLE t = ::CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
        if (t) ::CloseHandle(t);
    } else if (reason == DLL_PROCESS_DETACH) {
        ::InterlockedExchange(&g_stop, 1);
    }
    return TRUE;
}
