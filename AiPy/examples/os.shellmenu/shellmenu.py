# 往资源管理器右键菜单里加一项。
#
# 运行：myzip.exe --install / --uninstall / --status
#
# 装完之后右键任意文件（或文件夹），菜单里会多出一项「用 MyZip 压缩」。
# 点它会启动本程序，命令行带一个 --compress 与被右键的路径。
import os.shellmenu
import sys

# 菜单项的稳定名字。增删都靠它，改了它等于换了一项（旧的会留在注册表里）。
MENU_ID = "myzip_compress"

# 菜单上显示的文字。
MENU_LABEL = "用 MyZip 压缩"


def command():
    """右键点下去时系统要执行的命令行。

    `%1` 会被系统替换成被右键对象的完整路径。**必须给它加引号**：路径里
    有空格时（`C:\\My Documents\\a.txt`）不加引号的命令会被切成两个参数，
    程序收到的是半截路径。

    为什么不用 `sys.executable()` 自动拼：命令行不一定是「用本程序打开
    它」——也可能是别的动作。所以这一步交给调用方写清楚，库只负责把它原样
    写进注册表。
    """
    exe = sys.executable()
    return '"' + exe + '" --compress "%1"'


def usage():
    print("用法:")
    print("  myzip.exe --install     加入右键菜单")
    print("  myzip.exe --uninstall   移除右键菜单")
    print("  myzip.exe --status      查看当前状态")


def status():
    if os.shellmenu.has(MENU_ID):
        print("已加入右键菜单：" + os.shellmenu.label(MENU_ID))
    else:
        print("尚未加入右键菜单")


def install():
    # 第二个参数是目标：files（所有文件）/ directories（文件夹）/
    # background（文件夹空白处）。
    error = os.shellmenu.add(MENU_ID, MENU_LABEL, command(), "files")
    if error != "":
        print("加入失败：" + error)
        return
    # 文件夹上也来一项。同一个 id 用在两个目标上是允许的——它们各自是
    # 一棵独立的键。
    error = os.shellmenu.add(MENU_ID, MENU_LABEL, command(), "directories")
    if error != "":
        print("加入失败：" + error)
        return
    print("已加入右键菜单。右键一个文件试试。")


def uninstall():
    # 幂等：没装过也返回成功，所以卸载脚本可以无条件调。
    os.shellmenu.remove(MENU_ID, "files")
    os.shellmenu.remove(MENU_ID, "directories")
    print("已从右键菜单移除。")


args = sys.argv()
action = args[1] if len(args) > 1 else ""

if action == "--install":
    install()
elif action == "--uninstall":
    uninstall()
elif action == "--status":
    status()
elif action == "--compress":
    # 被右键菜单启动时就走到这里：第二个参数是那个文件的路径。
    target = args[2] if len(args) > 2 else ""
    print("压缩：" + target)
else:
    usage()
