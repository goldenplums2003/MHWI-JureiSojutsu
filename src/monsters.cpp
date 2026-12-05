#include "monsters.h"
#include "game.h"

#include <mutex>

using namespace game;

namespace mons {
namespace {

std::mutex g_mx;
std::vector<Mon> g_list;

} // namespace

void Scan()
{
    std::vector<Mon> out;
    Reader rd;   // 128 格逐个读：同一块内存只问一次系统
    const std::uintptr_t arr = rd.P(rd.P(pMonsterArray) + 0x38);
    for (int i = 0; arr && i < 128; ++i) {
        const std::uintptr_t c = rd.P(arr + i * 8);
        const std::uintptr_t m = c ? rd.P(c + 0x138) : 0;
        if (!m) continue;
        // 同一只怪在数组里占好几格（黑龙占 3 格）：只记一次
        bool dup = false;
        for (const Mon& x : out) dup = dup || x.m == m;
        if (dup) continue;
        const std::uint32_t type = rd.Rd<std::uint32_t>(m + kMonType);
        if (type >= 128) continue;
        // 残留的旧数据：AI 数据要指回这只怪，血量结构要在
        const std::uintptr_t ai = rd.P(m + kAiData);
        if (!ai || rd.P(ai + kAiOwner) != m) continue;
        const std::uintptr_t hp = rd.P(m + kHealth);
        if (!hp || rd.Rd<float>(hp + 0x60) <= 0) continue;
        out.push_back({m, type});
    }
    std::lock_guard<std::mutex> lk(g_mx);
    g_list.swap(out);
}

std::vector<Mon> List()
{
    std::lock_guard<std::mutex> lk(g_mx);
    return g_list;
}

std::uintptr_t Find(std::uint32_t type)
{
    std::lock_guard<std::mutex> lk(g_mx);
    for (const Mon& x : g_list)
        if (x.type == type) return x.m;
    return 0;
}

bool Health(std::uintptr_t m, float& cur, float& max)
{
    const std::uintptr_t hp = m ? P(m + kHealth) : 0;
    if (!hp || !Readable(hp + 0x60, 8)) return false;
    max = Rd<float>(hp + 0x60);
    cur = Rd<float>(hp + 0x64);
    return max > 0;
}

const char* Name(std::uint32_t type)
{
    switch (type) {
    case kFatalis: return "\xE9\xBB\x91\xE9\xBE\x99";                                      // 黑龙
    case kRajang: return "\xE9\x87\x91\xE7\x8B\xAE\xE5\xAD\x90";                          // 金狮子
    case kFuriousRajang: return "\xE6\xBF\x80\xE6\x98\x82\xE9\x87\x91\xE7\x8B\xAE\xE5\xAD\x90";   // 激昂金狮子
    default: return "\xE5\xA4\xA7\xE5\x9E\x8B\xE6\x80\xAA\xE7\x89\xA9";                    // 大型怪物
    }
}

} // namespace mons
