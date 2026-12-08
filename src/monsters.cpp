#include "monsters.h"
#include "game.h"

#include <algorithm>
#include <atomic>
#include <mutex>

using namespace game;

namespace mons {
namespace {

std::mutex g_mx;
std::vector<Mon> g_list;
std::atomic<std::uintptr_t> g_seed{0};

// 不是大型怪物的编号：小型怪物、熔岩核、桶、训练用的木桩和推车（编号表照 SharpPluginLoader 的 MonsterType）
bool NotLarge(std::uint32_t t)
{
    switch (t) {
    case 2: case 3: case 5: case 6: case 8:                                   // 角龙、贼龙、猪、鱼、杜鹃（雄）
    case 40: case 41: case 42: case 43: case 44: case 45: case 46: case 47:  // 草食龙、鹿、甲虫、飞虫、鸟、杜鹃（雌）、飞鸟
    case 48: case 49: case 50: case 52: case 53:                              // 小贼、翼龙、麻痹龙、草食、蝙蝠
    case 54: case 55: case 56: case 57: case 58: case 59: case 60:            // 熔岩核、加加拉卡、桶、木桩、推车
    case 82: case 83: case 84: case 85: case 86:                              // 波波、雪鹿、狼、水獭、大猩猩加加拉卡
    case 98:                                                                  // 没用的编号
        return true;
    default:
        return false;
    }
}

// 是不是一只在场的大型怪物：编号对、AI 数据指回它（残留的旧数据不算）、血量结构在
bool Valid(Reader& rd, std::uintptr_t m, std::uint32_t& type)
{
    type = rd.Rd<std::uint32_t>(m + kMonType);
    if (type >= 128 || NotLarge(type)) return false;
    const std::uintptr_t ai = rd.P(m + kAiData);
    if (!ai || rd.P(ai + kAiOwner) != m) return false;
    const std::uintptr_t hp = rd.P(m + kHealth);
    return hp && rd.Rd<float>(hp + 0x60) > 0;
}

void Add(std::vector<Mon>& out, std::uintptr_t m, std::uint32_t type)
{
    for (const Mon& x : out)
        if (x.m == m) return;   // 同一只怪在数组里占好几格（黑龙占 3 格）：只记一次
    out.push_back({m, type});
}

} // namespace

void Seed(std::uintptr_t m) { g_seed.store(m, std::memory_order_relaxed); }

bool LargeType(std::uint32_t type) { return type < 128 && !NotLarge(type); }

void Scan(std::uintptr_t seed)
{
    std::vector<Mon> out;
    Reader rd;   // 逐格读：同一块内存只问一次系统
    std::uint32_t type = 0;
    const std::uintptr_t arr = rd.P(rd.P(pMonsterArray) + 0x38);
    for (int i = 0; arr && i < 128; ++i) {
        const std::uintptr_t c = rd.P(arr + i * 8);
        const std::uintptr_t m = c ? rd.P(c + 0x138) : 0;
        if (m && Valid(rd, m, type)) Add(out, m, type);
    }
    // 数组不全：从找到的怪（再加上被操控的、最近跑 AI 的）出发，沿单位链表往两头走一遍
    std::vector<std::uintptr_t> starts;
    for (const Mon& x : out) starts.push_back(x.m);
    for (std::uintptr_t s : {seed, g_seed.load(std::memory_order_relaxed)})
        if (s && Valid(rd, s, type)) starts.push_back(s);
    constexpr int kMaxUnits = 512;
    std::vector<std::uintptr_t> walked;   // 走过的链表头：同一条链只走一次
    for (std::uintptr_t s : starts) {
        std::uintptr_t head = s;
        for (int i = 0; i < kMaxUnits; ++i) {
            const std::uintptr_t p = rd.P(head + kUnitPrev);
            if (!p || p == s) break;
            head = p;
        }
        if (std::find(walked.begin(), walked.end(), head) != walked.end()) continue;
        walked.push_back(head);
        std::uintptr_t u = head;
        for (int i = 0; u && i < kMaxUnits; ++i) {
            if (Valid(rd, u, type)) Add(out, u, type);
            u = rd.P(u + kUnitNext);
            if (u == head) break;
        }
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
    case kAlatreon: return "煌黑龙";
    case kVelkhana: return "冰呪龙";
    default: return "\xE5\xA4\xA7\xE5\x9E\x8B\xE6\x80\xAA\xE7\x89\xA9";                    // 大型怪物
    }
}

} // namespace mons
