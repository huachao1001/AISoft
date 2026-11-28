# sys 示例：拿到命令行参数与自己的路径。
#
# 演示 `src/libs/sys`。两个函数：
#
#   sys.argv()        命令行参数列表，下标 0 是 exe 自己的路径
#   sys.executable()  当前 exe 的绝对路径
#
#   dist\pcc.exe --exe examples\sys\args.py demo.exe ^
#       --build-dir build --lib-dir build
#   demo.exe alpha beta
#
# ── 为什么是函数而不是常量 ──
#
# CPython 里是 `sys.argv`（属性）。AiPy 没有模块级常量——`import sys` 只登记
# 名字，不构造模块对象——所以「拿一次列表」只能走调用。写成 `sys.argv()` 与
# `os.listdir()` 这类调用同形，脚本作者不必记第二种形态。
#
# ── 为什么要有这个库 ──
#
# 被双击打开的文件、`--install` 这类开关，都得从命令行读。没有它，打包出来的
# exe 就永远只能跑同一套固定逻辑（见 `src/libs/os_fileassoc` 的示例）。

import sys

args = sys.argv()
print("参数个数: " + str(len(args)))

# 下标 0 一定是本程序。用 sys.executable() 拿到的是绝对路径（argv[0] 可能是
# 相对路径、也可能没有扩展名，从快捷方式启动时还可能是别的东西）。
print("argv[0] 是 exe: " + str(args[0].endswith(".exe")))
print("executable 是绝对路径: " + str(sys.executable() == args[0]))

# ── 之后的都是用户传的。没有参数也要能跑，这是双击时的情形 ──
if len(args) < 2:
    print("没有额外参数")
    print("用法: demo.exe <名字>")
else:
    print("你好, " + args[1])
    if len(args) > 2:
        print("其余参数: " + str(args[2:]))
