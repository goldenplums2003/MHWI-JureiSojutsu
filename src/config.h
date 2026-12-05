#pragma once
#include <string>
#include <utility>
#include <vector>

// 姿态：两足站立 / 四足 / 飞行（黑龙的动作名分别以 L2_ / L4_ / FLY_ 开头）。
// 高台不是姿态，是两足时可以切过去的另一张招式表（对站在高台、击龙枪墙上的猎人用）
enum Stance { kL2 = 0, kL4 = 1, kFly = 2, kHigh = 3 };
constexpr int kTables = 4;
constexpr int kConfigVersion = 2;   // 配置文件格式：低于它的读进来时补上新招式（UpgradeConfig）

struct Binding {
    unsigned combo = 0;          // 手柄按钮组合（pad::kLT 等位）；0 = 手柄不设
    std::vector<int> keys;       // 键鼠组合（虚拟键码）；空 = 键鼠不设
    std::vector<int> seq;        // 按顺序播放的动作编号
    std::string spec;            // 手柄按键写法（出招表里显示）
    std::string keySpec;         // 键鼠按键写法
    std::string label;           // 招式名（配置文件里这一行的注释）
    int order = 0;               // 在配置文件里的顺序（出招表按它排）
    unsigned phases = 7;         // 哪些阶段能用：位 0 = P1，位 1 = P2，位 2 = P3（编号后面写 P1 / P2P3 这样）
    int rage = -1;               // -1 = 都能用，0 = 只在没发怒时（写「怒前」），1 = 只在发怒时（写「怒后」）
    bool enrage = false;         // 写「进怒」：放这招时让黑龙进入愤怒状态（吼叫用）
    int mode = -1;               // 不放招、切换招式表：kHigh = 切到高台（写「高台」），kL2 = 切回两足（写「两足」）
};

struct Config {
    int version = kConfigVersion;   // 配置文件格式（文件里没写 = 1）
    bool psButtons = false;      // 出招表用 PS 键名（✕ ○ □ △ L1 R2……），否则用 Xbox 键名
    unsigned toggle = 0;         // 手柄：开关操控的组合（默认 L3+R3）
    int toggleKey = 0;           // 键盘：开关操控的键（默认 F6）
    unsigned panel = 0;          // 手柄：打开设置面板的组合（默认 Share+R3）
    int panelKey = 0;            // 键盘：打开设置面板的键（默认 F7）
    // 镜头：绕黑龙身体（近似一个椭圆）转，镜头在椭圆外面 camMargin 处
    float camHeight = 900;       // 转动中心离地多高
    float camForward = 0;        // 转动中心往黑龙前方挪多少（负数往后）
    float bodyFront = 2000;      // 椭圆往头那边的半径
    float bodyBack = 2500;       // 椭圆往尾巴那边的半径
    float bodyWidth = 1200;      // 椭圆左右半径
    float camMargin = 600;       // 镜头离身体表面多远
    float camShoulder = 0;       // 镜头左右偏移（0 = 黑龙在画面正中）
    float turnSpeed = 180;       // 走路时转身速度（度/秒）
    float aimDistance = 3000;    // 招式瞄准点在前方多远
    bool autoAim = true;         // 招式自动瞄准最近的目标：别的猎人（不含自己）或别的大型怪物
    bool monsterAggro = true;    // 操控时别的大型怪物以被操控的怪为目标（不去追留在原地的猎人）
    float loopTime = 2.5f;       // 循环段（龙车冲刺等）最多持续多久（秒）
    float earForward = 1500;     // 听者（耳朵）在黑龙前方多远（靠近头）
    float earHeight = 1000;      // 听者离地多高
    int flyMove = 12;            // 飞行时推摇杆用的移动动作（12 = 飞天调位；0 = 只原地转向）
    float nearDistance = 1500;   // 小拍、大拍、大咬的近 / 远版本：目标比这近用近的
    float soundBoost = 200;      // 操控时声音放大（百分比，100 = 不放大）：听者的距离缩放，黑龙身上的发声点离耳朵比猎人平时远得多
    // 左上角黑龙血条（盖住猎人血条）。位置按 1080p 的像素算，随分辨率缩放
    bool hpBar = true;
    float hpBarX = 100, hpBarY = 22, hpBarWidth = 500;
    bool monsterHpBar = true;    // 右上角显示别的大型怪物的血条（长度同上）
    // 血量：原本最大血量的百分比（100 = 不改）。进任务时按它改最大血量，任务中改动按当前血量比例换算
    float fatalisHp = 100;
    float rajangHp = 100;        // 金狮子、激昂金狮子
    bool radarFollow = true;     // 小地图以黑龙为中心
    bool invincible = true;      // 操控时猎人无敌（自己的猎人留在原地，别被黑龙或别人打死）
    bool hideHunter = true;      // 操控时隐藏自己的猎人（缩到看不见）。猎人下到场里，声音和别的怪物的仇恨都照常
    // 黑龙转阶段（动作 157~179）、P3 劫火（180~197）打其他怪物的伤害（百分比，100 = 不改）
    float shiftNovaDamage = 50;
    float novaDamage = 50;
    bool partyMessage = false;   // 开始操控时发一条全队消息
    std::string partyText;       // 消息内容
    bool aiFilter = true;        // 操控时 AI 照常运行，只放行下面这些动作（进怒、被动下压、转阶段、劫火、硬直），别的拦下
    std::vector<std::pair<int, int>> aiAllow{{4, 6}, {74, 74}, {157, 197}, {217, 305}};
    std::vector<Binding> keys[kTables];
};

unsigned ParseCombo(const std::string& s);   // "LB+A" / "L1+Cross" → 位；认不出返回 0
std::string ComboText(const std::string& spec, bool ps);   // 按键写法 → 显示用的名字（PS：L1+✕）
std::string ComboSpec(unsigned mask, bool ps);             // 按钮位 → 写法（PS：L1+Cross，Xbox：LB+A）
bool LoadConfig(const std::wstring& path, Config& c, std::string& err);   // 文件不存在时写一份默认的
bool ParseConfig(const std::string& text, Config& c, std::string& err);
std::string ConfigText(const Config& c);                                  // 整个配置文件的内容（UTF-8，CRLF）
bool SaveConfig(const std::wstring& path, const Config& c);
const Config& DefaultConfig();

// 面板改完写法（spec / keySpec）之后调：重新算按钮位、键码，按组合大小排好
void RefreshBindings(Config& c);
// AI 放行：某个动作放不放行；一批动作一起放行 / 拦下（区间重新合并）
bool AiAllowed(const Config& c, int id);
// 老版本的配置：补上默认配置里新加的招式（按招式名认，已有的不动），返回 true = 改过了要存盘
bool UpgradeConfig(Config& c);
void SetAiAllowed(Config& c, const std::vector<int>& ids, bool on);
