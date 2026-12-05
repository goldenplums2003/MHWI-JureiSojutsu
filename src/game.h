#pragma once
// ============================================================================
//  game.h —— MonsterHunterWorld.exe 15.23.00 的地址（无 ASLR，基址 0x140000000）。
//  出处：SharpPluginLoader AddressRecords（15.23 特征码，运行时内存里逐个核对过）、
//  mhw-rng-fatalis、MHWI-FatalisOverlay、LuaEngine，以及本机内存里的实测。
// ============================================================================
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <initializer_list>

namespace game {

constexpr std::uintptr_t EXE = 0x140000000;

// ---- 聊天框（系统消息），和 Better-IN-Q 相同 ----
constexpr std::uintptr_t kSystemMessage = EXE + 0x1A540D0;
constexpr std::uintptr_t kSystemMessageMgr = EXE + 0x500CE70;

// ---- 玩家 ----
constexpr std::uintptr_t pPlayerRoot = EXE + 0x50139A0;   // [+0x50] = 自己
constexpr std::uintptr_t kPlayerStride = 0x13F40;         // 联机时别的猎人紧挨着排，每个这么大
constexpr std::uintptr_t kVtPlayer = EXE + 0x34A6D18;     // 猎人的虚表（用来认「这一格是猎人」）

// ---- 菜单：开着任何界面（开始菜单、地图、子菜单）时这两处会置上（实测）----
constexpr std::uintptr_t pGui = EXE + 0x51C4640;          // sMhGUI 单例
constexpr std::uintptr_t kGuiMenuOpen = 0x146D0;          // u8，非 0 = 有界面开着
constexpr std::uintptr_t kPlayerFlags = 0x8A00;           // 猎人身上：0x200000 = 菜单开着
constexpr std::uint32_t kPlayerInMenu = 0x200000;

// ---- 猎人受击：虚函数（猎人虚表 +0x360），rcx = 猎人。原函数取 [rcx+0x7658] 交给受击处理，总是返回 0。
// LuaEngine 的「无敌」在 +0xB 处把 rcx 清零；我们挂函数开头（前 11 字节），两边不重叠
constexpr std::uintptr_t kPlayerHit = EXE + 0x1F51800;

// ---- 声音：Wwise 静态链接在 exe 里，按名字导出 ----
constexpr std::uintptr_t kSetListenerPosition = EXE + 0x28BCB40;   // AK::SoundEngine::SetListenerPosition(const AkTransform&, u32)
constexpr std::uintptr_t kSetListenerScaling = EXE + 0x28BCC70;    // AK::SoundEngine::SetListenerScalingFactor(u32 听者, float)，游戏自己从不调
constexpr std::uintptr_t kPlayerCamera = 0x7690;          // [玩家+0x7690] = uMhCamera

// ---- 怪物列表：[pMonsterArray]+0x38 → 128 个组件指针，组件 +0x138 → 怪物 ----
constexpr std::uintptr_t pMonsterArray = EXE + 0x500CF40;
constexpr std::uintptr_t kMonType = 0x12280;              // u32，黑龙 = 101
constexpr std::uint32_t kFatalis = 101;

// ---- 实体 ----
constexpr std::uintptr_t kPos = 0x160;                    // float x, y, z
constexpr std::uintptr_t kRot = 0x170;                    // 四元数 x, y, z, w
constexpr std::uintptr_t kCollisionPos = 0xA50;
constexpr std::uintptr_t kActionCtrl = 0x61C8;            // 动作控制器；+0x78 动作集 1 的表 {Action**, count}
constexpr std::uintptr_t kActCur = 0x6274;                // 动作控制器（+0x61C8）的 CurrentAction {set, id}
constexpr std::uintptr_t kActNext = 0x6284;               //                      NextAction    {set, id}
constexpr std::uintptr_t kAnimLayer = 0x468;              // [+0x468] → 动画层：+0x10C 当前帧，+0x114 总帧
constexpr std::uintptr_t kAiData = 0x12278;               // [+0x12278] → AI 数据
constexpr std::uintptr_t kForceActionId = 0x18938;
constexpr std::uintptr_t kRageActive = 0x1BE44;           // int，非 0 = 发怒中（发怒状态结构 +0x13C）
constexpr std::uintptr_t kRageState = 0x1BD08;            // 发怒状态结构（内嵌在怪物里）
constexpr std::uintptr_t kHealth = 0x7670;                // [+0x7670] → 血量：+0x64 当前，+0x60 最大
constexpr std::uintptr_t kTargetPoint0 = 0x1D710;          // 招式瞄准用的目标点 0（float x, y, z）；N 号 = +N*0x20        // ForceAction 用的动作编号
constexpr std::uint32_t kRajang = 91, kFuriousRajang = 92;

// ---- 怪物 AI 的当前目标（AI 数据 = [怪物+0x12278]，虚表 0x142F892C0，+0x138 = 怪物自己）----
// +0xAC0 是弱引用节点 {目标, 链表前, 链表后}，只能用游戏的赋值函数改（kRefAssign）。
// 游戏锁定怪物为目标时（0x141BAAD00）：赋值目标，再把 +0xA3C 设为 0x14
constexpr std::uintptr_t kVtEmAi = EXE + 0x2F892C0;
constexpr std::uintptr_t kAiOwner = 0x138;
constexpr std::uintptr_t kAiTarget = 0xAC0;
constexpr std::uintptr_t kAiTargetKind = 0xA3C;
constexpr std::int32_t kTargetKindMonster = 0x14;
constexpr std::uintptr_t kRefAssign = EXE + 0x2229160;     // void(管理器, 新对象, 弱引用节点*)
constexpr std::uintptr_t kRefManager = EXE + 0x51C3BE8;

// ---- 怪物声音组件（[怪物+0xA20]，虚表 0x14324C2F8，+0x68 = 怪物）----
// +0x84 = 剔除距离：镜头离怪物超过它就停掉动作音效（timeline_culling.wwtc，金狮子 8000，黑龙 -1 = 不剔除）
constexpr std::uintptr_t kEmSound = 0xA20;
constexpr std::uintptr_t kVtEmSound = EXE + 0x324C2F8;
constexpr std::uintptr_t kEmSoundOwner = 0x68;
constexpr std::uintptr_t kEmSoundCull = 0x84;

// ---- 函数 ----
constexpr std::uintptr_t kLaunchAction = EXE + 0x1CC5360;   // bool(uEnemy*, u32 id)
constexpr std::uintptr_t kAiLaunchReturn = EXE + 0x132B8EB; // cThinkEm::update 里调 LaunchAction 的返回地址（AI 选的招）
constexpr std::uintptr_t kNextAction = EXE + 0x13973B0;     // void(behavior = [ai+0x4B0], ai)
constexpr std::uintptr_t kEnrage = EXE + 0x2A8170;          // bool(发怒状态结构*)：进入愤怒（不能进怒时返回 false）
constexpr std::uintptr_t kThinkEmUpdate = EXE + 0x132B7B0;  // void(cThinkEm*)，怪物 = [rcx+8]
constexpr std::uintptr_t kMainUpdate = EXE + 0x1AF2B60;     // sMhMain::move
constexpr std::uintptr_t kCamFollowDone = EXE + 0x1FA187A;  // 镜头算完跟随点（rsi = uMhCamera，跟随点 +0x4D0）
// 小地图（uGUIHudRadar）的中心是现读的主玩家 mWorldPos（+0x240），没有单独存
constexpr std::uintptr_t kRadarBeacon = EXE + 0x1216623;     // 图标信标算相对位置：mov r8,rdi（rdi = 玩家）; mov rdx,rax
constexpr std::uintptr_t kRadarMapStart = EXE + 0x1E55A8D;   // 底图滚动：movss xmm6,[r13+0x248]（r13 = 玩家）
constexpr std::uintptr_t kRadarMapEnd = EXE + 0x1E55AF0;     // 底图滚动读完：mov rcx,[rdi+0x58]; movaps xmm1,xmm6（之后 r13 还当玩家用）
constexpr std::uintptr_t kWorldPos = 0x240;                  // cUnit::mWorldPos

// ---- 镜头 ----
constexpr std::uintptr_t kCamFollow = 0x4D0;              // float x, y, z：跟随点
constexpr std::uintptr_t kCamPos = 0x150;
constexpr std::uintptr_t kCamTarget = 0x170;

// ---- 内存读写 ----
inline bool Readable(std::uintptr_t a, std::size_t n)
{
    if (a < 0x10000) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!::VirtualQuery(reinterpret_cast<LPCVOID>(a), &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
    return a + n <= reinterpret_cast<std::uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
}
inline bool Writable(std::uintptr_t a, std::size_t n)
{
    if (a < 0x10000) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!::VirtualQuery(reinterpret_cast<LPCVOID>(a), &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
    if (!(mbi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) return false;
    return a + n <= reinterpret_cast<std::uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
}
template <class T> inline T Rd(std::uintptr_t a)
{
    T v{};
    if (Readable(a, sizeof(T))) std::memcpy(&v, reinterpret_cast<const void*>(a), sizeof(T));
    return v;
}
template <class T> inline bool Wr(std::uintptr_t a, T v)
{
    if (!Writable(a, sizeof(T))) return false;
    std::memcpy(reinterpret_cast<void*>(a), &v, sizeof(T));
    return true;
}
inline std::uintptr_t P(std::uintptr_t a) { return Rd<std::uintptr_t>(a); }

// 一次连续读很多处（扫怪物表）时用：查过的可读区域记下来，落在里面的不再调 VirtualQuery。
// VirtualQuery 是系统调用，每次约 1~2 微秒，扫一遍怪物表要几百次，会在主线程上积成一两毫秒的尖峰。
// 只在一次扫描内有效，用完即弃
class Reader {
public:
    bool Ok(std::uintptr_t a, std::size_t n)
    {
        for (const Range& r : r_)
            if (a >= r.lo && a + n <= r.hi) return true;
        if (a < 0x10000) return false;
        MEMORY_BASIC_INFORMATION mbi{};
        if (!::VirtualQuery(reinterpret_cast<LPCVOID>(a), &mbi, sizeof(mbi))) return false;
        if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
        const std::uintptr_t lo = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress);
        r_[next_] = {lo, lo + mbi.RegionSize};
        next_ = (next_ + 1) % kRanges;
        return a + n <= lo + mbi.RegionSize;
    }
    template <class T> T Rd(std::uintptr_t a)
    {
        T v{};
        if (Ok(a, sizeof(T))) std::memcpy(&v, reinterpret_cast<const void*>(a), sizeof(T));
        return v;
    }
    std::uintptr_t P(std::uintptr_t a) { return Rd<std::uintptr_t>(a); }

private:
    static constexpr int kRanges = 8;
    struct Range {
        std::uintptr_t lo = 0, hi = 0;
    };
    Range r_[kRanges];
    int next_ = 0;
};

inline std::uintptr_t Self() { const std::uintptr_t m = P(pPlayerRoot); return m ? P(m + 0x50) : 0; }
inline bool InScene() { return Self() != 0; }

// 这段代码是不是预期的字节（版本对不上就别调）
inline bool CodeIs(std::uintptr_t a, std::initializer_list<std::uint8_t> want)
{
    if (!Readable(a, want.size())) return false;
    return std::memcmp(reinterpret_cast<const void*>(a), want.begin(), want.size()) == 0;
}

// 有菜单 / 地图 / 子菜单开着
inline bool MenuOpen(std::uintptr_t self)
{
    const std::uintptr_t gui = P(pGui);
    if (gui && Rd<std::uint8_t>(gui + kGuiMenuOpen)) return true;
    return self && (Rd<std::uint32_t>(self + kPlayerFlags) & kPlayerInMenu);
}

} // namespace game
