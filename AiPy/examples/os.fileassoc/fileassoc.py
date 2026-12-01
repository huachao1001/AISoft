# os.fileassoc 示例：把扩展名关联到本程序，双击文件就打开它。
#
# 演示 `os.fileassoc` 库。打包成 exe 后：
#
#   dist\pcc.exe --exe examples\os.fileassoc\fileassoc.py mydoc.exe ^
#       --build-dir build --lib-dir build
#
#   mydoc.exe --install    # 写入关联
#   （之后双击任意 .aipydoc 文件都会启动 mydoc.exe）
#   mydoc.exe --uninstall  # 撤销关联
#
# 不带参数直接双击 .aipydoc 文件时，系统会把文件路径作为第一个参数传进来，
# 脚本靠 `sys.argv()` 取到它。
#
# ── 为什么改注册表不用管理员权限 ──
#
# 只写 `HKCU\Software\Classes`（当前用户），不碰 HKLM。所以不弹 UAC，也不会
# 影响这台机器上的其他用户。
#
# ── 一个 Windows 的限制 ──
#
# Win8 之后，用户已经在「打开方式」里选过的扩展名会带一条带哈希校验的
# UserChoice，程序无法合法改写它（微软刻意防止程序互相抢关联）。所以：
#
#   全新的扩展名  → 关联直接生效
#   已被占用的    → 系统弹「你要用什么打开」，用户选一次本程序即可
#
# 硬改 UserChoice 的后果是关联显示成「未知应用」，比不做更糟，所以这里不做。
#
# ── 为什么拆成一个 Command 类 + 若干子类 ──
#
# 这份脚本原本是 `if command == "--install": install()` 这样的五路分支，每个
# 分支各自读全局常量、各自打印。加一个子命令就要动两处（分支 + 函数），而
# 漏改一处的症状是「命令没反应」。
#
# 现在每个子命令是一个类，共用 `run()` 的接口；`from_argv()` 在一张表里按
# 名字查它。加子命令 = 加一个类 + 表里一行，而那张表是唯一的「有哪些命令」
# 的答案。
from os.fileassoc import register
from os.fileassoc import icon
from os.fileassoc import unregister
from os.fileassoc import query
from os.fileassoc import owned
import sys

# 本程序声明的扩展名。取一个不会与真实文件类型撞车的名字。
EXTENSION = ".aipydoc"
PROG_ID = "AiPy.Doc"


class Usage:
    """不带参数时打印用法。它也是一个子命令，所以和别的一样有 run()。"""

    def run(self):
        print("用法:")
        print("  mydoc.exe --install     写入关联")
        print("  mydoc.exe --uninstall   撤销关联")
        print("  mydoc.exe 某文件" + EXTENSION + "     打开文件")
        print("  mydoc.exe --status      查看关联状态")


class Install:
    """写入关联。返回空串表示成功。"""

    def run(self):
        error = register(EXTENSION, PROG_ID)
        if error != "":
            print("写入关联失败: " + error)
            return

        # 用本 exe 自带的图标。想用单独的 .ico 就把路径传进来。
        icon_error = icon(EXTENSION, "")
        if icon_error != "":
            print("设置图标失败: " + icon_error)
            return

        print("已关联 " + EXTENSION + " → 本程序")
        print("现在双击任意 " + EXTENSION + " 文件都会用本程序打开。")


class Uninstall:
    """撤销关联。只删自己写的键，不会拆掉别的程序的关联。"""

    def run(self):
        error = unregister(EXTENSION)
        if error != "":
            print("撤销关联失败: " + error)
            return
        print("已撤销 " + EXTENSION + " 的关联")


class Status:
    """看当前状态。不写注册表，只读。"""

    def run(self):
        prog_id = query(EXTENSION)
        if prog_id == "":
            print(EXTENSION + " 当前没有关联")
            return
        print(EXTENSION + " → " + prog_id)
        print("是本程序吗: " + str(owned(EXTENSION)))


class OpenFile:
    """被双击时走这里。真程序会在这里解析文件内容。

    ── 为什么路径是构造参数而不是 run 的参数 ──

    `run()` 的签名要一致（子命令表按统一接口调它），所以「打开哪一个文件」
    是这类自身的状态，在 `from_argv` 里就定下来。
    """

    def __init__(self, path):
        self.path = path

    def run(self):
        print("打开文件: " + self.path)
        try:
            with open(self.path) as handle:
                text = handle.read()
            print("共 " + str(len(text)) + " 个字符")
            print("--- 内容 ---")
            print(text)
        except:
            print("读不到这个文件")


def command_for(argv):
    """按命令行参数挑一个子命令。

    argv[0] 是 exe 自己，之后是用户传的。

    这张表是「有哪些命令」的唯一答案：加一个子命令只改这里。
    """
    if len(argv) < 2:
        return Usage()
    command = argv[1]
    if command == "--install":
        return Install()
    if command == "--uninstall":
        return Uninstall()
    if command == "--status":
        return Status()
    return OpenFile(command)


command_for(sys.argv()).run()
