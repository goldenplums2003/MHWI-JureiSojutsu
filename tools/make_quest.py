# -*- coding: utf-8 -*-
# 生成咒灵操术的自制任务（QuestLoader 加载，出现在自由任务 MR★6 里），全在塞尔埃尔伯恩城 st417：
#   90417 黑龙与激昂金狮子   90419 黑龙与煌黑龙   90420 激昂金狮子与煌黑龙
#   （90418 / 90421 是普通金狮子的版本，12-06 用户说只要激昂金狮子，删了；编号空着不挪）
#   90422 黑龙与历战王冰呪龙   90423 激昂金狮子与历战王冰呪龙   90424 煌黑龙与历战王冰呪龙（2.0 补齐四只的两两组合）
#   90425 百炼成钢 龙争虎斗（名字仿 B 站 mod 任务「百炼成钢 守经达权」）：黑龙、煌黑龙、历战王冰呪龙、激昂金狮子四只同场（四个人各操控一只）
#   （列表按编号排。百炼成钢原来是 90422，12-08 用户要它排在两两的后面，改成 90425；
#    90422 让给冰呪龙的组合，这样旧包装过的人覆盖安装时旧文件正好被盖掉，不会多出一个重复任务）
#   py -3 tools/make_quest.py [--install]
#   输出：out/quest/nativePC/…（散文件）和 out/咒灵操术 自制任务.zip
#
# 原版文件先用 chunkx.py 解到 gamedata/orig：
#   py -3 tools/chunkx.py get gamedata/orig "questData_(51612|51607|51611)\.mib$" "em013_00_st417_00\.sobj$" \
#       "em023_05_st202_00\.sobj$" "em050_00_st416_01\.sobj$" "q51612_\w+\.gmd$" \
#       "questData_66850\.mib$" "em124_00_st202_00\.sobj$"
#
# 做法：
#   任务  拿黑龙原版任务 51612（st417，MR★6）改：编号、时间 50 分钟、图标、两个「讨伐」目标、需完成 2 个；
#         两个怪物槽各抄一份含这只怪的原版任务里的那一格（体力 / 攻击等行号），+4 换成 sobj 号。
#         四只的任务目标写成「狩猎所有目标」(0x01, 0x04, 0, 0, 只数)、需完成 1 个，槽 0~3 依次放。
#         出现方式（偏移 = Aradi 任务编辑器的 data2 偏移 + 4）：0x84 任务类型，1/2/4/8 = 狩猎/讨伐/捕获/交付（表格出现），
#         0x10 = 狩猎（顺序出现），0x20 = 特殊（表格出现）。51612 是 2：表格模式下槽 0、1 必出，槽 2~4 按 0x2B0/0x2B4/0x2B8
#         的几率出（51612 全是 0），所以第一版百炼成钢（当时编号 90422）只出了槽 0、1（12-06 实测只有黑龙和煌黑龙）。
#         原版「狩猎所有目标」的多怪任务都是 0x10，每个槽的规则在 0x290 + 4·i（i = 0~4）：0 开场强制出现、3 地图空了才出现、
#         5 延迟出现、6 不出现、1 未知（5 只的「深绿的蓝调」66601 槽 3、4 是它）。原版 47 个顺序出现的任务里，
#         开场强制出现的最多 3 只，槽 3、4 从来没有设成 0（66806「缤纷色彩」是两只先上、地图空了再上两只）。
#   出生点 文件名 emXXX_YY_st417_<sobj 号>.sobj。st417 原版只有黑龙的（em013_00_st417_00，直接用）；
#         金狮子、冰呪龙拿斗技场的 sobj、煌黑龙拿 st416 的 sobj 改坐标，区域点换成 st417 的（见各自函数）。
#         同一种怪站不同位置用不同的 sobj 号；同一位置的文件几个任务共用。
#   文本  拿 q51612 各语言的 gmd 换字符串（键名、哈希不变；中文简繁各一份，其余语言用英文）。
#
# .mib：Blowfish-ECB，前后按 4 字节翻转字节序，密钥见 KEY（QuestDataDump / Aradi 任务编辑器同一个）。
import argparse, math, os, shutil, struct, sys, zipfile, zlib

from Crypto.Cipher import Blowfish

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
ORIG = os.path.join(ROOT, 'gamedata', 'orig')
GAME_NATIVE = r'D:\steam\steamapps\common\Monster Hunter World\nativePC'
KEY = b'TZNgJfzyD2WKiuV4SglmI6oN5jP2hhRJcBwzUooyfIUTM4ptDYGjuRTP'

FATALIS, FURIOUS, ALATREON, VELKHANA = 101, 92, 87, 79
SLOT = 0x41
SLOT0 = 0xB0

# 每种怪：模型文件名、任务图标、抄怪物槽的原版任务、名字（简体 / 繁体 / 英文）
MON = {
    FATALIS: dict(file='em013_00', icon=126, quest=51612, names=('黑龙', '黑龍', 'Fatalis')),
    FURIOUS: dict(file='em023_05', icon=121, quest=51607, names=('激昂金狮子', '激昂金獅子', 'Furious Rajang')),   # MR★6 大蚁冢荒地
    ALATREON: dict(file='em050_00', icon=124, quest=51611, names=('煌黑龙', '煌黑龍', 'Alatreon')),             # 煌黑龙原版任务
    # 雪花沉睡（The Place Where Winter Sleeps）：历战王冰呪龙的活动任务，槽里 +0xC 是 1、体力行号 809
    VELKHANA: dict(file='em124_00', icon=74, quest=66850, names=('历战王冰呪龙', '歷戰王冰呪龍', 'Arch-Tempered Velkhana')),
}

FAT_POS = (1345.0, 8.3487548828125, 3945.0)   # 黑龙原版出生点（em013_00_st417_00.sobj）
RAJ_POS = (1263.0, 20.0, 5713.0)              # 90417 里金狮子的出生点（黑龙区域点那条线的中点）
FAR_POS = (1280.0, 30.0, 6400.0)              # 煌黑龙和黑龙同场：都是大块头，往那条线的远端再挪 7 米（离黑龙约 25 米）

# 场地：把 stage\st417\common\nav\st417.nav 里的坐标画成俯视图，地面大致是 x -2700~5300、z 200~7500，
# 地面高度 0 上下，中心约 (1300, 3800)（四周 cTerrainPoint 高台点也绕着它对称）
CENTER = (1300.0, 20.0, 3800.0)
# 90425（百炼成钢）：四只摆成正方形（四个角），都面朝正方形中心。
# 导航网格在 z 约 1600~1880 处分成两块（北边那条是规则网格，游戏里看是地图 1/4 处的一道分割），从场地中心往北 19 米就到线，
# 出生在线外的怪过不来（12-07 煌黑龙在 28 米处就是这样）。北边的怪要离线一个身位以上，南边以 z 6600 为限（实测过没问题），
# 所以正方形中心往南挪到 z 4650，四角离中心 24.7 米（边长 35 米）：北边两只 z 2900（离分割线 10 米以上），南边两只 z 6400。
# 站位改过几次：十字 23 米 → 28 米（用户嫌近）→ 25 米、北边那只 10 米（不再是正方形）→ 现在（用户要正方形）。
# 金狮子和冰呪龙有互斗动作，放对角；黑龙最大，放东南角（离南边、东边都还有十米以上）
SQUARE_CENTER = (1300.0, 20.0, 4650.0)
NW, NE = (-450.0, 20.0, 2900.0), (3050.0, 20.0, 2900.0)
SW, SE = (-450.0, 20.0, 6400.0), (3050.0, 20.0, 6400.0)

# 出生点文件：(怪, sobj 号) → 位置；None = 原版文件，不生成
SPAWNS = {
    (FATALIS, 0): None,
    (FURIOUS, 0): RAJ_POS,
    (ALATREON, 0): FAR_POS,
    (ALATREON, 1): FAT_POS,
    (FATALIS, 1): SE,
    (ALATREON, 2): NW,
    (VELKHANA, 0): NE,
    (FURIOUS, 1): SW,
    # 冰呪龙两两同场（2.0）：冰呪龙和煌黑龙一样是大块头，站煌黑龙在那两个任务里的位置
    (VELKHANA, 1): FAR_POS,                   # 和黑龙同场（同 90419）、和煌黑龙同场（煌黑龙站 FAT_POS，同 90419 的黑龙）
    (VELKHANA, 2): FAT_POS,                   # 和激昂金狮子同场（同 90420）
}
# 这几个出生点面朝场地中心，其余朝向 0（和黑龙原版一样）
FACE_CENTER = {(FATALIS, 1), (ALATREON, 2), (VELKHANA, 0), (FURIOUS, 1)}

# 任务：编号、第 1 只（槽 0、目标 1）、第 2 只（槽 1、目标 2），各是 (怪, sobj 号)
QUESTS = [
    (90417, (FATALIS, 0), (FURIOUS, 0)),
    (90419, (FATALIS, 0), (ALATREON, 0)),
    (90420, (FURIOUS, 0), (ALATREON, 1)),
    (90422, (FATALIS, 0), (VELKHANA, 1)),
    (90423, (FURIOUS, 0), (VELKHANA, 2)),
    (90424, (ALATREON, 1), (VELKHANA, 1)),
]

# 狩猎所有目标：编号、名字（简体 / 繁体 / 英文）、几只 (怪, sobj 号)
ALL_QUESTS = [
    (90425, ('百炼成钢 龙争虎斗', '百煉成鋼 龍爭虎鬥', 'Forged Steel: Monster Clash'), ((FATALIS, 1), (ALATREON, 2), (VELKHANA, 0), (FURIOUS, 1))),
]


def yaw_of(key):
    # 朝向（度）：前方 = (sin, cos)，和插件 control.cpp 里的约定一样
    if key not in FACE_CENTER:
        return 0.0
    x, _, z = SPAWNS[key]
    return math.degrees(math.atan2(SQUARE_CENTER[0] - x, SQUARE_CENTER[2] - z))


def swap4(b):
    return b''.join(b[i:i + 4][::-1] for i in range(0, len(b), 4))


def mib_dec(b):
    return bytearray(swap4(Blowfish.new(KEY, Blowfish.MODE_ECB).decrypt(swap4(b))))


def mib_enc(b):
    return swap4(Blowfish.new(KEY, Blowfish.MODE_ECB).encrypt(swap4(bytes(b))))


def rd(path):
    return open(os.path.join(ORIG, path), 'rb').read()


def sobj_name(em, n):
    return '%s_st417_%02d.sobj' % (MON[em]['file'], n)


# ---------------------------------------------------------------------------
#  任务
# ---------------------------------------------------------------------------
def mon_slot(em, n):
    src = mib_dec(rd(r'quest\questData_%05d.mib' % MON[em]['quest']))
    slot = bytearray(src[SLOT0:SLOT0 + SLOT])
    assert struct.unpack_from('<i', slot, 0)[0] == em
    struct.pack_into('<I', slot, 4, n)               # sobj 号 → emXXX_YY_st417_<n>.sobj
    return slot


def base_mib(qid, mons):
    d = mib_dec(rd(r'quest\questData_51612.mib'))
    assert len(d) == 0x450 and struct.unpack_from('<i', d, SLOT0)[0] == FATALIS
    assert all(struct.unpack_from('<i', d, SLOT0 + SLOT * i)[0] == -1 for i in range(1, 7)), '51612 除了第 1 格都该是空的'
    assert struct.unpack_from('<I', d, 0x1B)[0] == 417
    assert 1 <= len(mons) <= 5

    struct.pack_into('<I', d, 0x0A, qid)
    struct.pack_into('<I', d, 0x43, 50)              # 时间（分钟）
    struct.pack_into('<5H', d, 0x48, *([MON[em]['icon'] for em, _ in mons] + [127] * (5 - len(mons))))
    for i, (em, n) in enumerate(mons):
        d[SLOT0 + SLOT * i:SLOT0 + SLOT * (i + 1)] = mon_slot(em, n)             # 整格换掉
    return d


def make_mib(qid, a, b):
    d = base_mib(qid, (a, b))
    for i, (em, n) in enumerate((a, b)):
        d[0x57 + 8 * i:0x5F + 8 * i] = struct.pack('<BBHHH', 0x21, 0, 0, em, 1)   # 目标：讨伐 ×1
    d[0x67] = 2                                      # 两个目标都要完成
    return mib_enc(d)


QTYPE, QTYPE_SEQ = 0x84, 0x10    # 任务类型：顺序出现的狩猎任务
SPAWN_RULE = 0x290               # 槽 0~4 的出现规则，每个 4 字节，只用最低字节；0 = 开场强制出现


def make_mib_all(qid, mons):
    d = base_mib(qid, mons)
    d[0x57:0x5F] = struct.pack('<BBHHH', 0x01, 0x04, 0, 0, len(mons))   # 狩猎所有目标
    d[0x5F:0x67] = bytes(8)
    d[0x67] = 1
    # 照原版多怪任务改成顺序出现，几只都开场强制出现。原版从没有开场强制 4 只的，
    # 这一版用来实测是不是最多 3 只（冰呪龙放槽 2、金狮子放槽 3：金狮子的出生点格式在 90417 里出过）
    d[QTYPE] = QTYPE_SEQ
    for i in range(5):
        struct.pack_into('<I', d, SPAWN_RULE + 4 * i, 0)
    return mib_enc(d)


# ---------------------------------------------------------------------------
#  出生点
# ---------------------------------------------------------------------------
CEMSETTER = bytes.fromhex('3add3d46') + b'cEmSetter\0'
DESIRE = bytes.fromhex('3add3d46') + b'cEmDesireSetter\0'
SPAWN_HASH = bytes.fromhex('c8b3420e')


def fatalis_sobj():
    fat = rd(r'quest\enemy\boss\em013_00_st417_00.sobj')
    assert struct.unpack_from('<I', fat, 0x21F)[0] == 1 and len(fat) == 0x223 + 0x30
    assert fat[0x183:0x183 + len(DESIRE)] == DESIRE
    return fat


def make_sobj_fatalis(pos, yaw, name):
    # 黑龙原版的 st417_00 只改位置、朝向和唯一编号
    f = bytearray(fatalis_sobj())
    assert struct.unpack_from('<I', f, 0xC6)[0] == FATALIS and struct.unpack_from('<I', f, 0xD6)[0] == path_uid('em013_00_st417_00.sobj')
    j = f.find(SPAWN_HASH)
    assert f.count(SPAWN_HASH) == 1 and struct.unpack_from('<3f', f, j + 4) == struct.unpack_from('<3f', f, 0x2A)
    struct.pack_into('<3f', f, 0x2A, *pos)
    struct.pack_into('<3f', f, 0x36, -0.0, yaw, 0.0)
    struct.pack_into('<I', f, 0xD6, path_uid(name))
    struct.pack_into('<3f', f, j + 4, *pos)
    return bytes(f)


def make_sobj_velkhana(pos, yaw, name):
    # 斗技场的 em124_00_st202_00（一只怪的格式，和金狮子的一样，只是 setter 参数短 28 字节）：改坐标，区域点换成黑龙在 st417 的那一组
    v = bytearray(rd(r'quest\enemy\boss\em124_00_st202_00.sobj'))
    fat = fatalis_sobj()
    assert len(v) == 0x217 + 3 * 0x30 and struct.unpack_from('<I', v, 0x14)[0] == 2
    assert v[0x18:0x26] == CEMSETTER and struct.unpack_from('<I', v, 0xBA)[0] == VELKHANA
    assert struct.unpack_from('<I', v, 0xCA)[0] == path_uid('em124_00_st202_00.sobj') and struct.unpack_from('<I', v, 0xD6)[0] == 5
    assert v[0x14F:0x153] == SPAWN_HASH and struct.unpack_from('<I', v, 0x14B)[0] == 1
    assert v[0x177:0x213] == fat[0x183:0x21F] and struct.unpack_from('<I', v, 0x213)[0] == 3

    struct.pack_into('<3f', v, 0x2A, *pos)
    struct.pack_into('<3f', v, 0x36, -0.0, yaw, 0.0)
    struct.pack_into('<I', v, 0xCA, path_uid(name))
    struct.pack_into('<I', v, 0xD6, 0)               # 斗技场的是 5（像是登场方式）；黑龙、金狮子都是 0，在 st417 出生过
    struct.pack_into('<3f', v, 0x153, *pos)          # 出生点（半径 100 不变）
    return bytes(v[:0x213]) + struct.pack('<I', 1) + fat[0x223:0x253]


def make_sobj_rajang(em, pos, name, yaw=0.0):
    # 斗技场的 sobj（一只怪的格式）改坐标，末尾的区域点换成黑龙在 st417 的那一组
    raj = bytearray(rd(r'quest\enemy\boss\em023_%02d_st202_00.sobj' % (5 if em == FURIOUS else 0)))
    fat = fatalis_sobj()
    assert raj[0x18:0x26] == CEMSETTER
    assert struct.unpack_from('<I', raj, 0xBA)[0] == em
    assert raj[0x16B:0x16F] == SPAWN_HASH and struct.unpack_from('<I', raj, 0x167)[0] == 1
    assert struct.unpack_from('<I', raj, 0x22F)[0] == 3 and len(raj) == 0x233 + 3 * 0x30

    struct.pack_into('<3f', raj, 0x2A, *pos)         # setter 位置
    struct.pack_into('<3f', raj, 0x36, -0.0, yaw, 0.0)   # 朝向（默认 0，和黑龙一样）
    struct.pack_into('<I', raj, 0xCA, zlib.crc32(name.encode()))   # setter 唯一编号，别和黑龙的撞（90417 起就这么取，别改）
    struct.pack_into('<3f', raj, 0x16F, *pos)        # 出生点（半径 100 不变）
    return bytes(raj[:0x22F]) + struct.pack('<I', 1) + fat[0x223:0x253]


def path_uid(name):
    # 原版 setter 的唯一编号：不带扩展名的路径取 CRC32、末尾不取反（em013_00_st417_00 → 79ebb035）
    return zlib.crc32(('quest\\enemy\\boss\\' + name[:-len('.sobj')]).encode()) ^ 0xFFFFFFFF


def make_sobj_alatreon(pos, name, yaw=0.0):
    # 煌黑龙原版任务 51611 用的 st416_01：cEmSetter + 两个 cEmDesireSetter（类型 4 的线 ×2、类型 5 的点 ×2，都在 st416 的坐标上）。
    # 改坐标；类型 4 换成黑龙在 st417 的那条线（金狮子也是这么换的），类型 5（场地中央）挪到 st417 场地中央。
    a = bytearray(rd(r'quest\enemy\boss\em050_00_st416_01.sobj'))
    fat = fatalis_sobj()
    uid0 = path_uid('em050_00_st416_01.sobj')
    assert len(a) == 0x39B and struct.unpack_from('<I', a, 0x14)[0] == 3
    assert a[0x18:0x26] == CEMSETTER and struct.unpack_from('<I', a, 0xC6)[0] == ALATREON
    assert struct.unpack_from('<I', a, 0xCE)[0] == 2 and struct.unpack_from('<I', a, 0xD6)[0] == uid0
    assert struct.unpack_from('<I', a, 0xEE)[0] == uid0
    assert struct.unpack_from('<I', a, 0x16F)[0] == 1 and a[0x173:0x177] == SPAWN_HASH
    assert a[0x19B:0x237] == fat[0x183:0x21F] and struct.unpack_from('<I', a, 0x237)[0] == 2
    assert a[0x29B:0x337] == fat[0x183:0x21F] and struct.unpack_from('<I', a, 0x337)[0] == 2
    assert struct.unpack_from('<I', a, 0x33B + 4)[0] == 5 and struct.unpack_from('<I', a, 0x36B + 4)[0] == 5

    struct.pack_into('<3f', a, 0x2A, *pos)           # setter 位置（原版是 0，黑龙的是出生点，照黑龙）
    struct.pack_into('<3f', a, 0x36, -0.0, yaw, 0.0)     # 朝向（默认 0，和黑龙一样）
    uid = path_uid(name)
    struct.pack_into('<I', a, 0xD6, uid)             # 两条 setter 参数里都有唯一编号
    struct.pack_into('<I', a, 0xEE, uid)
    struct.pack_into('<3f', a, 0x177, *pos)          # 出生点（半径 100 不变）
    for o in (0x33B, 0x36B):
        struct.pack_into('<3f', a, o + 8, *CENTER)   # 场地中央
    return bytes(a[:0x19B]) + bytes(a[0x19B:0x237]) + struct.pack('<I', 1) + fat[0x223:0x253] + bytes(a[0x29B:0x39B])


def make_sobj(em, n):
    name = sobj_name(em, n)
    pos, yaw = SPAWNS[(em, n)], yaw_of((em, n))
    if em == FATALIS:
        return make_sobj_fatalis(pos, yaw, name)
    if em == VELKHANA:
        return make_sobj_velkhana(pos, yaw, name)
    if em == ALATREON:
        return make_sobj_alatreon(pos, name, yaw)
    return make_sobj_rajang(em, pos, name, yaw)


# ---------------------------------------------------------------------------
#  文本
# ---------------------------------------------------------------------------
LANGS = ['ara', 'chS', 'chT', 'eng', 'fre', 'ger', 'ita', 'jpn', 'kor', 'pol', 'ptB', 'rus', 'spa', 'spL']


def quest_name(a, b, k=0):
    A, B = MON[a]['names'][k], MON[b]['names'][k]
    return (A + '与' + B, A + '與' + B, '%s & %s' % (A, B))[k]


# 委托人（12-08 用户定的，所有语言都一样；之前是「咒灵操术」）
CLIENT = 'goldenplums'

# 单独写的任务简介（简体 / 繁体 / 英文），没写的用「A与B同时出现。」。
# 原版简介最多 3 行，中文每行不超过 28 字，英文每行不超过 59 个字符（q51612_eng 是 59/59/50），行间用 \r\n
DESC = {
    90425: ('黑龙之焰，煌黑之审判，冰呪之霜，金狮之雷。\r\n今于虚黑城一决胜负。龙争虎斗，胜者为王。\r\n百炼之后，立于最后者方为真钢。',
            '黑龍之焰，煌黑之審判，冰呪之霜，金獅之雷。\r\n今於虛黑城一決勝負。龍爭虎鬥，勝者為王。\r\n百煉之後，立於最後者方為真鋼。',
            "Fatalis's flame, Alatreon's judgment, Velkhana's frost,\r\nRajang's thunder. Today they clash at Castle Schrade.\r\n"
            'Victor takes all. Only the last one standing is true steel.'),
}


def texts(a, b, lang):
    k = {'chS': 0, 'chT': 1}.get(lang, 2)
    A, B = MON[a]['names'][k], MON[b]['names'][k]
    if k == 0:
        return [quest_name(a, b, 0), '讨伐' + A + '与' + B, None, CLIENT, '%s与%s同时出现。' % (A, B)]
    if k == 1:
        return [quest_name(a, b, 1), '討伐' + A + '與' + B, None, CLIENT, '%s與%s同時出現。' % (A, B)]
    return [quest_name(a, b, 2), 'Slay %s and %s' % (A, B), None, CLIENT, '%s and %s appear together.' % (A, B)]


def texts_all(qid, names, mons, lang):
    k = {'chS': 0, 'chT': 1}.get(lang, 2)
    ns = [MON[em]['names'][k] for em, _ in mons]
    if k == 0:
        t = [names[0], '狩猎所有目标', None, CLIENT, '、'.join(ns[:-1]) + '与' + ns[-1] + '同时出现。']
    elif k == 1:
        t = [names[1], '狩獵所有目標', None, CLIENT, '、'.join(ns[:-1]) + '與' + ns[-1] + '同時出現。']
    else:
        t = [names[2], 'Hunt all target monsters', None, CLIENT, ', '.join(ns[:-1]) + ' and ' + ns[-1] + ' appear together.']
    if qid in DESC:
        t[4] = DESC[qid][k]
    return t


def make_gmd(qid, lang, strs):
    raw = rd(r'common\text\quest\q51612_%s.gmd' % lang)
    assert raw[:4] == b'GMD\0'
    kc, sc, kbs, sbs, nl = struct.unpack_from('<5I', raw, 20)
    assert raw[40:40 + nl] == b'q51612'
    strings = raw[len(raw) - sbs:].split(b'\0')[:sc]
    for i, s in enumerate(strs):
        if s is not None:
            strings[i] = s.encode('utf-8')
    block = b''.join(s + b'\0' for s in strings)
    head = bytearray(raw[:len(raw) - sbs])
    struct.pack_into('<I', head, 32, len(block))
    head[40:40 + nl] = b'q%05d' % qid
    return bytes(head) + block


# ---------------------------------------------------------------------------
def check(files):
    # 回读自检：解密后编号、目标、两只怪和 sobj 号都对；用到的出生点文件都在
    for qid, a, b in QUESTS:
        d = mib_dec(files[r'quest\questData_%05d.mib' % qid])
        ems = [struct.unpack_from('<i', d, SLOT0 + SLOT * i)[0] for i in range(7)]
        nums = [struct.unpack_from('<I', d, SLOT0 + SLOT * i + 4)[0] for i in range(2)]
        tg = [struct.unpack_from('<BBHHH', d, 0x57 + 8 * i) for i in range(2)]
        assert struct.unpack_from('<I', d, 0x0A)[0] == qid and ems == [a[0], b[0]] + [-1] * 5, (qid, ems)
        assert nums == [a[1], b[1]] and [t[3] for t in tg] == [a[0], b[0]] and d[0x67] == 2, (qid, nums, tg)
        for em, n in (a, b):
            assert SPAWNS[(em, n)] is None or 'quest\\enemy\\boss\\' + sobj_name(em, n) in files
    for qid, _, mons in ALL_QUESTS:
        d = mib_dec(files[r'quest\questData_%05d.mib' % qid])
        ems = [struct.unpack_from('<i', d, SLOT0 + SLOT * i)[0] for i in range(7)]
        nums = [struct.unpack_from('<I', d, SLOT0 + SLOT * i + 4)[0] for i in range(len(mons))]
        assert struct.unpack_from('<I', d, 0x0A)[0] == qid and ems == [em for em, _ in mons] + [-1] * (7 - len(mons)), (qid, ems)
        assert nums == [n for _, n in mons] and d[0x57:0x68] == struct.pack('<BBHHH', 1, 4, 0, 0, len(mons)) + bytes(8) + b'\x01'
        assert d[QTYPE] == QTYPE_SEQ and d[SPAWN_RULE:SPAWN_RULE + 20] == bytes(20), (qid, d[QTYPE])
        for em, n in mons:
            assert SPAWNS[(em, n)] is None or 'quest\\enemy\\boss\\' + sobj_name(em, n) in files
    for (em, n), pos in SPAWNS.items():
        if pos is None:
            continue
        s = files['quest\\enemy\\boss\\' + sobj_name(em, n)]
        j = s.find(SPAWN_HASH)
        assert s.count(SPAWN_HASH) == 1 and struct.unpack_from('<3f', s, j + 4) == struct.unpack('<3f', struct.pack('<3f', *pos))
        assert struct.unpack_from('<I', s, 0xC6 if em in (ALATREON, FATALIS) else 0xBA)[0] == em
        assert struct.unpack_from('<f', s, 0x3A)[0] == struct.unpack('<f', struct.pack('<f', yaw_of((em, n))))[0]
    # 文字回读：每种语言的委托人都对，单独写了简介的任务简介对，每行不超过原版的长度
    for qid in [q for q, _, _ in QUESTS] + [q for q, _, _ in ALL_QUESTS]:
        for lang in LANGS:
            raw = files[r'common\text\quest\q%05d_%s.gmd' % (qid, lang)]
            ss = raw[len(raw) - struct.unpack_from('<I', raw, 32)[0]:].split(b'\0')
            assert ss[3].decode('utf-8') == CLIENT, (qid, lang)
            desc = ss[4].decode('utf-8')
            if qid in DESC:
                assert desc == DESC[qid][{'chS': 0, 'chT': 1}.get(lang, 2)], (qid, lang)
            lines = desc.split('\r\n')
            assert len(lines) <= 3 and all(len(l) <= (28 if lang in ('chS', 'chT') else 59) for l in lines), (qid, lang, lines)
    # 90417 早就发出去了：mib 和 sobj 和旧包里的一个字节都不能差；
    # gmd 不比，12-08 委托人从「咒灵操术」改成了 goldenplums
    old = os.path.join(ROOT, 'out', '黑龙与激昂金狮子 任务.zip')
    if os.path.isfile(old):
        with zipfile.ZipFile(old) as z:
            for n in z.namelist():
                rel = n[len('nativePC/'):].replace('/', '\\')
                if not rel.endswith('.gmd'):
                    assert files[rel] == z.read(n), '90417 变了：' + rel
        return True
    return False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--install', action='store_true', help='装进游戏的 nativePC')
    a = ap.parse_args()

    files = {}
    for qid, m1, m2 in QUESTS:
        files[r'quest\questData_%05d.mib' % qid] = make_mib(qid, m1, m2)
    for qid, _, mons in ALL_QUESTS:
        files[r'quest\questData_%05d.mib' % qid] = make_mib_all(qid, mons)
    for (em, n), pos in SPAWNS.items():
        if pos is not None:
            files['quest\\enemy\\boss\\' + sobj_name(em, n)] = make_sobj(em, n)
    for qid, m1, m2 in QUESTS:
        for lang in LANGS:
            files[r'common\text\quest\q%05d_%s.gmd' % (qid, lang)] = make_gmd(qid, lang, texts(m1[0], m2[0], lang))
    for qid, names, mons in ALL_QUESTS:
        for lang in LANGS:
            files[r'common\text\quest\q%05d_%s.gmd' % (qid, lang)] = make_gmd(qid, lang, texts_all(qid, names, mons, lang))
    same = check(files)

    out = os.path.join(ROOT, 'out', 'quest', 'nativePC')
    if os.path.isdir(out):
        shutil.rmtree(out)
    for rel, data in files.items():
        for base in [out] + ([GAME_NATIVE] if a.install else []):
            p = os.path.join(base, rel)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            open(p, 'wb').write(data)
        if not rel.endswith('.gmd'):
            print('%-48s %6d' % (rel, len(data)))
    print('（另有 gmd %d 个）' % sum(rel.endswith('.gmd') for rel in files))
    # 发给朋友用的包：根目录 nativePC\，解压到游戏根目录即可（也需要 QuestLoader）
    zp = os.path.join(ROOT, 'out', '咒灵操术 自制任务.zip')
    with zipfile.ZipFile(zp, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for rel, data in files.items():
            z.writestr('nativePC/' + rel.replace('\\', '/'), data)
    with zipfile.ZipFile(zp) as z:
        assert z.testzip() is None and len(z.namelist()) == len(files)

    def where(em, n):
        return '%s %s（%s）' % (MON[em]['names'][0], sobj_name(em, n),
                               '原版' if SPAWNS[(em, n)] is None else ','.join('%g' % v for v in SPAWNS[(em, n)])
                               + ('，朝 %g°' % yaw_of((em, n)) if (em, n) in FACE_CENTER else ''))
    for qid, m1, m2 in QUESTS:
        print('任务 %d %s：%s；%s' % (qid, quest_name(m1[0], m2[0]), where(*m1), where(*m2)))
    for qid, names, mons in ALL_QUESTS:
        print('任务 %d %s：%s' % (qid, names[0], '；'.join(where(*m) for m in mons)))
    print('90417 的 mib / sobj 和旧包一致（gmd 换了委托人）' if same else '（没找到旧包，没比对 90417）')
    if a.install:
        print('已装进 ' + GAME_NATIVE)
    print(zp)


if __name__ == '__main__':
    sys.exit(main())
