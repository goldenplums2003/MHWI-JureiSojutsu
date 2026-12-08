#pragma once
// ============================================================================
//  netplay.h —— 联机线程：Steam P2P 收发（协议见 link.h）
//
//  只调 Steam 的公开接口（游戏加载的 steam_api64.dll 的 flat API），不碰游戏自己的通道。
//  房间成员从进房回调和正在玩怪猎的好友那里找；回了握手的才算装了插件的队友。
//  主循环每帧把本机的状态、操作交给它，再从它这里拿队友的认领、设置和操作。
// ============================================================================
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "config.h"
#include "feed.h"
#include "link.h"

namespace netplay {

void Start(const char* version);          // 开联机线程（等游戏初始化 Steam，没有 Steam 就什么都不做）
void Shutdown();
bool Ready();                             // Steam 接口就绪
std::uint64_t SelfId();
int Others();                             // 所在房间里的其他人数（不管装没装插件）
std::uint64_t NowUs();

// ---- 本机（主循环调）----
void SetLocal(const link::State& s, std::uint64_t claimStartUs);
void SetInput(int kind, const link::Frame& f, const std::vector<link::Press>& fresh);   // kind < 0 = 不在操控
void SetConfig(const std::string& text);  // 本机设置文件的内容（变了才真的重发）
// 房间设置（见 link.h）：本机设置文件里的值和房主优先级（每帧给，变了才发）、在面板里改了哪几项
void SetRoomBase(const link::Room& base, int rank);
void EditRoom(unsigned mask, const link::Room& vals);
link::RoomView Room();                    // 房间里现在用的值（联机没就绪时 active = false）
bool LobbyOwner();                        // 本机是所在 Steam 房间的主人
std::string Name(std::uint64_t id);

// ---- 队友 ----
struct Peer {
    std::uint64_t id = 0;
    std::string name;
    link::PeerView view;
    std::shared_ptr<const Config> cfg;    // 它的设置（收到过才有）
    std::shared_ptr<Feed> feed;           // 它传来的操作
};
std::vector<Peer> Peers();

} // namespace netplay
