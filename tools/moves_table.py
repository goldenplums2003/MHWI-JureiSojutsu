# -*- coding: utf-8 -*-
# 拓展新怪物用（见 ADD_MONSTER.md）：把 Leviathon 的动作编号表和 mhwi-ai 的中文招式名对起来，输出制表符分隔的
#   编号  内部动作名  中文名  分类  其他怪同名动作的叫法（只在中文名为空时列，起名参考，见 ADD_MONSTER.md 1.4 节）
#
#   py -3 tools/moves_table.py <种类编号> <mhwi-ai 的 key> [输出.tsv]
#   py -3 tools/moves_table.py 94 em057_00 zinogre.tsv     # 雷狼龙
#   py -3 tools/moves_table.py 1 - rathalos.tsv            # mhwi-ai 没有的怪（火龙）：key 写 -
#
# 种类编号是游戏内部的编号（怪物 +0x12280，Leviathon common/monIds.txt 第 4 列），不是模型编号。
# 只从 GitHub 读公开数据，不碰游戏文件；输出文件只在本地用，不入库。
import re, sys, urllib.error, urllib.request

RAW = 'https://raw.githubusercontent.com/'
MHWI = RAW + 'TheLostRiver/mhwi-ai/main/web/data/'


def get(url):
    req = urllib.request.Request(url, headers={'User-Agent': 'generic-client'})
    try:
        return urllib.request.urlopen(req, timeout=30).read().decode('utf-8', 'replace')
    except urllib.error.HTTPError as e:
        if e.code == 404:
            return None
        raise


def anno(key):
    # anno.js 里的 actions：{ 小写动作名: { zh: "...", cat: "..." } }；返回 (有没有这个文件, {动作名: (中文名, 分类)})
    text = get(MHWI + '%s.anno.js' % key)
    names = {}
    for m in re.finditer(r'([a-z0-9_]+)\s*:\s*\{\s*zh:\s*"([^"]*)"(?:\s*,\s*cat:\s*"([a-z_]+)")?', text or ''):
        names[m.group(1)] = (m.group(2), m.group(3) or '')
    return text is not None, names


def main():
    if len(sys.argv) < 3:
        sys.exit('用法：py -3 tools/moves_table.py <种类编号> <mhwi-ai 的 key，没有写 -> [输出.tsv]')
    type_id, key = int(sys.argv[1]), sys.argv[2]
    out = sys.argv[3] if len(sys.argv) > 3 else None

    dump = get(RAW + 'AsteriskAmpersand/Leviathon/master/common/ActionDumps/em%03d.txt' % type_id)
    if dump is None:
        sys.exit('Leviathon 没有 em%03d.txt：先在插件里认出这只怪（KindOf），进游戏开始操控，'
                 '插件会写出 plugins\\JureiSojutsu\\actions_%d.txt（见 ADD_MONSTER.md 1.2 节）' % (type_id, type_id))
    acts = {int(m.group(1)): m.group(2) for m in re.finditer(r'ID:(\d+),Name:(\S+)', dump)}

    zh = {}
    if key != '-':
        found, zh = anno(key)
        if not found:
            print('mhwi-ai 没有 %s.anno.js：中文名一列是空的，起名见 ADD_MONSTER.md 1.4 节' % key, file=sys.stderr)

    # mhwi-ai 已拆解的其他怪里，同一个内部动作名的叫法
    others = {}
    for k in re.findall(r'key:\s*"(em\d+_\d+)"[^}]*?status:\s*"ready"', get(MHWI + 'monsters.js') or ''):
        if k == key:
            continue
        for n, (name, _) in anno(k)[1].items():
            if name:
                others.setdefault(n, []).append('%s（%s）' % (name, k))

    rows = []
    for i in sorted(acts):
        n = acts[i]
        k = n[len('ACTION::'):].lower() if n.startswith('ACTION::') else n.lower()
        name, cat = zh.get(k, ('', ''))
        ref = '' if name else '；'.join(others.get(k, []))
        rows.append('\t'.join((str(i), n, name, cat, ref)))
    text = '\n'.join(rows) + '\n'
    if out:
        with open(out, 'w', encoding='utf-8', newline='\n') as f:
            f.write(text)
    else:
        sys.stdout.buffer.write(text.encode('utf-8'))
    named = sum(1 for r in rows if r.split('\t')[2])
    refs = sum(1 for r in rows if r.split('\t')[4])
    print('动作 %d 个，%d 个有中文名，另有 %d 个可参考其他怪的叫法' % (len(acts), named, refs), file=sys.stderr)


if __name__ == '__main__':
    main()
