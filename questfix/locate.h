#pragma once
// 按 QuestLoader 的特征码找 9 处挂钩点和 increase_capacity。插件和测试共用：
// 插件里 text 就是游戏的 .text；测试里是 15.23 内存镜像读进来的副本（textAddr 给它在游戏里的地址）。
#include <cstddef>
#include <cstdint>
#include <string>

namespace qfix {

struct Targets {
    std::uintptr_t starCategory = 0;     // bool (int questId, int category, int starCount)
    std::uintptr_t isMasterRank = 0;     // int (int questId)
    std::uintptr_t getCategory = 0;      // long long (int questId, int)
    std::uintptr_t increaseCapacity = 0; // void (void* list, uint32_t capacity)，只调用不挂钩
    std::uintptr_t checkComplete = 0;    // bool (void* save, int questId)
    std::uintptr_t checkProgress = 0;    // bool (void* save, int questId)
    std::uintptr_t optionalCount = 0;    // int ()
    std::uintptr_t optionalAt = 0;       // int (void*, int index)
    std::uintptr_t questNoList = 0;      // bool (void* obj, void* stream)：读 quest\questNoList
    std::uintptr_t questData = 0;        // bool (void* obj, void* stream)：读 questData_*.mib
};

// 成功返回 true；失败时 err 写明哪个特征码没找到 / 不唯一
bool Locate(const std::uint8_t* text, std::size_t len, std::uintptr_t textAddr, Targets& t, std::string& err);

} // namespace qfix
