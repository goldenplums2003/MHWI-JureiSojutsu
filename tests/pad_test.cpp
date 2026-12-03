// 手柄过滤器的测试：组合键里的视图键（Share）、菜单键不能漏给游戏（漏了就会开地图 / 菜单），
// 单按要照常给（补发），组合里别的键照常立刻给
#include "../src/pad.h"

#include <windows.h>
#include <xinput.h>
#include <cstdio>
#include <cstring>

static int g_fail = 0;
#define CHECK(c, ...) do { if (c) { std::printf("  ok   "); } else { std::printf("  FAIL "); ++g_fail; } std::printf(__VA_ARGS__); std::printf("\n"); } while (0)

// 游戏读一次手柄：按着 buttons，返回游戏看到的按键
static WORD Poll(WORD buttons, DWORD pad = 0)
{
    XINPUT_STATE s{};
    s.Gamepad.wButtons = buttons;
    pad::TestFilter(pad, &s);
    return s.Gamepad.wButtons;
}

int main()
{
    std::printf("==> pad_test\n");
    const WORD kShare = XINPUT_GAMEPAD_BACK, kR3 = XINPUT_GAMEPAD_RIGHT_THUMB, kL3 = XINPUT_GAMEPAD_LEFT_THUMB;
    pad::SetPanelCombo(kShare | kR3);   // 默认设置：Share+R3 开面板
    pad::SetToggleCombo(kL3 | kR3);     // L3+R3 开始 / 停止操控

    // 先按 Share 再按 R3：Share 一直不给游戏，R3 照常给
    CHECK(Poll(kShare) == 0, "先按 Share：扣住");
    CHECK(Poll(kShare | kR3) == kR3, "再按 R3 凑齐组合：Share 不给，R3 照常给");
    CHECK(Poll(kShare | kR3) == kR3, "按住组合：Share 一直不给");
    CHECK(Poll(kR3) == kR3, "先松 Share");
    CHECK(Poll(0) == 0, "全部松开：没有补发");
    CHECK(Poll(0) == 0, "之后也没有");

    // 先按 R3 再按 Share
    CHECK(Poll(kR3) == kR3, "先按 R3：照常给");
    CHECK(Poll(kR3 | kShare) == kR3, "再按 Share 凑齐组合：Share 不给");
    CHECK(Poll(0) == 0, "松开：没有补发");

    // 单点 Share（开地图）：松开后补发几次
    CHECK(Poll(kShare) == 0, "单点 Share：按下时先扣住");
    WORD seen = 0;
    int pulses = 0;
    for (int k = 0; k < 6; ++k) {
        const WORD b = Poll(0);
        seen |= b;
        pulses += (b & kShare) ? 1 : 0;
    }
    CHECK(seen == kShare && pulses == 4, "松开后补发 Share %d 次", pulses);

    // 按住 Share 不放：0.1 秒后照常给
    CHECK(Poll(kShare) == 0, "按住 Share：先扣住");
    ::Sleep(130);
    CHECK(Poll(kShare) == kShare, "超过 0.1 秒还没凑齐组合：照常给");
    CHECK(Poll(kShare) == kShare, "之后一直给");
    CHECK(Poll(0) == 0, "松开：没有补发");

    // 别的键不受影响
    CHECK(Poll(XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_Y) == (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_Y), "普通按键照常给");
    CHECK(Poll(kL3 | kR3) == (kL3 | kR3), "不含 Share / 菜单键的组合照常给");
    Poll(0);

    // 面板开着时全挡；开面板前没补发完的点按作废
    CHECK(Poll(kShare) == 0, "单点 Share 按下");
    CHECK(Poll(0) == kShare, "松开：开始补发");
    pad::SetBlock(true);
    CHECK(Poll(kShare | XINPUT_GAMEPAD_A) == 0, "面板开着：全挡");
    pad::SetBlock(false);
    CHECK(Poll(0) == 0, "关面板后：没补发完的点按不再冒出来");
    CHECK(Poll(0) == 0, "之后也没有");

    // 组合里没有 Share / 菜单键：什么都不扣
    pad::SetPanelCombo(kL3 | XINPUT_GAMEPAD_LEFT_SHOULDER);
    CHECK(Poll(kShare) == kShare, "组合里没有 Share 时：Share 照常立刻给");
    Poll(0);

    std::printf(g_fail ? "%d 项失败\n" : "全部通过（0 项失败）\n", g_fail);
    return g_fail ? 1 : 0;
}
