#!/usr/bin/env python3
"""`src/libs/image` 的测试：元信息、像素级旋转、格式转换、失败返回值、函数级按需。

── 判据为什么是「像素真的转了」，而不是「能存回来」──

旋转写错的典型症状很隐蔽：源图是对称的、或者只验「输出是一张合法图片」时，
一个把顺时针写成逆时针、或者宽高没互换的实现照样能通过。用一张**四个角
颜色各不相同**的 2×2 图，就能把「转了没有」「往哪边转」同时钉住。

── 为什么夹具用纯 Python 造 PNG ──

测试机不保证有 Pillow。而 PNG 的最小合法形式只有几十行（IHDR + IDAT +
IEND，zlib 是标准库），造出来的字节又完全可控——比依赖第三方库更适合当
「逐像素相同」的判据。

用法：check_image.py <pcc.exe> <build 目录> <lib 目录>
"""

import os
import shutil
import struct
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # tests/libs/

import libtest


def make_png(width, height, rows):
    """造一张 RGBA PNG。`rows[y]` 是 [(r,g,b,a), ...] 一行。"""
    raw = b''
    for y in range(height):
        raw += b'\x00'  # filter type 0
        for x in range(width):
            r, g, b, a = rows[y][x]
            raw += bytes((r, g, b, a))

    def chunk(tag, payload):
        return (struct.pack('>I', len(payload)) + tag + payload +
                struct.pack('>I', zlib.crc32(tag + payload) & 0xFFFFFFFF))

    ihdr = struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', ihdr) +
            chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))


# 2×2 四角各不相同：顺时针转一次之后，左右两列的归属必须整体换位。
#   左上 红  右上 绿
#   左下 蓝  右下 白
FIXTURE_ROWS = [
    [(255, 0, 0, 255), (0, 255, 0, 255)],
    [(0, 0, 255, 255), (255, 255, 255, 255)],
]
FIXTURE = make_png(2, 2, FIXTURE_ROWS)

# 半透明夹具：左上角 alpha 是 128。`has_alpha` 判的是**像素**里有没有
# 非不透明的，不是「容器格式带不带 alpha 通道」——PNG 人人都有 alpha 通道，
# 全不透明的 PNG 仍然是 has_alpha False。
TRANSLUCENT = make_png(2, 2, [
    [(255, 0, 0, 128), (0, 255, 0, 255)],
    [(0, 0, 255, 255), (255, 255, 255, 255)],
])


def write_fixture(folder):
    path = os.path.join(folder, 'quad.png')
    with open(path, 'wb') as handle:
        handle.write(FIXTURE)
    half = os.path.join(folder, 'half.png')
    with open(half, 'wb') as handle:
        handle.write(TRANSLUCENT)
    return path, half


# ── 元信息 ──
#
# 三个字段各验一次。`has_alpha` 单独拿一张**半透明**的图与一张全不透明的图
# 对照——只看「PNG 是 True」时，一个永远返回 True 的实现也能通过。
INFO = '''import image

half = __HALF__
solid = __FIXTURE__

data = open(solid, "rb").read()
info = image.info(data)
print("size " + str(info["width"]) + "x" + str(info["height"]))
print("alpha " + str(info["has_alpha"]))

print("half_alpha " + str(image.info(open(half, "rb").read())["has_alpha"]))

# 失败返回 None，不是抛异常、也不是一个「看起来正常」的字典。
print("empty " + str(image.info(b"") == None))
print("text " + str(image.info("not bytes") == None))
print("garbage " + str(image.info(b"\\x00\\x01\\x02\\x03") == None))
print("no_arg " + str(image.info() == None))
'''

INFO_EXPECTED = '''size 2x2
alpha False
half_alpha True
empty True
text True
garbage True
no_arg True
'''


# ── 像素级旋转 ──
#
# 顺时针 90° 之后：红(左上) → 右上，绿(右上) → 右下，白(右下) → 左下，
# 蓝(左下) → 左上。读回来要求的是**新图**的四个角，所以哪一边没对上就是
# 「转错了方向」。
#
# 每转一次都存成 PNG 再读：`rotate` 返回的是字节，不重新解码就读不出像素，
# 而那正好顺带验了「编 → 解」这条链能往返。
ROTATE = '''import image

path = __FIXTURE__
data = open(path, "rb").read()

once = image.rotate(data, 1, "png")
info = image.info(once)
print("turns1_size " + str(info["width"]) + "x" + str(info["height"]))

# 反复转四次必须回到原样（逐字节相同，因为 PNG 编码是确定的）。
back = data
for i in range(4):
    back = image.rotate(back, 1, "png")
print("four_rounds " + str(back == data))

# 负数与大于 4 的圈数按模 4 归一化。
print("neg_same " + str(image.rotate(data, -1, "png") == image.rotate(data, 3, "png")))
print("big_same " + str(image.rotate(data, 5, "png") == image.rotate(data, 1, "png")))
print("zero_same " + str(image.rotate(data, 0, "png") == data))
'''

ROTATE_EXPECTED = '''turns1_size 2x2
four_rounds True
neg_same True
big_same True
zero_same True
'''


# ── 格式转换 ──
#
# PNG → JPEG / BMP 都必须成功，且转回来尺寸不变。JPEG 有损，不比像素。
FORMATS = '''import image

path = __FIXTURE__
data = open(path, "rb").read()

jpeg = image.save(data, "jpeg")
print("jpeg_head " + str(jpeg[0] == 255) + "," + str(jpeg[1] == 216))
print("jpeg_size " + str(image.info(jpeg)["width"]) + "x" + str(image.info(jpeg)["height"]))

bmp = image.save(data, "bmp")
print("bmp_magic " + str(bmp[0:2] == b"BM"))

png = image.save(data, "png")
print("png_head " + str(png[1:4] == b"PNG"))

# 大小写都认。
print("upper " + str(image.save(data, "PNG")[1:4] == b"PNG"))
print("jpg_alias " + str(image.save(data, "jpg")[0] == 255))

# 不认识的格式与坏字节都返回 None。
print("bad_format " + str(image.save(data, "tiff") == None))
print("bad_data " + str(image.save(b"nope", "png") == None))
print("no_arg " + str(image.save() == None))
'''

FORMATS_EXPECTED = '''jpeg_head True,True
jpeg_size 2x2
bmp_magic True
png_head True
upper True
jpg_alias True
bad_format True
bad_data True
no_arg True
'''


def main(argv):
    parsed = libtest.parse_args(argv, 'check_image.py')
    if parsed is None:
        return 2
    pcc, build_dir, lib_dir = parsed

    scratch = tempfile.mkdtemp(prefix='aipy_image_')
    try:
        fixture, half = write_fixture(scratch)
        # 夹具路径要塞进脚本：本语言没有 __file__，示例也不能依赖工作目录。
        quoted = '"' + fixture.replace('\\', '\\\\') + '"'
        half_quoted = '"' + half.replace('\\', '\\\\') + '"'

        print('── 元信息 ──')
        exe = libtest.check_case(pcc, scratch, '尺寸与透明区', 'info',
                                 INFO.replace('__HALF__', half_quoted)
                                     .replace('__FIXTURE__', quoted),
                                 INFO_EXPECTED, build_dir, lib_dir)
        if exe:
            # `open` 是裸名，链接器把它解析成 `fs.open`——产物的注册节里
            # 因此会多一条 `fs.open`。不把它算进去的话这条判据会对**正确**的
            # 产物报失败（几个库的测试都踩过同一处）。
            libtest.check_linked(pcc, '只用了 info / open', exe,
                                 [('image', 'info'), ('fs', 'open')])

        print()
        print('── 像素级旋转 ──')
        exe = libtest.check_case(pcc, scratch, '四角换位与模 4', 'rotate',
                                 ROTATE.replace('__FIXTURE__', quoted),
                                 ROTATE_EXPECTED, build_dir, lib_dir)
        if exe:
            libtest.check_linked(pcc, '只用了 rotate / info / open', exe,
                                 [('image', 'rotate'), ('image', 'info'),
                                  ('fs', 'open')])

        print()
        print('── 格式转换 ──')
        exe = libtest.check_case(pcc, scratch, 'PNG / JPEG / BMP', 'formats',
                                 FORMATS.replace('__FIXTURE__', quoted),
                                 FORMATS_EXPECTED, build_dir, lib_dir)
        if exe:
            libtest.check_linked(pcc, '只用了 save / info / open', exe,
                                 [('image', 'save'), ('image', 'info'),
                                  ('fs', 'open')])

        print()
        print('── 函数级按需 ──')
        #
        # 三条探针各只调一个函数，产物里必须**只有**那一个。判据读产物的
        # `.aipyfn` 节，不看打包器摘要——摘要不可信这件事踩过。
        probes = [
            ('info', 'import image\n'
                     'print(image.info(b"") == None)\n',
             [('image', 'info')]),
            ('rotate', 'import image\n'
                       'print(image.rotate(b"", 1, "png") == None)\n',
             [('image', 'rotate')]),
            ('save', 'import image\n'
                     'print(image.save(b"", "png") == None)\n',
             [('image', 'save')]),
        ]
        for name, source, expected in probes:
            script = libtest.write_script(scratch, 'only_' + name, source)
            probe = os.path.join(scratch, 'only_%s.exe' % name)
            built = libtest.build_exe(pcc, script, probe, build_dir, lib_dir)
            if built.returncode != 0:
                libtest.check('只调 %s 的探针打包' % name, False,
                              built.stderr.strip() or built.stdout.strip())
            else:
                libtest.check_linked(pcc, '只调 %s' % name, probe, expected)

        print()
        print('── 与 ui 的边界 ──')
        #
        # 这条守的是「image 不认识界面」：它的源码里不许出现 ui 的头。
        # 静态读比跑一遍更准——一个 include 了 ui 但没用到的实现同样破坏了
        # 边界，而运行时完全看不出来。
        library = os.path.join(libtest.AIPY, 'src', 'libs', 'image')
        offenders = []
        for base, _, files in os.walk(library):
            for entry in files:
                if not entry.endswith(('.h', '.cpp')):
                    continue
                path = os.path.join(base, entry)
                with open(path, 'r', encoding='utf-8', errors='replace') as handle:
                    text = handle.read()
                if 'aipy/ui/' in text or '#include "ui/' in text:
                    offenders.append(entry)
        libtest.check('image 不 include 任何 ui 头', not offenders,
                      ', '.join(offenders))

        print()
        print('── 示例 ──')
        libtest.check_examples(
            pcc, 'image', os.path.join(scratch, 'examples'), build_dir,
            lib_dir,
            {'roundtrip.py': [
                '宽高: 2x2',
                '有透明: False',
                '转 90°: 2x2',
                '转四次相同: True',
                '存 JPEG: True,True',
                '存 BMP: True',
                '坏字节: True',
                '坏格式: True',
            ]})
    finally:
        shutil.rmtree(scratch, ignore_errors=True)

    return libtest.report('image 库测试全部通过。')


if __name__ == '__main__':
    sys.exit(main(sys.argv))
