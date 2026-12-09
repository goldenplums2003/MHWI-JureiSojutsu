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

void Scan(std::uintptr_t seed = 0);   // 主循环线程调；seed：已知在场的一只怪（被操控的那只），从它也往两头找

// 最近一次扫描花了多少（主循环线程读，性能日志用）
struct ScanStats {
    double ms = 0;
    int units = 0;        // 沿链表走过的单位
    int queries = 0;      // 问了系统几次内存（VirtualQuery）
    bool walked = false;  // 这次走了链表（每 4 次走一遍）
    bool cut = false;     // 链表没走完就到了时限
};
ScanStats LastScan();
void Seed(std::uintptr_t m);     // AI 更新钩子里调：记下最近一只跑 AI 的怪，下次扫描从它出发
std::vector<Mon> List();         // 最近一次扫描的结果（任意线程）
std::uintptr_t Find(std::uint32_t type);
bool Health(std::uintptr_t m, float& cur, float& max);
bool LargeType(std::uint32_t type);     // 大型怪物的编号（小型怪物、熔岩核、桶、训练木桩不算）
const char* Name(std::uint32_t type);   // 血条上的名字（UTF-8）

} // namespace mons
