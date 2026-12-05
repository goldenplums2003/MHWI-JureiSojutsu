#pragma once
// ============================================================================
//  monsters.h —— 场上的大型怪物：主循环每 0.5 秒扫一遍怪物表，别的线程读快照
// ============================================================================
#include <cstdint>
#include <vector>

namespace mons {

struct Mon {
    std::uintptr_t m = 0;
    std::uint32_t type = 0;      // 怪物编号（黑龙 101、金狮子 91、激昂金狮子 92）
};

void Scan();                     // 主循环线程调
std::vector<Mon> List();         // 最近一次扫描的结果（任意线程）
std::uintptr_t Find(std::uint32_t type);
bool Health(std::uintptr_t m, float& cur, float& max);
const char* Name(std::uint32_t type);   // 血条上的名字（UTF-8）

} // namespace mons
