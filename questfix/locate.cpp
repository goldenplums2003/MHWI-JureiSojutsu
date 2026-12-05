#include "locate.h"

#include "../src/hook.h"
#include "sigs.h"

#include <cstdio>
#include <cstring>

namespace qfix {
namespace {
// QuestLoader 的偏移：这四个函数取「检查」函数里对应 call 指令的目标
constexpr std::size_t kCheckComplete = 0x4e1;
constexpr std::size_t kCheckProgress = 0x6d2;
constexpr std::size_t kOptionalCount = 0x5f;
constexpr std::size_t kOptionalAt = 0x81;
} // namespace

bool Locate(const std::uint8_t* text, std::size_t len, std::uintptr_t textAddr, Targets& t, std::string& err)
{
    const auto base = reinterpret_cast<std::uintptr_t>(text);
    char buf[160];
    auto find = [&](const qsig::Sig& s, std::uintptr_t& out) {
        const auto hits = hook::FindBits(base, len, s.bits);
        if (hits.size() != 1) {
            std::snprintf(buf, sizeof buf, "%s 找到 %zu 处", s.name, hits.size());
            err = buf;
            return false;
        }
        out = hits[0] - base + textAddr + (std::intptr_t)s.offset;
        return true;
    };
    auto callee = [&](std::uintptr_t at, const char* what, std::uintptr_t& out) {
        if (at < textAddr || at + 5 > textAddr + len || text[at - textAddr] != 0xE8) {
            std::snprintf(buf, sizeof buf, "%s 处不是 call", what);
            err = buf;
            return false;
        }
        std::int32_t rel = 0;
        std::memcpy(&rel, text + (at - textAddr) + 1, 4);
        out = at + 5 + (std::intptr_t)rel;
        return true;
    };
    std::uintptr_t questChecks = 0, optionalChecks = 0;
    return find(qsig::STAR_CATEGORY_CHECK, t.starCategory) && find(qsig::IS_MASTER_RANK, t.isMasterRank) &&
           find(qsig::GET_CATEGORY, t.getCategory) && find(qsig::INCREASE_CAPACITY, t.increaseCapacity) &&
           find(qsig::QUEST_CHECKS_FUNC, questChecks) && find(qsig::OPTIONAL_CHECKS_FUNC, optionalChecks) &&
           find(qsig::LOAD_QUEST_NO_LIST, t.questNoList) && find(qsig::LOAD_QUEST_DATA, t.questData) &&
           callee(questChecks + kCheckComplete, "check_complete", t.checkComplete) &&
           callee(questChecks + kCheckProgress, "check_progress", t.checkProgress) &&
           callee(optionalChecks + kOptionalCount, "optional_count", t.optionalCount) &&
           callee(optionalChecks + kOptionalAt, "optional_at", t.optionalAt);
}

} // namespace qfix
