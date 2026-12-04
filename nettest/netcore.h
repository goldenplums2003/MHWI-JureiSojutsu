#pragma once
// ============================================================================
//  netcore.h —— 联机通道测试的协议和统计（不依赖 Steam，测试里用模拟网络跑）
//
//  装了本插件的玩家之间，在一个游戏不用的 P2P 通道上：
//    握手 HELLO（可靠）：房间里的成员先互相打招呼，回了招呼的才算连通
//    心跳 TICK（不可靠，60 次/秒）：大小和一份手柄输入差不多，带序号和发送时间，
//                                  顺带回显最近收到的那一包，用来算往返延迟
//    统计 STAT（可靠，10 秒一次）：告诉对方我收到了它多少包
//  每 10 秒对每个连通的玩家记一行：收发、丢包、乱序、往返延迟、抖动、最长间隔
// ============================================================================
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace net {

using u8 = std::uint8_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using Bytes = std::vector<u8>;

constexpr int kChannel = 0x4A53;         // 游戏自己的通道都是小号，这个号它不读
constexpr std::uint16_t kMagic = 0x4E4A;  // "JN"
constexpr u8 kProto = 1;
enum Type : u8 { kHello = 1, kTick = 2, kStat = 3 };

constexpr std::size_t kHelloSize = 24;
constexpr std::size_t kTickSize = 52;
constexpr std::size_t kStatSize = 20;

constexpr u64 kTickUs = 16667;            // 60 次/秒
constexpr u64 kReportUs = 10000000;       // 10 秒记一次
constexpr u64 kQuietUs = 5000000;         // 5 秒没数据：记一笔
constexpr u64 kDropUs = 30000000;         // 30 秒没数据：当作断开，停发心跳

// 包里模拟的手柄输入由序号算出来，收到后核对，查数据有没有被改坏
u32 FakeButtons(u32 seq);

// 外面（Steam 那层，或者测试里的模拟网络）提供的东西
struct Env {
    std::function<bool(u64 peer, const Bytes& data, bool reliable)> send;
    std::function<std::string(u64 peer)> name;
    // 会话状态：是否走中继；拿不到就返回 false
    std::function<bool(u64 peer, bool& relay, int& queuedBytes)> session;
    std::function<void(const std::string& line)> log;
};

struct Window {              // 一个统计周期
    u32 expected = 0;        // 按序号应该收到的
    u32 got = 0;             // 按顺序收到的
    u32 late = 0;            // 晚到（乱序）的
    u32 bad = 0;             // 内容对不上的
    int rttN = 0;
    double rttAvg = 0, rttMin = 0, rttMax = 0, rttP95 = 0;   // 毫秒
    double jitterMs = 0;
    double maxGapMs = 0;     // 两包之间最长隔了多久
};

class Peer {
public:
    Peer() = default;
    explicit Peer(u64 id) : id_(id) {}
    u64 Id() const { return id_; }

    Bytes MakeTick(u32 nonce, u64 nowUs);
    // 收到一个心跳。返回 false 表示对方换了 nonce（插件重启），统计已清零
    bool OnTick(const u8* p, std::size_t n, u64 nowUs);
    Window TakeWindow();

    u32 TxTotal() const { return txSeq_; }
    u32 RxTotal() const { return rxGot_; }
    u32 RxLostTotal() const;
    u32 LastNonce() const { return nonce_; }

private:
    void ResetRx(u32 nonce);

    u64 id_ = 0;
    // 发
    u32 txSeq_ = 0;
    // 收
    u32 nonce_ = 0;
    bool haveRx_ = false;
    u32 rxFirst_ = 0, rxHigh_ = 0, rxGot_ = 0;
    u32 echoSeq_ = 0;          // 最近收到的对方序号
    u64 echoSendUs_ = 0;       // 它的发送时间（对方的钟）
    u64 echoAtUs_ = 0;         // 我们收到它的时间（我们的钟）
    u32 lastEchoSeen_ = 0;     // 对方回显过的我方最大序号
    bool haveTransit_ = false;
    long long lastTransit_ = 0;
    double jitterUs_ = 0;
    u64 lastArrival_ = 0;
    // 本周期
    u32 winHigh0_ = 0;
    u32 winGot_ = 0, winLate_ = 0, winBad_ = 0;
    double winMaxGapUs_ = 0;
    std::vector<double> winRtt_;
};

class Node {
public:
    Node(Env env, u32 nonce, std::string version);

    // 房间成员（不含自己），每秒更新一次
    void SetMembers(const std::set<u64>& members, u64 nowUs);
    void OnPacket(u64 from, const u8* p, std::size_t n, u64 nowUs);
    void Update(u64 nowUs);

    bool Knows(u64 peer) const;      // 房间成员，或者跟我们说过话
    int Linked() const;

private:
    struct Link {
        Peer peer;
        bool member = false;
        bool linked = false;
        bool quietLogged = false;
        bool helloLogged = false;
        int hellos = 0;
        u64 firstSeenUs = 0, lastHelloUs = 0, lastRxUs = 0, linkedUs = 0;
        u32 txFail = 0;
        std::string remoteVer;
        bool haveRemote = false;     // 对方最近一次 STAT
        u32 remoteRx = 0, remoteLost = 0;
    };

    Link& Get(u64 peer, u64 nowUs);
    void SendHello(Link& l, bool reply, u64 nowUs);
    void Report(Link& l, u64 nowUs);
    void Logf(const char* fmt, ...);
    std::string Name(u64 peer);

    Env env_;
    u32 nonce_;
    std::string version_;
    std::map<u64, Link> links_;
    u64 nextTickUs_ = 0, nextReportUs_ = 0;
    u64 lastTickSentUs_ = 0;
    double sendGapMaxUs_ = 0;        // 本周期我方两次发心跳最长隔了多久
};

} // namespace net
