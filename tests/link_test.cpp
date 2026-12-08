// 联机操控的协议：几个节点接一条模拟网络（单程 20 ms、不可靠包丢 20%、偶尔乱序），
// 看握手、认领、抢同一只、操作和按键（不丢不重）、设置、插件重启、掉线这些对不对
#include "../src/feed.h"
#include "../src/link.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <queue>
#include <string>
#include <vector>

static int g_fail = 0;
#define CHECK(c, ...) do { if (c) { std::printf("  ok   "); } else { std::printf("  FAIL "); ++g_fail; } std::printf(__VA_ARGS__); std::printf("\n"); } while (0)

using link::u32;
using link::u64;

namespace {

struct Packet {
    u64 at, from, to;
    link::Bytes data;
    bool operator<(const Packet& o) const { return at > o.at; }
};

struct Got {
    int packets = 0;
    int kind = -1;
    link::Frame last;
    std::vector<link::Press> presses;
    std::vector<std::string> configs;
};

struct Sim {
    u64 now = 1000000;
    std::priority_queue<Packet> q;
    u32 rng = 12345;
    double loss = 0.2;
    u64 oneWayUs = 20000;
    std::set<u64> cut;                    // 这些节点发出的全丢
    std::map<u64, std::vector<std::string>> logs;
    std::map<u64, std::unique_ptr<link::Node>> nodes;
    std::map<u64, std::map<u64, Got>> got;   // 收的节点 → 发的节点 → 收到的

    double Rand() { rng = rng * 1103515245u + 12345u; return ((rng >> 8) & 0xFFFF) / 65536.0; }

    link::Env EnvFor(u64 self)
    {
        link::Env e;
        e.send = [this, self](u64 to, const link::Bytes& d, bool reliable) {
            if (cut.count(self)) return true;
            if (!reliable && Rand() < loss) return true;
            u64 delay = oneWayUs + static_cast<u64>(Rand() * 3000);
            if (!reliable && Rand() < 0.02) delay += 25000;   // 晚到，造成乱序
            q.push(Packet{now + delay, self, to, d});
            return true;
        };
        e.name = [](u64 id) { return std::string(id == 1 ? "甲" : id == 2 ? "乙" : "丙"); };
        e.log = [this, self](const std::string& s) { logs[self].push_back(s); };
        e.input = [this, self](u64 peer, int kind, const link::Frame& f, const std::vector<link::Press>& fresh) {
            Got& g = got[self][peer];
            ++g.packets;
            g.kind = kind;
            g.last = f;
            g.presses.insert(g.presses.end(), fresh.begin(), fresh.end());
        };
        e.config = [this, self](u64 peer, const std::string& text) { got[self][peer].configs.push_back(text); };
        return e;
    }

    void Add(u64 id, u32 nonce) { nodes[id].reset(new link::Node(EnvFor(id), nonce, "2.0")); }

    void Members()
    {
        for (auto& kv : nodes) {
            std::set<u64> m;
            for (auto& o : nodes)
                if (o.first != kv.first) m.insert(o.first);
            kv.second->SetMembers(m, now);
        }
    }

    void Step()
    {
        while (!q.empty() && q.top().at <= now) {
            Packet p = q.top();
            q.pop();
            auto it = nodes.find(p.to);
            if (it != nodes.end()) it->second->OnPacket(p.from, p.data.data(), p.data.size(), now);
        }
        for (auto& kv : nodes) kv.second->Update(now);
    }

    void Run(u64 us)
    {
        const u64 end = now + us;
        for (; now < end; now += 1000) Step();
    }

    link::PeerView View(u64 at, u64 peer)
    {
        for (const auto& v : nodes[at]->Peers(now))
            if (v.id == peer) return v;
        return link::PeerView();
    }

    int Count(u64 node, const char* needle)
    {
        int n = 0;
        for (const auto& s : logs[node]) n += s.find(needle) != std::string::npos ? 1 : 0;
        return n;
    }
};

link::State Claim(int kind, link::u16 id)
{
    link::State s;
    s.claim = kind;
    s.claimId = id;
    s.monType = kind == 1 ? 92 : 101;
    s.hide = true;
    s.hasPos = true;
    s.pos[0] = 100;
    s.pos[1] = 20;
    s.pos[2] = -300;
    return s;
}

} // namespace

int main()
{
    std::printf("== 编码\n");
    {
        link::State s = Claim(1, 7);
        s.claimAgeMs = 12345;
        s.drive[0].on = true;
        s.drive[0].enraged = true;
        s.drive[0].table = 2;
        s.drive[0].phase = 3;
        const link::Bytes b = link::EncodeState(42, s);
        link::State r;
        CHECK(link::DecodeState(b.data(), b.size(), r) && r.claim == 1 && r.claimId == 7 && r.claimAgeMs == 12345 &&
                  r.monType == 92 && r.hide && r.hasPos && r.pos[2] == -300 && r.drive[0].on && r.drive[0].enraged &&
                  r.drive[0].table == 2 && r.drive[0].phase == 3 && !r.drive[1].on,
              "状态来回一致");
        link::State none;
        const link::Bytes b2 = link::EncodeState(42, none);
        CHECK(link::DecodeState(b2.data(), b2.size(), r) && r.claim == -1, "没在操控的状态");

        link::InputPacket in;
        in.kind = 1;
        in.seq = 99;
        in.frame.held = 0x1234 | (1u << 17);
        in.frame.lx = -0.5f;
        in.frame.ly = 1.0f;
        in.frame.keys.set('W');
        in.frame.keys.set(0x10);
        in.frame.hasCam = true;
        in.frame.camYaw = -123.5f;
        for (u32 i = 1; i <= 10; ++i) {
            link::Press p;
            p.pad = i;
            p.keys.set(0x01);
            p.keys.set('A' + i);
            in.presses.emplace_back(i, p);
        }
        const link::Bytes ib = link::EncodeInput(42, in);
        link::InputPacket ir;
        CHECK(link::DecodeInput(ib.data(), ib.size(), ir), "操作包能解开（%zu 字节）", ib.size());
        CHECK(ir.kind == 1 && ir.seq == 99 && ir.frame.held == in.frame.held && std::fabs(ir.frame.lx + 0.5f) < 1e-3f &&
                  ir.frame.ly == 1.0f && ir.frame.keys.test('W') && ir.frame.keys.test(0x10) && ir.frame.keys.count() == 2 &&
                  ir.frame.hasCam && ir.frame.camYaw == -123.5f,
              "按住的键、摇杆、镜头来回一致");
        CHECK(ir.presses.size() == 8 && ir.presses.front().first == 3 && ir.presses.back().first == 10 &&
                  ir.presses.back().second.pad == 10 && ir.presses.back().second.keys.test(0x01) &&
                  ir.presses.back().second.keys.test('A' + 10),
              "按键超过 8 条只带最近 8 条");
        link::Press many;
        for (int vk = 0x41; vk < 0x41 + 9; ++vk) many.keys.set(vk);
        link::InputPacket m1;
        m1.presses.emplace_back(1, many);
        const link::Bytes mb = link::EncodeInput(1, m1);
        link::InputPacket m2;
        CHECK(link::DecodeInput(mb.data(), mb.size(), m2) && m2.presses[0].second.keys.count() == (std::size_t)link::kPressKeys,
              "一次按键最多带 %d 个键", link::kPressKeys);
        link::Bytes bad = ib;
        bad[10] = 9;
        CHECK(!link::DecodeInput(bad.data(), bad.size(), ir), "按键条数不对的包不收");
    }

    std::printf("== 握手、认领\n");
    {
        Sim sim;
        sim.Add(1, 111);
        sim.Add(2, 222);
        sim.Members();
        sim.Run(3000000);
        CHECK(sim.nodes[1]->Linked() == 1 && sim.nodes[2]->Linked() == 1, "两边连通");
        CHECK(sim.View(1, 2).present && sim.View(1, 2).version == "2.0", "甲看得到乙和它的版本");

        sim.nodes[2]->SetLocal(Claim(1, 1), sim.now);
        sim.Run(1500000);
        link::PeerView v = sim.View(1, 2);
        CHECK(v.haveState && v.st.claim == 1 && v.st.monType == 92 && v.st.hide && v.st.pos[0] == 100, "甲收到乙认领金狮子");
        const long long skew = (long long)v.claimStartUs - (long long)(sim.now - 1500000);
        CHECK(skew >= 0 && skew < 40000, "认领开始时间换算到甲的钟上（差 %lld us）", skew);
        CHECK(link::Owner(1, 1, -1, 0, sim.nodes[1]->Peers(sim.now)) == 2 && link::Owner(0, 1, -1, 0, sim.nodes[1]->Peers(sim.now)) == 0,
              "甲算出金狮子归乙，黑龙没人");

        // 甲后认领金狮子：两边都算出归乙
        const u64 aStart = sim.now;
        sim.nodes[1]->SetLocal(Claim(1, 1), aStart);
        sim.Run(500000);
        const u64 bStart = sim.View(1, 2).claimStartUs;
        CHECK(link::Owner(1, 1, 1, aStart, sim.nodes[1]->Peers(sim.now)) == 2, "甲后认领：甲这边算归乙");
        CHECK(link::Owner(1, 2, 1, bStart, sim.nodes[2]->Peers(sim.now)) == 2, "乙这边也算归乙");
        (void)bStart;

        // 同时认领黑龙：都算归 SteamID 小的甲
        const u64 t = sim.now;
        sim.nodes[1]->SetLocal(Claim(0, 2), t);
        sim.nodes[2]->SetLocal(Claim(0, 2), t + 100000);
        sim.Run(500000);
        CHECK(link::Owner(0, 1, 0, t, sim.nodes[1]->Peers(sim.now)) == 1, "同时认领：甲这边算归甲");
        CHECK(link::Owner(0, 2, 0, t + 100000, sim.nodes[2]->Peers(sim.now)) == 1, "乙这边也算归甲");

        // 乙掉线：3 秒后它的认领不作数
        sim.nodes[2]->SetLocal(Claim(1, 3), sim.now);
        sim.Run(300000);
        sim.cut.insert(2);
        sim.Run(3500000);
        CHECK(!sim.View(1, 2).present && link::Owner(1, 1, -1, 0, sim.nodes[1]->Peers(sim.now)) == 0, "乙掉线 3 秒：金狮子没人了");
        sim.cut.clear();
        sim.Run(1000000);
        CHECK(sim.View(1, 2).present && link::Owner(1, 1, -1, 0, sim.nodes[1]->Peers(sim.now)) == 2, "乙恢复：金狮子又归乙");
    }

    std::printf("== 操作、按键\n");
    {
        Sim sim;
        sim.Add(1, 111);
        sim.Add(2, 222);
        sim.Members();
        sim.Run(3000000);
        sim.nodes[2]->SetLocal(Claim(1, 1), sim.now);
        // 乙按 10 秒：每 16 ms 一帧，每 0.3 秒按一次（编号写在手柄位里），中间有一段连按
        u32 sent = 0;
        u64 nextFrame = sim.now, nextPress = sim.now;
        const u64 end = sim.now + 10000000;
        for (; sim.now < end; sim.now += 1000) {
            if (sim.now >= nextFrame) {
                link::Frame f;
                f.held = 0x1000;
                f.lx = 0.7f;
                f.keys.set(0x10);
                f.hasCam = true;
                f.camYaw = (float)(sim.now / 1000 % 360);
                std::vector<link::Press> fresh;
                const bool burst = sim.now > end - 3000000 && sim.now < end - 2900000;
                if (sim.now >= nextPress || burst) {
                    link::Press p;
                    p.pad = ++sent;
                    p.keys.set(0x01);
                    fresh.push_back(p);
                    nextPress = sim.now + 300000;
                }
                sim.nodes[2]->SetInput(1, f, fresh, sim.now);
                nextFrame += 16000;
            }
            sim.Step();
        }
        sim.nodes[2]->SetInput(-1, link::Frame(), {}, sim.now);
        sim.Run(500000);
        const Got& g = sim.got[1][2];
        bool inOrder = g.presses.size() == sent;
        for (std::size_t i = 0; inOrder && i < g.presses.size(); ++i) inOrder = g.presses[i].pad == i + 1 && g.presses[i].keys.test(0x01);
        CHECK(inOrder, "丢 20%% 的情况下 %u 次按键一次不少、不重、按顺序（收到 %zu 次）", sent, g.presses.size());
        CHECK(g.packets > 400 && g.kind == 1 && g.last.held == 0x1000 && std::fabs(g.last.lx - 0.7f) < 1e-3f && g.last.keys.test(0x10) &&
                  g.last.hasCam,
              "按住的状态跟着到（收到 %d 包）", g.packets);
        const int packetsAfter = g.packets;
        sim.Run(1000000);
        CHECK(sim.got[1][2].packets == packetsAfter, "不在操控就不发操作包");
        CHECK(sim.got[2][1].packets == 0, "甲没在操控，没发");
    }

    std::printf("== 设置、重启\n");
    {
        Sim sim;
        sim.Add(1, 111);
        sim.Add(2, 222);
        sim.Members();
        sim.Run(3000000);
        std::string big(9000, 'x');
        big += "[RajangMoves]";
        sim.nodes[2]->SetConfig(big);
        sim.Run(500000);
        CHECK(sim.got[1][2].configs.size() == 1 && sim.got[1][2].configs[0] == big && sim.View(1, 2).haveConfig,
              "连通了就发设置，不等开始操控（%zu 字节）", big.size());
        sim.nodes[2]->SetLocal(Claim(1, 1), sim.now);
        sim.Run(1500000);
        CHECK(sim.got[1][2].configs.size() == 1, "开始操控、没改：不重发");
        sim.nodes[2]->SetConfig(big + "改");
        sim.Run(500000);
        CHECK(sim.got[1][2].configs.size() == 2, "改了再发");
        sim.nodes[2]->SetConfig(big + "改2");
        sim.Run(100000);
        sim.nodes[2]->SetConfig(big + "改3");
        sim.Run(300000);
        CHECK(sim.got[1][2].configs.size() == 2, "连着改：1 秒内不重发");
        sim.Run(1000000);
        CHECK(sim.got[1][2].configs.size() == 3 && sim.got[1][2].configs.back() == big + "改3", "1 秒后发最新的一份");

        // 乙重启（换随机数）：甲那边的按键编号、设置从头算
        sim.nodes[2].reset(new link::Node(sim.EnvFor(2), 333, "2.0"));
        sim.Members();
        sim.nodes[2]->SetConfig(big);
        sim.nodes[2]->SetLocal(Claim(1, 1), sim.now);
        sim.Run(2500000);
        CHECK(sim.Count(1, "插件已重启") == 1, "甲记下乙重启");
        CHECK(sim.got[1][2].configs.size() == 4, "重启后设置重发");
        const std::size_t before = sim.got[1][2].presses.size();
        link::Press p;
        p.pad = 77;
        for (int i = 0; i < 30; ++i) {
            sim.nodes[2]->SetInput(1, link::Frame(), i == 0 ? std::vector<link::Press>{p} : std::vector<link::Press>{}, sim.now);
            sim.Run(16000);
        }
        CHECK(sim.got[1][2].presses.size() == before + 1 && sim.got[1][2].presses.back().pad == 77, "重启后编号从 1 起的按键照收");
        // 甲也重启：乙要把设置重发给新的甲
        sim.nodes[1].reset(new link::Node(sim.EnvFor(1), 444, "2.0"));
        sim.got[1].clear();
        sim.Members();
        sim.Run(3000000);
        CHECK(sim.got[1][2].configs.size() == 1, "甲重启后乙重发设置");
    }

    std::printf("== 版本不兼容\n");
    {
        Sim sim;
        sim.Add(1, 111);
        link::Bytes b = link::EncodeHello(5, false, "9.9.9");
        b[2] = link::kProto + 1;
        sim.nodes[1]->OnPacket(9, b.data(), b.size(), sim.now);
        CHECK(sim.Count(1, "不兼容") == 1 && sim.nodes[1]->Linked() == 0, "协议版本不同：记一笔，不连");
    }

    std::printf("== 朝向、血量、往返\n");
    {
        link::State s = Claim(0, 3);
        s.drive[1].on = true;
        s.drive[1].steer = true;
        s.drive[1].yaw = -123.45f;
        s.drive[1].yawRate = 87.6f;
        s.drive[0].yaw = 359.0f;   // 换算到 -180..180
        s.drive[1].act = 349;
        s.drive[1].hasTarget = true;
        s.drive[1].target[0] = 1263.5f;
        s.drive[1].target[1] = 20.25f;
        s.drive[1].target[2] = -5713.0f;
        s.hpCount = 2;
        s.hp[0] = {101, 13797.5f, 114972.0f};
        s.hp[1] = {92, 0.0f, 26085.0f};
        s.seq = 65535;
        s.sentMs = 123456789;
        s.echoMs = 987654321;
        s.holdMs = 42;
        const link::Bytes b = link::EncodeState(7, s);
        link::State t;
        const bool ok = link::DecodeState(b.data(), b.size(), t);
        CHECK(ok && t.drive[1].steer && !t.drive[0].steer && std::fabs(t.drive[1].yaw + 123.45f) < 0.01f &&
                  std::fabs(t.drive[1].yawRate - 87.6f) < 0.05f && std::fabs(t.drive[0].yaw + 1.0f) < 0.01f,
              "朝向、转速、边走边转");
        CHECK(t.drive[1].act == 349 && t.drive[1].hasTarget && !t.drive[0].hasTarget && t.drive[1].target[0] == 1263.5f &&
                  t.drive[1].target[1] == 20.25f && t.drive[1].target[2] == -5713.0f,
              "动作编号、瞄准点");
        CHECK(t.hpCount == 2 && t.hp[0].type == 101 && t.hp[0].cur == 13797.5f && t.hp[0].max == 114972.0f && t.hp[1].type == 92 &&
                  t.hp[1].cur == 0.0f,
              "血量两条");
        CHECK(t.seq == 65535 && t.sentMs == 123456789 && t.echoMs == 987654321 && t.holdMs == 42, "序号、时间");
        CHECK(b.size() < 1200, "状态包不超过不可靠包上限");

        Sim sim;
        sim.Add(1, 111);
        sim.Add(2, 222);
        sim.Members();
        link::State h;
        h.hpCount = 1;
        h.hp[0] = {92, 500.0f, 1000.0f};
        h.drive[1].on = true;
        h.drive[1].steer = true;
        h.drive[1].yaw = 45.0f;
        sim.nodes[1]->SetLocal(h, 0);
        sim.Run(35000000);
        const link::PeerView v = sim.View(2, 1);
        CHECK(v.haveState && v.st.hpCount == 1 && v.st.hp[0].cur == 500.0f && v.st.drive[1].steer && v.st.drive[1].yaw == 45.0f,
              "乙收到甲的血量和朝向");
        CHECK(v.rttMs > 0 && v.rttMs < 1000, ("乙测到往返 " + std::to_string(v.rttMs) + " ms").c_str());
        CHECK(sim.Count(2, "往返 平均") >= 1, "30 秒记一次往返和丢包");
    }

    std::printf("== 对方不回应\n");
    {
        Sim sim;
        sim.Add(1, 111);
        sim.nodes[1]->SetMembers({9}, sim.now);
        sim.Run(25000000);
        const int early = sim.Count(1, "没有回应握手");
        sim.Run(120000000);
        CHECK(early == 0 && sim.Count(1, "没有回应握手") == 1, "握手 30 秒没回应：记一笔，只记一次");
    }

    std::printf("== 四人：各控一只\n");
    {
        Sim sim;
        for (u64 id = 1; id <= 4; ++id) {
            sim.Add(id, (u32)(id * 111));
            sim.nodes[id]->SetSelf(id);
        }
        sim.Members();
        sim.Run(3000000);
        bool linked = true;
        for (auto& kv : sim.nodes) linked &= kv.second->Linked() == 3;
        CHECK(linked, "四台两两连通（每台连 3 个）");
        // 甲控黑龙、乙控金狮子、丙控煌黑龙、丁控冰呪龙，隔 1 秒先后开始
        std::map<u64, u64> start;
        for (u64 id = 1; id <= 4; ++id) {
            start[id] = sim.now;
            sim.nodes[id]->SetLocal(Claim((int)id - 1, 1), sim.now);
            sim.nodes[id]->SetConfig("设置 " + std::to_string(id));
            link::Frame f;
            f.held = 0x1000u << id;
            link::Press p;
            p.pad = (u32)id;
            sim.nodes[id]->SetInput((int)id - 1, f, {p}, sim.now);
            sim.Run(1000000);
        }
        sim.Run(3000000);
        bool owners = true, configs = true, presses = true;
        for (u64 a = 1; a <= 4; ++a) {
            const std::vector<link::PeerView> peers = sim.nodes[a]->Peers(sim.now);
            for (int k = 0; k < 4; ++k) owners &= link::Owner(k, a, (int)a - 1, start[a], peers) == (u64)k + 1;
            for (u64 b = 1; b <= 4; ++b) {
                if (a == b) continue;
                const Got& g = sim.got[a][b];
                configs &= g.configs.size() == 1 && g.configs[0] == "设置 " + std::to_string(b);
                presses &= g.presses.size() == 1 && g.presses[0].pad == b && g.last.held == (0x1000u << b) && g.kind == (int)b - 1;
            }
        }
        CHECK(owners, "四台算出的每种怪的主人一致");
        CHECK(configs, "每台都收到另外三台的设置");
        CHECK(presses, "每台都收到另外三台的操作，按键各一次、不丢不重");
    }

    std::printf("== 三人 0.6 秒内抢同一只\n");
    {
        // 丙(3) 最早，乙(2) 晚 0.25 秒，甲(1) 晚 0.5 秒：最早的 0.3 秒内是丙、乙，取 SteamID 小的乙。
        // 以前两两比会成环（乙胜丙、甲胜乙、丙胜甲），结果跟比较顺序有关
        const u64 st[4] = {0, 1500000, 1250000, 1000000};
        bool same = true;
        for (u64 self = 1; self <= 3; ++self) {
            for (int order = 0; order < 2; ++order) {
                std::vector<link::PeerView> peers;
                for (u64 i = 1; i <= 3; ++i) {
                    const u64 id = order ? 4 - i : i;
                    if (id == self) continue;
                    link::PeerView v;
                    v.id = id;
                    v.present = v.haveState = true;
                    v.st.claim = 0;
                    v.claimStartUs = st[id];
                    peers.push_back(v);
                }
                same &= link::Owner(0, self, 0, st[self], peers) == 2;
            }
        }
        CHECK(same, "三台、两种顺序算出来都是乙");
    }

    std::printf("== 房间设置\n");
    {
        link::RoomPacket r;
        r.rank = 2;
        for (int i = 0; i < link::kRoomVals; ++i) r.base.v[i] = 100.0f + i;
        r.edit[3] = link::RoomEdit{7, 0x0110000100ABCDEFull, 350.0f};
        const link::Bytes b = link::EncodeRoom(9, r);
        link::RoomPacket t;
        CHECK(link::DecodeRoom(b.data(), b.size(), t) && t.rank == 2 && t.base.v[7] == 107.0f && t.edit[3].stamp == 7 &&
                  t.edit[3].author == 0x0110000100ABCDEFull && t.edit[3].v == 350.0f && t.edit[2].stamp == 0,
              "编码");

        Sim sim;
        auto base = [](u64 id) {
            link::Room x;
            for (int i = 0; i < link::kRoomVals; ++i) x.v[i] = (float)(id * 1000 + i);
            return x;
        };
        auto add = [&](u64 id, int rank) {
            sim.Add(id, (u32)(id * 111));
            sim.nodes[id]->SetSelf(id);
            sim.nodes[id]->SetRoomBase(base(id), rank);
        };
        add(1, 0);
        add(2, 0);
        add(3, 2);   // 怪物 AI 在丙那里跑
        add(4, 1);   // 丁是 Steam 房间的主人
        link::RoomView v0 = sim.nodes[1]->RoomNow();
        CHECK(!v0.active && v0.vals.v[0] == 1000.0f, "没连上：用自己设置文件里的");
        sim.Members();
        sim.Run(3000000);
        auto all = [&](int i, float want, u64 from) {
            bool ok = true;
            for (auto& kv : sim.nodes) {
                const link::RoomView v = kv.second->RoomNow();
                ok &= v.active && v.vals.v[i] == want && v.from[i] == (kv.first == from ? 0 : from);
            }
            return ok;
        };
        CHECK(all(0, 3000.0f, 3) && all(7, 3007.0f, 3), "四台都用跑怪物 AI 的丙的值");
        sim.nodes[3]->SetRoomBase(base(3), 0);   // 任务结束，AI 不在丙那里了
        sim.Run(1000000);
        CHECK(all(0, 4000.0f, 4), "没人跑 AI：用 Steam 房间主人丁的");

        link::Room e;
        e.v[0] = 300.0f;
        sim.nodes[2]->EditRoom(1u << 0, e);
        sim.Run(1000000);
        CHECK(all(0, 300.0f, 2) && all(1, 4001.0f, 4), "乙改了第 1 项：四台都换成乙的，别的项不动");

        // 甲、丁同时改第 2 项（改动编号相同）：取 SteamID 小的甲；丙、丁同时改第 3、4 项：两项都留下
        link::Room a, d, c;
        a.v[1] = 11.0f;
        d.v[1] = 44.0f;
        d.v[3] = 444.0f;
        c.v[2] = 333.0f;
        sim.nodes[1]->EditRoom(1u << 1, a);
        sim.nodes[4]->EditRoom((1u << 1) | (1u << 3), d);
        sim.nodes[3]->EditRoom(1u << 2, c);
        sim.Run(1000000);
        CHECK(all(1, 11.0f, 1), "同时改同一项：四台一致取甲的");
        CHECK(all(2, 333.0f, 3) && all(3, 444.0f, 4) && all(0, 300.0f, 2), "同时改不同的项：都留下");

        add(5, 0);   // 后进房的戊
        sim.Members();
        sim.Run(3000000);
        CHECK(all(0, 300.0f, 2) && all(1, 11.0f, 1) && all(3, 444.0f, 4) && all(5, 4005.0f, 4), "后进房的拿到全部改动");

        // 别人都走了：甲回到自己的，改动清掉
        for (u64 id = 2; id <= 5; ++id) sim.nodes.erase(id);
        sim.Members();
        sim.Run(20000000);
        const link::RoomView v1 = sim.nodes[1]->RoomNow();
        CHECK(!v1.active && v1.vals.v[0] == 1000.0f && v1.vals.v[1] == 1001.0f && sim.Count(1, "改动已清除") == 1,
              "房间里没别人了：回到自己的，改动清掉");
        sim.nodes[1]->EditRoom(1u << 0, e);   // 一个人时改：不算房间的改动
        add(6, 0);
        sim.Members();
        sim.Run(3000000);
        const link::RoomView v6 = sim.nodes[6]->RoomNow();
        CHECK(v6.active && v6.vals.v[0] == 1000.0f && v6.stamp[0] == 0 && v6.from[0] == 1, "下一个房间从房主的值开始，旧改动没带过去");
    }

    std::printf("== 操作队列\n");
    {
        Feed f;
        link::Frame fr;
        fr.held = 5;
        fr.lx = 1;
        f.Set(fr, 1000);
        link::Press a, b;
        a.pad = 1;
        a.keys.set(0x01);
        b.pad = 4;
        b.keys.set('E');
        f.Push(a);
        f.Push(b);
        Feed::Taken t = f.Take(1100, 500);
        CHECK(t.fresh && t.frame.held == 5 && t.pressed == 5 && t.keysPressed.test(0x01) && t.keysPressed.test('E'),
              "取一次：当前状态 + 攒下的两次按键");
        t = f.Take(1120, 500);
        CHECK(t.fresh && t.pressed == 0 && t.keysPressed.none() && t.frame.held == 5, "按键取走了，状态还在");
        f.Push(a);
        f.Drop();
        t = f.Take(1130, 500);
        CHECK(t.pressed == 0, "丢掉攒下的按键");
        f.Push(a);
        t = f.Take(2000, 500);
        CHECK(!t.fresh && t.frame.held == 0 && t.pressed == 0, "过期：当作什么都没按");
    }

    std::printf("\n%s（%d 项失败）\n", g_fail ? "有失败" : "全部通过", g_fail);
    return g_fail ? 1 : 0;
}
