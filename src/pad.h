#pragma once
// ============================================================================
//  pad.h —— 手柄：读玩家的操作给黑龙用；操控时只把右摇杆（转视角）和菜单键交给游戏
//
//  做法和 Better-IN-Q 一样：把游戏模块里指向 XInputGetState 的指针换成我们的函数，
//  并且按 InputHookFor 约定和别的插件串成一条链（谁先装都行）。
// ============================================================================
#include <cstdint>
#include <string>

namespace pad {

// 按钮位：XINPUT_GAMEPAD_* 原样，另加两个扳机
constexpr unsigned kLT = 1u << 16;
constexpr unsigned kRT = 1u << 17;

struct State {
    bool connected = false;
    unsigned held = 0;          // 当前按着的
    float lx = 0, ly = 0;       // 左摇杆，-1..1，已扣死区
};

bool Install(std::string& info);
bool Installed();

State Read();                   // 最新一次的原始状态（游戏读手柄时顺带记下的）
unsigned TakePressed();         // 上次取走以来新按下的按钮（取走后清零）

// 操控时：游戏只看得到右摇杆和菜单键。关掉后等全部松开才恢复，免得松键漏给猎人
void SetCapture(bool on);
// 游戏菜单开着：不拦，全部交给游戏（操控暂停）
void SetPassAll(bool on);
// 设置面板开着：游戏什么都读不到（关掉后等全部松开才恢复）
void SetBlock(bool on);
// 被操控的黑龙每次更新时调。超过 1 秒没调（任务结束、过场、单人暂停）就不拦，手柄交还游戏
void Beat();
bool Live();                    // 1 秒内调过 Beat
// 开关组合键：读手柄时就记下按下的那一刻，由主循环（主循环不走时由后台线程）取走
void SetToggleCombo(unsigned combo);
bool TakeToggle();
// 单按 R3（没和别的键一起按，0.5 秒内松开）：开关自动瞄准
bool TakeAim();
// 打开设置面板的组合键，同上
void SetPanelCombo(unsigned combo);
bool TakePanel();

void* ChainFor(void* api);      // 给 InputHookFor 用
void TestFilter(unsigned long pad, void* xinputState);   // 测试用：把一份手柄状态过一遍过滤器

} // namespace pad
