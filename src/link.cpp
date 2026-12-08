#include "link.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace link {

namespace {

void W16(u8* p, u16 v) { std::memcpy(p, &v, 2); }
void W32(u8* p, u32 v) { std::memcpy(p, &v, 4); }
void Wf(u8* p, float v) { std::memcpy(p, &v, 4); }
u16 R16(const u8* p) { u16 v; std::memcpy(&v, p, 2); return v; }
u32 R32(const u8* p) { u32 v; std::memcpy(&v, p, 4); return v; }
u64 R64(const u8* p) { u64 v; std::memcpy(&v, p, 8); return v; }
u64 AllBits(int count) { return count >= 64 ? ~0ull : ((1ull << count) - 1); }
int Chunks(std::size_t len) { return (int)((len + kCfgChunk - 1) / kCfgChunk); }
float Rf(const u8* p) { float v; std::memcpy(&v, p, 4); return std::isfinite(v) ? v : 0.0f; }

constexpr std::size_t kHead = 8;
constexpr std::size_t kHelloSize = 24;
constexpr std::size_t kStateSize = 180;
constexpr std::size_t kInputBase = 60;
constexpr std::size_t kPressSize = 16;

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

void PutKeys(u8* p, const std::bitset<256>& k)
{
    for (int i = 0; i < 256; ++i)
        if (k.test(i)) p[i / 8] |= (u8)(1u << (i % 8));
}

std::bitset<256> GetKeys(const u8* p)
{
    std::bitset<256> k;
    for (int i = 0; i < 256; ++i)
        if (p[i / 8] & (1u << (i % 8))) k.set(i);
    return k;
}

short Stick(float v)
{
    v = std::fmax(-1.0f, std::fmin(1.0f, v));
    return (short)std::lround(v * 32767.0f);
}

} // namespace

u32 Hash(const std::string& s)
{
    u32 h = 2166136261u;   // FNV-1a
    for (unsigned char c : s) {
        h ^= c;
        h *= 16777619u;
    }
    return h ? h : 1;
}

Bytes EncodeHello(u32 nonce, bool reply, const std::string& version)
{
    Bytes b = Head(kHello, nonce, kHelloSize);
    b[8] = reply ? 1 : 0;
    std::memcpy(&b[12], version.c_str(), std::min<std::size_t>(version.size(), 11));
    return b;
}

short Clamp16(float v)
{
    return (short)std::lround(std::fmax(-32767.0f, std::fmin(32767.0f, std::isfinite(v) ? v : 0.0f)));
}

// 状态：8 claim(i8) 9 flags(1 隐藏, 2 有位置, 4 自动瞄准关) 10 claimId(2) 12 认领多久 ms(4) 16 位置(12) 28 怪物编号(2) 30 序号(2)
//       32 每种怪 4 字节：flags(1 在跑, 2 怒, 4 边走边转) 招式表 阶段 0
//       48 每种怪 4 字节：朝向(i16，0.01 度) 转速(i16，0.1 度/秒)
//       64 发出时间 ms(4) 68 回显的发出时间(4) 72 回显前停留 ms(2) 74 血量条数(1) 75 0
//       76 起每条血量 12 字节：怪物编号(2) 0(2) 当前(4) 最大(4)
//       124 每种怪 2 字节：边走边转时的动作编号
//       132 每种怪 12 字节：瞄准点（flags 8 = 有）
Bytes EncodeState(u32 nonce, const State& s)
{
    Bytes b = Head(kState, nonce, kStateSize);
    b[8] = (u8)(int8_t)(s.claim < -1 || s.claim >= kMaxKinds ? -1 : s.claim);
    b[9] = (s.hide ? 1 : 0) | (s.hasPos ? 2 : 0) | (s.aim ? 0 : 4);
    W16(&b[10], s.claimId);
    W32(&b[12], s.claimAgeMs);
    for (int i = 0; i < 3; ++i) Wf(&b[16 + i * 4], s.pos[i]);
    W16(&b[28], s.monType);
    W16(&b[30], s.seq);
    for (int k = 0; k < kMaxKinds; ++k) {
        const Drive& dr = s.drive[k];
        u8* d = &b[32 + k * 4];
        d[0] = (dr.on ? 1 : 0) | (dr.enraged ? 2 : 0) | (dr.steer ? 4 : 0) | (dr.hasTarget ? 8 : 0);
        d[1] = dr.table;
        d[2] = dr.phase;
        float yaw = std::fmod(std::isfinite(dr.yaw) ? dr.yaw : 0.0f, 360.0f);
        if (yaw > 180.0f) yaw -= 360.0f;
        if (yaw < -180.0f) yaw += 360.0f;
        W16(&b[48 + k * 4], (u16)Clamp16(yaw * 100.0f));
        W16(&b[50 + k * 4], (u16)Clamp16(dr.yawRate * 10.0f));
        W16(&b[124 + k * 2], dr.act);
        for (int i = 0; i < 3; ++i) Wf(&b[132 + k * 12 + i * 4], dr.target[i]);
    }
    W32(&b[64], s.sentMs);
    W32(&b[68], s.echoMs);
    W16(&b[72], s.holdMs);
    const int n = std::max(0, std::min(s.hpCount, kMaxHp));
    b[74] = (u8)n;
    for (int i = 0; i < n; ++i) {
        u8* d = &b[76 + i * 12];
        W16(d, s.hp[i].type);
        Wf(d + 4, s.hp[i].cur);
        Wf(d + 8, s.hp[i].max);
    }
    return b;
}

bool DecodeState(const u8* p, std::size_t n, State& s)
{
    if (n < kStateSize || p[3] != kState) return false;
    s = State();
    const int claim = (int)(int8_t)p[8];
    s.claim = claim >= 0 && claim < kMaxKinds ? claim : -1;
    s.hide = (p[9] & 1) != 0;
    s.hasPos = (p[9] & 2) != 0;
    s.aim = (p[9] & 4) == 0;
    s.claimId = R16(p + 10);
    s.claimAgeMs = R32(p + 12);
    for (int i = 0; i < 3; ++i) s.pos[i] = Rf(p + 16 + i * 4);
    s.monType = R16(p + 28);
    s.seq = R16(p + 30);
    for (int k = 0; k < kMaxKinds; ++k) {
        const u8* d = p + 32 + k * 4;
        s.drive[k].on = (d[0] & 1) != 0;
        s.drive[k].enraged = (d[0] & 2) != 0;
        s.drive[k].steer = (d[0] & 4) != 0;
        s.drive[k].table = d[1];
        s.drive[k].phase = d[2];
        s.drive[k].yaw = (short)R16(p + 48 + k * 4) / 100.0f;
        s.drive[k].yawRate = (short)R16(p + 50 + k * 4) / 10.0f;
        s.drive[k].act = R16(p + 124 + k * 2);
        s.drive[k].hasTarget = (d[0] & 8) != 0;
        for (int i = 0; i < 3; ++i) s.drive[k].target[i] = Rf(p + 132 + k * 12 + i * 4);
    }
    s.sentMs = R32(p + 64);
    s.echoMs = R32(p + 68);
    s.holdMs = R16(p + 72);
    s.hpCount = std::min<int>(p[74], kMaxHp);
    for (int i = 0; i < s.hpCount; ++i) {
        const u8* d = p + 76 + i * 12;
        s.hp[i].type = R16(d);
        s.hp[i].cur = Rf(d + 4);
        s.hp[i].max = Rf(d + 8);
    }
    return true;
}

// 操作：8 kind(i8) 9 flags(1 有镜头) 10 按键条数 12 序号(4) 16 手柄(4) 20 摇杆 x、y(各 2) 24 镜头朝向(4)
//       28 按住的键(32) 60 起每条按键 16 字节：编号(4) 手柄(4) 键数(1) 键(7)
Bytes EncodeInput(u32 nonce, const InputPacket& in)
{
    const std::size_t np = std::min<std::size_t>(in.presses.size(), kMaxPress);
    Bytes b = Head(kInput, nonce, kInputBase + np * kPressSize);
    b[8] = (u8)(int8_t)in.kind;
    b[9] = in.frame.hasCam ? 1 : 0;
    b[10] = (u8)np;
    W32(&b[12], in.seq);
    W32(&b[16], in.frame.held);
    W16(&b[20], (u16)Stick(in.frame.lx));
    W16(&b[22], (u16)Stick(in.frame.ly));
    Wf(&b[24], in.frame.camYaw);
    PutKeys(&b[28], in.frame.keys);
    const std::size_t first = in.presses.size() - np;   // 多了只带最近的
    for (std::size_t i = 0; i < np; ++i) {
        const auto& pr = in.presses[first + i];
        u8* d = &b[kInputBase + i * kPressSize];
        W32(d, pr.first);
        W32(d + 4, pr.second.pad);
        int nk = 0;
        for (int vk = 0; vk < 256 && nk < kPressKeys; ++vk)
            if (pr.second.keys.test(vk)) d[9 + nk++] = (u8)vk;
        d[8] = (u8)nk;
    }
    return b;
}

bool DecodeInput(const u8* p, std::size_t n, InputPacket& in)
{
    if (n < kInputBase || p[3] != kInput) return false;
    const std::size_t np = p[10];
    if (np > kMaxPress || n < kInputBase + np * kPressSize) return false;
    in = InputPacket();
    in.kind = (int)(int8_t)p[8];
    in.frame.hasCam = (p[9] & 1) != 0;
    in.seq = R32(p + 12);
    in.frame.held = R32(p + 16);
    in.frame.lx = (short)R16(p + 20) / 32767.0f;
    in.frame.ly = (short)R16(p + 22) / 32767.0f;
    in.frame.camYaw = Rf(p + 24);
    in.frame.keys = GetKeys(p + 28);
    for (std::size_t i = 0; i < np; ++i) {
        const u8* d = p + kInputBase + i * kPressSize;
        Press pr;
        pr.pad = R32(d + 4);
        const int nk = std::min<int>(d[8], kPressKeys);
        for (int k = 0; k < nk; ++k) pr.keys.set(d[9 + k]);
        in.presses.emplace_back(R32(d), pr);
    }
    return true;
}

// 设置：8 散列(4) 12 长度(4) 16 内容
Bytes EncodeConfig(u32 nonce, const std::string& text)
{
    Bytes b = Head(kConfig, nonce, 16 + text.size());
    W32(&b[8], Hash(text));
    W32(&b[12], (u32)text.size());
    std::memcpy(&b[16], text.data(), text.size());
    return b;
}

// 设置的一块：8 散列(4) 12 总长(4) 16 第几块(2) 18 共几块(2) 20 内容（最多 kCfgChunk）
Bytes EncodeCfgPart(u32 nonce, u32 hash, const std::string& text, int index)
{
    const std::size_t off = (std::size_t)index * kCfgChunk, size = std::min(kCfgChunk, text.size() - off);
    Bytes b = Head(kCfgPart, nonce, 20 + size);
    W32(&b[8], hash);
    W32(&b[12], (u32)text.size());
    W16(&b[16], (u16)index);
    W16(&b[18], (u16)Chunks(text.size()));
    std::memcpy(&b[20], text.data() + off, size);
    return b;
}

// 设置的确认：8 散列(4) 12 收到了哪几块(8，按位)
Bytes EncodeCfgAck(u32 nonce, u32 hash, u64 got)
{
    Bytes b = Head(kCfgAck, nonce, 20);
    W32(&b[8], hash);
    std::memcpy(&b[12], &got, 8);
    return b;
}

// 房间设置：8 项数 N(1) 9 房主优先级(1) 10 0(2) 12 自己的值 N×4
//           12+4N 起每项改动 16 字节：编号(4) 改的人(8) 值(4)
Bytes EncodeRoom(u32 nonce, const RoomPacket& r)
{
    Bytes b = Head(kRoom, nonce, 12 + kRoomVals * 20);
    b[8] = (u8)kRoomVals;
    b[9] = r.rank;
    for (int i = 0; i < kRoomVals; ++i) Wf(&b[12 + i * 4], r.base.v[i]);
    for (int i = 0; i < kRoomVals; ++i) {
        u8* d = &b[12 + kRoomVals * 4 + i * 16];
        W32(d, r.edit[i].stamp);
        std::memcpy(d + 4, &r.edit[i].author, 8);
        Wf(d + 12, r.edit[i].v);
    }
    return b;
}

bool DecodeRoom(const u8* p, std::size_t n, RoomPacket& r)
{
    if (n < 12 || p[3] != kRoom) return false;
    const std::size_t count = p[8];
    if (count < (std::size_t)kRoomVals || n < 12 + count * 20) return false;
    r = RoomPacket();
    r.rank = p[9];
    for (int i = 0; i < kRoomVals; ++i) r.base.v[i] = Rf(p + 12 + i * 4);
    for (int i = 0; i < kRoomVals; ++i) {
        const u8* d = p + 12 + count * 4 + i * 16;
        r.edit[i].stamp = R32(d);
        std::memcpy(&r.edit[i].author, d + 4, 8);
        r.edit[i].v = Rf(d + 12);
    }
    return true;
}

bool RoomNewer(const RoomEdit& a, const RoomEdit& b)
{
    if (!a.stamp) return false;
    return a.stamp > b.stamp || (a.stamp == b.stamp && a.author < b.author);
}

// ---------------------------------------------------------------------------

Node::Node(Env env, u32 nonce, std::string version) : env_(std::move(env)), nonce_(nonce), version_(std::move(version))
{
    RoomChanged();
}

void Node::RoomChanged()
{
    const Bytes b = EncodeRoom(0, room_);
    roomHash_ = Hash(std::string(b.begin(), b.end()));
}

void Node::SetRoomBase(const Room& base, int rank)
{
    const u8 r = (u8)std::max(0, std::min(rank, 255));
    if (r == room_.rank && std::memcmp(&base, &room_.base, sizeof(Room)) == 0) return;
    room_.base = base;
    room_.rank = r;
    RoomChanged();
}

void Node::EditRoom(unsigned mask, const Room& vals)
{
    bool peers = false;   // 房间里没别人：不算房间的改动（不然会带进下一个房间）
    for (const auto& kv : links_) peers |= kv.second.linked && kv.second.haveRoom;
    if (!peers) return;
    bool changed = false;
    for (int i = 0; i < kRoomVals; ++i) {
        if (!(mask & (1u << i))) continue;
        room_.edit[i] = RoomEdit{++roomStamp_, self_, vals.v[i]};
        changed = true;
    }
    if (changed) RoomChanged();
}

// 对方知道的改动里比我新的，照它的（改动会跟着我发出去的房间设置再传给别人）
void Node::AdoptRoom(const RoomPacket& r)
{
    bool changed = false;
    for (int i = 0; i < kRoomVals; ++i) {
        roomStamp_ = std::max(roomStamp_, r.edit[i].stamp);
        if (RoomNewer(r.edit[i], room_.edit[i])) {
            room_.edit[i] = r.edit[i];
            changed = true;
        }
    }
    if (changed) RoomChanged();
}

RoomView Node::RoomNow() const
{
    RoomView v;
    // 房主：自己和连通的、发过房间设置的人里优先级最高的，同级按 SteamID 小的
    u64 host = self_;
    int hostRank = room_.rank;
    const Room* hostBase = &room_.base;
    for (const auto& kv : links_) {
        const Link& l = kv.second;
        if (!l.linked || !l.haveRoom) continue;
        v.active = true;
        if (l.room.rank > hostRank || (l.room.rank == hostRank && kv.first < host)) {
            host = kv.first;
            hostRank = l.room.rank;
            hostBase = &l.room.base;
        }
    }
    if (!v.active) {
        v.vals = room_.base;
        return v;
    }
    for (int i = 0; i < kRoomVals; ++i) {
        const RoomEdit& e = room_.edit[i];
        if (e.stamp) {
            v.vals.v[i] = e.v;
            v.from[i] = e.author == self_ ? 0 : e.author;
            v.stamp[i] = e.stamp;
        } else {
            v.vals.v[i] = hostBase->v[i];
            v.from[i] = host == self_ ? 0 : host;
        }
    }
    return v;
}

void Node::Logf(const char* fmt, ...)
{
    if (!env_.log) return;
    char buf[600];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    env_.log(buf);
}

std::string Node::Name(u64 peer)
{
    if (env_.name) return env_.name(peer);
    char b[24];
    std::snprintf(b, sizeof(b), "%llX", (unsigned long long)peer);
    return b;
}

Node::Link& Node::Get(u64 peer, u64 nowUs)
{
    auto it = links_.find(peer);
    if (it == links_.end()) {
        it = links_.emplace(peer, Link{}).first;
        it->second.lastHelloUs = 0;
        (void)nowUs;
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

// 对方换了随机数：插件重启过，收到的编号、设置都从头算，我方的设置要重发
void Node::Restarted(Link& l, u32 nonce, u64 peer)
{
    if (l.nonce && l.nonce != nonce) Logf("联机：%s 的插件已重启", Name(peer).c_str());
    l.nonce = nonce;
    l.inSeq = 0;
    l.inPress = 0;
    l.haveState = false;
    l.haveSeq = false;
    l.peerSentMs = 0;
    l.cfgHash = 0;
    l.haveConfig = false;
    l.sentCfg = 0;
    l.cfgSentUs = 0;
    l.cfgOut = 0;
    l.cfgAcked = 0;
    l.cfgIn = 0;
    l.cfgInGot = 0;
    l.cfgInBuf.clear();
    l.haveRoom = false;
    l.sentRoom = 0;
}

void Node::GotConfig(Link& l, u64 from, const std::string& text)
{
    const u32 h = Hash(text);
    if (l.haveConfig && l.cfgHash == h) return;
    l.cfgHash = h;
    l.haveConfig = true;
    Logf("联机：收到 %s 的设置（%u 字节）", Name(from).c_str(), (unsigned)text.size());
    if (env_.config) env_.config(from, text);
}

// 设置：没确认的块一轮一轮重发，隔一个往返多一点（太快的话确认还在路上就又重发了）
void Node::SendConfig(u64 peer, Link& l, u64 nowUs)
{
    const int count = Chunks(cfgText_.size());
    if (count > kCfgMaxChunks) {
        if (env_.send(peer, EncodeConfig(nonce_, cfgText_), true)) {
            l.sentCfg = cfgHash_;
            l.cfgSentUs = nowUs;
        } else {
            ++l.txFail;
        }
        return;
    }
    if (l.cfgOut != cfgHash_) {
        if (l.cfgSentUs && nowUs - l.cfgSentUs < kCfgGapUs) return;   // 刚开始发过一份：等一会儿发最新的
        l.cfgOut = cfgHash_;
        l.cfgAcked = 0;
        l.cfgRoundUs = 0;
        l.cfgSentUs = nowUs;
    }
    const u64 all = AllBits(count);
    if ((l.cfgAcked & all) == all) {
        l.sentCfg = cfgHash_;
        return;
    }
    if (nowUs < l.cfgRoundUs) return;
    for (int i = 0; i < count; ++i)
        if (!((l.cfgAcked >> i) & 1) && !env_.send(peer, EncodeCfgPart(nonce_, cfgHash_, cfgText_, i), false)) ++l.txFail;
    const int rtt = l.rttAvg >= 0 ? l.rttAvg : 300;
    l.cfgRoundUs = nowUs + (u64)std::min(1500, std::max(150, rtt * 3 / 2 + 50)) * 1000;
}

void Node::SendHello(u64 peer, Link& l, bool reply, u64 nowUs)
{
    if (!env_.send(peer, EncodeHello(nonce_, reply, version_), true)) ++l.txFail;
    l.lastHelloUs = nowUs;
    if (!reply) ++l.hellos;
}

void Node::OnPacket(u64 from, const u8* p, std::size_t n, u64 nowUs)
{
    Link& l = Get(from, nowUs);
    if (n < kHead || R16(p) != kMagic) {
        if (!l.badLogged) { l.badLogged = true; Logf("联机：收到 %s 的无效数据（%u 字节）", Name(from).c_str(), (unsigned)n); }
        return;
    }
    if (p[2] != kProto) {
        if (!l.badLogged) {
            l.badLogged = true;
            Logf("联机：%s 的插件协议版本是 %u（本机 %u），不兼容", Name(from).c_str(), p[2], kProto);
        }
        return;
    }
    const u32 nonce = R32(p + 4);
    if (nonce != l.nonce) Restarted(l, nonce, from);
    l.lastRxUs = nowUs;
    if (!l.linked) {
        l.linked = true;
        l.linkedUs = nowUs;
        Logf("联机：与 %s 已连通", Name(from).c_str());
    }

    switch (p[3]) {
    case kHello: {
        if (n < kHelloSize) return;
        char ver[13] = {};
        std::memcpy(ver, p + 12, 12);
        if (l.version != ver) {
            l.version = ver;
            Logf("联机：%s 的插件版本 %s", Name(from).c_str(), ver);
        }
        if (!p[8]) SendHello(from, l, true, nowUs);
        break;
    }
    case kState: {
        State s;
        if (!DecodeState(p, n, s)) return;
        // 序号：晚到的旧包不用（新的已经到了）
        if (l.haveSeq) {
            const u16 d = (u16)(s.seq - l.lastSeq);
            if (d == 0 || d >= 0x8000) break;
            l.seqWant += d;
        } else {
            l.seqWant += 1;
        }
        l.seqGot += 1;
        l.lastSeq = s.seq;
        l.haveSeq = true;
        if (s.claim >= 0) {
            const u64 age = (u64)s.claimAgeMs * 1000;
            const u64 est = nowUs > age ? nowUs - age : 0;
            // 同一次认领：取最早的估计（越晚到的包，网络延迟算进去越多）
            const bool same = l.haveState && l.st.claim == s.claim && l.st.claimId == s.claimId;
            l.claimStartUs = same ? std::min(l.claimStartUs, est) : est;
        }
        if (!l.haveState || l.st.claim != s.claim || l.st.claimId != s.claimId)
            Logf("联机：%s %s", Name(from).c_str(), s.claim >= 0 ? ("认领种类 " + std::to_string(s.claim)).c_str() : "未在操控");
        // 往返：对方回显的是我方某个包的发出时间，减掉它在对方那里停留的时间
        if (s.echoMs) {
            const u32 nowMs = (u32)(nowUs / 1000);
            const int rtt = (int)(nowMs - s.echoMs) - (int)s.holdMs;
            if (rtt >= 0 && rtt < 10000) {
                l.rttSum += rtt;
                ++l.rttN;
                l.rttMax = std::max(l.rttMax, rtt);
                l.rttAvg = l.rttAvg < 0 ? rtt : (l.rttAvg * 7 + rtt) / 8;
            }
        }
        l.peerSentMs = s.sentMs;
        l.peerSentRxUs = nowUs;
        l.st = s;
        l.haveState = true;
        l.stateRxUs = nowUs;
        break;
    }
    case kInput: {
        InputPacket in;
        if (!DecodeInput(p, n, in)) return;
        if (in.seq <= l.inSeq) return;   // 晚到的旧包：里面的按键新包里也有
        l.inSeq = in.seq;
        std::sort(in.presses.begin(), in.presses.end(),
                  [](const std::pair<u32, Press>& a, const std::pair<u32, Press>& b) { return a.first < b.first; });
        std::vector<Press> fresh;
        for (const auto& pr : in.presses)
            if (pr.first > l.inPress) {
                fresh.push_back(pr.second);
                l.inPress = pr.first;
            }
        if (env_.input) env_.input(from, in.kind, in.frame, fresh);
        break;
    }
    case kConfig: {
        if (n < 16) return;
        const u32 len = R32(p + 12);
        if (n < 16 + (std::size_t)len) return;
        const std::string text(reinterpret_cast<const char*>(p + 16), len);
        if (Hash(text) != R32(p + 8)) return;
        GotConfig(l, from, text);
        break;
    }
    case kCfgPart: {
        if (n < 20) return;
        const u32 hash = R32(p + 8), len = R32(p + 12);
        const int index = R16(p + 16), count = R16(p + 18);
        if (!len || count < 1 || count > kCfgMaxChunks || index >= count || count != Chunks(len)) return;
        const std::size_t off = (std::size_t)index * kCfgChunk, size = std::min<std::size_t>(kCfgChunk, len - off);
        if (n < 20 + size) return;
        // 已经收全了（确认丢了，对方还在重发）：再确认一次
        if (l.haveConfig && l.cfgHash == hash) {
            env_.send(from, EncodeCfgAck(nonce_, hash, AllBits(count)), false);
            return;
        }
        if (l.cfgIn != hash || l.cfgInLen != len) {   // 新的一份：从头收
            l.cfgIn = hash;
            l.cfgInLen = len;
            l.cfgInGot = 0;
            l.cfgInBuf.assign(len, '\0');
        }
        std::memcpy(&l.cfgInBuf[off], p + 20, size);
        l.cfgInGot |= 1ull << index;
        env_.send(from, EncodeCfgAck(nonce_, hash, l.cfgInGot), false);
        if (l.cfgInGot != AllBits(count)) return;
        std::string text;
        text.swap(l.cfgInBuf);
        l.cfgIn = 0;
        l.cfgInLen = 0;
        l.cfgInGot = 0;
        if (Hash(text) == hash) GotConfig(l, from, text);
        break;
    }
    case kCfgAck: {
        if (n < 20) return;
        if (R32(p + 8) == l.cfgOut) l.cfgAcked |= R64(p + 12);
        break;
    }
    case kRoom: {
        RoomPacket r;
        if (!DecodeRoom(p, n, r)) return;
        if (!l.haveRoom) Logf("联机：收到 %s 的房间设置", Name(from).c_str());
        l.room = r;
        l.haveRoom = true;
        AdoptRoom(r);
        break;
    }
    default:
        break;
    }
}

void Node::SetLocal(const State& s, u64 claimStartUs)
{
    if (s.claim != local_.claim || s.claimId != local_.claimId) stateDirty_ = true;
    local_ = s;
    claimStartUs_ = claimStartUs;
}

void Node::SetInput(int kind, const Frame& f, const std::vector<Press>& fresh, u64 nowUs)
{
    if (kind != inKind_) ring_.clear();
    inKind_ = kind;
    inFrame_ = f;
    if (kind < 0) return;
    for (const Press& p : fresh) ring_.push_back({++pressId_, p, nowUs});
    while (ring_.size() > (std::size_t)kMaxPress) ring_.erase(ring_.begin());
}

void Node::SetConfig(const std::string& text)
{
    cfgText_ = text;
    cfgHash_ = Hash(text);
}

void Node::SendState(bool reliable, u64 nowUs)
{
    State s = local_;
    s.claimAgeMs = s.claim >= 0 && nowUs > claimStartUs_ ? (u32)std::min<u64>((nowUs - claimStartUs_) / 1000, 0xFFFFFFFFu) : 0;
    s.seq = ++stateSeq_;
    s.sentMs = (u32)(nowUs / 1000);
    if (!s.sentMs) s.sentMs = 1;
    for (auto& kv : links_) {
        Link& l = kv.second;
        if (!l.linked) continue;
        s.echoMs = l.peerSentMs;
        s.holdMs = l.peerSentMs ? (u16)std::min<u64>((nowUs - l.peerSentRxUs) / 1000, 60000) : 0;
        if (!env_.send(kv.first, EncodeState(nonce_, s), reliable)) ++l.txFail;
    }
}

void Node::Update(u64 nowUs)
{
    for (auto& kv : links_) {
        Link& l = kv.second;
        if (l.linked && nowUs - std::max(l.lastRxUs, l.linkedUs) > kDropUs) {
            l.linked = false;
            l.hellos = 0;
            l.helloLogged = false;
            l.sentCfg = 0;
            l.cfgOut = 0;
            l.cfgAcked = 0;
            l.sentRoom = 0;
            Logf("联机：%s 已 15 秒没有数据，重新握手", Name(kv.first).c_str());
        }
        if (l.linked) {
            if (!l.statsFromUs) l.statsFromUs = nowUs;
            if (nowUs - l.statsFromUs >= 30000000) {
                if (l.seqWant)
                    Logf("联机：与 %s 往返 平均 %d ms、最大 %d ms，状态包丢 %.1f%%（30 秒，收 %u 个）", Name(kv.first).c_str(),
                         l.rttN ? (int)(l.rttSum / l.rttN) : -1, l.rttN ? l.rttMax : -1,
                         l.seqWant > l.seqGot ? 100.0 * (l.seqWant - l.seqGot) / l.seqWant : 0.0, l.seqGot);
                l.statsFromUs = nowUs;
                l.rttSum = 0;
                l.rttN = l.rttMax = 0;
                l.seqGot = l.seqWant = 0;
            }
        }
        if (l.member && !l.linked) {
            const u64 every = l.hellos < 15 ? 2000000 : 30000000;
            if (l.hellos == 0 || nowUs - l.lastHelloUs >= every) {
                if (!l.helloLogged) {
                    l.helloLogged = true;
                    Logf("联机：向 %s 发送握手", Name(kv.first).c_str());
                }
                SendHello(kv.first, l, false, nowUs);
                if (l.hellos == 15)
                    Logf("联机：%s 30 秒没有回应握手（对方没装插件、插件不是同一版或联机未就绪）", Name(kv.first).c_str());
            }
        }
        // 设置：连通了就发给对方，不等开始操控（对方重启过就重发）。任务外丢包少，进任务之前就到了；
        // 任务里丢包一半时，二十多 KB 的可靠包一两分钟都发不完（12-07 三人联机，队友开始操控后设置一直没到，
        // 跑着那只怪 AI 的房主就一直不接手）
        if (l.linked && !cfgText_.empty() && l.sentCfg != cfgHash_) SendConfig(kv.first, l, nowUs);
    }

    // 房间设置：房间里没有别的装了插件的人了，改动清掉（下一个房间从房主的值开始）
    bool roomPeers = false;
    for (const auto& kv : links_) roomPeers |= kv.second.linked && kv.second.haveRoom;
    if (!roomPeers && roomPeers_) {
        bool had = false;
        for (RoomEdit& e : room_.edit) {
            had |= e.stamp != 0;
            e = RoomEdit();
        }
        if (had) {
            RoomChanged();
            Logf("联机：房间里已没有其他装了插件的玩家，房间设置的改动已清除");
        }
    }
    roomPeers_ = roomPeers;
    // 变了才发（对方重启、断开重连后重发）
    for (auto& kv : links_) {
        Link& l = kv.second;
        if (!l.linked || l.sentRoom == roomHash_) continue;
        if (env_.send(kv.first, EncodeRoom(nonce_, room_), true)) l.sentRoom = roomHash_;
        else ++l.txFail;
    }

    if (stateDirty_ || nowUs >= nextStateUs_) {
        SendState(stateDirty_, nowUs);
        stateDirty_ = false;
        nextStateUs_ = nowUs + kStateUs;
    }

    if (inKind_ >= 0 && nowUs >= nextInputUs_) {
        while (!ring_.empty() && nowUs - ring_.front().atUs > kPressKeepUs) ring_.erase(ring_.begin());
        InputPacket in;
        in.kind = inKind_;
        in.seq = ++inSeq_;
        in.frame = inFrame_;
        for (const Sent& s : ring_) in.presses.emplace_back(s.id, s.p);
        const Bytes b = EncodeInput(nonce_, in);
        for (auto& kv : links_)
            if (kv.second.linked && !env_.send(kv.first, b, false)) ++kv.second.txFail;
        nextInputUs_ = nowUs + kInputUs;
    }
}

std::vector<PeerView> Node::Peers(u64 nowUs) const
{
    std::vector<PeerView> out;
    for (const auto& kv : links_) {
        const Link& l = kv.second;
        if (!l.linked && !l.lastRxUs) continue;
        PeerView v;
        v.id = kv.first;
        v.present = l.linked && nowUs - l.lastRxUs <= kPresentUs;
        v.version = l.version;
        v.haveState = l.haveState;
        v.st = l.st;
        v.claimStartUs = l.claimStartUs;
        v.haveConfig = l.haveConfig;
        v.stateRxUs = l.stateRxUs;
        v.rttMs = l.rttAvg;
        out.push_back(v);
    }
    return out;
}

// 先找最早开始的，和它相差不到 0.3 秒的里取 SteamID 最小的。不能两两比（A 比 B 早不到 0.3 秒、B 比 C 早不到 0.3 秒、
// A 比 C 早超过 0.3 秒时成环），那样结果跟比较顺序有关，几台各算各的会不一致
u64 Owner(int kind, u64 self, int localKind, u64 localStartUs, const std::vector<PeerView>& peers)
{
    if (kind < 0) return 0;
    std::vector<std::pair<u64, u64>> cand;   // （开始时间, SteamID）
    if (localKind == kind) cand.emplace_back(localStartUs, self);
    for (const PeerView& p : peers)
        if (p.present && p.haveState && p.st.claim == kind) cand.emplace_back(p.claimStartUs, p.id);
    if (cand.empty()) return 0;
    u64 first = cand[0].first;
    for (const auto& c : cand) first = std::min(first, c.first);
    u64 best = 0;
    for (const auto& c : cand)
        if (c.first <= first + kTieUs && (!best || c.second < best)) best = c.second;
    return best;
}

} // namespace link
