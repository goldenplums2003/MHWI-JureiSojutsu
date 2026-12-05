// 配置：PS 写法、Xbox 写法都认；出招表显示名；默认配置读回来键位齐全
#include "../src/config.h"
#include "../src/keys.h"
#include "../src/pad.h"

#include <windows.h>
#include <xinput.h>
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

static int g_fail = 0;
#define CHECK(c, ...) do { if (c) { std::printf("  ok   "); } else { std::printf("  FAIL "); ++g_fail; } std::printf(__VA_ARGS__); std::printf("\n"); } while (0)

int main()
{
    SetConsoleOutputCP(CP_UTF8);
    CHECK(ParseCombo("L1+Cross") == (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_A), "L1+Cross = LB+A");
    CHECK(ParseCombo("LB+A") == ParseCombo("L1+Cross"), "Xbox 写法也认");
    CHECK(ParseCombo("R2") == pad::kRT && ParseCombo("L2") == pad::kLT, "L2 / R2 是扳机");
    CHECK(ParseCombo("\xE2\x96\xA1") == XINPUT_GAMEPAD_X && ParseCombo("\xE2\x96\xB3") == XINPUT_GAMEPAD_Y, "□ △ 符号也认");
    CHECK(ParseCombo("L3+R3") == (XINPUT_GAMEPAD_LEFT_THUMB | XINPUT_GAMEPAD_RIGHT_THUMB), "L3+R3");
    CHECK(ParseCombo("Foo") == 0, "认不出的返回 0");
    CHECK(ComboText("L1+Cross", true) == "L1+\xC3\x97", "显示：L1+×（%s）", ComboText("L1+Cross", true).c_str());
    CHECK(ComboText("LB+A", true) == "L1+\xC3\x97", "Xbox 写法按 PS 显示");
    CHECK(ComboText("L1+Cross", false) == "LB+A", "按 Xbox 显示：%s", ComboText("L1+Cross", false).c_str());
    CHECK(ComboText("Down", true) == "\xE2\x86\x93", "十字键显示箭头");

    // 默认配置：写出来再读回
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    std::wstring path = std::wstring(tmp) + L"fc_config_test.ini";
    DeleteFileW(path.c_str());
    Config c;
    std::string err;
    CHECK(LoadConfig(path, c, err) && err.empty(), "默认配置写出并读回（%s）", err.c_str());
    CHECK(c.psButtons, "默认用 PS 键名");
    CHECK(c.toggle == (XINPUT_GAMEPAD_LEFT_THUMB | XINPUT_GAMEPAD_RIGHT_THUMB), "开关是 L3+R3");
    CHECK(c.keys[kL2].size() == 25 && c.keys[kL4].size() == 23 && c.keys[kFly].size() == 8 && c.keys[kHigh].size() == 9,
          "键位数：两足 %zu、四足 %zu、飞行 %zu、高台 %zu", c.keys[kL2].size(), c.keys[kL4].size(), c.keys[kFly].size(),
          c.keys[kHigh].size());
    CHECK(c.version == kConfigVersion, "默认配置是最新格式（%d）", c.version);
    CHECK(c.camMargin == 600, "镜头距离 600");
    bool labels = true, noCounter = true;
    for (const auto& k : c.keys)
        for (const auto& b : k) {
            labels &= !b.label.empty();
            noCounter &= b.seq.empty() || b.seq[0] != 74;
        }
    CHECK(labels, "每个键都有招式名");
    CHECK(noCounter, "被动下压不在键位里（由 AI 放行）");
    // 阶段：同一个键 P1 和 P2P3 各一条
    int r2p1 = 0, r2p23 = 0;
    for (const auto& b : c.keys[kL2])
        if (b.combo == pad::kRT) {
            if (b.phases == 1 && b.seq[0] == 37) ++r2p1;
            if (b.phases == 6 && b.seq[0] == 49) ++r2p23;
        }
    CHECK(r2p1 == 1 && r2p23 == 1, "两足 R2：P1 是 37，P2P3 是 49");
    // 怒：四足 L1+R1 怒前蓄力火（P1 130 / P2P3 129），怒后蓄力火飞天（P1 124 / P2P3 119）
    int calmP1 = 0, calmP23 = 0, rageP1 = 0, rageP23 = 0;
    for (const auto& b : c.keys[kL4])
        if (b.combo == (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER)) {
            if (b.rage == 0 && b.seq[0] == 130 && b.phases == 1) ++calmP1;
            if (b.rage == 0 && b.seq[0] == 129 && b.phases == 6) ++calmP23;
            if (b.rage == 1 && b.seq[0] == 124 && b.phases == 1) ++rageP1;
            if (b.rage == 1 && b.seq[0] == 119 && b.phases == 6) ++rageP23;
        }
    CHECK(calmP1 == 1 && calmP23 == 1 && rageP1 == 1 && rageP23 == 1,
          "四足 L1+R1：怒前 P1 130 / P2P3 129，怒后 P1 124 / P2P3 119");
    // 每个阶段、怒前怒后，同一个键最多只有一条能用（不会两招抢一个键）
    bool unique = true;
    for (const auto& k : c.keys)
        for (int ph = 0; ph < 3; ++ph)
            for (int rg = 0; rg < 2; ++rg)
                for (std::size_t i = 0; i < k.size(); ++i)
                    for (std::size_t j = i + 1; j < k.size(); ++j) {
                        auto ok = [&](const Binding& b) { return (b.phases >> ph & 1) && (b.rage < 0 || b.rage == rg); };
                        if (k[i].combo == k[j].combo && ok(k[i]) && ok(k[j])) unique = false;
                    }
    CHECK(unique, "任何阶段、怒前怒后，同一个键只对应一招");
    int forced = 0;
    for (const auto& k : c.keys)
        for (const auto& b : k) forced += b.enrage;
    CHECK(forced == 0, "没有键强行进怒（进怒交给 AI）");
    CHECK(c.aiFilter && c.aiAllow.size() == 4 && c.aiAllow[0].first == 4 && c.aiAllow[0].second == 6 &&
              c.aiAllow[1].first == 74 && c.aiAllow[1].second == 74 && c.aiAllow[2].first == 157 &&
              c.aiAllow[2].second == 197 && c.aiAllow[3].first == 217 && c.aiAllow[3].second == 305,
          "AI 放行 4-6（进怒吼叫）、74（被动下压）、157-197（转阶段、劫火）和 217-305（硬直、倒地、骑乘）");
    int spit = 0;
    for (const auto& b : c.keys[kL2])
        if (!b.seq.empty() && b.seq[0] == 81 && b.phases == 4) ++spit;
    CHECK(spit == 1, "两足吐痰 81 只在 P3");
    int jump = 0, catchP3 = 0, toHigh = 0, back = 0, highP23 = 0, bite = 0;
    for (const auto& b : c.keys[kL2]) {
        if (!b.seq.empty() && b.seq[0] == 107 && b.phases == 7) ++jump;
        if (!b.seq.empty() && b.seq[0] == 208 && b.phases == 4) ++catchP3;
        if (b.mode == kHigh && b.seq.empty() && b.combo == (XINPUT_GAMEPAD_LEFT_SHOULDER | pad::kLT)) ++toHigh;
    }
    for (const auto& b : c.keys[kHigh]) {
        if (b.mode == kL2) ++back;
        if (!b.seq.empty() && b.seq[0] >= 201 && b.seq[0] <= 203 && b.phases == 6) ++highP23;
        if (b.seq == std::vector<int>({204, 205}) && b.phases == 1) ++bite;
    }
    CHECK(jump == 1, "后仰跳投 107，所有阶段");
    CHECK(catchP3 == 1, "捕食 208 只在 P3");
    CHECK(toHigh == 1 && back == 1, "两足 L1+L2 切到高台，高台里有切回来的键");
    CHECK(highP23 == 3 && bite == 1, "高台：P2P3 用击龙枪墙那三招，P1 大咬是 204,205");
    // ---- 键鼠 ----
    CHECK(keys::Parse("Shift+Mouse1") == std::vector<int>({VK_SHIFT, VK_LBUTTON}), "Shift+Mouse1");
    CHECK(keys::Text(keys::Parse("Mouse1+Shift")) == "Shift+\xE5\xB7\xA6\xE9\x94\xAE", "显示：Shift+左键（%s）", keys::Text(keys::Parse("Mouse1+Shift")).c_str());
    CHECK(keys::Spec(keys::Parse("\xE5\x8F\xB3\xE9\x94\xAE+ctrl")) == "Ctrl+Mouse2", "中文写法也认，写回 Ctrl+Mouse2");
    CHECK(keys::Parse("Shift+Foo").empty(), "认不出的整组作废");
    CHECK(ComboSpec(XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_A, true) == "L1+Cross", "按钮位 → L1+Cross");
    CHECK(ComboSpec(XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_A, false) == "LB+A", "按钮位 → LB+A");
    CHECK(ComboSpec(XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_RIGHT_THUMB, true) == "Share+R3", "Share+R3");
    CHECK(ComboSpec(XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_LEFT_SHOULDER, false) == "LB+Down", "LB+Down");
    bool allKeys = true;
    for (const auto& k : c.keys)
        for (const auto& b : k) allKeys &= !b.keys.empty() && b.combo != 0;
    CHECK(allKeys, "每个招式手柄、键鼠都有键");
    bool keyUnique = true;
    for (const auto& k : c.keys)
        for (int ph = 0; ph < 3; ++ph)
            for (int rg = 0; rg < 2; ++rg)
                for (std::size_t i = 0; i < k.size(); ++i)
                    for (std::size_t j = i + 1; j < k.size(); ++j) {
                        auto ok = [&](const Binding& b) { return (b.phases >> ph & 1) && (b.rage < 0 || b.rage == rg); };
                        if (k[i].keys == k[j].keys && ok(k[i]) && ok(k[j])) keyUnique = false;
                    }
    CHECK(keyUnique, "键鼠也是：任何时候同一组键只对应一招");
    bool noWasd = true;
    for (const auto& k : c.keys)
        for (const auto& b : k)
            for (int vk : b.keys) noWasd &= !keys::IsMove(vk) && vk != VK_TAB;
    CHECK(noWasd, "招式不占 WASD 和 Tab");
    CHECK(c.panel == (XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_RIGHT_THUMB) && c.panelKey == VK_F7 && c.toggleKey == VK_F6,
          "打开设置：Share+R3 / F7；开关：F6");
    CHECK(c.invincible && !c.partyMessage && !c.partyText.empty(), "默认无敌开、全队消息关（内容：%s）", c.partyText.c_str());

    // ---- 写回：默认配置原样写出来就是默认文件本身 ----
    {
        HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        std::string text;
        char buf[4096];
        DWORD n = 0;
        while (f != INVALID_HANDLE_VALUE && ReadFile(f, buf, sizeof(buf), &n, nullptr) && n) text.append(buf, n);
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        if (text.size() >= 3) text.erase(0, 3);
        CHECK(!text.empty() && ConfigText(c) == text, "默认配置写回去一字不差");
    }
    // 改几处，写出去再读回来
    Config m = c;
    for (auto& b : m.keys[kL2])
        if (b.label == "\xE5\xB0\x8F\xE6\x8B\x8D") { b.spec.clear(); b.keySpec = "Ctrl+Mouse3"; }   // 小拍
    for (auto& b : m.keys[kFly])
        if (b.label == "\xE8\x90\xBD\xE5\x9C\xB0") { b.spec.clear(); b.keySpec.clear(); }        // 落地：两边都清空
    RefreshBindings(m);
    m.partyMessage = true;
    m.partyText = "\xE6\x88\x91\xE6\x98\xAF\xE9\xBB\x91\xE9\xBE\x99 hello";
    m.invincible = false;
    m.camHeight = 1234;
    m.panelKey = 0;
    SetAiAllowed(m, {75, 81}, true);
    SetAiAllowed(m, {74}, false);
    Config r;
    std::string err2;
    CHECK(ParseConfig(ConfigText(m), r, err2) && err2.empty(), "改过的写出去能读回（%s）", err2.c_str());
    int small = 0, land = 0;
    for (const auto& b : r.keys[kL2])
        if (!b.seq.empty() && b.seq[0] == 34 && b.combo == 0 && b.keys == std::vector<int>({VK_CONTROL, VK_MBUTTON})) ++small;
    for (const auto& b : r.keys[kFly])
        if (b.seq[0] == 19 && b.combo == 0 && b.keys.empty()) ++land;
    CHECK(small == 1, "小拍：手柄清空、键鼠 Ctrl+中键");
    CHECK(land == 1 && r.keys[kFly].size() == 8, "两边都清空的招式也留着");
    CHECK(r.partyMessage && r.partyText == m.partyText && !r.invincible && r.camHeight == 1234 && r.panelKey == 0,
          "全队消息、无敌、镜头、面板键都写回了");
    // 血量、怪物血条、仇恨
    CHECK(c.fatalisHp == 100 && c.rajangHp == 100 && c.monsterHpBar && c.monsterAggro, "默认血量 100%%、怪物血条和仇恨开");
    {
        Config h = c;
        h.fatalisHp = 150;
        h.rajangHp = 40;
        h.monsterHpBar = false;
        h.monsterAggro = false;
        Config hr;
        std::string e;
        ParseConfig(ConfigText(h), hr, e);
        CHECK(hr.fatalisHp == 150 && hr.rajangHp == 40 && !hr.monsterHpBar && !hr.monsterAggro, "血量、怪物血条、仇恨写回了");
        Config cl;
        ParseConfig("[General]\r\nFatalisHp = 0\r\nRajangHp = 99999\r\n", cl, e);
        CHECK(cl.fatalisHp == 10 && cl.rajangHp == 1000, "血量超出范围按 10%% ~ 1000%% 截断（%.0f / %.0f）", cl.fatalisHp, cl.rajangHp);
        Config old;
        ParseConfig("[General]\r\nAutoAim = 1\r\n", old, e);
        CHECK(old.fatalisHp == 100 && old.monsterAggro, "老设置文件没有这几行：用默认值");
    }
    std::string allow;
    for (const auto& a : r.aiAllow) allow += std::to_string(a.first) + "-" + std::to_string(a.second) + " ";
    CHECK(r.aiAllow.size() == 5 && AiAllowed(r, 75) && AiAllowed(r, 81) && !AiAllowed(r, 74) && AiAllowed(r, 6) &&
              AiAllowed(r, 157) && AiAllowed(r, 305),
          "AI 放行合并成区间：%s", allow.c_str());
    CHECK(ConfigText(r) == ConfigText(m), "再写一遍还是一样");
    bool modes = false;
    for (const auto& b : r.keys[kHigh]) modes |= b.mode == kL2;
    CHECK(modes, "切换键写出去能读回");

    // ---- 老配置升级：补上新招式，别的设置原样 ----
    {
        Config old = c;
        old.version = 1;
        old.camHeight = 243;
        old.partyText = "\xE5\xB7\xB2\xE5\xA4\xBA\xE8\x88\x8D\xE9\xBB\x91\xE9\xBE\x99";   // 已夺舍黑龙
        old.keys[kHigh].clear();
        for (auto& list : old.keys)
            list.erase(std::remove_if(list.begin(), list.end(), [](const Binding& b) {
                           return b.mode >= 0 || (!b.seq.empty() && (b.seq[0] == 107 || b.seq[0] == 208));
                       }), list.end());
        std::string text = ConfigText(old);
        // 老文件里没有 Version 这一行
        const std::size_t v = text.find("Version = 1");
        if (v != std::string::npos) text.erase(v, text.find('\n', v) + 1 - v);
        Config u;
        std::string e;
        ParseConfig(text, u, e);
        CHECK(u.version == 1 && u.keys[kL2].size() == 22 && u.keys[kHigh].empty(), "老配置读进来是第 1 版、没有新招式");
        CHECK(UpgradeConfig(u), "升级");
        int j = 0, ct = 0, sw = 0;
        for (const auto& b : u.keys[kL2]) {
            j += !b.seq.empty() && b.seq[0] == 107;
            ct += !b.seq.empty() && b.seq[0] == 208 && b.phases == 4;
            sw += b.mode == kHigh;
        }
        CHECK(j == 1 && ct == 1 && sw == 1 && u.keys[kHigh].size() == 9 && u.keys[kL2].size() == 25,
              "补上了后仰跳投、捕食（P3）、高台切换和整张高台招式表");
        CHECK(u.camHeight == 243 && u.partyText == old.partyText && u.version == kConfigVersion, "别的设置没动");
        CHECK(!UpgradeConfig(u), "升级过的不再升级");
        Config u2;
        ParseConfig(ConfigText(u), u2, e);
        CHECK(u2.version == kConfigVersion && u2.keys[kHigh].size() == 9, "升级后存盘再读回一致");
    }

    DeleteFileW(path.c_str());

    std::printf("\n%s（%d 项失败）\n", g_fail ? "有失败" : "全部通过", g_fail);
    return g_fail ? 1 : 0;
}
