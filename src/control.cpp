#include "control.h"
#include "feed.h"
#include "game.h"
#include "keys.h"
#include "log.h"
#include "monsters.h"
#include "pad.h"

#include <windows.h>
#include <xinput.h>

#include <algorithm>
#include <atomic>
#include <bitset>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

using namespace game;

namespace control {

thread_local bool t_ourCall = false;

namespace {

const float kPi = 3.14159265f;
const float kGameCamDistance = 430;   // 游戏镜头离跟随点的距离（实测）

std::shared_ptr<const Config> g_cfg = std::make_shared<Config>();
std::mutex g_cfgMx;
std::wstring g_dataDir;

std::atomic<int> g_phase{1};           // 黑龙的阶段 1..3（转阶段动作发生时推进）
std::atomic<bool> g_paused{false};     // 菜单开着（本机玩家）
std::atomic<bool> g_panelVisible{true};
std::atomic<bool> g_panelOk{true};
std::atomic<bool> g_kbm{false};        // 最近用的是键鼠（出招表显示键鼠的键）
std::atomic<std::uintptr_t> g_local{0};   // 本机玩家操控的那只

// 本机玩家操控的怪的 AI 在队友那边跑时，那边报回来的状态（出招表用）
std::mutex g_remoteMx;
link::Drive g_remoteDrive;
ULONGLONG g_remoteDriveAt = 0;
// 驱动那台报来的朝向（按种类），ReplicaTick 用（只在主循环线程里碰）
struct Steer {
    link::Drive d;
    ULONGLONG at = 0;                   // 这份状态大约是什么时候发出的（收到时间减去收到后过了多久）
};
Steer g_steer[link::kMaxKinds];
// 哪些怪的 AI 在本机跑：AI 更新钩子每只怪每帧记一下（钩子可能在多个线程里，只用原子量）
struct Seen {
    std::atomic<std::uintptr_t> m{0};
    std::atomic<ULONGLONG> at{0};
};
Seen g_seen[64];

// 自动瞄准：本机玩家按 R3 / 鼠标中键开关（队友操控的怪用它状态包里的）
std::atomic<bool> g_aim{true};

// 动作编号 → ACTION::L2_IDLE 这样的名字，按怪物编号各一张（金狮子、激昂金狮子分开）。
// 读好的表不再改：控制器各自拿着一份，AI 线程、LaunchAction 钩子不拿锁读
using Names = std::shared_ptr<const std::vector<std::string>>;
std::mutex g_namesMx;
std::map<std::uint32_t, Names> g_names;

double Now()
{
    static LARGE_INTEGER f{};
    if (!f.QuadPart) ::QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    ::QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}

std::shared_ptr<const Config> Cfg()
{
    std::lock_guard<std::mutex> lk(g_cfgMx);
    return g_cfg;
}

bool Has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

int PrefixStance(const std::string& n, int fallback)
{
    if (n.compare(0, 11, "ACTION::L2_") == 0) return kL2;
    if (n.compare(0, 11, "ACTION::L4_") == 0) return kL4;
    if (n.compare(0, 12, "ACTION::FLY_") == 0 || n.compare(0, 13, "ACTION::GLIDE") == 0) return kFly;
    return fallback;
}

// 这个动作做完之后是什么姿态（黑龙）
int AfterStance(const std::string& n, int fallback)
{
    // P1 蓄力火飞天的俯冲段自己带着落地（名字里没写转四足）
    if (n == "ACTION::FLY_ZERO_RANGE_GROUND_RUSH_L" || n == "ACTION::FLY_ZERO_RANGE_GROUND_RUSH_R") return kL4;
    if (Has(n, "SWITCH_FLY")) return kFly;
    if (Has(n, "SWITCH_L4")) return kL4;
    if (Has(n, "SWITCH_L2")) return kL2;
    return PrefixStance(n, fallback);
}

bool EndsWith(const std::string& n, const char* s)
{
    const std::size_t l = std::strlen(s);
    return n.size() > l && n.compare(n.size() - l, l, s) == 0;
}

// 去掉「ACTION::」：金狮子、煌黑龙的动作名没有姿态前缀（ACTION::IDLE、ACTION::WALK、ACTION::IDLE_FLY）
std::string Base(const std::string& n) { return n.compare(0, 8, "ACTION::") == 0 ? n.substr(8) : n; }

// 随时可以打断的动作：待机、走路、威吓、索敌、转身、滑翔
bool Interruptible(int kind, const std::string& n)
{
    static const char* const kSuffix[] = {"_IDLE", "_THREAT", "_WALK", "_SEARCH", "_TURN"};
    if (kind != kKindFatalis) {
        const std::string b = Base(n);
        static const char* const kPlain[] = {"IDLE", "THREAT", "WALK", "SEARCH", "TURN", "IDLE_FLY", "TURN_FLY", "GLIDE_DIRECT_MOVE"};
        for (const char* p : kPlain)
            if (b == p) return true;
        if (std::count(b.begin(), b.end(), '_') > 1) return false;
        for (const char* s : kSuffix)
            if (EndsWith(b, s)) return true;
        return false;
    }
    if (n.compare(0, 13, "ACTION::GLIDE") == 0) return true;
    for (const char* s : kSuffix)
        if (EndsWith(n, s) && PrefixStance(n, -1) >= 0 && std::count(n.begin(), n.end(), '_') <= 2) return true;
    return false;
}

bool IsLoop(const std::string& n) { return Has(n, "_LOOP"); }
// 自己会循环播放、不会停在最后一帧的动作
bool Loops(int kind, const std::string& n)
{
    if (IsLoop(n)) return true;
    if (kind != kKindFatalis) {
        const std::string b = Base(n);
        return b == "IDLE" || b == "WALK" || b == "IDLE_FLY" || b == "GLIDE_DIRECT_MOVE";
    }
    if (n.compare(0, 13, "ACTION::GLIDE") == 0) return true;
    const bool idle = EndsWith(n, "_IDLE"), walk = EndsWith(n, "_WALK");
    return (idle || walk) && std::count(n.begin(), n.end(), '_') == 1;
}
bool IsDead(const std::string& n) { return Has(n, "_DIE") || n == "ACTION::DIE"; }
// 真倒下了：血量到 0（读不到血量按倒下算）。只看动作名不够：12-07 三人联机时本机读到满血的煌黑龙当前动作是 DIE，
// 开始操控 4 ms 就当倒下停了，连试三次都一样
bool Down(std::uintptr_t m)
{
    float hp = 0, maxHp = 0;
    return !mons::Health(m, hp, maxHp) || hp <= 1.0f;
}
// 受击反应：硬直、倒地、骑乘、抓钩、死亡（放完等它做完再接手，期间按的招可以预输入）
bool Reaction(const std::string& n) { return Has(n, "DAMAGE") || Has(n, "RIDE") || IsDead(n); }

const char* const kStanceName[kTables] = {"两足", "四足", "飞行", "高台", "金狮子", "地面", "飞行", "地面", "飞行"};

// 后摇可以按招打断的动作（金狮子的悠悠球、界王拳、抓取落空）：放到六成以后，新按的招直接放
bool Cancelable(int kind, int id)
{
    if (kind == kKindRajang) return id == 54 || id == 81 || id == 103 || id == 104;
    return false;
}

// 会飞、招式表分地面 / 飞行两张的怪：煌黑龙、冰呪龙
bool Flyer(int kind) { return kind == kKindAlatreon || kind == kKindVelkhana; }

// 煌黑龙的招式打完在天上还是地上，照 mhwi-ai 拆的行为树分：G005 地面连段的招在地面放、在地面收，G008 空中连段的在空中，
// G204 起飞招从地面飞起来，G205 降落招从空中落地。待机、移动、受击这些不在里面（-1），按动作名判断
int AlatreonEnd(int id)
{
    switch (id) {
    // 起飞、起飞（按距离）、急速上升（行为树里先确保在地面再放；空中放是继续往上）、龙车起飞、后跳火球起飞、冰锥雨
    case 14: case 16: case 24: case 119: case 120: case 140: case 164:
        return kFly;
    // 降落、急速下降（先确保在飞再放，直接落地）、空中龙车降落、对地火焰吐息（落地）、对地圆形火焰、对地冻结吐息（落地）
    case 18: case 25: case 127: case 143: case 153: case 156:
        return kL2;
    case 111: case 115: case 125: case 126: case 130: case 131: case 132: case 134: case 135: case 136: case 138: case 144:
    case 145: case 149: case 150: case 151: case 155: case 157: case 161: case 163: case 175: case 176: case 177: case 178:
    case 179: case 180:                                         // 空中招式（空中扫尾、空中叩击、空中横扫火焰、空中旋转火焰、冰锥机关炮、水系……）
        return kFly;
    }
    return id >= 108 && id <= 182 ? kL2 : -1;                   // 其余招式（转属性、终结审判在内）都在地面
}

// 起飞招、降落招（姿态在招式中途变）
bool AlatreonShift(int id)
{
    switch (id) {
    case 14: case 16: case 24: case 119: case 120: case 140: case 164: case 18: case 25: case 127: case 143: case 153: case 156:
        return true;
    }
    return false;
}

// 煌黑龙做完这个动作（或正在待机、走路、转身）之后是地面还是飞行：招式查上面的表，别的看动作名（空中的版本名字里带 FLY）
int AlatreonStance(int id, const std::string& n, bool finished, int fallback)
{
    const int end = AlatreonEnd(id);
    if (end >= 0) return end;
    const std::string b = Base(n);
    if (b.empty()) return fallback;
    if (EndsWith(b, "_TO_GROUND") || EndsWith(b, "_HIT_GROUND") || Has(b, "LANDING")) return finished ? kL2 : fallback;
    if (EndsWith(b, "_TO_FLY") || Has(b, "TAKE_OFF") || Has(b, "SUDDEN_RISE")) return finished ? kFly : fallback;
    if (Has(b, "FLY") || b.compare(0, 5, "GLIDE") == 0) return kFly;
    return kL2;
}

bool Allowed(const MonCfg& c, int id) { return AiAllowed(c, id); }

void SetYaw(std::uintptr_t m, float deg)
{
    const float r = deg * kPi / 180.0f;
    Wr<float>(m + kRot, 0.0f);
    Wr<float>(m + kRot + 4, std::sin(r / 2));
    Wr<float>(m + kRot + 8, 0.0f);
    Wr<float>(m + kRot + 12, std::cos(r / 2));
}

float YawOf(std::uintptr_t m)
{
    const float x = Rd<float>(m + kRot), y = Rd<float>(m + kRot + 4), z = Rd<float>(m + kRot + 8),
                w = Rd<float>(m + kRot + 12);
    return std::atan2(2 * (x * z + w * y), 1 - 2 * (x * x + y * y)) * 180.0f / kPi;
}

float Wrap(float a)
{
    while (a > 180) a -= 360;
    while (a < -180) a += 360;
    return a;
}

// 镜头水平朝向（度）；拿不到返回 false
bool CameraYaw(float& yaw)
{
    const std::uintptr_t self = Self();
    const std::uintptr_t cam = self ? P(self + kPlayerCamera) : 0;
    if (!cam || !Readable(cam + kCamPos, 0x30)) return false;
    const float dx = Rd<float>(cam + kCamTarget) - Rd<float>(cam + kCamPos);
    const float dz = Rd<float>(cam + kCamTarget + 8) - Rd<float>(cam + kCamPos + 8);
    if (dx * dx + dz * dz < 1e-4f) return false;
    yaw = std::atan2(dx, dz) * 180.0f / kPi;
    return true;
}

// 招式的瞄准点（目标点 0）：前方 dist
void Aim(std::uintptr_t m, float yawDeg, float dist)
{
    const float r = yawDeg * kPi / 180.0f;
    Wr<float>(m + kTargetPoint0, Rd<float>(m + kPos) + std::sin(r) * dist);
    Wr<float>(m + kTargetPoint0 + 4, Rd<float>(m + kPos + 4));
    Wr<float>(m + kTargetPoint0 + 8, Rd<float>(m + kPos + 8) + std::cos(r) * dist);
}

// 自动瞄准：离怪物最近的目标——猎人（联机时猎人在玩家表里挨着排）或别的大型怪物（活着的）。
// 在操控怪物的猎人不算：本机玩家在操控时自己的猎人，和藏起来的（缩到看不见的，在操控的队友）
bool NearestTarget(std::uintptr_t m, float out[3])
{
    const float mx = Rd<float>(m + kPos), mz = Rd<float>(m + kPos + 8);
    float best = 0;
    bool found = false;
    auto consider = [&](std::uintptr_t e) {
        const float x = Rd<float>(e + kPos), y = Rd<float>(e + kPos + 4), z = Rd<float>(e + kPos + 8);
        const float d = (x - mx) * (x - mx) + (z - mz) * (z - mz);
        if (!found || d < best) {
            best = d;
            out[0] = x;
            out[1] = y;
            out[2] = z;
            found = true;
        }
    };
    if (const std::uintptr_t self = Self()) {
        for (int k = -3; k <= 3; ++k) {
            if (k == 0 && g_local.load()) continue;
            const std::uintptr_t e = self + (std::intptr_t)k * (std::intptr_t)kPlayerStride;
            if (!Readable(e, kScale + 12) || P(e) != kVtPlayer) continue;
            if (Rd<float>(e + kScale) < 0.01f) continue;
            consider(e);
        }
    }
    for (const mons::Mon& x : mons::List()) {
        float cur = 0, max = 0;
        if (x.m != m && Readable(x.m + kPos, 12) && mons::Health(x.m, cur, max) && cur > 0) consider(x.m);
    }
    return found;
}

// 仇恨：战斗模式每帧查仇恨表，没有一格「已发现且仇恨 > 0」就退出战斗（0x17）。猎人在场里时游戏自己
// 一直给猎人那格加仇恨；站在看台上没人加，每秒掉约 100，掉到 0 已发现标记清掉，再被补上时就算重新发现、
// 吼一嗓子。所以一直顶着：挑一格在用的（优先已发现、仇恨最高的那格），低于阈值 + 300 就补满并保持已发现。
// 战斗的目标照样由 KeepAggro 改成被操控的怪
std::atomic<int> g_hateLogs{0};
void KeepHate(std::uintptr_t other)
{
    static const bool codeOk = CodeIs(kHateAdd, {0x80, 0xB9, 0x90, 0x03, 0x00, 0x00, 0x00}) &&
                               CodeIs(kHateMarkAware, {0x48, 0x63, 0xC2, 0x48, 0x6B, 0xD0, 0x58});
    if (!codeOk) {
        if (g_hateLogs.exchange(1000) < 1000) Log("仇恨：仇恨表函数字节不匹配，未补仇恨");
        return;
    }
    const std::uintptr_t t = other + kHate;
    std::uint8_t tb[kHateThreshold + 4];   // 每帧调：整张表一次读进来，不逐个字段查内存
    if (!Readable(t, sizeof(tb))) return;
    std::memcpy(tb, reinterpret_cast<const void*>(t), sizeof(tb));
    auto f32 = [&](std::size_t o) { float v; std::memcpy(&v, tb + o, 4); return v; };
    int slot = -1;
    bool slotAware = false;
    float slotHate = 0;
    for (int i = 0; i < kHateSlots; ++i) {
        const std::size_t e = kHateSlot0 + i * kHateStride;
        if (!tb[e + kHateUsed] || tb[e + kHateOff]) continue;
        const bool aware = tb[e + kHateAware] != 0;
        const float h = f32(e + kHateValue);
        if (slot < 0 || (aware && !slotAware) || (aware == slotAware && h > slotHate)) {
            slot = i;
            slotAware = aware;
            slotHate = h;
        }
    }
    if (slot < 0) return;
    const float threshold = std::fmax(f32(kHateThreshold), 1.0f);
    if (slotAware && slotHate >= threshold + 300.0f) return;
    reinterpret_cast<void (*)(std::uintptr_t, int, float)>(kHateAdd)(t, slot, kHateMax - slotHate);
    reinterpret_cast<void (*)(std::uintptr_t, int)>(kHateMarkAware)(t, slot);
    if (!slotAware && g_hateLogs.load() < 6) {
        ++g_hateLogs;
        Log("仇恨：%s 的仇恨表没有已发现的目标，第 %d 格补到 %.0f", mons::Name(Rd<std::uint32_t>(other + kMonType)), slot,
            Rd<float>(t + kHateSlot0 + slot * kHateStride + kHateValue));
    }
}

// ---- 领地争夺（模式 0x14）----
// 12-07 两次出问题都是插件插手了互斗：
//  · 0x14 里的怪目标被换成被操控的黑龙：黑龙没有配套的互斗动作，被游戏直接放倒；
//  · 金狮子拉冰呪龙互斗时，插件改了冰呪龙的目标、改两边的模式请求（游戏每帧又改回 0x14，改不动）：
//    冰呪龙没跟上，金狮子卡在对位等待（GRAPPLE_WITH_EM124_ADJUST_WAIT）里 39 秒，用户接手才恢复。
// 现在：没被操控的怪之间的互斗不插手，打完再拉回来；对方是被操控的怪（不会配合）就拦下 AI 发的互斗动作；
// 还卡住的（0x14 里同一个动作 8 秒没换）放待机，再拦 2 秒它在 0x14 里发的动作（用户接手金狮子时就是这样恢复的：
// 待机打断等待，AI 再发的开打动作被拦，之后照常出招）
std::uintptr_t AiOf(std::uintptr_t m)
{
    const std::uintptr_t ai = m ? P(m + kAiData) : 0;
    if (!ai || P(ai + kAiOwner) != m) return 0;
    const std::uintptr_t vt = P(ai);
    return vt >= kRdataLo && vt < kRdataHi ? ai : 0;
}

bool InFight(std::uintptr_t ai)
{
    return Rd<std::int32_t>(ai + kAiMode) == kModeMonsterFight || Rd<std::int32_t>(ai + kAiModeReq) == kModeMonsterFight;
}

// m 在互斗，或者正被别的怪拉进互斗（那只在 0x14、目标是 m；被拉的一方晚几百毫秒才进 0x14）
std::atomic<int> g_fightLogs{0};
bool FightInvolved(std::uintptr_t m, std::uintptr_t ai)
{
    std::uintptr_t with = 0;
    if (InFight(ai)) {
        with = P(ai + kAiTarget);
    } else {
        for (const mons::Mon& x : mons::List()) {
            if (x.m == m || !mons::LargeType(x.type) || Controlled(x.m)) continue;   // 被操控的怪的 AI 想互斗也打不成
            const std::uintptr_t a = AiOf(x.m);
            if (a && InFight(a) && P(a + kAiTarget) == m) { with = x.m; break; }
        }
        if (!with) return false;
    }
    if (g_fightLogs.load() < 160 && (g_fightLogs.fetch_add(1) & 7) == 0) {
        const std::uint32_t wt = with ? Rd<std::uint32_t>(with + kMonType) : 0;
        Log("互斗：%s 和 %s 领地争夺中，不改目标", mons::Name(Rd<std::uint32_t>(m + kMonType)),
            mons::LargeType(wt) ? mons::Name(wt) : "别的对象");
    }
    return true;
}

struct FightWatchState {
    int cur = -1;
    double since = 0;
    double blockUntil = 0;
};
std::mutex g_watchMx;
std::map<std::uintptr_t, FightWatchState> g_watch;
std::atomic<int> g_watchLogs{0};

// 卡死兜底（没被操控的大型怪物，每帧在它的 AI 更新开头调）
void FightWatch(std::uintptr_t m)
{
    const std::uintptr_t ai = AiOf(m);
    const int cur = Rd<int>(m + kActCur + 4);
    const double now = Now();
    {
        std::lock_guard<std::mutex> lk(g_watchMx);
        if (!ai || !InFight(ai)) {
            g_watch.erase(m);
            return;
        }
        FightWatchState& w = g_watch[m];
        if (w.cur != cur) {
            w.cur = cur;
            w.since = now;
            return;
        }
        if (now - w.since < 8.0) return;
        w.since = now;
        w.blockUntil = now + 2.0;
    }
    // 待机：动作表读过就按名字找（会飞的在天上用空中待机），没读过用 1（金狮子、冰呪龙、煌黑龙都是 1）
    const std::uint32_t type = Rd<std::uint32_t>(m + kMonType);
    Names names;
    {
        std::lock_guard<std::mutex> lk(g_namesMx);
        const auto it = g_names.find(type);
        if (it != g_names.end()) names = it->second;
    }
    int idle = 1;
    std::string name;
    if (names) {
        const std::vector<std::string>& t = *names;
        if (cur >= 0 && cur < (int)t.size()) name = t[cur];
        const bool fly = Rd<int>(m + kFlying) == 1;
        if (type == kFatalis) {
            static constexpr int kFatalisIdle[3] = {1, 2, 3};   // 同 Ctl::kFatalisIdle
            idle = kFatalisIdle[PrefixStance(name, fly ? kFly : kL2)];
        } else {
            const char* want = fly ? "ACTION::IDLE_FLY" : "ACTION::IDLE";
            for (int i = 0; i < (int)t.size(); ++i)
                if (t[i] == want) { idle = i; break; }
        }
    } else if (type == kFatalis) {
        return;   // 黑龙三种姿态待机不同，不知道姿态就不动它
    }
    using Fn = bool (*)(std::uintptr_t, std::uint32_t);
    t_ourCall = true;
    const bool ok = reinterpret_cast<Fn>(kLaunchAction)(m, (std::uint32_t)idle);
    t_ourCall = false;
    if (g_watchLogs.fetch_add(1) < 20)
        Log("互斗：%s 卡在动作 %d（%s）8 秒，改为待机 %d，返回 %d", mons::Name(type), cur, name.c_str(), idle, ok);
}

// 仇恨：别的大型怪物的 AI 目标不是被操控的怪时，照游戏自己锁定怪物目标的做法改过来（弱引用赋值 + 目标类型）。
// 在那只怪的 AI 更新开头调（AI 线程），不打断它正在做的动作，下一次出招就冲着被操控的怪来
std::atomic<int> g_aggroLogs{0};
void KeepAggro(std::uintptr_t other, std::uintptr_t mon)
{
    float cur = 0, max = 0;
    if (!mons::Health(other, cur, max) || cur <= 0 || !mons::Health(mon, cur, max) || cur <= 0) return;
    const std::uintptr_t ai = P(other + kAiData);
    if (!ai || !Readable(ai + kAiTarget, 8) || P(ai + kAiOwner) != other) return;
    const std::uintptr_t vt = P(ai);
    if (vt < kRdataLo || vt >= kRdataHi) return;
    if (FightInvolved(other, ai)) return;   // 互斗中不插手（见上），仇恨也不补
    KeepHate(other);
    // 在找目标、闲逛（模式 5–8）或没仇恨模式（0x17），又没有别的请求：照游戏的写法拉进战斗模式
    //（发怒中请求 0xC，否则 9）。别的模式（硬直、进怒……）交给游戏
    const std::int32_t mode = Rd<std::int32_t>(ai + kAiMode), req = Rd<std::int32_t>(ai + kAiModeReq);
    const bool idle = mode >= 5 && mode <= 8 && (req == 5 || req == 6);
    const bool noHate = mode == kModeNoHate && req == kModeNoHate;
    if (idle || noHate)
        Wr<std::int32_t>(ai + kAiModeReq, (Rd<std::uint32_t>(other + kEmFlags) & 1) ? kModeReqCombatRage : kModeReqCombat);
    const std::uintptr_t was = P(ai + kAiTarget);
    if (was == mon) return;
    static const bool codeOk = CodeIs(kRefAssign, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57});
    if (!codeOk) {
        if (g_aggroLogs.exchange(1000) < 1000) Log("仇恨：弱引用赋值函数字节不匹配，未修改目标");
        return;
    }
    using RefAssignFn = void (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t);
    reinterpret_cast<RefAssignFn>(kRefAssign)(kRefManager, mon, ai + kAiTarget);
    if (g_aggroLogs.load() < 20) {
        ++g_aggroLogs;
        const std::uintptr_t self = Self();
        Log("仇恨：怪物 %p（%u）的目标由 %s 改为被操控的怪物（模式 0x%X）", (void*)other, Rd<std::uint32_t>(other + kMonType),
            !was ? "无" : was == self ? "自己的猎人" : P(was) == kVtPlayer ? "其他猎人" : "其他对象", mode);
    }
}

// 调游戏自己的进怒函数（红眼愤怒）。已经在怒的不再调
void Enrage(std::uintptr_t m)
{
    if (Rd<int>(m + kRageActive) != 0) return;
    if (!CodeIs(kEnrage, {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x81, 0x28, 0x01, 0x00, 0x00})) {
        Log("操控：进怒函数字节不匹配，未调用");
        return;
    }
    using Fn = bool (*)(std::uintptr_t);
    const bool ok = reinterpret_cast<Fn>(kEnrage)(m + kRageState);
    Log("操控：进怒%s", ok ? "成功" : "失败，当前状态不允许");
}

// 同一招的两个版本（黑龙）：按目标（瞄准点）在左边还是右边、离得近还是远，选一个。
// side：a = 目标在左，b = 目标在右；不是 side 的：a = 近，b = 远（名字里的 NEAR / FAR）
struct Variant { int a, b; bool side; };
const Variant kVariants[] = {
    {84, 86, true},    // 四足正面地毯火 L / R
    {156, 155, true},  // 360度火 左 / 右
    {33, 34, false},   // 小拍：近（后退）/ 远（原地）
    {35, 36, false},   // 大拍
    {79, 80, false},   // 大咬
};

int PickVariant(std::uintptr_t m, int id, float nearDist)
{
    for (const Variant& v : kVariants) {
        if (id != v.a && id != v.b) continue;
        const float dx = Rd<float>(m + kTargetPoint0) - Rd<float>(m + kPos);
        const float dz = Rd<float>(m + kTargetPoint0 + 8) - Rd<float>(m + kPos + 8);
        if (v.side) {
            const float yaw = YawOf(m) * kPi / 180.0f;
            const float right = -dx * std::cos(yaw) + dz * std::sin(yaw);   // 右边是 (-cos, sin)（和走路时摇杆往右一致）
            if (std::fabs(right) < 1.0f) return id;                          // 正前方：按配置里写的
            return right < 0 ? v.a : v.b;
        }
        return std::sqrt(dx * dx + dz * dz) < nearDist ? v.a : v.b;
    }
    return id;
}

// ---------------------------------------------------------------------------
//  输入：这一帧的手柄、键鼠、镜头朝向
// ---------------------------------------------------------------------------
struct Input {
    unsigned held = 0, pressed = 0;     // 手柄按钮（XINPUT_GAMEPAD_* + pad::kLT / kRT）
    float lx = 0, ly = 0;               // 移动方向（左摇杆，没推时用 WASD）
    std::bitset<256> keysHeld, keysPressed;
    bool hasCam = false;
    float camYaw = 0;                   // 镜头水平朝向（度）
};

// 本机玩家的操作：主循环每帧读手柄键鼠放进来（PumpLocal），本机跑这只怪的 AI 时由控制器取走
std::shared_ptr<Feed> g_localFeed = std::make_shared<Feed>();
constexpr ULONGLONG kStaleMs = 500;    // 操作超过这么久没更新：当作什么都没按（队友卡住、掉线）

Input FromFeed(Feed& f)
{
    const Feed::Taken t = f.Take(::GetTickCount64(), kStaleMs);
    Input in;
    in.held = t.frame.held;
    in.lx = t.frame.lx;
    in.ly = t.frame.ly;
    in.keysHeld = t.frame.keys;
    in.hasCam = t.frame.hasCam;
    in.camYaw = t.frame.camYaw;
    in.pressed = t.pressed;
    in.keysPressed = t.keysPressed;
    return in;
}

// 这一条键位现在能不能用：阶段、怒
bool UsableFor(const Binding& b, int phase, bool enraged)
{
    if (!(b.phases & (1u << (phase - 1)))) return false;
    return b.rage < 0 || (b.rage == 1) == enraged;
}

// ---------------------------------------------------------------------------
//  一只被操控的怪
// ---------------------------------------------------------------------------
// 游戏发起的动作（受击、招式自己接下一段、放行的转阶段）：LaunchAction 钩子里记下，Think 拿着锁时处理。
// 钩子里不能等 mx：Think 拿着它调 LaunchAction，游戏内部如果也有锁，两个线程会互等卡死
struct LaunchEvent {
    int id;
    bool special;                       // AI 发起、放行的（转阶段 / 劫火 / 进怒吼叫 / 硬直……）
};

struct Run {                            // 正在连放的一串动作
    std::vector<int> seq;
    std::size_t idx = 0;
    bool active = false;
    bool chain = false;                 // 连招（+）：每段等前一段连同游戏自己接的后续放完再放
    double segStart = 0;
};

class Ctl {
public:
    Ctl(std::uintptr_t mon, int kind, Names names) : m(mon), kind(kind), names(std::move(names)) {}

    const std::uintptr_t m;
    const int kind;
    const Names names;                  // 这只怪的动作名（不为空）
    std::recursive_timed_mutex mx;      // 状态：主循环线程（开关）和 AI 线程（每帧决定）都会碰
    std::shared_ptr<Feed> feed;         // 操作从这里取：本机玩家的，或者队友传来的
    std::uint64_t peer = 0;             // 队友操控的：它的 SteamID（0 = 本机玩家）
    std::shared_ptr<const Config> peerCfg;   // 队友的设置（std::atomic_load / atomic_store）
    std::atomic<bool> dead{false};      // 倒下了（队友操控的：交还 AI，不再接手）

    // 认键、走路、AI 放行用谁的设置：本机玩家的用本机的，队友的用它传来的
    std::shared_ptr<const Config> Settings() const
    {
        if (!peer) return Cfg();
        std::shared_ptr<const Config> c = std::atomic_load(&peerCfg);
        return c ? c : Cfg();
    }
    bool Thinking() const { return ::GetTickCount64() - thinkAt.load() < 500; }   // 本机在跑它的 AI

    // 钩子线程碰的（不拿 mx）
    std::mutex evMx;                    // 只在压入 / 取出时短暂持有，持有期间不调游戏函数
    std::vector<LaunchEvent> events;
    std::atomic<ULONGLONG> aiWantsAt{0};   // AI 最近一次想发新动作（被拦下）：说明当前动作在它看来已经结束了
    std::atomic<ULONGLONG> thinkAt{0};     // 最近一次 Think（游戏调 AI 更新）
    std::atomic<int> blockedLogs{0};
    std::atomic<int> lastBlocked{-1};
    std::atomic<int> stanceShown{kL2};  // 给面板看的招式表（渲染线程读）
    std::atomic<bool> enraged{false};
    // 边走边转（朝向是直接写的）：发给别的机器，让它们的副本跟上
    std::atomic<ULONGLONG> steerAt{0};
    std::atomic<float> steerYaw{0}, steerRate{0};
    std::atomic<int> steerAct{-1};
    std::atomic<bool> peerAim{true};    // 队友操控的：它那边自动瞄准开着没有（状态包里带）

    // 副本（AI 不在本机跑）：位置跳变诊断（ReplicaTick，只在主循环线程里碰）
    bool repHave = false;
    float repPos[3] = {0, 0, 0};
    int jumpLogs = 0;
    bool steerLogged = false;
    bool targetLogged = false;

    // 主循环替 Think 续心跳（MainTick，只在主循环线程里碰）
    int tickCur = -1;
    float tickFrame = -1;
    int keepLogged = -1;                // 上次记「由主循环维持」的动作，同一个动作只记一次
    bool aliveDieLogged = false;        // 「动作是死亡、血量没到 0」记过一次

    void Init();                        // 拿着 mx 调：从当前动作接手
    bool Think(const Config& cfg, bool& stop);   // 返回 true = 这一帧替 AI 做了决定；stop = 怪物倒下了
    const std::string& Name(int id) const
    {
        static const std::string empty;
        return (id >= 0 && id < (int)names->size()) ? (*names)[id] : empty;
    }
    int Table() const
    {
        if (kind == kKindRajang) return kRajangMoves;
        if (kind == kKindAlatreon) return stance == kFly ? kAlatreonFly : kAlatreonMoves;
        if (kind == kKindVelkhana) return stance == kFly ? kVelkhanaFly : kVelkhanaMoves;
        return (high && stance == kL2) ? kHigh : stance;
    }
    int Phase() const { return kind == kKindFatalis ? g_phase.load() : 1; }
    void ClearQueue() { queued.clear(); }
    // 齐吼特殊版：直接发起吼叫（刚接手时不再换成待机，连招、预输入清掉），吼完照常接回操作
    void Roar(int id)
    {
        firstTick = false;
        run = Run();
        queued.clear();
        queuedEnrage = queuedChain = false;
        Launch(id);
    }
    void Settle(int cur, const std::string& name);

private:
    void Launch(int id);
    void StartRun(const Config& cfg, std::vector<int> seq, bool enrage, bool chain);
    void HandleLaunches(double now);
    const Binding* Match(const Config& c, const Input& in) const;
    int Idle() const
    {
        if (kind == kKindFatalis) return kFatalisIdle[stance];
        return stance == kFly ? idleFlyId : idleId;
    }
    int Turn() const   // -1 = 没有转身动作（只边走边转）
    {
        if (kind == kKindFatalis) return kFatalisTurn[stance];
        return stance == kFly ? turnFlyId : turnId;
    }
    int Walk(const MonCfg& mc) const
    {
        if (kind == kKindFatalis && stance != kFly) return kFatalisWalk[stance];
        if (stance == kFly) return mc.flyMove > 0 ? mc.flyMove : Idle();   // 飞行移动设成 0：悬停原地转向
        return walkId;
    }
    // 这个动作要在什么姿态下放（落地动作名以 L2_/L4_ 开头，但要在飞行中放）。金狮子、煌黑龙按招式表，不另外查
    // 会飞的怪放的这个动作打完在天上还是地上，知道的放出来就按它算（接着按的招查打完之后的那张表）；-1 = 不知道。
    // 煌黑龙照 mhwi-ai 的分类（AlatreonEnd）；冰呪龙看动作名：起飞、急速上升、_TO_FLY 飞起来，降落、急速下降、_TO_GROUND 落地
    //（急速上升 / 下降在它的行为树里也是先确保在地面 / 在飞再放）
    int EndStance(int cur, const std::string& n) const
    {
        if (kind == kKindAlatreon) return AlatreonEnd(cur);
        if (kind != kKindVelkhana) return -1;
        const std::string b = Base(n);
        if (Has(b, "TAKE_OFF") || b == "SUDDEN_RISE" || EndsWith(b, "_TO_FLY")) return kFly;
        if (Has(b, "LANDING") || b == "SUDDEN_DROP" || EndsWith(b, "_TO_GROUND")) return kL2;
        return -1;
    }
    // 起飞、降落这类姿态在中途变的动作：不按「取消后摇」提前打断，免得半空放地面招、地上放空中招
    bool Shift(int cur, const std::string& n) const
    {
        if (kind == kKindAlatreon) return AlatreonShift(cur);
        return kind == kKindVelkhana && EndStance(cur, n) >= 0;
    }
    // 会飞的怪现在（做完这个动作之后）在地面还是在飞。起降招按打完的算；别的冰呪龙读游戏的飞行标志
    //（AI 的 flying() 条件读的就是它），煌黑龙按招式表和动作名
    int FlyStance(int cur, const std::string& n, bool finished) const
    {
        if (kind == kKindVelkhana) {
            const int end = EndStance(cur, n);
            return end >= 0 ? end : Rd<int>(m + kFlying) == 1 ? kFly : kL2;
        }
        return AlatreonStance(cur, n, finished, stance);
    }
    // 排着的招是按下时那张表里的：之后姿态变了（落地、被打下来）就不放，免得地上放空中招、瞬移回天上
    bool QueueStale()
    {
        if (queued.empty() || !Flyer(kind) || queuedTable == Table()) return false;
        Log("操控：姿态已变，预输入 %s 作废", queuedLabel.c_str());
        queued.clear();
        queuedEnrage = queuedChain = false;
        return true;
    }
    int NeedStance(int id) const
    {
        if (kind != kKindFatalis) return stance;
        const std::string& n = Name(id);
        return Has(n, "LANDING") ? kFly : PrefixStance(n, stance);
    }

    static constexpr int kFatalisIdle[3] = {1, 2, 3};
    static constexpr int kFatalisWalk[3] = {9, 10, 0};   // 飞行移动用的动作在配置里（FlyMove）
    static constexpr int kFatalisTurn[3] = {23, 24, 25}; // 转身（朝瞄准点转）：急转弯时用

    bool firstTick = false;
    int specialWait = -1;               // AI 刚发起的特殊动作，还没生效
    int lastLaunched = -1;              // 插件最近发起的动作（自己按的吼叫不算 AI 的特殊动作）
    int earlyLogged = -1;               // 预输入太早作废：这个动作里记过日志了（连按别刷屏）
    double specialSince = 0;
    double curSince = 0;                // 当前动作从什么时候开始
    double flyLogAt = 0;
    int flyLogs = 0;
    bool high = false;                  // 高台招式（两足时切过去，招式表换成 [High]）
    double moveRestart = 0;             // 上次重新起步（走路 / 飞行移动自己停了）
    float turnFrom = 0;                 // 转身动作开始时的朝向
    double turnOffUntil = 0;            // 转身动作没转过去：这之前急转弯也只边走边转
    int restartLogs = 0;
    int stance = kL2;
    Run run;
    std::vector<int> queued;            // 出招途中按下的下一招
    bool queuedEnrage = false;
    bool queuedChain = false;
    double queuedSince = 0;
    int queuedTable = -1;               // 排着的招是从哪张招式表按出来的
    std::string queuedLabel;
    int waitFor = -1;                   // 刚发起、还没生效的动作
    double waitSince = 0;
    float lastFrame = -1;
    float lastEnd = -1;
    int wraps = 0;                      // 当前动作的动画绕回开头几次（同一段动画重放，或游戏重新发起同一个动作）
    double frameSince = 0;
    int lastCur = -1;
    double endSince = 0;                // 停在最后一帧从什么时候开始
    double lastTick = 0;
    // 金狮子、煌黑龙：按名字找出来的待机、走路、转身（煌黑龙还有空中待机、空中转身）
    int idleId = 1, walkId = 5, turnId = 43, idleFlyId = 2, turnFlyId = 11;
};

constexpr int Ctl::kFatalisIdle[3];
constexpr int Ctl::kFatalisWalk[3];
constexpr int Ctl::kFatalisTurn[3];

std::mutex g_regMx;
std::map<std::uintptr_t, std::shared_ptr<Ctl>> g_ctls;   // 所有被操控的怪
std::atomic<int> g_count{0};

std::shared_ptr<Ctl> Find(std::uintptr_t m)
{
    if (!m || !g_count.load()) return nullptr;
    std::lock_guard<std::mutex> lk(g_regMx);
    auto it = g_ctls.find(m);
    return it == g_ctls.end() ? nullptr : it->second;
}

std::shared_ptr<Ctl> Local() { return Find(g_local.load()); }

// 出招表：当前招式表的按键 → 招式名，发到聊天框（一行一组，太长分几行）
void ShowMoves(const Config& c, int table, int phase, bool rage)
{
    if (table < 0 || table >= kTables) return;
    std::vector<const Binding*> list;
    for (const Binding& b : c.keys[table])
        if (UsableFor(b, phase, rage)) list.push_back(&b);
    std::sort(list.begin(), list.end(), [](const Binding* a, const Binding* b) { return a->order < b->order; });
    std::string line = std::string("出招表（") + kStanceName[table] + (KindOfTable(table) == kKindFatalis ? " P" + std::to_string(phase) : "") + "）：";
    int items = 0;
    for (const Binding* b : list) {
        const std::string key = g_kbm.load() ? keys::Text(b->keys) : ComboText(b->spec, c.psButtons);
        if (key.empty()) continue;
        const std::string item = key + " " + (!b->label.empty() ? b->label : b->seq.empty() ? std::string() : std::to_string(b->seq[0]));
        if (items >= 6) {
            Chat(line);
            line.clear();
            items = 0;
        }
        line += (items ? "　" : "") + item;
        ++items;
    }
    if (!line.empty()) Chat(line);
}

void Ctl::Launch(int id)
{
    using Fn = bool (*)(std::uintptr_t, std::uint32_t);
    t_ourCall = true;
    const bool ok = reinterpret_cast<Fn>(kLaunchAction)(m, (std::uint32_t)id);
    t_ourCall = false;
    waitFor = id;
    waitSince = Now();
    lastLaunched = id;
    wraps = 0;
    Log("操控：发起动作 %d（%s），姿态 %s，返回 %d", id, Name(id).c_str(), kStanceName[Table()], ok);
}

// 开始放一串。姿态对不上就不放（不自动切换姿态：在空中放地面动作会陷进地里）
void Ctl::StartRun(const Config& cfg, std::vector<int> seq, bool enrage, bool chain)
{
    run = Run();
    if (seq.empty()) return;
    if (kind == kKindFatalis) {
        const int picked = PickVariant(m, seq[0], cfg.mon[kind].nearDistance);
        if (picked != seq[0]) {
            Log("操控：动作 %d 按目标位置替换为 %d（%s）", seq[0], picked, Name(picked).c_str());
            seq[0] = picked;
        }
    }
    if (NeedStance(seq[0]) != stance) {
        Log("操控：动作 %d（%s）与当前姿态 %s 不符，已忽略", seq[0], Name(seq[0]).c_str(), kStanceName[stance]);
        return;
    }
    run.seq = seq;
    run.active = true;
    run.chain = chain && seq.size() > 1;
    run.segStart = Now();
    Launch(run.seq[0]);
    if (enrage) Enrage(m);
}

// 新按下的键对上哪一招：手柄、键鼠各自比，组合里的键越多越优先（L1+✕ 先于 ✕，Shift+左键 先于 左键）
const Binding* Ctl::Match(const Config& c, const Input& in) const
{
    const Binding* best = nullptr;
    int bestN = 0;
    const int phase = Phase();
    const bool rage = enraged.load();
    for (const Binding& b : c.keys[Table()]) {
        if (!UsableFor(b, phase, rage)) continue;
        int n = 0;
        if (b.combo && (in.held & b.combo) == b.combo && (in.pressed & b.combo)) n = __builtin_popcount(b.combo);
        if (!b.keys.empty()) {
            bool all = true, any = false;
            for (int vk : b.keys) {
                all &= in.keysHeld.test(vk) || in.keysPressed.test(vk);   // 刚点了一下就松开的也算
                any |= in.keysPressed.test(vk);
            }
            if (all && any) n = std::max(n, (int)b.keys.size());
        }
        if (n > bestN) { best = &b; bestN = n; }
    }
    return best;
}

// 处理 OnLaunch 记下的游戏发起的动作（拿着 mx 调）
void Ctl::HandleLaunches(double now)
{
    std::vector<LaunchEvent> evs;
    {
        std::lock_guard<std::mutex> ek(evMx);
        evs.swap(events);
    }
    for (const LaunchEvent& e : evs) {
        // 游戏自己重新发起同一个动作（循环段一遍遍重放）：从这次重新计时
        if (e.id == lastCur) ++wraps;
        curSince = now;
        endSince = 0;
        const std::string& n = Name(e.id);
        if (e.special && !Reaction(n)) {
            Log("操控：放行 AI 动作 %d（%s）", e.id, n.c_str());
            run.active = false;
            queued.clear();
            waitFor = -1;
            specialWait = e.id;
            specialSince = now;
            continue;
        }
        Log("操控：游戏发起动作 %d（%s）", e.id, n.c_str());
        // 受击、倒地、骑乘、死亡：连放中的招式作废，等它做完再接手。别的（招式自己接下一段）不管
        if (!Reaction(n)) continue;
        run.active = false;
        queued.clear();
        waitFor = -1;
    }
}

void Ctl::Settle(int cur, const std::string& name)
{
    if (!Flyer(kind)) return;
    const int s = FlyStance(cur, name, true);
    if (s != stance)
        Log("姿态：%s → %s（动作 %d %s，超时，飞行标志 %d）", stance == kFly ? "飞行" : "地面", s == kFly ? "飞行" : "地面", cur,
            name.c_str(), Rd<int>(m + kFlying));
    stance = s;
}

void Ctl::Init()
{
    const int cur = Rd<int>(m + kActCur + 4);
    stance = kL2;
    if (kind == kKindFatalis) stance = AfterStance(Name(cur), kL2);
    else if (Flyer(kind)) stance = FlyStance(cur, Name(cur), false);
    run = Run();
    queued.clear();
    queuedChain = false;
    waitFor = -1;
    lastFrame = -1;
    lastEnd = -1;
    wraps = 0;
    lastTick = 0;
    firstTick = true;
    specialWait = -1;
    high = false;
    aiWantsAt = 0;
    keepLogged = -1;
    moveRestart = 0;
    turnOffUntil = 0;
    restartLogs = 0;
    blockedLogs = 0;
    lastBlocked = -1;
    flyLogs = 0;
    stanceShown = Table();
    {
        std::lock_guard<std::mutex> ek(evMx);
        events.clear();
    }
    if (kind != kKindFatalis) {   // 金狮子、煌黑龙的动作名没有姿态前缀：按名字找，找不到用网友改版里的编号
        const std::vector<std::string>& t = *names;
        auto find = [&](const char* name, int fallback) {
            for (int i = 0; i < (int)t.size(); ++i)
                if (t[i] == name) return i;
            return fallback;
        };
        idleId = find("ACTION::IDLE", 1);
        walkId = find("ACTION::WALK", 5);
        turnId = find("ACTION::TURN", kind == kKindRajang ? 43 : -1);
        Log("操控：%s待机 %d（%s），走路 %d（%s），转身 %d（%s）", KindName(kind), idleId, Name(idleId).c_str(), walkId,
            Name(walkId).c_str(), turnId, Name(turnId).c_str());
        if (Flyer(kind)) {
            idleFlyId = find("ACTION::IDLE_FLY", 2);
            turnFlyId = find("ACTION::TURN_FLY", 11);
            Log("操控：%s空中待机 %d（%s），空中转身 %d（%s），当前%s，飞行标志 %d", KindName(kind), idleFlyId, Name(idleFlyId).c_str(),
                turnFlyId, Name(turnFlyId).c_str(), stance == kFly ? "在飞" : "在地面", Rd<int>(m + kFlying));
        }
    }
}

bool Ctl::Think(const Config& cfg, bool& stop)
{
    const MonCfg& mc = cfg.mon[kind];
    const double now = Now();
    const float dt = lastTick > 0 ? (float)std::fmin(0.1, now - lastTick) : 0.0f;
    // AI 有一阵没更新（单人暂停、开菜单、受击时 AI 停了）：计时整体往后挪，别把停住的帧当成放完、把等待当成超时
    if (lastTick > 0 && now - lastTick > 0.25) {
        const double gap = now - lastTick;
        curSince += gap;
        frameSince += gap;
        if (endSince > 0) endSince += gap;
        run.segStart += gap;
        waitSince += gap;
        specialSince += gap;
        queuedSince += gap;
        moveRestart += gap;
    }
    lastTick = now;
    const ULONGLONG nowMs = ::GetTickCount64();
    if (peer && nowMs - thinkAt.load() >= 500)
        Log("联机：%s的 AI 在本机跑，按队友的操作驱动", KindName(kind));
    thinkAt = nowMs;
    HandleLaunches(now);

    const int cur = Rd<int>(m + kActCur + 4);
    const std::string& name = Name(cur);
    const std::uintptr_t al = P(m + kAnimLayer);
    const float frame = al ? Rd<float>(al + 0x10C) : 0, end = al ? Rd<float>(al + 0x114) : 0;
    // 同一个动作、同一段动画，帧倒回去了：动画绕回开头（自己循环）。换了一段动画（长度不同）不算
    if (cur == lastCur && lastFrame >= 0 && frame + 5.0f < lastFrame && std::fabs(end - lastEnd) < 0.5f) ++wraps;
    lastEnd = end;
    if (frame != lastFrame) { lastFrame = frame; frameSince = now; }
    if (cur != lastCur) { lastCur = cur; endSince = 0; curSince = now; wraps = 0; earlyLogged = -1; }
    enraged = Rd<int>(m + kRageActive) != 0;
    const bool atEnd = end > 0 && frame >= end - 0.01f;
    if (!atEnd) endSince = 0;
    else if (endSince == 0) endSince = now;
    // AI 放行的转阶段 / 劫火：名字带 LOOP 的段落也会放完（最后一段放完就停在空中等 AI 的下一招），
    // 不能当成永远循环，不然一直等下去就卡住了
    const bool special = Allowed(mc, cur) && !Reaction(name) && cur != lastLaunched;
    // 打完 = 停在最后一帧一小会儿（游戏自己接下一段时，这一瞬间也会停在最后一帧，别误判）
    bool finished = (special || !Loops(kind, name)) && end > 0 && ((atEnd && now - endSince >= 0.08) || now - frameSince > 0.3);
    // 按时长兜底（动画 60 帧 / 秒）：起飞放完可能进入悬停、到不了最后一帧；转阶段的循环段同理
    const bool takeOff = Has(name, "TAKE_OFF") || (kind == kKindAlatreon && cur == 14) || (Flyer(kind) && Has(name, "SUDDEN_RISE"));
    if (!finished && end > 0 && (takeOff || (special && IsLoop(name))) && now - curSince > end / 60.0 + 1.0)
        finished = true;
    // 煌黑龙的空中龙魂释放（134）只是起手：动画约 2.2 秒一圈在空中循环，游戏过一会儿才自己接主段
    //（135 / 136，AI 放的那次 2.8 秒才接）。中间不算打完、也不按持续动作截断，等游戏接上；6 秒还没接才算打完
    const bool waitChain = kind == kKindAlatreon && cur == 134;
    // 彩蛋「越飞越高」：自己放的起手 2.5 秒就当打完（赶在游戏接主段之前），回空中待机或者接着放下一次起手。
    // 12-05 的 bug 是 2.73 秒截断，游戏 2.78 秒接主段，太贴了，提前一点保证每次都截得住
    const bool climb = waitChain && cfg.novaClimb && cur == lastLaunched;
    if (waitChain) finished = now - curSince > (climb ? 2.5 : 6.0);
    // 后摇可以按招打断：金狮子的悠悠球、界王拳、抓取落空放到六成以后；自己放的招放到「取消后摇」设的比例以后
    //（游戏自己接的后续、AI 放的动作、循环段、起飞降落这类姿态中途变的不算）
    const bool shift = Shift(cur, name);
    float cutAt = Cancelable(kind, cur) ? 0.6f : 2.0f;
    if (mc.cancelPercent < 100 && cur == lastLaunched && !Reaction(name) && !IsLoop(name) && !takeOff && !shift && !waitChain)
        cutAt = std::fmin(cutAt, mc.cancelPercent / 100.0f);
    const bool lateRecovery = !finished && end > 0 && frame >= end * cutAt;
    // 诊断：黑龙、煌黑龙、冰呪龙飞行相关动作每 0.5 秒记一次高度和帧
    if (kind != kKindRajang && (stance == kFly || Has(name, "FLY") || takeOff || shift || Has(name, "LANDING")) &&
        now - flyLogAt >= 0.5 && flyLogs < 400) {
        flyLogAt = now;
        ++flyLogs;
        Log("飞行：动作 %d（%s），帧 %.1f/%.1f，高度 %.0f，已持续 %.1f 秒，判定结束 %d，飞行标志 %d", cur, name.c_str(), frame, end,
            Rd<float>(m + kPos + 4), now - curSince, finished, Rd<int>(m + kFlying));
    }

    if (IsDead(name)) {   // 倒下了：任务要结束了，手柄交还猎人（剥取、结算）
        if (Down(m)) {
            stop = true;
            return false;
        }
        if (!aliveDieLogged) {
            aliveDieLogged = true;
            Log("操控：%s 当前动作 %d（%s），血量还没到 0，不当作倒下", KindName(kind), cur, name.c_str());
        }
    }
    // 俯冲着地之后的收尾段（落地、转回地面姿态）游戏不会自己接，原本是 AI 发的：俯冲打完就接上它。
    // 不接的话按动作名会当成还在飞，接上飞行待机就又飞起来了
    if (kind == kKindFatalis && finished && waitFor < 0) {
        // 飞天俯冲（转两足）、蓄力火飞天的俯冲段自己就播完了落地，再发收尾会落两次（实测：冲刺段 117 依次
        // 播 60、31、143 帧，最后 143 帧就是落地，收尾 118 又是同样 143 帧）；它们打完直接按落地后的姿态接手。
        // 不转姿态的飞天俯冲（112、113）没见过，还按原来的接收尾
        static const struct { int from, to; } kRushEnd[] = {
            {112, 114}, {113, 114},
        };
        for (const auto& r : kRushEnd)
            if (cur == r.from) {
                run.active = false;
                Launch(r.to);
                return true;
            }
    }
    // AI 放行的特殊动作：生效前和放的过程中都不插手，打完再接回来
    if (specialWait >= 0) {
        if (cur == specialWait || now - specialSince > 1.0) specialWait = -1;
        else return true;
    }
    if (special && !finished && !lateRecovery) {
        run.active = false;
        queued.clear();
        feed->Drop();
        return true;
    }
    // 现在能不能接新动作：打完了、待机走路这类随时可打断的，或者在跑（金狮子的冲锋自己一直循环，不会打完）
    const bool isRun = mc.runAction > 0 && cur == mc.runAction;
    const bool canCut = finished || Interruptible(kind, name) || isRun;
    const bool lastSeg = !run.active || run.idx + 1 >= run.seq.size();
    // 刚接手：开场睡觉、AI 选的招式之类直接换成待机（受击、倒地除外）
    if (firstTick) {
        firstTick = false;
        if (!Interruptible(kind, name) && !isRun && !Has(name, "DAMAGE")) { Launch(Idle()); return true; }
    }

    // 刚发起的动作还没生效：这一帧不做决定（按键留到下一帧再取）
    if (waitFor >= 0) {
        if (cur == waitFor) {
            waitFor = -1;
        } else if (now - waitSince > 0.5) {
            if (run.active && run.chain && waitFor == run.seq[run.idx]) {
                Log("操控：连招第 %d 段（%s）没放出来，结束连招", (int)run.idx + 1, Name(waitFor).c_str());
                run.active = false;
            }
            waitFor = -1;
        } else {
            return true;
        }
    }

    if (kind == kKindFatalis && (finished || Interruptible(kind, name)))
        stance = finished ? AfterStance(name, stance) : PrefixStance(name, stance);
    // 会飞的怪：起降招、知道打完在哪的招放出来就切（出招表跟着换，中途按的招查打完之后的那张表）；别的等打完或者可打断
    if (Flyer(kind) && (EndStance(cur, name) >= 0 || finished || Interruptible(kind, name))) {
        const int s = FlyStance(cur, name, finished);
        if (s != stance)
            Log("姿态：%s → %s（动作 %d %s，飞行标志 %d）", stance == kFly ? "飞行" : "地面", s == kFly ? "飞行" : "地面", cur,
                name.c_str(), Rd<int>(m + kFlying));
        stance = s;
    }
    if (high && stance != kL2) {
        high = false;
        Log("操控：离开两足，高台招式关闭");
    }
    stanceShown = Table();
    const Input in = FromFeed(*feed);

    float camYaw = YawOf(m);
    if (in.hasCam) camYaw = in.camYaw;
    const bool moving = in.lx != 0 || in.ly != 0;
    const float wantYaw = moving ? Wrap(camYaw - std::atan2(in.lx, in.ly) * 180.0f / kPi) : camYaw;
    // 出招瞄准：自动瞄准最近的目标；没有（或关了）就朝摇杆方向，没推摇杆朝镜头方向。走路时下面改成正前方。
    // 黑龙飞行中没在出招：瞄准点放正前方、和自己一样高。飞行时黑龙会往瞄准点的高度飞，
    // 放在地面上（猎人脚下）它就一路往下、关着碰撞直接陷进地里
    const bool airborne = (kind == kKindFatalis && (stance == kFly || Has(name, "FLY") || Has(name, "TAKE_OFF"))) ||
                          (Flyer(kind) && stance == kFly);
    const bool aimOn = peer ? peerAim.load() : g_aim.load();
    float target[3];
    if (airborne && !run.active) {
        Aim(m, YawOf(m), mc.aimDistance);
    } else if (aimOn && NearestTarget(m, target)) {
        Wr<float>(m + kTargetPoint0, target[0]);
        Wr<float>(m + kTargetPoint0 + 4, target[1]);
        Wr<float>(m + kTargetPoint0 + 8, target[2]);
    } else {
        Aim(m, wantYaw, mc.aimDistance);
    }

    // 新按下的招式：正在出招就排队，排着的还没打出来之前，新按的覆盖它
    if (const Binding* b = (in.pressed || in.keysPressed.any()) ? Match(cfg, in) : nullptr) {
        if (b->mode >= 0) {   // 切换招式表（高台），不放招
            if (kind == kKindFatalis) {
                high = b->mode == kHigh;
                stanceShown = Table();
                Log("操控：%s", high ? "切换为高台招式" : "切换为两足招式");
            }
        } else if (!(run.active ? lateRecovery && lastSeg : canCut || lateRecovery)) {
            // 预输入窗口：离能接下一招（取消后摇点或放完）还早，这一下作废。剩多久算不出来的（循环段、起飞、
            // 等游戏接主段的起手）照旧排队；连招还没到最后一段，算太早
            float left = -1;
            if (mc.preInput < kPreInputOff) {
                if (run.active && !lastSeg) left = 1e9f;
                else if (end > 0 && !Loops(kind, name) && !takeOff && !waitChain)
                    left = std::fmax(0.0f, end * std::fmin(cutAt, 1.0f) - frame) / 60.0f;
            }
            if (left > mc.preInput) {
                if (earlyLogged != cur) {   // 一个动作里只记一次，连按不刷屏
                    earlyLogged = cur;
                    Log("操控：预输入 %s 太早，已作废（当前动作 %d）", b->label.c_str(), cur);
                }
            } else {
                if (!queued.empty() && queued != b->seq) Log("操控：预输入 %s，已覆盖上一条", b->label.c_str());
                if (queued.empty()) queuedSince = now;
                queued = b->seq;
                queuedEnrage = b->enrage;
                queuedChain = b->chain;
                queuedTable = Table();
                queuedLabel = b->label;
            }
        } else {
            if (lateRecovery) Log("操控：动作 %d（%s）收招打断", cur, name.c_str());
            StartRun(cfg, b->seq, b->enrage, b->chain);
            return true;
        }
    }
    // 收招打断：预输入的招到后摇就放
    if (lateRecovery && lastSeg && !queued.empty() && !QueueStale()) {
        Log("操控：动作 %d（%s）收招打断", cur, name.c_str());
        std::vector<int> q;
        q.swap(queued);
        StartRun(cfg, q, queuedEnrage, queuedChain);
        queuedEnrage = queuedChain = false;
        return true;
    }

    // 连放中的一串
    if (run.active) {
        const std::size_t n = run.seq.size();
        if (run.idx + 1 < n && cur == run.seq[run.idx + 1]) {   // 游戏自己接上了下一段
            ++run.idx;
            run.segStart = now;
        }
        const bool segDone = finished || (IsLoop(name) && now - run.segStart > mc.loopTime);
        // 金狮子的奔跑（9 DASH）、煌黑龙的急速上升这类名字不带 LOOP、自己一直循环的动作：放够 LoopTime、也超过一遍动画的时长就算完
        const double segFor = now - run.segStart;
        const bool longDone = segFor > mc.loopTime && (kind == kKindRajang ? (end <= 0 || segFor > end / 60.0 + 0.5)
                                                       : Flyer(kind) && wraps > 0 && !waitChain);
        if (run.chain) {
            // 连招：这一段连同游戏自己接的后续放完了（停在末帧、回到待机），再放下一段；落空就停
            const bool chainDone = segDone || longDone || (cur != run.seq[run.idx] && Interruptible(kind, name));
            if (Has(name, "MISS")) {
                Log("操控：连招第 %d 段落空（%s），结束连招", (int)run.idx + 1, name.c_str());
                run.active = false;
            } else if (!chainDone) {
                return true;
            } else if (run.idx + 1 < n) {
                ++run.idx;
                run.segStart = now;
                Launch(run.seq[run.idx]);
                return true;
            } else {
                run.active = false;
                if (longDone && !finished) { Settle(cur, name); Launch(Idle()); return true; }
            }
        } else if (cur != run.seq[run.idx]) {
            Log("操控：连放中断（预期动作 %d，当前 %d）", run.seq[run.idx], cur);
            run.active = false;
        } else if (!segDone && !longDone) {
            return true;
        } else if (run.idx + 1 < n) {
            ++run.idx;
            run.segStart = now;
            Launch(run.seq[run.idx]);
            return true;
        } else {
            run.active = false;
            if (longDone && !finished) { Settle(cur, name); Launch(Idle()); return true; }
        }
    }
    if (!canCut) {   // 受击、倒地等：等它做完
        // 金狮子、煌黑龙兜底：有的招在平地上放会停在半路。排着的招等太久、一个动作 8 秒还没完，回待机
        if (kind != kKindFatalis && !special && !Reaction(name)) {
            if (!queued.empty() && now - queuedSince > 5.0) {
                Log("操控：动作 %d（%s）一直没结束，队列里的招等了 %.1f 秒，强制回待机", cur, name.c_str(), now - queuedSince);
                Settle(cur, name);
                Launch(Idle());
            } else if (now - curSince > 8.0) {
                Log("操控：动作 %d（%s）超过 8 秒没结束，强制回待机", cur, name.c_str());
                Settle(cur, name);
                Launch(Idle());
            }
        }
        return true;
    }

    if (!queued.empty() && !QueueStale()) {
        std::vector<int> q;
        q.swap(queued);
        StartRun(cfg, q, queuedEnrage, queuedChain);
        queuedEnrage = queuedChain = false;
        return true;
    }

    // 走路 / 跑 / 待机
    if (moving) {
        // 按住 L1 / Shift 跑（设了跑的动作的怪）
        const bool running = mc.runAction > 0 && ((in.held & XINPUT_GAMEPAD_LEFT_SHOULDER) || in.keysHeld.test(VK_SHIFT));
        const int walk = running ? mc.runAction : Walk(mc);
        // 急转弯（走路要转超过 100°、跑超过 40°）：放转身动作，瞄准点放在想去的方向，它自己转过去；转完再走
        const int turn = Turn();
        if (turn >= 0 && cur == turn) {
            Aim(m, wantYaw, mc.aimDistance);
            if (!finished) return true;
            if (std::fabs(Wrap(YawOf(m) - turnFrom)) < 30.0f) {   // 没往瞄准点转：先不用它
                turnOffUntil = now + 2.0;
                Log("操控：转身动作未完成，2 秒内改用边走边转");
            }
        }
        const float sharp = running ? 40.0f : 100.0f;
        if (turn >= 0 && std::fabs(Wrap(wantYaw - YawOf(m))) > sharp && (cur != turn || finished) && now >= turnOffUntil) {
            Aim(m, wantYaw, mc.aimDistance);
            turnFrom = YawOf(m);
            Launch(turn);
            return true;
        }
        if (cur != walk) { Launch(walk); return true; }
        // 走路 / 飞行移动自己结束了（急转弯时常这样：它停下来等 AI 发转身，AI 被拦着，就一直停着）：重新起步。
        // 看三样：AI 想发新动作、停在最后一帧、帧不走了
        const bool aiNext = ::GetTickCount64() - aiWantsAt.load() < 200;
        const bool stuck = aiNext || (atEnd && now - endSince >= 0.15) || now - frameSince > 0.25;
        if (walk != Idle() && stuck && now - moveRestart > 0.4 && now - curSince > 0.3) {
            moveRestart = now;
            aiWantsAt = 0;
            if (restartLogs < 60) {
                ++restartLogs;
                Log("操控：%s已中止（%s），重新起步", stance == kFly ? "飞行移动" : running ? "跑" : "行走",
                    aiNext ? "AI 请求新动作" : (atEnd ? "停在末帧" : "帧未推进"));
            }
            Launch(walk);
            return true;
        }
        const float yaw = YawOf(m);
        const float diff = Wrap(wantYaw - yaw);
        const float step = mc.turnSpeed * dt;
        const float next = std::fabs(diff) <= step ? wantYaw : Wrap(yaw + (diff > 0 ? step : -step));
        SetYaw(m, next);
        steerYaw = next;
        steerRate = dt > 0.001f ? Wrap(next - yaw) / dt : 0.0f;
        steerAct = walk;
        steerAt = ::GetTickCount64();
        // 瞄准点放在正前方：走路动作自己会朝瞄准点转（90° 一档），放正前方它就不转，只按我们给的朝向走
        Aim(m, next, mc.aimDistance);
    } else {
        const int idle = Idle();
        if (cur != idle && (finished || Loops(kind, name) || isRun)) Launch(idle);
    }
    return true;
}

// 动作表：每个怪物编号读一次（同编号的怪动作名都一样）。第一次读到时写一份到设置目录，加新招式时查编号用
Names LoadNames(std::uintptr_t m, std::string& err)
{
    const std::uint32_t type = Rd<std::uint32_t>(m + kMonType);
    const std::uintptr_t ctrl = m + kActionCtrl;
    const std::uintptr_t list = P(ctrl + 0x78);   // 动作集 1
    const int n = Rd<int>(ctrl + 0x80);
    if (!list || n <= 0 || n > 4096) { err = "动作表读取失败"; return nullptr; }
    {
        std::lock_guard<std::mutex> lk(g_namesMx);
        auto it = g_names.find(type);
        if (it != g_names.end() && it->second->size() == (std::size_t)n) return it->second;
    }
    auto names = std::make_shared<std::vector<std::string>>(n);
    // 查过的可读区间都记下来：VirtualQuery 在这个游戏里很慢（大块内存一次要好几毫秒），每个字节查一次的话
    // 一只怪三百多个动作要一秒多（12-07 开场定身一次读四只，主循环卡了 6 秒）；只记上一块也不够，
    // 名字在几块内存之间来回换时还是一直重查（同日又卡了 3 秒）
    const double t0 = Now();
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> ok;
    int queries = 0;
    const auto readable = [&](std::uintptr_t a) {
        for (const auto& r : ok)
            if (a >= r.first && a < r.second) return true;
        MEMORY_BASIC_INFORMATION mbi{};
        ++queries;
        if (a < 0x10000 || !::VirtualQuery(reinterpret_cast<LPCVOID>(a), &mbi, sizeof(mbi))) return false;
        if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
        const std::uintptr_t lo = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress);
        ok.push_back({lo, lo + mbi.RegionSize});
        return true;
    };
    for (int i = 0; i < n; ++i) {
        const std::uintptr_t a = P(list + i * 8);
        const std::uintptr_t s = a ? P(a + 0x20) : 0;
        if (s && readable(s)) {
            char buf[96] = {};
            for (int k = 0; k < 95 && readable(s + k); ++k) {
                buf[k] = Rd<char>(s + k);
                if (!buf[k]) break;
            }
            (*names)[i] = buf;
        }
    }
    {
        std::lock_guard<std::mutex> lk(g_namesMx);
        g_names[type] = names;
    }
    const double t1 = Now();
    if (!g_dataDir.empty()) {
        const std::wstring path = g_dataDir + L"actions_" + std::to_wstring(type) + L".txt";
        HANDLE f = ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (f != INVALID_HANDLE_VALUE) {
            std::string text;
            for (int i = 0; i < n; ++i) text += std::to_string(i) + " " + (*names)[i] + "\r\n";
            DWORD w = 0;
            ::WriteFile(f, text.data(), (DWORD)text.size(), &w, nullptr);
            ::CloseHandle(f);
        }
    }
    Log("动作表：%s %d 个，读取 %.1f ms（查内存 %d 次，%d 块），写文件 %.1f ms", mons::Name(type), n, (t1 - t0) * 1000, queries,
        (int)ok.size(), (Now() - t1) * 1000);
    return names;
}

} // namespace

void SetConfig(std::shared_ptr<const Config> c)
{
    std::lock_guard<std::mutex> lk(g_cfgMx);
    g_cfg = std::move(c);
}

void SetDataDir(const std::wstring& dir) { g_dataDir = dir; }

bool AimOn() { return g_aim.load(); }
bool ToggleAim()
{
    const bool on = !g_aim.load();
    g_aim = on;
    Log("操控：自动瞄准%s", on ? "开启" : "关闭");
    return on;
}
void SetPeerAim(std::uint64_t peer, bool on)
{
    std::lock_guard<std::mutex> lk(g_regMx);
    for (const auto& kv : g_ctls)
        if (kv.second->peer == peer && kv.second->peerAim.exchange(on) != on)
            Log("联机：%s 的自动瞄准%s", KindName(kv.second->kind), on ? "开启" : "关闭");
}

std::uintptr_t Monster() { return g_local.load(); }
int Kind()
{
    const std::shared_ptr<Ctl> c = Local();
    return c ? c->kind : -1;
}
bool Live() { return g_local.load() && pad::Live(); }

bool Any() { return g_count.load() > 0; }
bool Controlled(std::uintptr_t m) { return Find(m) != nullptr; }
int ControlledCount() { return g_count.load(); }
std::uintptr_t ControlledFatalis()
{
    if (!g_count.load()) return 0;
    std::lock_guard<std::mutex> lk(g_regMx);
    for (const auto& kv : g_ctls)
        if (kv.second->kind == kKindFatalis) return kv.first;
    return 0;
}

void MainTick()
{
    const std::shared_ptr<Ctl> c = Local();
    if (!c) return;
    const std::uintptr_t m = c->m;
    if (!Readable(m + kActCur + 4, 4) || !Readable(m + kAnimLayer, 8)) return;
    const int cur = Rd<int>(m + kActCur + 4);
    const std::uintptr_t al = P(m + kAnimLayer);
    const float frame = al && Readable(al + 0x10C, 4) ? Rd<float>(al + 0x10C) : -1.0f;
    const bool moving = cur != c->tickCur || frame != c->tickFrame;   // 动画在走（单人暂停时不走：照旧交还手柄）
    c->tickCur = cur;
    c->tickFrame = frame;
    const std::string& name = c->Name(cur);
    const ULONGLONG nowMs = ::GetTickCount64();
    if (nowMs - c->thinkAt.load() < 200) return;                     // AI 更新在本机照常跑：心跳由 OnThink 给
    // 这只怪的 AI 在队友那边跑：那边在替我驱动，就由这里续心跳；倒下了就停
    bool remote = false;
    {
        std::lock_guard<std::mutex> lk(g_remoteMx);
        remote = g_remoteDriveAt && nowMs - g_remoteDriveAt < 1000 && g_remoteDrive.on;
    }
    if (remote) {
        float hp = 0, maxHp = 0;
        if ((IsDead(name) && Down(m)) || (mons::Health(m, hp, maxHp) && hp <= 0)) {
            Stop();
            Chat("咒灵操术：已停止");
            return;
        }
        if (moving) pad::Beat();
        return;
    }
    if (!moving || !Reaction(name) || IsDead(name)) return;
    pad::Beat();
    if (cur != c->keepLogged) {
        c->keepLogged = cur;
        Log("操控：受击动作 %d（%s）期间 AI 未更新，由主循环维持操控", cur, name.c_str());
    }
}

int CurrentAction(std::string& name)
{
    const std::shared_ptr<Ctl> c = Local();
    if (!c || !Readable(c->m + kActCur + 4, 4)) return -1;
    const int cur = Rd<int>(c->m + kActCur + 4);
    name = c->Name(cur);
    return cur;
}

// 转阶段 / 劫火动作发生时推进阶段（P1转P2：157~167，P2转P3 和 P3 劫火：168~197）
void NotePhase(int id)
{
    int p = g_phase.load();
    if (id >= 157 && id <= 167 && p < 2) p = 2;
    if (id >= 168 && id <= 197) p = 3;
    if (p != g_phase.load()) {
        g_phase = p;
        Log("阶段：进入 P%d（动作 %d）", p, id);
    }
}

void ResetPhase() { g_phase = 1; }

std::shared_ptr<const Config> CurrentConfig() { return Cfg(); }
// 队友那边在替我驱动（本机没跑这只怪的 AI）时，出招表用那边报回来的
bool RemoteDrive(link::Drive& d)
{
    std::lock_guard<std::mutex> lk(g_remoteMx);
    if (!g_remoteDriveAt || ::GetTickCount64() - g_remoteDriveAt > 1000 || !g_remoteDrive.on) return false;
    d = g_remoteDrive;
    return true;
}

int Stance()
{
    const std::shared_ptr<Ctl> c = Local();
    if (!c) return kL2;
    link::Drive d;
    if (!c->Thinking() && RemoteDrive(d) && d.table < kTables && KindOfTable(d.table) == c->kind) return d.table;
    return c->stanceShown.load();
}
int Phase()
{
    const std::shared_ptr<Ctl> c = Local();
    if (!c) return g_phase.load();
    link::Drive d;
    if (!c->Thinking() && RemoteDrive(d) && d.phase >= 1 && d.phase <= 3) return d.phase;
    return c->Phase();
}
bool Enraged()
{
    const std::shared_ptr<Ctl> c = Local();
    if (!c) return false;
    link::Drive d;
    if (!c->Thinking() && RemoteDrive(d)) return d.enraged;
    return c->enraged.load();
}
bool BindingUsable(const Binding& b) { return UsableFor(b, Phase(), Enraged()); }
bool PanelVisible() { return g_panelVisible.load(); }
bool UsingKeyboard() { return g_kbm.load(); }
void SetUsingKeyboard(bool kbm) { g_kbm = kbm; }

bool Health(float& cur, float& max)
{
    const std::uintptr_t m = g_local.load();
    const std::uintptr_t hp = m ? P(m + kHealth) : 0;
    if (!hp || !Readable(hp + 0x60, 8)) return false;
    max = Rd<float>(hp + 0x60);
    cur = Rd<float>(hp + 0x64);
    return max > 0;
}
void SetPanelAvailable(bool ok) { g_panelOk = ok; }

void SetPaused(bool paused)
{
    if (g_paused.exchange(paused) == paused) return;
    if (const std::shared_ptr<Ctl> c = Local()) {
        std::lock_guard<std::recursive_timed_mutex> lk(c->mx);
        c->ClearQueue();
    }
    Log(paused ? "操控：菜单已打开，暂停" : "操控：菜单已关闭，继续");
}

namespace { void QueueRoar(); }

bool Start(std::uintptr_t m, std::string& err)
{
    const int kind = KindOf(Rd<std::uint32_t>(m + kMonType));
    if (kind < 0) { err = "这只怪物不能操控"; return false; }
    Names names = LoadNames(m, err);
    if (!names) return false;
    if (const std::shared_ptr<Ctl> other = Find(m)) {
        err = std::string(KindName(kind)) + "已由队友操控";
        return false;
    }
    auto c = std::make_shared<Ctl>(m, kind, names);
    c->feed = g_localFeed;
    g_localFeed->Clear();
    {
        std::lock_guard<std::recursive_timed_mutex> lk(c->mx);
        c->Init();
    }
    {   // 阶段不按血量推：血量过了线、AI 还没转阶段时仍是上一阶段（见 NotePhase）
        const std::uintptr_t hp = P(m + kHealth);
        const float cur = hp ? Rd<float>(hp + 0x64) : 0, max = hp ? Rd<float>(hp + 0x60) : 0;
        Log("操控：%s 血量 %.0f%%%s", KindName(kind), max > 0 ? cur / max * 100 : 0.0f,
            kind == kKindFatalis ? (std::string("，当前 P") + std::to_string(g_phase.load())).c_str() : "");
    }
    pad::TakePressed();
    keys::Poll();
    keys::TakePressed();
    pad::Beat();
    {
        std::lock_guard<std::mutex> lk(g_regMx);
        g_ctls[m] = c;
        g_count = (int)g_ctls.size();
    }
    // 齐吼特殊版：定身还没放开（UpdateHold 和这里同一个线程），记下每只要吼的。放在登记之后：
    // 被操控的那只要走 Ctl::Roar，不然接手时会把吼叫当成 AI 选的招换成待机
    QueueRoar();
    g_local = m;
    pad::SetCapture(true);
    const int cur = Rd<int>(m + kActCur + 4);
    Log("操控：开始，%s %p，动作 %zu 个，当前动作 %d（%s）", KindName(kind), (void*)m, names->size(), cur,
        c->Name(cur).c_str());
    return true;
}

void Stop()
{
    const std::uintptr_t m = g_local.load();
    if (!m) return;
    pad::SetCapture(false);   // 先放开手柄：下面就算拿不到锁，输入也不会一直被拦着
    g_local = 0;
    g_localFeed->Clear();
    {
        std::lock_guard<std::mutex> lk(g_remoteMx);
        g_remoteDriveAt = 0;
    }
    std::shared_ptr<Ctl> c;
    {
        std::lock_guard<std::mutex> lk(g_regMx);
        auto it = g_ctls.find(m);
        if (it != g_ctls.end()) {
            c = it->second;
            g_ctls.erase(it);
        }
        g_count = (int)g_ctls.size();
    }
    if (c) {
        std::unique_lock<std::recursive_timed_mutex> lk(c->mx, std::chrono::milliseconds(500));
        if (!lk.owns_lock()) {
            Log("操控：停止（状态锁 0.5 秒内未释放）");
            return;
        }
    }
    Log("操控：停止");
}

// ---------------------------------------------------------------------------
//  自制任务开场定身：黑龙 / 煌黑龙和别的大型怪物同场（原版没有这种组合）时，没人操控之前
//  能操控的大型怪物都原地待机：AI 照常跑，但它选的招不放；在走、转身就换成待机，动作打完也接回待机。
//  有人开始操控（本机或队友；联机时看跑 AI 的那台）就放开，这一趟任务不再定身
// ---------------------------------------------------------------------------
namespace {
struct Hold {
    int kind = -1;
    Names names;
    int idle = 1, idleFly = 2;          // 金狮子、煌黑龙、冰呪龙按名字找出来的待机、空中待机
    int lastCur = -1, lastBlocked = -1;
    float lastFrame = -1;
    double frameSince = 0, endSince = 0, launchedAt = 0;
    int launches = 0;
};
std::mutex g_holdMx;
std::map<std::uintptr_t, Hold> g_held;
std::atomic<bool> g_holdOn{false};
bool g_holdReleased = false;            // 主循环线程
int g_holdGone = 0;                     // 连续几次扫描没有大型怪物（主循环线程）
std::atomic<int> g_holdBlockLogs{0};

const std::string& HoldName(const Hold& h, int id)
{
    static const std::string kEmpty;
    return h.names && id >= 0 && id < (int)h.names->size() ? (*h.names)[id] : kEmpty;
}

// 现在该用哪个待机（cur = 当前动作）
int HoldIdle(const Hold& h, std::uintptr_t m, int cur)
{
    static constexpr int kFatalisIdle[3] = {1, 2, 3};   // 同 Ctl::kFatalisIdle
    const bool fly = Rd<int>(m + kFlying) == 1;
    if (h.kind == kKindFatalis) return kFatalisIdle[PrefixStance(HoldName(h, cur), fly ? kFly : kL2)];
    return fly && Flyer(h.kind) ? h.idleFly : h.idle;
}

void HoldOff(const char* why)
{
    if (g_holdOn.exchange(false)) Log("定身：%s", why);
    std::lock_guard<std::mutex> lk(g_holdMx);
    g_held.clear();
}

// 录宣传片用的特殊版（sh build.sh roar，定义 JUREI_ROAR_ALL）：开场定身中有人开始操控，定住的大型怪物一起吼一声。
// 在开始操控时记下每只要吼的动作，各自下一次 AI 更新时发起（发动作要在这只怪自己的更新里）
#ifdef JUREI_ROAR_ALL
constexpr bool kRoarAll = true;
#else
constexpr bool kRoarAll = false;
#endif
std::mutex g_roarMx;
std::map<std::uintptr_t, int> g_roar;   // 怪 → 要吼的动作
double g_roarUntil = 0;                  // 过了这个时间还没发出去的就不发了

int FindAction(const Names& names, const char* n)
{
    if (!names) return -1;
    for (int i = 0; i < (int)names->size(); ++i)
        if ((*names)[i] == n) return i;
    return -1;
}

// 每种怪的吼叫：黑龙按姿态用捆绑咆哮（L2 / L4 / 飞行），金狮子 ROAR，煌黑龙、冰呪龙用发现时的咆哮
int RoarAction(const Hold& h, std::uintptr_t m)
{
    const bool fly = Rd<int>(m + kFlying) == 1;
    switch (h.kind) {
    case kKindFatalis: {
        static const char* const kVoice[3] = {"ACTION::L2_BIND_VOICE", "ACTION::L4_BIND_VOICE", "ACTION::FLY_BIND_VOICE"};
        return FindAction(h.names, kVoice[PrefixStance(HoldName(h, Rd<int>(m + kActCur + 4)), fly ? kFly : kL2)]);
    }
    case kKindRajang:
        return FindAction(h.names, "ACTION::ROAR");
    case kKindAlatreon:
        return FindAction(h.names, fly ? "ACTION::DISCOVER_FLY" : "ACTION::DISCOVER");
    case kKindVelkhana:
        return FindAction(h.names, fly ? "ACTION::DISCOVER_ROAR_FLY" : "ACTION::DISCOVER_ROAR");
    }
    return -1;
}

void QueueRoar()
{
    if (!kRoarAll || !g_holdOn.load()) return;
    std::map<std::uintptr_t, int> list;
    {
        std::lock_guard<std::mutex> lk(g_holdMx);
        for (const auto& [m, h] : g_held) {
            const int id = RoarAction(h, m);
            Log("齐吼：%s 吼叫动作 %d（%s）", KindName(h.kind), id, HoldName(h, id).c_str());
            if (id >= 0) list[m] = id;
        }
    }
    std::lock_guard<std::mutex> lk(g_roarMx);
    g_roar.swap(list);
    g_roarUntil = Now() + 3.0;
}
} // namespace

void UpdateHold(const std::vector<mons::Mon>& list)
{
    int large = 0;
    bool boss = false;
    for (const mons::Mon& x : list) {
        if (!mons::LargeType(x.type)) continue;
        ++large;
        boss |= x.type == kFatalis || x.type == kAlatreon;
    }
    // 怪物都离开了（回到据点、换场景）：下一趟任务重新定身。连续 10 次（约 5 秒）才算，免得任务中途扫漏一次就又定住
    if (!large) {
        if (++g_holdGone >= 10) g_holdReleased = false;
        HoldOff("怪物已离开");
        return;
    }
    g_holdGone = 0;
    if (Any()) {
        g_holdReleased = true;
        HoldOff("已开始操控，怪物放开");
        return;
    }
    if (g_holdReleased || !boss || large < 2) {
        HoldOff("已取消");
        return;
    }
    std::vector<std::pair<std::uintptr_t, int>> fresh;
    {
        std::lock_guard<std::mutex> lk(g_holdMx);
        for (auto it = g_held.begin(); it != g_held.end();) {
            bool here = false;
            for (const mons::Mon& x : list) here |= x.m == it->first;
            it = here ? std::next(it) : g_held.erase(it);
        }
        for (const mons::Mon& x : list) {
            const int kind = KindOf(x.type);
            if (kind >= 0 && mons::LargeType(x.type) && !g_held.count(x.m)) fresh.push_back({x.m, kind});
        }
    }
    for (const auto& [m, kind] : fresh) {   // 动作表第一次读要写文件，不占着锁
        std::string err;
        Hold h;
        h.kind = kind;
        h.names = LoadNames(m, err);
        if (!h.names) continue;   // 刚进场还读不到：下次再试
        const std::vector<std::string>& t = *h.names;
        for (int i = 0; i < (int)t.size(); ++i) {
            if (t[i] == "ACTION::IDLE") h.idle = i;
            if (t[i] == "ACTION::IDLE_FLY") h.idleFly = i;
        }
        Log("定身：%s 原地待机，有人开始操控再放开", KindName(kind));
        std::lock_guard<std::mutex> lk(g_holdMx);
        g_held.emplace(m, std::move(h));
    }
    std::lock_guard<std::mutex> lk(g_holdMx);
    if (!g_held.empty() && !g_holdOn.exchange(true)) {
        g_holdBlockLogs = 0;
        Log("定身：没人操控之前，%d 只怪物原地待机", (int)g_held.size());
    }
}

void HoldTick(std::uintptr_t m)
{
    if (!m || !g_holdOn.load() || Any()) return;
    int idle = -1, cur = -1, kind = -1, n = 0;
    std::string name;
    {
        std::lock_guard<std::mutex> lk(g_holdMx);
        const auto it = g_held.find(m);
        if (it == g_held.end()) return;
        Hold& h = it->second;
        cur = Rd<int>(m + kActCur + 4);
        name = HoldName(h, cur);
        const std::uintptr_t al = P(m + kAnimLayer);
        const float frame = al ? Rd<float>(al + 0x10C) : 0, end = al ? Rd<float>(al + 0x114) : 0;
        const double now = Now();
        if (cur != h.lastCur) { h.lastCur = cur; h.endSince = 0; h.frameSince = now; }
        if (frame != h.lastFrame) { h.lastFrame = frame; h.frameSince = now; }
        const bool atEnd = end > 0 && frame >= end - 0.01f;
        if (!atEnd) h.endSince = 0;
        else if (h.endSince == 0) h.endSince = now;
        idle = HoldIdle(h, m, cur);
        // 动作是死亡、血量没到 0 的也接回待机：自制任务里煌黑龙一进场就是 105 DIE（满血），趴到有人操控为止（12-07 日志）
        if (cur == idle || name.empty() || (IsDead(name) && Down(m))) return;
        // 打完 = 停在最后一帧一小会儿，或者动画不走了（同 Ctl::Think）
        const bool finished = !Loops(h.kind, name) && end > 0 && ((atEnd && now - h.endSince >= 0.08) || now - h.frameSince > 0.3);
        if (!finished && (!Interruptible(h.kind, name) || Reaction(name))) return;
        if (now - h.launchedAt < 0.5) return;
        h.launchedAt = now;
        kind = h.kind;
        n = ++h.launches;
    }
    using Fn = bool (*)(std::uintptr_t, std::uint32_t);
    t_ourCall = true;
    const bool ok = reinterpret_cast<Fn>(kLaunchAction)(m, (std::uint32_t)idle);
    t_ourCall = false;
    if (n <= 20) Log("定身：%s 动作 %d（%s）改为待机 %d，返回 %d", KindName(kind), cur, name.c_str(), idle, ok);
}

bool HoldBlocks(std::uintptr_t m, std::uint32_t id, bool ours, bool fromAi)
{
    if (ours || !fromAi || !m || !g_holdOn.load() || Any()) return false;
    std::lock_guard<std::mutex> lk(g_holdMx);
    const auto it = g_held.find(m);
    if (it == g_held.end()) return false;
    Hold& h = it->second;
    const std::string& name = HoldName(h, (int)id);
    // 受击反应放行，满血的「死亡」不放（见 HoldTick）
    if ((Reaction(name) && !(IsDead(name) && !Down(m))) || (int)id == HoldIdle(h, m, Rd<int>(m + kActCur + 4))) return false;
    if ((int)id != h.lastBlocked && g_holdBlockLogs.fetch_add(1) < 30)
        Log("定身：已拦截 %s 的 AI 动作 %u（%s）", KindName(h.kind), id, name.c_str());
    h.lastBlocked = (int)id;
    return true;
}

bool FightBlocks(std::uintptr_t m, std::uint32_t id, bool ours, bool fromAi)
{
    if (ours || !fromAi || !m || !g_count.load() || Find(m)) return false;   // 只管没被操控的怪
    const std::uintptr_t ai = AiOf(m);
    if (!ai || !InFight(ai)) return false;
    const std::uintptr_t with = P(ai + kAiTarget);
    const bool withCtl = with && Find(with);   // 对方被操控：不会配合，这场打不成
    bool block = withCtl;
    if (!block) {
        std::lock_guard<std::mutex> lk(g_watchMx);
        const auto it = g_watch.find(m);
        block = it != g_watch.end() && Now() < it->second.blockUntil;   // 刚从卡死里拉出来
    }
    if (!block) return false;
    if (g_watchLogs.fetch_add(1) < 20)
        Log("互斗：已拦截 %s 的动作 %u（%s）", mons::Name(Rd<std::uint32_t>(m + kMonType)), id,
            withCtl ? "对方被操控" : "刚从卡住中恢复");
    return true;
}

bool OnLaunch(std::uintptr_t m, std::uint32_t id, bool ours, bool fromAi)
{
    if (!m || ours) return false;
    const std::shared_ptr<Ctl> c = Find(m);
    if (!c || c->dead.load()) return false;
    // 这只怪的 AI 不在本机跑（队友那边在驱动）：不拦、不记，照游戏同步过来的放
    if (!c->Thinking()) return false;
    const auto cfg = c->Settings();
    const MonCfg& mc = cfg->mon[c->kind];
    const bool special = fromAi && mc.aiFilter;
    if (special && !Allowed(mc, (int)id)) {
        c->aiWantsAt = ::GetTickCount64();
        if ((int)id != c->lastBlocked.load() && c->blockedLogs.load() < 300) {
            ++c->blockedLogs;
            c->lastBlocked = (int)id;
            Log("操控：已拦截 AI 动作 %u（%s）", id, c->Name((int)id).c_str());
        }
        return true;
    }
    std::lock_guard<std::mutex> ek(c->evMx);
    if (c->events.size() < 64) c->events.push_back({(int)id, special});
    return false;
}

// 齐吼：这只怪有要吼的就发起。被操控的那只走 Ctl::Launch（状态跟着记，吼完再接回操作），别的直接发
void RoarTick(std::uintptr_t m)
{
    if (!kRoarAll) return;
    int id = -1;
    {
        std::lock_guard<std::mutex> lk(g_roarMx);
        if (g_roar.empty()) return;
        if (Now() > g_roarUntil) {
            Log("齐吼：%d 只 3 秒内没发出去，不发了", (int)g_roar.size());
            g_roar.clear();
            return;
        }
        const auto it = g_roar.find(m);
        if (it == g_roar.end()) return;
        id = it->second;
        g_roar.erase(it);
    }
    if (const std::shared_ptr<Ctl> c = Find(m)) {
        std::lock_guard<std::recursive_timed_mutex> lk(c->mx);
        c->Roar(id);
        Log("齐吼：操控的%s发起 %d", KindName(c->kind), id);
        return;
    }
    using Fn = bool (*)(std::uintptr_t, std::uint32_t);
    t_ourCall = true;
    const bool ok = reinterpret_cast<Fn>(kLaunchAction)(m, (std::uint32_t)id);
    t_ourCall = false;
    Log("齐吼：%s 发起 %d，返回 %d", KindName(KindOf(Rd<std::uint32_t>(m + kMonType))), id, ok);
}

bool OnThink(std::uintptr_t m, bool& skipAi)
{
    skipAi = false;
    if (!m || !g_count.load()) return false;
    RoarTick(m);
    const std::shared_ptr<Ctl> c = Find(m);
    if (!c) {
        // 别的大型怪物：只管仇恨，AI 照常跑。目标是离它最近的、正在被操控的怪
        // （本机玩家的：手柄在本机操控中；队友的：1 秒内收到过它的操作）。小型怪物不管
        if (!mons::LargeType(Rd<std::uint32_t>(m + kMonType))) return false;
        FightWatch(m);
        std::uintptr_t best = 0;
        float bestD = 0;
        {
            const ULONGLONG nowMs = ::GetTickCount64();
            const bool localLive = pad::Live();
            std::lock_guard<std::mutex> lk(g_regMx);
            for (const auto& kv : g_ctls) {
                const Ctl& o = *kv.second;
                if (o.dead.load()) continue;
                if (o.peer ? nowMs - o.feed->At() > 1000 : !localLive) continue;
                const float dx = Rd<float>(kv.first + kPos) - Rd<float>(m + kPos);
                const float dz = Rd<float>(kv.first + kPos + 8) - Rd<float>(m + kPos + 8);
                const float d = dx * dx + dz * dz;
                if (!best || d < bestD) { best = kv.first; bestD = d; }
            }
        }
        if (best) KeepAggro(m, best);
        return false;
    }
    if (c->dead.load()) return false;
    std::lock_guard<std::recursive_timed_mutex> lk(c->mx);
    if (!Find(m)) return false;   // 拿锁之前被停了
    const auto cfg = c->Settings();
    if (m == g_local.load()) pad::Beat();
    bool stop = false;
    const bool ours = c->Think(*cfg, stop);
    if (stop) {
        if (m == g_local.load()) {
            Stop();
            Chat("咒灵操术：已停止");
        } else if (c->peer && !c->dead.exchange(true)) {
            Log("操控：队友操控的%s倒下了，交还 AI", KindName(c->kind));
        }
        return false;
    }
    skipAi = ours && !cfg->mon[c->kind].aiFilter;
    return ours;
}

// ---------------------------------------------------------------------------
//  本机玩家的操作、队友操控的怪
// ---------------------------------------------------------------------------
bool PumpLocal(link::Frame& f, std::vector<link::Press>& fresh)
{
    f = link::Frame();
    fresh.clear();
    if (!Local()) return false;
    keys::Poll();
    const pad::State ps = pad::Read();
    unsigned held = ps.held, pressed = pad::TakePressed();
    float lx = ps.lx, ly = ps.ly;
    std::bitset<256> kh = keys::HeldAll(), kp = keys::TakePressed();
    float kx = (kh.test('D') ? 1.0f : 0.0f) - (kh.test('A') ? 1.0f : 0.0f);
    float ky = (kh.test('W') ? 1.0f : 0.0f) - (kh.test('S') ? 1.0f : 0.0f);
    if (g_paused.load()) {   // 菜单、设置面板开着：按键是给它们的，怪物原地待机
        held = pressed = 0;
        lx = ly = kx = ky = 0;
        kh.reset();
        kp.reset();
    }
    // 出招表跟着最近用的设备显示
    if (pressed || lx != 0 || ly != 0) g_kbm = false;
    else if (kp.any() || kx != 0 || ky != 0) g_kbm = true;
    // 键盘走路：摇杆没推时用 WASD（斜着走按单位长度）
    if (lx == 0 && ly == 0 && (kx != 0 || ky != 0)) {
        const float l = std::sqrt(kx * kx + ky * ky);
        lx = kx / l;
        ly = ky / l;
    }
    f.held = held;
    f.lx = lx;
    f.ly = ly;
    f.keys = kh;
    f.hasCam = CameraYaw(f.camYaw);
    // Share / Tab：出招表显示 / 隐藏（画不出面板时在聊天框列出）
    if ((pressed & XINPUT_GAMEPAD_BACK) || kp.test(VK_TAB)) {
        if (g_panelOk.load()) g_panelVisible = !g_panelVisible.load();
        else ShowMoves(*Cfg(), Stance(), Phase(), Enraged());
    }
    if (pressed || kp.any()) {
        link::Press pr;
        pr.pad = pressed;
        pr.keys = kp;
        fresh.push_back(pr);
        g_localFeed->Push(pr);
    }
    g_localFeed->Set(f, ::GetTickCount64());
    return true;
}

void SetRemote(const std::vector<Remote>& list)
{
    std::vector<std::shared_ptr<Ctl>> gone;
    {
        std::lock_guard<std::mutex> lk(g_regMx);
        for (auto it = g_ctls.begin(); it != g_ctls.end();) {
            const Ctl& c = *it->second;
            bool keep = !c.peer;
            for (const Remote& r : list) keep |= r.mon == it->first && r.peer == c.peer;
            if (keep) {
                ++it;
                continue;
            }
            gone.push_back(it->second);
            it = g_ctls.erase(it);
        }
        g_count = (int)g_ctls.size();
    }
    for (const auto& c : gone) Log("操控：队友不再操控%s %p，交还 AI", KindName(c->kind), (void*)c->m);
    for (const Remote& r : list) {
        if (!r.mon || r.kind < 0 || r.kind >= kKinds || !r.feed || r.mon == g_local.load()) continue;
        if (const std::shared_ptr<Ctl> c = Find(r.mon)) {
            if (c->peer == r.peer && r.cfg) std::atomic_store(&c->peerCfg, r.cfg);
            continue;
        }
        if (!Readable(r.mon + kMonType, 4) || KindOf(Rd<std::uint32_t>(r.mon + kMonType)) != r.kind) continue;
        std::string err;
        Names names = LoadNames(r.mon, err);
        if (!names) {
            Log("操控：队友操控的%s %s", KindName(r.kind), err.c_str());
            continue;
        }
        auto c = std::make_shared<Ctl>(r.mon, r.kind, names);
        c->feed = r.feed;
        c->peer = r.peer;
        c->peerCfg = r.cfg;
        {
            std::lock_guard<std::recursive_timed_mutex> lk(c->mx);
            c->Init();
        }
        {
            std::lock_guard<std::mutex> lk(g_regMx);
            g_ctls[r.mon] = c;
            g_count = (int)g_ctls.size();
        }
        Log("操控：队友操控%s %p（这只怪的 AI 在本机跑时，由队友传来的操作驱动）", KindName(r.kind), (void*)r.mon);
    }
}

void DriveStatus(link::Drive out[link::kMaxKinds])
{
    for (int k = 0; k < link::kMaxKinds; ++k) out[k] = link::Drive();
    std::lock_guard<std::mutex> lk(g_regMx);
    const ULONGLONG now = ::GetTickCount64();
    for (const auto& kv : g_ctls) {
        const Ctl& c = *kv.second;
        if (c.dead.load() || !c.Thinking() || c.kind < 0 || c.kind >= link::kMaxKinds) continue;
        link::Drive& d = out[c.kind];
        d.on = true;
        d.enraged = c.enraged.load();
        d.table = (std::uint8_t)c.stanceShown.load();
        d.phase = (std::uint8_t)c.Phase();
        d.steer = now - c.steerAt.load() < 150 && c.steerAct.load() > 0;
        d.yaw = d.steer ? c.steerYaw.load() : YawOf(c.m);
        d.yawRate = d.steer ? c.steerRate.load() : 0.0f;
        d.act = d.steer ? (std::uint16_t)c.steerAct.load() : 0;
        if (Readable(c.m + kTargetPoint0, 12)) {   // Think 每帧都写（自动瞄准的目标，或摇杆 / 镜头方向）
            d.hasTarget = true;
            for (int i = 0; i < 3; ++i) d.target[i] = Rd<float>(c.m + kTargetPoint0 + i * 4);
        }
    }
}

void NoteThink(std::uintptr_t m)
{
    if (!m) return;
    const ULONGLONG now = ::GetTickCount64();
    Seen* freeSlot = nullptr;
    for (Seen& s : g_seen) {
        const std::uintptr_t x = s.m.load(std::memory_order_relaxed);
        if (x == m) {
            s.at.store(now, std::memory_order_relaxed);
            return;
        }
        if (!freeSlot && (!x || now - s.at.load(std::memory_order_relaxed) > 30000)) freeSlot = &s;
    }
    if (freeSlot) {   // 两个线程抢同一格也没关系：最多少记一帧
        freeSlot->m.store(m, std::memory_order_relaxed);
        freeSlot->at.store(now, std::memory_order_relaxed);
    }
}

bool AiHere(std::uintptr_t m)
{
    const ULONGLONG now = ::GetTickCount64();
    for (const Seen& s : g_seen)
        if (s.m.load(std::memory_order_relaxed) == m) return now - s.at.load(std::memory_order_relaxed) < 20000;
    return false;
}

void SetSteer(int kind, const link::Drive& d, unsigned ageMs)
{
    if (kind < 0 || kind >= link::kMaxKinds || !d.on) return;
    g_steer[kind].d = d;
    g_steer[kind].at = ::GetTickCount64() - ageMs;
}

void ReplicaTick()
{
    std::vector<std::shared_ptr<Ctl>> list;
    {
        std::lock_guard<std::mutex> lk(g_regMx);
        for (const auto& kv : g_ctls) list.push_back(kv.second);
    }
    const ULONGLONG now = ::GetTickCount64();
    for (const std::shared_ptr<Ctl>& c : list) {
        const std::uintptr_t m = c->m;
        if (c->Thinking() || c->dead.load() || !Readable(m + kPos, 12) || !Readable(m + kActCur + 4, 4)) {
            c->repHave = false;
            continue;
        }
        const int cur = Rd<int>(m + kActCur + 4);
        // 位置跳变：一帧挪了 2 米以上（走路一帧几厘米，冲刺也就二三十厘米），多半是游戏的同步把副本拉回去
        const float p[3] = {Rd<float>(m + kPos), Rd<float>(m + kPos + 4), Rd<float>(m + kPos + 8)};
        if (c->repHave) {
            const float dx = p[0] - c->repPos[0], dy = p[1] - c->repPos[1], dz = p[2] - c->repPos[2];
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (dist > 200.0f && c->jumpLogs < 60) {
                ++c->jumpLogs;
                const Steer& s = c->kind >= 0 && c->kind < link::kMaxKinds ? g_steer[c->kind] : g_steer[0];
                Log("联机：%s 副本位置跳变 %.0f（动作 %d %s%s）", KindName(c->kind), dist, cur, c->Name(cur).c_str(),
                    now - s.at < 300 && s.d.steer ? "，边走边转中" : "");
            }
        }
        for (int i = 0; i < 3; ++i) c->repPos[i] = p[i];
        c->repHave = true;
        // 跟上驱动那台的朝向：只在它边走边转、副本也在做同一个动作时（别的动作朝向由游戏自己同步）
        if (c->kind < 0 || c->kind >= link::kMaxKinds) continue;
        const Steer& s = g_steer[c->kind];
        if (!s.at || now - s.at > 300) continue;
        if (!s.d.steer || cur != (int)s.d.act || !Writable(m + kRot, 16)) {
            // 转身、出招朝瞄准点：写成驱动那台的（不然副本按自己的瞄准点转，转错了再被游戏拉回去）
            if (s.d.hasTarget && Writable(m + kTargetPoint0, 12)) {
                if (!c->targetLogged) {
                    c->targetLogged = true;
                    Log("联机：%s 副本开始跟随驱动方的瞄准点", KindName(c->kind));
                }
                for (int i = 0; i < 3; ++i) Wr<float>(m + kTargetPoint0 + i * 4, s.d.target[i]);
            }
            continue;
        }
        if (!c->steerLogged) {
            c->steerLogged = true;
            Log("联机：%s 副本开始跟随驱动方的朝向", KindName(c->kind));
        }
        const float age = std::fmin(0.15f, (float)(now - s.at) / 1000.0f);
        const float target = Wrap(s.d.yaw + s.d.yawRate * age);
        const float yaw = YawOf(m);
        const float diff = Wrap(target - yaw);
        const float next = std::fabs(diff) > 90.0f ? target : Wrap(yaw + diff * 0.5f);
        SetYaw(m, next);
        const std::shared_ptr<const Config> cfg = c->Settings();
        Aim(m, next, cfg->mon[c->kind].aimDistance);
    }
}

void SetRemoteDrive(const link::Drive& d)
{
    if (!d.on) return;   // 没人在驱动：不更新，1 秒后自然过期
    std::lock_guard<std::mutex> lk(g_remoteMx);
    g_remoteDrive = d;
    g_remoteDriveAt = ::GetTickCount64();
}

bool DrivenHere()
{
    const std::shared_ptr<Ctl> c = Local();
    return c && c->Thinking();
}

bool DrivenRemotely()
{
    link::Drive d;
    return g_local.load() && RemoteDrive(d);
}

bool Position(float out[3])
{
    const std::uintptr_t m = g_local.load();
    if (!m || !Readable(m + kPos, 12)) return false;
    out[0] = Rd<float>(m + kPos);
    out[1] = Rd<float>(m + kPos + 4);
    out[2] = Rd<float>(m + kPos + 8);
    return true;
}

bool EarPosition(float out[3])
{
    const std::shared_ptr<Ctl> c = Local();
    if (!c || !Readable(c->m + kPos, 32)) return false;
    const auto cfg = Cfg();
    const MonCfg& mc = cfg->mon[c->kind];
    const float yaw = YawOf(c->m) * kPi / 180.0f;
    out[0] = Rd<float>(c->m + kPos) + std::sin(yaw) * mc.earForward;
    out[1] = Rd<float>(c->m + kPos + 4) + mc.earHeight;
    out[2] = Rd<float>(c->m + kPos + 8) + std::cos(yaw) * mc.earForward;
    return true;
}

bool CameraFollow(std::uintptr_t cam, float out[3])
{
    const std::shared_ptr<Ctl> c = Local();
    if (!c || !Readable(c->m + kPos, 12) || !Readable(cam + kCamPos, 0x30)) return false;
    const std::uintptr_t m = c->m;
    const auto cfg = Cfg();
    const MonCfg& mc = cfg->mon[c->kind];
    if (!mc.camFollow) return false;   // 用游戏原本的镜头
    float dx = Rd<float>(cam + kCamTarget) - Rd<float>(cam + kCamPos);
    float dy = Rd<float>(cam + kCamTarget + 4) - Rd<float>(cam + kCamPos + 4);
    float dz = Rd<float>(cam + kCamTarget + 8) - Rd<float>(cam + kCamPos + 8);
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len > 1e-3f) { dx /= len; dy /= len; dz /= len; }
    else { dx = dy = dz = 0; }
    // 转动中心：身体中部
    const float yaw = YawOf(m) * kPi / 180.0f;
    const float fx = std::sin(yaw), fz = std::cos(yaw);   // 前方（水平）
    const float cx = Rd<float>(m + kPos) + fx * mc.camForward;
    const float cy = Rd<float>(m + kPos + 4) + mc.camHeight;
    const float cz = Rd<float>(m + kPos + 8) + fz * mc.camForward;
    // 镜头在中心的哪个方向（-视线），按水平夹角算椭圆半径：前后用身长，左右用身宽
    float hx = -dx, hz = -dz;
    const float hl = std::sqrt(hx * hx + hz * hz);
    float r = mc.bodyBack;
    if (hl > 1e-3f) {
        hx /= hl;
        hz /= hl;
        const float along = hx * fx + hz * fz;   // cos：和身体前后轴的夹角
        const float side = hx * fz - hz * fx;    // sin
        const float a = std::fmax(1.0f, along >= 0 ? mc.bodyFront : mc.bodyBack), b = std::fmax(1.0f, mc.bodyWidth);
        r = 1.0f / std::sqrt((along * along) / (a * a) + (side * side) / (b * b));
    }
    const float dist = r + mc.camMargin - kGameCamDistance;   // 游戏自己会再往后放 kGameCamDistance
    // 越肩：沿视线右侧偏移（正数往右）
    const float rx = -dz, rz = dx;   // 视线的右边（和走路时摇杆往右一致）
    const float rl = std::sqrt(rx * rx + rz * rz);
    const float sx = rl > 1e-3f ? rx / rl * mc.camShoulder : 0, sz = rl > 1e-3f ? rz / rl * mc.camShoulder : 0;
    out[0] = cx - dx * dist + sx;
    out[1] = cy - dy * dist * (mc.camPitch / 100.0f);   // 往下看时镜头抬多高
    out[2] = cz - dz * dist + sz;
    return true;
}

} // namespace control
