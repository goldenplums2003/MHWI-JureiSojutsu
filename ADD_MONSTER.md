# 拓展新怪物：写给 AI agent 的分步教程

这份文档教你（AI agent，人也一样）让「MHWI咒灵操术」支持一只新的怪物，比如雷狼龙。照着从头做到尾，就能得到：
- 设置面板「操控」里多一个选项；
- 进有这只怪的任务后按 L3+R3（键盘 F6）就能操控它；
- 有一套默认键位、出招表、AI 放行、镜头参数；
- 联机时别人也能认领它。

对应的代码是 **2.0**（配置文件第 10 版，联机协议 5）。文中给的行号会随代码变动，请按函数名、常量名搜索。游戏版本只支持 **15.23.00**（`src/game.h` 里的地址是写死的）。

第 3 节有一份「最快路径」：照冰呪龙（最后一只加进来的怪）搜一遍，每个命中的地方照抄一份。其余各节告诉你每处该填什么、为什么这样填。

招式名和 AI 分析来自 mhwi-ai，它目前只拆了 5 只怪。要加的怪不在其中的，1.4 节讲怎么办。

---

## 0. 动手之前

### 0.1 作者定下的硬规则（不要违背）

1. **招式名只用 mhwi-ai 的叫法。**
   - 取 `web/data/<模型 key>.anno.js` 里这个动作的 `zh` 字段，原样照抄：不改字、不缩写、不加自己的括号说明。
   - 例外：括号前是正式招式名、括号里才是玩家惯用叫法的，用括号里的。煌黑龙就是这样，「闪裂绝掌击（耳刮子）」用「耳刮子」，「冻牙炮（直线冰锥·地面）」用「直线冰锥」。括号里只是区分或说明的（「火球吐息（地面）」「龙车（单次）」）还是用括号前的。冰呪龙、金狮子括号前本来就是俗称，照抄。拿不准属于哪种，问仓库作者。
   - anno.js 里没有中文名的动作，不放进默认招式表。确实需要的，先问仓库作者，**不要自己起名**。
   - **mhwi-ai 整只都没拆过的怪**（它目前只有 5 只）：按 1.4 节的流程起草名字，交仓库作者确认后才能写进默认配置。
2. **动作编号以游戏导出的动作表为准。** Leviathon 的 ActionDumps 和插件自己写出的 `actions_<编号>.txt` 是一致的。
3. **键位一律照黑龙的逻辑排**（第 4.3 节）：
   - 每张招式表最多 24 条；
   - 不用「L3 + 面键」；
   - 会飞的怪 L2 是起飞 / 降落。
4. **不往仓库里放任何从游戏里解包出来的原版文件**，包括动作表 txt、THK、nack、mib、sobj、gmd，这些只能在本地用。
   - 自制任务的文件是 `tools/make_quest.py` 在本地从原版文件改出来的，只进发布包，也不提交（第 8 节）。
5. **交付前的检查：**
   - 改完必须跑 `sh build.sh all`，全部测试通过；
   - 改了设置面板，要跑 `sh tools/preview.sh` 生成截图，自己看过；
   - 实机效果只能由人进游戏测，你要交一份测试清单（第 9 节）。
6. **由仓库作者决定的事：** 版本号、发布包、Release。
   - 你的成果推荐用 PR 提交给本仓库（第 10 节）；
   - 在作者本机上直接干活的，提交、推送都要等作者开口。
7. **面向玩家的文字**（面板、任务名和简介、`dist/说明.txt`、README 的介绍）要简洁、书面，不要口语，不要解释性的小字。新写的先给作者审。

### 0.2 插件是怎么操控怪物的（读代码前先有个概念）

1. **接手决策。** 游戏每帧调怪物 AI 的更新（`cThinkEm::update`），插件挂在这里。被操控的怪由 `control::Ctl::Think` 替 AI 做决定：
   - 按了键就发起对应的动作（`LaunchAction`）；
   - 推摇杆就走路、转身；
   - 什么都没按就回待机。
2. **AI 放行。** AI 自己想发的动作默认都拦下，只放行「AI 放行」列表里的。列表里是受击、倒地、骑乘、死亡，以及转阶段这类机制动作。
3. **靠名字认动作。** 每只怪的动作名从游戏内存里读：`LoadNames`，结果形如 `ACTION::IDLE`。
   - 待机、走路、转身、飞行状态、循环段、受击，大部分是按名字判断的；
   - 所以新怪多数情况下走通用逻辑就能动。
4. **姿态和招式表。**
   - 黑龙有两足、四足、飞行、高台四张表，还有阶段 P1–P3；
   - 金狮子一张表；
   - 煌黑龙、冰呪龙各两张（地面、飞行），姿态一变出招表就跟着切。
5. **联机。** AI 只在一台机器上跑（一般是房主）。别人的操作经 Steam P2P 发过去，由跑 AI 的那台照着驱动。协议在 `src/link.*`。

---

## 1. 需要的资料

### 1.1 mhwi-ai：招式中文名、招式分类、AI 结构

- **仓库：** <https://github.com/TheLostRiver/mhwi-ai>
- **在线网页：** <https://mhwi.helsincy.com>
  - 「招式表」页列出官方内部动作名、逐词直译、社区俗称；
  - 「THK 代码」页可以看 AI 逻辑。
- **已经拆解的怪物**（2026-12 时）：

| 怪物 | mhwi-ai 的 key | 文档 | 插件里 |
|---|---|---|---|
| 黑龙 Fatalis | `em013_00` | `docs/em013-fatalis.md` | 已支持 |
| 激昂金狮子 Furious Rajang | `em023_05` | `docs/em023-furious-rajang.md` | 已支持 |
| 煌黑龙 Alatreon | `em050_00` | `docs/em050-alatreon.md` | 已支持 |
| 历战王冰呪龙 AT Velkhana | `em124_00` | `docs/em124-at-velkhana.md` | 已支持 |
| 雷狼龙 Zinogre | `em057_00` | `docs/em057-zinogre.md` | **还没做，最适合当下一只** |

最新列表看 `web/data/monsters.js` 里 `status: "ready"` 的条目。

**要用的文件：**

1. **`web/data/<key>.anno.js`：注释库，最重要。** 里面有一段：
   ```js
   const actions = {
     tail_sting: { zh: "尾刺", cat: "attack" },
     lightning_charge_min: { zh: "小蓄电（+25，半血 +35）", cat: "state", key: true, note: "..." },
     ...
   };
   ```
   - **键**是游戏动作名去掉 `ACTION::` 再转小写：`ACTION::EX_AREA_BREATH` → `ex_area_breath`。
   - **`zh`** 就是要用的招式名。
   - **`cat`** 是分类：
     - `attack`：攻击招式；
     - `move`：移动；
     - `turn`：转身；
     - `state`：状态切换，比如蓄电、进超带电、冰甲；
     - `special`：其他，比如威吓、疲劳、领地争夺。
   - **`key: true`** 是招牌招式，挑招时优先。
   - **`note`** 里常写着这招的后续段、出现条件、和哪招连在一起。
2. **`docs/emXXX-*.md`：分析文档。** 讲 AI 结构：哪些招组成连段、哪些在空中放、行为树里的分组（比如煌黑龙的 G005 地面连段、G008 空中连段、G204 起飞招、G205 降落招），还有计数器和机制。判断「这招打完在地面还是在天上」「哪几段是游戏自己接的」时看这里。
3. `web/data/<key>.js` 是反编译的结构化数据，一般用不上。

**注意：**
- mhwi-ai 网页和文档里的 `node_NNN` 是重新编号过的，和游戏日志对不上（见它 README 的「节点编号」一节）。插件不用节点号，只用动作编号。
- 不在 mhwi-ai 里的怪，看 1.4 节。

### 1.2 Leviathon 的 ActionDumps：动作编号 ↔ 内部动作名

- **仓库：** <https://github.com/AsteriskAmpersand/Leviathon>
- **文件：** `common/ActionDumps/emNNN.txt`，每行 `[时间]Group:1,ID:编号,Name:ACTION::名字`。
- **NNN 是游戏内部的种类编号，不是模型编号。** 种类编号就是怪物对象 `+0x12280` 处的值，也就是代码里 `kMonType` 读到的数。对照表是 `common/monIds.txt` 的第 4 列（第 1 列是模型 key）：

| 怪物 | 模型 key | 种类编号 | ActionDumps 文件 |
|---|---|---|---|
| 冰呪龙（历战王同） | em124_00 | 79 | em079.txt |
| 煌黑龙 | em050_00 | 87 | em087.txt |
| 金狮子 / 激昂金狮子 | em023_00 / em023_05 | 91 / 92 | em091.txt / em092.txt |
| 雷狼龙 | em057_00 | 94 | em094.txt |
| 狱狼龙 | em057_01 | 95 | em095.txt |
| 黑龙 | em013_00 | 101 | em101.txt |

ActionDumps 覆盖种类编号 1–101，**只缺 0 号蛮颚龙**。

**插件自己也会导出。** 第一次读某种怪的动作表时，会写 `nativePC\plugins\JureiSojutsu\actions_<种类编号>.txt`，每行「编号 动作名」，和 ActionDumps 一致。时机是开始操控，或自制任务里开场定身。

不过只有插件已经认识的怪（`KindOf` 不返回 -1）才会读。所以新怪接进来之前用 ActionDumps；ActionDumps 里没有的，先只做 3.1–3.4 节（让插件认出这只怪），编出来进游戏开始操控一次，就能拿到 `actions_<编号>.txt`。

### 1.3 一键生成对照表：`tools/moves_table.py`

```sh
py -3 tools/moves_table.py 94 em057_00 zinogre.tsv     # 雷狼龙：222 个动作，100 个有中文名
py -3 tools/moves_table.py 79 em124_00 velkhana.tsv    # 冰呪龙：可以拿来核对插件现有的招式名
py -3 tools/moves_table.py 1 - rathalos.tsv            # mhwi-ai 没有的怪（火龙）：key 写 -
```

输出是制表符分隔的五列：编号、内部动作名、中文名（anno.js 的 `zh`）、分类（`cat`）、其他怪同名动作的叫法。

- **第五列**只在中文名为空时才填：列出 mhwi-ai 已拆解的其他怪里，同一个内部动作名的中文名和出处，比如 `起飞（em050_00）；起飞（em124_00）`。
  - 它只是起名参考（1.4 节），**不能直接当这只怪的招式名用**；
  - 有的参考名本身就存疑，比如 `死亡（内部名，含义未确认）`。
- 输出的 tsv 只在本地用，不提交。
- 脚本只读 GitHub 上的公开数据，需要联网，不碰游戏文件。
- Leviathon 没有这只怪的动作表时，脚本会提示改用插件导出（1.2 节）。

**验证过的输出**（冰呪龙），和 `src/config.cpp` 默认配置里的招式名逐字一致：
```
68   ACTION::ADJUST_BITE                     咬                    attack
92   ACTION::STRAIGHT_BREATH                 直线吐息              attack
272  ACTION::EX_AREA_BREATH                  推推冰（直线冰爆）    attack
282  ACTION::EX_ROTATE_ICE_WALL_BREATH_SEQ   六脉（旋转冰墙吐息）  attack
```

anno.js 里少数条目是用代码拼出来的（比如 ``actions[`grapple_with_${em}_${k}`]``），正则抓不到。这些都是领地争夺之类不会放进招式表的动作，不影响。

### 1.4 mhwi-ai 没有这只怪怎么办

mhwi-ai 目前只拆了 5 只（1.1 节的表）。其他怪的动作编号和内部名照样能拿到（1.2 节），缺的是两样：**中文招式名**、**AI 结构分析**。

#### 1.4.1 AI 结构：大多数情况用不上

插件对黑龙以外的怪基本是按动作名工作的，不依赖 THK 分析。没有 mhwi-ai 的文档时：

| 要知道的事 | 怎么办 |
|---|---|
| 待机、走路、转身 | 按名字找（3.5 节），对照动作表 |
| 会不会飞、一招打完在天上还是地上 | 照冰呪龙的写法：看动作名（`TAKE_OFF`、`LANDING`、`_TO_FLY`、`_TO_GROUND`、`SUDDEN_RISE`、`SUDDEN_DROP`），其余读游戏飞行标志 `+0x1128`。煌黑龙那种手写编号表才需要 THK 分组 |
| 受击、骑乘、死亡要放行哪些 | 按名字段：`DAMAGE_*`（含 `DAMAGE_TRAP_*`、`DAMAGE_CLAW_GRAB_*`）、`RIDE_*`、`DIE*` |
| 多段招的后续段游戏会不会自己接 | 实机：只填第一段，看日志里 `操控：发起动作 N` 之后游戏接着做了什么；或者照 1.4.3 自己反编译看 |
| 机制动作（进状态、转阶段）要不要放行 | 实机：拦下后看机制还会不会发生 |

#### 1.4.2 中文招式名：两条路

**路线一（首选）：让这只怪先进 mhwi-ai。** 名字有了统一出处，之后回到正常流程。

1. 看 mhwi-ai 有没有在做：`web/data/monsters.js` 里有没有这只，仓库 Issues 里有没有人提。
2. 没有的话，问仓库作者：
   - 要不要去 mhwi-ai 提需求；
   - 或者照 1.4.3 拆完、写好 anno.js 的 `actions` 段，给 mhwi-ai 提 PR。
3. **提 Issue、PR 都是对外发布，必须先得到仓库作者同意**，用作者认可的账号去发。
4. 给 mhwi-ai 的东西照它自己的规矩写：看它 README 末尾「新增一只怪物」那段。

**路线二（不等上游）：本地起草，作者确认后用。**

1. 生成对照表：`py -3 tools/moves_table.py <种类编号> - <怪名>.tsv`。
2. 只给打算放进招式表的动作起名（4.2 节挑出来的那些，一般 20–40 个），不用给全部动作起。
3. 起名规则，照 mhwi-ai 的习惯：
   - **第五列有参考名，而且确实是同一个动作的**，照抄参考名。一般是起飞、降落、急速上升、快速转身这类各怪通用的动作。
   - **没有参考的，按内部名逐词直译。** 用词参照 mhwi-ai 网页「招式表」页的「逐词直译」列，常见的：

     | 内部名里的词 | 译法 |
     |---|---|
     | `BITE` | 咬 |
     | `TAIL_ATTACK` | 尾砸 |
     | `BREATH` | 吐息 |
     | `STRAIGHT` | 直线 |
     | `ROTATE` | 旋转 |
     | `TACKLE` | 冲撞 |
     | `JUMP_ATTACK` | 飞扑 |
     | `PUNCH` | 拳 |
     | `CHARGE` | 蓄力 / 蓄电（看怪物） |
     | `_FLY` | 空中 |
     | `_L` / `_R` | （左）/（右） |
     | `2_REN` / `3_REN` | 二连 / 三连 |

   - **有通行社区俗称的**，写成「俗称（直译）」，和 mhwi-ai 一样。比如「推推冰（直线冰爆）」「车（冲撞）」。
     - 俗称要有出处：B 站专栏、游民星空攻略、Monster Hunter Wiki，出处记在草稿表里；
     - 拿不准的不要硬起俗称，只用直译。
   - **不知道这个动作是哪一招的**，让人进游戏放一次看。招式名写错比不写更糟。
4. 把草稿表交给仓库作者确认。草稿表四列：编号、内部名、建议名、出处（参考了哪只怪、哪篇资料，或是逐词直译）。**确认之前不要写进默认配置。**
5. 确认后：
   - 照常写进 `kDefault`（7.2 节）；
   - 在 `config.cpp` 里加一行注释，写明名字来源和确认日期。参照现有的「煌黑龙 38、39（TURN_STEP_L_FLY / _R_FLY）mhwi-ai 的煌黑龙表里没有名字，用它冰呪龙表里同一个动作的名字」那条。
6. 以后这只怪进了 mhwi-ai、叫法不一样的，以 mhwi-ai 为准：
   - 改名要在 `UpgradeConfig` 里加 `LabelFix`，参照 `kLabelFixes10`；
   - 不然老玩家的配置升级时，会按新名字再补一份，同一招出现两次。

#### 1.4.3 自己反编译 THK（可选）

要看 AI 结构时（哪些招连在一起、哪些在空中放），照 mhwi-ai README 的「工作流程」在本地跑：

```bash
git clone --recursive https://github.com/TheLostRiver/mhwi-ai.git
cd mhwi-ai
pip install -r requirements.txt                 # Leviathon 的依赖，sly 必须是 0.4
python tools/mhw_chunk.py index --game "D:/steam/steamapps/common/Monster Hunter World"
python tools/mhw_chunk.py list    "em/em001/.*\.thk$"     # 例：雌火龙 em001
python tools/mhw_chunk.py extract "em/em001/00/data/"
python tools/decompile.py em001_00                        # → data/em001_00/*.nack
```

**门槛：** 解包要 `oo2core_8_win64.dll`（Oodle 解压库）放在 mhwi-ai 仓库根目录。这个游戏没有单独带这个文件，Oodle 是静态链接在 exe 里的。
- **不要自己从网上找来下载。** 这一步先问仓库作者。
- 本仓库的 `tools/chunkx.py` 借游戏 exe 里的 Oodle 解包，不需要这个 DLL，但要一份本地的游戏内存镜像（`gamedata/mhw_1523.img`，不在仓库里），同样要问作者。

**亚种：** thklst 会混用 `05` 和 `00` 目录的 THK，两个目录都要解包（mhwi-ai README 里有激昂金狮子的例子）。

**怎么读 nack：**
- `-> zinogre.dash(...)` 这种写法是发起动作，格式是「怪物名.小写动作名」，对应 ActionDumps 里的 `ACTION::DASH`；
- 同一个分支里先后出现的几个 `->`，一般就是 AI 连着放的几段（mhwi-ai 文档里叫「连段」）；
- 想在网页里看，照它 README 末尾那段，在 `web/data/monsters.js` 里登记这只怪。

**反编译出来的东西（thk、nack、json）都只留在本地**，不进咒灵操术的仓库，也不随发布包发出去。

---

## 2. 先填一张基本信息表

动手改代码前，先把下面这些查清楚。下文用「雷狼龙」举例，代码里的英文名用 `Zinogre`。

| 项 | 怎么查 | 雷狼龙 |
|---|---|---|
| 中文名 | mhwi-ai | 雷狼龙 |
| 英文名（ini 段名、枚举名） | 自定，参照 Fatalis / Rajang / Alatreon / Velkhana | `Zinogre` |
| 模型 key | mhwi-ai | em057_00 |
| 种类编号 | `monIds.txt` 第 4 列 | 94 |
| 亚种、变种要不要并进来 | 比较两份 ActionDumps：前面一样、只是多出几招，就可以并成一种（像金狮子 91 / 92 都算金狮子） | 狱狼龙 95：前 222 个动作和雷狼龙一样，后面多 62 个（DRAGON_* 龙属性招）。mhwi-ai 没有狱狼龙，多出来的招没有中文名 |
| 会不会飞 | 动作表里有没有 `IDLE_FLY`、`TAKE_OFF`、`LANDING`；飞行中游戏标志 `+0x1128` 会是 1 | 不会 |
| 招式表张数 | 不会飞 1 张；会飞 2 张（地面、飞行） | 1 |
| 待机 / 走路 / 转身 | 动作表里找 `ACTION::IDLE`、`ACTION::WALK`、`ACTION::TURN` | IDLE 1、WALK 3；**没有** `ACTION::TURN`，有 NORMAL_TURN 14、QUICK_TURN 15、BACK_TURN 16 |
| 空中待机 / 空中转身 | `ACTION::IDLE_FLY`、`ACTION::TURN_FLY` | — |
| 受击、陷阱、倒地、骑乘、死亡 | 名字带 DAMAGE、TRAP、RIDE、DIE、CLAW_GRAB 的连续段 | 113–163 受击和陷阱，164–168 死亡，169–183 骑乘，184–192 抓钩 |
| 领地争夺 | `GRAPPLE_WITH_*` | 193–217 |
| 机制、状态切换 | anno.js 里 `cat: "state"` 的 | 51–54 蓄电，55–57 进超带电 |

---

## 3. 代码改动清单

### 3.0 最快路径：照冰呪龙搜一遍

```sh
grep -rn -iE "velkhana|冰呪龙|冰咒龙|kKindVelkhana|kVelkhana\b|\b79\b" src tests tools
```

每个命中的地方，基本就是新怪要加一份的地方。

注意两处**不能照抄**的：
- **`src/link.h` 的 `kMaxKinds = 4` 已经用满了**，加第 5 只必须改联机协议（3.9 节）。
- 代码里有很多 `kind == kKindAlatreon || kind == kKindVelkhana`、`table >= kVelkhanaMoves ? ...` 这样的连写判断。加新怪时每一处都要想清楚新怪该走哪个分支。

下面按文件列出全部改动点。

### 3.1 `src/config.h`

1. **`enum Stance`：在最后追加新怪的招式表编号**，不要插在中间，也不要给已有的重新编号（联机包里发的是表编号）：
   ```cpp
   enum Stance { kL2 = 0, kL4 = 1, kFly = 2, kHigh = 3, kRajangMoves = 4, kAlatreonMoves = 5, kAlatreonFly = 6,
                 kVelkhanaMoves = 7, kVelkhanaFly = 8, kZinogreMoves = 9 };   // 会飞的再加 kZinogreFly = 10
   constexpr int kTables = 10;
   ```
2. **`enum Kind`：** 加 `kKindZinogre = 4`，`kKinds = 5`。
3. **`kConfigVersion`：** 10 → 11，并在上面的注释里补一句「11 = 加了雷狼龙」。
4. **`struct Config`：**
   - 加 `float zinogreHp = 100;` 和 `float zinogreFlinch = 100;`；
   - `mon[kKinds]` 的初始化列表补上 `DefaultMon(kKindZinogre)`。
5. 顺手更新几处注释：招式表编号说明、`KindName`、`TableCount`、`flyMove`。

### 3.2 `src/config.cpp`

| 位置 | 改什么 |
|---|---|
| `ParseKind` | 认 `Control = 雷狼龙` / `ZINOGRE` / `94` |
| `KindOf` | `if (type == 94) return kKindZinogre;`（要并亚种就把亚种编号也写上） |
| `KindName` | `case kKindZinogre: return "雷狼龙";` |
| `FirstTable` / `TableCount` | 新怪从 `kZinogreMoves` 开始，1 张（会飞的 2 张） |
| `KindOfTable` | 现在是按 `>=` 从后往前比的，**最后追加的表要放在最前面比**：`table >= kZinogreMoves ? kKindZinogre : table >= kVelkhanaMoves ? ...` |
| `DefaultMon` | 加一个分支：镜头、移动（第 5 节）、AI 放行（4.5 节） |
| `ParseConfig` 段名 | `[Zinogre]` 给一个新的负数段号（现在用到 -6，新的用 -7），`[ZinogreMoves]` 映射到 `kZinogreMoves`；读怪物段的那个 `if (section == -2 \|\| ... )` 也要加上 -7 |
| `ParseConfig` 的 [General] | `ZinogreHp`（夹在 10–1000）、`ZinogreFlinch`（夹在 0–200） |
| `ConfigText` | 见下面列表 |
| `kDefault` | 按第 7.2 节重新生成，**不要手写** |
| `UpgradeConfig` | **不用改**：读到版本号小于 `kConfigVersion` 的老 ini 时，会按招式名把默认表里没有的条目补进去，新怪整张表都会补上 |

`ConfigText` 里要改的地方：
- `ZinogreHp`、`ZinogreFlinch` 两行；
- `Control` 那行注释里列的怪物名；
- `monSection` 里按怪物分的段名、注释，以及 `LoopTime` / `AiFilter` / `AiAllow` 的说明文字（`AiAllow` 的说明要列出每段编号是什么）；
- `monSection` 里 **`RunAction` 和 `FlyMove` 每只怪只写一行**：现在只有金狮子写 `RunAction`，其余写 `FlyMove`。
  - 新怪不会飞、要用跑（雷狼龙），就让它和金狮子一样写 `RunAction`；
  - 会飞的写 `FlyMove`，并把说明里的编号换成新怪的移动动作；
- 会飞的怪，在两张表前面加一行说明，照抄冰呪龙那行（`; 冰呪龙起飞后用 [VelkhanaFly]，落地后用 [VelkhanaMoves]，自动切换。`）；
- 文件末尾追加 `monSection(kKindZinogre); table(kZinogreMoves, "[ZinogreMoves]", "雷狼龙招式");`。

`ParseConfig` 里 `fork` 开头的那几行（`if (fork == kKindRajang ...)`）是给网友改版的老配置文件用的，新怪**不用加**。

### 3.3 `src/game.h`

在 `kAlatreon`、`kVelkhana` 旁边加：`constexpr std::uint32_t kZinogre = 94;   // 雷狼龙`。

### 3.4 `src/monsters.cpp`

`mons::Name()` 里加 `case kZinogre: return "雷狼龙";`。日志、右上角其他怪物的血条都用它。

### 3.5 `src/control.cpp`（操控逻辑）

| 位置 | 改什么 |
|---|---|
| `kStanceName[kTables]` | 新表的显示名：一张表写怪物名或「招式」，两张写「地面」「飞行」 |
| `Ctl::Table()` | 新怪返回哪张表（会飞的按 `stance == kFly` 选地面或飞行表） |
| `Flyer()` | 会飞的加进去 |
| `Ctl::EndStance` / `Shift` / `FlyStance` | 只有会飞的要加。**照冰呪龙写**：<br>· 动作名带 `TAKE_OFF`、`_TO_FLY`、`SUDDEN_RISE` 的打完在天上；<br>· 带 `LANDING`、`_TO_GROUND`、`SUDDEN_DROP` 的打完在地面；<br>· 其余读游戏的飞行标志 `Rd<int>(m + kFlying) == 1`。<br>煌黑龙那种手写编号表（`AlatreonEnd`）是因为它的名字不规律，能不用就不用 |
| `Ctl::Init()` | 待机、走路、转身、空中待机、空中转身是**按名字找**的：`ACTION::IDLE`、`ACTION::WALK`、`ACTION::TURN`、`ACTION::IDLE_FLY`、`ACTION::TURN_FLY`。名字对不上就给新怪加一个备选，比如雷狼龙没有 `ACTION::TURN`，可以写 `if (turnId < 0 && kind == kKindZinogre) turnId = find("ACTION::NORMAL_TURN", -1);`。转身找不到（-1）也能用，只是只能边走边转 |
| `Interruptible()` / `Loops()` | 按名字判断「随时可以打断」「自己会循环」的动作。<br>· `Interruptible`：`kPlain` 里的整名（`IDLE`、`WALK`、`THREAT`、`SEARCH`、`TURN`、`IDLE_FLY`、`TURN_FLY`、`GLIDE_DIRECT_MOVE`），或者只有一个下划线、以 `_IDLE` / `_THREAT` / `_WALK` / `_SEARCH` / `_TURN` 结尾的（所以雷狼龙的 `NORMAL_TURN`、`BATTLE_WALK` 自动算）；<br>· `Loops`：`IDLE`、`WALK`、`IDLE_FLY`、`GLIDE_DIRECT_MOVE` 和带 `_LOOP` 的。<br>对照新怪的动作表，待机、走路、空中移动的名字不符合的，加进对应的列表 |
| `Cancelable()` | 可选。像金狮子 54/81/103/104 那样「后摇可以按招打断」的动作 |
| `RoarAction()` | 只有齐吼特殊版（`sh build.sh roar`，宏 `JUREI_ROAR_ALL`）用，正式版不用。新怪的吼叫动作名要实测 |
| `UpdateHold()` | 开场定身只在场上有黑龙或煌黑龙、且至少两只大型怪物时触发（`boss` 那行）。新怪的自制任务也要定身的话，改这个条件，见 8.5 节 |
| `Ctl::Think()`、`StartRun()` | 有黑龙、煌黑龙的特例：<br>· 阶段 P1–P3、高台表；<br>· 远近、左右版本自动换（`kVariants`，只对黑龙生效）；<br>· 煌黑龙起飞 14、龙魂释放 134 等游戏接后续段。<br>新怪先走通用逻辑，**实机日志显示有问题再加特例** |

### 3.6 `src/main.cpp`

| 位置 | 改什么 |
|---|---|
| 改最大血量那段（`const float want = x.type == kFatalis ? ...`） | 加 `x.type == kZinogre ? cfg.zinogreHp` |
| `FlinchPct()` | 加 `if (type == kZinogre) return cfg.zinogreFlinch;` |
| `kRoomNames` / `RoomField` / `static_assert(link::kRoomVals == 12)` | 房间同步项，见 3.9。新项**追加在末尾**：`RoomText()` 按编号认格式（7 是审判伤害，显示成「% 血量」），插在中间会错位 |
| 读配置后的日志（「配置：已加载（……招式键）」） | 可选：加上新表的条数 |

### 3.7 `src/ui.cpp`（设置面板）

| 位置 | 改什么 |
|---|---|
| `kKindNames[kKinds]` | 加「雷狼龙」 |
| AI 页：`kAiFatalis` / `kAiRajang` / ... | 加 `const AiGroup kAiZinogre[] = {{"受击、陷阱", 113, 163}, ...};`，名字和范围与 `DefaultMon` 的 `aiAllow` 对应；`PageAi()` 里按 `c.control` 选表的地方加一行 |
| `PageAi()` 里的 `kStances[kTables]` | 加新表的显示名 |
| `PageSettings()` | 血量、受击硬直两个滑条的指针三元式加上新怪；有新怪专属的设置项就加在这里（参照黑龙的劫火、煌黑龙的审判，只在 `c.control == 那只` 时显示） |
| 招式页的姿态切换 | 一张表不用改；两张表会自动显示「地面 / 飞行」 |
| 全队消息 | 按 `kKinds` 循环，自动多一行，不用改 |

### 3.8 `src/panel.cpp`

`ShowMovesPanel` 附近的 `kStanceName[kTables]` 加新表的显示名（出招表标题用）。

### 3.9 联机：`src/link.h` / `src/link.cpp`（加第 5 只起必改）

`kMaxKinds = 4` 是状态包里给每种怪留的格数，现在已经用满。状态包由 `link.cpp` 的 `EncodeState` / `DecodeState` 读写，长度 `kStateSize = 180`（定义在 `link.cpp` 开头，不在 `link.h`），用的是**固定偏移**，布局写在 `EncodeState` 上面的注释里：

| 偏移 | 内容 |
|---|---|
| 32 + k·4 | 每种怪的 flags、招式表、阶段 |
| 48 + k·4 | 朝向、转速 |
| 64–75 | 发出时间、回显、血量条数 |
| 76 + i·12 | 血量，最多 `kMaxHp = 4` 条，到 124 为止 |
| 124 + k·2 | 边走边转时的动作 |
| 132 + k·12 | 瞄准点，到 180 为止 |

k = 4 时 32 + 16 正好撞上 48，124 + 8 撞上 132，所以不能只把 `kMaxKinds` 改成 5。要做的：

1. `kProto` 5 → 6，注释里写清楚改了什么。**新旧版本互相连不上，所有玩家要一起更新。**
2. `kMaxKinds = 5`。
3. 改状态包布局。建议前 4 种怪的位置不动，第 5 种起的数据追加在 180 字节之后：每种怪一块，放 flags / 表 / 阶段 4 字节、朝向和转速 4 字节、动作 2 字节、瞄准点 12 字节；`kStateSize` 跟着加大。改完同步更新 `link.cpp` 开头那段布局注释。
4. 房间同步项 `kRoomVals` 12 → 14，加新怪的血量、受击硬直两项。
   - `main.cpp` 的 `kRoomNames`、`RoomField` 在末尾追加；
   - `static_assert` 一起改。
5. `kMaxHp = 4` 是一个状态包里最多带几只怪的血量。自制任务里会同时出现超过 4 只大型怪物的话，一并加大，布局同样要改。
6. `tests/link_test.cpp`：四人测试里加第 5 种怪的认领。然后跑 `sh build.sh all` 和 `sh build.sh netplay`（两个进程本机联调 16 秒）。

### 3.10 `tools/panel_preview.cpp`（面板离屏预览）

1. 截图列表里照冰呪龙加 `preview_moves_zinogre.png`、`preview_ai_zinogre.png`、`preview_camera_zinogre.png`；招式表长的再加一张 `_end`（滚到底）。
2. 按文件名选怪物的地方（`sn.find(L"velkhana")` 那串）加 `zinogre`。

### 3.11 `tests/config_test.cpp`

照「冰呪龙」那一段加一段「雷狼龙」，检查这些：
- `KindOf(94)`、`KindName`、`FirstTable`、`TableCount`、`KindOfTable`；
- `DefaultMon` 的移动动作、`aiAllow`：该放行的放行，普通攻击不放行；
- 默认招式表的条数，起飞、降落这类关键键位；
- 改几项写出去再读回来，不丢；
- `Control = 雷狼龙` 能认；
- 第 10 版的老 ini 升级后，补上了雷狼龙的整张表，原有设置不动；
- 「不用 L3+面键」那条检查的表列表（`for (int s : {kRajangMoves, ...})`）加上新表。

不用另外写的：
- 文件开头已有的「同一个键同一时刻只对应一招」「招式不占 WASD 和 Tab」会自动覆盖新表；
- 「默认配置写回去一字不差」会检查第 7.2 节有没有做对。

已有检查里要跟着改的：
- 「默认无敌开、全队消息关，四只怪各有一条内容」：要求每只怪默认都有 `PartyText`。新怪的 `[Zinogre]` 段里一定要写 `PartyText = 怪物由我操控`（7.2 节），说明文字里的「四只」改成「五只」。

### 3.12 可选

**自制任务**：新怪要进虚黑城的自制任务，见第 8 节（8.4 节是加新怪的部分）。

**玩家说明、README**：可以跟着改，文案先给作者审；版本号和发布包不要动（第 10 节）。

---

## 4. 填招式表（最核心的一步）

### 4.1 准备

用 `tools/moves_table.py`（1.3 节）生成对照表，再打开 mhwi-ai 网页的「招式表」页、`docs/emXXX-*.md` 的「AI 结构」一节对照着看。mhwi-ai 没有这只怪的，先按 1.4 节把名字定下来。

### 4.2 挑哪些招

**放进去：**
- `cat` 是 `attack`、并且有中文名的招式，优先 `key: true` 的；
- 玩家需要手动触发的 `state` 动作，比如雷狼龙的蓄电。

**不放：**

| 类别 | 原因 |
|---|---|
| 多段招式的后续段：名字带 `_CONTINUE`、`_END`、`_LOOP`、`_NEXT`、`_SECOND`，或以 `TO_` 开头的过渡段 | 只填第一段，后面游戏自己接。是不是游戏自己接，看 anno.js 的 `note` 和文档的 AI 结构 |
| 待机、移动、转身（`cat` 是 `move`、`turn`） | 插件自己处理 |
| 受击、陷阱、倒地、骑乘、死亡 | 交给 AI 放行（4.5） |
| 领地争夺 `GRAPPLE_WITH_*` | 插件的互斗逻辑处理（`control.cpp` 的「领地争夺」段） |
| 非战斗动作（捕猎、食欲不振、睡觉） | — |

**每张表最多 24 条**（4.3 的 24 个槽位）。招多就挑代表性强、视觉效果好的。

### 4.3 排键位：照黑龙的逻辑

每张表有 24 个槽位，「放什么」一栏是作者定的规则。后三列是现有默认配置里的招式名原文：

| 手柄 | 键鼠 | 放什么 | 黑龙两足 | 金狮子 | 冰呪龙地面 |
|---|---|---|---|---|---|
| Cross | Mouse1 | 轻攻击 | 小拍 | 三连拳 | 咬 |
| Circle | E | 尾巴类 | 甩尾 | 360旋转 | 回旋尾刺 |
| Square | Mouse2 | 基础远程（单发吐息、弹） | 单火球 | 跳跃气弹 | 直线吐息 |
| Triangle | R | 大范围远程、大吐息 | 正面地毯火 | 激光 | 粘鼠板（冻结吐息） |
| R1 | F | 重攻击 | 大拍 | 红手三连砸 | 尾刺 |
| R2 | Space | 冲撞 | 龙车 | 界王拳 | 车（冲撞） |
| L1+Cross ~ L1+R2 | Shift+同上 | **同一个键的加强版**（单发 → 多发，单段 → 连段） | 三火球（L1+□）、直线火（L1+R1）…… | 雷球（L1+□）、激光（激昂版）（L1+△）…… | 二连直线吐息（L1+□）、二连尾刺（L1+R1）…… |
| L1+Down / Right / Left / Up | Shift+C / X / Z / 1 | 其余招式 | 侧地毯火 / 吐痰 / 后仰跳投 / 捕食 | 小挠 / 回手掏（右） / 回手掏（左） / 抓取 | 造蛋糕（地面冰波） / 推推冰（直线冰爆） / 落冰 / 远距离冰爆（平行冰爆） |
| L1+L2 | Shift+Q | 会飞的：带攻击的起飞（没有这种招就放一招大动作）；不会飞的：其余招式 | 高台招式（切表） | 飞拳 | 飞天尾刺 |
| L1+L3 / L1+R3 | Shift+2 / Shift+3 | 其余招式 | — | 抓墙横扫激光（左，空气墙也是墙） / 抓墙横扫激光（右，空气墙也是墙） | 冻结尾刺（粘住后追击） / 小范围横扫冰 |
| Up | 1 | 进怒、状态切换 | 怒吼 | 红手（条件写「进怒」） | 冰甲强化（冰0→冰1） |
| Down | C | 状态切换、后撤 | 转四足 | 后跳 | 冰甲全开（→冰2） |
| Right / Left | X / Z | 特殊招、大招 | 主动下压 / 三连蓄力火 | 下压 / 超解 | 后撤尾刺（历战王） / 大招（历战王） |
| L2 | Q | 会飞的：**起飞**；不会飞的：位移招 | 起飞 | Z字跳 | 起飞 |

会飞的怪的**飞行表**：

| 键 | 放什么 |
|---|---|
| L2 | 降落 |
| L1+L2 | 带攻击的降落 |
| 十字键上 / 下 | 急速上升 / 急速下降 |
| 十字键右 / 左 | 空中侧步（右 / 左） |
| L1 + 同方向十字键 | 地面表里放在十字键上的状态招（比如冰甲），在空中改到这里 |
| 面键、R1、R2 | 和地面表一样的「轻攻击 / 尾巴 / 吐息 / 重攻击 / 冲撞」对应关系 |

**不能用的键：**
- 单独的 L3、R3：R3 开关自动瞄准，L3+R3 开关操控；
- Share、Options：Share+R3 开面板，Share 开关出招表；
- WASD、Tab、鼠标中键：分别是走路、出招表、自动瞄准；
- L3 + 面键：作者规定不用，测试会查。

不会飞的怪用不完 24 个槽也没关系，宁缺毋滥。

### 4.4 每行的写法

```
手柄 / 键鼠                = 动作编号[条件] ; 招式名
Cross / Mouse1            = 68            ; 咬
L1+Square / Shift+Mouse2  = 92+93         ; 二连直线吐息
L1+Square / Shift+Mouse2  = 91 怒前       ; 三火球
L1+Square / Shift+Mouse2  = 89 怒后       ; 三火球
Up / 1                    = 96 进怒       ; 红手
```

以上几行依次取自冰呪龙、冰呪龙、黑龙、黑龙、金狮子的默认表，只用来演示写法，不是同一张表。

**编号的写法：**
- 单个编号：放这一招，后续段游戏自己接。
- `a+b+c`：**连招**。前一段（连同游戏自己接的后续）放完再放下一段；名字带 MISS 或 0.5 秒没放出来就停。只在游戏不会自己接、但两招确实连得上时用，要实测。
- `a,b`：按顺序依次放，不看落空。很少用，黑龙高台表有这种写法。

**条件：**
- `怒前`、`怒后`：同一个键可以写两行，按当时发没发怒自动选，招式名写成一样的。
- `进怒`：放完让怪物进入愤怒状态。
- `P1`、`P2P3`：阶段条件，**只对黑龙有用**（`Phase()` 对其他怪恒为 1）。

**招式名：**
- `;` 后面的招式名就是 anno.js 的 `zh`，原样抄。
- 同一张表里**招式名要唯一**，只有上面这种「同一个键、按条件分版本」的才共用一个名字。原因：
  - 设置面板按招式名把几行并成一招；
  - 老配置升级时也按招式名判断「这招有没有」。

### 4.5 AI 放行（`DefaultMon` 的 `aiAllow`）

操控时 AI 照常在跑，它想放的动作只有在这个列表里才会放出来，别的都被拦下。

**要放行：**
- 受击、硬直、陷阱、倒地、抓钩、骑乘、死亡：不放行的话，怪物挨打不硬直、死了不倒；
- 环境反应：雪崩、落穴返回之类；
- 应该由游戏按自己的时机触发的机制动作：
  - 黑龙：进怒吼叫 4–6、转阶段 157–179、劫火 180–197；
  - 冰呪龙：按转阶段计数放的冰甲 133–137；
  - 煌黑龙：龙魂释放 133–136、终结审判 181–182。

**不放行：**
- 普通攻击：要放的话玩家可以在面板里自己开；
- 濒死逃跑：AI 自己选的，比如冰呪龙 203–206；
- 领地争夺 `GRAPPLE_WITH_*`：现有四只都没放行。

**现有四只的写法：**

| 怪 | aiAllow |
|---|---|
| 黑龙 | `{4,6},{74,74},{157,197},{217,305}` |
| 金狮子 | `{103,104},{142,221},{347,347}` |
| 煌黑龙 | `{53,107},{133,136},{181,182}` |
| 冰呪龙 | `{133,137},{141,202},{207,209}` |

**雷狼龙的起点（要实测）：** `{113,192},{218,221}`，即受击、陷阱、死亡、骑乘、抓钩，加雪崩和落穴返回。另外：
- 113–163 里的 120–131 是 `DAMAGE_COUNTER*`，从名字看是受击后的反击。先跟着受击段一起放行，实测时留意它会不会在没挨打时也放出来；
- 进超带电 55–57 是电量满了以后游戏演出的，如果拦下可能进不了超带电，大概率要放行；
- 蓄电 51–54 是让玩家自己按，还是交给 AI，问作者。

面板 AI 页的 `kAiZinogre` 分组要和这里的范围一致，组名写清楚是什么（受击、陷阱 / 死亡 / 骑乘 / ……）。

---

## 5. 镜头和移动参数（`DefaultMon`）

镜头是绕着一个椭圆转的：
- 椭圆中心离地 `CameraHeight`；
- 头那一侧半径 `BodyFront`、尾巴那一侧 `BodyBack`、两侧 `BodyWidth`；
- 镜头在椭圆外 `CameraMargin` 处。

先挑体型最接近的一只抄数，让人进游戏在面板的「镜头」页调好，再把调好的数写回默认值。

| 参数 | 黑龙 | 金狮子 | 煌黑龙 | 冰呪龙 | 说明 |
|---|---|---|---|---|---|
| CameraHeight | 900 | 300 | 400 | 350 | |
| BodyFront / Back / Width | 2000 / 2500 / 1200 | 700 / 800 / 450 | 2000 / 2400 / 1400 | 1700 / 2000 / 1200 | 中型怪（雷狼龙）可以从金狮子和冰呪龙之间取 |
| CameraMargin | 600 | 250 | 1100 | 950 | |
| CameraPitch | 100 | 100 | 40 | 40 | 往下看时镜头抬多高，大型飞龙调低 |
| TurnSpeed | 180 | 200 | 120 | 150 | 度/秒 |
| AimDistance | 3000 | 1200 | 2500 | 2500 | 招式瞄准点在前方多远 |
| LoopTime | 2.5 | 2 | 2 | 2 | `_LOOP` 循环段最多持续几秒 |
| EarForward / EarHeight | 1500 / 1000 | 300 / 250 | 800 / 500 | 700 / 400 | 听声音的位置（靠近头） |
| SoundBoost | 200 | 110 | 150 | 150 | 操控时声音放大的百分比 |
| CancelPercent | 100 | 55 | 100 | 100 | 招式放到百分之几可以按下一招打断 |
| FlyMove | 12 | 0 | 21 | 20 | 飞行时推摇杆用的移动动作（会飞的才有用；找 `GLIDE_DIRECT_MOVE`、`FLY_MOVE` 之类） |
| RunAction | 0 | 10 | 0 | 0 | 按住 L1 推摇杆跑的动作（金狮子 10 是冲锋）。雷狼龙可以试 `DASH` 9。ini 里只有金狮子写这一行，新怪要用的话见 3.2 节 |
| NearDistance | 1500 | 600 | 800 | 800 | 目前只有黑龙的远近版本招用得上 |
| PreInput | 2 | 2 | 2 | 2 | 预输入窗口（秒），2 = 不限，一般不用改 |

另外还有 `CameraForward`、`CameraShoulder`（都是 0）、`CameraFollow`（1），四只都一样，照抄即可。

---

## 6. 新怪专属的设置（没有就跳过）

黑龙有劫火伤害、扇形火伤害；煌黑龙有审判伤害、「越飞越高」彩蛋。新怪如果有需要单独调的机制，比如雷狼龙的超带电：
1. `Config` 加字段；
2. `ParseConfig` / `ConfigText` 加一行；
3. `PageSettings` 里只在 `c.control == kKindZinogre` 时显示滑条；
4. 要不要进房间同步（影响对局的才同步），问作者。

**加新设置项、改面板文字前，先把文案给作者看。** 面板上的字要简洁、书面，不要口语和解释性的小字。

---

## 7. 构建、默认配置、预览

### 7.1 构建和测试

需要 [w64devkit](https://github.com/skeeto/w64devkit)，`build.sh` 默认在 `D:\w64devkit`，在 Git Bash 里跑：

```sh
sh build.sh all        # 跑全部单元测试，再编出 out/JureiSojutsu.dll、QuestLoaderFix.dll、JureiNetTest.dll
sh build.sh netplay    # 改了联机协议时：两个进程用假 Steam 本机联调
sh tools/preview.sh    # 设置面板离屏画成 out/preview_*.png，改了面板一定要看
```

### 7.2 重新生成默认配置 `kDefault`

`src/config.cpp` 的 `kDefault` 必须和 `ConfigText(DefaultConfig())` 的输出**一字不差**，`config_test` 会查。不要手工对齐空格，用 `tests/gen_default.cpp` 生成：

1. 先在 `kDefault` 里大致写好新段：`[General]` 的新两行、`[Zinogre]` 段、`[ZinogreMoves]` 表，把 `Version` 改成新版本号。只要能被 `ParseConfig` 读对就行，排版不用管。
   - `[Zinogre]` 段里**必须有** `PartyText = 怪物由我操控`：全队消息的默认内容只写在 `kDefault` 里，`DefaultMon` 不管它，漏了测试会报「四只怪各有一条内容」不通过；
   - 镜头、移动、AI 放行这些值，`[Zinogre]` 段里写的要和 `DefaultMon` 一致。
2. 编译并运行生成器：
   ```sh
   export PATH="/d/w64devkit/bin:$PATH"
   g++ -O2 -std=c++17 -static -Isrc -o out/gen_default.exe tests/gen_default.cpp src/config.cpp src/keys.cpp
   ./out/gen_default.exe > out/default_new.ini
   ```
   Windows 下 stdout 会把换行写成 CRLF，下面的脚本会处理。
3. 转成 C 字符串，替换 `kDefault` 的内容。在仓库根目录用 Python 跑：
   ```python
   import io
   bs = chr(92)
   text = io.open('out/default_new.ini', encoding='utf-8', newline='').read().replace('\r', '')
   lines = text.split('\n')[:-1]
   lit = ['    "' + l.replace(bs, bs + bs).replace('"', bs + '"') + bs + 'r' + bs + 'n"' for l in lines]
   io.open('out/kdefault_lit.txt', 'w', encoding='utf-8', newline='\n').write('\n'.join(lit) + '\n')
   ```
   用 `out/kdefault_lit.txt` 的内容替换 `const char* const kDefault =` 和 `;` 之间的所有行，最后一行末尾补上 `;`。
4. 再跑 `sh build.sh all`，「默认配置写回去一字不差」应该通过。

这套流程在现有代码上验证过：生成的结果和现在的 `kDefault` 逐行相同。

**编码和换行：**
- 源码是 UTF-8、LF 换行（`.gitattributes` 是 `text=auto`），`src/config.cpp` 里的中文直接写在字符串里；
- 插件写出的 ini 是 UTF-8 带 BOM、CRLF 换行，`kDefault` 里每行末尾的 `\r\n` 就是这么来的；
- **不要用 Git Bash 的 sed 改玩家的 ini**，会把 `\r` 吃掉。要改就用 Python 按字节改，而且不要覆盖玩家自己的 ini。

---

## 8. 自制任务：让怪物在虚黑城同场

插件附带的自制任务都在虚黑城（地图 st417），出现在自由任务 MR★6 的列表里：

| 编号 | 任务 |
|---|---|
| 90417 | 黑龙与激昂金狮子 |
| 90419 | 黑龙与煌黑龙 |
| 90420 | 激昂金狮子与煌黑龙 |
| 90422 | 黑龙与历战王冰呪龙 |
| 90423 | 激昂金狮子与历战王冰呪龙 |
| 90424 | 煌黑龙与历战王冰呪龙 |
| 90425 | 百炼成钢 龙争虎斗（四只同场） |

90418、90421 是删掉的普通金狮子版本，编号空着，**不要复用**；仓库作者只要激昂金狮子的任务。新任务从 **90426** 往后排。

游戏里的任务列表按编号排。发出去过的编号不要改：玩家覆盖安装时旧文件删不掉，改了编号会多出一个重复的任务。

### 8.1 原理

- **加载**：`QuestLoaderFix.dll`（源码 `questfix/`，随发布包）在**游戏启动时**扫一遍 `nativePC\quest`，把编号 90000 及以上的 `questData_*.mib` 登记进自由任务列表。所以：
  - 编号必须 ≥ 90000；
  - 新任务装好后要**重开游戏**才会出现；
  - 登记结果写在 `nativePC\plugins\QuestLoaderFix.log`（「任务：已登记 questData_90423.mib」）。
- **一个任务由三类文件组成**，全部由 `tools/make_quest.py` 从原版文件改出来，不要手工编辑二进制：

| 文件 | 路径（相对 `nativePC\`） | 内容 |
|---|---|---|
| 任务数据 | `quest\questData_<编号>.mib` | 地图、时间、目标、怪物槽 |
| 出生点 | `quest\enemy\boss\<模型>_st417_<sobj 号>.sobj` | 怪物站在哪、朝哪 |
| 文本 | `common\text\quest\q<编号>_<语言>.gmd`，14 种语言各一份 | 任务名、目标、失败条件、委托人、简介 |

- **底板**：所有任务都拿黑龙的原版任务 51612（虚黑城）改。怪物槽从含这只怪的原版任务里整格抄（体力、攻击倍率跟原版一样）。出生点从这只怪在别的地图的原版 sobj 改坐标。

### 8.2 准备

1. **Python 3 和 pycryptodome**（mib 是 Blowfish 加密的）：`py -3 -m pip install pycryptodome`。
2. **原版文件**解到本地 `gamedata/orig`，保持游戏里的相对路径，比如 `gamedata/orig/quest/questData_51612.mib`。
   - 需要哪些文件，见 `make_quest.py` 开头注释里的 `chunkx.py get` 命令。
   - `gamedata/` 在 `.gitignore` 里，**不能提交、不能上传**。
   - 解包工具有两个，都要额外的东西，**先问仓库作者**：
     - 本仓库 `tools/chunkx.py`：借游戏 exe 里的 Oodle，要 `out/oodle_run.exe`（源码 `tools/oodle_run.cpp`）和游戏内存镜像 `gamedata/mhw_1523.img`，都不在仓库里；
     - mhwi-ai 的 `tools/mhw_chunk.py`：要 `oo2core_8_win64.dll`，游戏没带，不要自己从网上找。
3. 先不改任何东西跑一遍 `py -3 tools/make_quest.py`，确认能生成、自检通过。

### 8.3 加一个任务（怪物都是已有的）

全部改动都在 `tools/make_quest.py` 顶部。

**1. 站位：`SPAWNS`**

加一条 `(怪, sobj 号): (x, y, z)`。
- 坐标单位是厘米（2500 = 25 米）。
- 同一种怪站不同位置用不同的 sobj 号；同一个位置几个任务共用一个文件，不用重复加。
- 现成的点：
  - `FAT_POS`：黑龙原版出生点；
  - `RAJ_POS`：离 `FAT_POS` 约 18 米；
  - `FAR_POS`：离 `FAT_POS` 约 25 米；
  - 正方形四角 `NW` / `NE` / `SW` / `SE`：90425 用的，互相 35 米。
- 自己挑点（依据写在 `SQUARE_CENTER` 上面的注释里）：
  - 地面大致是 x −2700 ~ 5300、z 200 ~ 7500，中心约 (1300, 3800)；
  - **z 1600 ~ 1880 有一道导航网格分割线**，出生在线北边（z 更小）的怪过不来，北边的点要离线一个身位以上；
  - 南边到 z 6600 实测没问题；
  - 两只大型怪物之间留 18 米以上。
- 朝向默认 0（和黑龙原版一样）。要面朝场地中心，把这个点加进 `FACE_CENTER`，朝向按 `SQUARE_CENTER` 自动算。

**2. 任务：`QUESTS` 或 `ALL_QUESTS`**

- **两只同场**：在 `QUESTS` 里加 `(编号, (怪 1, sobj 号), (怪 2, sobj 号))`。目标是两个「讨伐」，都要完成。
- **三只及以上**：在 `ALL_QUESTS` 里加 `(编号, (简体名, 繁体名, 英文名), ((怪, sobj 号), ...))`。
  - 目标是「狩猎所有目标」；
  - 改成「顺序出现」，所有槽都开场强制出现（四只同场实测正常）；
  - 最多 5 只。

**3. 文案**

| 第几条 | 内容 | 两只同场 | 三只及以上 |
|---|---|---|---|
| 0 | 任务名 | 「A与B」 | `ALL_QUESTS` 里自己起 |
| 1 | 目标 | 「讨伐A与B」 | 「狩猎所有目标」 |
| 2 | 失败条件 | 沿用原版 51612 | 同左 |
| 3 | 委托人 | `CLIENT`（goldenplums） | 同左 |
| 4 | 简介 | 「A与B同时出现。」 | 「A、B与C同时出现。」；要专门写的放进 `DESC`（90425 就是） |

- 两只同场的由 `texts()` 按模板生成，多只的由 `texts_all()` 生成，怪物名取 `MON` 里的 `names`。
- 中文简体、繁体各一份，其余 12 种语言都用英文。
- **简介最多 3 行，中文每行不超过 28 个字，英文每行不超过 59 个字符**，用 `\r\n` 手动换行（原版任务就是这样，超了会出框）。`check()` 会检查。
- **任务名和简介先给仓库作者审，审过再生成。**

**4. 生成和自检**

```sh
py -3 tools/make_quest.py
```

- 输出 `out/quest/nativePC/…`（散文件）和 `out/咒灵操术 自制任务.zip`。
- 脚本会回读自检：编号、怪物、目标、sobj 号、出生坐标和朝向都对，用到的出生点文件都在。
- 有 `out/黑龙与激昂金狮子 任务.zip`（最早发出去的包）时，还会检查 90417 和它逐字节一致，输出「90417 和旧包一致」。
- 最后会列出每个任务的怪物、出生点文件和坐标，对一遍。
- 已有的任务文件不应该变。可以拿发布包里的同名文件逐字节比一下。

**5. 装进游戏实测**

- `py -3 tools/make_quest.py --install` 会同时写进游戏的 `nativePC`（路径写死在脚本的 `GAME_NATIVE`，换电脑要改）。
- 装完**重开游戏**。
- 测试由人来做，清单：
  1. 自由任务 MR★6 里能看到新任务；`QuestLoaderFix.log` 里有「任务：已登记 questData_<编号>.mib」；
  2. 任务名、目标、委托人、简介显示正常，没有出框；
  3. 进任务后每只都出现；`JureiSojutsu.log` 里每只怪的「站位：X 在 (x,y,z)，朝向 N°」和设定一致；
  4. 没有怪被困在导航网格分割线北边过不来；
  5. 开场定身生效（日志「定身：」），有人开始操控后放开（见 8.5）；
  6. 讨伐完目标，任务正常结算。

**6. 打包**

- `tools/make_zip.py` 的 `QUEST_IDS` 加上新编号；
- `dist/说明.txt`、README 里的任务列表跟着改，文案同样先给作者审。

### 8.4 让一种新怪也能进任务

先在 `make_quest.py` 里加上这只怪，再照 8.3 加任务。

1. **常量**：在 `FATALIS, FURIOUS, ALATREON, VELKHANA = ...` 旁边加 `ZINOGRE = 94`（种类编号）。
2. **`MON` 字典**：加四项。
   - `file`：模型 key，比如 `em057_00`；
   - `quest`：一个含这只怪的原版任务编号，**槽 0 必须是它**（`mon_slot()` 会检查）。可以用 mhwi-ai 的 `tools/questdata.py <种类编号>` 找，挑等级、体力合适的。现有几只抄的是：黑龙 51612、激昂金狮子 51607、煌黑龙 51611、历战王冰呪龙 66850（活动任务「雪花沉睡」）；
   - `icon`：任务图标编号，从上面那个原版任务的 mib 里读（解密后 0x48 起是 5 个 u16 图标）；
   - `names`：简体、繁体、英文名，用游戏里的官方译名。
3. **出生点 sobj**：写一个 `make_sobj_zinogre(pos, yaw, name)`，并在 `make_sobj()` 里分派。
   - 原版虚黑城只有黑龙的 sobj，别的怪都是拿它们在别的地图的 sobj 改：
     - 坐标改到虚黑城；
     - 末尾的区域点（`cEmDesireSetter`）换成黑龙在虚黑城的那一组；
     - setter 唯一编号换掉，免得和别的撞。
   - 不同来源的 sobj 结构不一样，偏移和 `assert` 要照实际文件重写：
     - 金狮子、冰呪龙用的是斗技场 st202 的单怪格式，照 `make_sobj_rajang` / `make_sobj_velkhana`；
     - 煌黑龙用的是带两个 `cEmDesireSetter` 的 st416 格式，照 `make_sobj_alatreon`。
   - 优先找这只怪在斗技场（st202）的 sobj，格式和金狮子、冰呪龙一样，改起来最省事。
   - `check()` 里按怪物读编号的偏移（`0xC6 if em in (ALATREON, FATALIS) else 0xBA`）也要按新格式补上。
4. **原版文件**：把新用到的原版任务 mib、sobj 加进开头注释的 `chunkx.py get` 命令，解到 `gamedata/orig`。

### 8.5 开场定身

自制任务里，有人开始操控之前怪物原地待机，免得开场就打起来。逻辑在 `control.cpp` 的 `UpdateHold`。

- **现在的触发条件**：场上有黑龙或煌黑龙，并且至少两只大型怪物。原版没有这种组合，所以等于「在自制任务里」。
- 插件读不到当前任务编号和地图，只能这样近似判断。
- **新组合里没有黑龙、煌黑龙的，开场不会定身**。90423（激昂金狮子与历战王冰呪龙）就是这样。
- 要改条件的话，注意别在原版的多怪任务里误触发。比如指引之地会有好几只大型怪物同场。改之前问仓库作者。

### 8.6 格式速查（要改脚本时用）

**mib**：Blowfish-ECB，加解密前后每 4 字节翻转字节序，密钥是脚本里的 `KEY`。冰原版本解密后 0x450 字节。

| 偏移 | 内容 |
|---|---|
| 0x0A | 任务编号 |
| 0x1B | 地图编号（417 = 虚黑城） |
| 0x43 | 限制时间（分钟） |
| 0x48 | 5 个任务图标（u16，空位 127） |
| 0x57、0x5F | 目标 1、2，格式 `<BBHHH`：讨伐 = (0x21, 0, 0, 怪物编号, 1)；狩猎所有目标 = (0x01, 0x04, 0, 0, 只数) |
| 0x67 | 需要完成几个目标 |
| 0x84 | 任务类型：2 = 讨伐（表格出现，只保证槽 0、1 出现），0x10 = 顺序出现 |
| 0xB0 + 0x41·i | 怪物槽 i：+0 怪物种类编号，+4 sobj 号，+0xD 体力行号 |
| 0x290 + 4·i | 槽 i 的出现规则：0 开场强制出现，3 地图空了才出现，5 延迟出现，6 不出现 |

**sobj**：`cEmSetter` 后面跟着 setter 参数。
- 0x2A：setter 位置（3 个 float）；
- 0x36：欧拉角，Y 分量是朝向（度），前方 = (sin, cos)；
- 出生坐标在哈希 `c8b3420e` 之后；
- 末尾是 `cEmDesireSetter` 区域点，每条 0x30 字节；
- 原版 setter 唯一编号 = `crc32("quest\enemy\boss\<文件名不带扩展名>") ^ 0xFFFFFFFF`（见 `path_uid()`）；
- 怪物编号、唯一编号的偏移随格式不同，看各个 `make_sobj_*` 里的 `assert`。

**gmd**：只改三处，键名、哈希不动（见 `make_gmd()`）：
- 字符串块；
- 头部 +32 处的字符串块长度；
- 头部 +40 起的文件名 `q51612` 换成 `q<编号>`。

### 8.7 别的地图

现在只做过虚黑城。换地图要换底板任务（那张地图的原版任务）、区域点和站位，没做过，先问仓库作者。

---

## 9. 交付：给人的实机测试清单

你测不了游戏。交付时把这份清单交给人，请他进游戏后把 `nativePC\plugins\JureiSojutsu\JureiSojutsu.log` 发回来。插件每次开游戏都会重写这个日志。

1. **加载：**
   - 聊天框出现「咒灵操术 X 已加载」；
   - 日志第二行「配置：已加载（……）」里新怪的招式键条数对；
   - 老 ini 会自动升级：日志里有「配置：已升级，已补充新招式」，ini 里多出 `[Zinogre]` 段和招式表，原来的设置不变。
2. **开始操控：** 进有这只怪的任务，面板「操控」选它，按 L3+R3（F6）。日志里应该有：
   - `动作表：雷狼龙 N 个，读取 … ms`，并生成 `actions_94.txt`，和 ActionDumps 对一下；
   - `操控：雷狼龙待机 1（ACTION::IDLE），走路 3（ACTION::WALK），转身 …`：编号和名字都要对；
   - `操控：开始，雷狼龙 …`。
3. **移动：** 推摇杆走路、急转弯、停下回待机，镜头跟得住。
4. **每个招式键：**
   - 都能放出来，日志 `操控：发起动作 N（ACTION::…）`；
   - 多段招后续段游戏会自己接；
   - 连招能连上；
   - `怒前` / `怒后` 版本切得对。
5. **会飞的：**
   - 起飞后出招表换成飞行表，落地换回来；
   - 日志里的「姿态：」「飞行：」和画面一致；
   - 不会出现地上放空中招、瞬移回天上。
6. **AI 放行：**
   - 被别的怪打会硬直、会倒地；
   - 受击时手柄不会被交还给猎人；
   - 血量到 0 会死，死了自动停止操控；
   - 机制动作（雷狼龙的进超带电）会按游戏的时机发生。
7. **面板：** 招式、AI、镜头、设置四页显示正常，改完立即生效、写进 ini。
8. **联机**（改了协议时必测，至少两人，都装新版）：
   - 各自认领不同的怪，聊天框提示「咒灵操术：<玩家名> 操控雷狼龙」；
   - 非房主操控时动作、朝向、瞄准同步；
   - 房间设置（血量、受击硬直）谁改都同步。
9. **自制任务**（加了任务的）：按 8.3 节第 5 步的清单测。

日志里常用的前缀：
- `操控：`、`姿态：`、`飞行：`：本机操控；
- `联机：`：认领、驱动方、丢包；
- `定身：`：开场定身；
- `互斗：`：领地争夺；
- `血量：`、`受击硬直：`：设置生效。

---

## 10. 提交给本仓库（推荐）

做完了，**推荐向本仓库提 PR**，不要另外发一个分支版本。原因：
- 合进主线后，所有玩家用同一个版本就能玩到新怪；
- 联机协议号、配置文件版本号只有一条主线，才不会出现几个版本各自加怪、互相连不上、配置升级打架的情况。

**仓库**：<https://github.com/goldenplums2003/MHWI-JureiSojutsu>

**流程**：
1. fork 本仓库，从 `main` 拉一个分支，比如 `add-zinogre`；
2. 照本文改完，`sh build.sh all` 全部通过；
3. 提交，作者署名用你的用户自己的 GitHub 身份；
4. 向本仓库的 `main` 开 PR。

**开 PR 之前先征得你的用户同意。** PR 是公开的，用的是他的 GitHub 账号。

**一个 PR 只做一件事**：加一只怪，或者加一组任务，方便审。

**PR 描述里写清楚**：
1. 加了哪只怪：中文名、种类编号、模型 key，会不会飞，几张招式表；
2. 招式名来源：用的是 mhwi-ai 哪个 anno.js；mhwi-ai 没有的，附草稿表（1.4 节），说明谁确认过；
3. `sh build.sh all` 的结果（贴最后几行输出）；
4. 设置面板的预览截图：`sh tools/preview.sh` 生成的 `out/preview_*.png` 里新怪的那几张，贴在 PR 描述里；
5. 实机测试结果：按第 9 节的清单逐项写，附 `JureiSojutsu.log` 的相关片段，**没测的项明说没测**；
6. 改了联机协议的，写明「协议 N → N+1，旧版连不上，所有玩家要一起更新」；
7. 加了任务的：编号、站位、任务名和简介；
8. 拿不准、需要作者决定的地方，单独列出来。

**不要放进 PR**：
- 从游戏解出来的任何文件：`gamedata/`、`actions_*.txt`、THK、nack、原版 mib / sobj / gmd；
- `out/` 下的构建产物：DLL、zip、预览图（预览图贴在描述里，不提交）；
- 玩家的 `JureiSojutsu.ini`、完整日志；
- `tools/moves_table.py` 生成的 tsv。

**不要改**：版本号（`src/main.cpp` 的 `kVersion`、`tools/make_zip.py` 的 `VER`、`dist/说明.txt` 的标题），也不要发 Release。这些由仓库作者合并后决定。

面向玩家的文字（面板、任务文案、`dist/说明.txt`、README 的介绍）可以在 PR 里一起改，但作者可能会重写。按 0.1 节的要求写：简洁、书面，不加解释性的小字。

---

## 11. 常见坑

- **`VirtualQuery` 在这个游戏里很慢**（一次约 150 微秒，大块内存几毫秒）。不要在每帧或循环里大量调 `Readable`。读动作名已经缓存了可读区间（`LoadNames`），新代码照这个做。
- **动作名没有姿态前缀。** 除了黑龙（`L2_` / `L4_` / `FLY_`），别的怪都是 `ACTION::IDLE` 这种，按 `Base()` 去掉 `ACTION::` 后判断。
- **同名动作的编号每种怪都不一样**（雷狼龙 WALK 是 3，冰呪龙是 5）。一律按名字找，找不到再用编号兜底。
- **亚种要先比动作表**再决定并不并。并了就在 `KindOf` 里让两个编号返回同一个 Kind；`mons::Name` 可以分开显示（金狮子 / 激昂金狮子）。
- **怪物之间打架**（AI 模式 0x14）：
  - 对方没有配套的互斗动作时，游戏会让对方直接倒地、撞墙；
  - 插件在 `control.cpp`「领地争夺」段里处理过，原理见 `src/game.h` 的注释；
  - 新怪如果反复被放倒或卡住不动，先看日志里的「互斗：」。
- **受击期间游戏不调 AI 更新。** 插件靠主循环续心跳（`control::MainTick`），并用 `Reaction()` 认出受击类动作，等它做完再接手。`Reaction()` 只看名字里有没有 `DAMAGE`、`RIDE`，或是 `_DIE` / `ACTION::DIE`。现有几只的受击、抓钩、骑乘、陷阱动作都符合（抓钩叫 `DAMAGE_CLAW_GRAB_*`），新怪的动作表里要是有名字不带这几个词的受击类动作，得加进 `Reaction()`。
- **mhwi-ai 的节点编号和游戏日志对不上**，插件只用动作编号，不用节点号。
- **改了联机包，四个人都要换新版。** 玩家说明里「装了插件的人版本要一致」那句是认真的。

---

## 12. 参考：已有四只怪是怎么做的

| | 黑龙 | 金狮子 | 煌黑龙 | 冰呪龙 |
|---|---|---|---|---|
| 种类编号 | 101 | 91 / 92 | 87 | 79 |
| 招式表 | `[L2]` `[L4]` `[Fly]` `[High]` | `[RajangMoves]` | `[AlatreonMoves]` `[AlatreonFly]` | `[VelkhanaMoves]` `[VelkhanaFly]` |
| 姿态判断 | 动作名前缀 + `SWITCH_*` | 只有一种 | 手写编号表 `AlatreonEnd`（照 mhwi-ai 的 G005 / G008 / G204 / G205） | 动作名 + 游戏飞行标志 `+0x1128` |
| 特例 | 阶段、高台、远近左右版本、劫火伤害、扇形火 | 冲锋（RunAction）、可按招打断的后摇 | 起飞 14 后切飞行、龙魂释放 134 等游戏接主段、审判伤害、彩蛋 | 尾刺后的连招、`TO_` 过渡段游戏自己接 |
| 招式名来源 | 社区叫法（早期作者自己定的） | mhwi-ai `docs/em023-furious-rajang.md` | mhwi-ai `docs/em050-alatreon.md` | mhwi-ai `web/data/em124_00.anno.js`（**新怪照这个做**） |

最完整、最新的样板是**冰呪龙**。动手前把 `config.cpp` 里 `[Velkhana]`、`[VelkhanaMoves]`、`[VelkhanaFly]` 的默认配置，以及 `control.cpp` 里 `kKindVelkhana` 的所有分支读一遍。
