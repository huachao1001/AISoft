#!/usr/bin/env python3
"""`src/libs/sys` 的基础测试：命令行参数 + 可执行路径 + 函数级按需 + 示例。

── 这个库验的不是「拿到参数」这么简单 ──

`argv[0]` 必须是**本 exe**，而且 `sys.executable()` 必须与它一致。两处都
容易错：用 `argv[0]` 当「自己在哪」在从快捷方式、从 `cmd /c start`、从另一
个目录调用时都会拿到不同的东西（相对路径、没有扩展名、甚至完全别的路径）。

真正可靠的来源是 `GetModuleFileName`，也就是语言层记录的命令行（见
`vm.h` 的 `setCommandLine`）——库自己不碰平台 API，所以换平台不用改这个库。

── 为什么参数里要有空格与中文 ──

关联文件被双击时，系统把文件路径作为参数传进来，而路径几乎一定带空格
（中文用户名、带空格的目录名）。引号剥除写错时，症状是「参数个数对但内容
是半截」，这条不用带空格的参数永远测不出来。

用法：check_sys.py <pcc.exe> <build 目录> <lib 目录>
"""

import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # tests/libs/

import libtest


PROBE = '''import sys

args = sys.argv()
print("argc " + str(len(args)))
print("is_exe " + str(args[0].endswith(".exe")))
print("same " + str(sys.executable() == args[0]))
print("arg1 [" + (args[1] if len(args) > 1 else "") + "]")
if len(args) > 2:
    print("arg2 [" + args[2] + "]")
'''


def main(argv):
    parsed = libtest.parse_args(argv, 'check_sys.py')
    if parsed is None:
        return 2
    pcc, build_dir, lib_dir = parsed

    scratch = tempfile.mkdtemp(prefix='aipy_sys_')
    try:
        print('── sys.argv / sys.executable ──')
        script = libtest.write_script(scratch, 'probe', PROBE)
        exe = os.path.join(scratch, 'probe.exe')
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            libtest.check('探针打包', False,
                          built.stderr.strip() or built.stdout.strip())
        else:
            libtest.check_linked(pcc, '两个函数都用到了', exe,
                                 [('sys', 'argv'), ('sys', 'executable')])

            # 不带参数：双击时的情形。
            code, out, err = libtest.run_exe(exe)
            expected = 'argc 1\nis_exe True\nsame True\narg1 []\n'
            libtest.check('没有额外参数时 argc 是 1',
                          code == 0 and out == expected,
                          'rc=%d out=%r err=%r' % (code, out, err.strip()))

            # 带空格的路径：引号剥除的判据。
            spaced = 'C:\\some dir\\sample file.txt'
            code, out, err = libtest.run_exe(exe, args=[spaced, '--flag'])
            expected = ('argc 3\nis_exe True\nsame True\n'
                        'arg1 [%s]\narg2 [--flag]\n' % spaced)
            libtest.check('带空格的参数完整传进来',
                          code == 0 and out == expected,
                          'rc=%d out=%r err=%r' % (code, out, err.strip()))

            # 中文参数：UTF-8 必须原样通过。
            chinese = '中文参数.txt'
            code, out, err = libtest.run_exe(exe, args=[chinese])
            libtest.check('中文参数原样通过',
                          code == 0 and ('arg1 [%s]' % chinese) in out,
                          'out=%r' % out)

        print()
        print('── 函数级按需 ──')
        probes = [
            ('argv', 'import sys\nprint(len(sys.argv()))\n',
             [('sys', 'argv')]),
            ('executable', 'import sys\nprint(len(sys.executable()) > 0)\n',
             [('sys', 'executable')]),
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
        print('── 示例 ──')
        libtest.check_examples(
            pcc, 'sys', os.path.join(scratch, 'examples'), build_dir, lib_dir,
            {'args.py': [
                '参数个数: 1',
                'argv[0] 是 exe: True',
                'executable 是绝对路径: True',
                '没有额外参数',
            ]},
            args=[])
    finally:
        shutil.rmtree(scratch, ignore_errors=True)

    return libtest.report('sys 库测试全部通过。')


if __name__ == '__main__':
    sys.exit(main(sys.argv))
