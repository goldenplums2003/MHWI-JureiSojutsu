#pragma once
// ============================================================================
//  keys.h —— 键盘和鼠标按键：名字、组合的写法，操控时读按键
//
//  读的是我们自己 DLL 导入的 GetAsyncKeyState，不经过 kbmfilter（它只换游戏模块里的指针），
//  所以操控时游戏读不到的键，我们照样读得到。
// ============================================================================
#include <bitset>
#include <string>
#include <vector>

namespace keys {

int FromName(const std::string& name);              // Mouse1 / 左键 / Q / Shift / F6 → 虚拟键码；认不出返回 0
std::string Name(int vk);                           // 配置文件里的写法：Mouse1、Q、Shift、Space
std::string Label(int vk);                          // 显示：左键、Q、Shift、空格
std::vector<int> Parse(const std::string& spec);    // "Shift+Mouse1"；有认不出的返回空
std::string Spec(const std::vector<int>& vks);      // 写法，修饰键在前
std::string Text(const std::vector<int>& vks);      // 显示用：Shift+左键
bool IsModifier(int vk);
bool IsMove(int vk);                                // WASD：走路用
bool Foreground();                                  // 游戏窗口在前台

// 招式能绑的键（录键时扫这些）
const std::vector<int>& Bindable();
// 开关操控、打开面板能用的单键（F1~F12 这类，不和游戏、招式冲突）
bool IsHotkey(int vk);
std::vector<int> HeldNow(bool hotkeys);             // 现在按着的（hotkeys = 只扫功能键）

// 操控用：每次决定前调一次 Poll，记下按着的和新按下的
void Poll();
bool Held(int vk);
std::bitset<256> HeldAll();                         // 现在按着的全部（Poll 时记下的）
std::bitset<256> TakePressed();
bool AnyMoveKey();                                  // WASD 按着

} // namespace keys
