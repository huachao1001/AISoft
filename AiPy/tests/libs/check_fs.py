#!/usr/bin/env python3
"""`src/libs/fs` 的基础测试：文件对象、裸名 open、错误返回值约定。

── 这一份与 check_fs_open.py 的分工 ──

两份都在验 fs，但盯的东西不同：

  check_fs.py        「这个库的接口按约定工作」——能不能开、读完位置对不对、
                     失败抛什么异常、函数级按需有没有生效。
  check_fs_open.py   「文件对象的每个细节与 CPython 一致」——逐行 + 逐字节
                     对拍，包括容易记错的 write 返回值、readline 保留行尾、
                     writelines 不加换行、seek 越过末尾补零。

混成一份时失败分不清是哪一类，而它们退化的原因完全不同：前者坏了说明
注册或按需链接有问题，后者坏了说明我们对 CPython 的语义理解有偏差。

── 验什么 ──

1. 功能：写、读、追加、逐行、seek/tell、with 一定关闭。
2. 错误约定：打不开抛 FileNotFoundError（与 CPython 同类型），不是静默返回。
3. 函数级按需：只用 open 的产物里不该有 input 的 obj。
4. 裸名：`open` 与 `fs.open` 是同一件事（注册成裸名而不是模块函数）。

用法：check_fs.py <pcc.exe> <build 目录> <lib 目录>
"""

import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # tests/libs/

import libtest


# 完整往返：写、读、追加、逐行、seek。
ROUNDTRIP = '''with open("data.txt", "w") as f:
    print("write " + str(f.write("one\\ntwo\\n")))

with open("data.txt", "a") as f:
    f.write("three\\n")

with open("data.txt") as f:
    print("read " + str(len(f.read())))

with open("data.txt") as f:
    lines = []
    for line in f:
        lines.append(line.strip())
print("lines " + str(lines))

with open("data.txt") as f:
    print("first " + f.readline().strip())

# seek/tell 用二进制模式：文本模式的 tell 是字符下标（与 CPython 不同，
# 那条差异由 check_fs_open.py 单独钉住）。
#
# 注意这里的字节数不是字符数：文本模式写入时换行会变成 CRLF，所以
# "one\\ntwo\\nthree\\n" 14 个字符在磁盘上是 17 个字节。
with open("data.txt", "rb") as f:
    f.seek(4)
    print("tell " + str(f.tell()))
    print("byte " + str(len(f.read())))
'''

ROUNDTRIP_EXPECTED = '''write 8
read 14
lines ['one', 'two', 'three']
first one
tell 4
byte 13
'''

# 失败路径：打不开必须抛 FileNotFoundError，`except` 得接得住。
MISSING = '''try:
    f = open("no_such_file_here.txt")
    print("opened")
except FileNotFoundError:
    print("FileNotFoundError")
'''

# with 的退出一定关闭：提前 return 也要走到 close；关掉的句柄再用要抛错。
WITH_CLOSE = '''def early():
    with open("w.txt", "w") as f:
        return "returned"


print(early())

f = open("w.txt")
f.close()
print("closed " + str(f.closed()))
try:
    f.read()
    print("read_after_close ok")
except ValueError:
    print("ValueError")
'''

WITH_CLOSE_EXPECTED = 'returned\nclosed True\nValueError\n'


def main(argv):
    parsed = libtest.parse_args(argv, 'check_fs.py')
    if parsed is None:
        return 2
    pcc, build_dir, lib_dir = parsed

    scratch = tempfile.mkdtemp(prefix='aipy_fs_')
    work = os.path.join(scratch, 'work')
    os.makedirs(work, exist_ok=True)
    try:
        print('── fs 功能 ──')
        exe = libtest.check_case(pcc, scratch, '文件往返', 'roundtrip',
                                 ROUNDTRIP, ROUNDTRIP_EXPECTED,
                                 build_dir, lib_dir, cwd=work)
        if exe:
            libtest.check_linked(pcc, '只用 open', exe, [('fs', 'open')])

        print()
        print('── 错误与关闭语义 ──')
        libtest.check_case(pcc, scratch, '打不开抛 FileNotFoundError',
                           'missing', MISSING, 'FileNotFoundError\n',
                           build_dir, lib_dir, cwd=work)
        libtest.check_case(pcc, scratch, 'with 退出必关', 'with_close',
                           WITH_CLOSE, WITH_CLOSE_EXPECTED,
                           build_dir, lib_dir, cwd=work)

        print()
        print('── 函数级按需：input 不该跟着 open 进来 ──')
        source = libtest.write_script(
            scratch, 'only_open', 'f = open("probe.txt", "w")\nf.close()\n')
        probe = os.path.join(scratch, 'only_open.exe')
        built = libtest.build_exe(pcc, source, probe, build_dir, lib_dir)
        if built.returncode != 0:
            libtest.check('只调 open 的探针打包', False,
                          built.stderr.strip() or built.stdout.strip())
        else:
            libtest.check_linked(pcc, '只调 open', probe, [('fs', 'open')])

        source = libtest.write_script(
            scratch, 'only_input', 'print(len(input("? ")) > 0)\n')
        probe = os.path.join(scratch, 'only_input.exe')
        built = libtest.build_exe(pcc, source, probe, build_dir, lib_dir)
        if built.returncode != 0:
            libtest.check('只调 input 的探针打包', False,
                          built.stderr.strip() or built.stdout.strip())
        else:
            libtest.check_linked(pcc, '只调 input', probe, [('fs', 'input')])
        print()
        print('── 示例 ──')
        libtest.check_examples(
            pcc, 'fs', os.path.join(scratch, 'examples'), build_dir, lib_dir,
            {'read_write.py': [
                '写入 alpha 返回字符数: 6',
                '写入 beta  返回字符数: 5',
                '读回 11 个字符',
                "逐行读完: ['alpha', 'beta', 'gamma']",
                'readline: [alpha]',
                '关闭前 closed(): False',
                '关闭后 closed(): True',
                '打开不存在的文件: FileNotFoundError',
                '自检通过: 3 / 3',
            ],
             'input_loop.py': [
                '=== 单位换算 ===',
                '10 米 = 32.81 英尺',
                '10 公斤 = 22.05 磅',
                '（结束）',
            ],
             'seek_tell.py': [
                '起点 tell: 0',
                '前三个: 012',
                '读后 tell: 3',
                '从 7 开始: 789',
                '末尾 tell: 10',
                '回退 4 后: 6789',
                '文本读两个: 你好',
                '文本 tell: 6',
                '跳到 3: 好',
                '自检通过: 1 / 1',
            ]},
            stdin_data='10\n')
    finally:
        shutil.rmtree(scratch, ignore_errors=True)

    return libtest.report('fs 库基础测试全部通过。')


if __name__ == '__main__':
    sys.exit(main(sys.argv))
