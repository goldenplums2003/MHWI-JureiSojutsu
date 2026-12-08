#include "keys.h"

#include <windows.h>
#include <algorithm>
#include <cctype>
#include <mutex>

namespace keys {
namespace {

struct KeyName {
    int vk;
    const char* name;    // 配置文件
    const char* label;   // 显示
};
const KeyName kNames[] = {
    {VK_LBUTTON, "Mouse1", "\xE5\xB7\xA6\xE9\x94\xAE"},          // 左键
    {VK_RBUTTON, "Mouse2", "\xE5\x8F\xB3\xE9\x94\xAE"},          // 右键
    {VK_MBUTTON, "Mouse3", "\xE4\xB8\xAD\xE9\x94\xAE"},          // 中键
    {VK_XBUTTON1, "Mouse4", "\xE4\xBE\xA7\xE9\x94\xAE" "1"},     // 侧键1
    {VK_XBUTTON2, "Mouse5", "\xE4\xBE\xA7\xE9\x94\xAE" "2"},     // 侧键2
    {VK_SHIFT, "Shift", "Shift"},
    {VK_CONTROL, "Ctrl", "Ctrl"},
    {VK_MENU, "Alt", "Alt"},
    {VK_SPACE, "Space", "\xE7\xA9\xBA\xE6\xA0\xBC"},             // 空格
    {VK_TAB, "Tab", "Tab"},
    {VK_INSERT, "Insert", "Insert"},
    {VK_DELETE, "Delete", "Delete"},
    {VK_HOME, "Home", "Home"},
    {VK_END, "End", "End"},
    {VK_PRIOR, "PageUp", "PageUp"},
    {VK_NEXT, "PageDown", "PageDown"},
    {VK_PAUSE, "Pause", "Pause"},
};
// 中文写法也认
const KeyName kAlias[] = {
    {VK_LBUTTON, "\xE5\xB7\xA6\xE9\x94\xAE", nullptr}, {VK_RBUTTON, "\xE5\x8F\xB3\xE9\x94\xAE", nullptr},
    {VK_MBUTTON, "\xE4\xB8\xAD\xE9\x94\xAE", nullptr}, {VK_XBUTTON1, "\xE4\xBE\xA7\xE9\x94\xAE" "1", nullptr},
    {VK_XBUTTON2, "\xE4\xBE\xA7\xE9\x94\xAE" "2", nullptr}, {VK_SPACE, "\xE7\xA9\xBA\xE6\xA0\xBC", nullptr},
    {VK_LBUTTON, "LMB", nullptr}, {VK_RBUTTON, "RMB", nullptr}, {VK_MBUTTON, "MMB", nullptr},
    {VK_CONTROL, "Control", nullptr}, {VK_INSERT, "Ins", nullptr}, {VK_DELETE, "Del", nullptr},
};

std::string Upper(std::string s)
{
    for (char& c : s) c = (char)std::toupper((unsigned char)c);
    return s;
}

std::string Trim(const std::string& s)
{
    const auto a = s.find_first_not_of(" \t");
    if (a == std::string::npos) return std::string();
    return s.substr(a, s.find_last_not_of(" \t") - a + 1);
}

std::mutex g_mx;
std::bitset<256> g_held, g_pressed;

} // namespace

int FromName(const std::string& raw)
{
    const std::string n = Trim(raw), u = Upper(n);
    for (const KeyName& k : kNames)
        if (u == Upper(k.name)) return k.vk;
    for (const KeyName& k : kAlias)
        if (u == Upper(k.name)) return k.vk;
    if (u.size() == 1 && ((u[0] >= 'A' && u[0] <= 'Z') || (u[0] >= '0' && u[0] <= '9'))) return u[0];
    if (u.size() >= 2 && u[0] == 'F' && std::isdigit((unsigned char)u[1])) {
        const int f = std::atoi(u.c_str() + 1);
        if (f >= 1 && f <= 12) return VK_F1 + f - 1;
    }
    return 0;
}

std::string Name(int vk)
{
    for (const KeyName& k : kNames)
        if (k.vk == vk) return k.name;
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, (char)vk);
    if (vk >= VK_F1 && vk <= VK_F12) return "F" + std::to_string(vk - VK_F1 + 1);
    return std::string();
}

std::string Label(int vk)
{
    for (const KeyName& k : kNames)
        if (k.vk == vk) return k.label;
    return Name(vk);
}

bool IsModifier(int vk) { return vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU; }
bool IsMove(int vk) { return vk == 'W' || vk == 'A' || vk == 'S' || vk == 'D'; }

std::vector<int> Parse(const std::string& spec)
{
    std::vector<int> out;
    std::size_t p = 0;
    while (p <= spec.size()) {
        std::size_t plus = spec.find('+', p);
        if (plus == std::string::npos) plus = spec.size();
        const std::string t = Trim(spec.substr(p, plus - p));
        p = plus + 1;
        if (t.empty()) continue;
        const int vk = FromName(t);
        if (!vk) return std::vector<int>();
        if (std::find(out.begin(), out.end(), vk) == out.end()) out.push_back(vk);
    }
    return out;
}

// 修饰键（Ctrl、Shift、Alt 的顺序）在前，其余按原顺序
static std::vector<int> Ordered(const std::vector<int>& vks)
{
    std::vector<int> o;
    for (int m : {VK_CONTROL, VK_SHIFT, VK_MENU})
        if (std::find(vks.begin(), vks.end(), m) != vks.end()) o.push_back(m);
    for (int vk : vks)
        if (!IsModifier(vk) && std::find(o.begin(), o.end(), vk) == o.end()) o.push_back(vk);
    return o;
}

std::string Spec(const std::vector<int>& vks)
{
    std::string s;
    for (int vk : Ordered(vks)) s += (s.empty() ? "" : "+") + Name(vk);
    return s;
}

std::string Text(const std::vector<int>& vks)
{
    std::string s;
    for (int vk : Ordered(vks)) s += (s.empty() ? "" : "+") + Label(vk);
    return s;
}

bool Foreground()
{
    DWORD pid = 0;
    ::GetWindowThreadProcessId(::GetForegroundWindow(), &pid);
    return pid == ::GetCurrentProcessId();
}

const std::vector<int>& Bindable()
{
    static const std::vector<int> v = [] {
        // Tab 留给出招表，WASD 留给走路
        std::vector<int> r = {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2, VK_SHIFT, VK_CONTROL, VK_MENU, VK_SPACE};
        for (int c = 'A'; c <= 'Z'; ++c)
            if (!IsMove(c)) r.push_back(c);
        for (int c = '0'; c <= '9'; ++c) r.push_back(c);
        return r;
    }();
    return v;
}

bool IsHotkey(int vk)
{
    return (vk >= VK_F1 && vk <= VK_F12) || vk == VK_INSERT || vk == VK_DELETE || vk == VK_HOME || vk == VK_END ||
           vk == VK_PRIOR || vk == VK_NEXT || vk == VK_PAUSE;
}

std::vector<int> HeldNow(bool hotkeys)
{
    std::vector<int> v;
    if (!Foreground()) return v;
    auto down = [](int vk) { return (::GetAsyncKeyState(vk) & 0x8000) != 0; };
    if (hotkeys) {
        for (int vk = VK_F1; vk <= VK_F12; ++vk)
            if (down(vk)) v.push_back(vk);
        for (int vk : {VK_INSERT, VK_DELETE, VK_HOME, VK_END, VK_PRIOR, VK_NEXT, VK_PAUSE, VK_BACK})
            if (down(vk)) v.push_back(vk);
        return v;
    }
    for (int vk : Bindable())
        if (down(vk)) v.push_back(vk);
    for (int vk : {VK_DELETE, VK_BACK})   // 录键时单按它们 = 清除
        if (down(vk)) v.push_back(vk);
    return v;
}

void Poll()
{
    std::bitset<256> now;
    if (Foreground()) {
        for (int vk : Bindable())
            if (::GetAsyncKeyState(vk) & 0x8000) now.set(vk);
        for (int vk : {(int)'W', (int)'A', (int)'S', (int)'D', VK_TAB})
            if (::GetAsyncKeyState(vk) & 0x8000) now.set(vk);
    }
    std::lock_guard<std::mutex> lk(g_mx);
    g_pressed |= now & ~g_held;
    g_held = now;
}

bool Held(int vk)
{
    std::lock_guard<std::mutex> lk(g_mx);
    return vk > 0 && vk < 256 && g_held.test(vk);
}

std::bitset<256> HeldAll()
{
    std::lock_guard<std::mutex> lk(g_mx);
    return g_held;
}

std::bitset<256> TakePressed()
{
    std::lock_guard<std::mutex> lk(g_mx);
    const std::bitset<256> p = g_pressed;
    g_pressed.reset();
    return p;
}

bool AnyMoveKey()
{
    std::lock_guard<std::mutex> lk(g_mx);
    return g_held.test('W') || g_held.test('A') || g_held.test('S') || g_held.test('D');
}

} // namespace keys
