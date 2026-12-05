#include "control.h"
#include "game.h"
#include "keys.h"
#include "log.h"
#include "monsters.h"
#include "pad.h"

#include <xinput.h>

#include <algorithm>
#include <atomic>
#include <bitset>
#include <chrono>
#include <cmath>
#include <cstring>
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

std::atomic<std::uintptr_t> g_mon{0};
std::recursive_timed_mutex g_mx;      // 操控状态：主循环线程（开关）和 AI 线程（每帧决定）都会碰
bool g_firstTick = false;
std::atomic<bool> g_paused{false};     // 菜单开着
std::atomic<int> g_stanceShown{kL2};   // 给面板看的姿态（渲染线程读）
std::atomic<int> g_phase{1};           // 阶段 1..3（转阶段动作发生时推进）
int g_specialWait = -1;               // AI 刚发起的转阶段 / 劫火，还没生效
int g_lastLaunched = -1;              // 插件最近发起的动作（自己按的吼叫不算 AI 的特殊动作）
double g_specialSince = 0;
std::atomic<int> g_blockedLogs{0};
std::atomic<int> g_lastBlocked{-1};
double g_curSince = 0;                // 当前动作从什么时候开始
// 游戏发起的动作（受击、招式自己接下一段、放行的转阶段）：LaunchAction 钩子里记下，OnThink 拿着锁时处理。
// 钩子里不能等 g_mx：OnThink 拿着它调 LaunchAction，游戏内部如果也有锁，两个线程会互等卡死
struct LaunchEvent {
    int id;
    bool special;                     // AI 发起、放行的（转阶段 / 劫火 / 进怒吼叫）
};
std::mutex g_evMx;                    // 只在压入 / 取出时短暂持有，持有期间不调游戏函数
std::vector<LaunchEvent> g_events;
double g_flyLogAt = 0;
int g_flyLogs = 0;
std::atomic<bool> g_enraged{false};
std::atomic<bool> g_panelVisible{true};
std::atomic<bool> g_panelOk{true};
std::atomic<bool> g_kbm{false};        // 最近用的是键鼠（出招表显示键鼠的键）
bool g_high = false;                   // 高台招式（两足时切过去，招式表换成 [High]）
std::atomic<ULONGLONG> g_aiWantsAt{0}; // AI 最近一次想发新动作（被拦下）：说明当前动作在它看来已经结束了
std::atomic<ULONGLONG> g_thinkAt{0};   // 最近一次 OnThink（游戏调 AI 更新）
// 主循环替 OnThink 续心跳（MainTick，只在主循环线程里碰）
int g_tickCur = -1;
float g_tickFrame = -1;
int g_keepLogged = -1;                 // 上次记「由主循环维持」的动作，同一个动作只记一次
double g_moveRestart = 0;              // 上次重新起步（走路 / 飞行移动自己停了）
float g_turnFrom = 0;                  // 转身动作开始时的朝向
double g_turnOffUntil = 0;             // 转身动作没转过去：这之前急转弯也只边走边转
int g_restartLogs = 0;
std::vector<std::string> g_names;     // 动作编号 → ACTION::L2_IDLE 这样的名字
int g_stance = kL2;

// 正在连放的一串动作
struct Run {
    std::vector<int> seq;
    std::size_t idx = 0;
    bool active = false;
    double segStart = 0;
};
Run g_run;
std::vector<int> g_queued;            // 出招途中按下的下一招
bool g_queuedEnrage = false;
int g_waitFor = -1;                   // 刚发起、还没生效的动作
double g_waitSince = 0;
float g_lastFrame = -1;
double g_frameSince = 0;
int g_lastCur = -1;
double g_endSince = 0;                // 停在最后一帧从什么时候开始
double g_lastTick = 0;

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

const std::string& Name(int id)
{
    static const std::string empty;
    return (id >= 0 && id < (int)g_names.size()) ? g_names[id] : empty;
}

bool Has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

int PrefixStance(const std::string& n, int fallback)
{
    if (n.compare(0, 11, "ACTION::L2_") == 0) return kL2;
    if (n.compare(0, 11, "ACTION::L4_") == 0) return kL4;
    if (n.compare(0, 12, "ACTION::FLY_") == 0 || n.compare(0, 13, "ACTION::GLIDE") == 0) return kFly;
    return fallback;
}

// 这个动作做完之后是什么姿态
int AfterStance(const std::string& n, int fallback)
{
    // P1 蓄力火飞天的俯冲段自己带着落地（名字里没写转四足）
    if (n == "ACTION::FLY_ZERO_RANGE_GROUND_RUSH_L" || n == "ACTION::FLY_ZERO_RANGE_GROUND_RUSH_R") return kL4;
    if (Has(n, "SWITCH_FLY")) return kFly;
    if (Has(n, "SWITCH_L4")) return kL4;
    if (Has(n, "SWITCH_L2")) return kL2;
    return PrefixStance(n, fallback);
}

// 随时可以打断的动作：待机、走路、威吓、索敌、转身、滑翔
bool Interruptible(const std::string& n)
{
    static const char* const kSuffix[] = {"_IDLE", "_THREAT", "_WALK", "_SEARCH", "_TURN"};
    if (n.compare(0, 13, "ACTION::GLIDE") == 0) return true;
    for (const char* s : kSuffix) {
        const std::size_t l = std::strlen(s);
        if (n.size() > l && n.compare(n.size() - l, l, s) == 0 && PrefixStance(n, -1) >= 0 &&
            std::count(n.begin(), n.end(), '_') <= 2)
            return true;
    }
    return false;
}

bool IsLoop(const std::string& n) { return Has(n, "_LOOP"); }
// 自己会循环播放、不会停在最后一帧的动作
bool Loops(const std::string& n)
{
    if (n.compare(0, 13, "ACTION::GLIDE") == 0 || IsLoop(n)) return true;
    const bool idle = n.size() > 5 && n.compare(n.size() - 5, 5, "_IDLE") == 0;
    const bool walk = n.size() > 5 && n.compare(n.size() - 5, 5, "_WALK") == 0;
    return (idle || walk) && std::count(n.begin(), n.end(), '_') == 1;
}
bool IsDead(const std::string& n) { return Has(n, "_DIE"); }
// 受击反应：硬直、倒地、骑乘、抓钩、死亡（放完等它做完再接手，期间按的招可以预输入）
bool Reaction(const std::string& n) { return Has(n, "DAMAGE") || Has(n, "RIDE") || IsDead(n); }

const int kIdle[3] = {1, 2, 3};
const int kWalk[3] = {9, 10, 0};   // 飞行移动用的动作在配置里（FlyMove）
const int kTurn[3] = {23, 24, 25};  // 转身（朝瞄准点转）：急转弯时用
const char* const kStanceName[4] = {"两足", "四足", "飞行", "高台"};

// 现在用哪一张招式表：两足时可以切到高台招式
int Table() { return (g_high && g_stance == kL2) ? kHigh : g_stance; }

void Launch(std::uintptr_t m, int id)
{
    using Fn = bool (*)(std::uintptr_t, std::uint32_t);
    t_ourCall = true;
    const bool ok = reinterpret_cast<Fn>(kLaunchAction)(m, (std::uint32_t)id);
    t_ourCall = false;
    g_waitFor = id;
    g_waitSince = Now();
    g_lastLaunched = id;
    Log("操控：发起动作 %d（%s），姿态 %s，返回 %d", id, Name(id).c_str(), kStanceName[g_stance], ok);
}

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

// 招式的瞄准点（目标点 0）：黑龙前方 aimDistance
void Aim(std::uintptr_t m, float yawDeg, float dist)
{
    const float r = yawDeg * kPi / 180.0f;
    Wr<float>(m + kTargetPoint0, Rd<float>(m + kPos) + std::sin(r) * dist);
    Wr<float>(m + kTargetPoint0 + 4, Rd<float>(m + kPos + 4));
    Wr<float>(m + kTargetPoint0 + 8, Rd<float>(m + kPos + 8) + std::cos(r) * dist);
}

// 自动瞄准：离黑龙最近的目标——别的猎人（自己停在原地，不算；联机时猎人在玩家表里挨着排）
// 或别的大型怪物（活着的）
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
            if (k == 0) continue;
            const std::uintptr_t e = self + (std::intptr_t)k * (std::intptr_t)kPlayerStride;
            if (Readable(e, kPos + 12) && P(e) == kVtPlayer) consider(e);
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
// 战斗的目标照样由 KeepAggro 改成黑龙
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

// 仇恨：别的大型怪物的 AI 目标不是被操控的怪时，照游戏自己锁定怪物目标的做法改过来（弱引用赋值 + 目标类型）。
// 在那只怪的 AI 更新开头调（AI 线程），不打断它正在做的动作，下一次出招就冲着黑龙来
std::atomic<int> g_aggroLogs{0};
void KeepAggro(std::uintptr_t other, std::uintptr_t mon)
{
    float cur = 0, max = 0;
    if (!mons::Health(other, cur, max) || cur <= 0 || !mons::Health(mon, cur, max) || cur <= 0) return;
    const std::uintptr_t ai = P(other + kAiData);
    if (!ai || !Readable(ai + kAiTarget, 8) || P(ai) != kVtEmAi || P(ai + kAiOwner) != other) return;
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

// 这个动作要在什么姿态下放（落地动作名以 L2_/L4_ 开头，但要在飞行中放）
int NeedStance(int id)
{
    const std::string& n = Name(id);
    return Has(n, "LANDING") ? kFly : PrefixStance(n, g_stance);
}

// 开始放一串。姿态对不上就不放（不自动切换姿态：在空中放地面动作会陷进地里）
// 调游戏自己的进怒函数（红眼愤怒）。已经在怒的不再调
void Enrage(std::uintptr_t m)
{
    if (g_enraged.load()) return;
    if (!CodeIs(kEnrage, {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x81, 0x28, 0x01, 0x00, 0x00})) {
        Log("操控：进怒函数字节不匹配，未调用");
        return;
    }
    using Fn = bool (*)(std::uintptr_t);
    const bool ok = reinterpret_cast<Fn>(kEnrage)(m + kRageState);
    Log("操控：进怒%s", ok ? "成功" : "失败，当前状态不允许");
}

// 同一招的两个版本：按目标（瞄准点）在左边还是右边、离得近还是远，选一个。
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
            const float right = -dx * std::cos(yaw) + dz * std::sin(yaw);   // 黑龙的右边是 (-cos, sin)（和走路时摇杆往右一致）
            if (std::fabs(right) < 1.0f) return id;                          // 正前方：按配置里写的
            return right < 0 ? v.a : v.b;
        }
        return std::sqrt(dx * dx + dz * dz) < nearDist ? v.a : v.b;
    }
    return id;
}

void StartRun(std::uintptr_t m, std::vector<int> seq, bool enrage = false)
{
    g_run = Run();
    if (seq.empty()) return;
    const int picked = PickVariant(m, seq[0], Cfg()->nearDistance);
    if (picked != seq[0]) {
        Log("操控：动作 %d 按目标位置替换为 %d（%s）", seq[0], picked, Name(picked).c_str());
        seq[0] = picked;
    }
    if (NeedStance(seq[0]) != g_stance) {
        Log("操控：动作 %d（%s）与当前姿态 %s 不符，已忽略", seq[0], Name(seq[0]).c_str(), kStanceName[g_stance]);
        return;
    }
    g_run.seq = seq;
    g_run.active = true;
    g_run.segStart = Now();
    Launch(m, g_run.seq[0]);
    if (enrage) Enrage(m);
}

// 这一条键位现在能不能用：阶段、怒
bool Usable(const Binding& b)
{
    if (!(b.phases & (1u << (g_phase.load() - 1)))) return false;
    return b.rage < 0 || (b.rage == 1) == g_enraged.load();
}

// 出招表：当前姿态的按键 → 招式名，发到聊天框（一行一组，太长分几行）
void ShowMoves(const Config& c)
{
    std::vector<const Binding*> list;
    for (const Binding& b : c.keys[Table()])
        if (Usable(b)) list.push_back(&b);
    std::sort(list.begin(), list.end(), [](const Binding* a, const Binding* b) { return a->order < b->order; });
    std::string line = std::string("出招表（") + kStanceName[Table()] + " P" + std::to_string(g_phase.load()) + "）：";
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

// 新按下的键对上哪一招：手柄、键鼠各自比，组合里的键越多越优先（L1+✕ 先于 ✕，Shift+左键 先于 左键）
const Binding* Match(const Config& c, unsigned held, unsigned pressed, const std::bitset<256>& kp)
{
    const Binding* best = nullptr;
    int bestN = 0;
    for (const Binding& b : c.keys[Table()]) {
        if (!Usable(b)) continue;
        int n = 0;
        if (b.combo && (held & b.combo) == b.combo && (pressed & b.combo)) n = __builtin_popcount(b.combo);
        if (!b.keys.empty()) {
            bool all = true, any = false;
            for (int vk : b.keys) {
                all &= keys::Held(vk) || kp.test(vk);   // 刚点了一下就松开的也算
                any |= kp.test(vk);
            }
            if (all && any) n = std::max(n, (int)b.keys.size());
        }
        if (n > bestN) { best = &b; bestN = n; }
    }
    return best;
}

bool Allowed(const Config& c, int id)
{
    for (const auto& r : c.aiAllow)
        if (id >= r.first && id <= r.second) return true;
    return false;
}

} // namespace

void SetConfig(std::shared_ptr<const Config> c)
{
    std::lock_guard<std::mutex> lk(g_cfgMx);
    g_cfg = std::move(c);
}

std::uintptr_t Monster() { return g_mon.load(); }
bool Live() { return g_mon.load() && pad::Live(); }

void MainTick()
{
    const std::uintptr_t m = g_mon.load();
    if (!m || !Readable(m + kActCur + 4, 4) || !Readable(m + kAnimLayer, 8)) return;
    const int cur = Rd<int>(m + kActCur + 4);
    const std::uintptr_t al = P(m + kAnimLayer);
    const float frame = al && Readable(al + 0x10C, 4) ? Rd<float>(al + 0x10C) : -1.0f;
    const bool moving = cur != g_tickCur || frame != g_tickFrame;   // 动画在走（单人暂停时不走：照旧交还手柄）
    g_tickCur = cur;
    g_tickFrame = frame;
    const std::string& name = Name(cur);
    if (!moving || !Reaction(name) || IsDead(name)) return;
    if (::GetTickCount64() - g_thinkAt.load() < 200) return;        // AI 更新照常在跑：心跳由 OnThink 给
    pad::Beat();
    if (cur != g_keepLogged) {
        g_keepLogged = cur;
        Log("操控：受击动作 %d（%s）期间 AI 未更新，由主循环维持操控", cur, name.c_str());
    }
}

int CurrentAction(std::string& name)
{
    const std::uintptr_t m = g_mon.load();
    if (!m || !Readable(m + kActCur + 4, 4)) return -1;
    const int cur = Rd<int>(m + kActCur + 4);
    name = Name(cur);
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
int Stance() { return g_stanceShown.load(); }
int Phase() { return g_phase.load(); }
bool Enraged() { return g_enraged.load(); }
bool BindingUsable(const Binding& b) { return Usable(b); }
bool PanelVisible() { return g_panelVisible.load(); }
bool UsingKeyboard() { return g_kbm.load(); }
void SetUsingKeyboard(bool kbm) { g_kbm = kbm; }

bool Health(float& cur, float& max)
{
    const std::uintptr_t m = g_mon.load();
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
    std::lock_guard<std::recursive_timed_mutex> lk(g_mx);
    g_queued.clear();
    Log(paused ? "操控：菜单已打开，暂停" : "操控：菜单已关闭，继续");
}

bool Start(std::uintptr_t m, std::string& err)
{
    std::lock_guard<std::recursive_timed_mutex> lk(g_mx);
    const std::uintptr_t ctrl = m + kActionCtrl;
    const std::uintptr_t list = P(ctrl + 0x78);   // 动作集 1
    const int n = Rd<int>(ctrl + 0x80);
    if (!list || n <= 0 || n > 4096) { err = "动作表读取失败"; return false; }
    // 动作名每只黑龙都一样，读过就不再换（LaunchAction 钩子在别的线程里不拿锁读它）
    std::vector<std::string> names(g_names.size() == (std::size_t)n ? 0 : n);
    for (int i = 0; i < (int)names.size(); ++i) {
        const std::uintptr_t a = P(list + i * 8);
        const std::uintptr_t s = a ? P(a + 0x20) : 0;
        if (s && Readable(s, 1)) {
            char buf[96] = {};
            for (int k = 0; k < 95 && Readable(s + k, 1); ++k) {
                buf[k] = Rd<char>(s + k);
                if (!buf[k]) break;
            }
            names[i] = buf;
        }
    }
    if (!names.empty()) g_names.swap(names);
    const int cur = Rd<int>(m + kActCur + 4);
    g_stance = AfterStance(Name(cur), kL2);
    g_run = Run();
    g_queued.clear();
    g_waitFor = -1;
    g_lastFrame = -1;
    g_lastTick = 0;
    g_firstTick = true;
    g_stanceShown = g_stance;
    {   // 阶段不按血量推：血量过了线、AI 还没转阶段时仍是上一阶段（见 NotePhase）
        const std::uintptr_t hp = P(m + kHealth);
        const float cur = hp ? Rd<float>(hp + 0x64) : 0, max = hp ? Rd<float>(hp + 0x60) : 0;
        Log("操控：血量 %.0f%%，当前 P%d", max > 0 ? cur / max * 100 : 0.0f, g_phase.load());
    }
    g_specialWait = -1;
    g_high = false;
    g_aiWantsAt = 0;
    g_keepLogged = -1;
    g_moveRestart = 0;
    g_turnOffUntil = 0;
    g_restartLogs = 0;
    g_blockedLogs = 0;
    g_lastBlocked = -1;
    g_flyLogs = 0;
    {
        std::lock_guard<std::mutex> ek(g_evMx);
        g_events.clear();
    }
    pad::TakePressed();
    keys::Poll();
    keys::TakePressed();
    pad::Beat();
    g_mon = m;
    pad::SetCapture(true);
    Log("操控：开始，怪物 %p，动作 %d 个，当前动作 %d（%s），姿态 %d", (void*)m, n, cur, Name(cur).c_str(), g_stance);
    return true;
}

void Stop()
{
    if (!g_mon.load()) return;
    pad::SetCapture(false);   // 先放开手柄：下面就算拿不到锁，输入也不会一直被拦着
    g_mon = 0;
    std::unique_lock<std::recursive_timed_mutex> lk(g_mx, std::chrono::milliseconds(500));
    if (!lk.owns_lock()) {
        Log("操控：停止（状态锁 0.5 秒内未释放）");
        return;
    }
    g_run = Run();
    g_queued.clear();
    Log("操控：停止");
}

bool OnLaunch(std::uintptr_t m, std::uint32_t id, bool ours, bool fromAi)
{
    if (!m || m != g_mon.load() || ours) return false;
    const auto cfg = Cfg();
    const bool special = fromAi && cfg->aiFilter;
    if (special && !Allowed(*cfg, (int)id)) {
        g_aiWantsAt = ::GetTickCount64();
        if ((int)id != g_lastBlocked.load() && g_blockedLogs.load() < 300) {
            ++g_blockedLogs;
            g_lastBlocked = (int)id;
            Log("操控：已拦截 AI 动作 %u（%s）", id, Name((int)id).c_str());
        }
        return true;
    }
    std::lock_guard<std::mutex> ek(g_evMx);
    if (g_events.size() < 64) g_events.push_back({(int)id, special});
    return false;
}

namespace {

// 处理 OnLaunch 记下的游戏发起的动作（拿着 g_mx 调）
void HandleLaunches(double now)
{
    std::vector<LaunchEvent> evs;
    {
        std::lock_guard<std::mutex> ek(g_evMx);
        evs.swap(g_events);
    }
    for (const LaunchEvent& e : evs) {
        // 游戏自己重新发起同一个动作（循环段一遍遍重放）：从这次重新计时
        g_curSince = now;
        g_endSince = 0;
        const std::string& n = Name(e.id);
        if (e.special && !Reaction(n)) {
            Log("操控：放行 AI 动作 %d（%s）", e.id, n.c_str());
            g_run.active = false;
            g_queued.clear();
            g_waitFor = -1;
            g_specialWait = e.id;
            g_specialSince = now;
            continue;
        }
        Log("操控：游戏发起动作 %d（%s）", e.id, n.c_str());
        // 受击、倒地、骑乘、死亡：连放中的招式作废，等它做完再接手。别的（招式自己接下一段）不管
        if (!Reaction(n)) continue;
        g_run.active = false;
        g_queued.clear();
        g_waitFor = -1;
    }
}

} // namespace

bool OnThink(std::uintptr_t m)
{
    if (!m) return false;
    if (m != g_mon.load()) {
        // 别的怪：只管仇恨，AI 照常跑
        const std::uintptr_t mon = g_mon.load();
        if (mon && pad::Live() && Cfg()->monsterAggro) KeepAggro(m, mon);
        return false;
    }
    std::lock_guard<std::recursive_timed_mutex> lk(g_mx);
    if (m != g_mon.load()) return false;
    const auto cfg = Cfg();
    const double now = Now();
    const float dt = g_lastTick > 0 ? (float)std::fmin(0.1, now - g_lastTick) : 0.0f;
    g_lastTick = now;
    pad::Beat();
    g_thinkAt = ::GetTickCount64();
    keys::Poll();
    HandleLaunches(now);

    const int cur = Rd<int>(m + kActCur + 4);
    const std::string& name = Name(cur);
    const std::uintptr_t al = P(m + kAnimLayer);
    const float frame = al ? Rd<float>(al + 0x10C) : 0, end = al ? Rd<float>(al + 0x114) : 0;
    if (frame != g_lastFrame) { g_lastFrame = frame; g_frameSince = now; }
    if (cur != g_lastCur) { g_lastCur = cur; g_endSince = 0; g_curSince = now; }
    g_enraged = Rd<int>(m + kRageActive) != 0;
    const bool atEnd = end > 0 && frame >= end - 0.01f;
    if (!atEnd) g_endSince = 0;
    else if (g_endSince == 0) g_endSince = now;
    // AI 放行的转阶段 / 劫火：名字带 LOOP 的段落也会放完（最后一段放完就停在空中等 AI 的下一招），
    // 不能当成永远循环，不然一直等下去就卡住了
    const bool special = Allowed(*cfg, cur) && !Reaction(name) && cur != g_lastLaunched;
    // 打完 = 停在最后一帧一小会儿（游戏自己接下一段时，这一瞬间也会停在最后一帧，别误判）
    bool finished = (special || !Loops(name)) && end > 0 && ((atEnd && now - g_endSince >= 0.08) || now - g_frameSince > 0.3);
    // 按时长兜底（动画 60 帧 / 秒）：起飞放完可能进入悬停、到不了最后一帧；转阶段的循环段同理
    if (!finished && end > 0 && (Has(name, "TAKE_OFF") || (special && IsLoop(name))) && now - g_curSince > end / 60.0 + 1.0)
        finished = true;
    // 诊断：飞行相关动作每 0.5 秒记一次高度和帧
    if ((g_stance == kFly || Has(name, "FLY") || Has(name, "TAKE_OFF") || Has(name, "LANDING")) && now - g_flyLogAt >= 0.5 &&
        g_flyLogs < 400) {
        g_flyLogAt = now;
        ++g_flyLogs;
        Log("飞行：动作 %d（%s），帧 %.1f/%.1f，高度 %.0f，已持续 %.1f 秒，判定结束 %d", cur, name.c_str(), frame, end,
            Rd<float>(m + kPos + 4), now - g_curSince, finished);
    }

    if (IsDead(name)) {   // 倒下了：任务要结束了，手柄交还猎人（剥取、结算）
        Stop();
        Chat("咒灵操术：已停止");
        return false;
    }
    // 俯冲着地之后的收尾段（落地、转回地面姿态）游戏不会自己接，原本是 AI 发的：俯冲打完就接上它。
    // 不接的话按动作名会当成还在飞，接上飞行待机就又飞起来了
    if (finished && g_waitFor < 0) {
        // 飞天俯冲（转两足）、蓄力火飞天的俯冲段自己就播完了落地，再发收尾会落两次（实测：冲刺段 117 依次
        // 播 60、31、143 帧，最后 143 帧就是落地，收尾 118 又是同样 143 帧）；它们打完直接按落地后的姿态接手。
        // 不转姿态的飞天俯冲（112、113）没见过，还按原来的接收尾
        static const struct { int from, to; } kRushEnd[] = {
            {112, 114}, {113, 114},
        };
        for (const auto& r : kRushEnd)
            if (cur == r.from) {
                g_run.active = false;
                Launch(m, r.to);
                return true;
            }
    }
    // AI 放行的转阶段 / 劫火：生效前和放的过程中都不插手，打完再接回来
    if (g_specialWait >= 0) {
        if (cur == g_specialWait || now - g_specialSince > 1.0) g_specialWait = -1;
        else return true;
    }
    if (special && !finished) {
        g_run.active = false;
        g_queued.clear();
        pad::TakePressed();
        keys::TakePressed();
        return true;
    }
    // 刚接手：开场睡觉、AI 选的招式之类直接换成待机（受击、倒地除外）
    if (g_firstTick) {
        g_firstTick = false;
        if (!Interruptible(name) && !Has(name, "DAMAGE")) { Launch(m, kIdle[g_stance]); return true; }
    }

    // 刚发起的动作还没生效：这一帧不做决定（按键留到下一帧再取）
    if (g_waitFor >= 0) {
        if (cur == g_waitFor || now - g_waitSince > 0.5) g_waitFor = -1;
        else return true;
    }
    pad::State ps = pad::Read();
    unsigned pressed = pad::TakePressed();
    std::bitset<256> kp = keys::TakePressed();
    float kx = (keys::Held('D') ? 1.0f : 0.0f) - (keys::Held('A') ? 1.0f : 0.0f);
    float ky = (keys::Held('W') ? 1.0f : 0.0f) - (keys::Held('S') ? 1.0f : 0.0f);
    if (g_paused.load()) {   // 菜单、设置面板开着：按键是给它们的，黑龙原地待机
        ps = pad::State();
        pressed = 0;
        kp.reset();
        kx = ky = 0;
    }
    // 出招表跟着最近用的设备显示
    if (pressed || ps.lx != 0 || ps.ly != 0) g_kbm = false;
    else if (kp.any() || kx != 0 || ky != 0) g_kbm = true;
    // 键盘走路：摇杆没推时用 WASD（斜着走按单位长度）
    if (ps.lx == 0 && ps.ly == 0 && (kx != 0 || ky != 0)) {
        const float l = std::sqrt(kx * kx + ky * ky);
        ps.lx = kx / l;
        ps.ly = ky / l;
    }

    if (finished || Interruptible(name)) g_stance = finished ? AfterStance(name, g_stance) : PrefixStance(name, g_stance);
    if (g_high && g_stance != kL2) {
        g_high = false;
        Log("操控：离开两足，高台招式关闭");
    }
    g_stanceShown = Table();

    float camYaw = YawOf(m);
    CameraYaw(camYaw);
    const bool moving = ps.lx != 0 || ps.ly != 0;
    const float wantYaw = moving ? Wrap(camYaw - std::atan2(ps.lx, ps.ly) * 180.0f / kPi) : camYaw;
    // 出招瞄准：自动瞄准最近的猎人；没有别的猎人（或关了）就朝摇杆方向，没推摇杆朝镜头方向。走路时下面改成正前方
    // 飞行中没在出招：瞄准点放正前方、和自己一样高。飞行时黑龙会往瞄准点的高度飞，
    // 放在地面上（猎人脚下）它就一路往下、关着碰撞直接陷进地里
    const bool airborne = g_stance == kFly || Has(name, "FLY") || Has(name, "TAKE_OFF");
    float hunter[3];
    if (airborne && !g_run.active) {
        Aim(m, YawOf(m), cfg->aimDistance);
    } else if (cfg->autoAim && NearestTarget(m, hunter)) {
        Wr<float>(m + kTargetPoint0, hunter[0]);
        Wr<float>(m + kTargetPoint0 + 4, hunter[1]);
        Wr<float>(m + kTargetPoint0 + 8, hunter[2]);
    } else {
        Aim(m, wantYaw, cfg->aimDistance);
    }

    if ((pressed & XINPUT_GAMEPAD_BACK) || kp.test(VK_TAB)) {   // Share / Tab：出招表显示 / 隐藏（画不出面板时在聊天框列出）
        if (g_panelOk.load()) g_panelVisible = !g_panelVisible.load();
        else ShowMoves(*cfg);
    }

    // 新按下的招式：正在出招就排队，排着的还没打出来之前，新按的覆盖它
    if (const Binding* b = (pressed || kp.any()) ? Match(*cfg, ps.held, pressed, kp) : nullptr) {
        if (b->mode >= 0) {   // 切换招式表（高台），不放招
            g_high = b->mode == kHigh;
            g_stanceShown = Table();
            Log("操控：%s", g_high ? "切换为高台招式" : "切换为两足招式");
        } else if (g_run.active || !(finished || Interruptible(name))) {
            if (!g_queued.empty() && g_queued != b->seq) Log("操控：预输入 %s，已覆盖上一条", b->label.c_str());
            g_queued = b->seq;
            g_queuedEnrage = b->enrage;
        } else {
            StartRun(m, b->seq, b->enrage);
            return true;
        }
    }

    // 连放中的一串
    if (g_run.active) {
        const std::size_t n = g_run.seq.size();
        if (g_run.idx + 1 < n && cur == g_run.seq[g_run.idx + 1]) {   // 游戏自己接上了下一段
            ++g_run.idx;
            g_run.segStart = now;
        }
        const bool segDone = finished || (IsLoop(name) && now - g_run.segStart > cfg->loopTime);
        if (cur != g_run.seq[g_run.idx]) {
            Log("操控：连放中断（预期动作 %d，当前 %d）", g_run.seq[g_run.idx], cur);
            g_run.active = false;
        } else if (!segDone) {
            return true;
        } else if (g_run.idx + 1 < n) {
            ++g_run.idx;
            g_run.segStart = now;
            Launch(m, g_run.seq[g_run.idx]);
            return true;
        } else {
            g_run.active = false;
        }
    }
    if (!(finished || Interruptible(name))) return true;   // 受击、倒地等：等它做完

    if (!g_queued.empty()) {
        std::vector<int> q;
        q.swap(g_queued);
        StartRun(m, q, g_queuedEnrage);
        g_queuedEnrage = false;
        return true;
    }

    // 走路 / 待机
    if (moving) {
        const int fly = cfg->flyMove;
        const int walk = g_stance == kFly ? (fly > 0 ? fly : kIdle[kFly]) : kWalk[g_stance];   // 飞行移动设成 0：悬停原地转向
        // 急转弯（要转超过 100°）：放转身动作，瞄准点放在想去的方向，它自己转过去；转完再走（还差得多就再转一次）
        const int turn = kTurn[g_stance];
        if (cur == turn) {
            Aim(m, wantYaw, cfg->aimDistance);
            if (!finished) return true;
            if (std::fabs(Wrap(YawOf(m) - g_turnFrom)) < 30.0f) {   // 没往瞄准点转：先不用它
                g_turnOffUntil = now + 2.0;
                Log("操控：转身动作未完成，2 秒内改用边走边转");
            }
        }
        if (std::fabs(Wrap(wantYaw - YawOf(m))) > 100.0f && (cur != turn || finished) && now >= g_turnOffUntil) {
            Aim(m, wantYaw, cfg->aimDistance);
            g_turnFrom = YawOf(m);
            Launch(m, turn);
            return true;
        }
        if (cur != walk) { Launch(m, walk); return true; }
        // 走路 / 飞行移动自己结束了（急转弯时常这样：它停下来等 AI 发转身，AI 被拦着，就一直停着）：重新起步。
        // 看三样：AI 想发新动作、停在最后一帧、帧不走了
        const bool aiNext = ::GetTickCount64() - g_aiWantsAt.load() < 200;
        const bool stuck = aiNext || (atEnd && now - g_endSince >= 0.15) || now - g_frameSince > 0.25;
        if (walk != kIdle[g_stance] && stuck && now - g_moveRestart > 0.4 && now - g_curSince > 0.3) {
            g_moveRestart = now;
            g_aiWantsAt = 0;
            if (g_restartLogs < 60) {
                ++g_restartLogs;
                Log("操控：%s已中止（%s），重新起步", g_stance == kFly ? "飞行移动" : "行走",
                    aiNext ? "AI 请求新动作" : (atEnd ? "停在末帧" : "帧未推进"));
            }
            Launch(m, walk);
            return true;
        }
        const float yaw = YawOf(m);
        const float diff = Wrap(wantYaw - yaw);
        const float step = cfg->turnSpeed * dt;
        const float next = std::fabs(diff) <= step ? wantYaw : Wrap(yaw + (diff > 0 ? step : -step));
        SetYaw(m, next);
        // 瞄准点放在正前方：走路动作自己会朝瞄准点转（90° 一档），放正前方它就不转，只按我们给的朝向走
        Aim(m, next, cfg->aimDistance);
    } else {
        const int idle = kIdle[g_stance];
        if (cur != idle && (finished || Loops(name))) Launch(m, idle);
    }
    return true;
}

bool Position(float out[3])
{
    const std::uintptr_t m = g_mon.load();
    if (!m || !Readable(m + kPos, 12)) return false;
    out[0] = Rd<float>(m + kPos);
    out[1] = Rd<float>(m + kPos + 4);
    out[2] = Rd<float>(m + kPos + 8);
    return true;
}

bool EarPosition(float out[3])
{
    const std::uintptr_t m = g_mon.load();
    if (!m || !Readable(m + kPos, 32)) return false;
    const auto cfg = Cfg();
    const float yaw = YawOf(m) * kPi / 180.0f;
    out[0] = Rd<float>(m + kPos) + std::sin(yaw) * cfg->earForward;
    out[1] = Rd<float>(m + kPos + 4) + cfg->earHeight;
    out[2] = Rd<float>(m + kPos + 8) + std::cos(yaw) * cfg->earForward;
    return true;
}

bool CameraFollow(std::uintptr_t cam, float out[3])
{
    const std::uintptr_t m = g_mon.load();
    if (!m || !Readable(m + kPos, 12) || !Readable(cam + kCamPos, 0x30)) return false;
    const auto cfg = Cfg();
    float dx = Rd<float>(cam + kCamTarget) - Rd<float>(cam + kCamPos);
    float dy = Rd<float>(cam + kCamTarget + 4) - Rd<float>(cam + kCamPos + 4);
    float dz = Rd<float>(cam + kCamTarget + 8) - Rd<float>(cam + kCamPos + 8);
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len > 1e-3f) { dx /= len; dy /= len; dz /= len; }
    else { dx = dy = dz = 0; }
    // 转动中心：黑龙身体中部
    const float yaw = YawOf(m) * kPi / 180.0f;
    const float fx = std::sin(yaw), fz = std::cos(yaw);   // 黑龙前方（水平）
    const float cx = Rd<float>(m + kPos) + fx * cfg->camForward;
    const float cy = Rd<float>(m + kPos + 4) + cfg->camHeight;
    const float cz = Rd<float>(m + kPos + 8) + fz * cfg->camForward;
    // 镜头在中心的哪个方向（-视线），按水平夹角算椭圆半径：前后用身长，左右用身宽
    float hx = -dx, hz = -dz;
    const float hl = std::sqrt(hx * hx + hz * hz);
    float r = cfg->bodyBack;
    if (hl > 1e-3f) {
        hx /= hl;
        hz /= hl;
        const float along = hx * fx + hz * fz;   // cos：和身体前后轴的夹角
        const float side = hx * fz - hz * fx;    // sin
        const float a = std::fmax(1.0f, along >= 0 ? cfg->bodyFront : cfg->bodyBack), b = std::fmax(1.0f, cfg->bodyWidth);
        r = 1.0f / std::sqrt((along * along) / (a * a) + (side * side) / (b * b));
    }
    const float dist = r + cfg->camMargin - kGameCamDistance;   // 游戏自己会再往后放 kGameCamDistance
    // 越肩：沿视线右侧偏移（正数往右）
    const float rx = -dz, rz = dx;   // 视线的右边（和走路时摇杆往右一致）
    const float rl = std::sqrt(rx * rx + rz * rz);
    const float sx = rl > 1e-3f ? rx / rl * cfg->camShoulder : 0, sz = rl > 1e-3f ? rz / rl * cfg->camShoulder : 0;
    out[0] = cx - dx * dist + sx;
    out[1] = cy - dy * dist;
    out[2] = cz - dz * dist + sz;
    return true;
}

} // namespace control
