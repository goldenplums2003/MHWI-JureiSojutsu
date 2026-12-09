// ============================================================================
//  咒灵操术 —— 操控黑龙或金狮子，镜头跟着它走，朋友来打你
//
//  挂四个点：
//    sMhMain::move       主循环：开关操控、找怪物、执行调试命令
//    cThinkEm::update    怪物 AI：操控中跳过，换成 control::OnThink
//    LaunchAction        怪物发起动作：分辨插件发起的和游戏发起的（受击等）
//    镜头跟随点          算完跟随点之后换成操控的怪的位置
//
//  设置：plugins\JureiSojutsu\JureiSojutsu.ini（改完保存即生效），也可以在游戏里打开设置面板（ui.cpp）改
//  调试命令：plugins\JureiSojutsu\lab_cmd.txt（每 100ms 读一次，读完删除），见 Exec()
// ============================================================================
#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <array>
#include <deque>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "config.h"
#include "control.h"
#include "cursorfilter.h"
#include "game.h"
#include "hook.h"
#include "kbmfilter.h"
#include "keys.h"
#include "log.h"
#include "monsters.h"
#include "netplay.h"
#include "overlay.h"
#include "pad.h"
#include "panel.h"
#include "teamchat.h"
#include "ui.h"

using namespace game;

namespace {

const char* const kVersion = "2.0.1";

HMODULE g_module = nullptr;
std::wstring g_dir;
volatile LONG g_stop = 0;

std::mutex g_cmdMx;
std::deque<std::string> g_cmds;

std::atomic<std::uintptr_t> g_fatalis{0};   // 场上的黑龙（阶段跟着它记，换了一只回到 P1）
std::atomic<bool> g_logActs{false};
std::atomic<int> g_dumpEvery{0};
std::shared_ptr<const Config> g_cfg = std::make_shared<Config>();
std::mutex g_cfgMx;
std::uint64_t g_frame = 0;
int g_missing = 0;                   // 黑龙连续几次不在怪物表里
int g_ctlMissing = 0;                // 操控的怪连续几次不在怪物表里
std::atomic<bool> g_prevKey{false};
std::atomic<bool> g_menu{false};     // 有菜单开着（带 0.25 秒的关闭延迟）
ULONGLONG g_menuClosedAt = 0;
std::atomic<ULONGLONG> g_mainBeat{0};   // 主循环最近一次走到（后台线程据此判断主循环停没停）
std::atomic<bool> g_prevPanelKey{false};
std::atomic<bool> g_prevAimKey{false};
std::atomic<bool> g_panelReq{false};   // 键盘按了打开设置（主循环每帧查，后台线程处理）
std::atomic<bool> g_panelOpen{false};  // 设置面板开着
std::atomic<bool> g_capturing{false};  // 面板正在录键：开关、面板的快捷键都不认

// 设置面板：渲染线程画、后台线程处理请求，都拿着 g_uiMx
std::mutex g_uiMx;
Config g_edit;                         // 面板正在改的那份设置
ui::Model g_model;

std::shared_ptr<const Config> Cfg()
{
    std::lock_guard<std::mutex> lk(g_cfgMx);
    return g_cfg;
}

// ---- 房间设置（四端同步，协议见 link.h）----
// g_own 是本机自己的设置（设置文件里的，面板改了写回去）；g_cfg 是实际用的：联机时血量、伤害这几项换成房间里的值。
// 房间里别人的值不写进自己的设置文件，离开房间回到自己的
std::shared_ptr<const Config> g_own = std::make_shared<Config>();
bool g_roomOn = false;                 // 房间里有别的装了插件的人（g_cfgMx 保护）
link::Room g_room;                     // 房间里现在用的值（g_cfgMx 保护）
link::Room g_editRoom;                 // 面板那份里这几项上次对齐时的值，比出哪几项是本机改的（g_uiMx 保护）
unsigned g_roomPend = 0;               // 本机改了、还没发出去的项（停手 0.4 秒再发，g_uiMx 保护）
link::Room g_roomPendVals;

static_assert(link::kRoomVals == 12, "房间设置的项数");
const char* const kRoomNames[link::kRoomVals] = {"黑龙血量", "金狮子血量", "煌黑龙血量", "冰呪龙血量",
                                                  "转阶段劫火伤害", "P3 劫火伤害", "扇形火伤害", "审判伤害",
                                                  "黑龙受击硬直", "金狮子受击硬直", "煌黑龙受击硬直", "冰呪龙受击硬直"};

float* RoomField(Config& c, int i)
{
    float* const f[link::kRoomVals] = {&c.fatalisHp, &c.rajangHp, &c.alatreonHp, &c.velkhanaHp,
                                       &c.shiftNovaDamage, &c.novaDamage, &c.fanFireDamage, &c.judgmentDamage,
                                       &c.fatalisFlinch, &c.rajangFlinch, &c.alatreonFlinch, &c.velkhanaFlinch};
    return f[i];
}

link::Room RoomOf(const Config& c)
{
    link::Room r;
    Config& m = const_cast<Config&>(c);
    for (int i = 0; i < link::kRoomVals; ++i) r.v[i] = *RoomField(m, i);
    return r;
}

void PutRoom(Config& c, const link::Room& r)
{
    for (int i = 0; i < link::kRoomVals; ++i) *RoomField(c, i) = r.v[i];
}

std::string RoomText(int i, float v)
{
    char b[32];
    std::snprintf(b, sizeof(b), i == 7 ? "%.0f%% 血量" : "%.0f%%", v);
    return b;
}

std::shared_ptr<const Config> Own()
{
    std::lock_guard<std::mutex> lk(g_cfgMx);
    return g_own;
}

// 换上本机的设置，叠上房间设置，交给各处
void Publish(const std::shared_ptr<const Config>& own)
{
    auto eff = std::make_shared<Config>(*own);
    {
        std::lock_guard<std::mutex> lk(g_cfgMx);
        g_own = own;
        if (g_roomOn) PutRoom(*eff, g_room);
        g_cfg = eff;
    }
    control::SetConfig(eff);
    pad::SetToggleCombo(eff->toggle);
    pad::SetPanelCombo(eff->panel);
}

// 场上活着的、这一种的怪（选了操控金狮子：金狮子、激昂金狮子都算）。free：只要没被队友操控的
std::uintptr_t FindKind(int kind, bool free = false)
{
    for (const mons::Mon& x : mons::List()) {
        float cur = 0, max = 0;
        if (KindOf(x.type) != kind || !mons::Health(x.m, cur, max) || cur <= 0) continue;
        if (free && control::Controlled(x.m)) continue;
        return x.m;
    }
    return 0;
}

// 队友认领的那只：先按怪物编号找（同一种有两只时分得开），找不到再按种类
std::uintptr_t FindClaimed(int kind, unsigned type)
{
    for (const mons::Mon& x : mons::List()) {
        float cur = 0, max = 0;
        if (type && x.type == type && mons::Health(x.m, cur, max) && cur > 0) return x.m;
    }
    return FindKind(kind);
}

// 血量设置：每只怪第一次见到时记下原本的最大血量，按设置的百分比改最大血量，当前血量按比例跟着换算。
// 只在主循环线程里碰
struct HpState {
    float base;      // 原本的最大血量
    float applied;   // 已经按哪个百分比改过
    bool known;      // 原本的血量是本机看到的（AI 在本机时记下）；AI 在队友那边时记下的是照那边写的、已经改过的
};
std::map<std::uintptr_t, HpState> g_hp;
std::set<std::uintptr_t> g_hpFromPeer;   // 最大血量照队友那边写过的怪
std::set<std::uintptr_t> g_posSeen;   // 记过站位的怪

void ApplyHp(const Config& cfg, const std::vector<mons::Mon>& list)
{
    std::map<std::uintptr_t, HpState> keep;
    for (const mons::Mon& x : list) {
        const std::uintptr_t hp = P(x.m + kHealth);
        if (!hp || !Writable(hp + 0x60, 8)) continue;
        const float max = Rd<float>(hp + 0x60), cur = Rd<float>(hp + 0x64);
        if (max <= 0) continue;
        if (keep.count(x.m)) continue;   // 同一只怪只改一次
        auto it = g_hp.find(x.m);
        // 刚生成、血量还没初始化（队友那边先是 100）：不记。12-07 联机时把这个 100 当成原本的血量，
        // AI 转到本机后按 100 × 39% 把煌黑龙的最大血量改成了 39
        if (max <= 100.0f) {
            if (it != g_hp.end()) keep[x.m] = it->second;
            continue;
        }
        // 第一次看到位置：记下站位（核对自制任务的出生点、朝向）。刚进场时位置还没写，是 0
        const float px = Rd<float>(x.m + kPos), py = Rd<float>(x.m + kPos + 4), pz = Rd<float>(x.m + kPos + 8);
        if ((px != 0 || pz != 0) && g_posSeen.insert(x.m).second) {
            const float qx = Rd<float>(x.m + kRot), qy = Rd<float>(x.m + kRot + 4), qz = Rd<float>(x.m + kRot + 8),
                        qw = Rd<float>(x.m + kRot + 12);
            const float yaw = std::atan2(2 * (qx * qz + qw * qy), 1 - 2 * (qx * qx + qy * qy)) * 57.29578f;
            Log("站位：%s 在 (%.0f, %.0f, %.0f)，朝向 %.0f°", mons::Name(x.type), px, py, pz, yaw);
        }
        HpState s = it != g_hp.end() ? it->second : HpState{max, 100.0f, control::AiHere(x.m)};
        // AI 在队友那边：血量以那边为准（NetTick 照那边写），本机不改。记录留着、跟上现在的最大血量，
        // AI 回到本机时仍按原本的血量换算（不留的话会把放大过的当成原本的，再放大一次）
        if (!control::AiHere(x.m)) {
            if (s.base > 0) s.applied = max / s.base * 100.0f;
            keep[x.m] = s;
            continue;
        }
        const float want = x.type == kFatalis ? cfg.fatalisHp
                         : (x.type == kRajang || x.type == kFuriousRajang) ? cfg.rajangHp
                         : x.type == kAlatreon ? cfg.alatreonHp : x.type == kVelkhana ? cfg.velkhanaHp : 100.0f;
        // AI 从队友那边转到本机：最大血量照那边写过的，那边已经按房间里同一个百分比改过，接着用；
        // 没照那边写过（单机刚进场时 AI 还没更新过）就是游戏原本的
        if (!s.known) {
            if (g_hpFromPeer.count(x.m) && want > 0) {
                s = HpState{max * 100.0f / want, want, true};
                Log("血量：%s 的 AI 转到本机，最大血量 %.0f 按已改过（原本的 %.0f%%）接手", mons::Name(x.type), max, want);
            } else {
                s = HpState{max, 100.0f, true};
            }
        }
        // 最大血量被别处改了（换了一只怪、别的模组）：以现在的为准，重新算
        if (it != g_hp.end() && std::fabs(max - s.base * s.applied / 100.0f) > 1.0f) s = HpState{max, 100.0f, true};
        // 原本的血量不像真的（读错了、被别处改坏了）：不动
        if (s.base <= 100.0f || s.base > 1.0e6f) { keep[x.m] = s; continue; }
        if (std::fabs(want - s.applied) >= 0.5f && cur > 0) {
            const float newMax = s.base * want / 100.0f;
            Wr<float>(hp + 0x60, newMax);
            Wr<float>(hp + 0x64, cur / max * newMax);
            Log("血量：%s 最大血量 %.0f → %.0f（原本的 %.0f%%），当前 %.0f → %.0f", mons::Name(x.type), max, newMax, want, cur,
                cur / max * newMax);
            s.applied = want;
        }
        keep[x.m] = s;
    }
    g_hp.swap(keep);   // 不在场上的怪丢掉（下次同一地址出现的是新怪）
    for (auto it = g_hpFromPeer.begin(); it != g_hpFromPeer.end();) {
        bool here = false;
        for (const mons::Mon& x : list) here |= x.m == *it;
        it = here ? std::next(it) : g_hpFromPeer.erase(it);
    }
    for (auto it = g_posSeen.begin(); it != g_posSeen.end();) {
        bool here = false;
        for (const mons::Mon& x : list) here |= x.m == *it;
        it = here ? std::next(it) : g_posSeen.erase(it);
    }
}

// 声音剔除：游戏按镜头到怪物的距离掐掉怪物的动作音效（金狮子 80 米，黑龙不剔除）。
// 操控时镜头拉在黑龙身后几十米，别的怪稍远一点就没声，操控期间改成不剔除，停止后还原
std::map<std::uintptr_t, float> g_cull;   // 怪物 → 原本的剔除距离

void UpdateCulling(bool live, const std::vector<mons::Mon>& list)
{
    for (const mons::Mon& x : list) {
        const std::uintptr_t comp = P(x.m + kEmSound);
        if (!comp || !Writable(comp + kEmSoundCull, 4) || P(comp) != kVtEmSound || P(comp + kEmSoundOwner) != x.m) continue;
        const float d = Rd<float>(comp + kEmSoundCull);
        if (live && d > 0) {
            g_cull[x.m] = d;
            Wr<float>(comp + kEmSoundCull, -1.0f);
            Log("声音：%s 的音效剔除距离 %.0f 已改为不剔除", mons::Name(x.type), d);
        } else if (!live) {
            auto it = g_cull.find(x.m);
            if (it != g_cull.end() && d < 0) {
                Wr<float>(comp + kEmSoundCull, it->second);
                Log("声音：%s 的音效剔除距离已还原为 %.0f", mons::Name(x.type), it->second);
            }
        }
    }
    if (!live) g_cull.clear();
    else
        for (auto it = g_cull.begin(); it != g_cull.end();) {   // 已离场的怪不再记
            bool here = false;
            for (const mons::Mon& x : list) here |= x.m == it->first;
            it = here ? std::next(it) : g_cull.erase(it);
        }
}

void DumpMonster(std::uintptr_t m)
{
    const std::uintptr_t al = P(m + kAnimLayer);
    Log("状态：位置 (%.0f, %.0f, %.0f)，当前动作 %d/%d，下一动作 %d/%d，帧 %.1f/%.1f",
        Rd<float>(m + kPos), Rd<float>(m + kPos + 4), Rd<float>(m + kPos + 8), Rd<int>(m + kActCur),
        Rd<int>(m + kActCur + 4), Rd<int>(m + kActNext), Rd<int>(m + kActNext + 4),
        al ? Rd<float>(al + 0x10C) : -1.0f, al ? Rd<float>(al + 0x114) : -1.0f);
}

// 键盘的键刚按下（游戏窗口在前台时）
bool KeyEdge(int vk, std::atomic<bool>& prevState)
{
    const bool key = vk && keys::Foreground() && (::GetAsyncKeyState(vk) & 0x8000);
    const bool prev = prevState.exchange(key);
    return key && !prev;
}
bool KeyEdge(const Config& cfg) { return KeyEdge(cfg.toggleKey, g_prevKey); }

void Toggle(bool byKeyboard = false)
{
    if (control::Monster()) {
        control::Stop();
        Chat("咒灵操术：已停止");
        return;
    }
    const auto cfg = Cfg();
    // 同一种有两只、一只已由队友操控：操控另一只。都被操控了就照旧报「已由队友操控」
    std::uintptr_t m = FindKind(cfg->control, true);
    if (!m) m = FindKind(cfg->control);
    if (!m) { Chat(std::string("咒灵操术：未找到") + KindName(cfg->control)); return; }
    std::string err;
    if (control::Start(m, err)) {
        control::SetUsingKeyboard(byKeyboard);
        Chat(std::string("咒灵操术：开始操控（") + (byKeyboard ? "Tab" : (cfg->psButtons ? "Share" : "View")) + " 显示 / 隐藏出招表）");
        const std::string& text = cfg->mon[cfg->control].partyText;   // 每只怪各一条
        if (cfg->partyMessage && !text.empty()) teamchat::Queue(text);
    } else {
        Chat("咒灵操术：" + err);
    }
}

// 调试命令（开发用）
void Exec(const std::string& line)
{
    std::istringstream in(line);
    std::string op, a;
    in >> op >> a;
    if (op.empty() || op[0] == '#') return;
    Log("命令：%s", line.c_str());
    const std::uintptr_t m = control::Monster() ? control::Monster() : g_fatalis.load();
    if (op == "toggle") { Toggle(); return; }
    if (op == "log") { g_logActs = a == "on"; return; }
    if (op == "dump") { g_dumpEvery = a.empty() ? 0 : std::atoi(a.c_str()); if (m) DumpMonster(m); return; }
    if (!m) { Log("命令：执行失败，未找到怪物"); return; }
    if (op == "hp") {   // hp [百分比]：把操控的怪（没在操控时黑龙）当前血量设为最大血量的这个百分比（测试转阶段用）；不带参数只记录
        const std::uintptr_t hp = P(m + kHealth);
        if (!hp || !Writable(hp + 0x60, 8)) { Log("血量：读取失败"); return; }
        const float max = Rd<float>(hp + 0x60), cur = Rd<float>(hp + 0x64);
        if (!a.empty()) {
            const float pct = (float)std::atof(a.c_str());
            if (max > 0 && pct > 0 && pct <= 100) {
                Wr<float>(hp + 0x64, max * pct / 100.0f);
                Log("血量：%.0f → %.0f（%.1f%%）", cur, max * pct / 100.0f, pct);
                return;
            }
        }
        Log("血量：%.0f / %.0f（%.1f%%）", cur, max, max > 0 ? cur / max * 100 : 0);
        return;
    }
    if (op == "act") {
        using Fn = bool (*)(std::uintptr_t, std::uint32_t);
        control::t_ourCall = true;
        const bool ok = reinterpret_cast<Fn>(kLaunchAction)(m, (std::uint32_t)std::atoi(a.c_str()));
        control::t_ourCall = false;
        Log("LaunchAction(%s)：返回 %d", a.c_str(), ok);
        return;
    }
    Log("命令：未知命令 %s", op.c_str());
}

// 声音放大：操控时把听者的距离缩放调大（听到的声音像是近了），停止操控还原。
// 黑龙个头太大，身上各处的发声点离耳朵比猎人平时站位远得多，光挪耳朵还是偏小
float g_soundApplied = 1.0f;
void UpdateSound(const Config& cfg)
{
    const int kind = control::Kind();
    const float want = control::Live() && kind >= 0 ? std::fmax(1.0f, cfg.mon[kind].soundBoost / 100.0f) : 1.0f;
    if (std::fabs(want - g_soundApplied) < 0.001f) return;
    if (!CodeIs(kSetListenerScaling, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x8B, 0xD9})) {
        static bool logged = false;
        if (!logged) { logged = true; Log("声音：听者缩放函数字节不匹配，未调用"); }
        return;
    }
    using Fn = int (*)(std::uint32_t, float);
    const int r = reinterpret_cast<Fn>(kSetListenerScaling)(0, want);
    Log("声音：听者距离缩放 %.2f（返回 %d）", want, r);
    g_soundApplied = want;
}

// ---- 游戏线程里的钩子 ----
long long QpcNow()
{
    LARGE_INTEGER t;
    ::QueryPerformanceCounter(&t);
    return t.QuadPart;
}
double QpcMs(long long ticks)
{
    static const double freq = [] {
        LARGE_INTEGER f;
        ::QueryPerformanceFrequency(&f);
        return (double)f.QuadPart;
    }();
    return ticks * 1000.0 / freq;
}

// 隐藏猎人：操控中把自己的猎人缩到看不见（缩放 +0x180，武器跟着缩），停止操控或关掉开关时还原。
// 每帧在主线程写，换了场景（自己的猎人对象变了）就不再碰旧的
std::uintptr_t g_hidSelf = 0;
float g_hidScale[3] = {1, 1, 1};
void UpdateHunterHide()
{
    const std::uintptr_t self = Self();
    const bool want = self && control::Monster() && Cfg()->hideHunter && Readable(self + kScale, 12);
    if (g_hidSelf && (g_hidSelf != self || !want)) {
        if (g_hidSelf == self && Readable(self + kScale, 12))
            for (int i = 0; i < 3; ++i) Wr<float>(self + kScale + i * 4, g_hidScale[i]);
        g_hidSelf = 0;
        Log("隐藏猎人：已恢复");
    }
    if (!want) return;
    if (!g_hidSelf) {
        for (int i = 0; i < 3; ++i) {
            const float v = Rd<float>(self + kScale + i * 4);
            g_hidScale[i] = (v > 0.05f && v < 20.0f) ? v : 1.0f;   // 上次没还原（插件被卸载等）时按 1 算
        }
        g_hidSelf = self;
        Log("隐藏猎人：已隐藏");
    }
    for (int i = 0; i < 3; ++i) Wr<float>(self + kScale + i * 4, 0.001f);
}

// ---- 联机 ----
// 每帧：本机的操作（读进本机的操作队列，同时发给队友）、本机的认领和替队友驱动的状态交给联机线程。
// 每 0.1 秒：按队友的认领更新名单（队友操控的怪在本机建控制器）、本机的认领被抢了就停、
// 拿队友替我驱动时报回来的状态、记下要隐藏的队友猎人
std::uintptr_t g_claimedMon = 0;          // 本机认领的怪（换了 = 新的一次认领）
std::uint64_t g_claimStartUs = 0;
std::uint16_t g_claimId = 0;
std::shared_ptr<const Config> g_sentCfg;  // 上次交给联机线程的设置
std::map<int, std::uint64_t> g_owners;    // 种类 → 上次看到的主人（提示用）
std::set<std::uint64_t> g_noCfgLogged;     // 设置还没到就先按本机设置驱动过的队友（只记一次）
ULONGLONG g_noDriverSince = 0;
bool g_noDriverWarned = false;
int g_driver = -1;                             // 本机玩家操控的怪由谁驱动（0 没有 1 本机 2 队友），日志用
std::vector<std::array<float, 3>> g_hidePos;   // 要隐藏的队友猎人的位置（它们自己报的）

bool AnyPeerPresent(const std::vector<netplay::Peer>& peers)
{
    for (const netplay::Peer& p : peers)
        if (p.view.present) return true;
    return false;
}

void NetTick()
{
    link::Frame frame;
    std::vector<link::Press> fresh;
    const bool pumping = control::PumpLocal(frame, fresh);   // 单机也要：控制器从本机的操作队列取输入
    if (!netplay::Ready()) return;
    const auto cfg = Cfg();
    const std::uintptr_t mine = control::Monster();
    const int kind = mine ? control::Kind() : -1;
    if (mine != g_claimedMon) {
        g_claimedMon = mine;
        if (mine) {
            g_claimStartUs = netplay::NowUs();
            ++g_claimId;
        }
        g_noDriverSince = 0;
        g_noDriverWarned = false;
        g_driver = -1;
    }
    netplay::SetInput(pumping ? kind : -1, frame, fresh);
    const auto own = Own();   // 发自己的设置：房间设置变了不用重发（替我驱动的那台只用键位、怪物设置这些）
    if (own != g_sentCfg) {
        g_sentCfg = own;
        netplay::SetConfig(ConfigText(*own));
    }
    link::State st;
    st.claim = kind;
    st.claimId = g_claimId;
    st.monType = mine && Readable(mine + kMonType, 4) ? (std::uint16_t)Rd<std::uint32_t>(mine + kMonType) : 0;
    st.hide = cfg->hideHunter;
    st.aim = control::AimOn();
    const std::uintptr_t self = Self();
    if (self && Readable(self + kPos, 12)) {
        st.hasPos = true;
        for (int i = 0; i < 3; ++i) st.pos[i] = Rd<float>(self + kPos + i * 4);
    }
    control::DriveStatus(st.drive);
    // AI 在本机跑的怪的血量（同一种有两只的不报：对面分不清是哪只）
    const std::vector<mons::Mon> mlist = mons::List();
    for (const mons::Mon& x : mlist) {
        if (st.hpCount >= link::kMaxHp) break;
        int same = 0;
        for (const mons::Mon& y : mlist) same += y.type == x.type ? 1 : 0;
        if (same != 1 || !control::AiHere(x.m)) continue;
        const std::uintptr_t hp = P(x.m + kHealth);
        if (!hp || !Readable(hp + 0x60, 8)) continue;
        const float max = Rd<float>(hp + 0x60), cur = Rd<float>(hp + 0x64);
        if (!(max > 0) || max > 1.0e7f) continue;
        st.hp[st.hpCount++] = {(std::uint16_t)x.type, cur, max};
    }
    netplay::SetLocal(st, g_claimStartUs);
    // 房间设置：自己设置文件里的值；房主优先级 2 = 大型怪物的 AI 在本机跑，1 = Steam 房间的主人
    bool aiHost = false;
    for (const mons::Mon& x : mlist) aiHost |= control::AiHere(x.m);
    netplay::SetRoomBase(RoomOf(*own), aiHost ? 2 : netplay::LobbyOwner() ? 1 : 0);

    // 队友驱动的怪：朝向每帧给（副本跟上驱动那台）
    const std::vector<netplay::Peer> peers = netplay::Peers();
    const std::uint64_t nowUs = netplay::NowUs();
    for (const netplay::Peer& p : peers) {
        if (!p.view.present || !p.view.haveState) continue;
        const unsigned age = nowUs > p.view.stateRxUs ? (unsigned)((nowUs - p.view.stateRxUs) / 1000) : 0;
        for (int k = 0; k < link::kMaxKinds; ++k)
            if (p.view.st.drive[k].on) control::SetSteer(k, p.view.st.drive[k], age);
        control::SetPeerAim(p.id, p.view.st.aim);
    }

    if (g_frame % 6) return;
    // 血量：AI 在队友那边跑的怪，写成那边的值。当前血量不写到 1 以下（死亡由那边同步过来，副本自己别先死）
    for (const netplay::Peer& p : peers) {
        if (!p.view.present || !p.view.haveState) continue;
        for (int i = 0; i < p.view.st.hpCount; ++i) {
            const link::Hp& h = p.view.st.hp[i];
            std::uintptr_t m = 0;
            int same = 0;
            for (const mons::Mon& x : mlist)
                if (x.type == h.type) {
                    m = x.m;
                    ++same;
                }
            if (same != 1 || control::AiHere(m) || !(h.max > 100.0f) || h.max > 1.0e7f) continue;   // 100：那边还没初始化
            const std::uintptr_t hp = P(m + kHealth);
            if (!hp || !Writable(hp + 0x60, 8)) continue;
            const float want = std::fmax(std::fmin(h.cur, h.max), std::fmin(1.0f, h.max));
            const float max = Rd<float>(hp + 0x60), cur = Rd<float>(hp + 0x64);
            g_hpFromPeer.insert(m);
            if (std::fabs(max - h.max) > 0.5f) {
                Wr<float>(hp + 0x60, h.max);
                Log("血量：%s 最大血量 %.0f → %.0f（照 %s 那边）", mons::Name(h.type), max, h.max, p.name.c_str());
            }
            if (std::fabs(cur - want) > 0.5f) Wr<float>(hp + 0x64, want);
        }
    }
    std::vector<link::PeerView> views;
    for (const netplay::Peer& p : peers) views.push_back(p.view);
    const std::uint64_t me = netplay::SelfId();
    // 本机的认领被抢了（队友先开始操控同一只）：停下
    if (kind >= 0 && link::Owner(kind, me, kind, g_claimStartUs, views) != me) {
        control::Stop();
        Chat(std::string("咒灵操术：") + KindName(kind) + "已由队友操控");
        Log("联机：%s 由队友先开始操控，本机停止", KindName(kind));
    }
    const int myKind = control::Monster() ? kind : -1;
    std::vector<control::Remote> remote;
    std::vector<std::array<float, 3>> hide;
    for (int k = 0; k < kKinds; ++k) {
        const std::uint64_t owner = link::Owner(k, me, myKind, g_claimStartUs, views);
        const netplay::Peer* p = nullptr;
        for (const netplay::Peer& x : peers)
            if (x.id == owner) p = &x;
        const std::uint64_t was = g_owners[k];
        if (owner != was) {
            g_owners[k] = owner;
            if (p) Chat("咒灵操术：" + p->name + " 操控" + KindName(k));
            else if (was && was != me) Log("联机：%s 不再由队友操控", KindName(k));
        }
        if (!p) continue;
        if (p->view.st.hide && p->view.st.hasPos) hide.push_back({p->view.st.pos[0], p->view.st.pos[1], p->view.st.pos[2]});
        // 它的设置还没到：先按本机的设置驱动（键位一样就没差别；不一样也比怪物自己乱动强），到了换成它的。
        // 原来是等到了才接手，任务里丢包一半时设置一两分钟都到不了，队友操控的怪一直没人驱动
        if (!p->cfg && g_noCfgLogged.insert(owner).second)
            Log("联机：还没收到 %s 的设置，先按本机设置驱动%s", p->name.c_str(), KindName(k));
        control::Remote r;
        r.peer = owner;
        r.mon = FindClaimed(k, p->view.st.monType);
        r.kind = k;
        r.feed = p->feed;
        r.cfg = p->cfg;
        if (r.mon) remote.push_back(r);
    }
    control::SetRemote(remote);
    g_hidePos.swap(hide);
    // 本机玩家操控的怪由队友那边驱动：拿那边报回来的状态；没人驱动就提示一次
    if (myKind >= 0) {
        for (const netplay::Peer& p : peers)
            if (p.view.present && p.view.haveState && p.view.st.drive[myKind].on) control::SetRemoteDrive(p.view.st.drive[myKind]);
        const ULONGLONG now = ::GetTickCount64();
        const int driver = control::DrivenHere() ? 1 : control::DrivenRemotely() ? 2 : 0;
        if (driver != g_driver && !peers.empty()) {
            static const char* kDriver[] = {"没有机器在跑它的 AI", "AI 在本机跑", "AI 在队友那边跑，由那边驱动"};
            Log("联机：%s %s", KindName(myKind), kDriver[driver]);
        }
        g_driver = driver;
        // 房间里有别人、开始操控后一直没人驱动才提示（倒地、麻痹时 AI 也不更新，那是驱动过的；
        // 单机时 AI 一定在本机，不提示）
        if (driver) {
            g_noDriverWarned = true;
        } else if (!g_noDriverSince) {
            g_noDriverSince = now;
        } else if (!g_noDriverWarned && netplay::Others() > 0 && now - g_noDriverSince > (AnyPeerPresent(peers) ? 8000u : 2000u)) {
            g_noDriverWarned = true;
            Log("联机：%s 的 AI 不在本机跑，也没有队友在驱动", KindName(myKind));
            Chat("咒灵操术：这只怪的 AI 在队友那边，对方要装同版本插件才能操控");
        }
    }
}

// 隐藏队友的猎人：在操控、开了隐藏的队友，按它报的位置找离得最近的猎人（不含自己），缩到看不见；
// 它停了就还原。换了场景（自己的猎人对象变了）就不再碰旧的
std::uintptr_t g_peerHideSelf = 0;
std::map<std::uintptr_t, std::array<float, 3>> g_peerHidden;   // 藏起来的猎人 → 原本的缩放

void UpdatePeerHide()
{
    const std::uintptr_t self = Self();
    if (self != g_peerHideSelf) {
        g_peerHidden.clear();
        g_peerHideSelf = self;
    }
    std::set<std::uintptr_t> want;
    if (self) {
        for (const auto& pos : g_hidePos) {
            std::uintptr_t best = 0;
            float bestD = 800.0f * 800.0f;
            for (int k = -3; k <= 3; ++k) {
                if (k == 0) continue;
                const std::uintptr_t e = self + (std::intptr_t)k * (std::intptr_t)kPlayerStride;
                if (!Readable(e, kScale + 12) || P(e) != kVtPlayer) continue;
                const float dx = Rd<float>(e + kPos) - pos[0], dy = Rd<float>(e + kPos + 4) - pos[1],
                            dz = Rd<float>(e + kPos + 8) - pos[2];
                const float d = dx * dx + dy * dy + dz * dz;
                if (d < bestD) {
                    bestD = d;
                    best = e;
                }
            }
            if (best) want.insert(best);
        }
    }
    for (auto it = g_peerHidden.begin(); it != g_peerHidden.end();) {
        if (want.count(it->first)) {
            ++it;
            continue;
        }
        if (Readable(it->first, kScale + 12) && P(it->first) == kVtPlayer)
            for (int i = 0; i < 3; ++i) Wr<float>(it->first + kScale + i * 4, it->second[i]);
        Log("隐藏猎人：队友的猎人已恢复");
        it = g_peerHidden.erase(it);
    }
    for (std::uintptr_t e : want) {
        if (!g_peerHidden.count(e)) {
            std::array<float, 3> s;
            for (int i = 0; i < 3; ++i) {
                const float v = Rd<float>(e + kScale + i * 4);
                s[i] = (v > 0.05f && v < 20.0f) ? v : 1.0f;
            }
            g_peerHidden[e] = s;
            Log("隐藏猎人：队友的猎人已隐藏");
        }
        for (int i = 0; i < 3; ++i) Wr<float>(e + kScale + i * 4, 0.001f);
    }
}

// ---- 猎人血量兜底、煌黑龙审判 ----
// 煌黑龙的审判不走受击（上面那个钩子拦不到），无敌的猎人照样被秒（12-05 实测）。
// 血量类改当前血量的几处（kHpStores）都挂上：自己猎人的血要往下掉、操控中开了无敌，就按原值写回。
// 审判打到自己猎人的这一下，顺便当作审判生效的时刻，给别的怪物算伤害（游戏里审判只打猎人）
std::atomic<std::uintptr_t> g_selfHp{0};       // 自己猎人的血量结构（主循环每帧更新）
std::atomic<bool> g_hpGuard{false};            // 操控中、开了无敌
std::atomic<std::uintptr_t> g_judging{0};      // 正在放审判、还没生效的煌黑龙
std::atomic<std::uintptr_t> g_judgeHit{0};     // 审判打到了自己的猎人（哪只煌黑龙放的）
std::mutex g_hpLogMx;
std::vector<std::uintptr_t> g_hpLogRet;        // 记过日志的调用处：每处只记第一次
std::atomic<int> g_hpBlocks{0};

void NoteHpBlock(std::uintptr_t ret, float cur, float want)
{
    const int n = ++g_hpBlocks;
    std::lock_guard<std::mutex> lk(g_hpLogMx);
    if (g_hpLogRet.size() >= 16 || std::find(g_hpLogRet.begin(), g_hpLogRet.end(), ret) != g_hpLogRet.end()) return;
    g_hpLogRet.push_back(ret);
    Log("无敌：已挡住扣血（%.0f → %.0f，调用处 %p，第 %d 次）", cur, want, (void*)ret, n);
}

template <int X> void OnHpStore(hook::Ctx* c)
{
    const std::uintptr_t h = c->rcx;
    if (!h || h != g_selfHp.load()) return;
    // stub 把 xmm0-5 存在 Ctx 下面 16 字节对齐处，恢复时从这里读回：改这里就是改要写进去的血量
    float* x = reinterpret_cast<float*>((reinterpret_cast<std::uintptr_t>(c) - 0x60) & ~std::uintptr_t(0xF));
    float& want = x[4 * X];
    // 游戏正往 h+0x64 写，h 肯定能读
    const float cur = *reinterpret_cast<const float*>(h + 0x64), max = *reinterpret_cast<const float*>(h + 0x60);
    if (!(want < cur)) return;
    const std::uintptr_t ala = g_judging.load();
    if (ala && (want <= 0 || cur - want >= max * 0.5f)) g_judgeHit = ala;
    if (!g_hpGuard.load()) return;
    // 这几处都在叶子函数里、没动过栈：Ctx 上面紧挨着就是返回地址
    NoteHpBlock(*reinterpret_cast<const std::uintptr_t*>(reinterpret_cast<const char*>(c) + sizeof(hook::Ctx)), cur, want);
    want = cur;
}

// 审判（煌黑龙 181 / 182，一个动作约 20 秒：飞起、蓄力、爆炸、落地）：打到自己猎人的那一下算生效；
// 猎人没挨打（不在场、已经倒了）就在动作放完时补上。给别的大型怪物按它们最大血量的百分比记一笔伤害，
// 由伤害结算钩子加进那只怪本帧的伤害里。只给 AI 在本机跑的怪记（血量以跑 AI 的那台为准）
struct Judge {
    std::uintptr_t ala = 0;
    ULONGLONG since = 0;
    bool done = false;
};
Judge g_judge;                                 // 主循环线程用
std::atomic<std::uintptr_t> g_alatreon{0};     // 场上的煌黑龙（每 30 帧随怪物表更新）
struct PendingHit {
    std::uintptr_t m;
    float dmg;
    ULONGLONG at;
};
std::mutex g_pendMx;
std::vector<PendingHit> g_pend;
std::atomic<int> g_pendCount{0};

void FireJudgment(std::uintptr_t ala, const char* how)
{
    const float pct = Cfg()->judgmentDamage;
    Log("审判：已生效（%s）", how);
    if (!(pct > 0)) return;
    const ULONGLONG now = ::GetTickCount64();
    std::lock_guard<std::mutex> lk(g_pendMx);
    for (const mons::Mon& x : mons::List()) {
        float cur = 0, max = 0;
        if (x.m == ala || !control::AiHere(x.m) || !mons::Health(x.m, cur, max) || !(max > 0) || !(cur > 0)) continue;
        g_pend.push_back({x.m, max * pct / 100.0f, now});
    }
    g_pendCount = (int)g_pend.size();
}

void JudgmentTick()
{
    const std::uintptr_t a = control::Any() ? g_alatreon.load() : 0;
    const int act = a ? Rd<int>(a + kActCur + 4) : -1;
    const bool judging = act == 181 || act == 182;
    const ULONGLONG now = ::GetTickCount64();
    if (g_judge.ala && (g_judge.ala != a || !judging)) {   // 放完了（或者怪没了、不在操控了）
        if (!g_judge.done && a == g_judge.ala && now - g_judge.since > 5000) FireJudgment(g_judge.ala, "动作放完，猎人没挨打");
        g_judge = Judge{};
    }
    if (!g_judge.ala && judging) {
        g_judge.ala = a;
        g_judge.since = now;
        g_judge.done = false;
        g_judgeHit = 0;
        Log("审判：煌黑龙开始放审判（动作 %d）", act);
    }
    if (g_judge.ala && !g_judge.done && g_judgeHit.load() == g_judge.ala) {
        g_judge.done = true;
        FireJudgment(g_judge.ala, "打到猎人");
    }
    g_judging = g_judge.ala && !g_judge.done ? g_judge.ala : 0;
    // 3 秒还没结算上的（那只怪不在伤害结算里了）丢掉
    if (g_pendCount.load()) {
        std::lock_guard<std::mutex> lk(g_pendMx);
        for (auto it = g_pend.begin(); it != g_pend.end();) {
            if (now - it->at < 3000) { ++it; continue; }
            Log("审判：%s 的伤害没结算上，已丢弃", mons::Name(Rd<std::uint32_t>(it->m + kMonType)));
            it = g_pend.erase(it);
        }
        g_pendCount = (int)g_pend.size();
    }
}

void MainUpdate(double& findMs)
{
    ++g_frame;
    g_mainBeat = ::GetTickCount64();
    if (g_frame % 30 == 0) {
        // 每次都查怪物表：内存里残留的旧黑龙也算离开，新的一只从 P1 开始
        const std::uintptr_t m = g_fatalis.load();
        const long long t0 = QpcNow();
        mons::Scan(control::Monster());
        const std::uintptr_t f = mons::Find(kFatalis);
        findMs = QpcMs(QpcNow() - t0);
        if (f && f != m) {
            g_fatalis = f;
            g_missing = 0;
            control::ResetPhase();
            Log("黑龙：已找到 %p", (void*)f);
        } else if (f) {
            g_missing = 0;
        } else if (m && ++g_missing >= 3) {   // 连续 3 次（约 1.5 秒）不在表里
            g_fatalis = 0;
            g_missing = 0;
            Log("黑龙：已离开");
        }
        // 操控的怪没了（任务结束、换场景；连续 3 次不在表里）：停止操控
        const std::vector<mons::Mon> list = mons::List();
        const std::uintptr_t c = control::Monster();
        bool here = false;
        for (const mons::Mon& x : list) here |= x.m == c;
        g_ctlMissing = c && !here ? g_ctlMissing + 1 : 0;
        if (c && (g_ctlMissing >= 3 || !InScene())) {
            g_ctlMissing = 0;
            control::Stop();
            Log("操控：目标已失效，已停止");
        }
        ApplyHp(*Cfg(), list);
        control::UpdateHold(list);
        UpdateCulling(control::Live(), list);
        g_alatreon = mons::Find(kAlatreon);
    }
    {
        const std::uintptr_t self = Self();
        g_selfHp = self ? P(self + kPlayerHealth) : 0;
        g_hpGuard = control::Monster() != 0 && Cfg()->invincible;
    }
    JudgmentTick();
    control::MainTick();
    NetTick();
    control::ReplicaTick();
    UpdateHunterHide();
    UpdatePeerHide();

    // 菜单：开着时手柄全部交给游戏、操控暂停。关掉后要持续 0.25 秒没界面才恢复（翻菜单页时会短暂清零）
    const bool menuNow = MenuOpen(Self());
    const ULONGLONG nowMs = ::GetTickCount64();
    if (menuNow) {
        g_menu = true;
        g_menuClosedAt = 0;
    } else if (g_menu) {
        if (!g_menuClosedAt) g_menuClosedAt = nowMs;
        else if (nowMs - g_menuClosedAt >= 250) g_menu = false;
    }
    const bool controlling = control::Monster() != 0;
    const bool panelOpen = g_panelOpen.load();
    pad::SetPassAll(controlling && g_menu && !panelOpen);
    control::SetPaused(controlling && (g_menu || panelOpen));

    // 开关：手柄组合、键盘（菜单、设置面板开着时不认，免得在菜单里按到）
    const auto cfg = Cfg();
    const bool padToggle = pad::TakeToggle();
    const bool keyToggle = KeyEdge(*cfg);
    if (!g_menu && !panelOpen && !g_capturing.load() && (padToggle || keyToggle)) Toggle(keyToggle && !padToggle);
    // 自动瞄准：单按 R3 / 鼠标中键
    const bool padAim = pad::TakeAim();
    const bool keyAim = KeyEdge(VK_MBUTTON, g_prevAimKey);
    if (controlling && control::Monster() && !g_menu && !panelOpen && !g_capturing.load() && (padAim || keyAim))
        Chat(control::ToggleAim() ? "咒灵操术：自动瞄准已开启" : "咒灵操术：自动瞄准已关闭");
    // 打开设置：键盘这里每帧查（后台线程隔得久，快速点一下会漏），手柄由读手柄时记下
    if (KeyEdge(cfg->panelKey, g_prevPanelKey) && !g_capturing.load()) g_panelReq = true;
    teamchat::Pump();
    UpdateSound(*cfg);

    std::deque<std::string> todo;
    {
        std::lock_guard<std::mutex> lk(g_cmdMx);
        todo.swap(g_cmds);
    }
    for (const auto& c : todo) Exec(c);
    const int every = g_dumpEvery.load();
    const std::uintptr_t dm = control::Monster() ? control::Monster() : g_fatalis.load();
    if (every > 0 && g_frame % (std::uint64_t)every == 0 && dm) DumpMonster(dm);
}

// 耗时监测：这个钩子跑在游戏主线程上。每 60 秒记一条汇总（玩家说卡时看这里）；
// 单帧超过 16 毫秒（整整一帧）另记一条，最多 30 条
struct PerfWindow {
    ULONGLONG start = 0;
    int frames = 0, slow = 0;
    double total = 0, max = 0, scanMax = 0;
    mons::ScanStats scan;   // 最慢那次扫描
};
PerfWindow g_perf;
int g_slowLogs = 0;
void OnMainUpdate(hook::Ctx*)
{
    const long long t0 = QpcNow();
    double findMs = 0;
    MainUpdate(findMs);
    const double ms = QpcMs(QpcNow() - t0);
    if (ms > 16.0 && g_slowLogs < 30) {
        ++g_slowLogs;
        Log("性能：主循环钩子这一帧耗时 %.1f ms（其中扫描怪物表 %.1f ms）", ms, findMs);
    }
    PerfWindow& w = g_perf;
    const ULONGLONG now = ::GetTickCount64();
    if (!w.start) w.start = now;
    ++w.frames;
    w.total += ms;
    if (ms > w.max) w.max = ms;
    if (ms > 4.0) ++w.slow;
    if (findMs > w.scanMax) {
        w.scanMax = findMs;
        w.scan = mons::LastScan();
    }
    if (now - w.start >= 60000) {
        const mons::ScanStats& sc = w.scan;
        Log("性能：近 60 秒主循环钩子平均 %.3f ms、最长 %.2f ms，超过 4 ms 的 %d 帧（共 %d 帧）；"
            "扫描怪物表最长 %.2f ms（%s，单位 %d 个，查内存 %d 次）",
            w.total / w.frames, w.max, w.slow, w.frames, w.scanMax,
            !sc.walked ? "未走链表" : sc.cut ? "链表未走完" : "走了链表", sc.units, sc.queries);
        w = PerfWindow{};
        w.start = now;
    }
}

bool OnThinkEm(hook::Ctx* c)
{
    // 每只怪每帧都进来：先记下这只怪的 AI 在本机跑（血量以跑 AI 的那台为准）
    if (c->rcx > 0x10000) {
        const std::uintptr_t m = *reinterpret_cast<const std::uintptr_t*>(c->rcx + 8);
        control::NoteThink(m);
        mons::Seed(m);   // 怪物表不全，扫描时从跑 AI 的怪出发沿链表补齐
    }
    if (!control::Any()) {   // 没有怪在被操控：只管自制任务的开场定身
        if (c->rcx > 0x10000) control::HoldTick(P(c->rcx + 8));
        return false;
    }
    bool skipAi = false;
    control::OnThink(P(c->rcx + 8), skipAi);
    return skipAi;
}

bool OnLaunchAction(hook::Ctx* c)
{
    const std::uintptr_t m = c->rcx;
    if (!m) return false;
    const std::uint32_t id = (std::uint32_t)c->rdx;
    // 进函数时栈顶是返回地址，钩子把寄存器压在它下面：紧挨着 Ctx 之后
    const std::uintptr_t ret = *reinterpret_cast<const std::uintptr_t*>(reinterpret_cast<const char*>(c) + sizeof(hook::Ctx));
    if (control::HoldBlocks(m, id, control::t_ourCall, ret == kAiLaunchReturn) ||   // 自制任务开场定身
        control::FightBlocks(m, id, control::t_ourCall, ret == kAiLaunchReturn)) {  // 打不成、卡住过的领地争夺
        c->rax = 0;
        return true;
    }
    const bool fatalis = m == g_fatalis.load();
    if (!fatalis && (!control::Any() || !control::Controlled(m))) return false;
    if (g_logActs.load()) Log("LaunchAction：%u%s，返回地址 %p", id, control::t_ourCall ? "（插件）" : "", (void*)ret);
    if (control::OnLaunch(m, id, control::t_ourCall, ret == kAiLaunchReturn)) {
        c->rax = 0;   // 拦下：当作没发起成功
        return true;
    }
    if (fatalis) control::NotePhase((int)id);   // 不管在不在操控，黑龙转阶段都记下
    return false;
}

// 猎人受击：操控中、开了无敌，自己的猎人受击时直接返回（原函数本来就总是返回 0）
std::atomic<int> g_hits{0};
bool OnPlayerHit(hook::Ctx* c)
{
    if (!control::Monster() || c->rcx != Self() || !Cfg()->invincible) return false;
    const int n = ++g_hits;
    if (n <= 5 || n % 100 == 0) Log("无敌：已拦截受击（第 %d 次）", n);
    c->rax = 0;
    return true;
}

// 场地灯光：要切的那一套当前场地的灯光链接文件里没有，就不切，保持原来的灯光。
// 煌黑龙按虚黑城的编号转冰 / 龙属性灯光，在别的场地（自制任务的 st417）编号越界，切过去灯光全没
std::atomic<int> g_lightSkips{0};
bool OnLightChange(hook::Ctx* c)
{
    const std::uint32_t index = static_cast<std::uint32_t>(c->rdx);
    game::Reader rd;
    const long long count = game::LightSetCount(rd, c->rcx);
    if (!game::LightSetMissing(index, count)) return false;
    const int n = ++g_lightSkips;
    if (n <= 5 || n % 100 == 0) Log("光照：场地只有 %lld 套灯光，第 %u 套不存在，保持原灯光（第 %d 次）", count, index, n);
    return true;
}

void OnCamFollow(hook::Ctx* c)
{
    if (!control::Live()) return;
    const std::uintptr_t cam = c->rsi;
    const std::uintptr_t self = Self();
    if (!self || cam != P(self + kPlayerCamera) || !Writable(cam + kCamFollow, 12)) return;
    float p[3];
    if (!control::CameraFollow(cam, p)) return;
    Wr<float>(cam + kCamFollow, p[0]);
    Wr<float>(cam + kCamFollow + 4, p[1]);
    Wr<float>(cam + kCamFollow + 8, p[2]);
}

// 声音：游戏的听者（耳朵）跟着猎人走。操控时猎人留在原地、离黑龙很远，打斗的声音全被衰减没了。
// 操控时把听者的位置换成怪物头部附近。AkTransform 是三个向量（前方、头顶、位置），
// 方向向量长度是 1，长度远大于 1 的那个是位置。
// 游戏交给 Wwise 的坐标 X 是取反的：唯一调 SetListenerPosition 的包装 0x1426D4F50 把三个向量的 X 都翻了符号
//（发声体那边 0x1426D5000 也一样），所以耳朵坐标写进去也要取反。以前没取反，听者被镜像到 X=0 另一侧，
// 离 X=0 越远声音越小，打着打着猎人的声音没了、怪物的声音也变小（12-06 查明）
thread_local float t_listener[9];
std::atomic<int> g_listenerLogs{0};
std::atomic<bool> g_listenerSwapped{false};

std::atomic<unsigned> g_listenerSeen{0};
void OnListener(hook::Ctx* c)
{
    // 诊断：游戏用了几个听者（插件每个都挪），每个编号第一次出现时记一条
    const unsigned bit = 1u << (static_cast<unsigned>(c->rdx) & 31);
    if (!(g_listenerSeen.fetch_or(bit) & bit)) Log("声音：听者 #%u 开始使用", static_cast<unsigned>(c->rdx));
    // 没在操控、开头两条也记过了：不读
    if (!control::Live() && g_listenerLogs.load() >= 2) { g_listenerSwapped = false; return; }
    const std::uintptr_t src = c->rcx;
    if (!Readable(src, sizeof(t_listener))) return;
    float v[9];
    std::memcpy(v, reinterpret_cast<const void*>(src), sizeof(v));
    if (g_listenerLogs.load() < 2) {
        ++g_listenerLogs;
        Log("声音：SetListenerPosition #%u (%.1f, %.1f, %.1f) (%.2f, %.2f, %.2f) (%.2f, %.2f, %.2f)", (unsigned)c->rdx,
            v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8]);
    }
    if (!control::Live()) { g_listenerSwapped = false; return; }
    float ear[3];
    if (!control::EarPosition(ear)) return;
    int pos = -1;
    for (int i = 0; i < 3; ++i) {
        const float l = std::sqrt(v[3 * i] * v[3 * i] + v[3 * i + 1] * v[3 * i + 1] + v[3 * i + 2] * v[3 * i + 2]);
        if (l > 2.0f) pos = i;
    }
    if (pos < 0) return;
    v[3 * pos] = -ear[0];
    v[3 * pos + 1] = ear[1];
    v[3 * pos + 2] = ear[2];
    std::memcpy(t_listener, v, sizeof(v));
    c->rcx = reinterpret_cast<std::uint64_t>(t_listener);
    if (!g_listenerSwapped.exchange(true)) Log("声音：听者位置已改为怪物头部附近（第 %d 组）", pos);
}

// 声音：猎人站在看台上时，场下金狮子的声音没了（猎人下到场里就有）。游戏按猎人所在的区域给别处的发声体
// 设阻挡 / 遮蔽，操控时耳朵已经在黑龙头上，这层就不对了：操控期间全部清零。黑龙自己不受影响是它的声音不走这层
std::atomic<int> g_occLogs{0};
void OnObstruction(hook::Ctx* c)
{
    if (!control::Live()) return;
    // stub 把 xmm0-5 存在 Ctx 下面 16 字节对齐处，恢复时从这里读回：改这里就是改参数
    float* x = reinterpret_cast<float*>((reinterpret_cast<std::uintptr_t>(c) - 0x60) & ~std::uintptr_t(0xF));
    float& obstruction = x[8];   // xmm2
    float& occlusion = x[12];    // xmm3
    if (obstruction == 0 && occlusion == 0) return;
    if (g_occLogs.load() < 12) {
        ++g_occLogs;
        Log("声音：对象 %llu 的阻挡 %.2f、遮蔽 %.2f 已清零", static_cast<unsigned long long>(c->rcx), obstruction, occlusion);
    }
    obstruction = 0;
    occlusion = 0;
}

// 锁血：游戏不让怪物被别的怪物打死（地盘争夺），伤害结算里「这一下会打死」时把血钳到 1。
// 有怪在被操控时一律跳过这串判断（被操控的怪也能被别的怪打死，12-06 用户定的；以前只有一只被操控时它锁 1 血），
// 按算出来的血量（< 1 → 0）设血。只在本帧确实有伤害、扣完不到 1 血时才跳，别的情况照游戏原样
std::atomic<int> g_floorLogs{0};
bool OnHpFloor(hook::Ctx* c)
{
    if (!control::Any()) return false;
    const std::uintptr_t comp = c->rsi;
    const std::uintptr_t m = P(comp + kDmgMonster);
    if (!m) return false;
    const std::uintptr_t hp = P(comp + kDmgHealth);
    if (!hp || hp != P(m + kHealth)) return false;
    const float dmg = Rd<float>(comp + kDmgThisFrame);
    const float cur = Rd<float>(hp + 0x64);
    if (!(dmg > 0) || !(cur - dmg < 1.0f)) return false;
    if (g_floorLogs.load() < 8) {
        ++g_floorLogs;
        Log("伤害：%s 受到 %.0f 点伤害（剩 %.0f），不再锁 1 血", mons::Name(Rd<std::uint32_t>(m + kMonType)), dmg, cur);
    }
    return true;
}

// 劫火伤害：有怪在被操控、黑龙（不管是不是被操控的）在转阶段（动作 157~179）、P3 劫火（180~197）或扇形火（154）里时，
// 别的怪物这一帧受到的伤害按设置打折。伤害结算里只剩各部位的合计，分不出是哪一下打的，所以按黑龙当时的动作算。
// 硬直、部位破坏用的部位伤害在单次命中结算里按同一个比例缩（OnHitApply）

// 挨打的怪 m 此刻该按多少百分比算：黑龙不在这几个动作里、或挨打的就是黑龙时返回 100
float NovaPct(std::uintptr_t m, int* actOut)
{
    std::uintptr_t fat = control::ControlledFatalis();
    if (!fat) fat = g_fatalis.load();
    if (!fat || m == fat) return 100.0f;
    const int act = Rd<int>(fat + kActCur + 4);
    *actOut = act;
    const auto cfg = Cfg();
    if (act >= 157 && act <= 179) return cfg->shiftNovaDamage;
    if (act >= 180 && act <= 197) return cfg->novaDamage;
    if (act == 154) return cfg->fanFireDamage;
    return 100.0f;
}

std::atomic<int> g_novaLogs{0};
void ScaleNova(std::uintptr_t comp, std::uintptr_t m)
{
    int act = 0;
    const float pct = NovaPct(m, &act);
    const float dmg = Rd<float>(comp + kDmgThisFrame);
    if (!(dmg > 0) || pct == 100.0f) return;
    Wr<float>(comp + kDmgThisFrame, dmg * pct / 100.0f);
    if (g_novaLogs.load() < 12) {
        ++g_novaLogs;
        Log("%s伤害：%s 受到 %.0f 点伤害（黑龙动作 %d），按 %.0f%% 改为 %.0f", act == 154 ? "扇形火" : "劫火",
            mons::Name(Rd<std::uint32_t>(m + kMonType)), dmg, act, pct, dmg * pct / 100.0f);
    }
}

// 审判伤害：主循环记下的，加进这只怪本帧的伤害里（之后照游戏原样扣血、锁血、倒下）
void AddJudgment(std::uintptr_t comp, std::uintptr_t m)
{
    float add = 0;
    {
        std::lock_guard<std::mutex> lk(g_pendMx);
        for (auto it = g_pend.begin(); it != g_pend.end();) {
            if (it->m != m) { ++it; continue; }
            add += it->dmg;
            it = g_pend.erase(it);
        }
        g_pendCount = (int)g_pend.size();
    }
    if (!(add > 0)) return;
    Wr<float>(comp + kDmgThisFrame, Rd<float>(comp + kDmgThisFrame) + add);
    Log("审判：%s 受到 %.0f 点伤害", mons::Name(Rd<std::uint32_t>(m + kMonType)), add);
}

// 伤害结算（本帧伤害从血里减掉之前，每只怪每帧都来）
void OnDamageApply(hook::Ctx* c)
{
    if (!control::Any()) return;
    const std::uintptr_t comp = c->rsi;
    const std::uintptr_t m = P(comp + kDmgMonster);
    if (!m) return;
    ScaleNova(comp, m);
    if (g_pendCount.load()) AddJudgment(comp, m);
}

// 单次命中结算的入口：这一下的部位伤害（扣部位耐久 → 硬直，记部位破坏值）按劫火 / 扇形火的比例缩。
// 血量伤害不在这里动，留给 ScaleNova 在帧末统一缩，免得缩两次
std::atomic<int> g_partLogs{0};
// 受击硬直（设置里每只怪一项，房间同步）
float FlinchPct(const Config& cfg, std::uint32_t type)
{
    if (type == kFatalis) return cfg.fatalisFlinch;
    if (type == kRajang || type == kFuriousRajang) return cfg.rajangFlinch;
    if (type == kAlatreon) return cfg.alatreonFlinch;
    if (type == kVelkhana) return cfg.velkhanaFlinch;
    return 100.0f;
}

std::atomic<int> g_flinchLogs{0};
void OnHitApply(hook::Ctx* c)
{
    if (!control::Any()) return;
    const std::uintptr_t m = P(c->rcx + kDmgMonster);
    if (!m) return;
    const std::uintptr_t v = c->r8;
    const float a = Rd<float>(v + kHitPartA), b = Rd<float>(v + kHitPartB);
    if (!(a + b > 0)) return;
    int act = 0;
    const float nova = NovaPct(m, &act);
    // 受击硬直：出手的是猎人就不管（猎人照常打出硬直）
    const std::uint32_t type = Rd<std::uint32_t>(m + kMonType);
    const std::uintptr_t from = P(c->rdx + kHitFrom);
    const bool hunter = from && Readable(from, 8) && P(from) == kVtPlayer;
    const float flinch = hunter ? 100.0f : FlinchPct(*Cfg(), type);
    if (nova == 100.0f && flinch == 100.0f) return;
    const float pct = nova * flinch / 100.0f;
    Wr<float>(v + kHitPartA, a * pct / 100.0f);
    Wr<float>(v + kHitPartB, b * pct / 100.0f);
    if (nova != 100.0f && g_partLogs.load() < 12) {
        ++g_partLogs;
        Log("%s部位伤害：%s 这一下 %.0f（黑龙动作 %d），按 %.0f%% 改为 %.0f", act == 154 ? "扇形火" : "劫火",
            mons::Name(type), a + b, act, nova, (a + b) * nova / 100.0f);
    }
    if (flinch != 100.0f && g_flinchLogs.fetch_add(1) < 40) {
        // 出手的是谁、打在哪个部位、那个部位还剩多少耐久（核对硬直从哪来）
        const char* who = !from ? "无" : "其他对象";
        for (const mons::Mon& x : mons::List())
            if (x.m == from) who = mons::Name(x.type);
        const std::uintptr_t col = P(c->rdx + 0x28);
        const std::uint32_t part = col ? Rd<std::uint32_t>(col + 0x60) : 999;
        const std::uintptr_t pp = c->rcx + 0x18 + (std::uintptr_t)part * 0x1F8;
        const float dur = part < 32 ? Rd<float>(pp + 0x24) : -1, durMax = part < 32 ? Rd<float>(pp + 0x20) : -1;
        Log("受击硬直：%s 被 %s 打中，部位 %u（耐久 %.0f/%.0f），血量伤害 %.0f，部位伤害 %.0f 按 %.0f%% 改为 %.0f；"
            "其余 %.0f %.0f %.0f %.0f %.0f",
            mons::Name(type), who, part, dur, durMax, Rd<float>(v + 4) + Rd<float>(v + 0xC), a + b, pct, (a + b) * pct / 100.0f,
            Rd<float>(v + 0x14), Rd<float>(v + 0x18), Rd<float>(v + 0x1C), Rd<float>(v + 0x20), Rd<float>(v + 0x24));
    }
}

// 小地图以操控的怪为中心：雷达每次都现读主玩家的 mWorldPos（+0x240），没有单独存中心。
// 在它读的地方把「玩家」换成一个假对象，假对象 +0x240 放怪物的位置。只改寄存器，猎人和怪物本身的数据不动
std::atomic<bool> g_radarOn{false};   // 后台线程每 100ms 更新：操控中且开关打开
alignas(16) std::uint8_t g_radarFake[0x260];
thread_local std::uint64_t t_radarR13 = 0;

bool FillRadarFake()
{
    float p[3];
    if (!g_radarOn.load() || !control::Position(p)) return false;
    std::memcpy(g_radarFake + kWorldPos, p, sizeof(p));
    return true;
}

// 图标（怪物、队友等）：相对位置 = 目标 - [玩家+0x240]。搬走的 mov r8,rdi 会把换过的 rdi 带进去，rdi 之后只被 pop
void OnRadarBeacon(hook::Ctx* c)
{
    if (FillRadarFake()) c->rdi = reinterpret_cast<std::uint64_t>(g_radarFake);
}

// 底图滚动：两次读 [r13+0x240/0x248] 之间把 r13 换成假对象，读完换回来（后面 r13 还当玩家用）
void OnRadarMapStart(hook::Ctx* c)
{
    t_radarR13 = 0;
    if (!FillRadarFake()) return;
    t_radarR13 = c->r13;
    c->r13 = reinterpret_cast<std::uint64_t>(g_radarFake);
}

void OnRadarMapEnd(hook::Ctx* c)
{
    if (!t_radarR13) return;
    c->r13 = t_radarR13;
    t_radarR13 = 0;
}

// ---- 安装 ----
bool BytesAre(std::uintptr_t a, std::initializer_list<std::uint8_t> want)
{
    if (!Readable(a, want.size())) return false;
    return std::memcmp(reinterpret_cast<const void*>(a), want.begin(), want.size()) == 0;
}

bool BytesAre(std::uintptr_t a, const std::uint8_t* want, std::size_t n)
{
    return Readable(a, n) && std::memcmp(reinterpret_cast<const void*>(a), want, n) == 0;
}

void HookRadar()
{
    static const std::uint8_t beacon[] = {0x4C, 0x8B, 0xC7, 0x48, 0x8B, 0xD0};
    static const std::uint8_t mapStart[] = {0xF3, 0x41, 0x0F, 0x10, 0xB5, 0x48, 0x02, 0x00, 0x00};
    static const std::uint8_t mapEnd[] = {0x48, 0x8B, 0x4F, 0x58, 0x0F, 0x28, 0xCE};
    if (!BytesAre(kRadarBeacon, beacon, sizeof(beacon)) || !BytesAre(kRadarMapStart, mapStart, sizeof(mapStart)) ||
        !BytesAre(kRadarMapEnd, mapEnd, sizeof(mapEnd))) {
        Log("小地图：字节不匹配，未挂钩");
        return;
    }
    // 先挂「换回来」那一处，保证换掉 r13 的那一处生效时它已经在了
    const bool ok = hook::InstallCtxHook(kRadarBeacon, sizeof(beacon), OnRadarBeacon, beacon, sizeof(beacon)) &&
                    hook::InstallCtxHook(kRadarMapEnd, sizeof(mapEnd), OnRadarMapEnd, mapEnd, sizeof(mapEnd)) &&
                    hook::InstallCtxHook(kRadarMapStart, sizeof(mapStart), OnRadarMapStart, mapStart, sizeof(mapStart));
    Log("小地图：%s", ok ? "挂钩成功" : "挂钩失败");
}

bool HookEntry(std::uintptr_t site, hook::Handler h, const char* name)
{
    std::vector<std::uint8_t> disp;
    const std::size_t len = hook::CopyPrologue(site, 5, disp);
    const bool ok = len && hook::InstallCtxHook(site, len, h, disp.data(), disp.size());
    if (ok) Log("%s：挂钩成功", name);
    else Log("%s：挂钩失败（%s）", name, hook::Describe(site).c_str());
    return ok;
}

bool HookSkip(std::uintptr_t site, hook::SkipHandler h, const char* name)
{
    std::vector<std::uint8_t> disp;
    const std::size_t len = hook::CopyPrologue(site, 5, disp);
    const bool ok = len && hook::InstallEntryHook(site, len, h, disp.data(), disp.size());
    if (ok) Log("%s：挂钩成功", name);
    else Log("%s：挂钩失败（%s）", name, hook::Describe(site).c_str());
    return ok;
}

void ReadCommands()
{
    const std::wstring path = g_dir + L"lab_cmd.txt";
    HANDLE f = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    std::string text;
    char buf[4096];
    DWORD n = 0;
    while (::ReadFile(f, buf, sizeof(buf), &n, nullptr) && n) text.append(buf, n);
    ::CloseHandle(f);
    ::DeleteFileW(path.c_str());
    std::istringstream in(text);
    std::string line;
    std::lock_guard<std::mutex> lk(g_cmdMx);
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (!line.empty()) g_cmds.push_back(line);
    }
}

FILETIME g_cfgTime{};
void ResetEdit();

void ReloadConfig(bool force)
{
    const std::wstring path = g_dir + L"JureiSojutsu.ini";
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    const bool exists = ::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa);
    if (!force && exists && ::CompareFileTime(&fa.ftLastWriteTime, &g_cfgTime) == 0) return;
    auto c = std::make_shared<Config>();
    std::string err;
    if (!LoadConfig(path, *c, err)) { Log("配置：%s", err.c_str()); return; }
    if (!err.empty()) { Log("配置：%s", err.c_str()); Chat("咒灵操术：" + err); }
    // 老版本的配置文件：补上新加的招式再存回去（别的设置原样保留）
    if (UpgradeConfig(*c)) Log(SaveConfig(path, *c) ? "配置：已升级，已补充新招式" : "配置：已升级，但保存失败");
    if (::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) g_cfgTime = fa.ftLastWriteTime;
    Publish(c);
    // 面板开着时有人直接改了配置文件：面板里那份也换成新的（正在录键时不动，录完下次保存会覆盖）
    if (g_panelOpen.load() && !g_capturing.load()) {
        std::lock_guard<std::mutex> lk(g_uiMx);
        ResetEdit();
    }
    Log("配置：已加载（操控%s；黑龙两足 %zu 个、四足 %zu 个、飞行 %zu 个、高台 %zu 个，金狮子 %zu 个，煌黑龙地面 %zu 个、飞行 %zu 个，"
        "冰呪龙地面 %zu 个、飞行 %zu 个招式键）",
        KindName(c->control), c->keys[kL2].size(), c->keys[kL4].size(), c->keys[kFly].size(), c->keys[kHigh].size(),
        c->keys[kRajangMoves].size(), c->keys[kAlatreonMoves].size(), c->keys[kAlatreonFly].size(), c->keys[kVelkhanaMoves].size(),
        c->keys[kVelkhanaFly].size());
}

// ---- 设置面板 ----
// 下面几个都拿着 g_uiMx 调（里面会拿 g_cfgMx，顺序固定是先 g_uiMx 后 g_cfgMx）

// 面板那份换成现在实际用的设置（本机改了、还没发出去的房间设置项保留面板里的值）
void ResetEdit()
{
    g_edit = *Cfg();
    for (int i = 0; i < link::kRoomVals; ++i)
        if (g_roomPend & (1u << i)) *RoomField(g_edit, i) = g_roomPendVals.v[i];
    g_editRoom = RoomOf(g_edit);
}

// 房间设置变了：面板里这几项跟着换（本机改了还没发出去的项不动）
void SyncEditRoom()
{
    const link::Room r = RoomOf(*Cfg());
    for (int i = 0; i < link::kRoomVals; ++i) {
        if (g_roomPend & (1u << i)) continue;
        *RoomField(g_edit, i) = r.v[i];
        g_editRoom.v[i] = r.v[i];
    }
}

// 面板改的设置马上生效。联机时改了房间设置的项：记下来，停手 0.4 秒发给队友；
// 自己的设置文件里只换本机改的项，房间里别人的值不写进去
void ApplyEdit()
{
    auto own = std::make_shared<Config>(g_edit);
    bool on;
    {
        std::lock_guard<std::mutex> lk(g_cfgMx);
        on = g_roomOn;
    }
    const link::Room now = RoomOf(g_edit);
    if (on) {
        link::Room mine = RoomOf(*Own());
        for (int i = 0; i < link::kRoomVals; ++i) {
            if (now.v[i] == g_editRoom.v[i]) continue;
            mine.v[i] = now.v[i];
            g_roomPend |= 1u << i;
            g_roomPendVals.v[i] = now.v[i];
        }
        PutRoom(*own, mine);
    }
    g_editRoom = now;
    Publish(own);
}

// 后台线程每圈调：房间设置变了（进出房间、队友改了、换了房主）就换上，面板跟着变，队友改的在聊天框提示
void PollRoom()
{
    const link::RoomView v = netplay::Room();
    std::shared_ptr<const Config> own;
    link::Room old;
    bool wasOn;
    {
        std::lock_guard<std::mutex> lk(g_cfgMx);
        if (v.active == g_roomOn && (!v.active || std::memcmp(&v.vals, &g_room, sizeof(link::Room)) == 0)) return;
        wasOn = g_roomOn;
        old = g_room;
        g_roomOn = v.active;
        g_room = v.vals;
        own = g_own;
    }
    Publish(own);
    {
        std::lock_guard<std::mutex> lk(g_uiMx);
        SyncEditRoom();
    }
    const link::Room mine = RoomOf(*own);
    if (v.active != wasOn) {
        const bool differ = std::memcmp(&mine, &v.vals, sizeof(link::Room)) != 0;
        std::string vals;
        for (int i = 0; i < link::kRoomVals; ++i)
            vals += std::string(i ? "，" : "") + kRoomNames[i] + " " + RoomText(i, v.active ? v.vals.v[i] : mine.v[i]);
        Log(v.active ? "房间设置：已与队友同步（%s）" : "房间设置：房间里没有其他装了插件的玩家，恢复为本机设置（%s）", vals.c_str());
        if (differ) Chat(v.active ? "咒灵操术：血量和伤害设置已与房间同步" : "咒灵操术：血量和伤害设置已恢复为本机设置");
        return;
    }
    for (int i = 0; i < link::kRoomVals; ++i) {
        if (v.vals.v[i] == old.v[i]) continue;
        const std::string who = v.from[i] ? netplay::Name(v.from[i]) : "本机";
        Log("房间设置：%s %s → %s（%s）", kRoomNames[i], RoomText(i, old.v[i]).c_str(), RoomText(i, v.vals.v[i]).c_str(),
            v.stamp[i] ? (who + " 修改").c_str() : (who + " 是房主").c_str());
        if (v.stamp[i] && v.from[i]) Chat("咒灵操术：" + who + " 将" + kRoomNames[i] + "改为 " + RoomText(i, v.vals.v[i]));
    }
}

void SaveEdit(const Config& c)
{
    const std::wstring path = g_dir + L"JureiSojutsu.ini";
    if (!SaveConfig(path, c)) { Log("配置：保存失败"); return; }
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) g_cfgTime = fa.ftLastWriteTime;   // 自己写的，不用再读一遍
    Log("配置：已保存");
}

void SetPanel(bool open)
{
    if (open) {
        std::lock_guard<std::mutex> lk(g_uiMx);
        ResetEdit();
        g_model.cfg = &g_edit;
    }
    overlay::SetOpen(open);
    const bool on = overlay::IsOpen();
    g_panelOpen = on;
    pad::SetBlock(on);
    cursorfilter::SetBlock(on);
    kbmfilter::SetBlock(on);
    if (!on) g_capturing = false;
    if (open && !on) Chat("咒灵操术：设置面板打不开，详见 JureiSojutsu.log");
    else Log(on ? "面板：打开" : "面板：关闭");
}

void OnOverlayInit(float scale)
{
    panel::Init(scale);
    std::lock_guard<std::mutex> lk(g_uiMx);
    ui::Init(scale);
}

void OnOverlayOpened()
{
    std::lock_guard<std::mutex> lk(g_uiMx);
    ui::OnOpen(g_model);
}

void OnOverlayDraw(float w, float h)
{
    std::lock_guard<std::mutex> lk(g_uiMx);
    if (g_model.wantIme) {   // 在打字：输入法的拼音和候选词拿来给面板画
        overlay::ImeText t = overlay::GetImeText();
        g_model.imeComp = std::move(t.comp);
        g_model.imeCands = std::move(t.cands);
        g_model.imeSel = t.sel;
    } else if (!g_model.imeComp.empty() || !g_model.imeCands.empty()) {
        g_model.imeComp.clear();
        g_model.imeCands.clear();
        g_model.imeSel = -1;
    }
    ui::Draw(g_model, w, h);
    overlay::SetImeWanted(g_model.wantIme);   // 在打全队消息：把输入法挂回来，能打中文
}

// 操控中照常给游戏的键：菜单、聊天、截图、系统键，除非被正在操控的怪的招式占用了
std::vector<int> PassKeys(const Config& c, int kind)
{
    if (kind < 0) kind = c.control;
    std::vector<int> used = {'W', 'A', 'S', 'D', VK_TAB};
    for (int t = FirstTable(kind); t < FirstTable(kind) + TableCount(kind); ++t)
        for (const Binding& b : c.keys[t]) used.insert(used.end(), b.keys.begin(), b.keys.end());
    auto isUsed = [&](int vk) {
        if (vk == VK_LMENU || vk == VK_RMENU) vk = VK_MENU;
        return std::find(used.begin(), used.end(), vk) != used.end();
    };
    std::vector<int> pass;
    for (int vk : {VK_ESCAPE, VK_RETURN, VK_SNAPSHOT, VK_LWIN, VK_RWIN, VK_APPS, VK_CAPITAL, VK_NUMLOCK, VK_SCROLL, VK_MENU,
                   VK_LMENU, VK_RMENU})
        if (!isUsed(vk)) pass.push_back(vk);
    for (int vk = VK_F1; vk <= VK_F12; ++vk)
        if (!isUsed(vk)) pass.push_back(vk);
    return pass;
}

// 键鼠、光标过滤：游戏的 dinput8 可能晚一点才加载、光标函数的指针也是开局一阵子才写进去，
// 装不上就隔两秒再试，最多试 10 分钟
struct Retry {
    const char* name;
    bool (*install)(std::string&);
    bool (*installed)();
    int tries = 0;
    ULONGLONG last = 0;
    void Try(ULONGLONG now)
    {
        if (installed() || tries >= 300 || now - last <= 2000) return;
        last = now;
        ++tries;
        std::string info;
        const bool ok = install(info);
        if (ok || tries == 1 || tries == 30 || tries == 300) Log("%s：%s", name, info.c_str());
        if (ok && g_panelOpen.load()) {   // 面板已经开着：补上拦截
            kbmfilter::SetBlock(true);
            cursorfilter::SetBlock(true);
        }
    }
};

DWORD WINAPI Worker(LPVOID)
{
    wchar_t path[MAX_PATH] = {};
    ::GetModuleFileNameW(g_module, path, MAX_PATH);
    std::wstring dir(path);
    dir = dir.substr(0, dir.find_last_of(L"\\/") + 1) + L"JureiSojutsu\\";
    ::CreateDirectoryW(dir.c_str(), nullptr);
    g_dir = dir;
    LogInit(dir + L"JureiSojutsu.log");
    // 带上文件位置：有玩家在 MOD 盒子里停用了还在加载，多半是游戏目录里另有一份（手动解压的、盒子还原的旧版）
    Log("咒灵操术 %s（构建 %s %s）：启动，文件 %s", kVersion, __DATE__, __TIME__, ToUtf8(path).c_str());
    control::SetDataDir(dir);
    ReloadConfig(true);

    // Steam 壳解开代码之前，挂钩点上的字节是乱的
    const ULONGLONG t0 = ::GetTickCount64();
    while (!BytesAre(kThinkEmUpdate, {0x40, 0x53, 0x56, 0x57, 0x48, 0x83, 0xEC, 0x40})) {
        if (g_stop || ::GetTickCount64() - t0 > 180000) { Log("启动：代码段等待超时"); return 0; }
        ::Sleep(200);
    }
    ::Sleep(1500);
    std::uintptr_t tb = 0;
    std::size_t tl = 0;
    if (!hook::TextRange(EXE, tb, tl) || !hook::InitArena(tb, tb + tl)) { Log("启动：可执行内存分配失败"); return 0; }

    bool ok = HookEntry(kMainUpdate, OnMainUpdate, "sMhMain::move");
    ok &= HookSkip(kThinkEmUpdate, OnThinkEm, "cThinkEm::update");
    ok &= HookSkip(kLaunchAction, OnLaunchAction, "LaunchAction");
    if (BytesAre(kSetListenerPosition, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10}))
        HookEntry(kSetListenerPosition, OnListener, "SetListenerPosition");
    else
        Log("SetListenerPosition：字节不匹配，未挂钩");
    if (BytesAre(kSetObstruction, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x40}))
        HookEntry(kSetObstruction, OnObstruction, "声音遮挡");
    else
        Log("声音遮挡：字节不匹配，未挂钩");
    static const std::uint8_t camDisp[] = {0xF3, 0x0F, 0x10, 0x96, 0x14, 0x03, 0x00, 0x00};
    if (BytesAre(kCamFollowDone, {0xF3, 0x0F, 0x10, 0x96, 0x14, 0x03, 0x00, 0x00})) {
        const bool c = hook::InstallCtxHook(kCamFollowDone, 8, OnCamFollow, camDisp, 8);
        Log("镜头跟随点：%s", c ? "挂钩成功" : "挂钩失败");
        ok &= c;
    } else {
        Log("镜头跟随点：字节不匹配，未挂钩");
        ok = false;
    }
    HookRadar();
    if (BytesAre(kPlayerHit, {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x89, 0x58, 0x76, 0x00, 0x00}))
        HookSkip(kPlayerHit, OnPlayerHit, "猎人受击");
    else
        Log("猎人受击：字节不匹配，未挂钩（无敌不可用）");
    // mov [rsp+0x10],rbx; mov [rsp+0x18],rsi; push rdi; sub rsp,0x40
    if (BytesAre(kLightChange, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57, 0x48, 0x83, 0xEC, 0x40}))
        HookSkip(kLightChange, OnLightChange, "光照");
    else
        Log("光照：字节不匹配，未挂钩（煌黑龙在别的场地转属性会丢灯光）");
    // mov rcx,[rsi+8]; test byte [rcx+0x1DB64],0x30，后面紧跟 jne（钳 1 血）
    static const std::uint8_t floorDisp[] = {0x48, 0x8B, 0x4E, 0x08, 0xF6, 0x81, 0x64, 0xDB, 0x01, 0x00, 0x30};
    if (BytesAre(kHpFloorCheck, {0x48, 0x8B, 0x4E, 0x08, 0xF6, 0x81, 0x64, 0xDB, 0x01, 0x00, 0x30, 0x0F, 0x85}) &&
        BytesAre(kHpFloorDone, {0x8B, 0x96, 0x00, 0x44, 0x00, 0x00}))
        Log("锁血：%s", hook::InstallBranchHook(kHpFloorCheck, sizeof(floorDisp), OnHpFloor, floorDisp, sizeof(floorDisp),
                                                 kHpFloorDone) ? "挂钩成功" : "挂钩失败");
    else
        Log("锁血：字节不匹配，未挂钩");
    // 劫火伤害：本帧伤害从血里减掉之前按设置打折
    static const std::uint8_t dmgDisp[] = {0x8B, 0x96, 0x00, 0x44, 0x00, 0x00, 0x4C, 0x8D, 0x85, 0x00, 0x01, 0x00, 0x00};
    if (BytesAre(kDmgApply, {0x8B, 0x96, 0x00, 0x44, 0x00, 0x00, 0x4C, 0x8D, 0x85, 0x00, 0x01, 0x00, 0x00, 0xF3, 0x0F, 0x5C, 0xB6, 0xF4, 0x41}))
        Log("劫火伤害：%s", hook::InstallCtxHook(kDmgApply, sizeof(dmgDisp), OnDamageApply, dmgDisp, sizeof(dmgDisp)) ? "挂钩成功" : "挂钩失败");
    else
        Log("劫火伤害：字节不匹配，未挂钩");
    // 劫火部位伤害：mov rax,rsp; push rbx; push rbp; push rsi; push rdi; push r12; ...; sub rsp,0xB8
    if (BytesAre(kHitApply, {0x48, 0x8B, 0xC4, 0x53, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57,
                             0x48, 0x81, 0xEC, 0xB8, 0x00, 0x00, 0x00}))
        HookEntry(kHitApply, OnHitApply, "劫火部位伤害");
    else
        Log("劫火部位伤害：字节不匹配，未挂钩");
    // 无敌兜底、审判：血量类写当前血量的几处 movss [rcx+0x64],xmmN（后面紧跟 ret）
    {
        static const hook::Handler kHpHandlers[3] = {OnHpStore<0>, OnHpStore<1>, OnHpStore<2>};
        int hooked = 0;
        for (const HpStore& s : kHpStores) {
            const std::uint8_t modrm = std::uint8_t(0x41 | (s.xmm << 3));
            const std::uint8_t disp[] = {0xF3, 0x0F, 0x11, modrm, 0x64};
            if (BytesAre(s.site, {0xF3, 0x0F, 0x11, modrm, 0x64, 0xC3}) && hook::InstallCtxHook(s.site, 5, kHpHandlers[s.xmm], disp, 5))
                ++hooked;
            else
                Log("血量：%p 字节不匹配或挂钩失败", (void*)s.site);
        }
        Log("血量：%d / %d 处挂钩成功", hooked, (int)(sizeof(kHpStores) / sizeof(kHpStores[0])));
    }
    Chat(ok ? std::string("咒灵操术 ") + kVersion + " 已加载" : "咒灵操术：安装失败，详见 JureiSojutsu.log");
    netplay::Start(kVersion);

    {
        std::lock_guard<std::mutex> lk(g_uiMx);
        ResetEdit();
        g_model.cfg = &g_edit;
        g_model.version = kVersion;
    }
    overlay::Callbacks cb;
    cb.init = OnOverlayInit;
    cb.opened = OnOverlayOpened;
    cb.draw = OnOverlayDraw;
    cb.fx = panel::Draw;
    std::string ovErr;
    const bool overlayOk = overlay::Install(cb, ovErr);
    if (!overlayOk) Log("面板：安装失败（%s）", ovErr.c_str());
    overlay::SetMessageFilter(kbmfilter::SwallowMessage);

    Retry filters[] = {{"键鼠", kbmfilter::Install, kbmfilter::Installed}, {"光标", cursorfilter::Install, cursorfilter::Installed}};
    ULONGLONG lastPad = 0, lastCfg = 0, lastCmd = 0, dirtyAt = 0;
    bool mainStalled = false, monIdle = false;
    int stallLogs = 0;
    while (!g_stop) {
        const ULONGLONG now = ::GetTickCount64();
        if (!pad::Installed() && now - lastPad > 2000) {
            lastPad = now;
            std::string info;
            if (pad::Install(info)) Log("手柄：安装成功（%s）", info.c_str());
        }
        for (Retry& f : filters) f.Try(now);
        if (now - lastCfg > 500) { lastCfg = now; ReloadConfig(false); }
        if (now - lastCmd > 100) { lastCmd = now; ReadCommands(); }

        // 设置面板：开关、录键要的按键、改了就生效，停手 0.4 秒再存盘
        if ((pad::TakePanel() || g_panelReq.exchange(false)) && !g_capturing.load()) {
            if (!g_panelOpen.load() && (!overlayOk || overlay::Failed())) Chat("咒灵操术：设置面板打不开，详见 JureiSojutsu.log");
            else SetPanel(!g_panelOpen.load());
        }
        if (overlay::Watchdog() && g_panelOpen.load()) {   // 开了好几秒还画不出来：先关掉，别一直挡着输入
            SetPanel(false);
            Chat("咒灵操术：设置面板没画出来，已关闭，可以再试一次");
        }
        if (g_panelOpen.load() && overlay::Failed()) SetPanel(false);
        std::unique_ptr<Config> toSave;
        bool closeReq = false;
        unsigned roomMask = 0;
        link::Room roomVals;
        {
            std::lock_guard<std::mutex> lk(g_uiMx);
            ui::Model& m = g_model;
            m.padHeld = pad::Read().held;
            m.keysHeld = m.capture == 1 ? keys::HeldNow(false) : m.capture == 2 ? keys::HeldNow(true) : std::vector<int>();
            g_capturing = g_panelOpen.load() && m.capture != 0;
            if (m.reqSave) {
                m.reqSave = false;
                ApplyEdit();
                dirtyAt = now;
            }
            if (m.reqClose) {
                m.reqClose = false;
                closeReq = true;
            }
            if (dirtyAt && now - dirtyAt > 400) {
                dirtyAt = 0;
                toSave.reset(new Config(*Own()));   // 自己的设置（不含房间里别人的值）
                roomMask = g_roomPend;
                roomVals = g_roomPendVals;
                g_roomPend = 0;
            }
            m.status = LastChat(6000);
        }
        if (closeReq) SetPanel(false);
        // 写盘放到锁外面：面板开着时画面那边每帧都等这把锁
        if (toSave) SaveEdit(*toSave);
        // 联机时改的房间设置：发给队友（发完下面 PollRoom 就会换上）
        if (roomMask) netplay::EditRoom(roomMask, roomVals);
        PollRoom();
        // 主循环超过 0.5 秒没走（读盘、结算画面或卡住）：开关键由这里处理（只管停止）
        const ULONGLONG mb = g_mainBeat.load();
        const bool stalled = mb && now - mb > 500;
        if (stalled != mainStalled) {
            mainStalled = stalled;
            if (stallLogs < 40) {
                ++stallLogs;
                Log(stalled ? "主循环：超过 0.5 秒未更新" : "主循环：恢复更新");
            }
        }
        if (stalled) {
            const bool padToggle = pad::TakeToggle();
            const bool keyToggle = KeyEdge(*Cfg());
            if ((padToggle || keyToggle) && control::Monster()) {
                control::Stop();
                Chat("咒灵操术：已停止");
            }
        }
        // 操控的怪停止更新（任务结束、过场、单人暂停）：手柄已交还游戏（见 pad 的 Filter），记一笔
        const bool ctl = control::Monster() != 0;
        const bool idle = ctl && !control::Live();
        if (idle != monIdle) {
            monIdle = idle;
            std::string act;
            const int id = control::CurrentAction(act);
            if (ctl) Log(idle ? "操控：怪物停止更新（动作 %d，%s），手柄交还游戏" : "操控：怪物恢复更新（动作 %d，%s）", id, act.c_str());
        }
        // 血条和出招表：操控中、没有菜单开着时画（不拦输入；出招表可用 Share / Tab 隐藏）。
        // 两样都关着也开着特效层：游戏窗口的消息过滤（挡猎人的键鼠）要靠它换上的窗口过程
        const auto pc = Cfg();
        const bool live = control::Live();
        overlay::SetFx(live && !g_menu.load());
        g_radarOn = live;
        control::SetPanelAvailable(!overlay::Failed());
        // 操控中：猎人读不到键盘（菜单、聊天、F 键除外）和鼠标按键，鼠标移动照常转镜头
        const bool kbmCtl = live && !g_menu.load() && !g_panelOpen.load();
        kbmfilter::SetControl(kbmCtl, kbmCtl ? PassKeys(*pc, control::Kind()) : std::vector<int>());
        FlushChat();
        ::Sleep(30);
    }
    return 0;
}

} // namespace

// 和别的插件（比如 Better-IN-Q）共用游戏里的输入函数指针时用（见 hook.h 的「串成一条链」）
extern "C" __declspec(dllexport) void* InputHookFor(void* api) { return pad::ChainFor(api); }

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        ::DisableThreadLibraryCalls(module);
        HANDLE t = ::CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
        if (t) ::CloseHandle(t);
    } else if (reason == DLL_PROCESS_DETACH) {
        ::InterlockedExchange(&g_stop, 1);
    }
    return TRUE;
}
