#include "netcore.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace net {

namespace {

void W16(u8* p, std::uint16_t v) { std::memcpy(p, &v, 2); }
void W32(u8* p, u32 v) { std::memcpy(p, &v, 4); }
void W64(u8* p, u64 v) { std::memcpy(p, &v, 8); }
std::uint16_t R16(const u8* p) { std::uint16_t v; std::memcpy(&v, p, 2); return v; }
u32 R32(const u8* p) { u32 v; std::memcpy(&v, p, 4); return v; }
u64 R64(const u8* p) { u64 v; std::memcpy(&v, p, 8); return v; }

// 包头：0 magic(2) 2 proto(1) 3 type(1) 4 nonce(4)
Bytes Head(Type t, u32 nonce, std::size_t total)
{
    Bytes b(total, 0);
    W16(&b[0], kMagic);
    b[2] = kProto;
    b[3] = t;
    W32(&b[4], nonce);
    return b;
}

} // namespace

u32 FakeButtons(u32 seq) { return seq * 2654435761u; }

// ---------------------------------------------------------------------------
//  Peer
//  心跳：8 seq(4) 12 echoSeq(4) 16 sendUs(8) 24 echoSendUs(8) 32 echoHoldUs(4)
//        36 按钮(4) 40 摇杆 4×2 48 扳机 2 50 空 2
// ---------------------------------------------------------------------------

Bytes Peer::MakeTick(u32 nonce, u64 nowUs)
{
    Bytes b = Head(kTick, nonce, kTickSize);
    const u32 seq = ++txSeq_;
    W32(&b[8], seq);
    W32(&b[12], echoSeq_);
    W64(&b[16], nowUs);
    W64(&b[24], echoSendUs_);
    W32(&b[32], echoSeq_ ? static_cast<u32>(std::min<u64>(nowUs - echoAtUs_, 0xFFFFFFFFu)) : 0);
    W32(&b[36], FakeButtons(seq));
    for (int k = 0; k < 4; ++k) W16(&b[40 + 2 * k], static_cast<std::uint16_t>(seq * (31 + k)));
    b[48] = static_cast<u8>(seq);
    b[49] = static_cast<u8>(seq >> 8);
    return b;
}

void Peer::ResetRx(u32 nonce)
{
    nonce_ = nonce;
    haveRx_ = false;
    rxFirst_ = rxHigh_ = rxGot_ = 0;
    echoSeq_ = 0;
    echoSendUs_ = echoAtUs_ = 0;
    haveTransit_ = false;
    lastTransit_ = 0;
    jitterUs_ = 0;
    lastArrival_ = 0;
    winHigh0_ = 0;
    winGot_ = winLate_ = winBad_ = 0;
    winMaxGapUs_ = 0;
    winRtt_.clear();
}

bool Peer::OnTick(const u8* p, std::size_t n, u64 nowUs)
{
    if (n < kTickSize) return true;
    const u32 nonce = R32(p + 4);
    bool restarted = false;
    if (!haveRx_ || nonce != nonce_) {
        restarted = haveRx_;
        ResetRx(nonce);
    }
    const u32 seq = R32(p + 8);
    const u32 echoSeq = R32(p + 12);
    const u64 sendUs = R64(p + 16);
    const u64 echoSendUs = R64(p + 24);
    const u32 holdUs = R32(p + 32);

    if (R32(p + 36) != FakeButtons(seq)) ++winBad_;

    if (!haveRx_) {
        haveRx_ = true;
        rxFirst_ = rxHigh_ = seq;
        winHigh0_ = seq - 1;
        rxGot_ = 1;
        ++winGot_;
    } else if (seq > rxHigh_) {
        rxHigh_ = seq;
        ++rxGot_;
        ++winGot_;
    } else if (seq < rxHigh_) {
        ++rxGot_;
        ++winLate_;
    }   // 序号相同：重复包，不计

    if (seq >= echoSeq_) {
        echoSeq_ = seq;
        echoSendUs_ = sendUs;
        echoAtUs_ = nowUs;
    }

    // 往返：对方回显的是我方的包，发送时间是我们自己的钟；扣掉它在对方那里停了多久
    if (echoSeq != 0 && echoSeq > lastEchoSeen_) {
        lastEchoSeen_ = echoSeq;
        if (nowUs >= echoSendUs + holdUs) {
            const u64 rtt = nowUs - echoSendUs - holdUs;
            if (rtt < 10000000) winRtt_.push_back(rtt / 1000.0);
        }
    }

    // 抖动（RFC 3550）：传输时间里两边钟的差会被相减抵掉
    const long long transit = static_cast<long long>(nowUs) - static_cast<long long>(sendUs);
    if (haveTransit_) {
        const double d = std::fabs(static_cast<double>(transit - lastTransit_));
        jitterUs_ += (d - jitterUs_) / 16.0;
    }
    haveTransit_ = true;
    lastTransit_ = transit;

    if (lastArrival_) winMaxGapUs_ = std::max(winMaxGapUs_, static_cast<double>(nowUs - lastArrival_));
    lastArrival_ = nowUs;
    return !restarted;
}

Window Peer::TakeWindow()
{
    Window w;
    w.expected = haveRx_ ? rxHigh_ - winHigh0_ : 0;
    w.got = winGot_;
    w.late = winLate_;
    w.bad = winBad_;
    w.rttN = static_cast<int>(winRtt_.size());
    if (!winRtt_.empty()) {
        std::sort(winRtt_.begin(), winRtt_.end());
        double sum = 0;
        for (double v : winRtt_) sum += v;
        w.rttAvg = sum / winRtt_.size();
        w.rttMin = winRtt_.front();
        w.rttMax = winRtt_.back();
        const std::size_t k = static_cast<std::size_t>(std::ceil(0.95 * winRtt_.size()));
        w.rttP95 = winRtt_[std::min(winRtt_.size() - 1, k ? k - 1 : 0)];
    }
    w.jitterMs = jitterUs_ / 1000.0;
    w.maxGapMs = winMaxGapUs_ / 1000.0;

    winHigh0_ = rxHigh_;
    winGot_ = winLate_ = winBad_ = 0;
    winMaxGapUs_ = 0;
    winRtt_.clear();
    return w;
}

u32 Peer::RxLostTotal() const
{
    if (!haveRx_) return 0;
    const u32 span = rxHigh_ - rxFirst_ + 1;
    return span > rxGot_ ? span - rxGot_ : 0;
}

// ---------------------------------------------------------------------------
//  Node
// ---------------------------------------------------------------------------

Node::Node(Env env, u32 nonce, std::string version)
    : env_(std::move(env)), nonce_(nonce), version_(std::move(version)) {}

void Node::Logf(const char* fmt, ...)
{
    if (!env_.log) return;
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    env_.log(buf);
}

std::string Node::Name(u64 peer)
{
    if (env_.name) return env_.name(peer);
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%06llX", static_cast<unsigned long long>(peer & 0xFFFFFF));
    return buf;
}

Node::Link& Node::Get(u64 peer, u64 nowUs)
{
    auto it = links_.find(peer);
    if (it == links_.end()) {
        it = links_.emplace(peer, Link{}).first;
        it->second.peer = Peer(peer);
        it->second.firstSeenUs = nowUs;
    }
    return it->second;
}

bool Node::Knows(u64 peer) const
{
    auto it = links_.find(peer);
    return it != links_.end() && (it->second.member || it->second.linked || it->second.lastRxUs);
}

int Node::Linked() const
{
    int n = 0;
    for (const auto& kv : links_) n += kv.second.linked ? 1 : 0;
    return n;
}

void Node::SetMembers(const std::set<u64>& members, u64 nowUs)
{
    for (u64 id : members) Get(id, nowUs).member = true;
    for (auto it = links_.begin(); it != links_.end();) {
        Link& l = it->second;
        l.member = members.count(it->first) != 0;
        if (!l.member && !l.linked && !l.lastRxUs) it = links_.erase(it);
        else ++it;
    }
}

void Node::SendHello(Link& l, bool reply, u64 nowUs)
{
    Bytes b = Head(kHello, nonce_, kHelloSize);
    b[8] = reply ? 1 : 0;
    std::memcpy(&b[12], version_.c_str(), std::min<std::size_t>(version_.size(), 11));
    if (!env_.send(l.peer.Id(), b, true)) ++l.txFail;
    l.lastHelloUs = nowUs;
    if (!reply) ++l.hellos;
}

void Node::OnPacket(u64 from, const u8* p, std::size_t n, u64 nowUs)
{
    if (n < 8 || R16(p) != kMagic || p[2] != kProto) {
        static int logged = 0;
        if (logged < 5) { ++logged; Logf("链路：收到 %s 的无效数据（%u 字节）", Name(from).c_str(), (unsigned)n); }
        return;
    }
    Link& l = Get(from, nowUs);
    const u64 prevRx = l.lastRxUs;
    l.lastRxUs = nowUs;
    if (l.quietLogged) {
        l.quietLogged = false;
        Logf("链路：%s 恢复，中断 %.1f 秒", Name(from).c_str(), (nowUs - prevRx) / 1e6);
    }

    switch (p[3]) {
    case kHello: {
        if (n < kHelloSize) return;
        char ver[13] = {};
        std::memcpy(ver, p + 12, 12);
        l.remoteVer = ver;
        if (!l.linked) {
            l.linked = true;
            l.linkedUs = nowUs;
            Logf("链路：与 %s 已连通（对方版本 %s）", Name(from).c_str(), ver);
        }
        if (!p[8]) SendHello(l, true, nowUs);
        break;
    }
    case kTick: {
        if (n < kTickSize) return;
        if (!l.linked) {
            l.linked = true;
            l.linkedUs = nowUs;
            Logf("链路：与 %s 已连通（先收到心跳）", Name(from).c_str());
        }
        if (!l.peer.OnTick(p, n, nowUs))
            Logf("链路：%s 的插件已重启，接收统计清零", Name(from).c_str());
        break;
    }
    case kStat: {
        if (n < kStatSize) return;
        l.remoteRx = R32(p + 12);
        l.remoteLost = R32(p + 16);
        l.haveRemote = true;
        break;
    }
    default:
        break;
    }
}

void Node::Report(Link& l, u64 nowUs)
{
    const Window w = l.peer.TakeWindow();
    const u32 got = std::min(w.got, w.expected);
    const double loss = w.expected ? 100.0 * (w.expected - got) / w.expected : 0.0;

    char rtt[160];
    if (w.rttN) std::snprintf(rtt, sizeof(rtt), "往返 平均 %.0f / 最小 %.0f / 最大 %.0f / P95 %.0f ms（%d 次）",
                              w.rttAvg, w.rttMin, w.rttMax, w.rttP95, w.rttN);
    else std::snprintf(rtt, sizeof(rtt), "往返 无数据");

    char sess[80] = "会话 状态未知";
    bool relay = false;
    int queued = 0;
    if (env_.session && env_.session(l.peer.Id(), relay, queued))
        std::snprintf(sess, sizeof(sess), "中继 %s，待发 %d 字节", relay ? "是" : "否", queued);

    char remote[96] = "对方报告 暂无";
    if (l.haveRemote)
        std::snprintf(remote, sizeof(remote), "对方报告 收到我方 %u 个、丢 %u 个", l.remoteRx, l.remoteLost);

    Logf("统计：%s 收 %u/%u（丢 %.1f%%，乱序 %u，错 %u），%s，抖动 %.1f ms，最长间隔 %.0f ms；"
         "发 %u 个，失败 %u，我方最长发送间隔 %.0f ms；%s；%s",
         Name(l.peer.Id()).c_str(), w.got, w.expected, loss, w.late, w.bad, rtt, w.jitterMs, w.maxGapMs,
         l.peer.TxTotal(), l.txFail, sendGapMaxUs_ / 1000.0, sess, remote);

    Bytes b = Head(kStat, nonce_, kStatSize);
    W32(&b[8], l.peer.TxTotal());
    W32(&b[12], l.peer.RxTotal());
    W32(&b[16], l.peer.RxLostTotal());
    if (!env_.send(l.peer.Id(), b, true)) ++l.txFail;
}

void Node::Update(u64 nowUs)
{
    for (auto& kv : links_) {
        Link& l = kv.second;
        const std::string who = Name(kv.first);
        if (l.linked) {
            const u64 quiet = nowUs - std::max(l.lastRxUs, l.linkedUs);
            if (quiet > kDropUs) {
                l.linked = false;
                l.quietLogged = false;
                l.hellos = 0;
                Logf("链路：%s 已 30 秒没有数据，停止发送心跳", who.c_str());
            } else if (quiet > kQuietUs && !l.quietLogged) {
                l.quietLogged = true;
                Logf("链路：%s 已 5 秒没有数据", who.c_str());
            }
        }
        if (l.member && !l.linked) {
            const u64 every = l.hellos < 15 ? 2000000 : 30000000;
            if (l.hellos == 0 || nowUs - l.lastHelloUs >= every) {
                if (!l.helloLogged) {
                    l.helloLogged = true;
                    Logf("链路：向 %s 发送握手", who.c_str());
                }
                SendHello(l, false, nowUs);
            }
        }
    }

    if (!nextTickUs_) nextTickUs_ = nowUs;
    if (nowUs >= nextTickUs_) {
        if (lastTickSentUs_) sendGapMaxUs_ = std::max(sendGapMaxUs_, static_cast<double>(nowUs - lastTickSentUs_));
        lastTickSentUs_ = nowUs;
        for (auto& kv : links_) {
            Link& l = kv.second;
            if (!l.linked) continue;
            if (!env_.send(kv.first, l.peer.MakeTick(nonce_, nowUs), false)) ++l.txFail;
        }
        nextTickUs_ += kTickUs;
        if (nowUs > nextTickUs_ + 100000) nextTickUs_ = nowUs + kTickUs;   // 落后太多（卡住过）：不补发
    }

    if (!nextReportUs_) nextReportUs_ = nowUs + kReportUs;
    if (nowUs >= nextReportUs_) {
        for (auto& kv : links_)
            if (kv.second.linked) Report(kv.second, nowUs);
        nextReportUs_ += kReportUs;
        if (nowUs > nextReportUs_) nextReportUs_ = nowUs + kReportUs;
        sendGapMaxUs_ = 0;
    }
}

} // namespace net
