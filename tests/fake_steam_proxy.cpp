// 假的转发层 steam_api64.dll：有的玩家装的就是这种，原版改名叫 steam_api64_o.dll。
// 导出的函数只有一条 jmp [指针]；指针由它自己去 steam_api64_o.dll 里取。新版 SDK 的四个接口它也导出，
// 但怪猎带的旧版库里没有，指针一直是空的 —— 谁调谁跳到空地址。
// FAKE_PROXY_DELAY：过多少毫秒才把 Steam 的指针填好（0 = 加载时就填好）。编译要加 -Wl,--export-all-symbols
#include <windows.h>

#include <cstdlib>
#include <string>

#define FORWARDS(X)                                                                                                       \
    X(SteamAPI_GetHSteamUser) X(SteamAPI_SteamNetworking_v006) X(SteamAPI_SteamMatchmaking_v009) X(SteamAPI_SteamUser_v020) \
    X(SteamAPI_SteamFriends_v017) X(SteamClient) X(SteamAPI_GetHSteamPipe) X(SteamAPI_ISteamClient_GetISteamNetworking)     \
    X(SteamAPI_ISteamClient_GetISteamMatchmaking) X(SteamAPI_ISteamClient_GetISteamUser)                                    \
    X(SteamAPI_ISteamClient_GetISteamFriends) X(SteamAPI_RegisterCallback) X(SteamAPI_ISteamNetworking_SendP2PPacket)       \
    X(SteamAPI_ISteamNetworking_IsP2PPacketAvailable) X(SteamAPI_ISteamNetworking_ReadP2PPacket)                            \
    X(SteamAPI_ISteamNetworking_AcceptP2PSessionWithUser) X(SteamAPI_ISteamMatchmaking_GetNumLobbyMembers)                  \
    X(SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex) X(SteamAPI_ISteamMatchmaking_GetLobbyOwner)                         \
    X(SteamAPI_ISteamUser_GetSteamID) X(SteamAPI_ISteamFriends_GetFriendCount) X(SteamAPI_ISteamFriends_GetFriendByIndex)   \
    X(SteamAPI_ISteamFriends_GetFriendGamePlayed) X(SteamAPI_ISteamFriends_GetFriendPersonaName) X(FakeEnterLobby)          \
    X(FakeRunCallbacks)

#define DEFINE(n)                      \
    extern "C" { void* p_##n = nullptr; } \
    __asm__(".text\n.globl " #n "\n" #n ":\n\trex.W jmp *p_" #n "(%rip)\n\tint3\n");
FORWARDS(DEFINE)

static HMODULE g_real = nullptr;

static void Fill(bool fake)   // fake：测试宿主自己用的两个函数，一加载就要能用
{
#define FILL(n) \
    if ((std::string(#n).compare(0, 4, "Fake") == 0) == fake) p_##n = reinterpret_cast<void*>(::GetProcAddress(g_real, #n));
    FORWARDS(FILL)
}
static DWORD WINAPI Later(LPVOID ms)
{
    ::Sleep(static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(ms)));
    Fill(false);
    return 0;
}

BOOL APIENTRY DllMain(HMODULE self, DWORD reason, LPVOID)
{
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    wchar_t path[MAX_PATH] = {};
    ::GetModuleFileNameW(self, path, MAX_PATH);
    std::wstring p = path;
    g_real = ::LoadLibraryW((p.substr(0, p.find_last_of(L'\\') + 1) + L"steam_api64_o.dll").c_str());
    if (!g_real) return FALSE;
    Fill(true);
    const char* v = std::getenv("FAKE_PROXY_DELAY");
    const int ms = v ? std::atoi(v) : 0;
    if (ms <= 0) Fill(false);
    else if (HANDLE h = ::CreateThread(nullptr, 0, Later, reinterpret_cast<LPVOID>(static_cast<ULONG_PTR>(ms)), 0, nullptr)) ::CloseHandle(h);
    return TRUE;
}
