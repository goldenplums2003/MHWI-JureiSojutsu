// ============================================================================
//  QuestLoaderFix —— 自制任务加载（QuestLoader 的挂钩没生效时由本插件挂）
//
//  QuestLoader（Strackeror/MHW-QuestLoader，MIT，Copyright (c) 2020 Rémi Lavergne，见 LICENSE-QuestLoader.txt）把
//  nativePC\quest\questData_9xxxx.mib 加进自由任务列表。它用的 MinHook 启用挂钩前要用
//  CreateToolhelp32Snapshot 枚举、挂起别的线程；进程里有模块把这个函数换成直接返回 0 时，
//  MinHook 判为失败，9 处挂钩全停在「排队」状态，自制任务不会出现。
//
//  本插件文件名排在 QuestLoader.dll 后面，加载时它已经挂完（或挂失败）：
//    9 处里有已挂上的 → QuestLoader 正常，本插件什么都不做；
//    一处都没挂上（或没装 QuestLoader）→ 用自己的挂钩（不枚举线程）挂同样 9 处，逻辑照它的 dllmain.cpp。
//  日志：和 DLL 同名的 .log，每次启动重写。
// ============================================================================
#include "locate.h"

#include "../src/hook.h"

#include <windows.h>
#include <tlhelp32.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace {

constexpr const char* kVersion = "1.0.1";

// ---------------------------------------------------------------------------
//  日志
// ---------------------------------------------------------------------------
FILE* g_log = nullptr;
std::mutex g_logMx;

void Log(const char* fmt, ...)
{
    std::lock_guard<std::mutex> lk(g_logMx);
    if (!g_log) return;
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    std::fprintf(g_log, "%02d:%02d:%02d.%03d ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(g_log, fmt, ap);
    va_end(ap);
    std::fputc('\n', g_log);
    std::fflush(g_log);
}

void OpenLog(HMODULE self)
{
    wchar_t path[MAX_PATH];
    const DWORD n = ::GetModuleFileNameW(self, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    std::wstring p(path, n);
    const auto dot = p.find_last_of(L'.');
    if (dot != std::wstring::npos) p.resize(dot);
    g_log = ::_wfopen((p + L".log").c_str(), L"wb");
}

// ---------------------------------------------------------------------------
//  自制任务
// ---------------------------------------------------------------------------
// 列表资源析构时（退出游戏、回到据点重新读列表）会对每一项调虚表第 0 项（带 delete 标志的析构）。
// 自制任务的项是本插件里的静态对象，不能让游戏释放：虚表的每一项都指向什么都不做的函数。
// 以前虚表是空指针，析构时跳到 0 地址，游戏崩在 0x14047890A
void* NoopVirtual(void* self, int) { return self; }
struct NoopVtable {
    void* slot[32];
    NoopVtable() { for (void*& p : slot) p = reinterpret_cast<void*>(&NoopVirtual); }
};
NoopVtable g_noopVtable;

// questNoList 里存的是这个对象的地址，游戏从 +8 读任务编号。布局照 QuestLoader。
struct NoListEntry {
    void* vtable = g_noopVtable.slot;
    long long questId = 0;
    char stuff[0x50] = {};
};
struct Quest {
    int id = 0;
    NoListEntry entry;
    volatile int star = 10;   // 读到任务数据之前按 10 算（QuestLoader 也是）
    char path[40] = {};       // 游戏里任务数据的路径：quest\questData_90417
};
std::vector<Quest> g_quests;   // DllMain 里填好，之后不再改大小（questNoList 里存着元素的地址）

Quest* Find(int id)
{
    for (Quest& q : g_quests)
        if (q.id == id) return &q;
    return nullptr;
}

void ScanQuests()
{
    std::error_code ec;
    std::filesystem::directory_iterator it("nativePC\\quest", ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        const std::filesystem::path& p = it->path();
        if (p.extension() != ".mib") continue;
        int id = 0;
        if (std::sscanf(p.filename().string().c_str(), "questData_%d", &id) != 1 || id < 90000) continue;
        Quest q;
        q.id = id;
        q.entry.questId = id;
        std::snprintf(q.path, sizeof q.path, "quest\\questData_%05d", id);
        g_quests.push_back(q);
    }
}

// ---------------------------------------------------------------------------
//  挂钩
// ---------------------------------------------------------------------------
using IncreaseCapacityFn = void (*)(void*, std::uint32_t);
IncreaseCapacityFn g_increaseCapacity = nullptr;

void OnQuestNoList(void* obj)
{
    auto* o = static_cast<char*>(obj);
    if (std::strncmp(o + 0xC, "quest\\questNoList", 18) != 0) return;
    int* count = reinterpret_cast<int*>(o + 0xB8);
    const int* capacity = reinterpret_cast<const int*>(o + 0xBC);
    void*** ids = reinterpret_cast<void***>(o + 0xC8);
    const int before = *count;
    g_increaseCapacity(o + 0xB0, (std::uint32_t)(*capacity + (int)g_quests.size()));
    for (std::size_t i = 0; i < g_quests.size(); ++i) (*ids)[before + i] = &g_quests[i].entry;
    *count = before + (int)g_quests.size();
    Log("任务列表：已追加 %zu 个自制任务（原有 %d 个）", g_quests.size(), before);
}

void OnQuestData(void* obj)
{
    auto* o = static_cast<char*>(obj);
    for (Quest& q : g_quests) {
        if (std::strncmp(o + 0xC, q.path, sizeof q.path) != 0) continue;
        *reinterpret_cast<int*>(o + 0xB0 + 0x30) = q.id;
        q.star = *reinterpret_cast<const unsigned char*>(o + 0xB0 + 0x34);
        Log("任务数据：已读取 %s，星级 %d", q.path, q.star);
    }
}

using CheckFn = bool (*)(void*, int);
using LoadFn = bool (*)(void*, void*);
CheckFn o_checkComplete = nullptr, o_checkProgress = nullptr;
int (*o_isMasterRank)(int) = nullptr;
int (*o_optionalCount)() = nullptr;
int (*o_optionalAt)(void*, int) = nullptr;
bool (*o_starCategory)(int, int, int) = nullptr;
long long (*o_getCategory)(int, int) = nullptr;
LoadFn o_questData = nullptr, o_questNoList = nullptr;

// 自制任务一律当作已解锁
bool D_CheckComplete(void* save, int id) { return Find(id) ? true : o_checkComplete(save, id); }
bool D_CheckProgress(void* save, int id) { return Find(id) ? true : o_checkProgress(save, id); }

int D_IsMasterRank(int id)
{
    if (const Quest* q = Find(id)) return q->star > 10;
    return o_isMasterRank(id);
}

// 自由任务列表：原有的排在前面，自制的接在后面
int D_OptionalCount() { return o_optionalCount() + (int)g_quests.size(); }

int D_OptionalAt(void* self, int index)
{
    const int base = o_optionalCount();
    if (index >= base && index - base < (int)g_quests.size()) return g_quests[index - base].id;
    return o_optionalAt(self, index);
}

// 按星级分栏：星级对上、分类是自由任务（1）就放进这一栏
bool D_StarCategory(int id, int category, int star)
{
    if (const Quest* q = Find(id))
        if (q->star == star && category == 1) return true;
    return o_starCategory(id, category, star);
}

long long D_GetCategory(int id, int unk)
{
    const long long r = o_getCategory(id, unk);
    return Find(id) ? 1 : r;
}

bool D_QuestData(void* obj, void* stream)
{
    const bool r = o_questData(obj, stream);
    OnQuestData(obj);
    return r;
}

bool D_QuestNoList(void* obj, void* stream)
{
    const bool r = o_questNoList(obj, stream);
    OnQuestNoList(obj);
    return r;
}

struct Site {
    const char* name;
    std::uintptr_t at;
    const void* detour;
    void** orig;
};

void Init(HMODULE self)
{
    OpenLog(self);
    Log("版本：QuestLoaderFix %s", kVersion);

    ScanQuests();
    if (g_quests.empty()) {
        Log("任务：nativePC\\quest 里没有编号 90000 及以上的任务，不挂钩");
        return;
    }
    for (const Quest& q : g_quests) Log("任务：已登记 questData_%05d.mib", q.id);

    const auto exe = reinterpret_cast<std::uintptr_t>(::GetModuleHandleW(nullptr));
    std::uintptr_t text = 0;
    std::size_t len = 0;
    if (!hook::TextRange(exe, text, len)) {
        Log("挂钩：找不到游戏代码段，不挂钩");
        return;
    }
    qfix::Targets t;
    std::string err;
    if (!qfix::Locate(reinterpret_cast<const std::uint8_t*>(text), len, text, t, err)) {
        Log("挂钩：特征码不匹配（%s），不挂钩", err.c_str());
        return;
    }

    const Site sites[] = {
        {"check_complete", t.checkComplete, reinterpret_cast<const void*>(&D_CheckComplete), reinterpret_cast<void**>(&o_checkComplete)},
        {"check_progress", t.checkProgress, reinterpret_cast<const void*>(&D_CheckProgress), reinterpret_cast<void**>(&o_checkProgress)},
        {"is_master_rank", t.isMasterRank, reinterpret_cast<const void*>(&D_IsMasterRank), reinterpret_cast<void**>(&o_isMasterRank)},
        {"optional_count", t.optionalCount, reinterpret_cast<const void*>(&D_OptionalCount), reinterpret_cast<void**>(&o_optionalCount)},
        {"optional_at", t.optionalAt, reinterpret_cast<const void*>(&D_OptionalAt), reinterpret_cast<void**>(&o_optionalAt)},
        {"star_category_check", t.starCategory, reinterpret_cast<const void*>(&D_StarCategory), reinterpret_cast<void**>(&o_starCategory)},
        {"get_category", t.getCategory, reinterpret_cast<const void*>(&D_GetCategory), reinterpret_cast<void**>(&o_getCategory)},
        {"load_quest_data", t.questData, reinterpret_cast<const void*>(&D_QuestData), reinterpret_cast<void**>(&o_questData)},
        {"quest_no_list", t.questNoList, reinterpret_cast<const void*>(&D_QuestNoList), reinterpret_cast<void**>(&o_questNoList)},
    };

    int hooked = 0;
    for (const Site& s : sites)
        if (*reinterpret_cast<const std::uint8_t*>(s.at) == 0xE9) ++hooked;
    const bool ql = ::GetModuleHandleW(L"QuestLoader.dll") != nullptr;
    if (ql && hooked) {
        Log("QuestLoader：已生效（%d/9 处已挂钩），本插件不挂钩", hooked);
        return;
    }
    Log(ql ? "QuestLoader：已加载，挂钩未生效，改由本插件挂钩" : "QuestLoader：未加载，由本插件挂钩");
    const HANDLE snap = ::CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE || snap == nullptr)
        Log("环境：线程快照不可用（CreateToolhelp32Snapshot 返回 %p）", snap);
    else
        ::CloseHandle(snap);

    g_increaseCapacity = reinterpret_cast<IncreaseCapacityFn>(t.increaseCapacity);
    if (!hook::InitArena(text, text + len)) {
        Log("挂钩：申请跳转内存失败，不挂钩");
        return;
    }
    // 依次挂；某处失败就停下（optional_at 要用 optional_count 的原函数，顺序不能反）
    for (const Site& s : sites) {
        if (!hook::InstallDetour(s.at, s.detour, s.orig)) {
            Log("挂钩：%s（0x%llX）失败，其余不再挂", s.name, (unsigned long long)s.at);
            return;
        }
    }
    Log("挂钩：9 处已挂上");
}

} // namespace

BOOL APIENTRY DllMain(HMODULE h, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        ::DisableThreadLibraryCalls(h);
        Init(h);
    }
    return TRUE;
}
