// ============================================================================
//  咒灵操术 —— 作为房主操控黑龙，镜头跟着黑龙走，朋友来打你
//
//  挂四个点：
//    sMhMain::move       主循环：开关操控、找黑龙、执行调试命令
//    cThinkEm::update    怪物 AI：操控中跳过，换成 control::OnThink
//    LaunchAction        怪物发起动作：分辨插件发起的和游戏发起的（受击等）
//    镜头跟随点          算完跟随点之后换成黑龙的位置
//
//  设置：plugins\JureiSojutsu\JureiSojutsu.ini（改完保存即生效），也可以在游戏里打开设置面板（ui.cpp）改
//  调试命令：plugins\JureiSojutsu\lab_cmd.txt（每 100ms 读一次，读完删除），见 Exec()
// ============================================================================
#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <deque>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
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
#include "overlay.h"
#include "pad.h"
#include "panel.h"
#include "teamchat.h"
#include "ui.h"

using namespace game;

namespace {

const char* const kVersion = "1.0.3";

HMODULE g_module = nullptr;
std::wstring g_dir;
volatile LONG g_stop = 0;

std::mutex g_cmdMx;
std::deque<std::string> g_cmds;

std::atomic<std::uintptr_t> g_fatalis{0};
std::atomic<bool> g_logActs{false};
std::atomic<int> g_dumpEvery{0};
std::shared_ptr<const Config> g_cfg = std::make_shared<Config>();
std::mutex g_cfgMx;
std::uint64_t g_frame = 0;
int g_missing = 0;                   // 黑龙连续几次不在怪物表里
std::atomic<bool> g_prevKey{false};
std::atomic<bool> g_menu{false};     // 有菜单开着（带 0.25 秒的关闭延迟）
ULONGLONG g_menuClosedAt = 0;
std::atomic<ULONGLONG> g_mainBeat{0};   // 主循环最近一次走到（后台线程据此判断主循环停没停）
std::atomic<bool> g_prevPanelKey{false};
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

std::uintptr_t FindFatalis()
{
    mons::Scan();
    return mons::Find(kFatalis);
}

// 血量设置：每只怪第一次见到时记下原本的最大血量，按设置的百分比改最大血量，当前血量按比例跟着换算。
// 只在主循环线程里碰
struct HpState {
    float base;      // 原本的最大血量
    float applied;   // 已经按哪个百分比改过
};
std::map<std::uintptr_t, HpState> g_hp;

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
        HpState s = it != g_hp.end() ? it->second : HpState{max, 100.0f};
        const float want = x.type == kFatalis ? cfg.fatalisHp
                         : (x.type == kRajang || x.type == kFuriousRajang) ? cfg.rajangHp : 100.0f;
        // 最大血量被别处改了（换了一只怪、别的模组）：以现在的为准，重新算
        if (it != g_hp.end() && std::fabs(max - s.base * s.applied / 100.0f) > 1.0f) s = HpState{max, 100.0f};
        // 原本的血量不像真的（读错了、被别处改坏了）：不动
        if (s.base < 100.0f || s.base > 1.0e6f) { keep[x.m] = s; continue; }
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
    const std::uintptr_t m = g_fatalis.load();
    if (!m) { Chat("咒灵操术：未找到黑龙"); return; }
    std::string err;
    if (control::Start(m, err)) {
        const auto cfg = Cfg();
        control::SetUsingKeyboard(byKeyboard);
        Chat(std::string("咒灵操术：开始操控（") + (byKeyboard ? "Tab" : (cfg->psButtons ? "Share" : "View")) + " 显示 / 隐藏出招表）");
        if (cfg->partyMessage && !cfg->partyText.empty()) teamchat::Queue(cfg->partyText);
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
    const std::uintptr_t m = g_fatalis.load();
    if (op == "toggle") { Toggle(); return; }
    if (op == "log") { g_logActs = a == "on"; return; }
    if (op == "dump") { g_dumpEvery = a.empty() ? 0 : std::atoi(a.c_str()); if (m) DumpMonster(m); return; }
    if (!m) { Log("命令：执行失败，未找到黑龙"); return; }
    if (op == "hp") {   // hp [百分比]：把黑龙当前血量设为最大血量的这个百分比（测试转阶段用）；不带参数只记录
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
    const float want = control::Live() ? std::fmax(1.0f, cfg.soundBoost / 100.0f) : 1.0f;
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

void MainUpdate(double& findMs)
{
    ++g_frame;
    g_mainBeat = ::GetTickCount64();
    if (g_frame % 30 == 0) {
        // 每次都查怪物表：内存里残留的旧黑龙也算离开，新的一只从 P1 开始
        const std::uintptr_t m = g_fatalis.load();
        const long long t0 = QpcNow();
        const std::uintptr_t f = FindFatalis();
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
        // 黑龙没了（任务结束、换场景）：停止操控
        const std::uintptr_t c = control::Monster();
        if (c && (c != g_fatalis.load() || !InScene())) { control::Stop(); Log("操控：目标已失效，已停止"); }
        const std::vector<mons::Mon> list = mons::List();
        ApplyHp(*Cfg(), list);
        UpdateCulling(control::Live(), list);
    }
    control::MainTick();
    UpdateHunterHide();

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
    if (every > 0 && g_frame % (std::uint64_t)every == 0 && g_fatalis.load()) DumpMonster(g_fatalis.load());
}

// 耗时监测：这个钩子跑在游戏主线程上，单次超过 2 毫秒就记一条（最多 20 条），排查卡顿用
int g_slowLogs = 0;
void OnMainUpdate(hook::Ctx*)
{
    const long long t0 = QpcNow();
    double findMs = 0;
    MainUpdate(findMs);
    const double ms = QpcMs(QpcNow() - t0);
    if (ms > 2.0 && g_slowLogs < 20) {
        ++g_slowLogs;
        Log("性能：主循环钩子耗时 %.2f ms（其中查找黑龙 %.2f ms）", ms, findMs);
    }
}

bool OnThinkEm(hook::Ctx* c)
{
    if (!control::Monster()) return false;   // 每只怪每帧都进来：没在操控就什么都不读
    if (!control::OnThink(P(c->rcx + 8))) return false;
    return !control::CurrentConfig()->aiFilter;
}

bool OnLaunchAction(hook::Ctx* c)
{
    const std::uintptr_t m = c->rcx;
    if (!m || m != g_fatalis.load()) return false;
    const std::uint32_t id = (std::uint32_t)c->rdx;
    // 进函数时栈顶是返回地址，钩子把寄存器压在它下面：紧挨着 Ctx 之后
    const std::uintptr_t ret = *reinterpret_cast<const std::uintptr_t*>(reinterpret_cast<const char*>(c) + sizeof(hook::Ctx));
    if (g_logActs.load()) Log("LaunchAction：%u%s，返回地址 %p", id, control::t_ourCall ? "（插件）" : "", (void*)ret);
    if (control::OnLaunch(m, id, control::t_ourCall, ret == kAiLaunchReturn)) {
        c->rax = 0;   // 拦下：当作没发起成功
        return true;
    }
    control::NotePhase((int)id);   // 不管在不在操控，转阶段都记下
    return false;
}

// 猎人受击：操控中、开了无敌，自己的猎人受击时直接返回（原函数本来就总是返回 0）
std::atomic<int> g_hitLogs{0};
bool OnPlayerHit(hook::Ctx* c)
{
    if (!control::Monster() || c->rcx != Self() || !Cfg()->invincible) return false;
    if (g_hitLogs.load() < 20) {
        ++g_hitLogs;
        Log("无敌：已拦截一次受击");
    }
    c->rax = 0;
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
// 操控时把听者的位置换成镜头位置（看到哪就听到哪）。AkTransform 是三个向量（位置、前方、头顶，
// 顺序随 Wwise 版本不同），方向向量长度是 1，长度远大于 1 的那个是位置。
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
    v[3 * pos] = ear[0];
    v[3 * pos + 1] = ear[1];
    v[3 * pos + 2] = ear[2];
    std::memcpy(t_listener, v, sizeof(v));
    c->rcx = reinterpret_cast<std::uint64_t>(t_listener);
    if (!g_listenerSwapped.exchange(true)) Log("声音：听者位置已改为黑龙头部附近（第 %d 组）", pos);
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
// 操控中这一下要打死的是别的大型怪物（不是被操控的黑龙）就跳过这串判断，按算出来的血量（< 1 → 0）设血。
// 只在本帧确实有伤害、扣完不到 1 血时才跳，别的情况照游戏原样
std::atomic<int> g_floorLogs{0};
bool OnHpFloor(hook::Ctx* c)
{
    if (!control::Live()) return false;
    const std::uintptr_t comp = c->rsi;
    const std::uintptr_t m = P(comp + kDmgMonster);
    if (!m || m == control::Monster()) return false;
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

// 劫火伤害：被操控的黑龙在转阶段（动作 157~179）或 P3 劫火（180~197）里时，别的怪物这一帧受到的伤害按设置打折。
// 伤害结算里只剩各部位的合计，分不出是哪一下打的，所以按黑龙当时的动作算
std::atomic<int> g_novaLogs{0};
void OnDamageApply(hook::Ctx* c)
{
    const std::uintptr_t fat = control::Monster();
    if (!fat) return;
    const std::uintptr_t comp = c->rsi;
    const std::uintptr_t m = P(comp + kDmgMonster);
    if (!m || m == fat) return;
    const int act = Rd<int>(fat + kActCur + 4);
    const auto cfg = Cfg();
    float pct;
    if (act >= 157 && act <= 179) pct = cfg->shiftNovaDamage;
    else if (act >= 180 && act <= 197) pct = cfg->novaDamage;
    else return;
    const float dmg = Rd<float>(comp + kDmgThisFrame);
    if (!(dmg > 0) || pct == 100.0f) return;
    Wr<float>(comp + kDmgThisFrame, dmg * pct / 100.0f);
    if (g_novaLogs.load() < 12) {
        ++g_novaLogs;
        Log("劫火伤害：%s 受到 %.0f 点伤害（动作 %d），按 %.0f%% 改为 %.0f", mons::Name(Rd<std::uint32_t>(m + kMonType)), dmg, act,
            pct, dmg * pct / 100.0f);
    }
}

// 小地图以黑龙为中心：雷达每次都现读主玩家的 mWorldPos（+0x240），没有单独存中心。
// 在它读的地方把「玩家」换成一个假对象，假对象 +0x240 放黑龙的位置。只改寄存器，猎人和怪物本身的数据不动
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
    Log("%s：%s", name, ok ? "挂钩成功" : "挂钩失败");
    return ok;
}

bool HookSkip(std::uintptr_t site, hook::SkipHandler h, const char* name)
{
    std::vector<std::uint8_t> disp;
    const std::size_t len = hook::CopyPrologue(site, 5, disp);
    const bool ok = len && hook::InstallEntryHook(site, len, h, disp.data(), disp.size());
    Log("%s：%s", name, ok ? "挂钩成功" : "挂钩失败");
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
    {
        std::lock_guard<std::mutex> lk(g_cfgMx);
        g_cfg = c;
    }
    control::SetConfig(c);
    pad::SetToggleCombo(c->toggle);
    pad::SetPanelCombo(c->panel);
    // 面板开着时有人直接改了配置文件：面板里那份也换成新的（正在录键时不动，录完下次保存会覆盖）
    if (g_panelOpen.load() && !g_capturing.load()) {
        std::lock_guard<std::mutex> lk(g_uiMx);
        g_edit = *c;
    }
    Log("配置：已加载（两足 %zu 个、四足 %zu 个、飞行 %zu 个、高台 %zu 个招式键）", c->keys[kL2].size(), c->keys[kL4].size(),
        c->keys[kFly].size(), c->keys[kHigh].size());
}

// ---- 设置面板 ----
void ApplyEdit()   // 拿着 g_uiMx 调：面板改的设置马上生效
{
    auto c = std::make_shared<Config>(g_edit);
    {
        std::lock_guard<std::mutex> lk(g_cfgMx);
        g_cfg = c;
    }
    control::SetConfig(c);
    pad::SetToggleCombo(c->toggle);
    pad::SetPanelCombo(c->panel);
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
        g_edit = *Cfg();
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

// 操控中照常给游戏的键：菜单、聊天、截图、系统键，除非被招式占用了
std::vector<int> PassKeys(const Config& c)
{
    std::vector<int> used = {'W', 'A', 'S', 'D', VK_TAB};
    for (const auto& list : c.keys)
        for (const Binding& b : list) used.insert(used.end(), b.keys.begin(), b.keys.end());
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
    Log("咒灵操术 %s：启动", kVersion);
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
    Chat(ok ? std::string("咒灵操术 ") + kVersion + " 已加载" : "咒灵操术：安装失败，详见 JureiSojutsu.log");

    {
        std::lock_guard<std::mutex> lk(g_uiMx);
        g_edit = *Cfg();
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
                toSave.reset(new Config(g_edit));
            }
            m.status = LastChat(6000);
        }
        if (closeReq) SetPanel(false);
        // 写盘放到锁外面：面板开着时画面那边每帧都等这把锁
        if (toSave) SaveEdit(*toSave);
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
        // 黑龙停止更新（任务结束、过场、单人暂停）：手柄已交还游戏（见 pad 的 Filter），记一笔
        const bool ctl = control::Monster() != 0;
        const bool idle = ctl && !control::Live();
        if (idle != monIdle) {
            monIdle = idle;
            std::string act;
            const int id = control::CurrentAction(act);
            if (ctl) Log(idle ? "操控：黑龙停止更新（动作 %d，%s），手柄交还游戏" : "操控：黑龙恢复更新（动作 %d，%s）", id, act.c_str());
        }
        // 黑龙血条和出招表：操控中、没有菜单开着时画（不拦输入；出招表可用 Share / Tab 隐藏）。
        // 两样都关着也开着特效层：游戏窗口的消息过滤（挡猎人的键鼠）要靠它换上的窗口过程
        const auto pc = Cfg();
        const bool live = control::Live();
        overlay::SetFx(live && !g_menu.load());
        g_radarOn = live && pc->radarFollow;
        control::SetPanelAvailable(!overlay::Failed());
        // 操控中：猎人读不到键盘（菜单、聊天、F 键除外）和鼠标按键，鼠标移动照常转镜头
        const bool kbmCtl = live && !g_menu.load() && !g_panelOpen.load();
        kbmfilter::SetControl(kbmCtl, kbmCtl ? PassKeys(*pc) : std::vector<int>());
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
