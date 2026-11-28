#!/usr/bin/env python3
"""`src/libs/os.fileassoc` 的基础测试：注册往返 + 函数级按需 + 注册表干净 + 示例。

── 这个库没有 CPython 对应物 ──

它是 Windows 外壳能力（扩展名关联），没有标准库可以对拍。所以验的是四件
「退化时不会报错」的事：

1. **函数级按需**：只查不写的产物里不该有 register/unregister/icon 的代码。
2. **失败路径的返回值约定**：全部用返回值表示失败（空串 = 成功，非空 =
   原因），不用异常。改返回值形态时调用方的 `if error != "":` 会静默失效。
3. **注册表只写 HKCU、且能干净撤销**。这是本库唯一的副作用，必须证明
   「写完能删干净」——否则用户卸载程序后系统里会留一辈子垃圾。
4. **非法扩展名在写注册表之前就被拒绝**：`""`、`"a b"`、`"."` 都不该碰注册表。

── 为什么不测「真的双击打开」 ──

那需要模拟资源管理器、等用户点确认（Win8 后的 UserChoice 会弹框），在本机
自动化里既不可靠也不是我们要保证的事。库的职责到「注册表值正确」为止，
而那一层上面直接查注册表就能验。

用法：check_os_fileassoc.py <pcc.exe> <build 目录> <lib 目录>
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

# 测试用的扩展名。刻意选不可能与真实文件类型撞车的名字。
ASSOC_EXT = '.aipyassoctest'
ASSOC_PROGID = 'AiPy.AssocTest.Doc'

# 只查不写：这个产物里不该出现 register/unregister/icon 的代码。
QUERY_ONLY = '''import os.fileassoc

print("query:" + repr(os.fileassoc.query("%s")))
print("owned:" + str(os.fileassoc.owned("%s")))
''' % (ASSOC_EXT, ASSOC_EXT)

# 完整往返：写入 → 查询 → 归属 → 撤销 → 确认清干净。
ROUNDTRIP = '''import os.fileassoc

EXT = "%s"
PROGID = "%s"

error = os.fileassoc.register(EXT, PROGID)
print("register:" + repr(error))
print("query:" + repr(os.fileassoc.query(EXT)))
print("owned:" + str(os.fileassoc.owned(EXT)))

# 图标写空路径 = 退回 exe 自带图标。
print("icon:" + repr(os.fileassoc.icon(EXT, "")))

print("unregister:" + repr(os.fileassoc.unregister(EXT)))
print("query_after:" + repr(os.fileassoc.query(EXT)))
print("owned_after:" + str(os.fileassoc.owned(EXT)))

# 无效扩展名必须在写注册表之前就被拒绝。
print("empty:" + str(os.fileassoc.register("") != ""))
print("spaces:" + str(os.fileassoc.register("a b") != ""))
print("dotonly:" + str(os.fileassoc.register(".") != ""))
''' % (ASSOC_EXT, ASSOC_PROGID)

# 关联文件被双击时，系统把文件路径作为第一个参数传进来。判据在「路径带
# 空格也完整传进来」——引号剥除写错时症状是半截参数。
ARGV = '''import sys

args = sys.argv()
print("argc:" + str(len(args)))
print("arg1:" + (args[1] if len(args) > 1 else ""))
'''


def main(argv):
    parsed = libtest.parse_args(argv, 'check_os_fileassoc.py')
    if parsed is None:
        return 2
    pcc, build_dir, lib_dir = parsed

    print('── 前置：库真的打包出来了 ──')
    libtest.check_module_available(pcc, 'os.fileassoc', lib_dir)

    scratch = tempfile.mkdtemp(prefix='aipy_fileassoc_')
    try:
        print()
        print('── 只查不写 ──')
        script = libtest.write_script(scratch, 'query_only', QUERY_ONLY)
        exe = os.path.join(scratch, 'query_only.exe')
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('只查用例打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            functions = libtest.linked_functions(pcc, exe)
            names = {name for module, name in functions
                     if module == 'os.fileassoc'}
            check('只查时只链 query/owned（%s）' % sorted(names),
                  names == {'query', 'owned'}, str(sorted(names)))

            code, out, err = libtest.run_exe(exe)
            check('只查的产物能跑', code == 0, err.strip())
            check('未注册的扩展名查询为空串', "query:''" in out, out)
            check('未注册的扩展名不算本程序', 'owned:False' in out, out)

        print()
        print('── 注册往返 ──')
        script = libtest.write_script(scratch, 'roundtrip', ROUNDTRIP)
        exe = os.path.join(scratch, 'roundtrip.exe')
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('往返用例打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            code, out, err = libtest.run_exe(exe)
            check('往返产物能跑', code == 0, err.strip())
            check('注册成功（返回空串）', "register:''" in out, out)
            check('查询到刚写的 ProgID', 'query:%r' % ASSOC_PROGID in out, out)
            check('关联被判为本程序', 'owned:True' in out, out)
            check('设置图标成功', "icon:''" in out, out)
            check('撤销成功', "unregister:''" in out, out)
            check('撤销后查询为空', "query_after:''" in out, out)
            check('撤销后不再归属本程序', 'owned_after:False' in out, out)
            check('空扩展名被拒绝', 'empty:True' in out, out)
            check('含空格的扩展名被拒绝', 'spaces:True' in out, out)
            check('只有一个点被拒绝', 'dotonly:True' in out, out)

            # 注册表必须真的干净：脚本自己撤销了，这里再确认一次。
            queried = subprocess.run(
                ['reg', 'query', 'HKCU\\Software\\Classes\\' + ASSOC_EXT],
                capture_output=True, text=True)
            check('注册表里没有残留的扩展名键',
                  queried.returncode != 0, queried.stdout.strip())

        print()
        print('── 关联文件路径经 argv 传进来 ──')
        script = libtest.write_script(scratch, 'argv', ARGV)
        exe = os.path.join(scratch, 'argv.exe')
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('argv 用例打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            sample = 'C:\\some dir\\sample' + ASSOC_EXT
            code, out, err = libtest.run_exe(exe, args=[sample])
            check('argv 产物能跑', code == 0, err.strip())
            check('攒到两个参数（exe + 文件）', 'argc:2' in out, out)
            check('带空格的路径完整传进来', 'arg1:' + sample in out, out)

        print()
        print('── 示例 ──')
        #
        # 示例不带参数时只打印用法，不写注册表——所以可以安全实跑。真正的
        # 注册/撤销路径由上面的往返用例覆盖（示例的 --install/--uninstall
        # 会有副作用，不适合自动化）。
        libtest.check_examples(
            pcc, 'os.fileassoc', os.path.join(scratch, 'examples'),
            build_dir, lib_dir,
            {'fileassoc.py': [
                '用法:',
                '  mydoc.exe --install     写入关联',
                '  mydoc.exe --uninstall   撤销关联',
                '  mydoc.exe --status      查看关联状态',
            ]})
    finally:
        shutil.rmtree(scratch, ignore_errors=True)

    return libtest.report('os.fileassoc 库测试全部通过。')


if __name__ == '__main__':
    sys.exit(main(sys.argv))
