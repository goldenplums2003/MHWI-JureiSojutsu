// game::Reader 的测试：能读的读得到、读不了的不读（空指针、未提交、禁止访问、跨出区域），
// 并且同一块内存只调一次 VirtualQuery 的效果：模拟扫怪物表，比逐个 Readable 快得多
#include "../src/game.h"

#include <windows.h>
#include <cstdio>
#include <cstring>

static int g_fail = 0;
#define CHECK(c, ...) do { if (c) { std::printf("  ok   "); } else { std::printf("  FAIL "); ++g_fail; } std::printf(__VA_ARGS__); std::printf("\n"); } while (0)

int main()
{
    std::printf("==> reader_test\n");
    // 两页可读写 + 一页禁止访问 + 一页只保留不提交
    auto* base = static_cast<std::uint8_t*>(::VirtualAlloc(nullptr, 0x4000, MEM_RESERVE, PAGE_NOACCESS));
    ::VirtualAlloc(base, 0x3000, MEM_COMMIT, PAGE_READWRITE);
    DWORD old = 0;
    ::VirtualProtect(base + 0x2000, 0x1000, PAGE_NOACCESS, &old);
    const std::uintptr_t a = reinterpret_cast<std::uintptr_t>(base);
    std::uint64_t v = 0x1122334455667788ull;
    std::memcpy(base + 0x10, &v, 8);
    std::memcpy(base + 0x1ff8, &v, 8);

    game::Reader rd;
    CHECK(rd.Rd<std::uint64_t>(a + 0x10) == v, "读得到第一页");
    CHECK(rd.Rd<std::uint64_t>(a + 0x1ff8) == v, "读得到第二页末尾（同一区域，走缓存）");
    CHECK(!rd.Ok(a + 0x1ffc, 8), "跨进禁止访问页的不读");
    CHECK(!rd.Ok(a + 0x2000, 1), "禁止访问页不读");
    CHECK(!rd.Ok(a + 0x3000, 1), "未提交页不读");
    CHECK(rd.Rd<std::uint64_t>(a + 0x2000) == 0, "读不了的返回 0");
    volatile std::uintptr_t low = 0x8;   // 运行时的值：常量地址会让编译器报越界警告
    CHECK(rd.P(0) == 0 && rd.P(low) == 0, "空指针附近不读");
    CHECK(rd.Rd<std::uint64_t>(a + 0x10) == v, "查过禁止访问页之后，原来的区域照样读得到");

    // 模拟扫怪物表：128 格指针，指向 40 个对象，每个对象再读两处
    auto* heap = static_cast<std::uint8_t*>(::VirtualAlloc(nullptr, 0x200000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    auto* table = reinterpret_cast<std::uintptr_t*>(heap);
    for (int i = 0; i < 40; ++i) table[i * 3] = reinterpret_cast<std::uintptr_t>(heap + 0x10000 + i * 0x8000);
    LARGE_INTEGER f, t0, t1, t2;
    ::QueryPerformanceFrequency(&f);
    const int rounds = 200;
    std::uintptr_t sumA = 0, sumB = 0;
    ::QueryPerformanceCounter(&t0);
    for (int r = 0; r < rounds; ++r)
        for (int i = 0; i < 128; ++i) {
            const std::uintptr_t c = game::P(reinterpret_cast<std::uintptr_t>(&table[i]));
            sumA += c ? game::P(c + 0x138) + game::Rd<std::uint32_t>(c + 0x1000) : 0;
        }
    ::QueryPerformanceCounter(&t1);
    for (int r = 0; r < rounds; ++r) {
        game::Reader s;
        for (int i = 0; i < 128; ++i) {
            const std::uintptr_t c = s.P(reinterpret_cast<std::uintptr_t>(&table[i]));
            sumB += c ? s.P(c + 0x138) + s.Rd<std::uint32_t>(c + 0x1000) : 0;
        }
    }
    ::QueryPerformanceCounter(&t2);
    const double msA = (t1.QuadPart - t0.QuadPart) * 1000.0 / f.QuadPart / rounds;
    const double msB = (t2.QuadPart - t1.QuadPart) * 1000.0 / f.QuadPart / rounds;
    CHECK(sumA == sumB, "两种读法结果一致");
    CHECK(msB * 5 < msA, "扫一遍：逐个查 %.3f ms，Reader %.3f ms", msA, msB);

    std::printf(g_fail ? "%d 项失败\n" : "全部通过（0 项失败）\n", g_fail);
    return g_fail ? 1 : 0;
}
