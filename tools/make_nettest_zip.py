# -*- coding: utf-8 -*-
# 打联机测试包：  py -3 tools/make_nettest_zip.py [输出目录]
import os, sys, zipfile

VER = '0.1.0'
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
OUT_DIR = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'out')
ZIP = os.path.join(OUT_DIR, '联机测试 %s.zip' % VER)
DLL = open(os.path.join(ROOT, 'out', 'JureiNetTest.dll'), 'rb').read()


def text_for_windows(path):
    s = open(path, 'r', encoding='utf-8').read().replace('\r\n', '\n').replace('\n', '\r\n')
    return b'\xef\xbb\xbf' + s.encode('utf-8')


if VER.encode() + b'\0' not in DLL:
    sys.exit('DLL 里找不到版本号 %s，是不是没重新编译' % VER)
FILES = [
    ('nativePC/plugins/JureiNetTest.dll', DLL),
    ('nativePC/plugins/JureiNetTest/说明.txt', text_for_windows(os.path.join(ROOT, 'dist', 'nettest', '说明.txt'))),
]
os.makedirs(OUT_DIR, exist_ok=True)
if os.path.exists(ZIP):
    os.remove(ZIP)
with zipfile.ZipFile(ZIP, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for name, data in FILES:
        z.writestr(name, data)
with zipfile.ZipFile(ZIP) as z:
    assert z.testzip() is None
    for n in z.namelist():
        assert z.read(n) == dict(FILES)[n]
        print('  %-48s %9d' % (n, z.getinfo(n).file_size))
print(ZIP)
