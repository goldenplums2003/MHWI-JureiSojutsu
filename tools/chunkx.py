# -*- coding: utf-8 -*-
# 从游戏的 chunk 包里按需解出个别文件（不用把 40 多 GB 全解开）。
#   py -3 tools/chunkx.py list  <输出csv>
#   py -3 tools/chunkx.py get   <输出目录> <正则>...      例：get gamedata "quest\\questData_51612\.mib$"
#
# chunk 格式照 WorldChunkTool（mhvuze，MIT）：头 8 字节 + 每块 8 字节元数据（3 字节长度 + 5 字节偏移），
# 每块解压后 0x40000 字节，再按块号查 keyseq 选 16 字节密钥异或；所有块连起来是一个 PKG。
# 后面的 chunk 文件（G1…G11、G60）覆盖前面的同名文件。
#
# Oodle 解压借游戏 exe 自己静态链接的那份：tools/oodle_run.exe 把游戏的内存镜像映射回 0x140000000
# 直接调 OodleLZ_Decompress（15.23 在 0x142825900）。镜像路径用环境变量 MHW_IMAGE 指定。
import csv, os, re, struct, subprocess, sys, tempfile

GAME = r'D:\steam\steamapps\common\Monster Hunter World'
HERE = os.path.dirname(os.path.abspath(__file__))
RUNNER = os.path.join(HERE, '..', 'out', 'oodle_run.exe')
KEYSEQ = os.path.join(HERE, 'chunkx_keyseq.key')
IMAGE = os.environ.get('MHW_IMAGE', os.path.join(HERE, '..', 'gamedata', 'mhw_1523.img'))
BLOCK = 0x40000

KEYS = [bytes.fromhex(h) for h in '''
ac76cb97ec7500133a81038e7a82c80a 6bb5c956e44d00bc305233cfbfaafa25 8f021dccb0f2787206fbdee2390bbb5c
da5c1e531d8359157875bd63bfaafa25 1f6d31c883dd716d7e8f598ce23f1929 4bb0de04e4e0856980ccb2942f9ce9f9
8bce54dc4c11139a7875bd63bfaafa25 ec13345966ce7312440089a2ceddcee9 e4662c709c753a039a2c0f5ae23f1929
a492fc9033949c15a033ac223735cca7 25099c1f911a26e5ce9172f07a82c80a d1d29d7446d4fdf1a033ac223735cca7
7eb268373b5d361ed6d313e2933c4dcb a1c7d2ea661895ac7875bd63bfaafa25 82a43b2108797c6a440089a2ceddcee9
41d055b3dd6015167e8f598ce23f1929'''.split()]


def xor_key(data, key):
    # 16 字节密钥循环异或：按 8 字节整数做，快得多
    n = len(data)
    pad = (-n) % 16
    buf = data + b'\0' * pad
    k = int.from_bytes(key * ((n + pad) // 16), 'little')
    out = (int.from_bytes(buf, 'little') ^ k).to_bytes(n + pad, 'little')
    return out[:n]


class Chunk:
    def __init__(self, path, keyseq):
        self.path = path
        self.keyseq = keyseq
        self.f = open(path, 'rb')
        magic, count = struct.unpack('<II', self.f.read(8))
        if magic != 0x00504D43:
            raise ValueError('%s 不是 chunk 文件' % path)
        raw = self.f.read(count * 8)
        self.meta = []
        for i in range(count):
            e = raw[i * 8:i * 8 + 8]
            a = bytearray(e[:3])
            a[0] >>= 4
            size = int.from_bytes(bytes(a), 'little')
            size = (size >> 4) + (size & 0xF)
            off = int.from_bytes(e[3:8], 'little')
            self.meta.append((off, size))
        self.cache = {}

    def fetch(self, idx):
        # 批量解压：压缩块交给 oodle_run，一次进程处理完
        need = sorted(set(i for i in idx if i not in self.cache))
        comp = [i for i in need if self.meta[i][1] != 0]
        for i in need:
            if self.meta[i][1] == 0:
                self.f.seek(self.meta[i][0])
                self.cache[i] = xor_key(self.f.read(BLOCK), KEYS[self.keyseq[i + 8]])
        for s in range(0, len(comp), 400):
            part = comp[s:s + 400]
            with tempfile.TemporaryDirectory() as td:
                fin, fout = os.path.join(td, 'in.bin'), os.path.join(td, 'out.bin')
                with open(fin, 'wb') as w:
                    for i in part:
                        off, size = self.meta[i]
                        self.f.seek(off)
                        w.write(struct.pack('<II', size, BLOCK) + self.f.read(size))
                r = subprocess.run([RUNNER, IMAGE, fin, fout], capture_output=True)
                if r.returncode != 0:
                    raise RuntimeError('oodle_run 失败：%r' % r.stdout)
                out = open(fout, 'rb').read()
            pos = 0
            for i in part:
                ret = struct.unpack_from('<i', out, pos)[0]
                d = out[pos + 4:pos + 4 + BLOCK]
                pos += 4 + BLOCK
                if ret <= 0:
                    raise RuntimeError('%s 第 %d 块解压失败（%d）' % (self.path, i, ret))
                self.cache[i] = xor_key(d[:ret], KEYS[self.keyseq[i + 8]])

    def read(self, off, n):
        first, last = off // BLOCK, (off + n - 1) // BLOCK
        self.fetch(range(first, last + 1))
        data = b''.join(self.cache[i] for i in range(first, last + 1))
        return data[off - first * BLOCK:off - first * BLOCK + n]

    def toc(self):
        head = self.read(0, 0x100)
        if head[:4] != b'PKG ':
            raise ValueError('%s 解出来不是 PKG' % self.path)
        parents, children = struct.unpack_from('<II', head, 0x0C)
        self.read(0, 0x100 + parents * 0x54 + children * 0xB8)   # 先把整个目录区一次解完
        pos = 0x100
        out = []
        for _ in range(parents):
            cnt = struct.unpack_from('<i', self.read(pos, 0x54), 0x50)[0]
            pos += 0x54
            body = self.read(pos, cnt * 0xB8)
            for j in range(cnt):
                e = body[j * 0xB8:(j + 1) * 0xB8]
                size, off, typ, unk = struct.unpack_from('<qqii', e, 0xA0)
                name = e[:0x50] if typ == 2 else e[:0xA0]
                name = name.split(b'\0', 1)[0].decode('utf-8', 'replace').lstrip('\\')
                if typ in (0, 2):
                    out.append((name, off, size))
            pos += cnt * 0xB8
        return out


def chunk_files():
    d = os.path.join(GAME, 'chunk')
    names = [n for n in os.listdir(d) if re.fullmatch(r'chunkG\d+\.bin', n)]
    return [os.path.join(d, n) for n in sorted(names, key=lambda n: int(re.findall(r'\d+', n)[0]))]


def index():
    keyseq = open(KEYSEQ, 'rb').read()
    files = {}
    chunks = []
    for p in chunk_files():
        c = Chunk(p, keyseq)
        chunks.append(c)
        for name, off, size in c.toc():
            files[name.lower()] = (name, c, off, size)   # 后面的覆盖前面的
        print('%s：%d 块' % (os.path.basename(p), len(c.meta)), file=sys.stderr)
    return files


def main():
    if len(sys.argv) < 3 or sys.argv[1] not in ('list', 'get'):
        print(__doc__ or '用法见文件开头'); return 2
    files = index()
    if sys.argv[1] == 'list':
        with open(sys.argv[2], 'w', encoding='utf-8', newline='') as w:
            cw = csv.writer(w)
            cw.writerow(['path', 'chunk', 'offset', 'size'])
            for k in sorted(files):
                name, c, off, size = files[k]
                cw.writerow([name, os.path.basename(c.path), off, size])
        print('%d 个文件' % len(files))
        return 0
    outdir = sys.argv[2]
    pats = [re.compile(p, re.I) for p in sys.argv[3:]]
    hits = [v for k, v in sorted(files.items()) if any(p.search(k) for p in pats)]
    for name, c, off, size in hits:
        data = c.read(off, size)
        dst = os.path.join(outdir, name)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        open(dst, 'wb').write(data)
        print('%-70s %8d  %s' % (name, size, os.path.basename(c.path)))
    print('共 %d 个' % len(hits))
    return 0


if __name__ == '__main__':
    sys.exit(main())
