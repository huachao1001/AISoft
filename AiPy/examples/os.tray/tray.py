# os.tray 示例：托盘图标 + 右键菜单 + 左键回调。
#
# 演示 `os.tray` 库。打包成 exe 后运行，通知区域会出现一个图标：
#
#   dist\pcc.exe --exe examples\os.tray\tray.py tray.exe ^
#       --build-dir build --lib-dir build
#
# 注意产物是**图形子系统**：脚本用了 `os.tray`，打包器就把控制台窗口去掉，
# 双击时不会先闪一个黑框。这也是这个示例不能用 `python tray.py` 跑的原因
# ——CPython 没有 `os.tray`。
#
# ── 托盘程序的形状 ──
#
# 与普通脚本的区别只有一处：最后一句是**阻塞**的 `os.tray.run()`。它把主
# 线程交给 Windows 的消息循环，之后的一切都由回调驱动。
#
# 回调在 run() 的线程上同步执行，所以回调里读写状态不需要加锁。
#
# ── 为什么状态与回调收进一个类 ──
#
# 原先「点了几次」是模块级常量 `COUNT`，两个回调都靠 `global COUNT` 改它。
# 那种写法有两个毛病：**状态的生命周期与程序一样长**（示例跑完也没法重置），
# 而且 `global` 声明一旦漏写，症状是「点了没反应」——赋值悄悄变成了局部。
#
# 收进 `TrayApp` 之后，计数是字段：回调是方法，改的是 `self.count`，不需要
# `global`；也没有「这个常量其实是可变的」那种名不副实。`quit` 是另一个
# 方法，`run()` 把它们按顺序挂到菜单上——**挂什么、挂给谁**都在一处看得见。

import os.tray


class TrayApp:
    """托盘图标的全部状态与回调。

    字段只有 `count`：菜单项 id 与提示文案都是固定的，写死在方法里比存成
    字段更清楚（改一个 id 就得两处一起改，那正是它该在一起的理由）。
    """

    def __init__(self, title):
        self.title = title
        self.count = 0

    def bump(self):
        """左键与菜单项共用的回调。"""
        self.count = self.count + 1
        # 气泡提示只能在图标挂上之后发，所以只能从回调里调。
        os.tray.notify("你好", "你点了 " + str(self.count) + " 次")

    def quit_app(self):
        """退出消息循环。run() 返回后脚本继续往后走。"""
        os.tray.quit()

    def install(self):
        """把图标、菜单、回调全部挂上。"""
        # 图标：空路径 = 系统默认图标。第一个参数也可以是 .ico 文件的路径。
        os.tray.icon("", self.title)

        # 菜单项按加入顺序显示。第一个参数是 id，回调按同一个 id 查找。
        os.tray.item("bump", "点我一下")
        os.tray.separator()
        os.tray.item("quit", "退出")

        # 绑回调。第二个参数是**函数值**（不是名字），所以方法、lambda 都能用。
        # 传 `self.bump` 而不是 `bump`：绑定方法自带接收者，回调里改的就是
        # 这个实例的 `count`。
        os.tray.on("bump", self.bump)
        os.tray.on("quit", self.quit_app)
        # 保留 id "click" 表示左键。
        os.tray.on("click", self.bump)

    def run(self):
        self.install()
        print("托盘图标已挂上，右键看菜单，左键点一下。")

        # 阻塞在这里直到 quit_app（或点菜单里的「退出」）。
        os.tray.run()

        print("已退出，共点了 " + str(self.count) + " 次。")


TrayApp("AiPy 托盘示例").run()
