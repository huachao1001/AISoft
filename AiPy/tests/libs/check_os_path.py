#!/usr/bin/env python3
"""`src/libs/os.path` 的基础测试：四个查询函数 + 失败约定 + 函数级按需 + 示例。

── 这个库为什么值得单独一个测试 ──

它只有四个函数，但两个判据都是「静默出错」型：

1. `getsize` 失败返回 **-1 而不是 0**。改成 0 之后，空文件与读不到就分不
   开了——功能测试照样绿（空文件也是 0），只有专门断言 -1 才看得出来。
2. 只调 `os.path.exists` 的产物里不该有 `os.listdir` 的目录遍历代码。这条
   是「os 与 os.path 分开打包」的全部理由，源码层面看不出来。

── 「一个函数一个 .cpp」是判据，不是优化建议 ──

曾经 `isfile` / `isdir` 共用一个 `.obj`，理由写的是「两个函数加起来不到 200
字节」。那条理由是错的：按需链接的抽取粒度是 `.obj`，只调 `isdir` 会把
`isfile` 一起拉进产物——而这条测试当时还把「两个都链进来」写成了期望值，
等于把退化固化下来。

共用逻辑现在抽到 `stat_helper.h`，两个函数各自一个 `fn_*.cpp`。一旦允许
「小函数可以合并」，判断标准就变主观，而退化不报错——只有读注册节才看得
出来。

用法：check_os_path.py <pcc.exe> <build 目录> <lib 目录>
"""

import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # tests/libs/

import libtest


FUNCTIONS = '''import os
import os.path

os.makedirs("p")
with open("p/a.txt", "w") as handle:
    handle.write("hello")

print("exists_file " + str(os.path.exists("p/a.txt")))
print("exists_dir " + str(os.path.exists("p")))
print("isfile_true " + str(os.path.isfile("p/a.txt")))
print("isfile_false " + str(os.path.isfile("p")))
print("isdir_true " + str(os.path.isdir("p")))
print("isdir_false " + str(os.path.isdir("p/a.txt")))

# getsize 是**字节数**。ASCII 的 "hello" 是 5 个字节。
print("size " + str(os.path.getsize("p/a.txt")))

# 不存在的东西：判断一律 False，大小是 -1（不是 0——0 是合法的空文件）。
print("missing_exists " + str(os.path.exists("p/nope")))
print("missing_isfile " + str(os.path.isfile("p/nope")))
print("missing_isdir " + str(os.path.isdir("p/nope")))
print("missing_size " + str(os.path.getsize("p/nope")))

# expanduser 只展开开头的 `~`。`~foo` 是别人的主目录，Windows 上没有这个
# 概念，必须原样返回而不是拼到当前用户下面。
home = os.path.expanduser("~")
print("home_absolute " + str(os.path.isdir(home)))
print("home_child " + str(os.path.expanduser("~/x") == home + "/x"))
print("tilde_other " + str(os.path.expanduser("~someuser/x") == "~someuser/x"))
print("no_tilde " + str(os.path.expanduser("plain/path") == "plain/path"))
'''

FUNCTIONS_EXPECTED = '''exists_file True
exists_dir True
isfile_true True
isfile_false False
isdir_true True
isdir_false False
size 5
missing_exists False
missing_isfile False
missing_isdir False
missing_size -1
home_absolute True
home_child True
tilde_other True
no_tilde True
'''

# 空文件大小是 0，与「读不到」的 -1 必须能分开。这是 getsize 的核心约定。
EMPTY_VS_MISSING = '''import os.path

with open("empty.txt", "w") as handle:
    handle.write("")

print("empty " + str(os.path.getsize("empty.txt")))
print("missing " + str(os.path.getsize("no_such.txt")))
print("different " + str(os.path.getsize("empty.txt") != os.path.getsize("no_such.txt")))
'''

# 路径操作全部是纯字符串，期望值能写死——这也是唯一能验边界的办法。
#
# 边界用例挑的都是「界面上一眼看见、但手写容易错」的：
#   dirname("C:\\")  → "C:\\"（根往上还是根，否则面包屑会显示空）
#   dirname("a.txt") → ""（纯相对名没有父目录，返回 "." 会让判据含糊）
#   basename("C:\\a\\b\\") → "b"（尾部分隔符不该让名字变成空）
#   join("C:\\a", "D:\\b") → "D:\\b"（绝对路径覆盖前面所有段）
#   join("C:/a/", "b") → "C:/a/b"（分隔符跟第一段的风格）
#   join(root, "docs", "guide.md") → 三段都参与（早先多传的实参被静默丢掉，
#                                     症状是 open 报「没有访问权限」——那其实是
#                                     一个目录）
PATH_OPS = '''import os.path

print("j_plain " + os.path.join("C:\\\\a", "b"))
print("j_nested " + os.path.join("C:\\\\a", "b\\\\c"))
print("j_forward " + os.path.join("C:/a/", "b"))
print("j_absolute " + os.path.join("C:\\\\a", "D:\\\\b"))
print("j_empty_second " + os.path.join("a", ""))
print("j_empty_first " + os.path.join("", "b"))
print("j_three " + os.path.join("C:\\\\a", "b", "c.txt"))
print("j_four " + os.path.join("C:\\\\a", "b", "c", "d.txt"))
print("j_three_mid_empty " + os.path.join("C:\\\\a", "", "c.txt"))
print("j_three_absolute " + os.path.join("C:\\\\a", "D:\\\\b", "c"))

print("d_file " + os.path.dirname("C:\\\\a\\\\b.txt"))
print("d_trailing " + os.path.dirname("C:\\\\a\\\\b\\\\"))
print("d_root " + os.path.dirname("C:\\\\"))
print("d_relative " + os.path.dirname("a.txt"))
print("d_drive " + os.path.dirname("C:\\\\a"))

print("b_file " + os.path.basename("C:\\\\a\\\\b.txt"))
print("b_trailing " + os.path.basename("C:\\\\a\\\\b\\\\"))
print("b_relative " + os.path.basename("a.txt"))
print("b_forward " + os.path.basename("C:/a/b.txt"))

parts = os.path.splitdrive("C:\\\\a\\\\b.txt")
print("s_drive " + parts[0] + "|" + parts[1])
parts = os.path.splitdrive("C:\\\\")
print("s_root " + parts[0] + "|" + parts[1])
parts = os.path.splitdrive("a\\\\b.txt")
print("s_none " + parts[0] + "|" + parts[1])

# getcwd 只验「拿得到一个非空绝对路径」，具体值取决于测试进程在哪跑。
cwd = os.path.getcwd()
print("cwd_nonempty " + str(len(cwd) > 0))
parts = os.path.splitdrive(cwd)
print("cwd_has_drive " + str(len(parts[0]) > 0))

# 往返：dirname + basename 能还原原串（去掉尾部分隔符）。
sample = "C:\\\\Users\\\\me\\\\docs"
print("round_trip " + str(os.path.join(os.path.dirname(sample),
                                      os.path.basename(sample)) == sample))

# ── abspath ──
#
# 判据全是「相对路径真的变成了绝对路径」，而不是某个写死的值——那取决于
# 测试进程在哪跑。
cwd = os.path.getcwd()
absolute = os.path.abspath("a.txt")
print("abs_is_absolute " + str(os.path.splitdrive(absolute)[0] != ""))
print("abs_under_cwd " + str(absolute == os.path.join(cwd, "a.txt")))
# 已经是绝对的：原样返回。
print("abs_keeps " + str(os.path.abspath(cwd) == cwd))

# ── 规范化 `.` 与 `..` ──
#
# 这两条是 abspath 与 join 的分界线：join 只拼串，abspath 必须把 `..`
# 真的折掉。CPython 也是这个行为。
parent = os.path.dirname(cwd)
folded = os.path.abspath(os.path.join(cwd, ".."))
print("abs_folds_dotdot " + str(folded == parent))
dotted = os.path.abspath(os.path.join(cwd, ".", "x"))
print("abs_folds_dot " + str(dotted == os.path.join(cwd, "x")))

# 空串返回 cwd：CPython 的 `abspath("")` 就是这样。
print("abs_empty_cwd " + str(os.path.abspath("") == cwd))
'''

PATH_OPS_EXPECTED = '''j_plain C:\\a\\b
j_nested C:\\a\\b\\c
j_forward C:/a/b
j_absolute D:\\b
j_empty_second a
j_empty_first b
j_three C:\\a\\b\\c.txt
j_four C:\\a\\b\\c\\d.txt
j_three_mid_empty C:\\a\\c.txt
j_three_absolute D:\\b\\c
d_file C:\\a
d_trailing C:\\a
d_root C:\\
d_relative 
d_drive C:\\
b_file b.txt
b_trailing b
b_relative a.txt
b_forward b.txt
s_drive C:|\\a\\b.txt
s_root C:|\\
s_none |a\\b.txt
cwd_nonempty True
cwd_has_drive True
round_trip True
abs_is_absolute True
abs_under_cwd True
abs_keeps True
abs_folds_dotdot True
abs_folds_dot True
abs_empty_cwd True
'''


def main(argv):
    parsed = libtest.parse_args(argv, 'check_os_path.py')
    if parsed is None:
        return 2
    pcc, build_dir, lib_dir = parsed

    scratch = tempfile.mkdtemp(prefix='aipy_os_path_')
    work = os.path.join(scratch, 'work')
    os.makedirs(work, exist_ok=True)
    try:
        print('── os.path 功能 ──')
        exe = libtest.check_case(pcc, scratch, '四个查询函数', 'functions',
                                 FUNCTIONS, FUNCTIONS_EXPECTED,
                                 build_dir, lib_dir, cwd=work)
        if exe:
            linked = libtest.linked_functions(pcc, exe)
            # 脚本自己用了 os.makedirs 与 open，所以那两个也在产物里；
            # 判据是「os.path 的四个函数齐全」，不是「产物里只有它们」。
            os_path_names = {name for module, name in linked
                             if module == 'os.path'}
            libtest.check('os.path 五个函数都在产物里（isfile/isdir 共用 .obj）',
                          os_path_names == {'exists', 'isfile', 'isdir',
                                            'getsize', 'expanduser'},
                          str(linked))

        print()
        print('── 空文件 0 字节 vs 读不到 -1 ──')
        libtest.check_case(pcc, scratch, '空文件与缺失能分开', 'empty',
                           EMPTY_VS_MISSING,
                           'empty 0\nmissing -1\ndifferent True\n',
                           build_dir, lib_dir, cwd=work)

        print()
        print('── 函数级按需 ──')
        probes = [
            ('exists', 'import os.path\nprint(os.path.exists("."))\n',
             [('os.path', 'exists')]),
            # getsize 单独一个 .cpp，不该带上 exists。
            ('getsize', 'import os.path\nprint(os.path.getsize(".") >= 0)\n',
             [('os.path', 'getsize')]),
            # isfile 与 isdir 各占一个 .cpp：只调一个，另一个的 obj 不该
            # 被抽出。它们曾经同处 fn_stat.cpp，理由是「加起来不到 200
            # 字节」——而这条测试当时把「两个都链进来」写成了**期望值**，
            # 等于把退化固化下来。共用逻辑现在在 stat_helper.h 里，函数
            # 各自独立，判据回到「恰好。」
            ('isfile', 'import os.path\nprint(os.path.isfile("."))\n',
             [('os.path', 'isfile')]),
            ('isdir', 'import os.path\nprint(os.path.isdir("."))\n',
             [('os.path', 'isdir')]),
            # expanduser 也只是查环境变量，不该带上任何文件操作。
            ('expanduser',
             'import os.path\nprint(len(os.path.expanduser("~")) > 0)\n',
             [('os.path', 'expanduser')]),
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
        print('── 路径操作（纯字符串，不碰磁盘）──')
        libtest.check_case(pcc, scratch, 'join/dirname/basename/splitdrive',
                           'path_ops', PATH_OPS, PATH_OPS_EXPECTED,
                           build_dir, lib_dir, cwd=work)

        print()
        print('── 示例 ──')
        libtest.check_examples(
            pcc, 'os.path', os.path.join(scratch, 'examples'),
            build_dir, lib_dir,
            {'probe.py': [
                'exists 文件: True',
                'exists 目录: True',
                'isfile 文件: True',
                'isdir 文件: False',
                'isdir 目录: True',
                'getsize: 7',
                '非空: True',
                'exists 不存在: False',
                'isfile 不存在: False',
                'getsize 不存在: -1',
                '清理后 exists: False',
                '主目录存在: True',
                '展开子路径: True',
                '别人的 home 原样: ~someone/x',
                '自检通过: 2 / 2',
            ]})
    finally:
        shutil.rmtree(scratch, ignore_errors=True)

    return libtest.report('os.path 库测试全部通过。')


if __name__ == '__main__':
    sys.exit(main(sys.argv))
