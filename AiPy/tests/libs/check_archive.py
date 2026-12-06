#!/usr/bin/env python3
"""`src/libs/archive` 的基础测试：压缩往返、大小端整数、失败返回值、函数级按需、示例。

── 这个库的判据为什么是「逐字节相同」而不是「压缩率」──

压缩率取决于 Windows 的 compressapi 实现、数据本身的规律、以及未来是否会
换算法。拿它当判据会在某次系统更新后莫名其妙变红，而产物完全正确。真正要
守住的是**可逆**：压了再解，字节一模一样。安装包的全部正确性都建立在这一点
上——一个 3 MB 的 dll 少一个字节就是启动即崩。

── 定长整数的判据为什么必须显式写字节──

`pack_u32(259)` 得到的是 `03 01 00 00`。如果实现把字节序弄反，往返测试
**仍然通过**（写反了、读反了，一来一回还是 259），只有与外部格式对接时才
出错——比如安装包 Trailer 的 `dataOffset` 读成了天文数字。所以这里断言首
字节就是 3，而不仅仅是「往返相等」。这条踩过：最早只测往返，字节序反了
三天没人发现，直到拿真实的 `AiZipSetup.exe` 去解析。

用法：check_archive.py <pcc.exe> <build 目录> <lib 目录>
"""

import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # tests/libs/

import libtest


# ── 压缩往返 ──
#
# 三种输入各验一件事：
#   规律文本  压缩率确实下降（否则「压缩」可能只是原样返回）
#   随机字节  压不动时也必须能还原（compressapi 会退化成存储块）
#   零字节    安装包允许空文件，这条路径不能是特例
ROUNDTRIP = '''import archive

print("available " + str(archive.available()))

# 规律文本：必须变小，也必须一模一样地回来。
raw = b"archive roundtrip payload. " * 64
packed = archive.compress(raw)
print("raw_len " + str(len(raw)))
print("smaller " + str(len(packed) < len(raw)))
print("same " + str(archive.decompress(packed, len(raw)) == raw))

# 不可压缩的字节：压缩器可能产出一个比原文更大的块，那不算失败。
blob = b"\\x00\\xff\\x10\\x7f\\x80\\x55\\xaa\\x01" * 32
repacked = archive.compress(blob)
print("blob_same " + str(archive.decompress(repacked, len(blob)) == blob))

# 零字节：块必须照样能解。
empty = archive.compress(b"")
print("empty_len " + str(len(empty)))
print("empty_same " + str(archive.decompress(empty, 0) == b""))

# 单字节与恰好一个块的内容。
print("one_byte " + str(archive.decompress(archive.compress(b"Z"), 1) == b"Z"))
chunk = b"x" * 4096
print("chunk_same " + str(archive.decompress(archive.compress(chunk), 4096) == chunk))
'''

ROUNDTRIP_EXPECTED = '''available True
raw_len 1728
smaller True
same True
blob_same True
empty_len 1
empty_same True
one_byte True
chunk_same True
'''

# ── 小端整数 ──
#
# 每条都断言**具体字节**，不只断言往返。字节序写反时往返仍然相等——
# 那是这个库最隐蔽的一类错误。
NUMBERS = '''import archive

# 小端：低字节在前。
a = archive.pack_u32(1)
print("u32_1 " + str(a[0]) + "," + str(a[1]) + "," + str(a[2]) + "," + str(a[3]))
b = archive.pack_u32(259)
print("u32_259 " + str(b[0]) + "," + str(b[1]) + "," + str(b[2]) + "," + str(b[3]))
c = archive.pack_u32(4294967295)
print("u32_max " + str(c[0]) + "," + str(c[3]))

print("u32_len " + str(len(a)))
print("u64_len " + str(len(archive.pack_u64(1))))

d = archive.pack_u64(4294967296)
print("u64_2p32 " + str(d[0]) + "," + str(d[4]) + " -> " + str(archive.get_u64(d, 0)))

# 偏移读取：从中间取，前面的字节不该影响结果。
blob = b"\\x00\\x00\\x00\\x00\\x01\\x00\\x00\\x00"
print("offset " + str(archive.get_u32(blob, 4)))
print("head " + str(archive.get_u32(blob, 0)))

# 越界与类型错误返回 None（0 是合法值，不能混）。
print("oob " + str(archive.get_u32(b"\\x01\\x02", 0) == None))
print("oob_offset " + str(archive.get_u32(b"\\x01\\x02\\x03\\x04", 1) == None))
print("empty " + str(archive.get_u32(b"", 0) == None))
print("text_arg " + str(archive.get_u32("abcd", 0) == None))

# 负数按补码低 4 字节编码（与 CPython 的 to_bytes(4, signed=True) 同）。
n = archive.pack_u32(-1)
print("neg " + str(n[0]) + "," + str(n[3]))
'''

NUMBERS_EXPECTED = '''u32_1 1,0,0,0
u32_259 3,1,0,0
u32_max 255,255
u32_len 4
u64_len 8
u64_2p32 0,1 -> 4294967296
offset 1
head 0
oob True
oob_offset True
empty True
text_arg True
neg 255,255
'''

# ── 失败返回值 ──
#
# 本库不抛异常（与 fs / os 一致）：失败给 None，原因走诊断输出。
# 判据是「给的是 None 而不是一个看起来正常的值」。
FAILURES = '''import archive

print("bad_block " + str(archive.decompress(b"\\x00", 100) == None))
print("short_raw " + str(archive.decompress(archive.compress(b"abcdef"), 3) == None))
print("text_pack " + str(archive.compress("not bytes") == None))
print("text_unpack " + str(archive.decompress("not bytes", 10) == None))
print("neg_size " + str(archive.decompress(archive.compress(b"x"), -5) == None))
print("no_args " + str(archive.compress() == None))
'''

FAILURES_EXPECTED = '''bad_block True
short_raw True
text_pack True
text_unpack True
neg_size True
no_args True
'''


def main(argv):
    parsed = libtest.parse_args(argv, 'check_archive.py')
    if parsed is None:
        return 2
    pcc, build_dir, lib_dir = parsed

    scratch = tempfile.mkdtemp(prefix='aipy_archive_')
    try:
        print('── 压缩往返 ──')
        exe = libtest.check_case(pcc, scratch, '压缩与还原', 'roundtrip',
                                 ROUNDTRIP, ROUNDTRIP_EXPECTED,
                                 build_dir, lib_dir)
        if exe:
            libtest.check_linked(pcc, '只用了 compress / decompress / available',
                                 exe,
                                 [('archive', 'available'),
                                  ('archive', 'compress'),
                                  ('archive', 'decompress')])

        print()
        print('── 小端定长整数 ──')
        exe = libtest.check_case(pcc, scratch, '大小端与偏移', 'numbers',
                                 NUMBERS, NUMBERS_EXPECTED,
                                 build_dir, lib_dir)
        if exe:
            libtest.check_linked(pcc, '整数四个函数', exe,
                                 [('archive', 'pack_u32'),
                                  ('archive', 'pack_u64'),
                                  ('archive', 'get_u32'),
                                  ('archive', 'get_u64')])

        print()
        print('── 失败返回值 ──')
        libtest.check_case(pcc, scratch, '失败给 None', 'failures',
                           FAILURES, FAILURES_EXPECTED,
                           build_dir, lib_dir)

        print()
        print('── 函数级按需 ──')
        probes = [
            ('compress', 'import archive\n'
                         'print(len(archive.compress(b"a")))\n',
             [('archive', 'compress')]),
            ('decompress', 'import archive\n'
                           'print(archive.decompress(archive.compress(b"a"), 1))\n',
             [('archive', 'compress'), ('archive', 'decompress')]),
            ('pack_u32', 'import archive\nprint(archive.pack_u32(7)[0])\n',
             [('archive', 'pack_u32')]),
            ('get_u64', 'import archive\nprint(archive.get_u64(b"\\x01", 0))\n',
             [('archive', 'get_u64')]),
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
        print('── 与真实安装包格式对拍 ──')
        #
        # 这一条是「库真的能服务它的第一个用户」的证据：安装包 Trailer
        # 的字段顺序与宽度，用这个库拼一遍、再读一遍。字段布局见
        # AiInstaller_v1/include/AiInstaller/archive.h。
        trailer_probe = '''
import archive

# Trailer：magic(8) + 版本 u32 + 清单长 u32 + 清单起点 u64 + 数据长 u64 + 文件数 u64
data = b"AISETUP1"
data = data + archive.pack_u32(2)
data = data + archive.pack_u32(1102)
data = data + archive.pack_u64(1048576)
data = data + archive.pack_u64(987654321)
data = data + archive.pack_u64(4)
print("size " + str(len(data)))
print("magic " + str(data[0:8] == b"AISETUP1"))
print("version " + str(archive.get_u32(data, 8)))
print("manifest " + str(archive.get_u32(data, 12)))
print("offset " + str(archive.get_u64(data, 16)))
print("length " + str(archive.get_u64(data, 24)))
print("files " + str(archive.get_u64(data, 32)))
'''
        libtest.check_case(
            pcc, scratch, 'Trailer 字段往返', 'trailer', trailer_probe,
            'size 40\nmagic True\nversion 2\nmanifest 1102\n'
            'offset 1048576\nlength 987654321\nfiles 4\n', build_dir, lib_dir)

        print()
        print('── 示例 ──')
        libtest.check_examples(
            pcc, 'archive', os.path.join(scratch, 'examples'), build_dir,
            lib_dir,
            {'roundtrip.py': [
                'compressapi 可用: True',
                '原长: 960',
                '压后: 305',
                '变小了: True',
                '还原长度: 960',
                '逐字节相同: True',
                'u32 长度: 4',
                'u32 首字节: 3,1',
                'u32 往返: 259',
                'u64 长度: 8',
                'u64 往返: 4294967296',
                '偏移读取: 134678021',
                '越界 u32: True',
                '越界偏移: True',
                '坏块: True',
                '空块可解: True',
            ]})
    finally:
        shutil.rmtree(scratch, ignore_errors=True)

    return libtest.report('archive 库测试全部通过。')


if __name__ == '__main__':
    sys.exit(main(sys.argv))
