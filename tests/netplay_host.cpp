// 联机操控的本机联调：netplay_host <目录> <秒数> <甲|乙>
// 目录里放假的 steam_api64.dll（见 fake_steam.cpp），身份由 FAKE_* 环境变量给。
// 主线程当「游戏线程」：16 ms 分发一次回调、交一帧本机的状态和操作给 netplay，2 秒后进房间。
//   甲：3 秒起操控金狮子，一直到结束
//   乙：3 秒起操控黑龙；10 秒起改成操控金狮子（比甲晚，应当两边都算归甲）
// 两边每 250 ms 按一次键，按住的状态里带帧号；结束时打印收到多少、对方的设置有没有解析出来
#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include "config.h"
#include "link.h"
#include "netplay.h"

// ---- 日志：打到控制台（插件里的 log.cpp 要游戏）----
void LogInit(const std::wstring&) {}
void Log(const char* fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    std::printf("[%6llu] %s\n", (unsigned long long)(netplay::NowUs() / 1000), buf);
    std::fflush(stdout);
}
void Chat(const std::string& s) { Log("聊天：%s", s.c_str()); }
void FlushChat() {}
std::string LastChat(unsigned long long) { return {}; }
std::string ToUtf8(const std::wstring& w)
{
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
std::wstring ToWide(const std::string& s)
{
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

static const char* KName(int k) { return k < 0 ? "无" : KindName(k); }

int wmain(int argc, wchar_t** argv)
{
    ::SetConsoleOutputCP(CP_UTF8);
    if (argc < 4) return 2;
    const std::wstring dir = argv[1];
    const int seconds = _wtoi(argv[2]);
    const bool isA = std::wstring(argv[3]) == L"甲";
    HMODULE steam = ::LoadLibraryW((dir + L"\\steam_api64.dll").c_str());
    if (!steam) { std::printf("加载假 Steam 失败\n"); return 1; }
    auto run = reinterpret_cast<void (*)()>(::GetProcAddress(steam, "FakeRunCallbacks"));
    auto enter = reinterpret_cast<void (*)()>(::GetProcAddress(steam, "FakeEnterLobby"));

    netplay::Start("2.0");

    // 两边的设置不一样：甲把出招表的显示改掉，用来认出收到的是谁的
    Config mine = DefaultConfig();
    mine.hideHunter = isA;
    const std::string myText = ConfigText(mine);

    const ULONGLONG t0 = ::GetTickCount64();
    bool entered = false;
    int claim = -1;
    std::uint16_t claimId = 0;
    std::uint64_t claimStart = 0;
    unsigned frameNo = 0, sentPress = 0;
    ULONGLONG nextPress = 0, nextPrint = 0;
    unsigned gotPress = 0, lastHeld = 0;
    int heldOk = 0, heldBad = 0;
    std::map<int, std::uint64_t> lastOwner;
    bool cfgSeen = false, cfgRight = false;

    while (::GetTickCount64() - t0 < (ULONGLONG)seconds * 1000) {
        const ULONGLONG ms = ::GetTickCount64() - t0;
        if (!entered && ms > 2000) { enter(); entered = true; }
        run();
        ++frameNo;

        // 本机的认领
        int want = -1;
        if (ms >= 3000) want = isA ? kKindRajang : (ms >= 10000 ? kKindRajang : kKindFatalis);
        if (want != claim) {
            claim = want;
            ++claimId;
            claimStart = netplay::NowUs();
            Log("本机：开始操控%s", KName(claim));
        }
        if (netplay::Ready()) {
            link::Frame f;
            f.held = claim >= 0 ? frameNo : 0;
            f.lx = 0.5f;
            f.hasCam = true;
            f.camYaw = 90;
            std::vector<link::Press> fresh;
            if (claim >= 0 && ms >= nextPress) {
                link::Press p;
                p.pad = 0x1000;
                p.keys.set(0x20);
                fresh.push_back(p);
                ++sentPress;
                nextPress = ms + 250;
            }
            netplay::SetInput(claim, f, fresh);
            if (claim >= 0) netplay::SetConfig(myText);
            link::State st;
            st.claim = claim;
            st.claimId = claimId;
            st.monType = claim == kKindRajang ? 92 : claim == kKindFatalis ? 101 : 0;
            st.hide = mine.hideHunter;
            st.hasPos = true;
            st.pos[0] = isA ? 100.f : 200.f;
            netplay::SetLocal(st, claimStart);

            // 队友
            std::vector<link::PeerView> views;
            for (const netplay::Peer& p : netplay::Peers()) {
                views.push_back(p.view);
                if (p.cfg && !cfgSeen) {
                    cfgSeen = true;
                    cfgRight = p.cfg->hideHunter == !isA;
                    Log("本机：收到 %s 的设置（隐藏猎人 = %d）", p.name.c_str(), p.cfg->hideHunter ? 1 : 0);
                }
                if (p.feed) {
                    const Feed::Taken t = p.feed->Take(::GetTickCount64(), 500);
                    if (t.pressed & 0x1000) ++gotPress;
                    if (t.fresh && t.frame.held) {
                        if (t.frame.held >= lastHeld) ++heldOk; else ++heldBad;
                        lastHeld = t.frame.held;
                    }
                }
            }
            for (int k = 0; k < 2; ++k) {
                const std::uint64_t o = link::Owner(k, netplay::SelfId(), claim, claimStart, views);
                if (lastOwner[k] != o) {
                    Log("本机：%s 归 %s", KName(k), o == 0 ? "没人" : o == netplay::SelfId() ? "我" : "对方");
                    lastOwner[k] = o;
                }
            }
            if (ms >= nextPrint) {
                for (const link::PeerView& v : views)
                    Log("本机：对方 %llX 在场=%d 版本=%s 认领=%s 已%u ms 设置=%d", (unsigned long long)v.id, v.present ? 1 : 0,
                        v.version.c_str(), KName(v.haveState ? v.st.claim : -1), v.st.claimAgeMs, v.haveConfig ? 1 : 0);
                nextPrint = ms + 2000;
            }
        }
        ::Sleep(16);
    }
    const std::uint64_t self = netplay::SelfId();
    std::printf("结果 %s：发出按键 %u 次，收到对方按键 %u 次；按住状态顺序对 %d 次、倒退 %d 次；对方设置 %s；"
                "最后 金狮子归%s、黑龙归%s\n",
                isA ? "甲" : "乙", sentPress, gotPress, heldOk, heldBad, cfgSeen ? (cfgRight ? "收到且对" : "收到但不对") : "没收到",
                lastOwner[kKindRajang] == 0 ? "没人" : lastOwner[kKindRajang] == self ? "我" : "对方",
                lastOwner[kKindFatalis] == 0 ? "没人" : lastOwner[kKindFatalis] == self ? "我" : "对方");
    std::fflush(stdout);
    ::ExitProcess(0);
}
