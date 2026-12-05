#include "config.h"
#include "keys.h"
#include "pad.h"

#include <windows.h>
#include <xinput.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace {

const char* const kDefault =
    "; 咒灵操术 设置（改完保存即生效，也可以在游戏里打开设置面板修改）\r\n"
    "\r\n"
    "[General]\r\n"
    "Version = 2           ; 设置文件的格式，别改\r\n"
    "ButtonStyle = PS      ; 出招表的按键名：PS 或 Xbox\r\n"
    "Toggle = L3+R3        ; 手柄：开始 / 停止操控\r\n"
    "ToggleKey = F6        ; 键盘：开始 / 停止操控\r\n"
    "Panel = Share+R3      ; 手柄：打开设置面板\r\n"
    "PanelKey = F7         ; 键盘：打开设置面板\r\n"
    "CameraHeight = 900    ; 镜头转动中心的高度\r\n"
    "CameraForward = 0     ; 转动中心前后位置（负数往尾巴挪）\r\n"
    "BodyFront = 2000      ; 镜头在头那一侧时的距离\r\n"
    "BodyBack = 2500       ; 镜头在尾巴那一侧时的距离\r\n"
    "BodyWidth = 1200      ; 镜头在两侧时的距离\r\n"
    "CameraMargin = 600    ; 镜头离身体多远\r\n"
    "CameraShoulder = 0    ; 镜头左右偏移（0 = 黑龙在画面正中）\r\n"
    "TurnSpeed = 180       ; 转身速度（度/秒）\r\n"
    "AutoAim = 1           ; 自动瞄准最近的猎人或怪物（0 = 朝摇杆或镜头方向）\r\n"
    "MonsterAggro = 1      ; 操控时其他大型怪物以黑龙为目标\r\n"
    "AimDistance = 3000    ; 招式瞄准距离\r\n"
    "LoopTime = 2.5        ; 龙车等持续动作的时长（秒）\r\n"
    "EarForward = 1500     ; 听声音的位置：黑龙前方多远\r\n"
    "EarHeight = 1000      ; 听声音的位置：离地多高\r\n"
    "SoundBoost = 200      ; 操控时声音放大（100 = 不放大）\r\n"
    "FlyMove = 12          ; 飞行时推摇杆用的移动动作（12 = 飞天调位，0 = 只原地转向）\r\n"
    "NearDistance = 1500   ; 小拍、大拍、大咬按目标远近自动选版本：比这近用近身版\r\n"
    "HpBar = 1             ; 左上角显示黑龙血条（盖住猎人血条）\r\n"
    "HpBarX = 100          ; 血条位置和长度（按 1080p 算）\r\n"
    "HpBarY = 22\r\n"
    "HpBarWidth = 500\r\n"
    "MonsterHpBar = 1      ; 右上角显示其他大型怪物的血条\r\n"
    "FatalisHp = 100       ; 黑龙血量（原本的百分之几，100 = 不改）\r\n"
    "RajangHp = 100        ; 金狮子血量（原本的百分之几，100 = 不改）\r\n"
    "RadarFollow = 1       ; 小地图以黑龙为中心\r\n"
    "Invincible = 1        ; 操控时猎人无敌\r\n"
    "HideHunter = 1        ; 操控时隐藏自己的猎人\r\n"
    "ShiftNovaDamage = 50  ; 转阶段劫火对其他怪物的伤害（百分比，100 = 不改）\r\n"
    "NovaDamage = 50       ; P3 劫火对其他怪物的伤害（百分比，100 = 不改）\r\n"
    "PartyMessage = 0      ; 开始操控时发全队消息\r\n"
    "PartyText = 黑龙由我操控 ; 消息内容（不能有分号）\r\n"
    "AiFilter = 1          ; 进怒、被动下压、硬直、转阶段和劫火交给游戏按原本的时机触发\r\n"
    "AiAllow = 4-6,74,157-197,217-305 ; 放行的动作编号（4~6 进怒吼叫，74 被动下压，157~179 转阶段，180~197 劫火，217~305 硬直、倒地、骑乘）\r\n"
    "\r\n"
    "; 招式按键：手柄 / 键鼠 = 动作编号 条件 ; 招式名\r\n"
    "; 多段招式只填第一段，后面游戏自己接。\r\n"
    "; 条件：P1、P2P3 等 = 只在这些阶段；怒前 / 怒后 = 只在没发怒 / 发怒时。\r\n"
    "; 同一个键可以写好几行，按当时的阶段和怒自动选。\r\n"
    "; 手柄：左摇杆走路，右摇杆转镜头，Share 显示 / 隐藏出招表。\r\n"
    "; 键鼠：WASD 走路，鼠标转镜头，Tab 显示 / 隐藏出招表。\r\n"
    "; 手柄按键名：Cross Circle Square Triangle L1 R1 L2 R2 L3 R3 Up Down Left Right（也认 Xbox 的 A B X Y LB RB LT RT LS RS）。\r\n"
    "; 键鼠按键名：Mouse1~Mouse5（左键、右键、中键、两个侧键）、字母、数字、Space、Tab、Shift、Ctrl、Alt。\r\n"
    "; 组合用 + 连接；只用手柄或只用键鼠的，另一边写 - 或不写。\r\n"
    "; 小拍、大拍、大咬按目标远近，正面地毯火、360度火按目标在左边还是右边，自动换成对应的版本。\r\n"
    "; [High] 是高台招式：两足时按「高台招式」切过去，按「返回」切回来（值写「高台」「两足」的就是切换键）。\r\n"
    "\r\n"
    "[L2]                  ; 两足站立\r\n"
    "Cross / Mouse1            = 34            ; 小拍\r\n"
    "Circle / E                = 76            ; 甩尾\r\n"
    "Square / Mouse2           = 88            ; 单火球\r\n"
    "Triangle / R              = 131           ; 正面地毯火\r\n"
    "R1 / F                    = 35            ; 大拍\r\n"
    "R2 / Space                = 37 P1         ; 龙车\r\n"
    "R2 / Space                = 49 P2P3       ; 龙车\r\n"
    "L1+Cross / Shift+Mouse1   = 137 P1        ; 孕吐\r\n"
    "L1+Cross / Shift+Mouse1   = 138 P2P3      ; 孕吐\r\n"
    "L1+Circle / Shift+E       = 134 P3        ; 左右火\r\n"
    "L1+Square / Shift+Mouse2  = 91 怒前       ; 三火球\r\n"
    "L1+Square / Shift+Mouse2  = 89 怒后       ; 三火球\r\n"
    "L1+Triangle / Shift+R     = 154           ; 扇形火\r\n"
    "L1+R1 / Shift+F           = 135           ; 直线火\r\n"
    "L1+R2 / Shift+Space       = 136           ; 前进S火\r\n"
    "L1+Down / Shift+C         = 140           ; 侧地毯火\r\n"
    "L1+Right / Shift+X        = 81 P3         ; 吐痰\r\n"
    "L1+Left / Shift+Z         = 107           ; 后仰跳投\r\n"
    "L1+Up / Shift+1           = 208 P3        ; 捕食\r\n"
    "L1+L2 / Shift+Q           = 高台          ; 高台招式\r\n"
    "Up / 1                    = 4             ; 怒吼\r\n"
    "Down / C                  = 30            ; 转四足\r\n"
    "Right / X                 = 73            ; 主动下压\r\n"
    "Left / Z                  = 100 P3        ; 三连蓄力火\r\n"
    "L2 / Q                    = 17            ; 起飞\r\n"
    "\r\n"
    "[L4]                  ; 四足\r\n"
    "Cross / Mouse1            = 78            ; 小咬\r\n"
    "Circle / E                = 77            ; 尾砸\r\n"
    "Square / Mouse2           = 93            ; 单火球\r\n"
    "Triangle / R              = 84            ; 正面地毯火\r\n"
    "R1 / F                    = 79            ; 大咬\r\n"
    "R2 / Space                = 53 P1         ; 龙车\r\n"
    "R2 / Space                = 68 P2P3       ; 龙车\r\n"
    "L1+Cross / Shift+Mouse1   = 155 P3        ; 360度火\r\n"
    "L1+Circle / Shift+E       = 153           ; 后退S火\r\n"
    "L1+Square / Shift+Mouse2  = 96 怒前       ; 三火球\r\n"
    "L1+Square / Shift+Mouse2  = 94 怒后       ; 三火球\r\n"
    "L1+Triangle / Shift+R     = 152           ; 前进S火\r\n"
    "L1+R1 / Shift+F           = 130 P1 怒前   ; 蓄力火\r\n"
    "L1+R1 / Shift+F           = 129 P2P3 怒前 ; 蓄力火\r\n"
    "L1+R1 / Shift+F           = 124 P1 怒后   ; 蓄力火飞天\r\n"
    "L1+R1 / Shift+F           = 119 P2P3 怒后 ; 蓄力火飞天\r\n"
    "L1+R2 / Shift+Space       = 146 P1        ; 后撤地毯火\r\n"
    "L1+R2 / Shift+Space       = 149 P2P3      ; 后撤地毯火\r\n"
    "L1+Down / Shift+C         = 143           ; 侧地毯火\r\n"
    "Left / Z                  = 98 P3         ; 三连蓄力火\r\n"
    "Up / 1                    = 5             ; 怒吼\r\n"
    "Down / C                  = 32            ; 转两足\r\n"
    "L2 / Q                    = 18            ; 起飞\r\n"
    "\r\n"
    "[Fly]                 ; 飞行\r\n"
    "Cross / Mouse1            = 139           ; 孕吐\r\n"
    "Circle / E                = 110           ; 直线火\r\n"
    "Square / Mouse2           = 102           ; 单火球\r\n"
    "L1+Square / Shift+Mouse2  = 105 怒前      ; 三火球\r\n"
    "L1+Square / Shift+Mouse2  = 103 怒后      ; 三火球\r\n"
    "Triangle / R              = 109           ; S火\r\n"
    "R2 / Space                = 115           ; 俯冲\r\n"
    "L2 / Q                    = 19            ; 落地\r\n"
    "\r\n"
    "[High]                ; 高台\r\n"
    "Cross / Mouse1            = 204,205 P1    ; 大咬\r\n"
    "R1 / F                    = 206,207 P1    ; 连咬\r\n"
    "Square / Mouse2           = 198 P1        ; 单火球\r\n"
    "Square / Mouse2           = 201 P2P3      ; 单火球\r\n"
    "Triangle / R              = 199 P1        ; 蓄力火\r\n"
    "Triangle / R              = 202 P2P3      ; 蓄力火\r\n"
    "Circle / E                = 200 P1        ; 横扫火\r\n"
    "Circle / E                = 203 P2P3      ; 横扫火\r\n"
    "L1+L2 / Shift+Q           = 两足          ; 返回\r\n";

std::string Trim(std::string s)
{
    const auto a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return std::string();
    const auto b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::string Upper(std::string s)
{
    for (char& ch : s) ch = (char)std::toupper((unsigned char)ch);
    return s;
}

std::string Num(float v)
{
    char b[32];
    std::snprintf(b, sizeof(b), "%g", v);
    return b;
}

// 「key = value」补到 width 列再接注释
// 显示宽度：汉字算两格（按 UTF-8 的首字节数）
std::size_t Cols(const std::string& s)
{
    std::size_t n = 0;
    for (unsigned char ch : s)
        if ((ch & 0xC0) != 0x80) n += ch < 0x80 ? 1 : 2;
    return n;
}

std::string Line(const std::string& left, const std::string& comment, std::size_t width)
{
    std::string s = left;
    if (!comment.empty()) {
        const std::size_t w = Cols(s);
        s += w < width ? std::string(width - w, ' ') : std::string(" ");
        s += "; " + comment;
    }
    return s + "\r\n";
}

std::string PhaseText(unsigned phases)
{
    if ((phases & 7) == 7 || !phases) return std::string();
    std::string s = "P";
    for (int i = 0; i < 3; ++i)
        if (phases >> i & 1) s += (s.size() > 1 ? "P" : "") + std::to_string(i + 1);
    return s;
}

} // namespace

unsigned ParseCombo(const std::string& s)
{
    static const struct { const char* name; unsigned bit; } kNames[] = {
        {"A", XINPUT_GAMEPAD_A}, {"B", XINPUT_GAMEPAD_B}, {"X", XINPUT_GAMEPAD_X}, {"Y", XINPUT_GAMEPAD_Y},
        {"LB", XINPUT_GAMEPAD_LEFT_SHOULDER}, {"RB", XINPUT_GAMEPAD_RIGHT_SHOULDER}, {"LT", pad::kLT}, {"RT", pad::kRT},
        {"LS", XINPUT_GAMEPAD_LEFT_THUMB}, {"RS", XINPUT_GAMEPAD_RIGHT_THUMB},
        {"UP", XINPUT_GAMEPAD_DPAD_UP}, {"DOWN", XINPUT_GAMEPAD_DPAD_DOWN},
        {"LEFT", XINPUT_GAMEPAD_DPAD_LEFT}, {"RIGHT", XINPUT_GAMEPAD_DPAD_RIGHT},
        {"BACK", XINPUT_GAMEPAD_BACK}, {"VIEW", XINPUT_GAMEPAD_BACK}, {"START", XINPUT_GAMEPAD_START},
        {"MENU", XINPUT_GAMEPAD_START},
        // PS 手柄的叫法
        {"CROSS", XINPUT_GAMEPAD_A}, {"CIRCLE", XINPUT_GAMEPAD_B}, {"SQUARE", XINPUT_GAMEPAD_X},
        {"TRIANGLE", XINPUT_GAMEPAD_Y}, {"L1", XINPUT_GAMEPAD_LEFT_SHOULDER}, {"R1", XINPUT_GAMEPAD_RIGHT_SHOULDER},
        {"L2", pad::kLT}, {"R2", pad::kRT}, {"L3", XINPUT_GAMEPAD_LEFT_THUMB}, {"R3", XINPUT_GAMEPAD_RIGHT_THUMB},
        {"SHARE", XINPUT_GAMEPAD_BACK}, {"CREATE", XINPUT_GAMEPAD_BACK}, {"OPTIONS", XINPUT_GAMEPAD_START},
        {"\xE2\x9C\x95", XINPUT_GAMEPAD_A}, {"\xC3\x97", XINPUT_GAMEPAD_A}, {"\xE2\x97\x8B", XINPUT_GAMEPAD_B},
        {"\xE2\x96\xA1", XINPUT_GAMEPAD_X}, {"\xE2\x96\xB3", XINPUT_GAMEPAD_Y},   // ✕ × ○ □ △
    };
    unsigned m = 0;
    std::stringstream in(s);
    std::string part;
    while (std::getline(in, part, '+')) {
        const std::string u = Upper(Trim(part));
        bool found = false;
        for (const auto& n : kNames)
            if (u == n.name) { m |= n.bit; found = true; }
        if (!found) return 0;
    }
    return m;
}

namespace {
struct Show { unsigned bit; const char* xbox; const char* ps; const char* psSpec; };
// 显示和写法的顺序：肩键、扳机在前，面键、十字键在后（L1+✕ 而不是 ✕+L1）
const Show kShow[] = {
    {XINPUT_GAMEPAD_LEFT_SHOULDER, "LB", "L1", "L1"}, {pad::kLT, "LT", "L2", "L2"},
    {XINPUT_GAMEPAD_RIGHT_SHOULDER, "RB", "R1", "R1"}, {pad::kRT, "RT", "R2", "R2"},
    {XINPUT_GAMEPAD_BACK, "View", "Share", "Share"}, {XINPUT_GAMEPAD_START, "Menu", "Options", "Options"},
    {XINPUT_GAMEPAD_LEFT_THUMB, "LS", "L3", "L3"}, {XINPUT_GAMEPAD_RIGHT_THUMB, "RS", "R3", "R3"},
    {XINPUT_GAMEPAD_A, "A", "\xC3\x97", "Cross"}, {XINPUT_GAMEPAD_B, "B", "\xE2\x97\x8B", "Circle"},   // × ○（✕ 雅黑里不一定有）
    {XINPUT_GAMEPAD_X, "X", "\xE2\x96\xA1", "Square"}, {XINPUT_GAMEPAD_Y, "Y", "\xE2\x96\xB3", "Triangle"},
    {XINPUT_GAMEPAD_DPAD_UP, "\xE2\x86\x91", "\xE2\x86\x91", "Up"}, {XINPUT_GAMEPAD_DPAD_DOWN, "\xE2\x86\x93", "\xE2\x86\x93", "Down"},
    {XINPUT_GAMEPAD_DPAD_LEFT, "\xE2\x86\x90", "\xE2\x86\x90", "Left"}, {XINPUT_GAMEPAD_DPAD_RIGHT, "\xE2\x86\x92", "\xE2\x86\x92", "Right"},
};
const char* XboxSpec(unsigned bit)
{
    switch (bit) {
    case XINPUT_GAMEPAD_DPAD_UP: return "Up";
    case XINPUT_GAMEPAD_DPAD_DOWN: return "Down";
    case XINPUT_GAMEPAD_DPAD_LEFT: return "Left";
    case XINPUT_GAMEPAD_DPAD_RIGHT: return "Right";
    }
    for (const Show& k : kShow)
        if (k.bit == bit) return k.xbox;
    return "";
}
} // namespace

std::string ComboText(const std::string& spec, bool ps)
{
    // 按写的顺序显示
    std::string out;
    std::stringstream in(spec);
    std::string part;
    while (std::getline(in, part, '+')) {
        const unsigned bit = ParseCombo(part);
        std::string name = Trim(part);
        for (const auto& k : kShow)
            if (bit == k.bit) name = ps ? k.ps : k.xbox;
        out += (out.empty() ? "" : "+") + name;
    }
    return out;
}

std::string ComboSpec(unsigned mask, bool ps)
{
    std::string s;
    for (const Show& k : kShow)
        if (mask & k.bit) s += (s.empty() ? "" : "+") + std::string(ps ? k.psSpec : XboxSpec(k.bit));
    return s;
}

void RefreshBindings(Config& c)
{
    for (auto& list : c.keys) {
        for (Binding& b : list) {
            b.combo = b.spec.empty() ? 0 : ParseCombo(b.spec);
            b.keys = b.keySpec.empty() ? std::vector<int>() : keys::Parse(b.keySpec);
        }
        // 组合键多的优先匹配（LB+A 先于 A）
        std::stable_sort(list.begin(), list.end(), [](const Binding& a, const Binding& b) {
            return __builtin_popcount(a.combo) > __builtin_popcount(b.combo);
        });
    }
}

bool UpgradeConfig(Config& c)
{
    if (c.version >= kConfigVersion) return false;
    const Config& d = DefaultConfig();
    for (int s = 0; s < kTables; ++s) {
        int last = 0;
        std::vector<std::string> had;   // 原来就有的招式名（同名的几条要一起补，别补一条就当有了）
        for (const Binding& b : c.keys[s]) {
            last = std::max(last, b.order);
            had.push_back(b.label);
        }
        for (const Binding& nb : d.keys[s]) {
            if (std::find(had.begin(), had.end(), nb.label) != had.end()) continue;
            Binding b = nb;
            b.order = last + nb.order;   // 排在原有的后面，新加的之间保持默认顺序
            // 按键写法跟着文件的风格（PS / Xbox）
            if (!b.spec.empty()) b.spec = ComboSpec(ParseCombo(b.spec), c.psButtons);
            c.keys[s].push_back(b);
        }
    }
    c.version = kConfigVersion;
    RefreshBindings(c);
    return true;
}

bool AiAllowed(const Config& c, int id)
{
    for (const auto& r : c.aiAllow)
        if (id >= r.first && id <= r.second) return true;
    return false;
}

void SetAiAllowed(Config& c, const std::vector<int>& ids, bool on)
{
    int top = 0;
    for (const auto& r : c.aiAllow) top = std::max(top, r.second);
    for (int id : ids) top = std::max(top, id);
    std::vector<bool> set(top + 2, false);
    for (const auto& r : c.aiAllow)
        for (int i = std::max(0, r.first); i <= r.second; ++i) set[i] = true;
    for (int id : ids)
        if (id >= 0) set[id] = on;
    c.aiAllow.clear();
    for (int i = 0; i <= top; ++i) {
        if (!set[i]) continue;
        int j = i;
        while (j + 1 <= top && set[j + 1]) ++j;
        c.aiAllow.emplace_back(i, j);
        i = j;
    }
}

bool ParseConfig(const std::string& text, Config& c, std::string& err)
{
    Config out;
    out.toggle = 0;
    out.panel = 0;
    out.version = 1;   // 文件里没写版本 = 最早的格式
    std::istringstream in(text);
    std::string line;
    int section = -1;   // -1 = General，0..2 = 姿态
    int lineNo = 0;
    std::string bad;
    bool hasPanel = false, hasPanelKey = false;
    while (std::getline(in, line)) {
        ++lineNo;
        std::string comment;
        const auto sc = line.find(';');
        if (sc != std::string::npos) {
            comment = Trim(line.substr(sc + 1));
            line.erase(sc);
        }
        line = Trim(line);
        if (line.empty()) continue;
        if (line[0] == '[') {
            const std::string name = Upper(Trim(line.substr(1, line.find(']') - 1)));
            section = name == "L2" ? kL2 : name == "L4" ? kL4 : name == "FLY" ? kFly : name == "HIGH" ? kHigh : -1;
            continue;
        }
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = Trim(line.substr(0, eq)), v = Trim(line.substr(eq + 1));
        if (section < 0) {
            const float f = (float)std::atof(v.c_str());
            const bool on = std::atoi(v.c_str()) != 0;
            if (k == "Version") out.version = std::atoi(v.c_str());
            else if (k == "Toggle") out.toggle = ParseCombo(v);
            else if (k == "ButtonStyle") out.psButtons = Upper(v) == "PS";
            else if (k == "ToggleKey") out.toggleKey = keys::FromName(v);
            else if (k == "Panel") { out.panel = ParseCombo(v); hasPanel = true; }
            else if (k == "PanelKey") { out.panelKey = keys::FromName(v); hasPanelKey = true; }
            else if (k == "CameraHeight") out.camHeight = f;
            else if (k == "CameraForward") out.camForward = f;
            else if (k == "BodyFront") out.bodyFront = f;
            else if (k == "BodyBack") out.bodyBack = f;
            else if (k == "BodyLength") out.bodyFront = out.bodyBack = f;
            else if (k == "BodyWidth") out.bodyWidth = f;
            else if (k == "CameraMargin") out.camMargin = f;
            else if (k == "CameraShoulder") out.camShoulder = f;
            else if (k == "TurnSpeed") out.turnSpeed = f;
            else if (k == "AimDistance") out.aimDistance = f;
            else if (k == "AutoAim") out.autoAim = on;
            else if (k == "MonsterAggro") out.monsterAggro = on;
            else if (k == "LoopTime") out.loopTime = f;
            else if (k == "EarForward") out.earForward = f;
            else if (k == "EarHeight") out.earHeight = f;
            else if (k == "SoundBoost") out.soundBoost = f;
            else if (k == "FlyMove") out.flyMove = std::atoi(v.c_str());
            else if (k == "NearDistance") out.nearDistance = f;
            else if (k == "HpBar") out.hpBar = on;
            else if (k == "RadarFollow") out.radarFollow = on;
            else if (k == "HpBarX") out.hpBarX = f;
            else if (k == "HpBarY") out.hpBarY = f;
            else if (k == "HpBarWidth") out.hpBarWidth = f;
            else if (k == "MonsterHpBar") out.monsterHpBar = on;
            else if (k == "FatalisHp") out.fatalisHp = std::fmin(1000.0f, std::fmax(10.0f, f));
            else if (k == "RajangHp") out.rajangHp = std::fmin(1000.0f, std::fmax(10.0f, f));
            else if (k == "Invincible") out.invincible = on;
            else if (k == "HideHunter") out.hideHunter = on;
            else if (k == "ShiftNovaDamage") out.shiftNovaDamage = std::fmin(200.0f, std::fmax(0.0f, f));
            else if (k == "NovaDamage") out.novaDamage = std::fmin(200.0f, std::fmax(0.0f, f));
            else if (k == "PartyMessage") out.partyMessage = on;
            else if (k == "PartyText") out.partyText = v;
            else if (k == "AiFilter") out.aiFilter = on;
            else if (k == "AiAllow") {   // 157-197,309 这样
                out.aiAllow.clear();
                std::stringstream rs(v);
                std::string r;
                while (std::getline(rs, r, ',')) {
                    const auto dash = r.find('-');
                    const int lo = std::atoi(r.substr(0, dash).c_str());
                    const int hi = dash == std::string::npos ? lo : std::atoi(r.substr(dash + 1).c_str());
                    if (lo > 0 && hi >= lo) out.aiAllow.emplace_back(lo, hi);
                }
            }
            continue;
        }
        // 「L1+Cross / Shift+Mouse1」：斜杠前是手柄，后是键鼠，哪边空着（或写 -）就是那边不设
        Binding b;
        const auto slash = k.find('/');
        b.spec = Trim(k.substr(0, slash));
        b.keySpec = slash == std::string::npos ? std::string() : Trim(k.substr(slash + 1));
        if (b.spec == "-") b.spec.clear();
        if (b.keySpec == "-") b.keySpec.clear();
        b.combo = b.spec.empty() ? 0 : ParseCombo(b.spec);
        b.keys = b.keySpec.empty() ? std::vector<int>() : keys::Parse(b.keySpec);
        b.label = comment;
        b.order = lineNo;
        // 「37,38 P2P3」：数字是动作编号，P 开头的是阶段（不写 = 所有阶段）
        std::string vv = v;
        std::replace(vv.begin(), vv.end(), ',', ' ');
        std::stringstream ids(vv);
        std::string t;
        unsigned phases = 0;
        while (ids >> t) {
            if (t == "\xE8\xBF\x9B\xE6\x80\x92") b.enrage = true;      // 进怒
            else if (t == "\xE9\xAB\x98\xE5\x8F\xB0") b.mode = kHigh;              // 高台：切到高台招式
            else if (t == "\xE4\xB8\xA4\xE8\xB6\xB3") b.mode = kL2;               // 两足：切回两足招式
            else if (t == "\xE6\x80\x92\xE5\x89\x8D") b.rage = 0;     // 怒前
            else if (t == "\xE6\x80\x92\xE5\x90\x8E") b.rage = 1;     // 怒后
            else if (t[0] == 'P' || t[0] == 'p') {
                for (char ch : t)
                    if (ch >= '1' && ch <= '3') phases |= 1u << (ch - '1');
            } else {
                b.seq.push_back(std::atoi(t.c_str()));
            }
        }
        if (phases) b.phases = phases;
        const bool padBad = !b.spec.empty() && !b.combo, keyBad = !b.keySpec.empty() && b.keys.empty();
        // 两边都没设的也留着（面板里清空的，之后还能再设）
        if (padBad || keyBad || (b.seq.empty() && b.mode < 0)) {
            bad += (bad.empty() ? "" : "、") + std::to_string(lineNo);
            continue;
        }
        out.keys[section].push_back(b);
    }
    if (!out.toggle) out.toggle = XINPUT_GAMEPAD_LEFT_THUMB | XINPUT_GAMEPAD_RIGHT_THUMB;
    if (!out.toggleKey) out.toggleKey = VK_F6;
    // 老的配置文件没有这两行：用默认的。写了但认不出（或者清空了）就是不设
    if (!hasPanel) out.panel = XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_RIGHT_THUMB;
    if (!hasPanelKey) out.panelKey = VK_F7;
    RefreshBindings(out);
    c = out;
    if (!bad.empty()) err = "第 " + bad + " 行的按键无法识别，已忽略";
    return true;
}

const Config& DefaultConfig()
{
    static const Config c = [] {
        Config d;
        std::string err;
        ParseConfig(kDefault, d, err);
        return d;
    }();
    return c;
}

std::string ConfigText(const Config& c)
{
    const std::size_t W = 22;
    std::string o;
    o += "; 咒灵操术 设置（改完保存即生效，也可以在游戏里打开设置面板修改）\r\n";
    o += "\r\n[General]\r\n";
    o += Line("Version = " + std::to_string(c.version), "设置文件的格式，别改", W);
    auto kvLine = [&](const char* key, const std::string& val, const char* comment) {
        o += Line(std::string(key) + " = " + val, comment ? comment : "", W);
    };
    kvLine("ButtonStyle", c.psButtons ? "PS" : "Xbox", "出招表的按键名：PS 或 Xbox");
    kvLine("Toggle", ComboSpec(c.toggle, c.psButtons), "手柄：开始 / 停止操控");
    kvLine("ToggleKey", keys::Name(c.toggleKey), "键盘：开始 / 停止操控");
    kvLine("Panel", c.panel ? ComboSpec(c.panel, c.psButtons) : "-", "手柄：打开设置面板");
    kvLine("PanelKey", c.panelKey ? keys::Name(c.panelKey) : "-", "键盘：打开设置面板");
    kvLine("CameraHeight", Num(c.camHeight), "镜头转动中心的高度");
    kvLine("CameraForward", Num(c.camForward), "转动中心前后位置（负数往尾巴挪）");
    kvLine("BodyFront", Num(c.bodyFront), "镜头在头那一侧时的距离");
    kvLine("BodyBack", Num(c.bodyBack), "镜头在尾巴那一侧时的距离");
    kvLine("BodyWidth", Num(c.bodyWidth), "镜头在两侧时的距离");
    kvLine("CameraMargin", Num(c.camMargin), "镜头离身体多远");
    kvLine("CameraShoulder", Num(c.camShoulder), "镜头左右偏移（0 = 黑龙在画面正中）");
    kvLine("TurnSpeed", Num(c.turnSpeed), "转身速度（度/秒）");
    kvLine("AutoAim", c.autoAim ? "1" : "0", "自动瞄准最近的猎人或怪物（0 = 朝摇杆或镜头方向）");
    kvLine("MonsterAggro", c.monsterAggro ? "1" : "0", "操控时其他大型怪物以黑龙为目标");
    kvLine("AimDistance", Num(c.aimDistance), "招式瞄准距离");
    kvLine("LoopTime", Num(c.loopTime), "龙车等持续动作的时长（秒）");
    kvLine("EarForward", Num(c.earForward), "听声音的位置：黑龙前方多远");
    kvLine("EarHeight", Num(c.earHeight), "听声音的位置：离地多高");
    kvLine("SoundBoost", Num(c.soundBoost), "操控时声音放大（100 = 不放大）");
    kvLine("FlyMove", std::to_string(c.flyMove), "飞行时推摇杆用的移动动作（12 = 飞天调位，0 = 只原地转向）");
    kvLine("NearDistance", Num(c.nearDistance), "小拍、大拍、大咬按目标远近自动选版本：比这近用近身版");
    kvLine("HpBar", c.hpBar ? "1" : "0", "左上角显示黑龙血条（盖住猎人血条）");
    kvLine("HpBarX", Num(c.hpBarX), "血条位置和长度（按 1080p 算）");
    kvLine("HpBarY", Num(c.hpBarY), nullptr);
    kvLine("HpBarWidth", Num(c.hpBarWidth), nullptr);
    kvLine("MonsterHpBar", c.monsterHpBar ? "1" : "0", "右上角显示其他大型怪物的血条");
    kvLine("FatalisHp", Num(c.fatalisHp), "黑龙血量（原本的百分之几，100 = 不改）");
    kvLine("RajangHp", Num(c.rajangHp), "金狮子血量（原本的百分之几，100 = 不改）");
    kvLine("RadarFollow", c.radarFollow ? "1" : "0", "小地图以黑龙为中心");
    kvLine("Invincible", c.invincible ? "1" : "0", "操控时猎人无敌");
    kvLine("HideHunter", c.hideHunter ? "1" : "0", "操控时隐藏自己的猎人");
    kvLine("ShiftNovaDamage", Num(c.shiftNovaDamage), "转阶段劫火对其他怪物的伤害（百分比，100 = 不改）");
    kvLine("NovaDamage", Num(c.novaDamage), "P3 劫火对其他怪物的伤害（百分比，100 = 不改）");
    kvLine("PartyMessage", c.partyMessage ? "1" : "0", "开始操控时发全队消息");
    kvLine("PartyText", c.partyText, "消息内容（不能有分号）");
    kvLine("AiFilter", c.aiFilter ? "1" : "0", "进怒、被动下压、硬直、转阶段和劫火交给游戏按原本的时机触发");
    std::string allow;
    for (const auto& r : c.aiAllow)
        allow += (allow.empty() ? "" : ",") + std::to_string(r.first) + (r.second != r.first ? "-" + std::to_string(r.second) : "");
    kvLine("AiAllow", allow,
           "放行的动作编号（4~6 进怒吼叫，74 被动下压，157~179 转阶段，180~197 劫火，217~305 硬直、倒地、骑乘）");
    o += "\r\n";
    o += "; 招式按键：手柄 / 键鼠 = 动作编号 条件 ; 招式名\r\n"
         "; 多段招式只填第一段，后面游戏自己接。\r\n"
         "; 条件：P1、P2P3 等 = 只在这些阶段；怒前 / 怒后 = 只在没发怒 / 发怒时。\r\n"
         "; 同一个键可以写好几行，按当时的阶段和怒自动选。\r\n"
         "; 手柄：左摇杆走路，右摇杆转镜头，Share 显示 / 隐藏出招表。\r\n"
         "; 键鼠：WASD 走路，鼠标转镜头，Tab 显示 / 隐藏出招表。\r\n"
         "; 手柄按键名：Cross Circle Square Triangle L1 R1 L2 R2 L3 R3 Up Down Left Right（也认 Xbox 的 A B X Y LB RB LT RT LS RS）。\r\n"
         "; 键鼠按键名：Mouse1~Mouse5（左键、右键、中键、两个侧键）、字母、数字、Space、Tab、Shift、Ctrl、Alt。\r\n"
         "; 组合用 + 连接；只用手柄或只用键鼠的，另一边写 - 或不写。\r\n"
         "; 小拍、大拍、大咬按目标远近，正面地毯火、360度火按目标在左边还是右边，自动换成对应的版本。\r\n"
         "; [High] 是高台招式：两足时按「高台招式」切过去，按「返回」切回来（值写「高台」「两足」的就是切换键）。\r\n";
    static const char* const kSec[kTables][2] = {{"[L2]", "两足站立"}, {"[L4]", "四足"}, {"[Fly]", "飞行"}, {"[High]", "高台"}};
    for (int s = 0; s < kTables; ++s) {
        o += "\r\n" + Line(kSec[s][0], kSec[s][1], W);
        std::vector<const Binding*> list;
        for (const Binding& b : c.keys[s]) list.push_back(&b);
        std::stable_sort(list.begin(), list.end(), [](const Binding* a, const Binding* b) { return a->order < b->order; });
        for (const Binding* b : list) {
            std::string left = b->spec.empty() ? "-" : b->spec;
            if (!b->keySpec.empty()) left += " / " + b->keySpec;
            std::string val = b->mode == kHigh ? "\xE9\xAB\x98\xE5\x8F\xB0" : b->mode == kL2 ? "\xE4\xB8\xA4\xE8\xB6\xB3" : "";
            for (std::size_t i = 0; i < b->seq.size(); ++i) val += (i ? "," : "") + std::to_string(b->seq[i]);
            const std::string ph = PhaseText(b->phases);
            if (!ph.empty()) val += " " + ph;
            if (b->rage == 0) val += " 怒前";
            if (b->rage == 1) val += " 怒后";
            if (b->enrage) val += " 进怒";
            if (left.size() < 26) left.resize(26, ' ');
            o += Line(left + "= " + val, b->label, 42);
        }
    }
    return o;
}

bool SaveConfig(const std::wstring& path, const Config& c)
{
    const std::string text = ConfigText(c);
    const std::wstring tmp = path + L".tmp";
    HANDLE w = ::CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (w == INVALID_HANDLE_VALUE) return false;
    static const unsigned char bom[3] = {0xEF, 0xBB, 0xBF};
    DWORD n = 0;
    bool ok = ::WriteFile(w, bom, 3, &n, nullptr) && n == 3;
    ok = ok && ::WriteFile(w, text.data(), (DWORD)text.size(), &n, nullptr) && n == text.size();
    ::CloseHandle(w);
    // 先写临时文件再换过去：写到一半游戏崩了，原来的设置还在
    ok = ok && ::MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok) ::DeleteFileW(tmp.c_str());
    return ok;
}

bool LoadConfig(const std::wstring& path, Config& c, std::string& err)
{
    HANDLE f = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    std::string text;
    if (f == INVALID_HANDLE_VALUE) {
        if (::GetLastError() != ERROR_FILE_NOT_FOUND) { err = "配置文件读取失败"; return false; }
        text = kDefault;
        HANDLE w = ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
        if (w != INVALID_HANDLE_VALUE) {
            static const unsigned char bom[3] = {0xEF, 0xBB, 0xBF};
            DWORD n = 0;
            ::WriteFile(w, bom, 3, &n, nullptr);
            ::WriteFile(w, text.data(), (DWORD)text.size(), &n, nullptr);
            ::CloseHandle(w);
        }
    } else {
        char buf[4096];
        DWORD n = 0;
        while (::ReadFile(f, buf, sizeof(buf), &n, nullptr) && n) text.append(buf, n);
        ::CloseHandle(f);
        if (text.size() >= 3 && (unsigned char)text[0] == 0xEF) text.erase(0, 3);
    }
    return ParseConfig(text, c, err);
}
