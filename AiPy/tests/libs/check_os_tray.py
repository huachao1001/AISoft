#!/usr/bin/env python3
"""`src/libs/os.tray` 的基础测试：托盘配置 + 消息循环 + 函数级按需 + 示例。

── 这个库没有 CPython 对应物 ──

`os.tray` 是 AiPy 扩展（Windows 通知区域），没有标准库可以对拍。所以验的是
三件「退化时不会报错」的事：

1. **函数级按需**：只配菜单、不调 `run()` 的产物里不该有窗口类注册与消息泵。
2. **失败路径的返回值约定**：全部用返回值表示失败（False / None），不用异常。
   这类约定最容易在改动中退化。
3. **消息循环能起能停**：`Shell_NotifyIcon` 失败、窗口类注册失败、退出路径
   漏摘图标，都只在真的进一次消息循环时才暴露。

── 为什么示例不实跑 ──

`examples/os.tray/tray.py` 会阻塞在消息循环里等用户点菜单，自动化没法让它
自己退出。所以示例只验「打包成功」。消息循环本身由这里的 `TRAY_RUN` 用例
覆盖：它起一个后台线程 1 秒后调 `quit()`，于是 run() 能自己返回。

用法：check_os_tray.py <pcc.exe> <build 目录> <lib 目录>
"""

import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # tests/libs/

import libtest
from libtest import check


# 只配不跑：不该把消息循环拖进产物。
CONFIGURE_ONLY = '''import os.tray

print("icon:" + str(os.tray.icon("", "probe")))
print("item:" + str(os.tray.item("open", "Open")))
print("separator:" + str(os.tray.separator()))
print("bad_on:" + str(os.tray.on("open", "not a function")))


def handler():
    print("ran")


print("on:" + str(os.tray.on("open", handler)))
print("on_click:" + str(os.tray.on("click", handler)))

# 没进消息循环之前，气泡没有依附的图标，必须明确返回 False。
print("notify:" + str(os.tray.notify("t", "x")))
'''

# 消息循环真的能挂上、能退出。
TRAY_RUN = '''import os.tray
import threading
import time

os.tray.icon("", "AiPy tray test")
os.tray.item("quit", "Quit")


def shutdown():
    os.tray.quit()


os.tray.on("quit", shutdown)


def closer():
    time.sleep(1.0)
    os.tray.quit()


threading.Thread("closer").start()
print("run:" + str(os.tray.run()))
'''


def main(argv):
    parsed = libtest.parse_args(argv, 'check_os_tray.py')
    if parsed is None:
        return 2
    pcc, build_dir, lib_dir = parsed

    print('── 前置：库真的打包出来了 ──')
    libtest.check_module_available(pcc, 'os.tray', lib_dir)

    scratch = tempfile.mkdtemp(prefix='aipy_tray_')
    try:
        print()
        print('── 托盘配置 ──')
        script = libtest.write_script(scratch, 'configure', CONFIGURE_ONLY)
        exe = os.path.join(scratch, 'configure.exe')
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('配置用例打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            functions = libtest.linked_functions(pcc, exe)
            names = {name for module, name in functions if module == 'os.tray'}
            check('不调 run 时没有链接 run/quit（%s）' % sorted(names),
                  'run' not in names and 'quit' not in names, str(sorted(names)))

            code, out, err = libtest.run_exe(exe)
            check('配置产物能跑', code == 0, err.strip())
            check('设置图标成功', 'icon:True' in out, out)
            check('加菜单项成功', 'item:True' in out, out)
            check('加分隔线返回 None', 'separator:None' in out, out)
            check('非函数值被拒绝', 'bad_on:False' in out, out)
            check('注册函数回调成功', 'on:True' in out, out)
            check('注册左键回调成功', 'on_click:True' in out, out)
            check('没进消息循环时气泡返回 False', 'notify:False' in out, out)
            check('拒绝非函数时给出诊断', 'is not a function' in err,
                  err.strip())

        print()
        print('── 消息循环 ──')
        #
        # 这条只能实跑：`Shell_NotifyIcon` 失败、窗口类注册失败、退出路径
        # 漏摘图标，都只在真的进一次消息循环时才暴露。
        script = libtest.write_script(scratch, 'tray_run', TRAY_RUN)
        exe = os.path.join(scratch, 'tray_run.exe')
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('消息循环用例打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            functions = libtest.linked_functions(pcc, exe)
            names = {name for module, name in functions if module == 'os.tray'}
            check('调 run 时链上 run/quit（%s）' % sorted(names),
                  {'run', 'quit'} <= names, str(sorted(names)))

            # 后台线程 1 秒后调 quit，所以给足超时即可。
            code, out, err = libtest.run_exe(exe, timeout=30)
            check('消息循环正常起停', code == 0, err.strip())
            check('run() 返回 True', 'run:True' in out, out)

        print()
        print('── 示例（只验打包，不实跑）──')
        #
        # 示例会阻塞在消息循环里等用户点菜单，自动化没法让它自己退出。
        # 消息循环本身已经由上面的 TRAY_RUN 覆盖。
        libtest.check_examples(
            pcc, 'os.tray', os.path.join(scratch, 'examples'),
            build_dir, lib_dir, {'tray.py': []}, run_it=False)
    finally:
        shutil.rmtree(scratch, ignore_errors=True)

    return libtest.report('os.tray 库测试全部通过。')


if __name__ == '__main__':
    sys.exit(main(sys.argv))
