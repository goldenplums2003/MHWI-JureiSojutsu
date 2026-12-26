#include "netplay.h"

#include <windows.h>

#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <set>

#include "log.h"

namespace netplay {

namespace {

using u64 = std::uint64_t;
constexpr std::uint32_t kAppId = 582010;

std::atomic<bool> g_run{false};
std::atomic<bool> g_ready{false};
std::atomic<u64> g_self{0};
std::atomic<int> g_others{0};           // 所在房间里的其他人（不管装没装插件）
std::atomic<bool> g_lobbyOwner{false};  // 本机是所在某个 Steam 房间的主人
HANDLE g_thread = nullptr;
std::string g_version;

// ---------------------------------------------------------------------------
//  Steam flat API（和联机通道测试 nettest/main.cpp 一样）
// ---------------------------------------------------------------------------
struct FriendGameInfo {      // FriendGameInfo_t
    u64 gameId;
    std::uint32_t ip;
    std::uint16_t port, queryPort;
    u64 lobby;
};
static_assert(sizeof(FriendGameInfo) == 24, "FriendGameInfo_t");

struct Api {
    int (*getUser)() = nullptr;
    // 取接口，新版 SDK（1.49 起）：SteamAPI_SteamNetworking_v006 这类
    void* (*netIf)() = nullptr;
    void* (*mmIf)() = nullptr;
    void* (*userIf)() = nullptr;
    void* (*friendsIf)() = nullptr;
    // 取接口，旧版 SDK（怪猎带的就是）：SteamClient() 按版本号取
    void* (*client)() = nullptr;
    int (*getPipe)() = nullptr;
    using GetIf = void* (*)(void*, int, int, const char*);
    GetIf getNet = nullptr, getMm = nullptr, getUserIf = nullptr, getFriends = nullptr;
    bool oldSdk = false;
    void (*registerCb)(void*, int) = nullptr;

    bool (*send)(void*, u64, const void*, std::uint32_t, int, int) = nullptr;
    bool (*avail)(void*, std::uint32_t*, int) = nullptr;
    bool (*read)(void*, void*, std::uint32_t, std::uint32_t*, u64*, int) = nullptr;
    bool (*accept)(void*, u64) = nullptr;

    int (*numMembers)(void*, u64) = nullptr;
    u64 (*member)(void*, u64, int) = nullptr;
    u64 (*owner)(void*, u64) = nullptr;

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

// 有的玩家的 steam_api64.dll 是转发层：导出的函数只有一条 jmp [指针]，指针由它启动时去真正的 Steam 库里取。
// 指针还空着（它没初始化完，或者真正的库里没有这个函数）时，函数看着有，一调就跳到空地址崩溃
bool EmptyForwarder(const void* f)
{
    std::uint8_t b[8] = {};
    SIZE_T got = 0;
    const HANDLE me = ::GetCurrentProcess();
    if (!::ReadProcessMemory(me, f, b, sizeof(b), &got) || got != sizeof(b)) return true;
    const int k = b[0] == 0x48 ? 1 : 0;   // 48 FF 25 或 FF 25
    if (b[k] != 0xFF || b[k + 1] != 0x25) return false;
    std::int32_t d = 0;
    std::memcpy(&d, b + k + 2, 4);
    const void* to = nullptr;
    const std::uint8_t* at = static_cast<const std::uint8_t*>(f) + k + 6 + d;
    return !::ReadProcessMemory(me, at, &to, sizeof(to), &got) || got != sizeof(to) || !to;
}

template <class F>
bool Sym(HMODULE m, const char* name, F& f, std::string& missing)
{
    FARPROC p = ::GetProcAddress(m, name);
    if (p && EmptyForwarder(reinterpret_cast<const void*>(p))) p = nullptr;
    f = reinterpret_cast<F>(p);
    if (!f) missing += std::string(missing.empty() ? "" : "、") + name;
    return f != nullptr;
}

bool LoadApi(HMODULE m, std::string& missing)
{
    bool ok = true;
    ok &= Sym(m, "SteamAPI_GetHSteamUser", S.getUser, missing);
    // 取接口：新版的四个都在就用新版，否则用旧版的 SteamClient()
    std::string newMissing, oldMissing;
    bool fresh = true, old = true;
    fresh &= Sym(m, "SteamAPI_SteamNetworking_v006", S.netIf, newMissing);
    fresh &= Sym(m, "SteamAPI_SteamMatchmaking_v009", S.mmIf, newMissing);
    fresh &= Sym(m, "SteamAPI_SteamUser_v020", S.userIf, newMissing);
    fresh &= Sym(m, "SteamAPI_SteamFriends_v017", S.friendsIf, newMissing);
    S.oldSdk = false;
    if (!fresh) {
        old &= Sym(m, "SteamClient", S.client, oldMissing);
        old &= Sym(m, "SteamAPI_GetHSteamPipe", S.getPipe, oldMissing);
        old &= Sym(m, "SteamAPI_ISteamClient_GetISteamNetworking", S.getNet, oldMissing);
        old &= Sym(m, "SteamAPI_ISteamClient_GetISteamMatchmaking", S.getMm, oldMissing);
        old &= Sym(m, "SteamAPI_ISteamClient_GetISteamUser", S.getUserIf, oldMissing);
        old &= Sym(m, "SteamAPI_ISteamClient_GetISteamFriends", S.getFriends, oldMissing);
        S.oldSdk = old;
        if (!old) {
            missing += std::string(missing.empty() ? "" : "、") + newMissing + "（旧版：" + oldMissing + "）";
            ok = false;
        }
    }
    ok &= Sym(m, "SteamAPI_RegisterCallback", S.registerCb, missing);
    ok &= Sym(m, "SteamAPI_ISteamNetworking_SendP2PPacket", S.send, missing);
    ok &= Sym(m, "SteamAPI_ISteamNetworking_IsP2PPacketAvailable", S.avail, missing);
    ok &= Sym(m, "SteamAPI_ISteamNetworking_ReadP2PPacket", S.read, missing);
    ok &= Sym(m, "SteamAPI_ISteamNetworking_AcceptP2PSessionWithUser", S.accept, missing);
    ok &= Sym(m, "SteamAPI_ISteamMatchmaking_GetNumLobbyMembers", S.numMembers, missing);
    ok &= Sym(m, "SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex", S.member, missing);
    ok &= Sym(m, "SteamAPI_ISteamMatchmaking_GetLobbyOwner", S.owner, missing);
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
//  状态（g_mx 保护：联机线程、主循环都碰）
// ---------------------------------------------------------------------------
std::mutex g_mx;
std::unique_ptr<link::Node> g_node;
struct PeerData {
    std::shared_ptr<const Config> cfg;
    std::shared_ptr<Feed> feed = std::make_shared<Feed>();
};
std::map<u64, PeerData> g_peers;
std::map<u64, std::string> g_names;

std::string Short(u64 id)
{
    char b[16];
    std::snprintf(b, sizeof(b), "%06llX", static_cast<unsigned long long>(id & 0xFFFFFF));
    return b;
}

// 拿着 g_mx 调
std::string NameOf(u64 id)
{
    auto it = g_names.find(id);
    if (it != g_names.end()) return it->second;
    const char* p = S.persona ? S.persona(S.friends, id) : nullptr;
    if (!p || !*p || std::strcmp(p, "[unknown]") == 0) return "玩家" + Short(id);
    g_names[id] = p;
    return p;
}

struct Lobby {
    bool in = false;
    std::set<u64> members;
};
std::map<u64, Lobby> g_lobbies;          // 候选房间：回调或好友那里看到的（只在联机线程里碰）
std::map<u64, u64> g_pendingAccept;      // 会话请求：发起人 → 收到的时间

void RefreshLobbies(u64 now)
{
    std::set<u64> all;
    const u64 self = g_self.load();
    bool owner = false;
    for (auto it = g_lobbies.begin(); it != g_lobbies.end();) {
        const u64 id = it->first;
        Lobby& lb = it->second;
        const int n = S.numMembers(S.mm, id);
        std::set<u64> mem;
        for (int i = 0; i < n && i < 64; ++i) {
            const u64 m = S.member(S.mm, id, i);
            if (m) mem.insert(m);
        }
        if (!mem.count(self)) {
            if (lb.in) Log("联机：离开房间 %s", Short(id).c_str());
            it = g_lobbies.erase(it);
            continue;
        }
        mem.erase(self);
        if (!lb.in) Log("联机：进入房间 %s，%d 人", Short(id).c_str(), n);
        lb.in = true;
        lb.members = mem;
        all.insert(mem.begin(), mem.end());
        owner |= S.owner(S.mm, id) == self;
        ++it;
    }
    g_others = static_cast<int>(all.size());
    g_lobbyOwner = owner;
    std::lock_guard<std::mutex> lk(g_mx);
    g_node->SetMembers(all, now);
    for (auto it = g_pendingAccept.begin(); it != g_pendingAccept.end();) {
        if (g_node->Knows(it->first)) {
            S.accept(S.net, it->first);
            it = g_pendingAccept.erase(it);
        } else if (now - it->second > 10000000) {
            it = g_pendingAccept.erase(it);
        } else {
            ++it;
        }
    }
}

// 插件装上前就已经在房间里（收不到进房回调）时，从正在玩怪猎的好友那里找房间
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
        case kLobbyEnter:
            if (Rd32(e.data + 16) == 1) g_lobbies.emplace(Rd64(e.data), Lobby{});
            break;
        case kLobbyChatUpdate:
            g_lobbies.emplace(Rd64(e.data), Lobby{});
            break;
        case kSessionRequest:
            g_pendingAccept.emplace(Rd64(e.data), now);
            break;
        case kSessionFail: {
            std::lock_guard<std::mutex> lk(g_mx);
            Log("联机：与 %s 连接失败（错误 %u）", NameOf(Rd64(e.data)).c_str(), e.data[8]);
            break;
        }
        default:
            break;
        }
    }
}

link::Env MakeEnv()
{
    link::Env env;
    env.send = [](u64 to, const link::Bytes& d, bool reliable) {
        return S.send(S.net, to, d.data(), static_cast<std::uint32_t>(d.size()), reliable ? 2 : 0, link::kChannel);
    };
    env.name = [](u64 id) { return NameOf(id); };   // 都在拿着 g_mx 时调
    env.log = [](const std::string& s) { Log("%s", s.c_str()); };
    env.input = [](u64 peer, int, const link::Frame& f, const std::vector<link::Press>& fresh) {
        PeerData& p = g_peers[peer];
        for (const link::Press& pr : fresh) p.feed->Push(pr);
        p.feed->Set(f, ::GetTickCount64());
    };
    env.config = [](u64 peer, const std::string& text) {
        auto c = std::make_shared<Config>();
        std::string err;
        if (!ParseConfig(text, *c, err)) {
            Log("联机：%s 的设置解析失败（%s）", NameOf(peer).c_str(), err.c_str());
            return;
        }
        g_peers[peer].cfg = c;
    };
    return env;
}

DWORD WINAPI Worker(LPVOID)
{
    // 等游戏初始化 Steam
    const ULONGLONG t0 = ::GetTickCount64();
    ULONGLONG seenAt = 0;
    for (;;) {
        if (!g_run.load()) return 0;
        // 每一轮都重新取接口：刚加载时取到的可能是转发层还没填好的空壳（见 EmptyForwarder）。
        // 缺接口也先等着，30 秒后还缺才算真的没有
        bool loaded = false;
        if (HMODULE m = ::GetModuleHandleW(L"steam_api64.dll")) {
            std::string missing;
            loaded = LoadApi(m, missing);
            if (!seenAt) seenAt = ::GetTickCount64();
            if (!loaded && ::GetTickCount64() - seenAt > 30000) {
                Log("联机：Steam 缺少接口 %s，联机操控不可用", missing.c_str());
                return 0;
            }
        }
        if (loaded && S.getUser() != 0) {
            if (!S.oldSdk) {
                S.net = S.netIf();
                S.mm = S.mmIf();
                S.user = S.userIf();
                S.friends = S.friendsIf();
            } else if (void* client = S.client()) {
                // 版本号和游戏本体请求的一样（游戏 exe 里的字符串）
                const int user = S.getUser(), pipe = S.getPipe();
                S.net = S.getNet(client, user, pipe, "SteamNetworking006");
                S.mm = S.getMm(client, user, pipe, "SteamMatchMaking009");
                S.user = S.getUserIf(client, user, pipe, "SteamUser021");
                S.friends = S.getFriends(client, user, pipe, "SteamFriends017");
            }
            if (S.net && S.mm && S.user && S.friends) break;
        }
        if (::GetTickCount64() - t0 > 300000) {
            Log("联机：等待 300 秒仍未取到 Steam 接口（网络 %d、房间 %d、用户 %d、好友 %d），联机操控不可用", S.net ? 1 : 0, S.mm ? 1 : 0,
                S.user ? 1 : 0, S.friends ? 1 : 0);
            return 0;
        }
        ::Sleep(500);
    }
    g_self = S.steamId(S.user);
    for (CallbackObj& cb : g_cbs) S.registerCb(&cb, cb.id);
    {
        LARGE_INTEGER seed;
        ::QueryPerformanceCounter(&seed);
        std::lock_guard<std::mutex> lk(g_mx);
        g_node.reset(new link::Node(MakeEnv(), static_cast<std::uint32_t>(seed.QuadPart ^ (g_self.load() * 2654435761u)) | 1u,
                                    g_version));
        g_node->SetSelf(g_self.load());
        Log("联机：Steam 就绪（%s），本机 %s，通道 %d", S.oldSdk ? "旧版接口" : "新版接口", NameOf(g_self.load()).c_str(),
            link::kChannel);
    }
    g_ready = true;

    HANDLE timer = ::CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /*HIGH_RESOLUTION*/, TIMER_ALL_ACCESS);
    u64 nextRefresh = 0, nextScan = 0;
    std::vector<std::uint8_t> buf(16384);
    int badReads = 0;
    while (g_run.load()) {
        const u64 now = NowUs();
        DrainEvents(now);
        if (now >= nextScan) { ScanFriends(); nextScan = now + 5000000; }
        if (now >= nextRefresh) { RefreshLobbies(now); nextRefresh = now + 1000000; }

        std::uint32_t size = 0;
        for (int k = 0; k < 256 && S.avail(S.net, &size, link::kChannel); ++k) {
            if (size > 1u << 20) size = 1u << 20;
            if (size > buf.size()) buf.resize(size);
            std::uint32_t got = 0;
            u64 from = 0;
            if (!S.read(S.net, buf.data(), static_cast<std::uint32_t>(buf.size()), &got, &from, link::kChannel)) {
                if (badReads++ < 5) Log("联机：读取失败（%u 字节）", size);
                break;
            }
            std::lock_guard<std::mutex> lk(g_mx);
            g_node->OnPacket(from, buf.data(), got, NowUs());
        }
        {
            std::lock_guard<std::mutex> lk(g_mx);
            g_node->Update(NowUs());
        }
        if (timer) {
            LARGE_INTEGER due;
            due.QuadPart = -20000;   // 2 ms
            ::SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
            ::WaitForSingleObject(timer, 50);
        } else {
            ::Sleep(2);
        }
    }
    if (timer) ::CloseHandle(timer);
    return 0;
}

} // namespace

u64 NowUs()
{
    static LARGE_INTEGER f = [] { LARGE_INTEGER x; ::QueryPerformanceFrequency(&x); return x; }();
    LARGE_INTEGER c;
    ::QueryPerformanceCounter(&c);
    return static_cast<u64>(c.QuadPart / f.QuadPart * 1000000 + c.QuadPart % f.QuadPart * 1000000 / f.QuadPart);
}

void Start(const char* version)
{
    if (g_run.exchange(true)) return;
    g_version = version;
    g_thread = ::CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
}

void Shutdown()
{
    g_run = false;
    if (g_thread) {
        ::WaitForSingleObject(g_thread, 1000);
        ::CloseHandle(g_thread);
        g_thread = nullptr;
    }
}

bool Ready() { return g_ready.load(); }
int Others() { return g_others.load(); }
u64 SelfId() { return g_self.load(); }

void SetLocal(const link::State& s, u64 claimStartUs)
{
    if (!g_ready.load()) return;
    std::lock_guard<std::mutex> lk(g_mx);
    g_node->SetLocal(s, claimStartUs);
}

void SetInput(int kind, const link::Frame& f, const std::vector<link::Press>& fresh)
{
    if (!g_ready.load()) return;
    std::lock_guard<std::mutex> lk(g_mx);
    g_node->SetInput(kind, f, fresh, NowUs());
}

void SetConfig(const std::string& text)
{
    if (!g_ready.load()) return;
    std::lock_guard<std::mutex> lk(g_mx);
    g_node->SetConfig(text);
}

void SetRoomBase(const link::Room& base, int rank)
{
    if (!g_ready.load()) return;
    std::lock_guard<std::mutex> lk(g_mx);
    g_node->SetRoomBase(base, rank);
}

void EditRoom(unsigned mask, const link::Room& vals)
{
    if (!g_ready.load()) return;
    std::lock_guard<std::mutex> lk(g_mx);
    g_node->EditRoom(mask, vals);
}

link::RoomView Room()
{
    if (!g_ready.load()) return link::RoomView();
    std::lock_guard<std::mutex> lk(g_mx);
    return g_node->RoomNow();
}

bool LobbyOwner() { return g_lobbyOwner.load(); }

std::string Name(u64 id)
{
    if (!g_ready.load()) return std::string();
    std::lock_guard<std::mutex> lk(g_mx);
    return NameOf(id);
}

std::vector<Peer> Peers()
{
    std::vector<Peer> out;
    if (!g_ready.load()) return out;
    std::lock_guard<std::mutex> lk(g_mx);
    for (const link::PeerView& v : g_node->Peers(NowUs())) {
        Peer p;
        p.id = v.id;
        p.name = NameOf(v.id);
        p.view = v;
        PeerData& d = g_peers[v.id];
        p.cfg = d.cfg;
        p.feed = d.feed;
        out.push_back(p);
    }
    return out;
}

} // namespace netplay
