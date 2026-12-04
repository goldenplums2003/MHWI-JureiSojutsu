// 联机通道测试的协议 / 统计：两个节点接一条模拟网络（单程 20 ms、心跳丢 5%、偶尔乱序），
// 看握手、往返、丢包、中断恢复、插件重启这些能不能算对、记对
#include "../nettest/netcore.h"

#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <queue>
#include <string>
#include <vector>

static int g_fail = 0;
#define CHECK(c, ...) do { if (c) { std::printf("  ok   "); } else { std::printf("  FAIL "); ++g_fail; } std::printf(__VA_ARGS__); std::printf("\n"); } while (0)

using net::u64;
using net::u32;

namespace {

struct Packet {
    u64 at, from, to;
    net::Bytes data;
    bool operator<(const Packet& o) const { return at > o.at; }
};

struct Sim {
    u64 now = 1000000;
    std::priority_queue<Packet> q;
    u32 rng = 12345;
    double loss = 0.05;            // 不可靠包的丢包率
    u64 oneWayUs = 20000;
    bool cutBtoA = false;          // B→A 全断
    std::map<u64, std::vector<std::string>> logs;
    std::map<u64, int> hellos;     // 各节点发出的握手（不含回应）
    std::map<u64, std::unique_ptr<net::Node>> nodes;

    double Rand() { rng = rng * 1103515245u + 12345u; return ((rng >> 8) & 0xFFFF) / 65536.0; }

    net::Env EnvFor(u64 self)
    {
        net::Env e;
        e.send = [this, self](u64 to, const net::Bytes& d, bool reliable) {
            if (d[3] == net::kHello && !d[8]) ++hellos[self];
            if (cutBtoA && self == 2 && to == 1) return true;
            if (!reliable && Rand() < loss) return true;
            u64 delay = oneWayUs + static_cast<u64>(Rand() * 3000);
            if (!reliable && Rand() < 0.01) delay += 25000;   // 1% 晚到，造成乱序
            q.push(Packet{now + delay, self, to, d});
            return true;
        };
        e.name = [](u64 id) { return id == 1 ? std::string("甲") : id == 2 ? std::string("乙") : std::string("丙"); };
        e.session = [](u64, bool& relay, int& queued) { relay = false; queued = 0; return true; };
        e.log = [this, self](const std::string& s) { logs[self].push_back(s); };
        return e;
    }

    void Add(u64 id, u32 nonce) { nodes[id].reset(new net::Node(EnvFor(id), nonce, "0.1.0")); }

    void Run(u64 us)
    {
        const u64 end = now + us;
        for (; now < end; now += 1000) {
            while (!q.empty() && q.top().at <= now) {
                Packet p = q.top();
                q.pop();
                auto it = nodes.find(p.to);
                if (it != nodes.end()) it->second->OnPacket(p.from, p.data.data(), p.data.size(), now);
            }
            for (auto& kv : nodes) kv.second->Update(now);
        }
    }

    int Count(u64 node, const char* needle)
    {
        int n = 0;
        for (const auto& s : logs[node]) n += s.find(needle) != std::string::npos ? 1 : 0;
        return n;
    }
    std::string Last(u64 node, const char* needle)
    {
        for (auto it = logs[node].rbegin(); it != logs[node].rend(); ++it)
            if (it->find(needle) != std::string::npos) return *it;
        return std::string();
    }
};

// 从统计行里取「丢 x%」和「往返 平均 y」
bool Parse(const std::string& s, double& lossPct, double& rttAvg)
{
    const char* a = std::strstr(s.c_str(), "（丢 ");
    const char* b = std::strstr(s.c_str(), "往返 平均 ");
    if (!a || !b) return false;
    lossPct = std::atof(a + std::strlen("（丢 "));
    rttAvg = std::atof(b + std::strlen("往返 平均 "));
    return true;
}

void PeerUnit()
{
    std::printf("-- Peer\n");
    net::Peer tx(1), rx(2);
    // 序号 1..10，丢 4、7，6 晚到（在 8 之后）
    std::vector<net::Bytes> pk;
    for (int i = 0; i < 10; ++i) pk.push_back(tx.MakeTick(77, 1000000 + i * 16667));
    const int order[] = {1, 2, 3, 5, 8, 6, 9, 10};
    u64 t = 2000000;
    for (int s : order) { rx.OnTick(pk[s - 1].data(), pk[s - 1].size(), t); t += 16667; }
    net::Window w = rx.TakeWindow();
    CHECK(w.expected == 10 && w.got == 7 && w.late == 1 && w.bad == 0,
          "应收 10，按序收 7，晚到 1（实际 %u/%u/%u/%u）", w.expected, w.got, w.late, w.bad);
    CHECK(rx.RxTotal() == 8 && rx.RxLostTotal() == 2, "总计收 8，丢 2（实际 %u/%u）", rx.RxTotal(), rx.RxLostTotal());

    // 改坏一包
    net::Bytes bad = tx.MakeTick(77, 3000000);
    bad[36] ^= 0xFF;
    rx.OnTick(bad.data(), bad.size(), 3100000);
    CHECK(rx.TakeWindow().bad == 1, "内容被改的包记为错");

    // 往返：rx 回显，tx 收到后算出 = 两程 + 0（对方停留时间被扣掉）
    net::Peer a(1), b(2);
    net::Bytes p1 = a.MakeTick(1, 5000000);            // a 在 5.000 s 发
    b.OnTick(p1.data(), p1.size(), 5020000);           // b 在 b 的 5.020 s 收（钟一样）
    net::Bytes p2 = b.MakeTick(2, 5030000);            // b 停 10 ms 后发回
    a.OnTick(p2.data(), p2.size(), 5050000);           // a 在 5.050 s 收
    w = a.TakeWindow();
    CHECK(w.rttN == 1 && w.rttAvg > 39.9 && w.rttAvg < 40.1, "往返 = 50 - 10 = 40 ms（实际 %.1f，%d 次）", w.rttAvg, w.rttN);

    // 对方换 nonce：清零
    net::Peer c(3);
    net::Bytes q1 = a.MakeTick(1, 6000000);
    c.OnTick(q1.data(), q1.size(), 6000000);
    net::Peer a2(1);
    net::Bytes q2 = a2.MakeTick(9, 7000000);
    CHECK(!c.OnTick(q2.data(), q2.size(), 7000000), "对方重启（nonce 变了）：返回 false");
    CHECK(c.RxTotal() == 1 && c.RxLostTotal() == 0, "统计从新的序号重新算");
}

void NodeSim()
{
    std::printf("-- Node（模拟网络）\n");
    Sim s;
    s.Add(1, 0x1111);
    s.Add(2, 0x2222);
    // 只有甲知道乙在房间里；乙收到握手后也会回
    s.nodes[1]->SetMembers({2}, s.now);
    s.Run(1000000);
    CHECK(s.Count(1, "已连通") == 1 && s.Count(2, "已连通") == 1, "双方连通");
    CHECK(s.Count(1, "发送握手") == 1, "握手只记一行");

    s.Run(30000000);
    double loss = 0, rtt = 0;
    const std::string line = s.Last(1, "统计：乙");
    CHECK(!line.empty() && Parse(line, loss, rtt), "有统计行");
    std::printf("       %s\n", line.c_str());
    CHECK(loss > 2 && loss < 9, "丢包率在 5%% 附近（%.1f%%）", loss);
    CHECK(rtt > 40 && rtt < 50, "往返在 40~46 ms（%.1f）", rtt);
    CHECK(s.Count(1, "乱序 0") < s.Count(1, "统计：乙"), "乱序有记到");
    CHECK(s.Count(1, "对方报告 收到我方") >= 1, "收到对方的统计");
    const int reports = s.Count(1, "统计：乙");
    CHECK(reports == 3, "30 秒 3 行统计（%d）", reports);

    // 乙→甲断 7 秒
    s.cutBtoA = true;
    s.Run(7000000);
    CHECK(s.Count(1, "5 秒没有数据") == 1, "断 5 秒记一笔");
    s.cutBtoA = false;
    s.Run(1000000);
    CHECK(s.Count(1, "恢复，中断") == 1, "恢复后记中断多久：%s", s.Last(1, "恢复").c_str());

    // 乙重启（新 nonce），甲那边统计清零
    s.Add(2, 0x3333);
    s.Run(3000000);
    CHECK(s.Count(1, "插件已重启") == 1, "乙重启：甲记一笔");
    CHECK(s.Count(2, "已连通") >= 1, "新的乙重新连通（收到甲的心跳）");

    // 乙退出：30 秒后甲停发
    s.nodes.erase(2);
    s.Run(32000000);
    CHECK(s.Count(1, "停止发送心跳") == 1, "30 秒无数据：停发");
    CHECK(s.nodes[1]->Linked() == 0, "不再算连通");

    // 甲还会照常向房间里的乙发握手（间隔拉长）
    const int before = s.hellos[1];
    s.Run(2500000);
    CHECK(s.hellos[1] > before, "断开后重新握手（%d → %d）", before, s.hellos[1]);

    // 不在房间、也没说过话的人：不发握手
    Sim t;
    t.Add(1, 1);
    t.Add(3, 3);
    t.nodes[1]->SetMembers({}, t.now);
    t.Run(5000000);
    CHECK(t.Count(1, "发送握手") == 0 && t.Count(3, "已连通") == 0, "不在房间的人不打招呼");
}

} // namespace

int main()
{
    std::printf("==> netcore_test\n");
    PeerUnit();
    NodeSim();
    if (g_fail) { std::printf("netcore_test: %d 项失败\n", g_fail); return 1; }
    std::printf("netcore_test: 全部通过\n");
    return 0;
}
