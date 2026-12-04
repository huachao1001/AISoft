#!/usr/bin/env python3
"""`src/libs/os_filedialog` 的测试：函数级按需 + 示例参数校验。

── 为什么这里没有「真的弹出对话框」的用例 ──

四个函数都要用户点鼠标才算完成。自动化里点不了（也点不动），能被断言的
只剩三件事：

1. **函数级按需**：只调 `reveal` 的产物里不该有那三个对话框的代码。
2. **参数个数不对时返回空值**，而不是崩——本语言没有异常通道，少传参数
   是脚本写错，但库不该因此挂掉。
3. **示例在缺参数时打用法**：这条同时证明产物能跑。

还有一个真实缺陷守着：`os.filedialog` 有一个叫 `open` 的普通函数，而 `fs`
把 `open` 声明成**裸名**。链接器曾经按短名匹配裸名，于是脚本里只要用了
`open(...)`，就会给 `os.filedialog` 也加上 `/INCLUDE:aipy_os_filedialog_bare_open`
——那个符号不存在，报 LNK2001。所以用例里专门打一个「混用裸名与
`os.filedialog.open`」的产物。

用法：check_os_filedialog.py <pcc.exe> <build 目录> <lib 目录>
"""

import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # tests/libs/

import libtest
from libtest import check

# 只调 reveal：产物里不该出现三个对话框的代码。
REVEAL_ONLY = '''import os.filedialog

# 不存在的路径，reveal 一定返回 False——不需要人点鼠标。
print("missing:" + str(os.filedialog.reveal("C:\\\\definitely\\\\not\\\\here.txt")))
# 空串也要安全返回 False，而不是崩。
print("empty:" + str(os.filedialog.reveal("")))
'''

# 参数不够时必须返回空值（None / False），不能崩。
ARITY = '''import os.filedialog

# 每个函数少给一个参数。
print("open:" + str(os.filedialog.open("t", [], "")))
print("save:" + str(os.filedialog.save("t", [], "")))
print("folder:" + str(os.filedialog.folder("t")))
print("reveal:" + str(os.filedialog.reveal()))
'''

# 裸名 `open` 与 `os.filedialog.open` 同时出现：这条守着链接器的裸名匹配。
# 只按短名匹配时，链接器会去找 os_filedialog 的 `_bare_open` 符号并失败。
BARE_CLASH = '''import os.filedialog

# 裸名 open（来自 fs.pylib 的 AIPY_PYLIB_BUILTIN）。
handle = open("aipy_filedialog_clash.txt", "w")
handle.write("x")
handle.close()

# 同名的扩展函数。两者必须能同时存在。
print("reveal:" + str(os.filedialog.reveal("aipy_filedialog_clash.txt")))
'''


def main(argv):
    parsed = libtest.parse_args(argv, 'check_os_filedialog.py')
    if parsed is None:
        return 2
    pcc, build_dir, lib_dir = parsed

    print('── 前置：库真的打包出来了 ──')
    libtest.check_module_available(pcc, 'os.filedialog', lib_dir)

    scratch = tempfile.mkdtemp(prefix='aipy_filedialog_')
    try:
        print()
        print('── 只调 reveal：三个对话框不该被链进来 ──')
        script = libtest.write_script(scratch, 'reveal_only', REVEAL_ONLY)
        exe = os.path.join(scratch, 'reveal_only.exe')
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('只调 reveal 打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            functions = libtest.linked_functions(pcc, exe)
            names = {name for module, name in functions
                     if module == 'os.filedialog'}
            check('只调 reveal 时只链 reveal（%s）' % sorted(names),
                  names == {'reveal'}, str(sorted(names)))
            code, out, err = libtest.run_exe(exe)
            check('只调 reveal 的产物能跑', code == 0, err.strip())
            check('不存在的路径返回 False', 'missing:False' in out, out)
            check('空路径返回 False', 'empty:False' in out, out)

        print()
        print('── 参数不够时返回空值 ──')
        script = libtest.write_script(scratch, 'arity', ARITY)
        exe = os.path.join(scratch, 'arity.exe')
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('参数校验用例打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            code, out, err = libtest.run_exe(exe)
            check('参数不够时产物仍能跑完', code == 0, err.strip())
            check('open 少参数返回 None', 'open:None' in out, out)
            check('save 少参数返回 None', 'save:None' in out, out)
            check('folder 少参数返回 None', 'folder:None' in out, out)
            check('reveal 少参数返回 False', 'reveal:False' in out, out)

        print()
        print('── 裸名 open 与 os.filedialog.open 同名共存 ──')
        #
        # 这一条是本库最容易踩的坑：`fs` 把 `open` 声明成裸名，而本库也有
        # 一个叫 `open` 的函数。链接器按短名匹配裸名时会给本库也加一个
        # `_bare_open` 的 /INCLUDE，然后 LNK2001——错误里只有符号名，完全
        # 看不出根因。
        script = libtest.write_script(scratch, 'bare_clash', BARE_CLASH)
        exe = os.path.join(scratch, 'bare_clash.exe')
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('裸名与扩展同名能打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            functions = libtest.linked_functions(pcc, exe)
            modules = {module for module, _ in functions}
            check('两个模块都被链进来（%s）' % sorted(modules),
                  'fs' in modules and 'os.filedialog' in modules,
                  str(sorted(modules)))
            code, out, err = libtest.run_exe(exe, cwd=scratch)
            check('裸名与扩展同名时产物能跑', code == 0, err.strip())
            check('reveal 仍能调用', 'reveal:' in out, out)

        print()
        print('── 示例 ──')
        libtest.check_examples(
            pcc, 'os.filedialog', os.path.join(scratch, 'examples'),
            build_dir, lib_dir,
            {'filedialog.py': [
                '用法:',
                '  filedialog.exe --open             选一个文件',
                '  filedialog.exe --reveal <路径>    在资源管理器里定位',
            ]})
    finally:
        clash = os.path.join(scratch, 'aipy_filedialog_clash.txt')
        if os.path.isfile(clash):
            os.remove(clash)
        shutil.rmtree(scratch, ignore_errors=True)

    return libtest.report('os.filedialog 库测试全部通过。')


if __name__ == '__main__':
    sys.exit(main(sys.argv))
