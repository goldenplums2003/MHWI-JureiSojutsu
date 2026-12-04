// 联机通道测试的本机联调：nettest_host <目录> <秒数>
// 目录里放假的 steam_api64.dll 和 JureiNetTest.dll；身份由 FAKE_* 环境变量给（见 fake_steam.cpp）
// 主线程当「游戏线程」：16 ms 分发一次回调，2 秒后进房间
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <string>

int wmain(int argc, wchar_t** argv)
{
    if (argc < 3) return 2;
    const std::wstring dir = argv[1];
    const int seconds = _wtoi(argv[2]);
    HMODULE steam = ::LoadLibraryW((dir + L"\\steam_api64.dll").c_str());
    if (!steam) { std::printf("加载假 Steam 失败\n"); return 1; }
    auto run = reinterpret_cast<void (*)()>(::GetProcAddress(steam, "FakeRunCallbacks"));
    auto enter = reinterpret_cast<void (*)()>(::GetProcAddress(steam, "FakeEnterLobby"));
    if (!::LoadLibraryW((dir + L"\\JureiNetTest.dll").c_str())) { std::printf("加载插件失败\n"); return 1; }
    const ULONGLONG t0 = ::GetTickCount64();
    bool entered = false;
    while (::GetTickCount64() - t0 < (ULONGLONG)seconds * 1000) {
        if (!entered && ::GetTickCount64() - t0 > 2000) { enter(); entered = true; }
        run();
        ::Sleep(16);
    }
    std::fflush(stdout);
    ::ExitProcess(0);
}
