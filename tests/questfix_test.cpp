// QuestLoaderFix 的离线测试：拿 15.23 的内存镜像（gamedata/mhw_1523.img，不进仓库，没有就跳过）
//   1. 特征码找到的 10 个地址和手工核对过的一致（运行中的游戏里 QuestLoader 的 MinHook 跳板也指向这些地址）
//   2. 9 处函数开头原样摆进本进程，InstallDetour 都能挂上；RIP 相对寻址搬走后仍指向原来的地方
#include "../questfix/locate.h"
#include "../src/hook.h"

#include <windows.h>
#include <cstdio>
#include <cstring>
#include <vector>

static int g_fail = 0;
#define CHECK(c, ...) do { if (c) { std::printf("  ok   "); } else { std::printf("  FAIL "); ++g_fail; } std::printf(__VA_ARGS__); std::printf("\n"); } while (0)

static int Dummy() { return 0; }

int main(int argc, char** argv)
{
    const char* path = argc > 1 ? argv[1] : "gamedata/mhw_1523.img";
    FILE* f = std::fopen(path, "rb");
    if (!f) {
        std::printf("  跳过：没有 %s\n", path);
        return 0;
    }
    std::fseek(f, 0, SEEK_END);
    std::vector<std::uint8_t> img((std::size_t)std::ftell(f));
    std::fseek(f, 0, SEEK_SET);
    const bool read = std::fread(img.data(), 1, img.size(), f) == img.size();
    std::fclose(f);
    CHECK(read, "读入镜像 %zu 字节", img.size());

    const std::uintptr_t kBase = 0x140000000;
    const auto mod = reinterpret_cast<std::uintptr_t>(img.data());
    std::uintptr_t text = 0;
    std::size_t len = 0;
    CHECK(hook::TextRange(mod, text, len), ".text 0x%llX 字节", (unsigned long long)len);

    qfix::Targets t;
    std::string err;
    const bool ok = qfix::Locate(reinterpret_cast<const std::uint8_t*>(text), len, kBase + (text - mod), t, err);
    CHECK(ok, "特征码全部唯一命中%s", ok ? "" : ("：" + err).c_str());
    struct Want { const char* name; std::uintptr_t got, want; };
    const Want wants[] = {
        {"star_category_check", t.starCategory, 0x140f2c320}, {"is_master_rank", t.isMasterRank, 0x141976110},
        {"get_category", t.getCategory, 0x1419751b0},         {"increase_capacity", t.increaseCapacity, 0x140249b70},
        {"check_complete", t.checkComplete, 0x14134ef50},     {"check_progress", t.checkProgress, 0x14134efe0},
        {"optional_count", t.optionalCount, 0x141355c50},     {"optional_at", t.optionalAt, 0x141355c40},
        {"quest_no_list", t.questNoList, 0x140478a20},        {"load_quest_data", t.questData, 0x141a10170},
    };
    for (const Want& w : wants)
        CHECK(w.got == w.want, "%-20s 0x%llX", w.name, (unsigned long long)w.got);

    // 9 处开头摆进一页可执行内存，各挂一次
    auto* page = static_cast<std::uint8_t*>(::VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    const auto lo = reinterpret_cast<std::uintptr_t>(page);
    CHECK(hook::InitArena(lo, lo + 0x1000), "arena");
    int i = 0;
    for (const Want& w : wants) {
        if (w.want == 0x140249b70) continue;   // increase_capacity 只调用，不挂
        std::uint8_t* site = page + 0x40 * i++;
        std::memcpy(site, img.data() + (w.want - kBase), 0x30);
        std::uint8_t before[16];
        std::memcpy(before, site, 16);
        void* orig = nullptr;
        const bool hooked = hook::InstallDetour(reinterpret_cast<std::uintptr_t>(site), reinterpret_cast<const void*>(&Dummy), &orig);
        CHECK(hooked && site[0] == 0xE9 && orig, "%-20s 挂上", w.name);
        if (!hooked) continue;
        // 跳板里的指令：和原开头逐条比，RIP 相对的那条换算回绝对地址要相同
        const auto* tr = static_cast<const std::uint8_t*>(orig);
        std::size_t n = 0;
        bool same = true;
        while (n < 5) {
            bool rip = false, br = false;
            const std::size_t l = hook::InsnLength(before + n, &rip, &br);
            if (!l) { same = false; break; }
            if (rip) {
                std::int32_t d0 = 0, d1 = 0;
                std::memcpy(&d0, before + n + l - 4, 4);
                std::memcpy(&d1, tr + n + l - 4, 4);
                same &= reinterpret_cast<std::uintptr_t>(site) + n + l + d0 == reinterpret_cast<std::uintptr_t>(tr) + n + l + d1;
                same &= std::memcmp(before + n, tr + n, l - 4) == 0;
                std::printf("         （第 %zu 字节起是 RIP 相对寻址，已改写位移）\n", n);
            } else {
                same &= std::memcmp(before + n, tr + n, l) == 0;
            }
            n += l;
        }
        same &= tr[n] == 0xFF && tr[n + 1] == 0x25;   // 后面跟 jmp [rip+0] 跳回
        std::uint64_t back = 0;
        std::memcpy(&back, tr + n + 6, 8);
        same &= back == reinterpret_cast<std::uintptr_t>(site) + n;
        CHECK(same, "%-20s 跳板：搬走 %zu 字节，跳回 site+%zu", w.name, n, n);
    }

    std::printf("\n%s（%d 项失败）\n", g_fail ? "有失败" : "全部通过", g_fail);
    return g_fail ? 1 : 0;
}
