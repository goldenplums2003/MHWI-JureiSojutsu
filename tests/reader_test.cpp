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

    // 读不了的区域也记住：沿链表走时大量读到这种地方，以前每读一次问一次系统
    {
        game::Reader nr;
        auto* res = static_cast<std::uint8_t*>(::VirtualAlloc(nullptr, 0x100000, MEM_RESERVE, PAGE_NOACCESS));
        const std::uintptr_t r0 = reinterpret_cast<std::uintptr_t>(res);
        std::uintptr_t got = 0;
        for (int i = 0; i < 200; ++i) got |= nr.P(r0 + i * 0x1000);
        CHECK(got == 0 && nr.queries == 1, "只保留未提交的一块：读 200 处都不读，问系统 %d 次", nr.queries);
        // 32 块可读区域轮流读两遍：第二遍都在缓存里
        std::uint8_t* blocks[32];
        for (auto*& b : blocks) {
            b = static_cast<std::uint8_t*>(::VirtualAlloc(nullptr, 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
            b[8] = 7;
        }
        game::Reader cr;
        int sum = 0;
        for (int round = 0; round < 2; ++round)
            for (auto* b : blocks) sum += cr.Rd<std::uint8_t>(reinterpret_cast<std::uintptr_t>(b) + 8);
        CHECK(sum == 7 * 64 && cr.queries == 32, "32 块轮流读两遍：问系统 %d 次", cr.queries);
        CHECK(cr.Rd<std::uint8_t>(r0) == 0 && cr.Rd<std::uint8_t>(reinterpret_cast<std::uintptr_t>(blocks[0]) + 8) == 7,
              "读过不能读的地方之后，能读的照样读得到");
        for (auto* b : blocks) ::VirtualFree(b, 0, MEM_RELEASE);
        ::VirtualFree(res, 0, MEM_RELEASE);
    }

    // 场地灯光：假的 sLightLinker + rLightLinker（12-06 游戏里实测 st417：槽 0、条目数 6，煌黑龙转冰切到第 8 套）
    {
        auto* mem = static_cast<std::uint8_t*>(::VirtualAlloc(nullptr, 0x2000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        const std::uintptr_t linker = reinterpret_cast<std::uintptr_t>(mem);
        const std::uintptr_t res = linker + 0x1000;
        auto put32 = [](std::uintptr_t at, std::uint32_t x) { std::memcpy(reinterpret_cast<void*>(at), &x, 4); };
        auto putP = [](std::uintptr_t at, std::uintptr_t x) { std::memcpy(reinterpret_cast<void*>(at), &x, 8); };
        put32(res + game::kLightLinkCount, 6);
        put32(linker + game::kLightSlot, 0);
        putP(linker + game::kLightLinks, res);
        game::Reader lr;
        const long long n = game::LightSetCount(lr, linker);
        CHECK(n == 6, "灯光：槽 0 读到 6 套（%lld）", n);
        CHECK(!game::LightSetMissing(3, n) && !game::LightSetMissing(0, n) && !game::LightSetMissing(5, n), "灯光：火属性的 3 / 0 和最后一套 5 照常切");
        CHECK(game::LightSetMissing(8, n) && game::LightSetMissing(10, n) && game::LightSetMissing(7, n) &&
                  game::LightSetMissing(9, n) && game::LightSetMissing(6, n),
              "灯光：冰 8 / 10、龙 7 / 9、刚好越界的 6 不切");
        // 换到槽 2（虚黑城 11 套），冰、龙都在
        put32(linker + game::kLightSlot, 2);
        putP(linker + game::kLightLinks + 2 * game::kLightLinkStride, res + 0x100);
        put32(res + 0x100 + game::kLightLinkCount, 11);
        game::Reader lr2;
        const long long n2 = game::LightSetCount(lr2, linker);
        CHECK(n2 == 11 && !game::LightSetMissing(8, n2) && !game::LightSetMissing(10, n2) && game::LightSetMissing(11, n2),
              "灯光：11 套的场地冰、龙照常切（%lld）", n2);
        // 读不准的一律放行
        putP(linker + game::kLightLinks + 2 * game::kLightLinkStride, 0);
        game::Reader lr3;
        CHECK(game::LightSetCount(lr3, linker) == -1 && !game::LightSetMissing(8, -1), "灯光：文件没加载时放行");
        put32(linker + game::kLightSlot, 5);
        game::Reader lr4;
        CHECK(game::LightSetCount(lr4, linker) == -1, "灯光：槽号越界时放行");
        put32(linker + game::kLightSlot, 0xFFFFFFFFu);
        game::Reader lr5;
        CHECK(game::LightSetCount(lr5, linker) == -1, "灯光：槽号为负时放行");
        putP(linker + game::kLightLinks + 2 * game::kLightLinkStride, a + 0x2000 - game::kLightLinkCount);   // 指向禁止访问页
        put32(linker + game::kLightSlot, 2);
        game::Reader lr6;
        CHECK(game::LightSetCount(lr6, linker) == -1, "灯光：文件指针读不了时放行");
        game::Reader lr7;
        CHECK(game::LightSetCount(lr7, 0) == -1, "灯光：管理器为空时放行");
        ::VirtualFree(mem, 0, MEM_RELEASE);
    }

    std::printf(g_fail ? "%d 项失败\n" : "全部通过（0 项失败）\n", g_fail);
    return g_fail ? 1 : 0;
}
