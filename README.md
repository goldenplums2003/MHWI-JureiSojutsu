# MHWI咒灵操术（MHWI Jurei Sōjutsu）

《怪物猎人：世界 冰原》（PC 版 15.23.00）插件：**夺舍怪物，薄纱猎人**，将pve共斗变成非对称对抗pvp。

能操控的怪物：黑龙、金狮子（激昂金狮子同）、煌黑龙、冰呪龙（历战王冰呪龙同）。

由 [Stracker's Loader](https://www.nexusmods.com/monsterhunterworld/mods/1982) 加载。可以第三人称操控怪物，并且用键鼠或手柄释放它的招式；
转阶段、劫火、进怒、硬直这些仍由游戏按原本的时机触发。

## 功能

- 手柄、键鼠都能操控：走路、转身、地面 / 飞行的常用招式（黑龙还有四足和对高台的招式）
- 招式按阶段（P1 / P2 / P3）和怒前怒后自动换成对应的版本
- AI 放行：操控时游戏 AI 照常运行，只放行指定的动作（默认是进怒、被动下压、转阶段、劫火、硬直倒地骑乘）
- 游戏内设置面板（手柄 Share+R3，键盘 F7）：招式键位（手柄、键鼠各一列）、AI 放行、镜头、全队消息、猎人无敌等，改了马上生效并写回配置文件
- 开始操控时可以给全队发一条消息；操控时自己的猎人可以无敌、隐藏
- 联机时房主和其他玩家可以各控一只怪物互相对战，血量、受击硬直、伤害设置在房间里同步
- 附带自制任务（黑龙、激昂金狮子、煌黑龙、历战王冰呪龙两两同场，以及四只同场的「百炼成钢 龙争虎斗」）；有黑龙或煌黑龙的任务里，有人开始操控之前怪物原地待机

## 重要提示

- 房主和其他玩家都可以夺舍怪物（每人一只）；要操控的人和怪物 AI 所在的那台（一般是房主）需要装模组，只当猎人的无需下载
- 请在私密房间与朋友游玩此模组，切勿使用本模组控制怪物与陌生玩家进行战斗，因此发生的所有冲突本人概不负责

## 安装（玩家）

1. 先装好 Stracker's Loader（游戏根目录要有 `dinput8.dll` 和 `loader.dll`）。
2. 下载 Release 里的 `MHWI咒灵操术 vX.Y.zip`，用狩技 MOD 盒子安装，或者直接解压到游戏根目录。
3. 进游戏，聊天框出现「咒灵操术 x.y 已加载」就装好了。

进任务后，手柄 L3+R3 或键盘 F6 开始 / 停止操控。详细用法见 [dist/说明.txt](dist/说明.txt)。

设置存在 `nativePC\plugins\JureiSojutsu\JureiSojutsu.ini`，日志在同目录的 `JureiSojutsu.log`。

## 构建

需要 [w64devkit](https://github.com/skeeto/w64devkit)（MinGW-w64，静态链接），`build.sh` 里默认路径是 `D:\w64devkit`。

```sh
sh build.sh all            # 编译 out/JureiSojutsu.dll 并跑全部测试
sh tools/preview.sh        # 在游戏外把设置面板画成 PNG（out/preview_*.png），改界面时用
py -3 tools/make_quest.py  # 生成自制任务（out/quest/，要用本地解出的原版文件 gamedata/orig）
py -3 tools/make_zip.py    # 打发布包（狩技盒子能直接装，含 QuestLoaderFix 和自制任务）
```

默认配置写在 `src/config.cpp` 的 `kDefault` 里。插件也会把面板里改的设置按同样的格式写回去，
`tests/config_test.cpp` 会检查两者一字不差；`tests/gen_default.cpp` 能按写回格式重新排版默认配置。

## 目录

| 路径 | 内容 |
| --- | --- |
| `src/main.cpp` | 插件入口：挂钩、主循环、开关操控、设置面板的请求、猎人无敌、小地图、听者 |
| `src/control.*` | 操控逻辑：在怪物的 AI 更新里替 AI 做决定（走路、转身、出招、预输入、AI 放行） |
| `src/config.*` | 配置文件的读写、默认配置、老配置升级 |
| `src/pad.*` / `src/keys.*` | 读手柄、键鼠；操控时游戏只看得到转镜头的输入 |
| `src/kbmfilter.*` / `src/cursorfilter.*` | 操控时、面板开着时挡住游戏读键鼠、拽光标 |
| `src/overlay.*` | 挂 DXGI Present，用 Dear ImGui 画（D3D11 / D3D12），输入法拼音和候选词 |
| `src/panel.*` / `src/ui.*` | 出招表、怪物血条 / 设置面板 |
| `src/monsters.*` | 扫场上的大型怪物 |
| `src/link.*` / `src/netplay.*` | 联机：认领、操作和状态同步、房间设置（协议在 link，Steam 收发在 netplay） |
| `src/teamchat.*` | 往队伍聊天发消息 |
| `src/hook.*` | 往游戏代码里插跳转、按值换函数指针（和别的插件串成链） |
| `src/game.h` | 游戏地址（只认 15.23.00，挂钩前都会核对字节） |
| `tests/` | 单元测试（`build.sh all` 会跑） |
| `questfix/` | QuestLoaderFix：加载自制任务（QuestLoader 没装或挂钩没生效时） |
| `tools/` | 设置面板离屏预览、自制任务生成、打包脚本、招式对照表（`moves_table.py`） |

## 参考

- 地址和结构：SharpPluginLoader 的 AddressRecords、mhw-rng-fatalis、MHWI-FatalisOverlay、LuaEngine，以及运行时内存里的核对
- 猎人受击的位置：LuaEngine 的无敌功能
- 取消后摇：网友做的「MHWI咒灵操术-金狮子版」
- 金狮子、煌黑龙、冰呪龙的招式名：[TheLostRiver/mhwi-ai](https://github.com/TheLostRiver/mhwi-ai) 招式表里的社区俗称
- 冰呪龙的动作编号：[AsteriskAmpersand/Leviathon](https://github.com/AsteriskAmpersand/Leviathon) 的 ActionDumps
- 界面：[Dear ImGui](https://github.com/ocornut/imgui)（MIT，`third_party/imgui`）

## 许可

[MIT](LICENSE)。欢迎二次开发或拓展到更多怪物，只要标明原作者即可。

拓展到新怪物、新任务的步骤见 [ADD_MONSTER.md](ADD_MONSTER.md)，欢迎提交 PR。
