// InstallEntryHook 的测试：在本进程里摆一段和游戏一样的函数开头（push rbx ; push rsi ; push rdi ; sub rsp,40 ...），
// 挂上「先判断」钩子，看跳过时返回值对不对、不跳过时原函数照常跑、参数拿得到。
#include "../src/hook.h"

#include <windows.h>
#include <cstdio>
#include <cstring>
#include <vector>

static int g_fail = 0;
#define CHECK(c, ...) do { if (c) { std::printf("  ok   "); } else { std::printf("  FAIL "); ++g_fail; } std::printf(__VA_ARGS__); std::printf("\n"); } while (0)

static std::uint64_t g_seenRcx = 0;
static bool g_skip = false;

static int (*g_origA)() = nullptr;
static int (*g_origB)() = nullptr;
static int DetourA() { return g_origA() + 1; }
static int DetourB() { return g_origB() * 2; }

static bool Handler(hook::Ctx* c)
{
    g_seenRcx = c->rcx;
    if (!g_skip) return false;
    c->rax = 0x1234;
    return true;
}

int main()
{
    // 函数：push rbx ; push rsi ; push rdi ; sub rsp,40 ; lea rax,[rcx+1] ; add rsp,40 ; pop rdi ; pop rsi ; pop rbx ; ret
    static const std::uint8_t code[] = {0x40, 0x53, 0x56, 0x57, 0x48, 0x83, 0xEC, 0x40, 0x48, 0x8D, 0x41, 0x01,
                                        0x48, 0x83, 0xC4, 0x40, 0x5F, 0x5E, 0x5B, 0xC3};
    auto* fn = static_cast<std::uint8_t*>(::VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    std::memcpy(fn, code, sizeof(code));
    const std::uintptr_t lo = reinterpret_cast<std::uintptr_t>(fn);
    CHECK(hook::InitArena(lo, lo + 0x1000), "arena");
    std::vector<std::uint8_t> disp;
    const std::size_t len = hook::CopyPrologue(lo, 5, disp);
    CHECK(len == 8, "函数开头搬 8 字节（%zu）", len);
    CHECK(hook::InstallEntryHook(lo, len, Handler, disp.data(), disp.size()), "装钩子");

    using F = std::uint64_t (*)(std::uint64_t);
    F f = reinterpret_cast<F>(fn);
    g_skip = false;
    const std::uint64_t r1 = f(41);
    CHECK(r1 == 42 && g_seenRcx == 41, "不跳过：原函数照常执行（%llu），参数拿得到", (unsigned long long)r1);
    g_skip = true;
    const std::uint64_t r2 = f(7);
    CHECK(r2 == 0x1234 && g_seenRcx == 7, "跳过：直接返回 handler 给的值（%llx）", (unsigned long long)r2);
    g_skip = false;
    const std::uint64_t r3 = f(99);
    CHECK(r3 == 100, "之后再调照常（%llu）", (unsigned long long)r3);
    for (int i = 0; i < 100000; ++i) { g_skip = (i & 1); f(i); }
    CHECK(true, "交替调用十万次，栈没坏");

    // 游戏里要挂的几处函数开头（从运行中的游戏内存里读出来的原始字节）
    struct Site { const char* name; std::vector<std::uint8_t> bytes; std::size_t want; };
    const Site sites[] = {
        {"LaunchAction", {0x89, 0x54, 0x24, 0x10, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9}, 5},
        {"sMhMain::move", {0x40, 0x53, 0x48, 0x81, 0xEC, 0x80, 0x00, 0x00, 0x00, 0x48, 0x8B, 0xD9}, 9},
        {"cThinkEm::update", {0x40, 0x53, 0x56, 0x57, 0x48, 0x83, 0xEC, 0x40, 0x48, 0x8B, 0x79, 0x08}, 8},
        // 猎人受击：+0xB 处是 LuaEngine 的跳转，只能搬前两条（11 字节）
        {"猎人受击", {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x89, 0x58, 0x76, 0x00, 0x00, 0xE9, 0x91, 0xF6, 0x06, 0xFE}, 11},
    };
    for (const Site& s : sites) {
        std::memcpy(fn + 0x200, s.bytes.data(), s.bytes.size());
        std::vector<std::uint8_t> d;
        const std::size_t n = hook::CopyPrologue(lo + 0x200, 5, d);
        CHECK(n == s.want && d.size() == n, "%s 开头搬 %zu 字节（应为 %zu）", s.name, n, s.want);
    }

    // 别的模组用 jmp [rip+0] + 8 字节地址（14 字节绝对跳转）先挂过的开头：接着走它的钩子
    {
        std::uint8_t* g = fn + 0x500;
        std::uint8_t* other = fn + 0x580;   // 别人的钩子：mov eax,77 ; ret
        const std::uint8_t ob[] = {0xB8, 77, 0, 0, 0, 0xC3};
        std::memcpy(other, ob, sizeof(ob));
        const std::uint8_t jb[] = {0xFF, 0x25, 0, 0, 0, 0};
        std::memcpy(g, jb, sizeof(jb));
        const std::uint64_t to = reinterpret_cast<std::uint64_t>(other);
        std::memcpy(g + 6, &to, 8);
        std::vector<std::uint8_t> d;
        const std::size_t n = hook::CopyPrologue(lo + 0x500, 5, d);
        CHECK(n == 6, "开头是别人的 jmp [rip+0]：搬 6 字节（%zu）", n);
        g_skip = false;
        g_seenRcx = 0;
        CHECK(n && hook::InstallEntryHook(lo + 0x500, n, Handler, d.data(), d.size()), "挂在别人的绝对跳转上");
        using H = std::uint64_t (*)(std::uint64_t);
        const std::uint64_t r = reinterpret_cast<H>(g)(5);
        CHECK(r == 77 && g_seenRcx == 5, "先走自己的判断，再走别人的钩子（%llu）", (unsigned long long)r);
        const std::string desc = hook::Describe(lo + 0x500);
        CHECK(desc.find("E9") != std::string::npos && desc.find("跳到") != std::string::npos, "失败日志能写出开头字节和跳转目标");
    }

    // SharpPluginLoader（Reloaded.Hooks）先挂过的开头：jmp [绝对地址]，指针放在低 2GB（12-24 LaunchAction 就是这样装不上）
    {
        std::uint8_t* slot = nullptr;
        for (std::uintptr_t a = 0x10000000; a < 0x70000000 && !slot; a += 0x10000)
            slot = static_cast<std::uint8_t*>(::VirtualAlloc(reinterpret_cast<void*>(a), 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        CHECK(slot, "低 2GB 要到一页");
        std::uint8_t* g = fn + 0x600;
        std::uint8_t* other = fn + 0x680;   // 别人的钩子：mov eax,88 ; ret
        const std::uint8_t ob[] = {0xB8, 88, 0, 0, 0, 0xC3};
        std::memcpy(other, ob, sizeof(ob));
        const std::uint64_t to = reinterpret_cast<std::uint64_t>(other);
        std::memcpy(slot + 0x58, &to, 8);
        std::uint8_t jb[] = {0xFF, 0x24, 0x25, 0, 0, 0, 0, 0x90, 0x90, 0x48, 0x8B, 0xD9};
        const std::uint32_t at = (std::uint32_t)reinterpret_cast<std::uintptr_t>(slot + 0x58);
        std::memcpy(jb + 3, &at, 4);
        std::memcpy(g, jb, sizeof(jb));
        std::vector<std::uint8_t> d;
        const std::size_t n = hook::CopyPrologue(lo + 0x600, 5, d);
        CHECK(n == 7, "开头是 jmp [绝对地址]：搬 7 字节（%zu）", n);
        g_skip = false;
        g_seenRcx = 0;
        CHECK(n && hook::InstallEntryHook(lo + 0x600, n, Handler, d.data(), d.size()), "挂在 SharpPluginLoader 的跳转上");
        using H = std::uint64_t (*)(std::uint64_t);
        const std::uint64_t r = reinterpret_cast<H>(g)(5);
        CHECK(r == 88 && g_seenRcx == 5, "先走自己的判断，再走它的钩子（%llu）", (unsigned long long)r);
        g_skip = true;
        CHECK(reinterpret_cast<H>(g)(6) == 0x1234, "跳过时不走它的钩子");
        g_skip = false;
    }

    // InstallDetour：开头带 RIP 相对 lea 的函数（游戏里自由任务计数那个就是这样）
    //   xor eax,eax ; lea rcx,[rip+data] ; mov eax,[rcx] ; ret      data = 1234
    {
        std::uint8_t* g = fn + 0x300;
        const std::uint8_t body[] = {0x33, 0xC0, 0x48, 0x8D, 0x0D, 0, 0, 0, 0, 0x8B, 0x01, 0xC3};
        std::memcpy(g, body, sizeof(body));
        const std::int32_t rel = (std::int32_t)((fn + 0x380) - (g + 9));
        std::memcpy(g + 5, &rel, 4);
        const std::int32_t data = 1234;
        std::memcpy(fn + 0x380, &data, 4);
        using G = int (*)();
        G call = reinterpret_cast<G>(g);
        CHECK(call() == 1234, "改道前原函数返回 1234");
        CHECK(hook::InstallDetour(lo + 0x300, reinterpret_cast<const void*>(&DetourA),
                                  reinterpret_cast<void**>(&g_origA)), "改道（开头带 RIP 相对寻址）");
        CHECK(g[0] == 0xE9, "开头换成了 jmp");
        CHECK(g_origA() == 1234, "原函数（搬走的开头 + 跳回）照常返回 %d", g_origA());
        CHECK(call() == 1235, "调函数走 detour（%d）", call());
        CHECK(hook::InstallDetour(lo + 0x300, reinterpret_cast<const void*>(&DetourB),
                                  reinterpret_cast<void**>(&g_origB)), "同一处再改道一次（开头已是别人的 jmp）");
        CHECK(call() == 2470, "两层 detour 串起来（%d）", call());
    }

    // InstallBranchHook：照游戏伤害结算里「钳 1 血」那串判断摆一段，handler 返回 true 时跳过判断
    //   push rsi ; mov rsi,rcx ; mov eax,1
    //   site: mov rcx,[rsi+8] ; test byte [rcx+0x10],0x30 ; jne clamp ; mov eax,2 ; jmp done
    //   clamp: mov eax,3
    //   done:  pop rsi ; ret
    {
        std::uint8_t* g = fn + 0x400;
        const std::uint8_t body[] = {0x56, 0x48, 0x8B, 0xF1, 0xB8, 0x01, 0x00, 0x00, 0x00,
                                     0x48, 0x8B, 0x4E, 0x08, 0xF6, 0x41, 0x10, 0x30, 0x75, 0x07,
                                     0xB8, 0x02, 0x00, 0x00, 0x00, 0xEB, 0x05,
                                     0xB8, 0x03, 0x00, 0x00, 0x00,
                                     0x5E, 0xC3};
        std::memcpy(g, body, sizeof(body));
        static const std::uint8_t disp2[] = {0x48, 0x8B, 0x4E, 0x08, 0xF6, 0x41, 0x10, 0x30};
        static std::uint64_t seenRsi = 0;
        static bool branch = false;
        hook::SkipHandler h = [](hook::Ctx* c) { seenRsi = c->rsi; return branch; };
        CHECK(hook::InstallBranchHook(lo + 0x409, sizeof(disp2), h, disp2, sizeof(disp2), lo + 0x41F), "装改道钩子");
        std::uint8_t q[0x20] = {};
        struct { std::uint64_t pad; std::uint8_t* q; } s{0, q};
        using B = int (*)(void*);
        B call = reinterpret_cast<B>(g);
        q[0x10] = 0x10;
        CHECK(call(&s) == 3 && seenRsi == reinterpret_cast<std::uint64_t>(&s), "不改道：判断照常命中（返回 3），rsi 拿得到");
        q[0x10] = 0;
        CHECK(call(&s) == 2, "不改道：判断照常不命中（返回 2）");
        branch = true;
        q[0x10] = 0x10;
        CHECK(call(&s) == 1, "改道：跳过判断，寄存器原样（返回 1）");
        for (int i = 0; i < 100000; ++i) { branch = (i & 1); call(&s); }
        branch = false;
        CHECK(call(&s) == 3, "交替十万次后照常");
    }

    // FindBits：按位特征码
    {
        const std::uint8_t buf[] = {0x90, 0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x90, 0x4C, 0x89, 0x74, 0x24, 0x08, 0x56};
        const auto u = reinterpret_cast<std::uintptr_t>(buf);
        auto h = hook::FindBits(u, sizeof(buf), "01001... 10001001 01...100 ..100100 00001000 0101....");
        CHECK(h.size() == 2 && h[0] == u + 1 && h[1] == u + 8, "按位特征码找到两处（%zu）", h.size());
        h = hook::FindBits(u, sizeof(buf), "01001000 10001001 01011100 00100100 00001000 01010111");
        CHECK(h.size() == 1 && h[0] == u + 1, "全确定的特征码找到一处");
        h = hook::FindBits(u, sizeof(buf), "........ ........ 00001000 01010110");
        CHECK(h.size() == 1 && h[0] == u + 10, "前面全是不管的位也能找（%zu）", h.size());
        CHECK(hook::FindBits(u, sizeof(buf), "0100100").empty(), "不足 8 位的特征码不算");
    }

    // 别的插件同时在改同一页（用老写法：改成可写 → 写 → 还原成只读）：我们不能崩，也不能把它弄崩，写进去的要对
    {
        static std::uintptr_t* pg = static_cast<std::uintptr_t*>(::VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        static volatile LONG stop = 0, rivals = 0, torn = 0;
        static const std::uintptr_t kA = 0x1111111111111111ull, kB = 0x2222222222222222ull;
        pg[0] = kA;
        DWORD old = 0;
        ::VirtualProtect(pg, 4096, PAGE_READONLY, &old);
        HANDLE th[2];
        th[0] = ::CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
            while (!stop) {
                DWORD o = 0, t = 0;
                if (!::VirtualProtect(pg + 64, 8, PAGE_EXECUTE_READWRITE, &o)) continue;
                *const_cast<volatile std::uintptr_t*>(pg + 64) = (std::uintptr_t)rivals;
                ::VirtualProtect(pg + 64, 8, o, &t);
                ::InterlockedIncrement(&rivals);
            }
            return 0;
        }, nullptr, 0, nullptr);
        th[1] = ::CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
            while (!stop) {
                const std::uintptr_t v = *const_cast<volatile std::uintptr_t*>(pg);
                if (v != kA && v != kB) ::InterlockedIncrement(&torn);
            }
            return 0;
        }, nullptr, 0, nullptr);
        while (!rivals) ::Sleep(0);
        int bad = 0;
        for (int i = 0; i < 50000; ++i) {
            const std::uintptr_t v = (i & 1) ? kA : kB;
            if (!hook::WriteMem(reinterpret_cast<std::uintptr_t>(pg), &v, 8) || pg[0] != v) ++bad;
        }
        stop = 1;
        ::WaitForMultipleObjects(2, th, TRUE, 5000);
        const long other = rivals, half = torn;
        CHECK(bad == 0 && other > 100, "和别的插件抢同一页写 5 万次：没崩，都写对了（错 %d 次，对方写了 %ld 次）", bad, other);
        CHECK(half == 0, "别的线程没读到半截指针（%ld 次）", half);
    }

    std::printf("\n%s（%d 项失败）\n", g_fail ? "有失败" : "全部通过", g_fail);
    return g_fail ? 1 : 0;
}
