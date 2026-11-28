#!/usr/bin/env python3
"""`src/libs/os` 的基础测试：目录操作 + 失败返回值约定 + 函数级按需 + 示例。

── 这个库只有三个函数 ──

`listdir` / `makedirs` / `remove`，与 CPython 的 `os` 同名同义。判「路径在
不在」属于 `os.path`（另一个 .pylib），所以这里不测 exists——它不在这个库
的责任范围里，测了就等于假设两个库会一起被链接。

── 为什么错误路径也占这么大篇幅 ──

三个函数都用返回值表示失败（False / None），这类「约定」最容易在改动中
退化：某个函数改成抛异常、或者 remove 改成返回 None，调用方的
`if not os.remove(p):` 会静默失效。而它在功能正常时完全看不出来。

用法：check_os.py <pcc.exe> <build 目录> <lib 目录>
"""

import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # tests/libs/

import libtest


FUNCTIONS = '''import os

print("makedirs " + str(os.makedirs("w")))
print("nested " + str(os.makedirs("w/a/b")))
# 已存在且是目录：仍算成功（对齐 exist_ok=True），重复运行不失败。
print("again " + str(os.makedirs("w")))

with open("w/a/b/x.txt", "w") as handle:
    handle.write("x")
with open("w/a/y.txt", "w") as handle:
    handle.write("y")

names = os.listdir("w/a")
names.sort()
print("list " + str(names))

# 不存在的目录：返回 None，不是抛异常。
print("missing " + str(os.listdir("w/nope") == None))

# 删文件：成功 True，再删一次 False。
print("remove " + str(os.remove("w/a/b/x.txt")))
print("remove_again " + str(os.remove("w/a/b/x.txt")))
# remove 只删文件：传目录要明确拒绝（做错时损失太大）。
print("remove_dir " + str(os.remove("w/a/b")))
'''

FUNCTIONS_EXPECTED = '''makedirs True
nested True
again True
list ['b', 'y.txt']
missing True
remove True
remove_again False
remove_dir False
'''

# listdir 刻意不排序：与 CPython 一致，给的是文件系统原始顺序。这条断言
# 不是「顺序是什么」，而是「它真的没排序」——排序之后必须回到构造顺序。
ORDER = '''import os

os.makedirs("o")
for name in ["c.txt", "a.txt", "b.txt"]:
    with open("o/" + name, "w") as handle:
        handle.write("")

entries = os.listdir("o")
print("count " + str(len(entries)))
entries.sort()
print("sorted " + str(entries))
'''


def main(argv):
    parsed = libtest.parse_args(argv, 'check_os.py')
    if parsed is None:
        return 2
    pcc, build_dir, lib_dir = parsed

    scratch = tempfile.mkdtemp(prefix='aipy_os_')
    work = os.path.join(scratch, 'work')
    os.makedirs(work, exist_ok=True)
    try:
        print('── os 功能 ──')
        exe = libtest.check_case(pcc, scratch, '目录与文件操作', 'functions',
                                 FUNCTIONS, FUNCTIONS_EXPECTED,
                                 build_dir, lib_dir, cwd=work)
        if exe:
            # 脚本自己也调了 open()，所以 fs.open 一定在产物里。判据比集合
            # 而不是列表：清单顺序由注册节的排列决定，那不该被当成契约。
            linked = libtest.linked_functions(pcc, exe)
            libtest.check(
                'os 的三个函数都在产物里（脚本自己调了 open，所以带 fs.open）',
                set(linked) == {('os', 'listdir'), ('os', 'makedirs'),
                                ('os', 'remove'), ('fs', 'open')},
                str(linked))

        print()
        print('── listdir 不排序 ──')
        libtest.check_case(pcc, scratch, 'listdir 给原始顺序', 'order', ORDER,
                           'count 3\nsorted [\'a.txt\', \'b.txt\', \'c.txt\']\n',
                           build_dir, lib_dir, cwd=work)

        print()
        print('── 函数级按需：每个函数单独一个探针 ──')
        probes = [
            ('listdir', 'import os\nprint(len(os.listdir(".")) >= 0)\n'),
            ('makedirs', 'import os\nprint(os.makedirs("probe_dir"))\n'),
            ('remove', 'import os\nprint(os.remove("aipy_no_such_file.txt"))\n'),
        ]
        for name, source in probes:
            script = libtest.write_script(scratch, 'only_' + name, source)
            probe = os.path.join(scratch, 'only_%s.exe' % name)
            built = libtest.build_exe(pcc, script, probe, build_dir, lib_dir)
            if built.returncode != 0:
                libtest.check('只调 %s 的探针打包' % name, False,
                              built.stderr.strip() or built.stdout.strip())
            else:
                libtest.check_linked(pcc, '只调 %s' % name, probe,
                                     [('os', name)])

        print()
        print('── 示例 ──')
        libtest.check_examples(
            pcc, 'os', os.path.join(scratch, 'examples'), build_dir, lib_dir,
            {'directories.py': [
                '建根目录: True',
                '建子目录: True',
                '重复建同一目录: True',
                "目录内容: ['a.txt', 'b.txt']",
                '条目数: 2',
                '列不存在的目录: None',
                '删 a.txt: True',
                '再删一次: False',
                '对目录调 remove: False',
            ]})
    finally:
        shutil.rmtree(scratch, ignore_errors=True)

    return libtest.report('os 库测试全部通过。')


if __name__ == '__main__':
    sys.exit(main(sys.argv))
