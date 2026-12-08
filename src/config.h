#pragma once
#include <string>
#include <utility>
#include <vector>

// 姿态：两足站立 / 四足 / 飞行（黑龙的动作名分别以 L2_ / L4_ / FLY_ 开头）。
// 高台不是姿态，是两足时可以切过去的另一张招式表（对站在高台、击龙枪墙上的猎人用）。
// 招式表 0..3 是黑龙的，4 是金狮子的（金狮子只有一种姿态），5、6 是煌黑龙的地面、飞行，7、8 是冰呪龙的地面、飞行
enum Stance { kL2 = 0, kL4 = 1, kFly = 2, kHigh = 3, kRajangMoves = 4, kAlatreonMoves = 5, kAlatreonFly = 6,
              kVelkhanaMoves = 7, kVelkhanaFly = 8 };
constexpr int kTables = 9;
// 配置文件格式：低于它的读进来时补上新招式（UpgradeConfig）。3 = 加了金狮子，4 = 金狮子连招、煌黑龙，5 = 煌黑龙空中招式补全，
// 6 = 金狮子、煌黑龙的招式名改用社区俗称，7 = 加了取消后摇（金狮子招式名换成过网友版的叫法），
// 8 = 金狮子招式名用回第 6 版的、抓墙横扫激光带上「空气墙也是墙」，加了预输入窗口，9 = 加了冰呪龙，
// 10 = 煌黑龙的招式按 mhwi-ai 分到地面 / 飞行表，金狮子、煌黑龙、冰呪龙的键位照黑龙的逻辑重排，
// 11 = 煌黑龙的招式名改用 mhwi-ai 括号里的惯用名（闪裂绝掌击 → 耳刮子）
constexpr int kConfigVersion = 11;

// 能操控的怪物
enum Kind { kKindFatalis = 0, kKindRajang = 1, kKindAlatreon = 2, kKindVelkhana = 3 };
constexpr int kKinds = 4;
int KindOf(unsigned type);           // 怪物种类编号（[怪+0x12280]）→ Kind；不能操控的返回 -1
const char* KindName(int kind);      // 黑龙 / 金狮子 / 煌黑龙 / 冰呪龙
int FirstTable(int kind);            // 这种怪的招式表从哪张开始
int TableCount(int kind);            // 有几张（黑龙 4：两足、四足、飞行、高台；金狮子 1；煌黑龙、冰呪龙 2：地面、飞行）
int KindOfTable(int table);

// 每种怪自己的一套：镜头、走路、出招、AI 放行
struct MonCfg {
    // 镜头：绕怪物身体（近似一个椭圆）转，镜头在椭圆外面 camMargin 处
    float camHeight = 900;       // 转动中心离地多高
    float camForward = 0;        // 转动中心往前挪多少（负数往后）
    float bodyFront = 2000;      // 椭圆往头那边的半径
    float bodyBack = 2500;       // 椭圆往尾巴那边的半径
    float bodyWidth = 1200;      // 椭圆左右半径
    float camMargin = 600;       // 镜头离身体表面多远
    float camShoulder = 0;       // 镜头左右偏移（0 = 怪物在画面正中）
    float camPitch = 100;        // 镜头随视线抬高的比例（百分比）：往下看时镜头抬多高，100 = 完全跟着视线
    bool camFollow = true;       // 镜头跟着操控的怪物（false = 用游戏原本的镜头）
    float turnSpeed = 180;       // 走路时转身速度（度/秒）
    float aimDistance = 3000;    // 招式瞄准点在前方多远
    float loopTime = 2.5f;       // 循环段（龙车冲刺等）最多持续多久（秒）
    float earForward = 1500;     // 听者（耳朵）在前方多远（靠近头）
    float earHeight = 1000;      // 听者离地多高
    float nearDistance = 1500;   // 近 / 远两个版本的招式：目标比这近用近的
    float soundBoost = 200;      // 操控时声音放大（百分比，100 = 不放大）：听者的距离缩放
    float cancelPercent = 100;   // 取消后摇：自己放的招播到百分之多少，新按的招直接打断它（100 = 必须放完）
    float preInput = 2;          // 预输入窗口（秒）：离能接下一招不到这么久时按的招才排队，更早按的作废（>= kPreInputOff = 不限）
    int flyMove = 12;            // 飞行时推摇杆用的移动动作（黑龙 12 = 飞天调位，煌黑龙 21 = 空中平移，冰呪龙 20 = 滑翔移动；0 = 只原地转向）
    int runAction = 0;           // 按住 L1 / Shift 推摇杆时跑的动作（金狮子 10 = 冲锋；0 = 不能跑）
    bool aiFilter = true;        // 操控时 AI 照常运行，只放行下面这些动作（进怒、硬直、转阶段……），别的拦下
    std::vector<std::pair<int, int>> aiAllow;
    std::string partyText;       // 开始操控这只时发的全队消息（空 = 不发；开关是 Config::partyMessage）
};
MonCfg DefaultMon(int kind);
constexpr float kPreInputMin = 0.1f, kPreInputOff = 2.0f;   // 预输入窗口的范围，拉满 = 不限

struct Binding {
    unsigned combo = 0;          // 手柄按钮组合（pad::kLT 等位）；0 = 手柄不设
    std::vector<int> keys;       // 键鼠组合（虚拟键码）；空 = 键鼠不设
    std::vector<int> seq;        // 按顺序播放的动作编号
    bool chain = false;          // 编号用 + 连起来的（连招）：每段等前一段（连同游戏自己接的后续）放完再放，落空就停
    std::string spec;            // 手柄按键写法（出招表里显示）
    std::string keySpec;         // 键鼠按键写法
    std::string label;           // 招式名（配置文件里这一行的注释）
    int order = 0;               // 在配置文件里的顺序（出招表按它排）
    unsigned phases = 7;         // 哪些阶段能用：位 0 = P1，位 1 = P2，位 2 = P3（编号后面写 P1 / P2P3 这样）
    int rage = -1;               // -1 = 都能用，0 = 只在没发怒时（写「怒前」），1 = 只在发怒时（写「怒后」）
    bool enrage = false;         // 写「进怒」：放这招时让怪物进入愤怒状态
    int mode = -1;               // 不放招、切换招式表：kHigh = 切到高台（写「高台」），kL2 = 切回两足（写「两足」）
};

struct Config {
    int version = kConfigVersion;   // 配置文件格式（文件里没写 = 1）
    int control = kKindFatalis;  // 操控哪只
    bool psButtons = false;      // 出招表用 PS 键名（✕ ○ □ △ L1 R2……），否则用 Xbox 键名
    unsigned toggle = 0;         // 手柄：开关操控的组合（默认 L3+R3）
    int toggleKey = 0;           // 键盘：开关操控的键（默认 F6）
    unsigned panel = 0;          // 手柄：打开设置面板的组合（默认 Share+R3）
    int panelKey = 0;            // 键盘：打开设置面板的键（默认 F7）
    MonCfg mon[kKinds] = {DefaultMon(kKindFatalis), DefaultMon(kKindRajang), DefaultMon(kKindAlatreon), DefaultMon(kKindVelkhana)};
    // 左上角操控的怪物的血条（盖住猎人血条）。位置按 1080p 的像素算，随分辨率缩放
    bool hpBar = true;
    float hpBarX = 100, hpBarY = 22, hpBarWidth = 500;
    bool monsterHpBar = true;    // 右上角显示别的大型怪物的血条（长度同上）
    // 血量：原本最大血量的百分比（100 = 不改）。进任务时按它改最大血量，任务中改动按当前血量比例换算
    float fatalisHp = 100;
    float rajangHp = 100;        // 金狮子、激昂金狮子
    float alatreonHp = 100;      // 煌黑龙
    float velkhanaHp = 100;      // 冰呪龙
    // 受击硬直：被别的怪物（不是猎人）打中时，部位伤害按这个百分比算（硬直、倒地都看部位伤害；血量伤害不变）。
    // 金狮子部位耐久比三只古龙低得多，被它们打一下就是一次硬直，连着挨打就倒地（12-07 用户反映「老倒地」）
    float fatalisFlinch = 100;
    float rajangFlinch = 30;
    float alatreonFlinch = 100;
    float velkhanaFlinch = 100;
    bool invincible = true;      // 操控时猎人无敌（自己的猎人留在原地，别被怪物或别人打死）
    bool hideHunter = true;      // 操控时隐藏自己的猎人（缩到看不见）。猎人下到场里，声音和别的怪物的仇恨都照常
    // 黑龙转阶段（动作 157~179）、P3 劫火（180~197）打其他怪物的伤害（百分比，100 = 不改）
    float shiftNovaDamage = 50;
    float novaDamage = 50;
    float fanFireDamage = 100;   // 黑龙扇形火（动作 154）打其他怪物的伤害（百分比，100 = 不改）
    // 煌黑龙的审判（181 / 182）打其他怪物：对方最大血量的百分比（0 = 不打）。游戏里审判只打猎人
    float judgmentDamage = 20;
    // 越飞越高（12-05 测出来的 bug，用户要求留着当彩蛋）：煌黑龙自己放的空中龙魂释放只放起手就截断，
    // 主段出不来，起手那段会往上升，连着按就越飞越高
    bool novaClimb = false;
    bool partyMessage = false;   // 开始操控时发一条全队消息（内容每只怪各一条，在 MonCfg::partyText）
    std::vector<Binding> keys[kTables];
    // 读的是网友改版的设置文件（[General] 里写了 MonsterType）：那种怪的招式在它的 [L2] / [Fly] 里，升级时不往里补。不存盘
    int fork = -1;

    const MonCfg& Mon() const { return mon[control]; }   // 现在选的那只
    MonCfg& Mon() { return mon[control]; }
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
bool AiAllowed(const MonCfg& c, int id);
// 老版本的配置：补上默认配置里新加的招式（按招式名认，已有的不动），返回 true = 改过了要存盘
bool UpgradeConfig(Config& c);
void SetAiAllowed(MonCfg& c, const std::vector<int>& ids, bool on);
