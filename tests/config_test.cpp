// 配置：PS 写法、Xbox 写法都认；出招表显示名；默认配置读回来键位齐全
#include "../src/config.h"
#include "../src/keys.h"
#include "../src/pad.h"

#include <windows.h>
#include <xinput.h>
#include <algorithm>
#include <cmath>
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
    CHECK(c.mon[kKindFatalis].camMargin == 600, "镜头距离 600");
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
    for (int t = kL2; t <= kHigh; ++t)
        for (const auto& b : c.keys[t]) forced += b.enrage;
    CHECK(forced == 0, "黑龙没有键强行进怒（进怒交给 AI）");
    const MonCfg& fm = c.mon[kKindFatalis];
    CHECK(fm.aiFilter && fm.aiAllow.size() == 4 && fm.aiAllow[0].first == 4 && fm.aiAllow[0].second == 6 &&
              fm.aiAllow[1].first == 74 && fm.aiAllow[1].second == 74 && fm.aiAllow[2].first == 157 &&
              fm.aiAllow[2].second == 197 && fm.aiAllow[3].first == 217 && fm.aiAllow[3].second == 305,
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
    for (int t = kL2; t <= kHigh; ++t)
        for (const auto& b : c.keys[t]) allKeys &= !b.keys.empty() && b.combo != 0;
    CHECK(allKeys, "黑龙每个招式手柄、键鼠都有键");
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
    {
        bool texts = true;
        for (const MonCfg& mc : c.mon) texts &= !mc.partyText.empty();
        CHECK(c.invincible && !c.partyMessage && texts, "默认无敌开、全队消息关，四只怪各有一条内容（黑龙：%s）",
              c.mon[kKindFatalis].partyText.c_str());
    }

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
    m.mon[kKindFatalis].partyText = "\xE6\x88\x91\xE6\x98\xAF\xE9\xBB\x91\xE9\xBE\x99 hello";   // 我是黑龙
    m.mon[kKindRajang].partyText = "\xE9\x87\x91\xE7\x8B\xAE\xE5\xAD\x90";                     // 金狮子
    m.mon[kKindVelkhana].partyText.clear();                                                   // 冰呪龙不发
    m.invincible = false;
    m.mon[kKindFatalis].camHeight = 1234;
    m.panelKey = 0;
    SetAiAllowed(m.mon[kKindFatalis], {75, 81}, true);
    SetAiAllowed(m.mon[kKindFatalis], {74}, false);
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
    CHECK(r.partyMessage && !r.invincible && r.mon[kKindFatalis].camHeight == 1234 && r.panelKey == 0,
          "全队消息开关、无敌、镜头、面板键都写回了");
    CHECK(r.mon[kKindFatalis].partyText == m.mon[kKindFatalis].partyText && r.mon[kKindRajang].partyText == m.mon[kKindRajang].partyText &&
              r.mon[kKindAlatreon].partyText == c.mon[kKindAlatreon].partyText && r.mon[kKindVelkhana].partyText.empty(),
          "全队消息每只怪各写各的，空的也写回空的");
    {
        // 老格式：[General] 里只有一条，四只怪都用它；新写法的怪物段里有自己的就用自己的
        Config o;
        std::string e;
        ParseConfig("[General]\r\nPartyText = \xE5\xB7\xB2\xE5\xA4\xBA\xE8\x88\x8D\xE9\xBB\x91\xE9\xBE\x99\r\n"   // 已夺舍黑龙
                    "[Rajang]\r\nPartyText = \xE9\x87\x91\xE7\x8B\xAE\xE5\xAD\x90\r\n", o, e);
        const std::string old = "\xE5\xB7\xB2\xE5\xA4\xBA\xE8\x88\x8D\xE9\xBB\x91\xE9\xBE\x99";
        CHECK(o.mon[kKindFatalis].partyText == old && o.mon[kKindAlatreon].partyText == old && o.mon[kKindVelkhana].partyText == old &&
                  o.mon[kKindRajang].partyText == "\xE9\x87\x91\xE7\x8B\xAE\xE5\xAD\x90",
              "老设置文件的全队消息四只怪都用，怪物段里写了的用自己的");
        const std::string t = ConfigText(o);
        const std::size_t g = t.find("[General]"), f = t.find("[Fatalis]");
        CHECK(g != std::string::npos && f != std::string::npos && t.substr(g, f - g).find("\nPartyText") == std::string::npos,
              "写回去 [General] 里不再有 PartyText");
    }
    // 血量、怪物血条
    CHECK(c.fatalisHp == 100 && c.rajangHp == 100 && c.monsterHpBar, "默认血量 100%%、怪物血条开");
    {
        Config h = c;
        h.fatalisHp = 150;
        h.rajangHp = 40;
        h.monsterHpBar = false;
        Config hr;
        std::string e;
        ParseConfig(ConfigText(h), hr, e);
        CHECK(hr.fatalisHp == 150 && hr.rajangHp == 40 && !hr.monsterHpBar, "血量、怪物血条写回了");
        Config cl;
        ParseConfig("[General]\r\nFatalisHp = 0\r\nRajangHp = 99999\r\n", cl, e);
        CHECK(cl.fatalisHp == 10 && cl.rajangHp == 1000, "血量超出范围按 10%% ~ 1000%% 截断（%.0f / %.0f）", cl.fatalisHp, cl.rajangHp);
        Config old;
        ParseConfig("[General]\r\nAutoAim = 1\r\n", old, e);
        CHECK(old.fatalisHp == 100, "老设置文件没有这几行：用默认值");
        // 受击硬直
        CHECK(c.rajangFlinch == 30 && c.fatalisFlinch == 100 && c.alatreonFlinch == 100 && c.velkhanaFlinch == 100,
              "默认受击硬直：金狮子 30%%，别的 100%%");
        CHECK(old.rajangFlinch == 30 && old.velkhanaFlinch == 100, "老设置文件没有受击硬直：用默认值");
        Config fl = c;
        fl.rajangFlinch = 45;
        fl.velkhanaFlinch = 0;
        fl.alatreonFlinch = 150;
        Config flr;
        ParseConfig(ConfigText(fl), flr, e);
        CHECK(flr.rajangFlinch == 45 && flr.velkhanaFlinch == 0 && flr.alatreonFlinch == 150 && flr.fatalisFlinch == 100,
              "受击硬直写回了");
        Config flc;
        ParseConfig("[General]\r\nRajangFlinch = -5\r\nFatalisFlinch = 999\r\n", flc, e);
        CHECK(flc.rajangFlinch == 0 && flc.fatalisFlinch == 200, "受击硬直按 0%% ~ 200%% 截断（%.0f / %.0f）", flc.rajangFlinch,
              flc.fatalisFlinch);
    }
    std::string allow;
    const MonCfg& rf = r.mon[kKindFatalis];
    for (const auto& a : rf.aiAllow) allow += std::to_string(a.first) + "-" + std::to_string(a.second) + " ";
    CHECK(rf.aiAllow.size() == 5 && AiAllowed(rf, 75) && AiAllowed(rf, 81) && !AiAllowed(rf, 74) && AiAllowed(rf, 6) &&
              AiAllowed(rf, 157) && AiAllowed(rf, 305),
          "AI 放行合并成区间：%s", allow.c_str());
    CHECK(ConfigText(r) == ConfigText(m), "再写一遍还是一样");
    bool modes = false;
    for (const auto& b : r.keys[kHigh]) modes |= b.mode == kL2;
    CHECK(modes, "切换键写出去能读回");

    // ---- 老配置升级：补上新招式，别的设置原样 ----
    {
        Config old = c;
        old.version = 1;
        old.mon[kKindFatalis].camHeight = 243;
        old.mon[kKindFatalis].partyText = "\xE5\xB7\xB2\xE5\xA4\xBA\xE8\x88\x8D\xE9\xBB\x91\xE9\xBE\x99";   // 已夺舍黑龙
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
        CHECK(u.mon[kKindFatalis].camHeight == 243 && u.mon[kKindFatalis].partyText == old.mon[kKindFatalis].partyText && u.version == kConfigVersion, "别的设置没动");
        CHECK(!UpgradeConfig(u), "升级过的不再升级");
        Config u2;
        ParseConfig(ConfigText(u), u2, e);
        CHECK(u2.version == kConfigVersion && u2.keys[kHigh].size() == 9, "升级后存盘再读回一致");
    }

    // ---- 金狮子 ----
    {
        const MonCfg& rm = c.mon[kKindRajang];
        CHECK(c.control == kKindFatalis && c.keys[kRajangMoves].size() == 24, "默认操控黑龙；金狮子 %zu 招", c.keys[kRajangMoves].size());
        CHECK(rm.runAction == 10 && rm.camHeight == 300 && rm.aiAllow.size() == 3 && rm.aiAllow[0].first == 103 &&
                  rm.aiAllow[1].first == 142 && rm.aiAllow[1].second == 221 && rm.aiAllow[2].first == 347 && AiAllowed(rm, 205) &&
                  AiAllowed(rm, 104) && !AiAllowed(rm, 9),
              "金狮子：跑 10、镜头高 300、放行 103-104、142-221 和 347");
        int grab = 0, jump = 0, roar = 0, air = 0;
        for (const auto& b : c.keys[kRajangMoves]) {
            grab += b.chain && b.seq == std::vector<int>({97, 111, 113});
            jump += !b.seq.empty() && b.seq[0] == 20;
            roar += !b.seq.empty() && b.seq[0] == 41;
            air += !b.seq.empty() && (b.seq[0] == 316 || b.seq[0] == 309 || b.seq[0] == 307);
        }
        CHECK(grab == 1 && jump == 0 && roar == 0 && air == 3, "金狮子：抓取是连招 97+111+113，跳、咆哮不绑，空中三招都在");
        int charge = 0;
        for (const auto& b : c.keys[kRajangMoves]) charge += b.enrage && b.seq == std::vector<int>({96});
        CHECK(charge == 1, "金狮子蓄力 96 带进怒");
        CHECK(KindOf(101) == kKindFatalis && KindOf(91) == kKindRajang && KindOf(92) == kKindRajang && KindOf(37) == -1,
              "怪物种类：101 黑龙，91 / 92 金狮子");
        Config x = c;
        x.control = kKindRajang;
        x.mon[kKindRajang].camMargin = 333;
        x.mon[kKindRajang].runAction = 6;
        Config xr;
        std::string e;
        ParseConfig(ConfigText(x), xr, e);
        CHECK(xr.control == kKindRajang && xr.mon[kKindRajang].camMargin == 333 && xr.mon[kKindRajang].runAction == 6 &&
                  xr.mon[kKindFatalis].camMargin == 600,
              "操控金狮子、金狮子的镜头和跑写回了，黑龙的不受影响");
        // 第 2 版的文件：黑龙的设置写在 [General] 里，没有金狮子
        Config v2;
        ParseConfig("[General]\r\nVersion = 2\r\nCameraHeight = 777\r\nAiAllow = 4-6\r\n[L2]\r\nCross / Mouse1 = 34 ; \xE5\xB0\x8F\xE6\x8B\x8D\r\n", v2, e);
        CHECK(v2.mon[kKindFatalis].camHeight == 777 && v2.mon[kKindFatalis].aiAllow.size() == 1 &&
                  v2.mon[kKindRajang].camHeight == 300 && v2.keys[kRajangMoves].empty(),
              "第 2 版：[General] 里的镜头、放行算黑龙的，金狮子用默认");
        CHECK(UpgradeConfig(v2) && v2.keys[kRajangMoves].size() == 24 && v2.mon[kKindFatalis].camHeight == 777,
              "升级补上金狮子的招式，黑龙的设置不动");
        Config k1, k2;
        ParseConfig("[General]\r\nControl = \xE9\x87\x91\xE7\x8B\xAE\xE5\xAD\x90\r\n", k1, e);
        ParseConfig("[General]\r\nControl = 92\r\n", k2, e);
        CHECK(k1.control == kKindRajang && k2.control == kKindRajang, "Control 写「金狮子」或 92 都认");
    }

    // ---- 连招写法 ----
    {
        Config x;
        std::string e;
        ParseConfig("[RajangMoves]\r\nL1+Cross / Shift+Mouse1 = 97+111+113 ; 抓取\r\nR1 / F = 206,207 ; 连咬\r\n", x, e);
        const Binding* g = nullptr;
        const Binding* s = nullptr;
        for (const auto& b : x.keys[kRajangMoves]) (b.label == "抓取" ? g : s) = &b;
        CHECK(g && g->chain && g->seq == std::vector<int>({97, 111, 113}) && s && !s->chain && s->seq.size() == 2, "+ 是连招，逗号不是");
        const std::string t = ConfigText(x);
        CHECK(t.find("= 97+111+113") != std::string::npos && t.find("= 206,207") != std::string::npos, "写回时 + 和逗号各自保留");
    }

    // ---- 第 3 版升级到第 4 版：金狮子的抓取改连招、去掉跳和咆哮，放行抓空，补上煌黑龙 ----
    {
        std::string e;
        Config v3;
        ParseConfig("[General]\r\nVersion = 3\r\n"
                    "[Rajang]\r\nAiAllow = 142-221,347\r\n"
                    "[RajangMoves]\r\n"
                    "Cross / Mouse1 = 78 ; 三连拳\r\n"
                    "L2 / Q = 20 ; 跳\r\n"
                    "Up / V = 41 ; 咆哮\r\n"
                    "L1+Cross / Shift+Mouse1 = 97 ; 抓取\r\n",
                    v3, e);
        CHECK(v3.version == 3 && v3.keys[kAlatreonMoves].empty(), "第 3 版读进来没有煌黑龙的招式");
        CHECK(UpgradeConfig(v3), "升级");
        int grab = 0, jump = 0, roar = 0;
        for (const auto& b : v3.keys[kRajangMoves]) {
            grab += b.label == "抓取" && b.chain && b.seq == std::vector<int>({97, 111, 113});
            jump += !b.seq.empty() && b.seq[0] == 20;
            roar += !b.seq.empty() && b.seq[0] == 41;
        }
        CHECK(grab == 1 && jump == 0 && roar == 1, "抓取改连招，没改过的跳去掉，改过键的咆哮留着");
        CHECK(AiAllowed(v3.mon[kKindRajang], 103) && AiAllowed(v3.mon[kKindRajang], 347), "放行加上抓空");
        CHECK(v3.keys[kAlatreonMoves].size() == 24 && v3.keys[kAlatreonFly].size() == 24, "补上煌黑龙地面 %zu 招、飞行 %zu 招",
              v3.keys[kAlatreonMoves].size(), v3.keys[kAlatreonFly].size());
        Config custom;
        ParseConfig("[General]\r\nVersion = 3\r\n[Rajang]\r\nAiAllow = 142-204\r\n", custom, e);
        UpgradeConfig(custom);
        CHECK(!AiAllowed(custom.mon[kKindRajang], 103) && !AiAllowed(custom.mon[kKindRajang], 205), "改过的放行不动");
    }

    // ---- 第 4 版升级到第 5 版：煌黑龙空中招式补全 ----
    {
        Config v4 = c;
        v4.version = 4;
        auto& fly = v4.keys[kAlatreonFly];
        fly.erase(std::remove_if(fly.begin(), fly.end(), [](const Binding& b) { return !b.seq.empty() && (b.seq[0] == 25 || b.seq[0] == 144); }),
                  fly.end());
        v4.keys[kAlatreonFly][0].keySpec = "Shift+V";   // 改过的键不动
        RefreshBindings(v4);
        const std::size_t before = v4.keys[kAlatreonFly].size();
        CHECK(UpgradeConfig(v4) && before == 22 && v4.keys[kAlatreonFly].size() == 24 && v4.version == kConfigVersion,
              "第 4 版补上急速下降、对地火焰吐息（%zu → %zu）", before, v4.keys[kAlatreonFly].size());
        int custom = 0;
        for (const auto& b : v4.keys[kAlatreonFly]) custom += b.keySpec == "Shift+V";
        CHECK(custom == 1, "改过的键位留着");
    }

    // ---- 第 5 版升级到第 6 版：招式名改用俗称 ----
    {
        std::string e;
        Config v5;
        ParseConfig("[General]\r\nVersion = 5\r\n"
                    "[RajangMoves]\r\nCross / Mouse1 = 52 ; 气功炮\r\nR1 / F = 61 ; 我的乱打\r\n"
                    "[AlatreonMoves]\r\nCircle / E = 112 ; 头扫\r\nL1+L3 / Shift+2 = 170+171+173 ; 追踪雷·竖\r\n"
                    "[AlatreonFly]\r\nLeft / Z = 28 ; 后撤\r\nCross / Mouse1 = 138 ; 火吐息\r\n",
                    v5, e);
        CHECK(UpgradeConfig(v5) && v5.version == kConfigVersion, "第 5 版升级");
        auto find = [](const std::vector<Binding>& list, const char* label) -> const Binding* {
            for (const Binding& b : list)
                if (b.label == label) return &b;
            return nullptr;
        };
        const Binding* beam = find(v5.keys[kRajangMoves], "激光");
        const Binding* sweep = find(v5.keys[kAlatreonMoves], "甩头");   // 头扫 → 魔神双连击（第 6 版）→ 甩头（第 11 版）
        const Binding* back = find(v5.keys[kAlatreonFly], "空中后退");
        CHECK(beam && beam->combo == ParseCombo("Cross") && sweep && sweep->combo == ParseCombo("Circle") && back &&
                  back->combo == ParseCombo("Left"),
              "旧名换成俗称，键位不变");
        CHECK(find(v5.keys[kRajangMoves], "我的乱打") && !find(v5.keys[kRajangMoves], "气功炮") && !find(v5.keys[kAlatreonMoves], "头扫") &&
                  !find(v5.keys[kAlatreonFly], "火吐息"),
              "改过的名字留着，旧名都换掉了");
        CHECK(v5.keys[kRajangMoves].size() == c.keys[kRajangMoves].size() + 1 &&
                  v5.keys[kAlatreonMoves].size() == c.keys[kAlatreonMoves].size() &&
                  v5.keys[kAlatreonFly].size() == c.keys[kAlatreonFly].size(),
              "换名之后补招式不重复（金狮子 %zu、煌黑龙地面 %zu、飞行 %zu）", v5.keys[kRajangMoves].size(),
              v5.keys[kAlatreonMoves].size(), v5.keys[kAlatreonFly].size());
        Config v5b;
        ParseConfig("[General]\r\nVersion = 5\r\n[RajangMoves]\r\nL1+Left / Shift+Z = 86 ; 左勾拳\r\n", v5b, e);
        UpgradeConfig(v5b);
        CHECK(find(v5b.keys[kRajangMoves], "回手掏（左）") && !find(v5b.keys[kRajangMoves], "左勾拳"),
              "第 5 版的左勾拳经第 6 版换成回手掏（左），第 8 版不再换回网友的叫法");
    }

    // ---- 第 7 版升级到第 8 版：金狮子招式名用回第 6 版的（第 7 版换成过网友版的叫法），抓墙横扫激光带上「空气墙也是墙」 ----
    {
        std::string e;
        Config v7;
        ParseConfig("[General]\r\nVersion = 7\r\n"
                    "[RajangMoves]\r\nR1 / F = 326 ; 四连拳\r\nL1+Cross / Shift+Mouse1 = 97+111+113 ; 捕食\r\n"
                    "Down / C = 96 进怒 ; 激昂化\r\nCircle / E = 70 ; 我的旋转\r\nL1+L3 / Shift+V = 343 ; 扶墙激光·左\r\n",
                    v7, e);
        CHECK(UpgradeConfig(v7) && v7.version == kConfigVersion, "第 7 版升级");
        auto count = [&](const char* label) {
            int n = 0;
            for (const Binding& b : v7.keys[kRajangMoves]) n += b.label == label;
            return n;
        };
        CHECK(count("红手三连砸") == 1 && count("抓取") == 1 && count("红手") == 1 && count("抓墙横扫激光（左，空气墙也是墙）") == 1,
              "网友版的叫法换回我们的，不重复");
        CHECK(count("四连拳") == 0 && count("捕食") == 0 && count("激昂化") == 0 && count("扶墙激光·左") == 0, "第 7 版的名字都换掉了");
        CHECK(count("我的旋转") == 1 && count("360旋转") == 1, "改过的名字留着，默认的补上");
        bool keyKept = false, enrage = false;
        for (const Binding& b : v7.keys[kRajangMoves]) {
            keyKept = keyKept || (b.label == "抓墙横扫激光（左，空气墙也是墙）" && b.keySpec == "Shift+V");
            enrage = enrage || (b.label == "红手" && b.enrage);
        }
        CHECK(keyKept && enrage, "键位、进怒不变");
        CHECK(v7.keys[kRajangMoves].size() == c.keys[kRajangMoves].size() + 1, "补招式不重复（%zu）", v7.keys[kRajangMoves].size());

        Config v6;
        ParseConfig("[General]\r\nVersion = 6\r\n[RajangMoves]\r\nL1+R3 / Shift+3 = 344 ; 抓墙横扫激光（右）\r\n", v6, e);
        UpgradeConfig(v6);
        int wall = 0;
        for (const Binding& b : v6.keys[kRajangMoves]) wall += b.label == "抓墙横扫激光（右，空气墙也是墙）";
        CHECK(wall == 1 && v6.keys[kRajangMoves].size() == c.keys[kRajangMoves].size(), "第 6 版的抓墙横扫激光带上「空气墙也是墙」");

        Config fk;
        ParseConfig("[General]\r\nMonsterType = 92\r\n[L2]\r\nL1+L3 / Shift+2 = 343 ; 扶墙激光左（空气墙也是墙）\r\n"
                    "Down / C = 96 进怒 ; 激昂化\r\n",
                    fk, e);
        UpgradeConfig(fk);
        CHECK(fk.keys[kRajangMoves].size() == 2 && fk.keys[kRajangMoves][0].label == "抓墙横扫激光（左，空气墙也是墙）" &&
                  fk.keys[kRajangMoves][1].label == "红手",
              "网友金狮子版的 ini：名字换成我们的，招式表照它的不补");
    }

    // ---- 预输入窗口 ----
    {
        CHECK(c.mon[kKindFatalis].preInput >= kPreInputOff && c.mon[kKindRajang].preInput >= kPreInputOff &&
                  c.mon[kKindAlatreon].preInput >= kPreInputOff,
              "默认预输入窗口不限");
        std::string e;
        Config w = c;
        w.mon[kKindRajang].preInput = 0.4f;
        Config r;
        ParseConfig(ConfigText(w), r, e);
        CHECK(std::fabs(r.mon[kKindRajang].preInput - 0.4f) < 1e-4f && r.mon[kKindFatalis].preInput >= kPreInputOff, "预输入窗口写回了");
        Config cl;
        ParseConfig("[Rajang]\r\nPreInput = 0\r\n[Fatalis]\r\nPreInput = 9\r\n", cl, e);
        CHECK(cl.mon[kKindRajang].preInput == kPreInputMin && cl.mon[kKindFatalis].preInput == kPreInputOff,
              "预输入窗口按 0.1 ~ 2 秒截断（%.2f / %.2f）", cl.mon[kKindRajang].preInput, cl.mon[kKindFatalis].preInput);
    }

    // ---- 取消后摇 ----
    {
        CHECK(c.mon[kKindRajang].cancelPercent == 55 && c.mon[kKindFatalis].cancelPercent == 100 &&
                  c.mon[kKindAlatreon].cancelPercent == 100,
              "默认取消后摇：金狮子 55%%，黑龙、煌黑龙 100%%");
        std::string e;
        Config w = c;
        w.mon[kKindRajang].cancelPercent = 70;
        w.mon[kKindFatalis].cancelPercent = 80;
        Config r;
        ParseConfig(ConfigText(w), r, e);
        CHECK(r.mon[kKindRajang].cancelPercent == 70 && r.mon[kKindFatalis].cancelPercent == 80, "取消后摇写回了");
        Config cl;
        ParseConfig("[Rajang]\r\nCancelPercent = 5\r\n[Fatalis]\r\nCancelPercent = 300\r\n", cl, e);
        CHECK(cl.mon[kKindRajang].cancelPercent == 30 && cl.mon[kKindFatalis].cancelPercent == 100,
              "取消后摇按 30%% ~ 100%% 截断（%.0f / %.0f）", cl.mon[kKindRajang].cancelPercent, cl.mon[kKindFatalis].cancelPercent);
        Config fk;
        ParseConfig("[General]\r\nMonsterType = 92\r\nCancelPercent = 60\r\n", fk, e);
        CHECK(fk.mon[kKindRajang].cancelPercent == 60 && fk.mon[kKindFatalis].cancelPercent == 100,
              "网友金狮子版 [General] 里的取消后摇算金狮子的");
    }

    // ---- 煌黑龙 ----
    {
        const MonCfg& am = c.mon[kKindAlatreon];
        CHECK(KindOf(87) == kKindAlatreon && std::string(KindName(kKindAlatreon)) == "煌黑龙" && FirstTable(kKindAlatreon) == kAlatreonMoves &&
                  TableCount(kKindAlatreon) == 2 && KindOfTable(kAlatreonFly) == kKindAlatreon && KindOfTable(kRajangMoves) == kKindRajang,
              "煌黑龙：编号 87，招式表地面、飞行两张");
        CHECK(am.camHeight == 400 && am.camMargin == 1100 && am.camPitch == 40 && am.camFollow && am.flyMove == 21 && am.turnSpeed == 120 &&
                  AiAllowed(am, 53) && AiAllowed(am, 135) && AiAllowed(am, 182) && !AiAllowed(am, 112),
              "煌黑龙：镜头、空中平移 21、放行 53-107、133-136、181-182");
        CHECK(c.mon[kKindFatalis].camPitch == 100 && c.mon[kKindRajang].camPitch == 100, "黑龙、金狮子的俯仰跟随还是 100");
        int homing = 0;
        for (const auto& b : c.keys[kAlatreonMoves]) homing += b.chain && b.seq.size() == 3 && b.seq[0] == 170;
        CHECK(homing == 2, "跟踪雷两招都是连招");
        Config x = c;
        x.control = kKindAlatreon;
        x.alatreonHp = 250;
        x.judgmentDamage = 35;
        x.fanFireDamage = 60;
        x.novaClimb = true;
        x.mon[kKindAlatreon].camPitch = 55;
        x.mon[kKindAlatreon].camFollow = false;
        Config xr;
        std::string e;
        ParseConfig(ConfigText(x), xr, e);
        CHECK(xr.control == kKindAlatreon && xr.alatreonHp == 250 && xr.mon[kKindAlatreon].camPitch == 55 && !xr.mon[kKindAlatreon].camFollow,
              "操控煌黑龙、血量、俯仰跟随、镜头跟随写回了");
        CHECK(c.judgmentDamage == 20 && xr.judgmentDamage == 35, "审判伤害默认 20%%，改了写回");
        CHECK(c.fanFireDamage == 100 && xr.fanFireDamage == 60, "扇形火伤害默认 100%%，改了写回");
        CHECK(!c.novaClimb && xr.novaClimb, "越飞越高默认关，打开了写回");
        Config k;
        ParseConfig("[General]\r\nControl = 煌黑龙\r\n", k, e);
        CHECK(k.control == kKindAlatreon, "Control 写「煌黑龙」认得");
    }

    // ---- 冰呪龙 ----
    {
        const MonCfg& vm = c.mon[kKindVelkhana];
        CHECK(KindOf(79) == kKindVelkhana && std::string(KindName(kKindVelkhana)) == "冰呪龙" && FirstTable(kKindVelkhana) == kVelkhanaMoves &&
                  TableCount(kKindVelkhana) == 2 && KindOfTable(kVelkhanaMoves) == kKindVelkhana && KindOfTable(kVelkhanaFly) == kKindVelkhana &&
                  KindOfTable(kAlatreonFly) == kKindAlatreon,
              "冰呪龙：编号 79，招式表地面、飞行两张");
        CHECK(vm.flyMove == 20 && vm.runAction == 0 && vm.cancelPercent == 100 && vm.preInput >= kPreInputOff && AiAllowed(vm, 133) &&
                  AiAllowed(vm, 137) && AiAllowed(vm, 141) && AiAllowed(vm, 202) && AiAllowed(vm, 209) && !AiAllowed(vm, 203) &&
                  !AiAllowed(vm, 206) && !AiAllowed(vm, 283) && !AiAllowed(vm, 68),
              "冰呪龙：滑翔移动 20，放行 133-137、141-202、207-209（濒死逃跑、大招不放行）");
        CHECK(c.keys[kVelkhanaMoves].size() == 24 && c.keys[kVelkhanaFly].size() == 14, "冰呪龙默认地面 %zu 招、飞行 %zu 招",
              c.keys[kVelkhanaMoves].size(), c.keys[kVelkhanaFly].size());
        int chains = 0;
        bool takeOff = false, land = false;
        for (const auto& b : c.keys[kVelkhanaMoves]) {
            chains += b.chain && b.seq.size() == 2 && b.seq[0] >= 69 && b.seq[0] <= 92;
            takeOff = takeOff || (b.seq == std::vector<int>{13} && b.label == "起飞");
        }
        for (const auto& b : c.keys[kVelkhanaFly]) land = land || (b.seq == std::vector<int>{17} && b.label == "降落");
        CHECK(chains == 3 && takeOff && land, "冰呪龙：三个接续招是连招，地面有起飞、空中有降落");
        Config x = c;
        x.control = kKindVelkhana;
        x.velkhanaHp = 180;
        x.mon[kKindVelkhana].camMargin = 1234;
        x.mon[kKindVelkhana].flyMove = 0;
        Config xr;
        std::string e;
        ParseConfig(ConfigText(x), xr, e);
        CHECK(xr.control == kKindVelkhana && xr.velkhanaHp == 180 && xr.mon[kKindVelkhana].camMargin == 1234 && xr.mon[kKindVelkhana].flyMove == 0 &&
                  xr.mon[kKindAlatreon].camMargin == 1100,
              "操控冰呪龙、血量、镜头、飞行移动写回了，不串到煌黑龙");
        CHECK(xr.keys[kVelkhanaMoves].size() == 24 && xr.keys[kVelkhanaFly].size() == 14, "冰呪龙两张招式表写回读回不丢");
        Config k;
        ParseConfig("[General]\r\nControl = 冰呪龙\r\n", k, e);
        Config k2;
        ParseConfig("[General]\r\nControl = 冰咒龙\r\n", k2, e);
        CHECK(k.control == kKindVelkhana && k2.control == kKindVelkhana, "Control 写「冰呪龙」「冰咒龙」都认得");
        // 第 8 版的设置文件：升级补上冰呪龙的两张表，别的不动
        Config v8;
        ParseConfig("[General]\r\nVersion = 8\r\nControl = 煌黑龙\r\nAlatreonHp = 300\r\n"
                    "[AlatreonMoves]\r\nCross / Mouse1 = 112 ; 魔神双连击\r\n",
                    v8, e);
        CHECK(v8.keys[kVelkhanaMoves].empty() && v8.keys[kVelkhanaFly].empty(), "第 8 版读进来没有冰呪龙的招式");
        CHECK(UpgradeConfig(v8) && v8.version == kConfigVersion && v8.keys[kVelkhanaMoves].size() == 24 && v8.keys[kVelkhanaFly].size() == 14 &&
                  v8.control == kKindAlatreon && v8.alatreonHp == 300 && v8.velkhanaHp == 100,
              "第 8 版升级：补上冰呪龙地面 %zu 招、飞行 %zu 招，原设置不动", v8.keys[kVelkhanaMoves].size(), v8.keys[kVelkhanaFly].size());
    }

    // ---- 煌黑龙招式按 mhwi-ai 分地面 / 飞行（第 10 版）----
    {
        auto find = [](const std::vector<Binding>& list, const char* label) -> const Binding* {
            for (const Binding& b : list)
                if (b.label == label) return &b;
            return nullptr;
        };
        auto has = [](const std::vector<Binding>& list, int id) {
            for (const Binding& b : list)
                for (int x : b.seq)
                    if (x == id) return true;
            return false;
        };
        const auto& g = c.keys[kAlatreonMoves];
        const auto& f = c.keys[kAlatreonFly];
        CHECK(g.size() == 24 && f.size() == 24, "煌黑龙默认地面 %zu 招、飞行 %zu 招", g.size(), f.size());
        bool groundOk = true, flyOk = true;
        for (int id : {115, 130, 145, 147, 153, 163, 175}) groundOk = groundOk && !has(g, id);
        for (int id : {139, 140}) flyOk = flyOk && !has(f, id);
        CHECK(groundOk && flyOk, "空中招不在地面表，地面招不在飞行表");
        const Binding* sweep = find(g, "横扫火焰");
        const Binding* side = find(f, "空中侧步（左）");
        CHECK(sweep && sweep->seq == std::vector<int>{146} && side && side->seq == std::vector<int>{38} && !find(f, "空中侧移（左）"),
              "横扫火焰（爆炎灭碎阵）用 146，38 叫空中侧步（左）");

        // 第 9 版的默认表：放反的拿掉、补到对的表里，改过的不动
        std::string e;
        Config v9;
        ParseConfig("[General]\r\nVersion = 9\r\n"
                    "[AlatreonMoves]\r\n"
                    "Cross / Mouse1 = 112 ; 魔神双连击\r\nR1 / F = 129 ; 拜年\r\nCircle / E = 115 ; 空中扫尾\r\n"
                    "Square / Mouse2 = 137 ; 火球吐息\r\nTriangle / R = 154 ; 冻牙炮\r\nR2 / Space = 117 ; 龙车\r\n"
                    "Up / 1 = 108 ; 转炎活性\r\nLeft / Z = 109 ; 转冰活性\r\nRight / X = 110 ; 魔龙炼化\r\nDown / C = 133 ; 龙魂释放\r\n"
                    "L2 / Q = 14 ; 起飞\r\nL1+Cross / Shift+Mouse1 = 130 ; 胧月刹空击\r\nL1+Circle / Shift+E = 145 ; 三连火球\r\n"
                    "L1+Square / Shift+Mouse2 = 147 ; 爆炎灭碎阵\r\nL1+Triangle / Shift+R = 152 ; 地爆三星\r\n"
                    "L1+R1 / Shift+F = 153 ; 绝对熔点领域\r\nL1+R2 / Shift+Space = 164 ; 寒岭天冰\r\nL1+Up / Shift+1 = 160 ; 三向冰锥\r\n"
                    "L1+Down / Shift+C = 163 ; 我的冰机枪\r\nL1+Left / Shift+Z = 167 ; 五排雷\r\nL1+Right / Shift+X = 165 ; 周身落雷\r\n"
                    "L1+L3 / Shift+2 = 170+171+173 ; 跟踪雷·纵\r\nL3+Cross / Shift+4 = 170+172+174 ; 跟踪雷·横\r\n"
                    "L1+R3 / Shift+3 = 175 ; 照星·崩流\r\n"
                    "[AlatreonFly]\r\n"
                    "L1+L2 / Shift+Q = 18 ; 降落\r\nCross / Mouse1 = 138 ; 火球吐息\r\nCircle / E = 155 ; 冻牙炮\r\n"
                    "Square / Mouse2 = 134 ; 龙魂释放\r\nR1 / F = 125 ; 煌尘疾风\r\nTriangle / R = 130 ; 胧月刹空击\r\n"
                    "L1+Cross / Shift+Mouse1 = 149 ; 阳炎加农\r\nL1+Circle / Shift+E = 161 ; 冰牙连弹击\r\nL1+L3 / Shift+2 = 111 ; 魔龙炼化\r\n"
                    "L3+Cross / Shift+4 = 139 ; 后跳火球吐息\r\nL3+Circle / Shift+5 = 140 ; 后跳火球起飞\r\n"
                    "L3+Square / Shift+6 = 127 ; 空中龙车降落\r\nL3+Triangle / Shift+7 = 24 ; 急速上升\r\n"
                    "L1+Square / Shift+Mouse2 = 144 ; 对地火焰吐息\r\nL1+R1 / Shift+F = 143 ; 对地火焰吐息（落地）\r\n"
                    "L1+Triangle / Shift+R = 157 ; 对地冻结吐息\r\nL1+R2 / Shift+Space = 156 ; 对地冻结吐息（落地）\r\n"
                    "Down / C = 25 ; 急速下降\r\nUp / 1 = 28 ; 空中后退\r\nLeft / Z = 38 ; 空中侧移（左）\r\nRight / X = 39 ; 空中侧移（右）\r\n",
                    v9, e);
        CHECK(v9.keys[kAlatreonMoves].size() == 24 && v9.keys[kAlatreonFly].size() == 21, "第 9 版读进来地面 24 招、飞行 21 招");
        CHECK(UpgradeConfig(v9) && v9.version == kConfigVersion, "第 9 版升级");
        const auto& ug = v9.keys[kAlatreonMoves];
        const auto& uf = v9.keys[kAlatreonFly];
        const Binding* mine = find(ug, "我的冰机枪");
        CHECK(mine && mine->seq == std::vector<int>{163} && has(uf, 163), "改过名字的那条留在地面表，飞行表照样补上冰锥机关炮");
        // 第 9 版的名字到这里已经换成第 11 版的惯用名（胧月刹空击 → 空中叩击 等），两种都查
        bool moved = !find(ug, "空中扫尾") && !find(ug, "胧月刹空击") && !find(ug, "空中叩击") && !find(ug, "三连火球") &&
                     !find(ug, "绝对熔点领域") && !find(ug, "对地圆形火焰") && !find(ug, "照星·崩流") && !find(ug, "空中直线水流") &&
                     !find(uf, "后跳火球吐息") && !find(uf, "后跳火球起飞");
        CHECK(moved, "放反的招从原来的表里拿掉了");
        // 除了改过名字的那条，两张表和新的默认表一模一样（键位、编号、名字）。
        // 我的冰机枪留在 L1+↓ / Shift+C，新表里这个键是对地冻结吐息（绝对零度领域）：它补进来但不设键
        auto same = [&](const std::vector<Binding>& got, const std::vector<Binding>& want, const char* skip, const char* noKey) {
            std::size_t n = 0;
            for (const Binding& b : got) {
                if (b.label == skip) continue;
                ++n;
                const Binding* d = find(want, b.label.c_str());
                if (!d || d->seq != b.seq || d->chain != b.chain) return false;
                if (b.label == noKey ? (b.combo || !b.keys.empty()) : (d->combo != b.combo || d->keys != b.keys)) return false;
            }
            return n == want.size();
        };
        CHECK(same(ug, g, "我的冰机枪", "对地冻结吐息") && same(uf, f, "", ""), "升级后地面 %zu 招、飞行 %zu 招，和新的默认表一致",
              ug.size(), uf.size());
        const Binding* tail = find(uf, "空中扫尾");
        const Binding* blast = find(uf, "对地圆形火焰");
        const Binding* back = find(ug, "后跳火球起飞");
        const Binding* up = find(ug, "起飞");
        const Binding* down = find(uf, "降落");
        CHECK(tail && tail->combo == ParseCombo("Circle") && blast && blast->combo == ParseCombo("L1+L2") && back &&
                  back->combo == ParseCombo("L1+Up") && up && up->combo == ParseCombo("L2") && down && down->combo == ParseCombo("L2"),
              "挪过去的招用新表里的键位，L2 地面起飞、空中降落");
        auto orderOf = [](const std::vector<Binding>& list) {
            std::vector<const Binding*> o;
            for (const Binding& b : list) o.push_back(&b);
            std::stable_sort(o.begin(), o.end(), [](const Binding* a, const Binding* b) { return a->order < b->order; });
            std::vector<std::string> names;
            for (const Binding* b : o) names.push_back(b->label);
            return names;
        };
        std::vector<std::string> wantG = orderOf(g), gotG = orderOf(ug);
        wantG.push_back("我的冰机枪");
        CHECK(gotG == wantG && orderOf(uf) == orderOf(f), "升级后按默认表的顺序排，自己的排在最后");
        CHECK(!UpgradeConfig(v9), "升级过的不再升级");

        // 第 10 版（2.0 第一版）：煌黑龙换成惯用名；改过键位的照样换，自己起的名字不动，不补出重复的
        Config v10;
        ParseConfig("[General]\r\nVersion = 10\r\n"
                    "[AlatreonMoves]\r\n"
                    "Cross / Mouse1 = 113 ; 闪裂绝掌击\r\nL1+Square / Shift+Mouse2 = 152 ; 地爆三星\r\n"
                    "L3+Cross / Shift+4 = 154 ; 冻牙炮\r\nRight / X = 110 ; 我的魔龙炼化\r\n"
                    "[AlatreonFly]\r\n"
                    "R1 / F = 130 ; 胧月刹空击\r\nL1+L2 / Shift+Q = 153 ; 绝对熔点领域\r\nTriangle / R = 155 ; 冻牙炮\r\n",
                    v10, e);
        CHECK(UpgradeConfig(v10) && v10.version == kConfigVersion, "第 10 版升级");
        const auto& tg = v10.keys[kAlatreonMoves];
        const auto& tf = v10.keys[kAlatreonFly];
        auto nOf = [](const std::vector<Binding>& list, const char* label) {
            int n = 0;
            for (const Binding& b : list) n += b.label == label;
            return n;
        };
        const Binding* ice = find(tg, "直线冰锥");
        CHECK(nOf(tg, "耳刮子") == 1 && nOf(tg, "大火球三连爆") == 1 && nOf(tg, "直线冰锥") == 1 && ice &&
                  ice->combo == ParseCombo("L3+Cross") && !find(tg, "闪裂绝掌击") && !find(tg, "地爆三星") && !find(tg, "冻牙炮"),
              "地面：旧名换成惯用名，改过键位的照样换、键位不动，没补出重复的");
        CHECK(find(tg, "我的魔龙炼化") && nOf(tg, "转龙活性") == 1, "自己起的名字不动，转龙活性照样补上");
        CHECK(nOf(tf, "空中叩击") == 1 && nOf(tf, "对地圆形火焰") == 1 && nOf(tf, "直线冰锥") == 1 && !find(tf, "胧月刹空击") &&
                  !find(tf, "绝对熔点领域") && !find(tf, "冻牙炮"),
              "飞行：旧名换成惯用名");
        CHECK(tg.size() == g.size() + 1 && tf.size() == f.size(), "升级后地面 %zu 招（多一条自己的）、飞行 %zu 招", tg.size(),
              tf.size());

        // 键位照黑龙的逻辑：不用 L3+面键，L2 地面起飞、空中降落
        int l3 = 0;
        for (int s : {kRajangMoves, kAlatreonMoves, kAlatreonFly, kVelkhanaMoves, kVelkhanaFly})
            for (const Binding& b : c.keys[s])
                l3 += (b.combo & ParseCombo("L3")) && !(b.combo & ParseCombo("L1"));
        auto at = [&](int s, const char* pad) -> int {
            for (const Binding& b : c.keys[s])
                if (b.combo == ParseCombo(pad)) return b.seq.empty() ? -1 : b.seq[0];
            return -1;
        };
        CHECK(l3 == 0 && at(kAlatreonMoves, "L2") == 14 && at(kAlatreonFly, "L2") == 18 && at(kVelkhanaMoves, "L2") == 13 &&
                  at(kVelkhanaFly, "L2") == 17 && at(kL2, "L2") == 17 && at(kFly, "L2") == 19,
              "没有 L3+面键；L2 地面起飞、空中降落（同黑龙）");
        CHECK(at(kAlatreonMoves, "Square") == 137 && at(kAlatreonMoves, "L1+Square") == 152 && at(kAlatreonMoves, "R2") == 117 &&
                  at(kVelkhanaMoves, "Square") == 92 && at(kRajangMoves, "Up") == 96 && at(kRajangMoves, "L1+Up") == 97,
              "□ 单发、L1+□ 多发，R2 冲撞，十字键上 进怒（同黑龙的单火球、三火球、龙车、怒吼）");

        // 第 9 版的金狮子：没改过的换成新键位，改过的留着
        Config r9;
        ParseConfig("[General]\r\nVersion = 9\r\n[RajangMoves]\r\n"
                    "L1+Cross / Shift+Mouse1 = 97+111+113 ; 抓取\r\nDown / C = 96 进怒 ; 红手\r\nR2 = 9 ; 奔跑\r\n"
                    "L3+Cross / G = 316 ; 超解\r\n",
                    r9, e);
        CHECK(UpgradeConfig(r9), "第 9 版金狮子升级");
        const Binding* grab = find(r9.keys[kRajangMoves], "抓取");
        const Binding* red = find(r9.keys[kRajangMoves], "红手");
        int ult = 0;
        for (const Binding& b : r9.keys[kRajangMoves]) ult += b.label == "超解";
        const Binding* mineUlt = find(r9.keys[kRajangMoves], "超解");
        CHECK(grab && grab->combo == ParseCombo("L1+Up") && grab->chain && red && red->combo == ParseCombo("Up") && red->enrage &&
                  !find(r9.keys[kRajangMoves], "奔跑") && ult == 1 && mineUlt && mineUlt->keySpec == "G" &&
                  r9.keys[kRajangMoves].size() == c.keys[kRajangMoves].size(),
              "没改过的抓取、红手换到新键位，奔跑去掉，改过键的超解留着（%zu 招）", r9.keys[kRajangMoves].size());

        // 改过键的招正好占着新表里别的招的键：补进来的那招这边不设，不让一个键两招
        Config k9;
        ParseConfig("[General]\r\nVersion = 9\r\n[RajangMoves]\r\nUp / 1 = 52 ; 激光\r\nDown / C = 96 进怒 ; 红手\r\n", k9, e);
        CHECK(UpgradeConfig(k9), "第 9 版金狮子升级（键位冲突）");
        int onUp = 0, onOne = 0;
        for (const Binding& b : k9.keys[kRajangMoves]) {
            onUp += b.combo == ParseCombo("Up");
            onOne += b.keys == keys::Parse("1");
        }
        const Binding* laser = find(k9.keys[kRajangMoves], "激光");
        const Binding* red9 = find(k9.keys[kRajangMoves], "红手");
        CHECK(onUp == 1 && onOne == 1 && laser && laser->combo == ParseCombo("Up") && red9 && red9->combo == 0 && red9->keys.empty(),
              "激光留在 ↑ / 1，红手补进来但不设键（↑ %d 条、1 %d 条）", onUp, onOne);
    }

    // ---- 网友改版的设置文件（[General] 里写 MonsterType）----
    {
        std::string e;
        Config f;
        ParseConfig("[General]\r\nVersion = 2\r\nMonsterType = 87\r\nCameraHeight = 444\r\nAiAllow = 53-107\r\n"
                    "[L2]\r\nCross / Mouse1 = 112 ; 头扫（地面）\r\nL2 / Q = 14 ; 起飞\r\n"
                    "[L4]\r\n"
                    "[Fly]\r\nL1+L2 / Shift+Q = 18 ; 落地\r\n",
                    f, e);
        CHECK(f.fork == kKindAlatreon && f.control == kKindAlatreon && f.mon[kKindAlatreon].camHeight == 444 &&
                  f.mon[kKindFatalis].camHeight == 900 && f.mon[kKindAlatreon].aiAllow.size() == 1,
              "煌黑龙版：[General] 里的镜头、放行算煌黑龙的");
        CHECK(f.keys[kAlatreonMoves].size() == 2 && f.keys[kAlatreonFly].size() == 1 && f.keys[kL2].empty() && f.keys[kFly].empty(),
              "煌黑龙版：[L2] / [Fly] 读成煌黑龙的地面、飞行招式");
        UpgradeConfig(f);
        CHECK(f.keys[kAlatreonMoves].size() == 2 && f.keys[kL2].size() == 25 && f.keys[kRajangMoves].size() == 24,
              "升级不往它的招式表里补，黑龙、金狮子补齐");
        Config r;
        ParseConfig("[General]\r\nMonsterType = 92\r\n[L2]\r\nL1+Cross / Shift+Mouse1 = 97+111+113 ; 抓取（连招）\r\n", r, e);
        CHECK(r.control == kKindRajang && r.keys[kRajangMoves].size() == 1 && r.keys[kRajangMoves][0].chain && r.keys[kL2].empty(),
              "金狮子版：[L2] 读成金狮子的招式");
        Config w;
        ParseConfig(ConfigText(f), w, e);
        CHECK(w.fork < 0 && w.keys[kAlatreonMoves].size() == 2 && w.control == kKindAlatreon, "存盘后是本插件的格式");
    }

    DeleteFileW(path.c_str());

    std::printf("\n%s（%d 项失败）\n", g_fail ? "有失败" : "全部通过", g_fail);
    return g_fail ? 1 : 0;
}
