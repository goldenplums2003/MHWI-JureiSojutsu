#pragma once
// ============================================================================
//  control.h —— 操控怪物：在它的 AI 更新里替 AI 做决定
//
//  每只被操控的怪一个控制器（黑龙、金狮子各有一套走路 / 转身 / 姿态的规矩），
//  输入来自本机的手柄键鼠。本机玩家操控的那只另有镜头、听者、血条、出招表跟着它。
// ============================================================================
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "config.h"
#include "feed.h"
#include "link.h"
#include "monsters.h"

namespace control {

void SetConfig(std::shared_ptr<const Config> c);
void SetDataDir(const std::wstring& dir);           // 插件的设置目录：第一次操控某种怪时把它的动作表写在这里

// ---- 本机玩家操控的那只 ----
bool Start(std::uintptr_t mon, std::string& err);   // 主循环线程里调
void Stop();
std::uintptr_t Monster();                            // 正在操控的怪（0 = 没在操控）
int Kind();                                          // 它是哪种（kKindFatalis / kKindRajang；没在操控 -1）
bool Live();                                         // 在操控，且怪物 1 秒内更新过（任务结束、过场时为 false）
// 主循环每帧调。受击反应（硬直、倒地、抓钩、陷阱、麻痹……）期间游戏不调 AI 更新，OnThink 不来，
// 心跳会断、手柄交还猎人：当前动作是受击反应、动画还在走，就由这里续上
void MainTick();
int CurrentAction(std::string& name);                // 正在操控的怪当前动作（没在操控返回 -1），日志用
void SetPaused(bool paused);                         // 菜单开着：不读手柄，怪物待机

// ---- 所有被操控的怪（伤害、仇恨要看）----
bool Any();                                          // 有没有怪在被操控（每只怪每帧都进的钩子先看这个）
bool Controlled(std::uintptr_t m);
int ControlledCount();
std::uintptr_t ControlledFatalis();                  // 被操控的黑龙（劫火打折用），没有返回 0

// 阶段（黑龙）：黑龙每次发起动作都调（不管在不在操控），看到转阶段动作就推进；换了一只黑龙就回到 P1
void NotePhase(int id);
void ResetPhase();

// 出招表面板（本机玩家操控的那只）
std::shared_ptr<const Config> CurrentConfig();
int Stance();                                        // 当前招式表（kL2 / kL4 / kFly / kHigh / kRajangMoves）
int Phase();                                         // 当前阶段 1..3
bool Enraged();                                      // 发怒中
bool BindingUsable(const Binding& b);                // 这条键位现在能不能用（阶段、怒）
bool PanelVisible();                                 // Share / Tab 切换
bool UsingKeyboard();                                // 最近用的是键鼠（出招表显示键鼠的键）
void SetUsingKeyboard(bool kbm);                     // 用键盘开始操控的：出招表先显示键鼠的键
bool Health(float& cur, float& max);                 // 操控的怪的血量（渲染线程读）
void SetPanelAvailable(bool ok);                     // 画不出面板时，Share 改成在聊天框列出招表

// ---- 联机 ----
// 本机玩家的操作：主循环每帧调（在操控时）。读手柄键鼠放进本机的操作队列，并给出这一帧的状态和
// 新按下的键（发给队友：这只怪的 AI 在队友那边跑时由那边驱动）。没在操控返回 false
bool PumpLocal(link::Frame& f, std::vector<link::Press>& fresh);
// 队友操控的怪：主循环按名单调（名单里没有的拿掉，交还 AI）。每只一个控制器，
// 这只怪的 AI 在本机跑时，由队友传来的操作、按队友的设置驱动
struct Remote {
    std::uint64_t peer = 0;
    std::uintptr_t mon = 0;
    int kind = -1;
    std::shared_ptr<Feed> feed;
    std::shared_ptr<const Config> cfg;
};
void SetRemote(const std::vector<Remote>& list);
// 本机替队友驱动的几只现在的状态（按种类），发回给操控的人（出招表用）
void DriveStatus(link::Drive out[link::kMaxKinds]);
// 本机玩家操控的怪由队友那边驱动时，那边报回来的状态
void SetRemoteDrive(const link::Drive& d);
bool DrivenHere();                                   // 本机玩家操控的怪，AI 在本机跑
bool DrivenRemotely();                               // 本机玩家操控的怪，队友那边在驱动
// 每只怪的 AI 更新钩子里调（不管有没有在操控）：记下这只怪的 AI 在本机跑
void NoteThink(std::uintptr_t mon);
bool AiHere(std::uintptr_t mon);                     // 这只怪的 AI 在本机跑（20 秒内更新过；受击时 AI 会停一会儿）
// 驱动那台报来的某种怪的朝向（ageMs = 这份状态收到多久了）
void SetSteer(int kind, const link::Drive& d, unsigned ageMs);
// 自动瞄准：本机玩家按 R3 / 鼠标中键开关（默认开）；队友操控的怪照它状态包里报的
bool AimOn();
bool ToggleAim();                                    // 返回开关之后的状态
void SetPeerAim(std::uint64_t peer, bool on);
// 主循环每帧调：被操控、但 AI 不在本机跑的怪（副本）跟上驱动那台的朝向；位置跳变记日志
void ReplicaTick();

// cThinkEm::update 钩子里调（AI 之前），每只怪都调：被操控的怪替玩家做这一帧的决定，返回 true，
// skipAi = 这一帧不跑游戏的 AI（AI 放行关着时）；别的大型怪物把 AI 目标改成被操控的怪（设置里开着时），返回 false
bool OnThink(std::uintptr_t mon, bool& skipAi);
// LaunchAction 钩子里调：ours = 插件自己发起的
// fromAi = AI 发起的（AI 放行开着时，只放行设置里的那些）。返回 true = 拦下不执行
// 可能在别的线程里调，不拿操控状态锁：只做拦不拦的判断，其余记下来交给下一次 OnThink
bool OnLaunch(std::uintptr_t mon, std::uint32_t id, bool ours, bool fromAi);
// 自制任务开场定身：黑龙 / 煌黑龙和别的大型怪物同场（原版没有这种组合）时，没人操控之前怪物原地待机，
// 有人开始操控就放开，这一趟任务不再定身。UpdateHold 主循环每次扫完怪物表调；HoldTick 在 cThinkEm::update 钩子里调
//（没有怪在被操控时）；HoldBlocks 在 LaunchAction 钩子里调，返回 true = 拦下 AI 选的招
void UpdateHold(const std::vector<mons::Mon>& list);
void HoldTick(std::uintptr_t mon);
bool HoldBlocks(std::uintptr_t mon, std::uint32_t id, bool ours, bool fromAi);
// 领地争夺：没被操控的怪 AI 发的动作，在互斗模式里、对方是被操控的怪（不会配合），或者刚从互斗卡死里拉出来时拦下。
// LaunchAction 钩子里调，返回 true = 拦下
bool FightBlocks(std::uintptr_t mon, std::uint32_t id, bool ours, bool fromAi);
// 听者（耳朵）的位置：头部附近
bool EarPosition(float out[3]);
// 操控的怪的位置（小地图中心用）
bool Position(float out[3]);
// 镜头算完跟随点之后调：操控中返回 true，out = 新的跟随点
bool CameraFollow(std::uintptr_t cam, float out[3]);

extern thread_local bool t_ourCall;

} // namespace control
