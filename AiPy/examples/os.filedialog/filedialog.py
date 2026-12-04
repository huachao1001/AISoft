# 系统文件对话框：选文件、选保存位置、选目录、在资源管理器里定位。
#
# 运行：filedialog.exe --open / --save / --folder / --reveal <路径>
#
# 四个函数都只做一件事：让用户选一个路径，或者把已有路径指给用户看。
# 它们全部由 Windows 外壳提供，所以外观与系统里其他地方一致，不需要自己
# 画一个文件浏览器。
import os.filedialog
import sys

# 过滤器表是**成对**的：名称、模式、名称、模式……写成两条就是两个类型。
#
# 为什么不是 "文本文件|*.txt" 那种分隔串：路径里本来就可能出现 `|`，而那
# 种写法要求定一套转义规则——脚本里表达不出来。列表没有这个问题。
TEXT_FILTERS = ["文本文件", "*.txt", "所有文件", "*.*"]

ZIP_FILTERS = ["压缩包", "*.zip;*.7z", "所有文件", "*.*"]


def usage():
    print("用法:")
    print("  filedialog.exe --open             选一个文件")
    print("  filedialog.exe --open-many        选多个文件")
    print("  filedialog.exe --save             选保存位置")
    print("  filedialog.exe --folder           选一个目录")
    print("  filedialog.exe --reveal <路径>    在资源管理器里定位")


def pick_open():
    path = os.filedialog.open("选一个文本文件", TEXT_FILTERS, "", False)
    if path is None:
        # 取消不是错误：返回值就是 None，脚本照常往下走。
        print("没有选择")
        return
    print("选中：" + path)


def pick_open_many():
    # 多选时返回的是**列表**；只选一个时列表长度为 1。
    paths = os.filedialog.open("选几个文件", ZIP_FILTERS, "", True)
    if paths is None:
        print("没有选择")
        return
    print("选了 " + str(len(paths)) + " 个：")
    for path in paths:
        print("  " + path)


def pick_save():
    # 第四个参数是「文件名框里先填什么」，不是初始目录。
    path = os.filedialog.save("保存为", TEXT_FILTERS, "", "新文件.txt")
    if path is None:
        print("没有选择")
        return
    print("保存到：" + path)


def pick_folder():
    path = os.filedialog.folder("选一个目录", "")
    if path is None:
        print("没有选择")
        return
    print("目录：" + path)


def reveal(target_path):
    # 打开所在目录并选中它。路径不存在时返回 False——不会弹任何东西。
    ok = os.filedialog.reveal(target_path)
    if ok:
        print("已在资源管理器中定位")
    else:
        print("定位失败：" + target_path)


import sys

argv = sys.argv()
action = argv[1] if len(argv) > 1 else ""

if action == "--open":
    pick_open()
elif action == "--open-many":
    pick_open_many()
elif action == "--save":
    pick_save()
elif action == "--folder":
    pick_folder()
elif action == "--reveal":
    target = argv[2] if len(argv) > 2 else ""
    reveal(target)
else:
    usage()
