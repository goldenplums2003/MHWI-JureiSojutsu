#include "config.h"
#include "keys.h"
#include "pad.h"

#include <windows.h>
#include <xinput.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace {

const char* const kDefault =
    "; 咒灵操术 设置（改完保存即生效，也可以在游戏里打开设置面板修改）\r\n"
    "\r\n"
    "[General]\r\n"
    "Version = 11          ; 设置文件的格式，别改\r\n"
    "Control = 黑龙        ; 操控哪只：黑龙、金狮子、煌黑龙 或 冰呪龙\r\n"
    "ButtonStyle = PS      ; 出招表的按键名：PS 或 Xbox\r\n"
    "Toggle = L3+R3        ; 手柄：开始 / 停止操控\r\n"
    "ToggleKey = F6        ; 键盘：开始 / 停止操控\r\n"
    "Panel = Share+R3      ; 手柄：打开设置面板\r\n"
    "PanelKey = F7         ; 键盘：打开设置面板\r\n"
    "HpBar = 1             ; 左上角显示操控的怪物的血条（盖住猎人血条）\r\n"
    "HpBarX = 100          ; 血条位置和长度（按 1080p 算）\r\n"
    "HpBarY = 22\r\n"
    "HpBarWidth = 500\r\n"
    "MonsterHpBar = 1      ; 右上角显示其他大型怪物的血条\r\n"
    "FatalisHp = 100       ; 黑龙血量（原本的百分之几，100 = 不改）\r\n"
    "RajangHp = 100        ; 金狮子血量（原本的百分之几，100 = 不改）\r\n"
    "AlatreonHp = 100      ; 煌黑龙血量（原本的百分之几，100 = 不改）\r\n"
    "VelkhanaHp = 100      ; 冰呪龙血量（原本的百分之几，100 = 不改）\r\n"
    "FatalisFlinch = 100   ; 黑龙被其他怪物打中时的硬直（百分比，100 = 不改）\r\n"
    "RajangFlinch = 30     ; 金狮子被其他怪物打中时的硬直（百分比，100 = 不改）\r\n"
    "AlatreonFlinch = 100  ; 煌黑龙被其他怪物打中时的硬直（百分比，100 = 不改）\r\n"
    "VelkhanaFlinch = 100  ; 冰呪龙被其他怪物打中时的硬直（百分比，100 = 不改）\r\n"
    "Invincible = 1        ; 操控时猎人无敌\r\n"
    "HideHunter = 1        ; 操控时隐藏自己的猎人\r\n"
    "ShiftNovaDamage = 50  ; 转阶段劫火对其他怪物的伤害（百分比，100 = 不改）\r\n"
    "NovaDamage = 50       ; P3 劫火对其他怪物的伤害（百分比，100 = 不改）\r\n"
    "FanFireDamage = 100   ; 黑龙扇形火对其他怪物的伤害（百分比，100 = 不改）\r\n"
    "JudgmentDamage = 20   ; 煌黑龙审判对其他怪物的伤害（对方最大血量的百分比，0 = 不打）\r\n"
    "NovaClimb = 0         ; 彩蛋：煌黑龙空中龙魂释放只放起手，连着按越飞越高\r\n"
    "PartyMessage = 0      ; 开始操控时发全队消息（内容在各怪物的 PartyText）\r\n"
    "\r\n"
    "[Fatalis]             ; 黑龙\r\n"
    "CameraHeight = 900    ; 镜头转动中心的高度\r\n"
    "CameraForward = 0     ; 转动中心前后位置（负数往尾巴挪）\r\n"
    "BodyFront = 2000      ; 镜头在头那一侧时的距离\r\n"
    "BodyBack = 2500       ; 镜头在尾巴那一侧时的距离\r\n"
    "BodyWidth = 1200      ; 镜头在两侧时的距离\r\n"
    "CameraMargin = 600    ; 镜头离身体多远\r\n"
    "CameraShoulder = 0    ; 镜头左右偏移（0 = 怪物在画面正中）\r\n"
    "CameraPitch = 100     ; 镜头随视线抬高的比例（100 = 完全跟随，调小 = 往下看时镜头抬得低些）\r\n"
    "CameraFollow = 1      ; 镜头跟随操控的怪物（0 = 用游戏原本的镜头）\r\n"
    "TurnSpeed = 180       ; 转身速度（度/秒）\r\n"
    "AimDistance = 3000    ; 招式瞄准距离\r\n"
    "LoopTime = 2.5        ; 龙车等持续动作的时长（秒）\r\n"
    "CancelPercent = 100   ; 取消后摇：招式放到百分之多少后可以按下一招打断（100 = 必须放完）\r\n"
    "PreInput = 2          ; 预输入窗口：离能接下一招不到多少秒时按的招才排队，更早按的作废（2 = 不限）\r\n"
    "EarForward = 1500     ; 听声音的位置：前方多远\r\n"
    "EarHeight = 1000      ; 听声音的位置：离地多高\r\n"
    "SoundBoost = 200      ; 操控时声音放大（100 = 不放大）\r\n"
    "NearDistance = 1500   ; 小拍、大拍、大咬按目标远近自动选版本：比这近用近身版\r\n"
    "FlyMove = 12          ; 飞行时推摇杆用的移动动作（12 = 飞天调位，0 = 只原地转向）\r\n"
    "AiFilter = 1          ; 进怒、被动下压、硬直、转阶段和劫火交给游戏按原本的时机触发\r\n"
    "AiAllow = 4-6,74,157-197,217-305 ; 放行的动作编号（4~6 进怒吼叫，74 被动下压，157~179 转阶段，180~197 劫火，217~305 硬直、倒地、骑乘）\r\n"
    "PartyText = 怪物由我操控 ; 开始操控时发的全队消息（不能有分号）\r\n"
    "\r\n"
    "; 招式按键：手柄 / 键鼠 = 动作编号 条件 ; 招式名\r\n"
    "; 多段招式只填第一段，后面游戏自己接。用 + 连起来的是连招（如 97+111+113）：一段放完再放下一段，落空就停。\r\n"
    "; 条件：P1、P2P3 等 = 只在这些阶段；怒前 / 怒后 = 只在没发怒 / 发怒时；进怒 = 放完让怪物进入愤怒状态。\r\n"
    "; 同一个键可以写好几行，按当时的阶段和怒自动选。\r\n"
    "; 手柄：左摇杆走路，右摇杆转镜头，R3 开关自动瞄准，Share 显示 / 隐藏出招表。\r\n"
    "; 键鼠：WASD 走路，鼠标转镜头，鼠标中键开关自动瞄准，Tab 显示 / 隐藏出招表。\r\n"
    "; 手柄按键名：Cross Circle Square Triangle L1 R1 L2 R2 L3 R3 Up Down Left Right（也认 Xbox 的 A B X Y LB RB LT RT LS RS）。\r\n"
    "; 键鼠按键名：Mouse1~Mouse5（左键、右键、中键、两个侧键）、字母、数字、Space、Tab、Shift、Ctrl、Alt。\r\n"
    "; 组合用 + 连接；只用手柄或只用键鼠的，另一边写 - 或不写。\r\n"
    "; 小拍、大拍、大咬按目标远近，正面地毯火、360度火按目标在左边还是右边，自动换成对应的版本。\r\n"
    "; [High] 是高台招式：两足时按「高台招式」切过去，按「返回」切回来（值写「高台」「两足」的就是切换键）。\r\n"
    "\r\n"
    "[L2]                  ; 黑龙两足站立\r\n"
    "Cross / Mouse1            = 34            ; 小拍\r\n"
    "Circle / E                = 76            ; 甩尾\r\n"
    "Square / Mouse2           = 88            ; 单火球\r\n"
    "Triangle / R              = 131           ; 正面地毯火\r\n"
    "R1 / F                    = 35            ; 大拍\r\n"
    "R2 / Space                = 37 P1         ; 龙车\r\n"
    "R2 / Space                = 49 P2P3       ; 龙车\r\n"
    "L1+Cross / Shift+Mouse1   = 137 P1        ; 孕吐\r\n"
    "L1+Cross / Shift+Mouse1   = 138 P2P3      ; 孕吐\r\n"
    "L1+Circle / Shift+E       = 134 P3        ; 左右火\r\n"
    "L1+Square / Shift+Mouse2  = 91 怒前       ; 三火球\r\n"
    "L1+Square / Shift+Mouse2  = 89 怒后       ; 三火球\r\n"
    "L1+Triangle / Shift+R     = 154           ; 扇形火\r\n"
    "L1+R1 / Shift+F           = 135           ; 直线火\r\n"
    "L1+R2 / Shift+Space       = 136           ; 前进S火\r\n"
    "L1+Down / Shift+C         = 140           ; 侧地毯火\r\n"
    "L1+Right / Shift+X        = 81 P3         ; 吐痰\r\n"
    "L1+Left / Shift+Z         = 107           ; 后仰跳投\r\n"
    "L1+Up / Shift+1           = 208 P3        ; 捕食\r\n"
    "L1+L2 / Shift+Q           = 高台          ; 高台招式\r\n"
    "Up / 1                    = 4             ; 怒吼\r\n"
    "Down / C                  = 30            ; 转四足\r\n"
    "Right / X                 = 73            ; 主动下压\r\n"
    "Left / Z                  = 100 P3        ; 三连蓄力火\r\n"
    "L2 / Q                    = 17            ; 起飞\r\n"
    "\r\n"
    "[L4]                  ; 黑龙四足\r\n"
    "Cross / Mouse1            = 78            ; 小咬\r\n"
    "Circle / E                = 77            ; 尾砸\r\n"
    "Square / Mouse2           = 93            ; 单火球\r\n"
    "Triangle / R              = 84            ; 正面地毯火\r\n"
    "R1 / F                    = 79            ; 大咬\r\n"
    "R2 / Space                = 53 P1         ; 龙车\r\n"
    "R2 / Space                = 68 P2P3       ; 龙车\r\n"
    "L1+Cross / Shift+Mouse1   = 155 P3        ; 360度火\r\n"
    "L1+Circle / Shift+E       = 153           ; 后退S火\r\n"
    "L1+Square / Shift+Mouse2  = 96 怒前       ; 三火球\r\n"
    "L1+Square / Shift+Mouse2  = 94 怒后       ; 三火球\r\n"
    "L1+Triangle / Shift+R     = 152           ; 前进S火\r\n"
    "L1+R1 / Shift+F           = 130 P1 怒前   ; 蓄力火\r\n"
    "L1+R1 / Shift+F           = 129 P2P3 怒前 ; 蓄力火\r\n"
    "L1+R1 / Shift+F           = 124 P1 怒后   ; 蓄力火飞天\r\n"
    "L1+R1 / Shift+F           = 119 P2P3 怒后 ; 蓄力火飞天\r\n"
    "L1+R2 / Shift+Space       = 146 P1        ; 后撤地毯火\r\n"
    "L1+R2 / Shift+Space       = 149 P2P3      ; 后撤地毯火\r\n"
    "L1+Down / Shift+C         = 143           ; 侧地毯火\r\n"
    "Left / Z                  = 98 P3         ; 三连蓄力火\r\n"
    "Up / 1                    = 5             ; 怒吼\r\n"
    "Down / C                  = 32            ; 转两足\r\n"
    "L2 / Q                    = 18            ; 起飞\r\n"
    "\r\n"
    "[Fly]                 ; 黑龙飞行\r\n"
    "Cross / Mouse1            = 139           ; 孕吐\r\n"
    "Circle / E                = 110           ; 直线火\r\n"
    "Square / Mouse2           = 102           ; 单火球\r\n"
    "L1+Square / Shift+Mouse2  = 105 怒前      ; 三火球\r\n"
    "L1+Square / Shift+Mouse2  = 103 怒后      ; 三火球\r\n"
    "Triangle / R              = 109           ; S火\r\n"
    "R2 / Space                = 115           ; 俯冲\r\n"
    "L2 / Q                    = 19            ; 落地\r\n"
    "\r\n"
    "[High]                ; 黑龙高台\r\n"
    "Cross / Mouse1            = 204,205 P1    ; 大咬\r\n"
    "R1 / F                    = 206,207 P1    ; 连咬\r\n"
    "Square / Mouse2           = 198 P1        ; 单火球\r\n"
    "Square / Mouse2           = 201 P2P3      ; 单火球\r\n"
    "Triangle / R              = 199 P1        ; 蓄力火\r\n"
    "Triangle / R              = 202 P2P3      ; 蓄力火\r\n"
    "Circle / E                = 200 P1        ; 横扫火\r\n"
    "Circle / E                = 203 P2P3      ; 横扫火\r\n"
    "L1+L2 / Shift+Q           = 两足          ; 返回\r\n"
    "\r\n"
    "[Rajang]              ; 金狮子（激昂金狮子同）\r\n"
    "CameraHeight = 300    ; 镜头转动中心的高度\r\n"
    "CameraForward = 0     ; 转动中心前后位置（负数往尾巴挪）\r\n"
    "BodyFront = 700       ; 镜头在头那一侧时的距离\r\n"
    "BodyBack = 800        ; 镜头在尾巴那一侧时的距离\r\n"
    "BodyWidth = 450       ; 镜头在两侧时的距离\r\n"
    "CameraMargin = 250    ; 镜头离身体多远\r\n"
    "CameraShoulder = 0    ; 镜头左右偏移（0 = 怪物在画面正中）\r\n"
    "CameraPitch = 100     ; 镜头随视线抬高的比例（100 = 完全跟随，调小 = 往下看时镜头抬得低些）\r\n"
    "CameraFollow = 1      ; 镜头跟随操控的怪物（0 = 用游戏原本的镜头）\r\n"
    "TurnSpeed = 200       ; 转身速度（度/秒）\r\n"
    "AimDistance = 1200    ; 招式瞄准距离\r\n"
    "LoopTime = 2          ; 奔跑等持续动作的时长（秒）\r\n"
    "CancelPercent = 55    ; 取消后摇：招式放到百分之多少后可以按下一招打断（100 = 必须放完）\r\n"
    "PreInput = 2          ; 预输入窗口：离能接下一招不到多少秒时按的招才排队，更早按的作废（2 = 不限）\r\n"
    "EarForward = 300      ; 听声音的位置：前方多远\r\n"
    "EarHeight = 250       ; 听声音的位置：离地多高\r\n"
    "SoundBoost = 110      ; 操控时声音放大（100 = 不放大）\r\n"
    "NearDistance = 600    ; 近身 / 远处两个版本的招式：目标比这近用近身版\r\n"
    "RunAction = 10        ; 按住 L1 / Shift 推摇杆时跑的动作（10 = 冲锋，0 = 不能跑）\r\n"
    "AiFilter = 1          ; 受击、硬直、倒地、骑乘交给游戏按原本的时机触发\r\n"
    "AiAllow = 103-104,142-221,347 ; 放行的动作编号（103~104 抓取落空，142~204 受击、硬直、倒地、陷阱，205~211 死亡，212~221 骑乘，347 红手解除）\r\n"
    "PartyText = 怪物由我操控 ; 开始操控时发的全队消息（不能有分号）\r\n"
    "\r\n"
    "[RajangMoves]         ; 金狮子招式\r\n"
    "Cross / Mouse1            = 78            ; 三连拳\r\n"
    "Circle / E                = 70            ; 360旋转\r\n"
    "Square / Mouse2           = 53            ; 跳跃气弹\r\n"
    "Triangle / R              = 52            ; 激光\r\n"
    "R1 / F                    = 326           ; 红手三连砸\r\n"
    "R2 / Space                = 81            ; 界王拳\r\n"
    "L1+Cross / Shift+Mouse1   = 61            ; 王八拳\r\n"
    "L1+Circle / Shift+E       = 71            ; 360旋转（正面）\r\n"
    "L1+Square / Shift+Mouse2  = 307           ; 雷球\r\n"
    "L1+Triangle / Shift+R     = 325           ; 激光（激昂版）\r\n"
    "L1+R1 / Shift+F           = 88            ; 前顶\r\n"
    "L1+R2 / Shift+Space       = 54            ; 悠悠球\r\n"
    "L1+Down / Shift+C         = 94            ; 小挠\r\n"
    "L1+Right / Shift+X        = 87            ; 回手掏（右）\r\n"
    "L1+Left / Shift+Z         = 86            ; 回手掏（左）\r\n"
    "L1+Up / Shift+1           = 97+111+113    ; 抓取\r\n"
    "L1+L2 / Shift+Q           = 309           ; 飞拳\r\n"
    "L1+L3 / Shift+2           = 343           ; 抓墙横扫激光（左，空气墙也是墙）\r\n"
    "L1+R3 / Shift+3           = 344           ; 抓墙横扫激光（右，空气墙也是墙）\r\n"
    "Up / 1                    = 96 进怒       ; 红手\r\n"
    "Down / C                  = 80            ; 后跳\r\n"
    "Right / X                 = 75            ; 下压\r\n"
    "Left / Z                  = 316           ; 超解\r\n"
    "L2 / Q                    = 72            ; Z字跳\r\n"
    "\r\n"
    "[Alatreon]            ; 煌黑龙\r\n"
    "CameraHeight = 400    ; 镜头转动中心的高度\r\n"
    "CameraForward = 0     ; 转动中心前后位置（负数往尾巴挪）\r\n"
    "BodyFront = 2000      ; 镜头在头那一侧时的距离\r\n"
    "BodyBack = 2400       ; 镜头在尾巴那一侧时的距离\r\n"
    "BodyWidth = 1400      ; 镜头在两侧时的距离\r\n"
    "CameraMargin = 1100   ; 镜头离身体多远\r\n"
    "CameraShoulder = 0    ; 镜头左右偏移（0 = 怪物在画面正中）\r\n"
    "CameraPitch = 40      ; 镜头随视线抬高的比例（100 = 完全跟随，调小 = 往下看时镜头抬得低些）\r\n"
    "CameraFollow = 1      ; 镜头跟随操控的怪物（0 = 用游戏原本的镜头）\r\n"
    "TurnSpeed = 120       ; 转身速度（度/秒）\r\n"
    "AimDistance = 2500    ; 招式瞄准距离\r\n"
    "LoopTime = 2          ; 龙车、急速上升等持续动作的时长（秒）\r\n"
    "CancelPercent = 100   ; 取消后摇：招式放到百分之多少后可以按下一招打断（100 = 必须放完）\r\n"
    "PreInput = 2          ; 预输入窗口：离能接下一招不到多少秒时按的招才排队，更早按的作废（2 = 不限）\r\n"
    "EarForward = 800      ; 听声音的位置：前方多远\r\n"
    "EarHeight = 500       ; 听声音的位置：离地多高\r\n"
    "SoundBoost = 150      ; 操控时声音放大（100 = 不放大）\r\n"
    "NearDistance = 800    ; 近身 / 远处两个版本的招式：目标比这近用近身版\r\n"
    "FlyMove = 21          ; 飞行时推摇杆用的移动动作（21 = 空中平移，0 = 只原地转向）\r\n"
    "AiFilter = 1          ; 审判、受击、倒地、骑乘交给游戏按原本的时机触发\r\n"
    "AiAllow = 53-107,133-136,181-182 ; 放行的动作编号（53~107 受击、倒地、骑乘、死亡，133~136 龙魂释放，181~182 终结审判）\r\n"
    "PartyText = 怪物由我操控 ; 开始操控时发的全队消息（不能有分号）\r\n"
    "\r\n"
    "; 煌黑龙起飞后用 [AlatreonFly]，落地后用 [AlatreonMoves]，自动切换。\r\n"
    "\r\n"
    "[AlatreonMoves]       ; 煌黑龙地面招式\r\n"
    "Cross / Mouse1            = 113           ; 耳刮子\r\n"
    "Circle / E                = 114           ; 甩尾\r\n"
    "Square / Mouse2           = 137           ; 火球吐息\r\n"
    "Triangle / R              = 154           ; 直线冰锥\r\n"
    "R1 / F                    = 129           ; 拜年\r\n"
    "R2 / Space                = 117           ; 龙车\r\n"
    "L1+Cross / Shift+Mouse1   = 112           ; 甩头\r\n"
    "L1+Circle / Shift+E       = 146           ; 横扫火焰\r\n"
    "L1+Square / Shift+Mouse2  = 152           ; 大火球三连爆\r\n"
    "L1+Triangle / Shift+R     = 160           ; 三向冰锥\r\n"
    "L1+R1 / Shift+F           = 148           ; 地面直线火焰\r\n"
    "L1+R2 / Shift+Space       = 121           ; 真·龙车\r\n"
    "L1+Down / Shift+C         = 158           ; 对地冻结吐息\r\n"
    "L1+Right / Shift+X        = 165           ; 周身落雷\r\n"
    "L1+Left / Shift+Z         = 167           ; 五排雷\r\n"
    "L1+Up / Shift+1           = 140           ; 后跳火球起飞\r\n"
    "L1+L2 / Shift+Q           = 164           ; 冰锥雨\r\n"
    "L1+L3 / Shift+2           = 170+171+173   ; 跟踪雷·纵\r\n"
    "L1+R3 / Shift+3           = 170+172+174   ; 跟踪雷·横\r\n"
    "Up / 1                    = 108           ; 转炎活性\r\n"
    "Down / C                  = 133           ; 龙魂释放\r\n"
    "Right / X                 = 110           ; 转龙活性\r\n"
    "Left / Z                  = 109           ; 转冰活性\r\n"
    "L2 / Q                    = 14            ; 起飞\r\n"
    "\r\n"
    "[AlatreonFly]         ; 煌黑龙飞行招式\r\n"
    "Cross / Mouse1            = 144           ; 对地火焰吐息\r\n"
    "Circle / E                = 115           ; 空中扫尾\r\n"
    "Square / Mouse2           = 138           ; 火球吐息\r\n"
    "Triangle / R              = 155           ; 直线冰锥\r\n"
    "R1 / F                    = 130           ; 空中叩击\r\n"
    "R2 / Space                = 125           ; 空中龙车\r\n"
    "L1+Cross / Shift+Mouse1   = 157           ; 对地冻结吐息\r\n"
    "L1+Circle / Shift+E       = 150           ; 空中横扫火焰\r\n"
    "L1+Square / Shift+Mouse2  = 151           ; 空中旋转火焰\r\n"
    "L1+Triangle / Shift+R     = 161           ; 空中扩散冰锥\r\n"
    "L1+R1 / Shift+F           = 149           ; 空中直线火焰\r\n"
    "L1+R2 / Shift+Space       = 127           ; 空中龙车降落\r\n"
    "L1+Down / Shift+C         = 134           ; 龙魂释放\r\n"
    "L1+Right / Shift+X        = 177           ; 空中旋转水流\r\n"
    "L1+Left / Shift+Z         = 176           ; 空中横扫水流\r\n"
    "L1+Up / Shift+1           = 163           ; 冰锥机关炮\r\n"
    "L1+L2 / Shift+Q           = 153           ; 对地圆形火焰\r\n"
    "L1+L3 / Shift+2           = 175           ; 空中直线水流\r\n"
    "L1+R3 / Shift+3           = 28            ; 空中后退\r\n"
    "Up / 1                    = 24            ; 急速上升\r\n"
    "Down / C                  = 25            ; 急速下降\r\n"
    "Right / X                 = 39            ; 空中侧步（右）\r\n"
    "Left / Z                  = 38            ; 空中侧步（左）\r\n"
    "L2 / Q                    = 18            ; 降落\r\n"
    "\r\n"
    "[Velkhana]            ; 冰呪龙（历战王冰呪龙同）\r\n"
    "CameraHeight = 350    ; 镜头转动中心的高度\r\n"
    "CameraForward = 0     ; 转动中心前后位置（负数往尾巴挪）\r\n"
    "BodyFront = 1700      ; 镜头在头那一侧时的距离\r\n"
    "BodyBack = 2000       ; 镜头在尾巴那一侧时的距离\r\n"
    "BodyWidth = 1200      ; 镜头在两侧时的距离\r\n"
    "CameraMargin = 950    ; 镜头离身体多远\r\n"
    "CameraShoulder = 0    ; 镜头左右偏移（0 = 怪物在画面正中）\r\n"
    "CameraPitch = 40      ; 镜头随视线抬高的比例（100 = 完全跟随，调小 = 往下看时镜头抬得低些）\r\n"
    "CameraFollow = 1      ; 镜头跟随操控的怪物（0 = 用游戏原本的镜头）\r\n"
    "TurnSpeed = 150       ; 转身速度（度/秒）\r\n"
    "AimDistance = 2500    ; 招式瞄准距离\r\n"
    "LoopTime = 2          ; 急速上升等持续动作的时长（秒）\r\n"
    "CancelPercent = 100   ; 取消后摇：招式放到百分之多少后可以按下一招打断（100 = 必须放完）\r\n"
    "PreInput = 2          ; 预输入窗口：离能接下一招不到多少秒时按的招才排队，更早按的作废（2 = 不限）\r\n"
    "EarForward = 700      ; 听声音的位置：前方多远\r\n"
    "EarHeight = 400       ; 听声音的位置：离地多高\r\n"
    "SoundBoost = 150      ; 操控时声音放大（100 = 不放大）\r\n"
    "NearDistance = 800    ; 近身 / 远处两个版本的招式：目标比这近用近身版\r\n"
    "FlyMove = 20          ; 飞行时推摇杆用的移动动作（20 = 滑翔移动，0 = 只原地转向）\r\n"
    "AiFilter = 1          ; 冰甲强化、冰甲全开、受击、倒地、骑乘交给游戏按原本的时机触发\r\n"
    "AiAllow = 133-137,141-202,207-209 ; 放行的动作编号（133~137 冰甲强化、冰甲全开，141~202 受击、倒地、骑乘，207~209 死亡）\r\n"
    "PartyText = 怪物由我操控 ; 开始操控时发的全队消息（不能有分号）\r\n"
    "\r\n"
    "; 冰呪龙起飞后用 [VelkhanaFly]，落地后用 [VelkhanaMoves]，自动切换。\r\n"
    "\r\n"
    "[VelkhanaMoves]       ; 冰呪龙地面招式\r\n"
    "Cross / Mouse1            = 68            ; 咬\r\n"
    "Circle / E                = 76            ; 回旋尾刺\r\n"
    "Square / Mouse2           = 92            ; 直线吐息\r\n"
    "Triangle / R              = 118           ; 粘鼠板（冻结吐息）\r\n"
    "R1 / F                    = 69            ; 尾刺\r\n"
    "R2 / Space                = 89            ; 车（冲撞）\r\n"
    "L1+Cross / Shift+Mouse1   = 282           ; 六脉（旋转冰墙吐息）\r\n"
    "L1+Circle / Shift+E       = 69+78         ; 连段回旋尾刺\r\n"
    "L1+Square / Shift+Mouse2  = 92+93         ; 二连直线吐息\r\n"
    "L1+Triangle / Shift+R     = 102           ; 横扫冰（180°）\r\n"
    "L1+R1 / Shift+F           = 69+70         ; 二连尾刺\r\n"
    "L1+R2 / Shift+Space       = 262           ; 车（无后摇）\r\n"
    "L1+Down / Shift+C         = 270           ; 造蛋糕（地面冰波）\r\n"
    "L1+Right / Shift+X        = 272           ; 推推冰（直线冰爆）\r\n"
    "L1+Left / Shift+Z         = 274           ; 落冰\r\n"
    "L1+Up / Shift+1           = 276           ; 远距离冰爆（平行冰爆）\r\n"
    "L1+L2 / Shift+Q           = 83            ; 飞天尾刺\r\n"
    "L1+L3 / Shift+2           = 121           ; 冻结尾刺（粘住后追击）\r\n"
    "L1+R3 / Shift+3           = 95            ; 小范围横扫冰\r\n"
    "Up / 1                    = 133           ; 冰甲强化（冰0→冰1）\r\n"
    "Down / C                  = 135           ; 冰甲全开（→冰2）\r\n"
    "Right / X                 = 267           ; 后撤尾刺（历战王）\r\n"
    "Left / Z                  = 283           ; 大招（历战王）\r\n"
    "L2 / Q                    = 13            ; 起飞\r\n"
    "\r\n"
    "[VelkhanaFly]         ; 冰呪龙飞行招式\r\n"
    "Cross / Mouse1            = 271           ; 造蛋糕（空中转圈）\r\n"
    "Circle / E                = 80            ; 空中回旋尾刺\r\n"
    "Square / Mouse2           = 105           ; 空中吐息\r\n"
    "R1 / F                    = 84            ; 空中尾刺\r\n"
    "R2 / Space                = 91            ; 空中车\r\n"
    "L1+Down / Shift+C         = 136           ; 冰甲全开（空中）\r\n"
    "L1+Up / Shift+1           = 134           ; 冰甲强化（空中）\r\n"
    "L1+L2 / Shift+Q           = 106           ; 空中吐息（落地）\r\n"
    "L1+R3 / Shift+3           = 38            ; 空中后退\r\n"
    "Up / 1                    = 25            ; 急速上升\r\n"
    "Down / C                  = 26            ; 急速下降\r\n"
    "Right / X                 = 48            ; 空中侧步（右）\r\n"
    "Left / Z                  = 47            ; 空中侧步（左）\r\n"
    "L2 / Q                    = 17            ; 降落\r\n";

std::string Trim(std::string s)
{
    const auto a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return std::string();
    const auto b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::string Upper(std::string s)
{
    for (char& ch : s) ch = (char)std::toupper((unsigned char)ch);
    return s;
}

std::string Num(float v)
{
    char b[32];
    std::snprintf(b, sizeof(b), "%g", v);
    return b;
}

// 「key = value」补到 width 列再接注释
// 显示宽度：汉字算两格（按 UTF-8 的首字节数）
std::size_t Cols(const std::string& s)
{
    std::size_t n = 0;
    for (unsigned char ch : s)
        if ((ch & 0xC0) != 0x80) n += ch < 0x80 ? 1 : 2;
    return n;
}

std::string Line(const std::string& left, const std::string& comment, std::size_t width)
{
    std::string s = left;
    if (!comment.empty()) {
        const std::size_t w = Cols(s);
        s += w < width ? std::string(width - w, ' ') : std::string(" ");
        s += "; " + comment;
    }
    return s + "\r\n";
}

std::string PhaseText(unsigned phases)
{
    if ((phases & 7) == 7 || !phases) return std::string();
    std::string s = "P";
    for (int i = 0; i < 3; ++i)
        if (phases >> i & 1) s += (s.size() > 1 ? "P" : "") + std::to_string(i + 1);
    return s;
}

std::vector<std::pair<int, int>> ParseRanges(const std::string& v)   // 157-197,309 这样
{
    std::vector<std::pair<int, int>> out;
    std::stringstream rs(v);
    std::string r;
    while (std::getline(rs, r, ',')) {
        const auto dash = r.find('-');
        const int lo = std::atoi(r.substr(0, dash).c_str());
        const int hi = dash == std::string::npos ? lo : std::atoi(r.substr(dash + 1).c_str());
        if (lo > 0 && hi >= lo) out.emplace_back(lo, hi);
    }
    return out;
}

std::string RangesText(const std::vector<std::pair<int, int>>& rs)
{
    std::string s;
    for (const auto& r : rs)
        s += (s.empty() ? "" : ",") + std::to_string(r.first) + (r.second != r.first ? "-" + std::to_string(r.second) : "");
    return s;
}

// 每种怪自己的那些设置（老的配置文件写在 [General] 里，都是黑龙的）。认出来返回 true
bool ParseMonKey(MonCfg& m, const std::string& k, const std::string& v)
{
    const float f = (float)std::atof(v.c_str());
    if (k == "CameraHeight") m.camHeight = f;
    else if (k == "CameraForward") m.camForward = f;
    else if (k == "BodyFront") m.bodyFront = f;
    else if (k == "BodyBack") m.bodyBack = f;
    else if (k == "BodyLength") m.bodyFront = m.bodyBack = f;
    else if (k == "BodyWidth") m.bodyWidth = f;
    else if (k == "CameraMargin") m.camMargin = f;
    else if (k == "CameraShoulder") m.camShoulder = f;
    else if (k == "CameraPitch") m.camPitch = std::fmin(100.0f, std::fmax(0.0f, f));
    else if (k == "CameraFollow") m.camFollow = std::atoi(v.c_str()) != 0;
    else if (k == "TurnSpeed") m.turnSpeed = f;
    else if (k == "AimDistance") m.aimDistance = f;
    else if (k == "LoopTime") m.loopTime = f;
    else if (k == "EarForward") m.earForward = f;
    else if (k == "EarHeight") m.earHeight = f;
    else if (k == "SoundBoost") m.soundBoost = f;
    else if (k == "CancelPercent") m.cancelPercent = std::fmin(100.0f, std::fmax(30.0f, f));
    else if (k == "PreInput") m.preInput = std::fmin(kPreInputOff, std::fmax(kPreInputMin, f));
    else if (k == "NearDistance") m.nearDistance = f;
    else if (k == "FlyMove") m.flyMove = std::atoi(v.c_str());
    else if (k == "RunAction") m.runAction = std::atoi(v.c_str());
    else if (k == "AiFilter") m.aiFilter = std::atoi(v.c_str()) != 0;
    else if (k == "AiAllow") m.aiAllow = ParseRanges(v);
    else if (k == "PartyText") m.partyText = v;
    else return false;
    return true;
}

int ParseKind(const std::string& v)
{
    const std::string u = Upper(v);
    if (v == "\xE9\x87\x91\xE7\x8B\xAE\xE5\xAD\x90" || u == "RAJANG" || u == "91" || u == "92") return kKindRajang;   // 金狮子
    if (v == "煌黑龙" || u == "ALATREON" || u == "87") return kKindAlatreon;
    if (v == "冰呪龙" || v == "冰咒龙" || u == "VELKHANA" || u == "79") return kKindVelkhana;
    return kKindFatalis;
}

} // namespace

int KindOf(unsigned type)
{
    if (type == 101) return kKindFatalis;
    if (type == 91 || type == 92) return kKindRajang;
    if (type == 87) return kKindAlatreon;
    if (type == 79) return kKindVelkhana;
    return -1;
}

const char* KindName(int kind)
{
    switch (kind) {
    case kKindRajang: return "金狮子";
    case kKindAlatreon: return "煌黑龙";
    case kKindVelkhana: return "冰呪龙";
    default: return "黑龙";
    }
}
int FirstTable(int kind)
{
    return kind == kKindRajang ? kRajangMoves : kind == kKindAlatreon ? kAlatreonMoves : kind == kKindVelkhana ? kVelkhanaMoves : kL2;
}
int TableCount(int kind) { return kind == kKindRajang ? 1 : kind == kKindAlatreon || kind == kKindVelkhana ? 2 : 4; }
int KindOfTable(int table)
{
    return table == kRajangMoves ? kKindRajang : table >= kVelkhanaMoves ? kKindVelkhana : table >= kAlatreonMoves ? kKindAlatreon : kKindFatalis;
}

MonCfg DefaultMon(int kind)
{
    MonCfg m;
    if (kind == kKindRajang) {   // 照网友金狮子版（v0.10）调好的数
        m.camHeight = 300;
        m.camForward = 0;
        m.bodyFront = 700;
        m.bodyBack = 800;
        m.bodyWidth = 450;
        m.camMargin = 250;
        m.turnSpeed = 200;
        m.aimDistance = 1200;
        m.loopTime = 2.0f;
        m.earForward = 300;
        m.earHeight = 250;
        m.nearDistance = 600;
        m.soundBoost = 110;
        m.cancelPercent = 55;   // 网友 v0.13 起的数
        m.flyMove = 0;
        m.runAction = 10;
        m.aiAllow = {{103, 104}, {142, 221}, {347, 347}};
    } else if (kind == kKindAlatreon) {   // 照网友煌黑龙版（v0.10）调好的数
        m.camHeight = 400;
        m.camForward = 0;
        m.bodyFront = 2000;
        m.bodyBack = 2400;
        m.bodyWidth = 1400;
        m.camMargin = 1100;
        m.camPitch = 40;
        m.turnSpeed = 120;
        m.aimDistance = 2500;
        m.loopTime = 2.0f;
        m.earForward = 800;
        m.earHeight = 500;
        m.nearDistance = 800;
        m.soundBoost = 150;
        m.flyMove = 21;
        m.runAction = 0;
        m.aiAllow = {{53, 107}, {133, 136}, {181, 182}};
    } else if (kind == kKindVelkhana) {   // 镜头按煌黑龙的数缩小一些，还没实测
        m.camHeight = 350;
        m.camForward = 0;
        m.bodyFront = 1700;
        m.bodyBack = 2000;
        m.bodyWidth = 1200;
        m.camMargin = 950;
        m.camPitch = 40;
        m.turnSpeed = 150;
        m.aimDistance = 2500;
        m.loopTime = 2.0f;
        m.earForward = 700;
        m.earHeight = 400;
        m.nearDistance = 800;
        m.soundBoost = 150;
        m.flyMove = 20;    // GLIDE_DIRECT_MOVE 滑翔移动
        m.runAction = 0;
        // 133~137 冰甲强化、冰甲全开（AI 按转阶段计数放），141~202 受击、倒地、骑乘，207~209 死亡。
        // 203~206 是濒死逃跑（AI 自己选的），不放行
        m.aiAllow = {{133, 137}, {141, 202}, {207, 209}};
    } else {
        m.aiAllow = {{4, 6}, {74, 74}, {157, 197}, {217, 305}};
    }
    return m;
}

unsigned ParseCombo(const std::string& s)
{
    static const struct { const char* name; unsigned bit; } kNames[] = {
        {"A", XINPUT_GAMEPAD_A}, {"B", XINPUT_GAMEPAD_B}, {"X", XINPUT_GAMEPAD_X}, {"Y", XINPUT_GAMEPAD_Y},
        {"LB", XINPUT_GAMEPAD_LEFT_SHOULDER}, {"RB", XINPUT_GAMEPAD_RIGHT_SHOULDER}, {"LT", pad::kLT}, {"RT", pad::kRT},
        {"LS", XINPUT_GAMEPAD_LEFT_THUMB}, {"RS", XINPUT_GAMEPAD_RIGHT_THUMB},
        {"UP", XINPUT_GAMEPAD_DPAD_UP}, {"DOWN", XINPUT_GAMEPAD_DPAD_DOWN},
        {"LEFT", XINPUT_GAMEPAD_DPAD_LEFT}, {"RIGHT", XINPUT_GAMEPAD_DPAD_RIGHT},
        {"BACK", XINPUT_GAMEPAD_BACK}, {"VIEW", XINPUT_GAMEPAD_BACK}, {"START", XINPUT_GAMEPAD_START},
        {"MENU", XINPUT_GAMEPAD_START},
        // PS 手柄的叫法
        {"CROSS", XINPUT_GAMEPAD_A}, {"CIRCLE", XINPUT_GAMEPAD_B}, {"SQUARE", XINPUT_GAMEPAD_X},
        {"TRIANGLE", XINPUT_GAMEPAD_Y}, {"L1", XINPUT_GAMEPAD_LEFT_SHOULDER}, {"R1", XINPUT_GAMEPAD_RIGHT_SHOULDER},
        {"L2", pad::kLT}, {"R2", pad::kRT}, {"L3", XINPUT_GAMEPAD_LEFT_THUMB}, {"R3", XINPUT_GAMEPAD_RIGHT_THUMB},
        {"SHARE", XINPUT_GAMEPAD_BACK}, {"CREATE", XINPUT_GAMEPAD_BACK}, {"OPTIONS", XINPUT_GAMEPAD_START},
        {"\xE2\x9C\x95", XINPUT_GAMEPAD_A}, {"\xC3\x97", XINPUT_GAMEPAD_A}, {"\xE2\x97\x8B", XINPUT_GAMEPAD_B},
        {"\xE2\x96\xA1", XINPUT_GAMEPAD_X}, {"\xE2\x96\xB3", XINPUT_GAMEPAD_Y},   // ✕ × ○ □ △
    };
    unsigned m = 0;
    std::stringstream in(s);
    std::string part;
    while (std::getline(in, part, '+')) {
        const std::string u = Upper(Trim(part));
        bool found = false;
        for (const auto& n : kNames)
            if (u == n.name) { m |= n.bit; found = true; }
        if (!found) return 0;
    }
    return m;
}

namespace {
struct Show { unsigned bit; const char* xbox; const char* ps; const char* psSpec; };
// 显示和写法的顺序：肩键、扳机在前，面键、十字键在后（L1+✕ 而不是 ✕+L1）
const Show kShow[] = {
    {XINPUT_GAMEPAD_LEFT_SHOULDER, "LB", "L1", "L1"}, {pad::kLT, "LT", "L2", "L2"},
    {XINPUT_GAMEPAD_RIGHT_SHOULDER, "RB", "R1", "R1"}, {pad::kRT, "RT", "R2", "R2"},
    {XINPUT_GAMEPAD_BACK, "View", "Share", "Share"}, {XINPUT_GAMEPAD_START, "Menu", "Options", "Options"},
    {XINPUT_GAMEPAD_LEFT_THUMB, "LS", "L3", "L3"}, {XINPUT_GAMEPAD_RIGHT_THUMB, "RS", "R3", "R3"},
    {XINPUT_GAMEPAD_A, "A", "\xC3\x97", "Cross"}, {XINPUT_GAMEPAD_B, "B", "\xE2\x97\x8B", "Circle"},   // × ○（✕ 雅黑里不一定有）
    {XINPUT_GAMEPAD_X, "X", "\xE2\x96\xA1", "Square"}, {XINPUT_GAMEPAD_Y, "Y", "\xE2\x96\xB3", "Triangle"},
    {XINPUT_GAMEPAD_DPAD_UP, "\xE2\x86\x91", "\xE2\x86\x91", "Up"}, {XINPUT_GAMEPAD_DPAD_DOWN, "\xE2\x86\x93", "\xE2\x86\x93", "Down"},
    {XINPUT_GAMEPAD_DPAD_LEFT, "\xE2\x86\x90", "\xE2\x86\x90", "Left"}, {XINPUT_GAMEPAD_DPAD_RIGHT, "\xE2\x86\x92", "\xE2\x86\x92", "Right"},
};
const char* XboxSpec(unsigned bit)
{
    switch (bit) {
    case XINPUT_GAMEPAD_DPAD_UP: return "Up";
    case XINPUT_GAMEPAD_DPAD_DOWN: return "Down";
    case XINPUT_GAMEPAD_DPAD_LEFT: return "Left";
    case XINPUT_GAMEPAD_DPAD_RIGHT: return "Right";
    }
    for (const Show& k : kShow)
        if (k.bit == bit) return k.xbox;
    return "";
}
} // namespace

std::string ComboText(const std::string& spec, bool ps)
{
    // 按写的顺序显示
    std::string out;
    std::stringstream in(spec);
    std::string part;
    while (std::getline(in, part, '+')) {
        const unsigned bit = ParseCombo(part);
        std::string name = Trim(part);
        for (const auto& k : kShow)
            if (bit == k.bit) name = ps ? k.ps : k.xbox;
        out += (out.empty() ? "" : "+") + name;
    }
    return out;
}

std::string ComboSpec(unsigned mask, bool ps)
{
    std::string s;
    for (const Show& k : kShow)
        if (mask & k.bit) s += (s.empty() ? "" : "+") + std::string(ps ? k.psSpec : XboxSpec(k.bit));
    return s;
}

void RefreshBindings(Config& c)
{
    for (auto& list : c.keys) {
        for (Binding& b : list) {
            b.combo = b.spec.empty() ? 0 : ParseCombo(b.spec);
            b.keys = b.keySpec.empty() ? std::vector<int>() : keys::Parse(b.keySpec);
        }
        // 组合键多的优先匹配（LB+A 先于 A）
        std::stable_sort(list.begin(), list.end(), [](const Binding& a, const Binding& b) {
            return __builtin_popcount(a.combo) > __builtin_popcount(b.combo);
        });
    }
}

// 第 6 版：金狮子、煌黑龙的招式名改用社区俗称（TheLostRiver/mhwi-ai 的招式表）。之前的名字是对着内部动作名猜的
struct LabelFix {
    int table;
    std::vector<int> seq;
    const char* from;
    const char* to;
};
const LabelFix kLabelFixes[] = {
    {kRajangMoves, {326}, "四连拳", "红手三连砸"},
    {kRajangMoves, {70}, "旋转拳", "360旋转"},
    {kRajangMoves, {52}, "气功炮", "激光"},
    {kRajangMoves, {325}, "激昂气功炮", "激光（激昂版）"},
    {kRajangMoves, {9}, "冲刺", "奔跑"},
    {kRajangMoves, {61}, "乱打", "王八拳"},
    {kRajangMoves, {71}, "直线旋转拳", "360旋转（正面）"},
    {kRajangMoves, {53}, "跳起光弹", "跳跃气弹"},
    {kRajangMoves, {81}, "飞扑", "界王拳"},
    {kRajangMoves, {54}, "空中翻滚", "悠悠球"},
    {kRajangMoves, {88}, "长角冲刺", "前顶"},
    {kRajangMoves, {75}, "身体压", "下压"},
    {kRajangMoves, {86}, "左勾拳", "回手掏（左）"},
    {kRajangMoves, {87}, "右勾拳", "回手掏（右）"},
    {kRajangMoves, {94}, "头槌", "小挠"},
    {kRajangMoves, {343}, "墙扫气功炮·左", "抓墙横扫激光（左）"},
    {kRajangMoves, {344}, "墙扫气功炮·右", "抓墙横扫激光（右）"},
    {kRajangMoves, {96}, "蓄力", "红手"},
    {kRajangMoves, {72}, "之字跳", "Z字跳"},
    {kRajangMoves, {80}, "后踢", "后跳"},
    {kRajangMoves, {316}, "五向雷拳", "超解"},
    {kRajangMoves, {309}, "俯冲拳", "飞拳"},
    {kRajangMoves, {307}, "多发光弹", "雷球"},
    {kAlatreonMoves, {112}, "头扫", "魔神双连击"},
    {kAlatreonMoves, {129}, "压杀", "拜年"},
    {kAlatreonMoves, {115}, "扫尾", "空中扫尾"},
    {kAlatreonMoves, {137}, "火吐息", "火球吐息"},
    {kAlatreonMoves, {154}, "冰吐息", "冻牙炮"},
    {kAlatreonMoves, {117}, "冲撞", "龙车"},
    {kAlatreonMoves, {108}, "切火属性", "转炎活性"},
    {kAlatreonMoves, {109}, "切冰属性", "转冰活性"},
    {kAlatreonMoves, {110}, "切龙属性", "魔龙炼化"},
    {kAlatreonMoves, {133}, "龙属性新星", "龙魂释放"},
    {kAlatreonMoves, {130}, "龙拳", "胧月刹空击"},
    {kAlatreonMoves, {145}, "三连火", "三连火球"},
    {kAlatreonMoves, {147}, "横扫火激光", "爆炎灭碎阵"},
    {kAlatreonMoves, {152}, "大火球", "地爆三星"},
    {kAlatreonMoves, {153}, "热爆", "绝对熔点领域"},
    {kAlatreonMoves, {164}, "冰陨石", "寒岭天冰"},
    {kAlatreonMoves, {160}, "三向冰吐息", "三向冰锥"},
    {kAlatreonMoves, {163}, "冰机枪", "极冰连牙"},
    {kAlatreonMoves, {167}, "雷波", "五排雷"},
    {kAlatreonMoves, {165}, "环雷", "周身落雷"},
    {kAlatreonMoves, {170, 171, 173}, "追踪雷·竖", "跟踪雷·纵"},
    {kAlatreonMoves, {170, 172, 174}, "追踪雷·横", "跟踪雷·横"},
    {kAlatreonMoves, {175}, "水激光", "照星·崩流"},
    {kAlatreonFly, {18}, "落地", "降落"},
    {kAlatreonFly, {138}, "火吐息", "火球吐息"},
    {kAlatreonFly, {155}, "冰吐息", "冻牙炮"},
    {kAlatreonFly, {134}, "龙属性新星", "龙魂释放"},
    {kAlatreonFly, {125}, "冲撞", "煌尘疾风"},
    {kAlatreonFly, {130}, "龙拳", "胧月刹空击"},
    {kAlatreonFly, {149}, "直线火激光", "阳炎加农"},
    {kAlatreonFly, {161}, "三向冰吐息", "冰牙连弹击"},
    {kAlatreonFly, {111}, "切龙属性", "魔龙炼化"},
    {kAlatreonFly, {139}, "后撤火吐息·落地", "后跳火球吐息"},
    {kAlatreonFly, {140}, "后撤火吐息", "后跳火球起飞"},
    {kAlatreonFly, {127}, "冲撞落地", "空中龙车降落"},
    {kAlatreonFly, {24}, "急升", "急速上升"},
    {kAlatreonFly, {144}, "下方火吐息", "对地火焰吐息"},
    {kAlatreonFly, {143}, "下方火吐息·落地", "对地火焰吐息（落地）"},
    {kAlatreonFly, {157}, "下方冰吐息", "对地冻结吐息"},
    {kAlatreonFly, {156}, "下方冰吐息·落地", "对地冻结吐息（落地）"},
    {kAlatreonFly, {25}, "急降", "急速下降"},
    {kAlatreonFly, {28}, "后撤", "空中后退"},
    {kAlatreonFly, {38}, "左侧移", "空中侧移（左）"},
    {kAlatreonFly, {39}, "右侧移", "空中侧移（右）"},
};

// 第 8 版：金狮子的招式名用回第 6 版的（第 7 版换成过网友金狮子版 v0.15 的叫法，网友 ini 里也是这些），
// 抓墙横扫激光带上「空气墙也是墙」（网友的写法）
const LabelFix kLabelFixes8[] = {
    {kRajangMoves, {326}, "四连拳", "红手三连砸"},
    {kRajangMoves, {70}, "旋转拳", "360旋转"},
    {kRajangMoves, {325}, "激昂激光", "激光（激昂版）"},
    {kRajangMoves, {9}, "冲刺", "奔跑"},
    {kRajangMoves, {97, 111, 113}, "捕食", "抓取"},
    {kRajangMoves, {71}, "直线旋转拳", "360旋转（正面）"},
    {kRajangMoves, {53}, "跳起电球", "跳跃气弹"},
    {kRajangMoves, {54}, "空中翻滚", "悠悠球"},
    {kRajangMoves, {88}, "龙车", "前顶"},
    {kRajangMoves, {86}, "左勾拳", "回手掏（左）"},
    {kRajangMoves, {87}, "右勾拳", "回手掏（右）"},
    {kRajangMoves, {343}, "扶墙激光·左", "抓墙横扫激光（左，空气墙也是墙）"},
    {kRajangMoves, {344}, "扶墙激光·右", "抓墙横扫激光（右，空气墙也是墙）"},
    {kRajangMoves, {96}, "激昂化", "红手"},
    {kRajangMoves, {72}, "之字跳", "Z字跳"},
    {kRajangMoves, {309}, "单拳砸地", "飞拳"},
    {kRajangMoves, {307}, "五发电球", "雷球"},
    {kRajangMoves, {343}, "扶墙激光左（空气墙也是墙）", "抓墙横扫激光（左，空气墙也是墙）"},
    {kRajangMoves, {344}, "扶墙激光右（空气墙也是墙）", "抓墙横扫激光（右，空气墙也是墙）"},
    {kRajangMoves, {343}, "抓墙横扫激光（左）", "抓墙横扫激光（左，空气墙也是墙）"},
    {kRajangMoves, {344}, "抓墙横扫激光（右）", "抓墙横扫激光（右，空气墙也是墙）"},
};

// 第 9 版金狮子、煌黑龙、冰呪龙的默认招式表（第 10 版键位照黑龙的逻辑重排）：升级时原样没动过的条目换成新表的
const char* const kOldTables9 =
    "[RajangMoves]\r\n"
    "Cross / Mouse1 = 78 ; 三连拳\r\n"
    "R1 / F = 326 ; 红手三连砸\r\n"
    "Circle / E = 70 ; 360旋转\r\n"
    "Square / Mouse2 = 52 ; 激光\r\n"
    "Triangle / R = 325 ; 激光（激昂版）\r\n"
    "R2 = 9 ; 奔跑\r\n"
    "L1+Cross / Shift+Mouse1 = 97+111+113 ; 抓取\r\n"
    "L1+Circle / Shift+E = 61 ; 王八拳\r\n"
    "L1+Square / Shift+Mouse2 = 71 ; 360旋转（正面）\r\n"
    "L1+Triangle / Shift+R = 53 ; 跳跃气弹\r\n"
    "L1+R1 / Shift+F = 81 ; 界王拳\r\n"
    "L1+R2 / Shift+Space = 54 ; 悠悠球\r\n"
    "L1+Up / Shift+1 = 88 ; 前顶\r\n"
    "L1+Down / Shift+C = 75 ; 下压\r\n"
    "L1+Left / Shift+Z = 86 ; 回手掏（左）\r\n"
    "L1+Right / Shift+X = 87 ; 回手掏（右）\r\n"
    "L1+L2 / Shift+Q = 94 ; 小挠\r\n"
    "L1+L3 / Shift+2 = 343 ; 抓墙横扫激光（左，空气墙也是墙）\r\n"
    "L1+R3 / Shift+3 = 344 ; 抓墙横扫激光（右，空气墙也是墙）\r\n"
    "Down / C = 96 进怒 ; 红手\r\n"
    "Left / Z = 72 ; Z字跳\r\n"
    "Right / X = 80 ; 后跳\r\n"
    "L3+Cross / Space = 316 ; 超解\r\n"
    "L3+Circle / Q = 309 ; 飞拳\r\n"
    "L3+Square / 1 = 307 ; 雷球\r\n"
    "[AlatreonMoves]\r\n"
    "Cross / Mouse1 = 112 ; 魔神双连击\r\n"
    "R1 / F = 129 ; 拜年\r\n"
    "Circle / E = 115 ; 空中扫尾\r\n"
    "Square / Mouse2 = 137 ; 火球吐息\r\n"
    "Triangle / R = 154 ; 冻牙炮\r\n"
    "R2 / Space = 117 ; 龙车\r\n"
    "Up / 1 = 108 ; 转炎活性\r\n"
    "Left / Z = 109 ; 转冰活性\r\n"
    "Right / X = 110 ; 魔龙炼化\r\n"
    "Down / C = 133 ; 龙魂释放\r\n"
    "L2 / Q = 14 ; 起飞\r\n"
    "L1+Cross / Shift+Mouse1 = 130 ; 胧月刹空击\r\n"
    "L1+Circle / Shift+E = 145 ; 三连火球\r\n"
    "L1+Square / Shift+Mouse2 = 147 ; 爆炎灭碎阵\r\n"
    "L1+Triangle / Shift+R = 152 ; 地爆三星\r\n"
    "L1+R1 / Shift+F = 153 ; 绝对熔点领域\r\n"
    "L1+R2 / Shift+Space = 164 ; 寒岭天冰\r\n"
    "L1+Up / Shift+1 = 160 ; 三向冰锥\r\n"
    "L1+Down / Shift+C = 163 ; 极冰连牙\r\n"
    "L1+Left / Shift+Z = 167 ; 五排雷\r\n"
    "L1+Right / Shift+X = 165 ; 周身落雷\r\n"
    "L1+L3 / Shift+2 = 170+171+173 ; 跟踪雷·纵\r\n"
    "L3+Cross / Shift+4 = 170+172+174 ; 跟踪雷·横\r\n"
    "L1+R3 / Shift+3 = 175 ; 照星·崩流\r\n"
    "[AlatreonFly]\r\n"
    "L1+L2 / Shift+Q = 18 ; 降落\r\n"
    "Cross / Mouse1 = 138 ; 火球吐息\r\n"
    "Circle / E = 155 ; 冻牙炮\r\n"
    "Square / Mouse2 = 134 ; 龙魂释放\r\n"
    "R1 / F = 125 ; 煌尘疾风\r\n"
    "Triangle / R = 130 ; 胧月刹空击\r\n"
    "L1+Cross / Shift+Mouse1 = 149 ; 阳炎加农\r\n"
    "L1+Circle / Shift+E = 161 ; 冰牙连弹击\r\n"
    "L1+L3 / Shift+2 = 111 ; 魔龙炼化\r\n"
    "L3+Cross / Shift+4 = 139 ; 后跳火球吐息\r\n"
    "L3+Circle / Shift+5 = 140 ; 后跳火球起飞\r\n"
    "L3+Square / Shift+6 = 127 ; 空中龙车降落\r\n"
    "L3+Triangle / Shift+7 = 24 ; 急速上升\r\n"
    "L1+Square / Shift+Mouse2 = 144 ; 对地火焰吐息\r\n"
    "L1+R1 / Shift+F = 143 ; 对地火焰吐息（落地）\r\n"
    "L1+Triangle / Shift+R = 157 ; 对地冻结吐息\r\n"
    "L1+R2 / Shift+Space = 156 ; 对地冻结吐息（落地）\r\n"
    "Down / C = 25 ; 急速下降\r\n"
    "Up / 1 = 28 ; 空中后退\r\n"
    "Left / Z = 38 ; 空中侧移（左）\r\n"
    "Right / X = 39 ; 空中侧移（右）\r\n"
    "[VelkhanaMoves]\r\n"
    "Cross / Mouse1 = 68 ; 咬\r\n"
    "R1 / F = 69 ; 尾刺\r\n"
    "Circle / E = 76 ; 回旋尾刺\r\n"
    "Square / Mouse2 = 92 ; 直线吐息\r\n"
    "Triangle / R = 272 ; 推推冰（直线冰爆）\r\n"
    "R2 / Space = 89 ; 车（冲撞）\r\n"
    "Up / 1 = 133 ; 冰甲强化（冰0→冰1）\r\n"
    "Right / X = 135 ; 冰甲全开（→冰2）\r\n"
    "Left / Z = 267 ; 后撤尾刺（历战王）\r\n"
    "Down / C = 283 ; 大招（历战王）\r\n"
    "L2 / Q = 13 ; 起飞\r\n"
    "L1+Cross / Shift+Mouse1 = 69+70 ; 二连尾刺\r\n"
    "L1+Circle / Shift+E = 83 ; 飞天尾刺\r\n"
    "L1+Square / Shift+Mouse2 = 102 ; 横扫冰（180°）\r\n"
    "L1+Triangle / Shift+R = 282 ; 六脉（旋转冰墙吐息）\r\n"
    "L1+R1 / Shift+F = 270 ; 造蛋糕（地面冰波）\r\n"
    "L1+R2 / Shift+Space = 118 ; 粘鼠板（冻结吐息）\r\n"
    "L1+Up / Shift+1 = 276 ; 远距离冰爆（平行冰爆）\r\n"
    "L1+Down / Shift+C = 274 ; 落冰\r\n"
    "L1+Left / Shift+Z = 69+78 ; 连段回旋尾刺\r\n"
    "L1+Right / Shift+X = 92+93 ; 二连直线吐息\r\n"
    "L1+L3 / Shift+2 = 85 ; 飞天尾刺（落地）\r\n"
    "L1+R3 / Shift+3 = 121 ; 冻结尾刺（粘住后追击）\r\n"
    "L3+Cross / Shift+4 = 95 ; 小范围横扫冰\r\n"
    "L3+Circle / Shift+5 = 269 ; 后撤尾刺（无后摇）\r\n"
    "L3+Square / Shift+6 = 69+72 ; 连段飞天尾刺\r\n"
    "L3+Triangle / Shift+7 = 262 ; 车（无后摇）\r\n"
    "[VelkhanaFly]\r\n"
    "L1+L2 / Shift+Q = 17 ; 降落\r\n"
    "Cross / Mouse1 = 105 ; 空中吐息\r\n"
    "Circle / E = 84 ; 空中尾刺\r\n"
    "Square / Mouse2 = 271 ; 造蛋糕（空中转圈）\r\n"
    "R1 / F = 91 ; 空中车\r\n"
    "Triangle / R = 80 ; 空中回旋尾刺\r\n"
    "R2 / Space = 106 ; 空中吐息（落地）\r\n"
    "L1+Square / Shift+Mouse2 = 134 ; 冰甲强化（空中）\r\n"
    "L1+Circle / Shift+E = 136 ; 冰甲全开（空中）\r\n"
    "L3+Triangle / Shift+7 = 25 ; 急速上升\r\n"
    "Down / C = 26 ; 急速下降\r\n"
    "Up / 1 = 38 ; 空中后退\r\n"
    "Left / Z = 47 ; 空中侧步（左）\r\n"
    "Right / X = 48 ; 空中侧步（右）\r\n"
    "L1+Up / Shift+1 = 23 ; 空中小上升\r\n"
    "L1+Down / Shift+C = 24 ; 空中小下降\r\n";

// 第 10 版：煌黑龙的招式照 mhwi-ai 拆的行为树分到地面 / 飞行表。原来有几招放反了（空中招放在地面表、地面招放在飞行表），
// 拿掉后下面按名字补到对的表里；三连火球 AI 不用、又是空中招，拿掉不补。爆炎灭碎阵改用 146（游戏自己接 147）。
// 名字和招式都没改过的才动
struct MoveFix {
    int table;
    std::vector<int> seq;
    const char* label;
    std::vector<int> to;   // 空 = 拿掉
};
const MoveFix kMoveFixes10[] = {
    {kAlatreonMoves, {115}, "空中扫尾", {}},
    {kAlatreonMoves, {130}, "胧月刹空击", {}},
    {kAlatreonMoves, {145}, "三连火球", {}},
    {kAlatreonMoves, {153}, "绝对熔点领域", {}},
    {kAlatreonMoves, {163}, "极冰连牙", {}},
    {kAlatreonMoves, {175}, "照星·崩流", {}},
    {kAlatreonMoves, {147}, "爆炎灭碎阵", {146}},
    {kAlatreonFly, {139}, "后跳火球吐息", {}},
    {kAlatreonFly, {140}, "后跳火球起飞", {}},
};
// 煌黑龙 38、39（TURN_STEP_L_FLY / _R_FLY）mhwi-ai 的煌黑龙表里没有名字，用它冰呪龙表里同一个动作的名字
const LabelFix kLabelFixes10[] = {
    {kAlatreonFly, {38}, "空中侧移（左）", "空中侧步（左）"},
    {kAlatreonFly, {39}, "空中侧移（右）", "空中侧步（右）"},
};
// 第 11 版：煌黑龙的招式名改用 mhwi-ai 括号里的惯用名（作者 12-08 定的）。mhwi-ai 煌黑龙表括号前是正式招式名、
// 括号里才是玩家叫的，比如「闪裂绝掌击（耳刮子）」；括号里只是区分（地面、空中、单次、开场）的照旧用括号前的
const LabelFix kLabelFixes11[] = {
    {kAlatreonMoves, {113}, "闪裂绝掌击", "耳刮子"},
    {kAlatreonMoves, {154}, "冻牙炮", "直线冰锥"},
    {kAlatreonMoves, {112}, "魔神双连击", "甩头"},
    {kAlatreonMoves, {146}, "爆炎灭碎阵", "横扫火焰"},
    {kAlatreonMoves, {152}, "地爆三星", "大火球三连爆"},
    {kAlatreonMoves, {148}, "极炎加农", "地面直线火焰"},
    {kAlatreonMoves, {158}, "绝对零度领域", "对地冻结吐息"},
    {kAlatreonMoves, {164}, "寒岭天冰", "冰锥雨"},
    {kAlatreonMoves, {110}, "魔龙炼化", "转龙活性"},
    {kAlatreonFly, {155}, "冻牙炮", "直线冰锥"},
    {kAlatreonFly, {130}, "胧月刹空击", "空中叩击"},
    {kAlatreonFly, {125}, "煌尘疾风", "空中龙车"},
    {kAlatreonFly, {150}, "炎阳怒息", "空中横扫火焰"},
    {kAlatreonFly, {151}, "天灭玄舞击", "空中旋转火焰"},
    {kAlatreonFly, {161}, "冰牙连弹击", "空中扩散冰锥"},
    {kAlatreonFly, {149}, "阳炎加农", "空中直线火焰"},
    {kAlatreonFly, {177}, "沧海·螺旋", "空中旋转水流"},
    {kAlatreonFly, {176}, "水神·青龙", "空中横扫水流"},
    {kAlatreonFly, {163}, "极冰连牙", "冰锥机关炮"},
    {kAlatreonFly, {153}, "绝对熔点领域", "对地圆形火焰"},
    {kAlatreonFly, {175}, "照星·崩流", "空中直线水流"},
};

// 两个键鼠组合是不是同一组键（不管写的顺序）
static bool SameKeys(std::vector<int> a, std::vector<int> b)
{
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    return a == b;
}

bool UpgradeConfig(Config& c)
{
    if (c.version >= kConfigVersion) return false;
    const Config& d = DefaultConfig();
    if (c.version == 3) {
        // 第 3 版 → 4：金狮子的抓取改成连招；跳、咆哮不再默认绑（键位给了空中招式）。没改过的才动
        auto same = [](const Binding& b, const char* pad, const char* key) {
            return b.combo == ParseCombo(pad) && b.keys == keys::Parse(key);
        };
        std::vector<Binding>& r = c.keys[kRajangMoves];
        for (auto it = r.begin(); it != r.end();) {
            const bool jump = it->label == "跳" && it->seq == std::vector<int>{20} && same(*it, "L2", "Q");
            const bool roar = it->label == "咆哮" && it->seq == std::vector<int>{41} && same(*it, "Up", "1");
            if (jump || roar) {
                it = r.erase(it);
                continue;
            }
            if (it->label == "抓取" && it->seq == std::vector<int>{97}) {
                it->seq = {97, 111, 113};
                it->chain = true;
            }
            ++it;
        }
        MonCfg& rm = c.mon[kKindRajang];
        if (rm.aiAllow == std::vector<std::pair<int, int>>{{142, 221}, {347, 347}}) rm.aiAllow = d.mon[kKindRajang].aiAllow;
    }
    if (c.version <= 5) {
        // 第 5 版 → 6：旧的招式名换成俗称（名字和招式都没改过的才换）。要在下面按名字补招式之前换，不然会补出重复的
        for (const LabelFix& f : kLabelFixes)
            for (Binding& b : c.keys[f.table])
                if (b.label == f.from && b.seq == f.seq) b.label = f.to;
    }
    if (c.version <= 7) {
        // 第 7 版 → 8：网友金狮子版的叫法换回我们的，抓墙横扫激光带上「空气墙也是墙」（同上，没改过的才换）
        for (const LabelFix& f : kLabelFixes8)
            for (Binding& b : c.keys[f.table])
                if (b.label == f.from && b.seq == f.seq) b.label = f.to;
    }
    static const int kRelaid[] = {kRajangMoves, kAlatreonMoves, kAlatreonFly, kVelkhanaMoves, kVelkhanaFly};
    if (c.version <= 9) {
        // 第 9 版 → 10：金狮子、煌黑龙、冰呪龙的键位照黑龙的逻辑重排。和第 9 版默认表一模一样的条目（没改过）拿掉，
        // 下面按名字从新表补回来（新的键位）；改过的留着
        Config old;
        std::string e;
        ParseConfig(kOldTables9, old, e);
        auto same = [](const Binding& a, const Binding& b) {
            return a.label == b.label && a.seq == b.seq && a.chain == b.chain && a.combo == b.combo && a.keys == b.keys &&
                   a.phases == b.phases && a.rage == b.rage && a.enrage == b.enrage && a.mode == b.mode;
        };
        for (int s : kRelaid) {
            if (c.fork >= 0 && KindOfTable(s) == c.fork) continue;
            std::vector<Binding>& list = c.keys[s];
            list.erase(std::remove_if(list.begin(), list.end(),
                                      [&](const Binding& b) {
                                          for (const Binding& o : old.keys[s])
                                              if (same(b, o)) return true;
                                          return false;
                                      }),
                       list.end());
        }
    }
    if (c.version <= 9 && c.fork != kKindAlatreon) {
        // 第 9 版 → 10：煌黑龙放反的招拿掉（下面补到对的表里），爆炎灭碎阵换编号，38、39 换名（改过键位的也照样处理）
        for (const MoveFix& f : kMoveFixes10) {
            std::vector<Binding>& list = c.keys[f.table];
            for (auto it = list.begin(); it != list.end();) {
                if (it->label != f.label || it->seq != f.seq) { ++it; continue; }
                if (f.to.empty()) { it = list.erase(it); continue; }
                it->seq = f.to;
                ++it;
            }
        }
        for (const LabelFix& f : kLabelFixes10)
            for (Binding& b : c.keys[f.table])
                if (b.label == f.from && b.seq == f.seq) b.label = f.to;
    }
    if (c.version <= 10 && c.fork != kKindAlatreon) {
        // 第 10 版 → 11：煌黑龙换成惯用名（名字和招式都没改过的才换，键位改过的照样换）。
        // 要在下面按名字补招式之前换，不然会按新名字再补出一条
        for (const LabelFix& f : kLabelFixes11)
            for (Binding& b : c.keys[f.table])
                if (b.label == f.from && b.seq == f.seq) b.label = f.to;
    }
    for (int s = 0; s < kTables; ++s) {
        if (c.fork >= 0 && KindOfTable(s) == c.fork) continue;   // 网友改版的招式表：照它的，不补
        int last = 0;
        std::vector<std::string> had;   // 原来就有的招式名（同名的几条要一起补，别补一条就当有了）
        for (const Binding& b : c.keys[s]) {
            last = std::max(last, b.order);
            had.push_back(b.label);
        }
        const std::vector<Binding> before = c.keys[s];
        for (const Binding& nb : d.keys[s]) {
            if (std::find(had.begin(), had.end(), nb.label) != had.end()) continue;
            Binding b = nb;
            b.order = last + nb.order;   // 排在原有的后面，新加的之间保持默认顺序
            // 原有的招（自己改过键的）已经占着这个键：补进来的这边不设，免得一个键两招、只有一招放得出来
            for (const Binding& o : before) {
                const bool overlap = (o.phases & b.phases) && (o.rage < 0 || b.rage < 0 || o.rage == b.rage);
                if (!overlap) continue;
                if (b.combo && o.combo == b.combo) { b.spec.clear(); b.combo = 0; }
                if (!b.keys.empty() && SameKeys(o.keys, b.keys)) { b.keySpec.clear(); b.keys.clear(); }
            }
            // 按键写法跟着文件的风格（PS / Xbox）
            if (!b.spec.empty()) b.spec = ComboSpec(ParseCombo(b.spec), c.psButtons);
            c.keys[s].push_back(b);
        }
    }
    if (c.version <= 9) {
        // 重排过的几张表按新默认表的顺序排（补回来的不堆在最后）；默认表里没有的（自己加的、改过名字的）排在后面，保持原顺序
        for (int s : kRelaid) {
            if (c.fork >= 0 && KindOfTable(s) == c.fork) continue;
            for (Binding& b : c.keys[s]) {
                int rank = 100000 + b.order;
                for (const Binding& nb : d.keys[s])
                    if (nb.label == b.label) rank = nb.order;
                b.order = rank;
            }
        }
    }
    c.version = kConfigVersion;
    RefreshBindings(c);
    return true;
}

bool AiAllowed(const MonCfg& c, int id)
{
    for (const auto& r : c.aiAllow)
        if (id >= r.first && id <= r.second) return true;
    return false;
}

void SetAiAllowed(MonCfg& c, const std::vector<int>& ids, bool on)
{
    int top = 0;
    for (const auto& r : c.aiAllow) top = std::max(top, r.second);
    for (int id : ids) top = std::max(top, id);
    std::vector<bool> set(top + 2, false);
    for (const auto& r : c.aiAllow)
        for (int i = std::max(0, r.first); i <= r.second; ++i) set[i] = true;
    for (int id : ids)
        if (id >= 0) set[id] = on;
    c.aiAllow.clear();
    for (int i = 0; i <= top; ++i) {
        if (!set[i]) continue;
        int j = i;
        while (j + 1 <= top && set[j + 1]) ++j;
        c.aiAllow.emplace_back(i, j);
        i = j;
    }
}

bool ParseConfig(const std::string& text, Config& c, std::string& err)
{
    Config out;
    out.toggle = 0;
    out.panel = 0;
    out.version = 1;   // 文件里没写版本 = 最早的格式
    // 网友改版的设置文件：[General] 里写了 MonsterType，[General] 里的镜头等设置和 [L2] / [Fly] 招式表都是那种怪的
    int fork = -1;
    {
        std::istringstream pre(text);
        std::string l;
        while (std::getline(pre, l)) {
            l = Trim(l.substr(0, l.find(';')));
            if (!l.empty() && l[0] == '[' && Upper(l) != "[GENERAL]") break;
            const auto e = l.find('=');
            if (e != std::string::npos && Trim(l.substr(0, e)) == "MonsterType") fork = KindOf((unsigned)std::atoi(Trim(l.substr(e + 1)).c_str()));
        }
    }
    out.fork = fork;
    if (fork >= 0) out.control = fork;
    const int generalMon = fork >= 0 ? fork : kKindFatalis;
    std::istringstream in(text);
    std::string line;
    // -1 = General，-2 = [Fatalis]，-3 = [Rajang]，-5 = [Alatreon]，-6 = [Velkhana]，0..8 = 招式表；-4 = 认不出的段（跳过）
    int section = -1;
    int lineNo = 0;
    std::string bad;
    bool hasPanel = false, hasPanelKey = false;
    while (std::getline(in, line)) {
        ++lineNo;
        std::string comment;
        const auto sc = line.find(';');
        if (sc != std::string::npos) {
            comment = Trim(line.substr(sc + 1));
            line.erase(sc);
        }
        line = Trim(line);
        if (line.empty()) continue;
        if (line[0] == '[') {
            const std::string name = Upper(Trim(line.substr(1, line.find(']') - 1)));
            section = name == "GENERAL" ? -1 : name == "FATALIS" ? -2 : name == "RAJANG" ? -3 : name == "ALATREON" ? -5
                    : name == "VELKHANA" ? -6
                    : name == "L2" ? kL2 : name == "L4" ? kL4 : name == "FLY" ? kFly : name == "HIGH" ? kHigh
                    : name == "RAJANGMOVES" ? kRajangMoves : name == "ALATREONMOVES" ? kAlatreonMoves
                    : name == "ALATREONFLY" ? kAlatreonFly : name == "VELKHANAMOVES" ? kVelkhanaMoves
                    : name == "VELKHANAFLY" ? kVelkhanaFly : -4;
            // 网友改版：金狮子的招式写在 [L2]，煌黑龙的写在 [L2]、[Fly]
            if (fork == kKindRajang && section >= kL2 && section <= kHigh) section = section == kL2 ? kRajangMoves : -4;
            if (fork == kKindAlatreon && section >= kL2 && section <= kHigh)
                section = section == kL2 ? kAlatreonMoves : section == kFly ? kAlatreonFly : -4;
            if (fork == kKindVelkhana && section >= kL2 && section <= kHigh)
                section = section == kL2 ? kVelkhanaMoves : section == kFly ? kVelkhanaFly : -4;
            continue;
        }
        const auto eq = line.find('=');
        if (eq == std::string::npos || section == -4) continue;
        const std::string k = Trim(line.substr(0, eq)), v = Trim(line.substr(eq + 1));
        if (section == -2 || section == -3 || section == -5 || section == -6) {
            ParseMonKey(out.mon[section == -2 ? kKindFatalis : section == -3 ? kKindRajang : section == -5 ? kKindAlatreon : kKindVelkhana], k, v);
            continue;
        }
        if (section < 0) {
            const float f = (float)std::atof(v.c_str());
            const bool on = std::atoi(v.c_str()) != 0;
            // 老格式：全队消息只有一条，写在 [General] 里，四只怪都用它（各怪物段里有自己的会覆盖）
            if (k == "PartyText") {
                for (MonCfg& mc : out.mon) mc.partyText = v;
                continue;
            }
            if (ParseMonKey(out.mon[generalMon], k, v)) continue;   // 老格式：黑龙（或网友改版那种怪）的设置写在 [General] 里
            if (k == "Version") out.version = std::atoi(v.c_str());
            else if (k == "Control") out.control = ParseKind(v);
            else if (k == "Toggle") out.toggle = ParseCombo(v);
            else if (k == "ButtonStyle") out.psButtons = Upper(v) == "PS";
            else if (k == "ToggleKey") out.toggleKey = keys::FromName(v);
            else if (k == "Panel") { out.panel = ParseCombo(v); hasPanel = true; }
            else if (k == "PanelKey") { out.panelKey = keys::FromName(v); hasPanelKey = true; }
            else if (k == "HpBar") out.hpBar = on;
            else if (k == "HpBarX") out.hpBarX = f;
            else if (k == "HpBarY") out.hpBarY = f;
            else if (k == "HpBarWidth") out.hpBarWidth = f;
            else if (k == "MonsterHpBar") out.monsterHpBar = on;
            else if (k == "FatalisHp") out.fatalisHp = std::fmin(1000.0f, std::fmax(10.0f, f));
            else if (k == "RajangHp") out.rajangHp = std::fmin(1000.0f, std::fmax(10.0f, f));
            else if (k == "AlatreonHp") out.alatreonHp = std::fmin(1000.0f, std::fmax(10.0f, f));
            else if (k == "VelkhanaHp") out.velkhanaHp = std::fmin(1000.0f, std::fmax(10.0f, f));
            else if (k == "FatalisFlinch") out.fatalisFlinch = std::fmin(200.0f, std::fmax(0.0f, f));
            else if (k == "RajangFlinch") out.rajangFlinch = std::fmin(200.0f, std::fmax(0.0f, f));
            else if (k == "AlatreonFlinch") out.alatreonFlinch = std::fmin(200.0f, std::fmax(0.0f, f));
            else if (k == "VelkhanaFlinch") out.velkhanaFlinch = std::fmin(200.0f, std::fmax(0.0f, f));
            else if (k == "Invincible") out.invincible = on;
            else if (k == "HideHunter") out.hideHunter = on;
            else if (k == "ShiftNovaDamage") out.shiftNovaDamage = std::fmin(200.0f, std::fmax(0.0f, f));
            else if (k == "NovaDamage") out.novaDamage = std::fmin(200.0f, std::fmax(0.0f, f));
            else if (k == "FanFireDamage") out.fanFireDamage = std::fmin(200.0f, std::fmax(0.0f, f));
            else if (k == "JudgmentDamage") out.judgmentDamage = std::fmin(100.0f, std::fmax(0.0f, f));
            else if (k == "NovaClimb") out.novaClimb = on;
            else if (k == "PartyMessage") out.partyMessage = on;
            continue;
        }
        // 「L1+Cross / Shift+Mouse1」：斜杠前是手柄，后是键鼠，哪边空着（或写 -）就是那边不设
        Binding b;
        const auto slash = k.find('/');
        b.spec = Trim(k.substr(0, slash));
        b.keySpec = slash == std::string::npos ? std::string() : Trim(k.substr(slash + 1));
        if (b.spec == "-") b.spec.clear();
        if (b.keySpec == "-") b.keySpec.clear();
        b.combo = b.spec.empty() ? 0 : ParseCombo(b.spec);
        b.keys = b.keySpec.empty() ? std::vector<int>() : keys::Parse(b.keySpec);
        b.label = comment;
        b.order = lineNo;
        // 「37,38 P2P3」：数字是动作编号，P 开头的是阶段（不写 = 所有阶段）。「97+111+113」：连招
        std::string vv = v;
        b.chain = vv.find('+') != std::string::npos;
        std::replace(vv.begin(), vv.end(), ',', ' ');
        std::replace(vv.begin(), vv.end(), '+', ' ');
        std::stringstream ids(vv);
        std::string t;
        unsigned phases = 0;
        while (ids >> t) {
            if (t == "\xE8\xBF\x9B\xE6\x80\x92") b.enrage = true;      // 进怒
            else if (t == "\xE9\xAB\x98\xE5\x8F\xB0") b.mode = kHigh;              // 高台：切到高台招式
            else if (t == "\xE4\xB8\xA4\xE8\xB6\xB3") b.mode = kL2;               // 两足：切回两足招式
            else if (t == "\xE6\x80\x92\xE5\x89\x8D") b.rage = 0;     // 怒前
            else if (t == "\xE6\x80\x92\xE5\x90\x8E") b.rage = 1;     // 怒后
            else if (t[0] == 'P' || t[0] == 'p') {
                for (char ch : t)
                    if (ch >= '1' && ch <= '3') phases |= 1u << (ch - '1');
            } else {
                b.seq.push_back(std::atoi(t.c_str()));
            }
        }
        if (phases) b.phases = phases;
        const bool padBad = !b.spec.empty() && !b.combo, keyBad = !b.keySpec.empty() && b.keys.empty();
        // 两边都没设的也留着（面板里清空的，之后还能再设）
        if (padBad || keyBad || (b.seq.empty() && b.mode < 0)) {
            bad += (bad.empty() ? "" : "、") + std::to_string(lineNo);
            continue;
        }
        out.keys[section].push_back(b);
    }
    if (!out.toggle) out.toggle = XINPUT_GAMEPAD_LEFT_THUMB | XINPUT_GAMEPAD_RIGHT_THUMB;
    if (!out.toggleKey) out.toggleKey = VK_F6;
    // 老的配置文件没有这两行：用默认的。写了但认不出（或者清空了）就是不设
    if (!hasPanel) out.panel = XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_RIGHT_THUMB;
    if (!hasPanelKey) out.panelKey = VK_F7;
    RefreshBindings(out);
    c = out;
    if (!bad.empty()) err = "第 " + bad + " 行的按键无法识别，已忽略";
    return true;
}

const Config& DefaultConfig()
{
    static const Config c = [] {
        Config d;
        std::string err;
        ParseConfig(kDefault, d, err);
        return d;
    }();
    return c;
}

std::string ConfigText(const Config& c)
{
    const std::size_t W = 22;
    std::string o;
    auto kvLine = [&](const char* key, const std::string& val, const char* comment) {
        o += Line(std::string(key) + " = " + val, comment ? comment : "", W);
    };
    o += "; 咒灵操术 设置（改完保存即生效，也可以在游戏里打开设置面板修改）\r\n";
    o += "\r\n[General]\r\n";
    o += Line("Version = " + std::to_string(c.version), "设置文件的格式，别改", W);
    kvLine("Control", KindName(c.control), "操控哪只：黑龙、金狮子、煌黑龙 或 冰呪龙");
    kvLine("ButtonStyle", c.psButtons ? "PS" : "Xbox", "出招表的按键名：PS 或 Xbox");
    kvLine("Toggle", ComboSpec(c.toggle, c.psButtons), "手柄：开始 / 停止操控");
    kvLine("ToggleKey", keys::Name(c.toggleKey), "键盘：开始 / 停止操控");
    kvLine("Panel", c.panel ? ComboSpec(c.panel, c.psButtons) : "-", "手柄：打开设置面板");
    kvLine("PanelKey", c.panelKey ? keys::Name(c.panelKey) : "-", "键盘：打开设置面板");
    kvLine("HpBar", c.hpBar ? "1" : "0", "左上角显示操控的怪物的血条（盖住猎人血条）");
    kvLine("HpBarX", Num(c.hpBarX), "血条位置和长度（按 1080p 算）");
    kvLine("HpBarY", Num(c.hpBarY), nullptr);
    kvLine("HpBarWidth", Num(c.hpBarWidth), nullptr);
    kvLine("MonsterHpBar", c.monsterHpBar ? "1" : "0", "右上角显示其他大型怪物的血条");
    kvLine("FatalisHp", Num(c.fatalisHp), "黑龙血量（原本的百分之几，100 = 不改）");
    kvLine("RajangHp", Num(c.rajangHp), "金狮子血量（原本的百分之几，100 = 不改）");
    kvLine("AlatreonHp", Num(c.alatreonHp), "煌黑龙血量（原本的百分之几，100 = 不改）");
    kvLine("VelkhanaHp", Num(c.velkhanaHp), "冰呪龙血量（原本的百分之几，100 = 不改）");
    kvLine("FatalisFlinch", Num(c.fatalisFlinch), "黑龙被其他怪物打中时的硬直（百分比，100 = 不改）");
    kvLine("RajangFlinch", Num(c.rajangFlinch), "金狮子被其他怪物打中时的硬直（百分比，100 = 不改）");
    kvLine("AlatreonFlinch", Num(c.alatreonFlinch), "煌黑龙被其他怪物打中时的硬直（百分比，100 = 不改）");
    kvLine("VelkhanaFlinch", Num(c.velkhanaFlinch), "冰呪龙被其他怪物打中时的硬直（百分比，100 = 不改）");
    kvLine("Invincible", c.invincible ? "1" : "0", "操控时猎人无敌");
    kvLine("HideHunter", c.hideHunter ? "1" : "0", "操控时隐藏自己的猎人");
    kvLine("ShiftNovaDamage", Num(c.shiftNovaDamage), "转阶段劫火对其他怪物的伤害（百分比，100 = 不改）");
    kvLine("NovaDamage", Num(c.novaDamage), "P3 劫火对其他怪物的伤害（百分比，100 = 不改）");
    kvLine("FanFireDamage", Num(c.fanFireDamage), "黑龙扇形火对其他怪物的伤害（百分比，100 = 不改）");
    kvLine("JudgmentDamage", Num(c.judgmentDamage), "煌黑龙审判对其他怪物的伤害（对方最大血量的百分比，0 = 不打）");
    kvLine("NovaClimb", c.novaClimb ? "1" : "0", "彩蛋：煌黑龙空中龙魂释放只放起手，连着按越飞越高");
    kvLine("PartyMessage", c.partyMessage ? "1" : "0", "开始操控时发全队消息（内容在各怪物的 PartyText）");

    auto monSection = [&](int kind) {
        const MonCfg& m = c.mon[kind];
        const bool raj = kind == kKindRajang, ala = kind == kKindAlatreon, vel = kind == kKindVelkhana;
        o += "\r\n" + Line(raj ? "[Rajang]" : ala ? "[Alatreon]" : vel ? "[Velkhana]" : "[Fatalis]",
                           raj ? "金狮子（激昂金狮子同）" : ala ? "煌黑龙" : vel ? "冰呪龙（历战王冰呪龙同）" : "黑龙", W);
        kvLine("CameraHeight", Num(m.camHeight), "镜头转动中心的高度");
        kvLine("CameraForward", Num(m.camForward), "转动中心前后位置（负数往尾巴挪）");
        kvLine("BodyFront", Num(m.bodyFront), "镜头在头那一侧时的距离");
        kvLine("BodyBack", Num(m.bodyBack), "镜头在尾巴那一侧时的距离");
        kvLine("BodyWidth", Num(m.bodyWidth), "镜头在两侧时的距离");
        kvLine("CameraMargin", Num(m.camMargin), "镜头离身体多远");
        kvLine("CameraShoulder", Num(m.camShoulder), "镜头左右偏移（0 = 怪物在画面正中）");
        kvLine("CameraPitch", Num(m.camPitch), "镜头随视线抬高的比例（100 = 完全跟随，调小 = 往下看时镜头抬得低些）");
        kvLine("CameraFollow", m.camFollow ? "1" : "0", "镜头跟随操控的怪物（0 = 用游戏原本的镜头）");
        kvLine("TurnSpeed", Num(m.turnSpeed), "转身速度（度/秒）");
        kvLine("AimDistance", Num(m.aimDistance), "招式瞄准距离");
        kvLine("LoopTime", Num(m.loopTime), raj ? "奔跑等持续动作的时长（秒）" : ala ? "龙车、急速上升等持续动作的时长（秒）"
                                            : vel ? "急速上升等持续动作的时长（秒）" : "龙车等持续动作的时长（秒）");
        kvLine("CancelPercent", Num(m.cancelPercent), "取消后摇：招式放到百分之多少后可以按下一招打断（100 = 必须放完）");
        kvLine("PreInput", Num(m.preInput), "预输入窗口：离能接下一招不到多少秒时按的招才排队，更早按的作废（2 = 不限）");
        kvLine("EarForward", Num(m.earForward), "听声音的位置：前方多远");
        kvLine("EarHeight", Num(m.earHeight), "听声音的位置：离地多高");
        kvLine("SoundBoost", Num(m.soundBoost), "操控时声音放大（100 = 不放大）");
        kvLine("NearDistance", Num(m.nearDistance), kind != kKindFatalis ? "近身 / 远处两个版本的招式：目标比这近用近身版"
                                                         : "小拍、大拍、大咬按目标远近自动选版本：比这近用近身版");
        if (raj) kvLine("RunAction", std::to_string(m.runAction), "按住 L1 / Shift 推摇杆时跑的动作（10 = 冲锋，0 = 不能跑）");
        else if (ala) kvLine("FlyMove", std::to_string(m.flyMove), "飞行时推摇杆用的移动动作（21 = 空中平移，0 = 只原地转向）");
        else if (vel) kvLine("FlyMove", std::to_string(m.flyMove), "飞行时推摇杆用的移动动作（20 = 滑翔移动，0 = 只原地转向）");
        else kvLine("FlyMove", std::to_string(m.flyMove), "飞行时推摇杆用的移动动作（12 = 飞天调位，0 = 只原地转向）");
        kvLine("AiFilter", m.aiFilter ? "1" : "0", raj ? "受击、硬直、倒地、骑乘交给游戏按原本的时机触发"
                                                   : ala ? "审判、受击、倒地、骑乘交给游戏按原本的时机触发"
                                                   : vel ? "冰甲强化、冰甲全开、受击、倒地、骑乘交给游戏按原本的时机触发"
                                                         : "进怒、被动下压、硬直、转阶段和劫火交给游戏按原本的时机触发");
        kvLine("AiAllow", RangesText(m.aiAllow),
               raj ? "放行的动作编号（103~104 抓取落空，142~204 受击、硬直、倒地、陷阱，205~211 死亡，212~221 骑乘，347 红手解除）"
               : ala ? "放行的动作编号（53~107 受击、倒地、骑乘、死亡，133~136 龙魂释放，181~182 终结审判）"
               : vel ? "放行的动作编号（133~137 冰甲强化、冰甲全开，141~202 受击、倒地、骑乘，207~209 死亡）"
                     : "放行的动作编号（4~6 进怒吼叫，74 被动下压，157~179 转阶段，180~197 劫火，217~305 硬直、倒地、骑乘）");
        kvLine("PartyText", m.partyText, "开始操控时发的全队消息（不能有分号）");
    };
    auto table = [&](int s, const char* head, const char* comment) {
        o += "\r\n" + Line(head, comment, W);
        std::vector<const Binding*> list;
        for (const Binding& b : c.keys[s]) list.push_back(&b);
        std::stable_sort(list.begin(), list.end(), [](const Binding* a, const Binding* b) { return a->order < b->order; });
        for (const Binding* b : list) {
            std::string left = b->spec.empty() ? "-" : b->spec;
            if (!b->keySpec.empty()) left += " / " + b->keySpec;
            std::string val = b->mode == kHigh ? "高台" : b->mode == kL2 ? "两足" : "";
            for (std::size_t i = 0; i < b->seq.size(); ++i) val += (i ? (b->chain ? "+" : ",") : "") + std::to_string(b->seq[i]);
            const std::string ph = PhaseText(b->phases);
            if (!ph.empty()) val += " " + ph;
            if (b->rage == 0) val += " 怒前";
            if (b->rage == 1) val += " 怒后";
            if (b->enrage) val += " 进怒";
            if (left.size() < 26) left.resize(26, ' ');
            o += Line(left + "= " + val, b->label, 42);
        }
    };

    monSection(kKindFatalis);
    o += "\r\n";
    o += "; 招式按键：手柄 / 键鼠 = 动作编号 条件 ; 招式名\r\n"
         "; 多段招式只填第一段，后面游戏自己接。用 + 连起来的是连招（如 97+111+113）：一段放完再放下一段，落空就停。\r\n"
         "; 条件：P1、P2P3 等 = 只在这些阶段；怒前 / 怒后 = 只在没发怒 / 发怒时；进怒 = 放完让怪物进入愤怒状态。\r\n"
         "; 同一个键可以写好几行，按当时的阶段和怒自动选。\r\n"
         "; 手柄：左摇杆走路，右摇杆转镜头，R3 开关自动瞄准，Share 显示 / 隐藏出招表。\r\n"
         "; 键鼠：WASD 走路，鼠标转镜头，鼠标中键开关自动瞄准，Tab 显示 / 隐藏出招表。\r\n"
         "; 手柄按键名：Cross Circle Square Triangle L1 R1 L2 R2 L3 R3 Up Down Left Right（也认 Xbox 的 A B X Y LB RB LT RT LS RS）。\r\n"
         "; 键鼠按键名：Mouse1~Mouse5（左键、右键、中键、两个侧键）、字母、数字、Space、Tab、Shift、Ctrl、Alt。\r\n"
         "; 组合用 + 连接；只用手柄或只用键鼠的，另一边写 - 或不写。\r\n"
         "; 小拍、大拍、大咬按目标远近，正面地毯火、360度火按目标在左边还是右边，自动换成对应的版本。\r\n"
         "; [High] 是高台招式：两足时按「高台招式」切过去，按「返回」切回来（值写「高台」「两足」的就是切换键）。\r\n";
    table(kL2, "[L2]", "黑龙两足站立");
    table(kL4, "[L4]", "黑龙四足");
    table(kFly, "[Fly]", "黑龙飞行");
    table(kHigh, "[High]", "黑龙高台");
    monSection(kKindRajang);
    table(kRajangMoves, "[RajangMoves]", "金狮子招式");
    monSection(kKindAlatreon);
    o += "\r\n; 煌黑龙起飞后用 [AlatreonFly]，落地后用 [AlatreonMoves]，自动切换。\r\n";
    table(kAlatreonMoves, "[AlatreonMoves]", "煌黑龙地面招式");
    table(kAlatreonFly, "[AlatreonFly]", "煌黑龙飞行招式");
    monSection(kKindVelkhana);
    o += "\r\n; 冰呪龙起飞后用 [VelkhanaFly]，落地后用 [VelkhanaMoves]，自动切换。\r\n";
    table(kVelkhanaMoves, "[VelkhanaMoves]", "冰呪龙地面招式");
    table(kVelkhanaFly, "[VelkhanaFly]", "冰呪龙飞行招式");
    return o;
}

bool SaveConfig(const std::wstring& path, const Config& c)
{
    const std::string text = ConfigText(c);
    const std::wstring tmp = path + L".tmp";
    HANDLE w = ::CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (w == INVALID_HANDLE_VALUE) return false;
    static const unsigned char bom[3] = {0xEF, 0xBB, 0xBF};
    DWORD n = 0;
    bool ok = ::WriteFile(w, bom, 3, &n, nullptr) && n == 3;
    ok = ok && ::WriteFile(w, text.data(), (DWORD)text.size(), &n, nullptr) && n == text.size();
    ::CloseHandle(w);
    // 先写临时文件再换过去：写到一半游戏崩了，原来的设置还在
    ok = ok && ::MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok) ::DeleteFileW(tmp.c_str());
    return ok;
}

bool LoadConfig(const std::wstring& path, Config& c, std::string& err)
{
    HANDLE f = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    std::string text;
    if (f == INVALID_HANDLE_VALUE) {
        if (::GetLastError() != ERROR_FILE_NOT_FOUND) { err = "配置文件读取失败"; return false; }
        text = kDefault;
        HANDLE w = ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
        if (w != INVALID_HANDLE_VALUE) {
            static const unsigned char bom[3] = {0xEF, 0xBB, 0xBF};
            DWORD n = 0;
            ::WriteFile(w, bom, 3, &n, nullptr);
            ::WriteFile(w, text.data(), (DWORD)text.size(), &n, nullptr);
            ::CloseHandle(w);
        }
    } else {
        char buf[4096];
        DWORD n = 0;
        while (::ReadFile(f, buf, sizeof(buf), &n, nullptr) && n) text.append(buf, n);
        ::CloseHandle(f);
        if (text.size() >= 3 && (unsigned char)text[0] == 0xEF) text.erase(0, 3);
    }
    return ParseConfig(text, c, err);
}
