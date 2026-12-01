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
# exe 就永远只能跑同一套固定逻辑（见 `src/libs/os.fileassoc` 的示例）。
#
# ── 为什么包成一个类 ──
#
# 这份示例要回答的问题其实有三个：「收到了几个参数」「argv[0] 可信吗」
# 「没有参数时怎么办」。原先它们是顺序排下来的几段 if，读者要自己分辨
# 哪段是条件、哪段是演示。现在每题一个方法，`run()` 按原顺序串起来。
#
# 参数在构造时就取好：`sys.argv()` 每次调都返回同一份，但把「取参数」与
# 「用参数」分开之后，`report()` 里的每个方法都不必再关心它是从哪来的。
from sys import argv, executable

DEMO_USAGE = "用法: demo.exe <名字>"


class ArgReport:
    def __init__(self):
        self.args = argv()

    def count(self):
        print("参数个数: " + str(len(self.args)))

    def identity(self):
        # 下标 0 一定是本程序。用 sys.executable() 拿到的是绝对路径（argv[0]
        # 可能是相对路径、也可能没有扩展名，从快捷方式启动时还可能是别的东西）。
        print("argv[0] 是 exe: " + str(self.args[0].endswith(".exe")))
        print("executable 是绝对路径: " + str(executable() == self.args[0]))

    def payload(self):
        # 之后的都是用户传的。没有参数也要能跑，这是双击时的情形。
        if len(self.args) < 2:
            print("没有额外参数")
            print(DEMO_USAGE)
            return
        print("你好, " + self.args[1])
        if len(self.args) > 2:
            print("其余参数: " + str(self.args[2:]))

    def run(self):
        self.count()
        self.identity()
        self.payload()


ArgReport().run()
