# -*- coding: utf-8 -*-
# 生成「黑龙 + 金狮子」自制任务（QuestLoader 加载，出现在自由任务 MR★6 里）。
#   py -3 tools/make_quest.py [--rajang 92|91] [--id 90417] [--pos x,y,z] [--install]
#   输出：out/quest/nativePC/…（散文件）和 out/黑龙与激昂金狮子 任务.zip
#
# 原版文件先用 chunkx.py 解到 gamedata/orig：
#   py -3 tools/chunkx.py get gamedata/orig "questData_(51612|51607|61808)\.mib$" "em013_00_st417_00\.sobj$" \
#       "em023_0[05]_st202_00\.sobj$" "q51612_\w+\.gmd$"
#
# 做法：
#   任务  拿黑龙原版任务 51612（塞尔埃尔伯恩城 st417，MR★6）改：编号、时间 50 分钟、图标、
#         第二个目标「讨伐金狮子」、需完成 2 个目标；第 2 个怪物槽抄原版金狮子任务里的那一格（体力 / 攻击等行号）。
#   出生点 st417 没有金狮子的 sobj：拿金狮子在斗技场的 sobj（同为一只怪的格式）改坐标，
#         末尾的区域点换成黑龙在 st417 的那一组，setter 的唯一编号另取。
#   文本  拿 q51612 各语言的 gmd 换字符串（键名、哈希不变；中文简繁各一份，其余语言用英文）。
#
# .mib：Blowfish-ECB，前后按 4 字节翻转字节序，密钥见 KEY（QuestDataDump / Aradi 任务编辑器同一个）。
import argparse, os, shutil, struct, sys, zipfile, zlib

from Crypto.Cipher import Blowfish

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
ORIG = os.path.join(ROOT, 'gamedata', 'orig')
GAME_NATIVE = r'D:\steam\steamapps\common\Monster Hunter World\nativePC'
KEY = b'TZNgJfzyD2WKiuV4SglmI6oN5jP2hhRJcBwzUooyfIUTM4ptDYGjuRTP'

FATALIS = 101
SLOT = 0x41
SLOT0 = 0xB0


def swap4(b):
    return b''.join(b[i:i + 4][::-1] for i in range(0, len(b), 4))


def mib_dec(b):
    return bytearray(swap4(Blowfish.new(KEY, Blowfish.MODE_ECB).decrypt(swap4(b))))


def mib_enc(b):
    return swap4(Blowfish.new(KEY, Blowfish.MODE_ECB).encrypt(swap4(bytes(b))))


def rd(path):
    return open(os.path.join(ORIG, path), 'rb').read()


# ---------------------------------------------------------------------------
#  任务
# ---------------------------------------------------------------------------
def make_mib(qid, em):
    d = mib_dec(rd(r'quest\questData_51612.mib'))
    assert len(d) == 0x450 and struct.unpack_from('<i', d, SLOT0)[0] == FATALIS
    assert struct.unpack_from('<i', d, SLOT0 + SLOT)[0] == -1, '51612 的第 2 格本该是空的'
    # 金狮子那一格：激昂抄 51607（MR★6 大蚁冢荒地），普通抄 61808（斗技场）
    src = mib_dec(rd(r'quest\questData_51607.mib' if em == 92 else r'quest\questData_61808.mib'))
    slot = bytearray(src[SLOT0:SLOT0 + SLOT])
    assert struct.unpack_from('<i', slot, 0)[0] == em
    struct.pack_into('<I', slot, 4, 0)               # sobj 编号 → em023_xx_st417_00.sobj

    struct.pack_into('<I', d, 0x0A, qid)
    struct.pack_into('<I', d, 0x43, 50)              # 时间（分钟）
    struct.pack_into('<5H', d, 0x48, 126, 121 if em == 92 else 120, 127, 127, 127)
    d[0x5F:0x67] = struct.pack('<BBHHH', 0x21, 0, 0, em, 1)   # 目标 2：讨伐金狮子 ×1
    d[0x67] = 2                                      # 两个目标都要完成
    d[SLOT0 + SLOT:SLOT0 + 2 * SLOT] = slot
    return mib_enc(d)


# ---------------------------------------------------------------------------
#  出生点
# ---------------------------------------------------------------------------
def make_sobj(em, pos, name):
    raj = bytearray(rd(r'quest\enemy\boss\em023_%02d_st202_00.sobj' % (5 if em == 92 else 0)))
    fat = rd(r'quest\enemy\boss\em013_00_st417_00.sobj')
    assert raj[0x18:0x26] == bytes.fromhex('3add3d46') + b'cEmSetter\0'
    assert struct.unpack_from('<I', raj, 0xBA)[0] == em
    assert raj[0x16B:0x16F] == bytes.fromhex('c8b3420e') and struct.unpack_from('<I', raj, 0x167)[0] == 1
    assert struct.unpack_from('<I', raj, 0x22F)[0] == 3 and len(raj) == 0x233 + 3 * 0x30
    assert struct.unpack_from('<I', fat, 0x21F)[0] == 1 and len(fat) == 0x223 + 0x30

    struct.pack_into('<3f', raj, 0x2A, *pos)         # setter 位置
    struct.pack_into('<3f', raj, 0x36, -0.0, 0.0, 0.0)   # 朝向和黑龙一样
    struct.pack_into('<I', raj, 0xCA, zlib.crc32(name.encode()))   # setter 唯一编号，别和黑龙的撞
    struct.pack_into('<3f', raj, 0x16F, *pos)        # 出生点（半径 100 不变）
    # 区域点：换成黑龙在 st417 的那一组
    return bytes(raj[:0x22F]) + struct.pack('<I', 1) + fat[0x223:0x253]


# ---------------------------------------------------------------------------
#  文本
# ---------------------------------------------------------------------------
LANGS = ['ara', 'chS', 'chT', 'eng', 'fre', 'ger', 'ita', 'jpn', 'kor', 'pol', 'ptB', 'rus', 'spa', 'spL']


def texts(em, lang):
    if lang == 'chS':
        r = '激昂金狮子' if em == 92 else '金狮子'
        return ['黑龙与' + r, '讨伐黑龙与' + r, None, '咒灵操术', '黑龙与%s同时出现。' % r]
    if lang == 'chT':
        r = '激昂金獅子' if em == 92 else '金獅子'
        return ['黑龍與' + r, '討伐黑龍與' + r, None, '咒靈操術', '黑龍與%s同時出現。' % r]
    r = 'Furious Rajang' if em == 92 else 'Rajang'
    return ['Fatalis & ' + r, 'Slay Fatalis and ' + r, None, 'Jurei Sojutsu', 'Fatalis and %s appear together.' % r]


def make_gmd(qid, em, lang):
    b = rd(r'common\text\quest\q51612_%s.gmd' % lang)
    assert b[:4] == b'GMD\0'
    kc, sc, kbs, sbs, nl = struct.unpack_from('<5I', b, 20)
    assert b[40:40 + nl] == b'q51612'
    strings = b[len(b) - sbs:].split(b'\0')[:sc]
    for i, s in enumerate(texts(em, lang)):
        if s is not None:
            strings[i] = s.encode('utf-8')
    block = b''.join(s + b'\0' for s in strings)
    head = bytearray(b[:len(b) - sbs])
    struct.pack_into('<I', head, 32, len(block))
    head[40:40 + nl] = b'q%05d' % qid
    return bytes(head) + block


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--rajang', type=int, default=92, choices=[91, 92])
    ap.add_argument('--id', type=int, default=90417)
    ap.add_argument('--pos', default='1263,20,5713', help='金狮子出生点 x,y,z（黑龙在 1345,8,3945）')
    ap.add_argument('--install', action='store_true', help='装进游戏的 nativePC')
    a = ap.parse_args()
    assert 90000 <= a.id <= 99999
    pos = tuple(float(v) for v in a.pos.split(','))
    em = a.rajang
    sobj_name = 'em023_%02d_st417_00.sobj' % (5 if em == 92 else 0)

    files = {
        r'quest\questData_%05d.mib' % a.id: make_mib(a.id, em),
        'quest\\enemy\\boss\\' + sobj_name: make_sobj(em, pos, sobj_name),
    }
    for lang in LANGS:
        files[r'common\text\quest\q%05d_%s.gmd' % (a.id, lang)] = make_gmd(a.id, em, lang)

    # 回读自检：解密后编号、目标、两只怪都对
    d = mib_dec(files[r'quest\questData_%05d.mib' % a.id])
    ems = [struct.unpack_from('<i', d, SLOT0 + SLOT * i)[0] for i in range(7)]
    assert struct.unpack_from('<I', d, 0x0A)[0] == a.id and ems[:3] == [FATALIS, em, -1], ems

    out = os.path.join(ROOT, 'out', 'quest', 'nativePC')
    if os.path.isdir(out):
        shutil.rmtree(out)
    for rel, data in files.items():
        for base in [out] + ([GAME_NATIVE] if a.install else []):
            p = os.path.join(base, rel)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            open(p, 'wb').write(data)
        print('%-48s %6d' % (rel, len(data)))
    # 发给朋友用的包：根目录 nativePC\，解压到游戏根目录即可（也需要 QuestLoader）
    name = '黑龙与%s 任务.zip' % ('激昂金狮子' if em == 92 else '金狮子')
    zp = os.path.join(ROOT, 'out', name)
    with zipfile.ZipFile(zp, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for rel, data in files.items():
            z.writestr('nativePC/' + rel.replace('\\', '/'), data)
    with zipfile.ZipFile(zp) as z:
        assert z.testzip() is None and len(z.namelist()) == len(files)
    print('任务 %d：黑龙 + %s，出生点 %s%s' % (a.id, '激昂金狮子' if em == 92 else '金狮子', pos,
                                       '，已装进游戏' if a.install else ''))
    print(zp)


if __name__ == '__main__':
    sys.exit(main())
