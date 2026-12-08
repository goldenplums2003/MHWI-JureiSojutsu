#pragma once
// ============================================================================
//  link.h —— 联机：装了咒灵操术的玩家之间互相发的东西（不依赖 Steam 和游戏，测试里用模拟网络跑）
//
//  在 Steam P2P 一个游戏不读的通道上：
//    握手 HELLO（可靠）：房间里的成员互相打招呼，回了招呼的才算连通
//    状态 STATE（不可靠，20 次/秒；认领变了另发一次可靠的）：我在操控哪种怪、从多久前开始、
//         要不要隐藏我的猎人、我的猎人在哪；本机驱动的怪现在的姿态、阶段、怒、朝向；
//         AI 在本机跑的怪的血量（血量以跑 AI 的那台为准）；往返延迟用的时间
//    操作 INPUT（不可靠，60 次/秒，只在操控时发）：按住的键、摇杆、镜头朝向，
//         外加最近 8 次按键（带编号，丢了下一包还有，收到重复的按编号丢掉）
//    设置 CONFIG（可靠，操控时发一次，改了再发）：整份设置文件，替我跑怪的那台照我的键位认键
//    房间设置 ROOM（可靠，变了才发）：影响对局的几项（四只怪的血量、劫火、扇形火、审判伤害），房间里所有人一致：
//         没人改过的项用「房主」的（跑怪物 AI 的那台，其次 Steam 房间的主人，再按 SteamID 小的）；
//         有人在面板里改了，这一项就以最后改的为准（每项各自一个改动编号，编号大的算；同号按 SteamID 小的）。
//         房间里没有别的装了插件的人了，改动清掉，回到各自设置文件里的值
//
//  每种怪归谁（Owner）：最早开始操控的人；和最早的相差不到 0.3 秒的，按 SteamID 小的
// ============================================================================
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace link {

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using Bytes = std::vector<u8>;

constexpr int kChannel = 0x4A54;          // 游戏自己的通道都是小号；联机通道测试用的是 0x4A53
constexpr u16 kMagic = 0x534A;            // "JS"
constexpr u8 kProto = 5;                  // 2：状态包加了朝向、血量、往返时间；3：房间设置；4：房间设置加受击硬直（8 → 12 项）；
                                          // 5：设置拆成小块发（不可靠包 + 确认）
enum Type : u8 { kHello = 1, kState = 2, kInput = 3, kConfig = 4, kRoom = 5, kCfgPart = 6, kCfgAck = 7 };

constexpr int kMaxKinds = 4;              // 包里给每种怪留的格数（4 格都用上了：黑龙、金狮子、煌黑龙、冰呪龙）
constexpr int kMaxPress = 8;              // 一个操作包里带最近几次按键
constexpr int kPressKeys = 7;             // 一次按键最多记几个键盘键
constexpr int kMaxHp = 4;                 // 一个状态包里最多带几只怪的血量

constexpr u64 kStateUs = 50000;           // 状态 20 次/秒
constexpr u64 kInputUs = 16667;           // 操作 60 次/秒
constexpr u64 kPresentUs = 3000000;       // 3 秒内收到过东西：算在场（它的认领才作数）
constexpr u64 kDropUs = 15000000;         // 15 秒没东西：当作断开，重新握手
constexpr u64 kPressKeepUs = 1000000;     // 一次按键在操作包里重发 1 秒
constexpr u64 kCfgGapUs = 1000000;        // 设置改了重发：同一个人至少隔 1 秒（面板拖滑条时一直在存）
// 设置拆成 1000 字节一块走不可靠包，对方按块确认，没确认的隔一会儿再发。整个走可靠包时，丢包三成以上
// 二十多 KB 要好几分钟（12-07 四人联机实测：一份 11 分钟才到，任务里一直到不了）
constexpr std::size_t kCfgChunk = 1000;
constexpr int kCfgMaxChunks = 64;         // 超过 64 块（64000 字节）就整个走可靠包
constexpr u64 kTieUs = 300000;            // 两人同时认领：相差不到 0.3 秒按 SteamID

// 一帧的操作
struct Frame {
    u32 held = 0;                         // 手柄按钮（XINPUT_GAMEPAD_* 和 pad::kLT / kRT）
    float lx = 0, ly = 0;                 // 移动方向（左摇杆，没推时 WASD）
    std::bitset<256> keys;                // 按住的键盘键、鼠标键
    bool hasCam = false;
    float camYaw = 0;                     // 操控的人的镜头水平朝向（度）
};

// 一次按键（这一帧新按下的）
struct Press {
    u32 pad = 0;
    std::bitset<256> keys;
};

// 本机驱动某种怪（它的 AI 在本机跑）时的状态：发回给操控的人（出招表），也发给别人（副本的朝向）
struct Drive {
    bool on = false;
    bool enraged = false;
    u8 table = 0;                         // 当前招式表
    u8 phase = 1;
    bool steer = false;                   // 正在边走边转（朝向是插件直接写的，游戏的同步里没有）
    float yaw = 0;                        // 朝向（度）
    float yawRate = 0;                    // 转速（度/秒）
    u16 act = 0;                          // 边走边转时在做的动作（副本做的是同一个才跟朝向）
    bool hasTarget = false;
    float target[3] = {0, 0, 0};          // 瞄准点（转身、出招朝它；插件直接写的，游戏的同步里没有）
};

// AI 在本机跑的怪的血量
struct Hp {
    u16 type = 0;                         // 怪物编号（101 黑龙、92 激昂金狮子……）
    float cur = 0, max = 0;
};

struct State {
    int claim = -1;                       // 在操控哪种（-1 没有）
    u16 claimId = 0;                      // 第几次认领（每次开始操控加 1）
    u32 claimAgeMs = 0;                   // 认领了多久（发的时候算）
    u16 monType = 0;                      // 操控的怪的编号（同一种有两只时按它找）
    bool hide = false;                    // 操控时隐藏我的猎人
    bool aim = true;                      // 我的自动瞄准开着（R3 开关；替我驱动的那台照它瞄准）
    bool hasPos = false;
    float pos[3] = {0, 0, 0};             // 我的猎人的位置（别人按它认出哪个是我）
    Drive drive[kMaxKinds];
    int hpCount = 0;
    Hp hp[kMaxHp];
    // 下面几项由 Node 填，外面不用管
    u16 seq = 0;                          // 状态包序号（算丢包）
    u32 sentMs = 0;                       // 发出时间（发的那台的钟）
    u32 echoMs = 0;                       // 回显：收到的对方最近一个状态包的发出时间
    u16 holdMs = 0;                       // 回显的那个包在本机停留了多久
};

struct InputPacket {
    int kind = -1;
    u32 seq = 0;
    Frame frame;
    std::vector<std::pair<u32, Press>> presses;   // （编号, 按键），编号从 1 起递增
};

// 房间设置：几项影响对局的数值，顺序见 config 那边的 RoomOf
constexpr int kRoomVals = 12;
struct Room {
    float v[kRoomVals] = {};
};
// 一项的改动：编号 0 = 没人改过
struct RoomEdit {
    u32 stamp = 0;
    u64 author = 0;
    float v = 0;
};
// 「房主」的优先级：2 = 怪物 AI 在它那里跑，1 = Steam 房间的主人，0 = 其他
struct RoomPacket {
    u8 rank = 0;
    Room base;                            // 它自己设置文件里的值
    RoomEdit edit[kRoomVals];
};
// 房间里现在用的值
struct RoomView {
    bool active = false;                  // 房间里有别的装了插件的人（没有时 vals = 本机的）
    Room vals;
    u64 from[kRoomVals] = {};             // 每项是谁的：改过的是改的人，没改过的是房主；0 = 本机
    u32 stamp[kRoomVals] = {};            // 改动编号（0 = 没人改过）
};
// a 的改动比 b 新
bool RoomNewer(const RoomEdit& a, const RoomEdit& b);

Bytes EncodeHello(u32 nonce, bool reply, const std::string& version);
Bytes EncodeState(u32 nonce, const State& s);
bool DecodeState(const u8* p, std::size_t n, State& s);
Bytes EncodeInput(u32 nonce, const InputPacket& in);
bool DecodeInput(const u8* p, std::size_t n, InputPacket& in);
Bytes EncodeConfig(u32 nonce, const std::string& text);
Bytes EncodeCfgPart(u32 nonce, u32 hash, const std::string& text, int index);
Bytes EncodeCfgAck(u32 nonce, u32 hash, u64 got);
Bytes EncodeRoom(u32 nonce, const RoomPacket& r);
bool DecodeRoom(const u8* p, std::size_t n, RoomPacket& r);
u32 Hash(const std::string& s);

// 外面（Steam 那层，或者测试里的模拟网络）提供的东西
struct Env {
    std::function<bool(u64 peer, const Bytes& data, bool reliable)> send;
    std::function<std::string(u64 peer)> name;
    std::function<void(const std::string& line)> log;
    // 队友传来的操作：每个更新的包调一次，fresh 只含没收到过的按键（按顺序）
    std::function<void(u64 peer, int kind, const Frame& f, const std::vector<Press>& fresh)> input;
    // 队友的设置（第一次收到、或者变了）
    std::function<void(u64 peer, const std::string& text)> config;
};

struct PeerView {
    u64 id = 0;
    bool present = false;                 // 连通，且 3 秒内收到过东西
    std::string version;
    bool haveState = false;
    State st;                             // 最近一次状态
    u64 claimStartUs = 0;                 // 它开始操控的时间（换算成本机的钟）
    bool haveConfig = false;              // 收到过它的设置
    u64 stateRxUs = 0;                    // 最近一次状态是什么时候收到的
    int rttMs = -1;                       // 往返延迟（最近几次平均，没测到 -1）
};

class Node {
public:
    Node(Env env, u32 nonce, std::string version);

    void SetMembers(const std::set<u64>& members, u64 nowUs);   // 房间成员（不含自己）
    void OnPacket(u64 from, const u8* p, std::size_t n, u64 nowUs);
    void Update(u64 nowUs);

    // 本机：状态（claimStartUs 是开始操控的时间，算认领了多久用）
    void SetLocal(const State& s, u64 claimStartUs);
    // 本机的操作：每帧调。kind < 0 = 不在操控，不发操作包
    void SetInput(int kind, const Frame& f, const std::vector<Press>& fresh, u64 nowUs);
    void SetConfig(const std::string& text);
    // 房间设置：本机的 SteamID（比先后、选房主用）、本机设置文件里的值和房主优先级、本机在面板里改了哪几项
    void SetSelf(u64 id) { self_ = id; }
    void SetRoomBase(const Room& base, int rank);
    void EditRoom(unsigned mask, const Room& vals);
    RoomView RoomNow() const;

    std::vector<PeerView> Peers(u64 nowUs) const;
    bool Knows(u64 peer) const;           // 房间成员，或者跟我们说过话
    int Linked() const;

private:
    struct Link {
        bool member = false;
        bool linked = false;
        int hellos = 0;
        bool helloLogged = false;
        u64 lastHelloUs = 0, lastRxUs = 0, linkedUs = 0;
        u32 nonce = 0;                    // 对方这次运行的随机数（变了 = 对方插件重启）
        std::string version;
        bool badLogged = false;
        // 状态
        bool haveState = false;
        State st;
        u64 claimStartUs = 0;
        // 操作
        u32 inSeq = 0;
        u32 inPress = 0;                  // 收到过的最大按键编号
        u64 stateRxUs = 0;
        // 往返延迟、丢包（30 秒一记）
        u32 peerSentMs = 0;               // 对方最近一个状态包的发出时间（回显用）
        u64 peerSentRxUs = 0;
        u16 lastSeq = 0;
        bool haveSeq = false;
        u32 seqGot = 0, seqWant = 0;
        double rttSum = 0;
        int rttN = 0, rttMax = 0;
        int rttAvg = -1;
        u64 statsFromUs = 0;
        // 设置
        u32 cfgHash = 0;                  // 收到的
        bool haveConfig = false;
        u32 sentCfg = 0;                  // 发给它的（它确认收全了）
        u64 cfgSentUs = 0;                // 上次开始发的时间（改了再发，至少隔 kCfgGapUs）
        u32 cfgOut = 0;                   // 正在发的那份的散列
        u64 cfgAcked = 0;                 // 它确认收到的块（按位）
        u64 cfgRoundUs = 0;               // 下一轮重发没确认的块
        u32 cfgIn = 0, cfgInLen = 0;      // 正在收的那份
        u64 cfgInGot = 0;
        std::string cfgInBuf;
        u32 txFail = 0;
        // 房间设置
        bool haveRoom = false;
        RoomPacket room;                  // 它最近发来的
        u32 sentRoom = 0;                 // 发给它的那份的散列
    };

    Link& Get(u64 peer, u64 nowUs);
    void Restarted(Link& l, u32 nonce, u64 peer);
    void SendHello(u64 peer, Link& l, bool reply, u64 nowUs);
    void SendState(bool reliable, u64 nowUs);
    void GotConfig(Link& l, u64 from, const std::string& text);
    void SendConfig(u64 peer, Link& l, u64 nowUs);
    void Logf(const char* fmt, ...);
    std::string Name(u64 peer);

    Env env_;
    u32 nonce_;
    std::string version_;
    std::map<u64, Link> links_;
    // 本机
    State local_;
    u64 claimStartUs_ = 0;
    bool stateDirty_ = false;             // 认领变了：下一轮发一次可靠的
    int inKind_ = -1;
    Frame inFrame_;
    u32 inSeq_ = 0, pressId_ = 0;
    struct Sent { u32 id; Press p; u64 atUs; };
    std::vector<Sent> ring_;
    std::string cfgText_;
    u32 cfgHash_ = 0;
    u64 nextStateUs_ = 0, nextInputUs_ = 0;
    u16 stateSeq_ = 0;
    // 房间设置
    u64 self_ = 0;
    RoomPacket room_;                     // 本机的：自己的值、优先级、知道的最新改动
    u32 roomHash_ = 0;
    u32 roomStamp_ = 0;                   // 见过的最大改动编号
    bool roomPeers_ = false;              // 上次 Update 时房间里有别人
    void AdoptRoom(const RoomPacket& r);
    void RoomChanged();
};

// 每种怪归谁：0 = 没人。self / localKind / localStartUs 是本机的认领
u64 Owner(int kind, u64 self, int localKind, u64 localStartUs, const std::vector<PeerView>& peers);

} // namespace link
