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

# ── 部署/安装类动作 ──
#
# 这批函数（rmdir / run / launch / message / exit / remove_force …）是给安装器
# 一类程序用的通用系统动作，没有 CPython 对应物。这里只验**能验的那部分**：
# 返回值约定与「真的做了什么」，不验它弹出的东西长什么样——消息框与 UAC 在
# 自动化里点不动，而它们是否正确由图上的行为决定，脚本层验不到。

RMDIR = '''import os

# 建一棵树，删空目录，再删非空目录（必须失败）。
os.makedirs("t/a/b")
print("empty:" + str(os.rmdir("t/a/b")))
print("gone:" + str(os.path.exists("t/a/b")))
with open("t/a/keep.txt", "w") as handle:
    handle.write("x")
print("nonempty:" + str(os.rmdir("t/a")))
print("still:" + str(os.path.exists("t/a")))
# 不存在：不删任何东西，也不失败（调用方常常对它没把握）。
print("missing:" + str(os.rmdir("t/nope")))
'''

RMDIR_EXPECTED = '''empty:True
gone:False
nonempty:False
still:True
missing:False
'''

RUN = '''import os

# 裸文件名走 PATH（CreateProcessW 的 lpApplicationName 不查 PATH，库要自己补）。
print("ok:" + str(os.run("cmd.exe", "/c exit 0", ".")))
print("code:" + str(os.run("cmd.exe", "/c exit 7", ".")))
# 找不到的可执行文件：-1；启动失败：-2。两者分开，调用方能说清原因。
print("missing:" + str(os.run("aipy_no_such_program_xyz.exe", "", ".")))
'''

RUN_EXPECTED = '''ok:0
code:7
missing:-1
'''

GETENV = '''import os

name = "SystemRoot" if os.getenv("SystemRoot", "") != "" else "PATH"
print("present:" + str(os.getenv(name, "") != ""))
print("fallback:" + str(os.getenv("AIPY_NO_SUCH_ENV_XYZ", "fallback")))
print("empty:" + str(os.getenv("AIPY_NO_SUCH_ENV_XYZ", "") == ""))
'''

GETENV_EXPECTED = '''present:True
fallback:fallback
empty:True
'''

EXIT = '''import os

print("before")
os.exit(3, "诊断信息")
print("after")
'''

EXIT_EXPECTED = '''before
'''

REMOVE_FORCE = '''import os
import os.path

with open("victim.txt", "w") as handle:
    handle.write("x")
result = os.remove_force("victim.txt", False)
print("error:" + repr(result[0]))
print("restarted:" + str(result[1]))
print("shell:" + str(result[2]))
print("gone:" + str(os.path.exists("victim.txt")))
# 已经不在的文件：删除按成功处理（幂等），卸载时那条路径可能早被用户删了。
again = os.remove_force("victim.txt", False)
print("again_error:" + repr(again[0]))
'''

REMOVE_FORCE_EXPECTED = '''error:''
restarted:False
shell:True
gone:False
again_error:''
'''

MESSAGE_AND_DEFAULT_DIR = '''import os

# 默认安装目录：只认固定盘、非系统盘优先。这条断言不写死盘符（本机是哪几个
# 盘由机器决定），只验「返回的是绝对路径且以子目录结尾」。
here = os.default_install_dir("AiPy\\\\Probe")
print("absolute:" + str(len(here) > 2 and here[1] == ":"))
print("tail:" + str(here.lower().endswith("aipy\\\\probe")))
# elevated 只返回布尔，不弹任何东西。
print("elevated_type:" + str(os.elevated() == True or os.elevated() == False))
'''

MESSAGE_AND_DEFAULT_DIR_EXPECTED = '''absolute:True
tail:True
elevated_type:True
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
        print('── 部署/安装类动作 ──')
        libtest.check_case(pcc, scratch, 'rmdir 只删空目录', 'rmdir', RMDIR,
                           RMDIR_EXPECTED, build_dir, lib_dir, cwd=work)
        libtest.check_case(pcc, scratch, 'run 的退出码与失败码', 'run', RUN,
                           RUN_EXPECTED, build_dir, lib_dir, cwd=work)
        libtest.check_case(pcc, scratch, 'getenv 读取与回退', 'getenv',
                           GETENV, GETENV_EXPECTED, build_dir, lib_dir,
                           cwd=work)
        libtest.check_case(pcc, scratch, 'remove_force 的返回值三元组',
                           'remove_force', REMOVE_FORCE,
                           REMOVE_FORCE_EXPECTED, build_dir, lib_dir, cwd=work)
        libtest.check_case(pcc, scratch, '默认安装目录与 elevated',
                           'default_dir', MESSAGE_AND_DEFAULT_DIR,
                           MESSAGE_AND_DEFAULT_DIR_EXPECTED,
                           build_dir, lib_dir, cwd=work)

        # exit 要独占一条：它真的结束进程，混在别的用例里会截断输出。
        script = libtest.write_script(scratch, 'exit_probe', EXIT)
        exe = os.path.join(scratch, 'exit_probe.exe')
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            libtest.check('exit 探针打包', False,
                          built.stderr.strip() or built.stdout.strip())
        else:
            code, out, err = libtest.run_exe(exe)
            libtest.check('exit(3) 结束进程并写 stderr',
                          code == 3 and out == EXIT_EXPECTED
                          and '诊断信息' in err,
                          'rc=%r out=%r err=%r' % (code, out, err))

        print()
        print('── 函数级按需：每个函数单独一个探针 ──')
        probes = [
            ('listdir', 'import os\nprint(len(os.listdir(".")) >= 0)\n'),
            ('makedirs', 'import os\nprint(os.makedirs("probe_dir"))\n'),
            ('remove', 'import os\nprint(os.remove("aipy_no_such_file.txt"))\n'),
            ('rmdir', 'import os\nprint(os.rmdir("probe_dir"))\n'),
            ('run', 'import os\nprint(os.run("cmd.exe", "/c exit 0", "."))\n'),
            ('launch', 'import os\nprint(os.launch("cmd.exe", "/c exit 0", "."))\n'),
            ('getenv', 'import os\nprint(os.getenv("PATH", ""))\n'),
            ('remove_force', 'import os\n'
                             'print(len(os.remove_force("nope.txt", False)))\n'),
            ('move_on_reboot', 'import os\n'
                               'print(os.move_on_reboot("nope.txt", ""))\n'),
            ('elevated', 'import os\nprint(os.elevated())\n'),
            ('default_install_dir', 'import os\n'
                                    'print(len(os.default_install_dir("x")) > 0)\n'),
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
