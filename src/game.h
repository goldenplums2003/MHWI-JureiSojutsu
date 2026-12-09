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
constexpr std::uintptr_t kSetObstruction = EXE + 0x28BD230;      // AK::SoundEngine::SetObjectObstructionAndOcclusion(对象, 听者, 阻挡, 遮蔽)
constexpr std::uintptr_t kPlayerCamera = 0x7690;          // [玩家+0x7690] = uMhCamera

// ---- 怪物列表：[pMonsterArray]+0x38 → 128 个组件指针，组件 +0x138 → 怪物 ----
// 这张表不全（12-06 四只同场实测：冰呪龙走近了才进来，激昂金狮子一直不在），只当起点用
constexpr std::uintptr_t pMonsterArray = EXE + 0x500CF40;
// 怪物对象 +0x30 / +0x38 是上一个 / 下一个单位（场上单位串成的双向链表，前面还有几个不是怪物的单位）
constexpr std::uintptr_t kUnitPrev = 0x30;
constexpr std::uintptr_t kUnitNext = 0x38;
constexpr std::uintptr_t kMonType = 0x12280;              // u32，黑龙 = 101
// int，1 = 在飞。THK 的通用条件 flying()（0x70 号，0x14132D2D0）读的就是它：[AI 数据+0x630] → +0x138 怪物 → +0x1128 == 1
constexpr std::uintptr_t kFlying = 0x1128;
constexpr std::uint32_t kFatalis = 101;

// ---- 实体 ----
constexpr std::uintptr_t kPos = 0x160;                    // float x, y, z
constexpr std::uintptr_t kRot = 0x170;                    // 四元数 x, y, z, w
constexpr std::uintptr_t kScale = 0x180;                  // float x, y, z（猎人 1；怪物是体型倍率）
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
// ---- 血量结构（猎人 [+0x7630]、怪物 [+0x7670]，同一个类，虚表 0x143240EA0）：+0x60 最大、+0x64 当前 ----
// 改当前血量的几个函数（加减 0x141216880、按比例加减 0x1412168C0、设血 0x141216940、按比例设血 0x1412169D0 /
// 0x141216A00）最后都是一条 5 字节的 movss [rcx+0x64],xmmN，后面紧跟 ret。按「前面读过 +0x7630」扫过整个 .text，
// 没找到别处直接写猎人的当前血量
constexpr std::uintptr_t kPlayerHealth = 0x7630;
struct HpStore { std::uintptr_t site; int xmm; };
constexpr HpStore kHpStores[] = {
    {EXE + 0x121689A, 0}, {EXE + 0x12168B1, 0}, {EXE + 0x12168E1, 2}, {EXE + 0x12168EF, 1}, {EXE + 0x121695E, 0},
    {EXE + 0x1216979, 0}, {EXE + 0x12169EC, 2}, {EXE + 0x12169FA, 1}, {EXE + 0x1216A1C, 1}, {EXE + 0x1216A26, 0},
};
constexpr std::uintptr_t kTargetPoint0 = 0x1D710;          // 招式瞄准用的目标点 0（float x, y, z）；N 号 = +N*0x20        // ForceAction 用的动作编号
constexpr std::uint32_t kRajang = 91, kFuriousRajang = 92;
constexpr std::uint32_t kAlatreon = 87;   // 煌黑龙
constexpr std::uint32_t kVelkhana = 79;   // 冰呪龙（历战王同）

// ---- 怪物 AI 的当前目标（AI 数据 = [怪物+0x12278]，虚表 0x142F892C0，+0x138 = 怪物自己）----
// +0xAC0 是弱引用节点 {目标, 链表前, 链表后}，只能用游戏的赋值函数改（kRefAssign）。
// +0xA38 是 AI 当前模式，+0xA3C 是请求切换到的模式，+0xA40 是上一个模式。实测金狮子：
//   7 / 8 找目标、闲逛（请求 6），0xA 战斗（请求 9），0xD 发怒后战斗（请求 0xC），0xF 进怒，0x10 硬直，
//   0x14 和别的怪物打架（请求 0x14，金狮子对黑龙没有这套，进去马上掉回 8 去闲逛），
//   0x17 仇恨表空着时的模式（AI 脚本第 0x1D 段；战斗模式每帧查仇恨表，空了就请求 0x17）。
// 战斗模式下目标是黑龙，它就照打猎人那一套打黑龙
// AI 数据的虚表每种怪不一样（金狮子 0x142F892C0、黑龙 0x142F88C20、煌黑龙 0x142F897B8、冰呪龙 0x143081898），
// 只能查它在 exe 的 .rdata 段里（再加上 +0x138 指回这只怪）
constexpr std::uintptr_t kRdataLo = EXE + 0x2E13000, kRdataHi = EXE + 0x3E77F8E;
constexpr std::uintptr_t kAiOwner = 0x138;
constexpr std::uintptr_t kAiTarget = 0xAC0;
constexpr std::uintptr_t kAiMode = 0xA38;
constexpr std::uintptr_t kAiModeReq = 0xA3C;
constexpr std::int32_t kModeReqCombat = 9;     // 游戏给猎人加仇恨后也写这个（0x141BB3AF0）
constexpr std::int32_t kModeReqCombatRage = 0xC;
constexpr std::int32_t kModeNoHate = 0x17;
// 和别的怪物打架（领地争夺）。对方没有配套的互斗动作时，游戏只能让对方直接倒地、撞墙（12-07 百炼成钢 龙争虎斗里，
// 金狮子、冰呪龙进这个模式后目标被换成黑龙，黑龙每次 0.5~1 秒后就被放倒：228 L4_SWITCH_L2_DAMAGE_DOWN、292 撞墙）
constexpr std::int32_t kModeMonsterFight = 0x14;
constexpr std::uintptr_t kEmFlags = 0x1EA80;   // 怪物身上，bit0 = 发怒（游戏选战斗模式时据此请求 0xC 还是 9）

// ---- 仇恨表（内嵌在怪物 +0x12298）----
// +0x10 起 8 格，每格 0x58：+0x8 在用、+0xC 仇恨值、+0x10 已发现（仇恨到过阈值）、+0x41 禁用。阈值在表 +0x2D0（500）。
// 战斗模式靠 0x1416816F0 判断有没有「在用 + 已发现 + 没禁用 + 仇恨 > 0」的一格，没有就退出战斗。
// 猎人站在看台上、从没碰过金狮子时这一格就是空的，金狮子一进战斗马上退到 0x17
constexpr std::uintptr_t kHate = 0x12298;
constexpr std::uintptr_t kHateSlot0 = 0x10, kHateStride = 0x58;
constexpr std::uintptr_t kHateUsed = 0x8, kHateValue = 0xC, kHateAware = 0x10, kHateOff = 0x41;
constexpr std::uintptr_t kHateThreshold = 0x2D0;
constexpr int kHateSlots = 8;
constexpr float kHateMax = 1000.0f;                          // 加仇恨函数里的上限（0x142F127C4）
constexpr std::uintptr_t kHateAdd = EXE + 0x1680E40;        // void(表, 格, float 增量)，上限 1000
constexpr std::uintptr_t kHateMarkAware = EXE + 0x1681E50;  // void(表, 格)：仇恨到阈值就标成已发现

// ---- 怪物每帧结算伤害（0x1402C8800，rsi = 伤害组件：+0x8 怪物，+0x10 血量，+0x41F4 本帧伤害）----
// 当前血 − 本帧伤害 < 1 时先过一串「这下不许死」的条件，命中任何一条就把结果钳到 1（怪物之间互相打不死就在这里）。
// kHpFloorCheck 是这串条件的入口，kHpFloorDone 是条件之后（按算出来的血量设血）
constexpr std::uintptr_t kHpFloorCheck = EXE + 0x2C98BF;    // mov rcx,[rsi+8]; test byte [rcx+0x1DB64],0x30
constexpr std::uintptr_t kHpFloorDone = EXE + 0x2C9A1B;     // mov edx,[rsi+0x4400]
// 本帧伤害（各部位累加完）从当前血里减掉之前：mov edx,[rsi+0x4400]; lea r8,[rbp+0x100]，下一条 subss xmm6,[rsi+0x41F4]
constexpr std::uintptr_t kDmgApply = EXE + 0x2C985D;
constexpr std::uintptr_t kDmgMonster = 0x8, kDmgHealth = 0x10, kDmgThisFrame = 0x41F4;
// 单次命中结算（0x1402C66B0，每一下命中来一次）：rcx = 伤害组件，rdx = 命中信息，r8 = 这一下的伤害数值。
// 数值里 +0x4、+0xC 相加是血量伤害（记进各部位的血量伤害，帧末汇总到 +0x41F4），
// +0x8、+0x10 相加是部位伤害：同一个数既扣部位耐久（扣到 0 就硬直），又乘命中信息 +0x40 记进部位破坏值
constexpr std::uintptr_t kHitApply = EXE + 0x2C66B0;
constexpr std::uintptr_t kHitPartA = 0x8, kHitPartB = 0x10;
constexpr std::uintptr_t kHitFrom = 0x10;   // 命中信息里：出手的对象（猎人时游戏拿它查技能、记眩晕来源）
constexpr std::uintptr_t kRefAssign = EXE + 0x2229160;     // void(管理器, 新对象, 弱引用节点*)
constexpr std::uintptr_t kRefManager = EXE + 0x51C3BE8;

// ---- 怪物声音组件（[怪物+0xA20]，虚表 0x14324C2F8，+0x68 = 怪物）----
// +0x84 = 剔除距离：镜头离怪物超过它就停掉动作音效（timeline_culling.wwtc，金狮子 8000，黑龙 -1 = 不剔除）
constexpr std::uintptr_t kEmSound = 0xA20;
constexpr std::uintptr_t kVtEmSound = EXE + 0x324C2F8;
constexpr std::uintptr_t kEmSoundOwner = 0x68;
constexpr std::uintptr_t kEmSoundCull = 0x84;

// ---- 场地灯光：sLightLinker 单例（[EXE+0x500E180]）----
// 切换灯光 void(this, u32 编号, float 渐变秒数)：编号是当前灯光链接文件（stage\stXXX\common\light\LL_stXXX.llk）里的第几套。
// 游戏不查越界：编号超出条目数照样排进队列，切过去灯光全没（只有渐变 0 且不在排队时才比一下条目数，比不过也还是排进队列）。
// 煌黑龙转属性按虚黑城 st416 的 11 套编号切（0x1404C63A0：火 3 / 0、冰 8 / 10、龙 7 / 9），
// 别的场地套数少（st417 只有 6 套），冰、龙就越界了
constexpr std::uintptr_t kLightChange = EXE + 0x1ABBD80;
constexpr std::uintptr_t kLightSlot = 0x35C;        // i32：当前用哪个灯光链接槽（0–4）
constexpr std::uintptr_t kLightLinks = 0x368;       // 5 个槽，每个 40 字节，开头是 rLightLinker*
constexpr std::uintptr_t kLightLinkStride = 40;
constexpr std::uintptr_t kLightLinkCount = 0xB0;    // rLightLinker 里的条目数（u32）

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
        for (const Range& r : bad_)   // 查过读不了的区域：不再问系统（沿链表走时大量落在这种地方）
            if (a >= r.lo && a < r.hi) return false;
        MEMORY_BASIC_INFORMATION mbi{};
        ++queries;
        if (!::VirtualQuery(reinterpret_cast<LPCVOID>(a), &mbi, sizeof(mbi))) return false;
        const std::uintptr_t lo = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress);
        if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {
            bad_[nextBad_] = {lo, lo + mbi.RegionSize};
            nextBad_ = (nextBad_ + 1) % kBad;
            return false;
        }
        r_[next_] = {lo, lo + mbi.RegionSize};
        next_ = (next_ + 1) % kRanges;
        return a + n <= lo + mbi.RegionSize;
    }
    int queries = 0;   // 问了系统几次（性能日志用）
    template <class T> T Rd(std::uintptr_t a)
    {
        T v{};
        if (Ok(a, sizeof(T))) std::memcpy(&v, reinterpret_cast<const void*>(a), sizeof(T));
        return v;
    }
    std::uintptr_t P(std::uintptr_t a) { return Rd<std::uintptr_t>(a); }

private:
    static constexpr int kRanges = 32, kBad = 16;
    struct Range {
        std::uintptr_t lo = 0, hi = 0;
    };
    Range r_[kRanges];
    Range bad_[kBad];
    int next_ = 0, nextBad_ = 0;
};

// 当前灯光链接文件有几套灯光（照抄切换灯光函数里的取法）；槽号不对、文件没加载、读不到时返回 -1
inline long long LightSetCount(Reader& rd, std::uintptr_t linker)
{
    if (!rd.Ok(linker + kLightSlot, 4)) return -1;
    const std::int32_t slot = rd.Rd<std::int32_t>(linker + kLightSlot);
    if (slot < 0 || slot > 4) return -1;
    const std::uintptr_t res = rd.P(linker + kLightLinks + slot * kLightLinkStride);
    if (!res || !rd.Ok(res + kLightLinkCount, 4)) return -1;
    return rd.Rd<std::uint32_t>(res + kLightLinkCount);
}

// 这一套灯光当前场地没有：条目数读得到、编号不小于它
inline bool LightSetMissing(std::uint32_t index, long long count) { return count >= 0 && index >= count; }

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
