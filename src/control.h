#pragma once
// ============================================================================
//  control.h —— 操控黑龙：在它的 AI 更新里替 AI 做决定
// ============================================================================
#include <cstdint>
#include <memory>
#include <string>

#include "config.h"

namespace control {

void SetConfig(std::shared_ptr<const Config> c);

bool Start(std::uintptr_t mon, std::string& err);   // 主循环线程里调
void Stop();
std::uintptr_t Monster();                            // 正在操控的怪（0 = 没在操控）
bool Live();                                         // 在操控，且黑龙 1 秒内更新过（任务结束、过场时为 false）
// 主循环每帧调。受击反应（硬直、倒地、抓钩、陷阱、麻痹……）期间游戏不调 AI 更新，OnThink 不来，
// 心跳会断、手柄交还猎人：当前动作是受击反应、动画还在走，就由这里续上
void MainTick();
int CurrentAction(std::string& name);                // 正在操控的黑龙当前动作（没在操控返回 -1），日志用
void SetPaused(bool paused);                         // 菜单开着：不读手柄，黑龙待机

// 阶段：黑龙每次发起动作都调（不管在不在操控），看到转阶段动作就推进；换了一只黑龙就回到 P1
void NotePhase(int id);
void ResetPhase();

// 出招表面板
std::shared_ptr<const Config> CurrentConfig();
int Stance();                                        // 当前姿态（kL2 / kL4 / kFly）
int Phase();                                         // 当前阶段 1..3
bool Enraged();                                      // 发怒中
bool BindingUsable(const Binding& b);                // 这条键位现在能不能用（阶段、怒）
bool PanelVisible();                                 // Share / Tab 切换
bool UsingKeyboard();                                // 最近用的是键鼠（出招表显示键鼠的键）
void SetUsingKeyboard(bool kbm);                     // 用键盘开始操控的：出招表先显示键鼠的键
bool Health(float& cur, float& max);                 // 被操控的黑龙的血量（渲染线程读）
void SetPanelAvailable(bool ok);                     // 画不出面板时，Share 改成在聊天框列出招表

// cThinkEm::update 钩子里调（AI 之前），每只怪都调：被操控的怪替玩家做这一帧的决定，返回 true；
// 别的大型怪物把 AI 目标改成被操控的怪（设置里开着时），返回 false
bool OnThink(std::uintptr_t mon);
// LaunchAction 钩子里调：ours = 插件自己发起的
// fromAi = AI 发起的（AI 放行开着时，只放行转阶段 / 劫火）。返回 true = 拦下不执行
// 可能在别的线程里调，不拿操控状态锁：只做拦不拦的判断，其余记下来交给下一次 OnThink
bool OnLaunch(std::uintptr_t mon, std::uint32_t id, bool ours, bool fromAi);
// 听者（耳朵）的位置：黑龙头部附近
bool EarPosition(float out[3]);
// 被操控的黑龙的位置（小地图中心用）
bool Position(float out[3]);
// 镜头算完跟随点之后调：操控中返回 true，out = 新的跟随点
bool CameraFollow(std::uintptr_t cam, float out[3]);

extern thread_local bool t_ourCall;

} // namespace control
