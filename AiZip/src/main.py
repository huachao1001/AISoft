"""AiZip 主窗口。

── 这一层做什么 ──
「在包里浏览」。包内条目读出来之后折叠成一棵树，界面按「当前目录」列出
直接子项；双击目录进去、点面包屑回退。

── 为什么状态都放在 self 里 ──
ui 的回调是脚本函数，每次调用都是同一个对象上的方法。没有全局可变状态
可依赖（脚本可能被打包成 exe 反复运行），所以「当前打开的包」「当前在
包里哪一层」只能是这个对象的字段。
"""

import os.path
import ui

import src.ui.entries as entries
import src.ui.shared as shared
import src.core.util as util
from src.ui.adapter import EntryAdapter
from src.ui.shared import DIALOG_WINDOW, DIALOG_AS_WINDOW, RUN_STATE
from src.ui.shared import COLUMN_WIDTHS, ARCHIVE_FILTERS, FILE_FILTERS
from src.ui.shared import TITLE_BAR_HEIGHT_HOME, TITLE_BAR_HEIGHT_BROWSING
from src.ui.shared import TOOLBAR_NORMAL_MIN_WIDTH, LARGE_FILE_BYTES
from src.ui.shared import FORWARD_POLL_MS, dialog_open
from src.ui.shared import dialog_window_closing, close_oneshot_when_idle
from src.ui.dialoghost import DialogHostMixin
from src.ui.events import EventsMixin
from src.ui.browse import BrowseMixin
from src.ui.archiveops import ArchiveOpsMixin
from src.ui.dragout import DragOutMixin
from src.ui.compress import CompressMixin
from src.ui.runtime import RuntimeMixin
from src.core.kernelapi import Kernel
from src.system.startup import export_format, unique_path
from src.system.startup import perform_pending, drain_forwarded


class AiZipApp(DialogHostMixin, EventsMixin, BrowseMixin, ArchiveOpsMixin, DragOutMixin, CompressMixin, RuntimeMixin):
    """爱压主窗口：状态与组装。

    ── 为什么拆成 mixin ──
    VM 给类成员留了 64 个槽（`kMakeClass` 的硬编码数组），而这个应用
    的功能自然长到六十多项。单个类定义一到 64 就报「类成员过多」，
    而且那条错误只在运行期出现。按职责切到几个 mixin、由这个类多继承
    组合，每个类都远低于上限，同时「哪块逻辑在哪」由文件名直接回答。

    ── 这里只剩什么 ──
    字段初始化、界面树取回、以及不属于任何一组的零散方法。具体动作
    见各 mixin 模块的说明。
    """

    def __init__(self):
        self.kernel = Kernel("")
        self.archive = None
        self.archive_path = None
        self.all_entries = []
        self.current_dir = ""
        self.rows = []
        # 当前目录的全部子项（未过滤）。`rows` 是它按搜索词过滤后的结果。
        self.dir_children = []
        self.search_text = ""
        self.search_box = None
        # ── 选中同步的防回声标志 ──
        # 树和列表的 `selected` 只要变化就会同步触发 `on_select` 回调，
        # 由脚本赋值时也一样。于是「点树里的文件 → 切目录 → 选中列表那一行
        # → 再把树选中放回文件行」会绕回起点，无限递归（症状是当场退出，
        # 没有任何错误消息——栈溢出不走 VM 的错误通道）。
        # 程序内同步时把它置真，两个回调见到就只做界面更新、不再互相驱动。
        self.selection_echo = False
        # 打开包内文件时要不要真的启动外部程序。自动化测试会关掉它。
        self.open_with_enabled = True
        # 拖出行时要不要真的交给系统 OLE 拖拽。自动化测试会关掉它（否则
        # 进程会卡在 DoDragDrop 里等用户松手），关掉后仍记录准备好的路径。
        self.drag_enabled = True
        self.last_drag_paths = []
        self.win = ui.window("AiZip")
        self.win.width = 1180
        self.win.height = 760
        self.win.min_width = 860
        self.win.min_height = 520
        # 自绘标题栏必须关掉系统标题栏，否则顶部并排出现两条。
        self.win.system_frame = False
        # 主窗口也居中：`CW_USEDEFAULT` 把它固定摆在 (25,25)，每次启动都在
        # 同一个角落，和小屏上的多显示器摆放习惯都对不上。
        self.win.center_on_screen = True
        # 任务栏图标用多尺寸 ico（系统按显示器 DPI 挑合适的那个）。
        # 找不到时退回内置符号，不让「图标文件丢了」变成启动失败。
        app_icon = ui.icon("aizip.ico")
        if app_icon is not None:
            self.win.icon = app_icon
        else:
            self.win.icon = ui.icon("folder")

        self.root = ui.load("layouts/main")
        self.win.set_content(self.root)

        self.header = self.root.find("header")
        self.list = self.root.find("list")
        self.tree = self.root.find("tree")
        self.toolbar = self.root.find("toolBar")
        self.status_text = self.root.find("statusText")
        self.browse_pane = self.root.find("browsePane")
        self.home_pane = self.root.find("homePane")
        self.title = self.root.find("title")
        self.dialog_host = self.root.find("dialogHost")
        self.title_bar = self.root.find("titleBar")

        # 四个对话框按需创建（第一次用到才建），否则每次启动都要多解析
        # 四份布局、多建四棵视图树——而那四棵树在多数会话里一次都用不上。
        self.compress_dialog = None
        self.extract_dialog = None
        self.input_dialog = None
        self.progress_dialog = None
        self.message_dialog = None
        self.active_dialog = None
        self.pending_extract_dir = ""
        # 启动时带来的动作与路径（命令行/右键菜单）。空表示「没有预先指令」，
        # 正常开首页。
        self.pending_action = ""
        self.pending_paths = []
        # 启动动作是「显式写了开关」还是「按后缀推断出来的」。见 main()。
        self.pending_explicit = False
        # 包内编辑的镜像（解到临时目录、改动记账、导出时重打包）。
        self.mirror = None
        # 包内原始条目与剥掉的公共顶层前缀（见 open_path 的说明）。
        self.raw_entries = []
        self.top_prefix = ""
        # 树的 items 与「下标 → 包内目录」的对照表。
        #
        # `TreeView` 的 items 只是「缩进 + 文本」的字符串行，库不知道哪一行
        # 对应哪个包内路径。所以维护一份同序的 tree_paths：树的 `selected` /
        # `on_expand` 给的是 items 下标，用它查真实路径。
        self.tree_items = []
        self.tree_paths = []
        self.tree_is_dir = []
        self.tree_sizes = []

        self.adapter = EntryAdapter(self)
        self.list.adapter = self.adapter

        self.wire()
        # 启动即首页：工具栏与面包屑要收起来（原版 `refreshStage` 同一条）。
        self.set_browsing(False)

        # 首帧就要定一次工具栏排法：默认 1180 够宽，但脚本可以被改小
        # 初始尺寸（或高 DPI 下客户区更窄），那时等用户拖动才修正会闪一下。
        self.on_resize(None)

    # ── 对话框宿主 ──


def main():
    """入口：单实例 → 收集 → 按动作分发 → 开窗。

    ── 顺序为什么不能变 ──
    先判单实例，后建窗口。反过来的症状是「右键选中十个文件，屏幕闪十个
    窗口再关掉九个」——每个后继进程都建了一遍视图树。
    """
    import sys
    import src.system.instance as instance
    import src.core.launch as launch

    args = sys.argv()
    action, paths, explicit = launch.parse_args(args)

    # ── 卸载是唯一个不开窗口的动作 ──
    #
    # 必须在单实例与建窗口之前分流：卸载要在资源管理器加载着我们的
    # shell 菜单项、甚至已有一个 AiZip 窗口开着的时候也能跑，抢锁或建
    # 窗口都会让它失败或闪一下。它也不该被转发给已运行的那个进程——
    # 那会把「正在浏览的窗口」关掉，用户根本没说要关。
    if action == launch.ACTION_UNINSTALL:
        import src.system.shellsetup as shellsetup
        errors = shellsetup.uninstall()
        if len(errors) > 0:
            # 走标准错误流：卸载器读得到，用户也能在命令行里看见。
            # 本语言没有 `sys.exit`，用 `return` 结束进程即可——退出码
            # 不重要，安装器看的是注册表真的清干净了没有。
            print("uninstall: " + errors[0])
        return

    # ── 静默安装的注册动作 ──
    #
    # 与卸载对称：只写注册表，不建窗口、不抢单实例锁。安装器在无人值守的
    # 机器上用它，所以必须能在没有桌面交互的情况下跑完就退出。
    if action == launch.ACTION_INSTALL_INTEGRATION:
        import src.system.shellsetup as shellsetup
        import sys
        errors = shellsetup.install(sys.executable())
        if len(errors) > 0:
            print("install-integration: " + errors[0])
        return

    if not instance.claim():
        # 已经有人在跑：把请求交过去，本进程直接退出。
        instance.forward(action, paths, explicit)
        return

    # 我是收集者：等一小会儿把同批进程收齐，合并路径。
    import time
    start = time.monotonic()
    collected = []
    while True:
        time.sleep(0.15)
        batch = instance.drain()
        for request in batch:
            collected.append(request)
        if len(batch) == 0:
            break
        if time.monotonic() - start > 2.0:
            break
    if len(collected) > 0:
        merged_action, merged_paths, merged_explicit = instance.merge(collected)
        if len(paths) == 0:
            action = merged_action
            paths = merged_paths
            explicit = merged_explicit
        else:
            for item in merged_paths:
                paths.append(item)

    # 收集结束立刻释放：对话框开着时再右键，新进程能独立开一个操作。
    instance.release()

    app = AiZipApp()
    app.pending_action = action
    app.pending_paths = paths
    # ── 「显式写了开关」与「按后缀推断出来」必须分开 ──
    #
    # 双击 a.zip 时 shell 只传路径，推断出的 `-extract` 意思是「打开看看」；
    # 而真的写着 `-extract` 是「现在问我解到哪」。两者的界面后果完全不同，
    # 混成一条的 symptom 是「双击压缩包反而弹出解压对话框」。
    app.pending_explicit = explicit

    # ── 先建窗口，但不显示 ──
    #
    # `perform_pending` 里要跑动作（可能弹进度框），而进度框要能刷新就得有
    # 消息循环——循环必须挂在某个窗口上。这里建好但不显示，做完动作再决定
    # 要不要它出现。
    #
    # 早先是「先 show() 再做事」，于是每个动作都必定先露出主界面。右键解压
    # 一个文件，用户看到主窗口闪一下、再弹出解压结果——他点的是解压，不是
    # 打开浏览器。
    app.win.create_hidden()
    wants_main = perform_pending(app)

    if wants_main:
        # 用户接下来要操作主界面（浏览包 / 填参数框）。
        app.win.reveal()
        app.run()
        return

    # ── 一次性动作：只留着弹窗，主界面不出现 ──
    #
    # 走到这里的三种情况：动作已经完成（一键压缩/解压）、只是弹了个提示
    # （不是压缩文件）、或者什么都不用做。
    #
    # 若此刻有弹窗挂着（提示框），必须让它继续可响应——`show_hidden` 跑同
    # 一条消息循环，只是主窗口不显示。
    #
    # ── 循环怎么退出 ──
    # 这里不能指望「弹窗关掉之后循环自然结束」：弹窗不是锚点，隐藏的主窗
    # 才是，它不销毁循环就不退。所以把「一次性动作 + 谁在跑」记进 RUN_STATE，
    # 由 `hide_dialog` 在最后一个弹窗关掉之后排一轮 `close_oneshot_when_idle`
    # 去关主窗（见那里的注释）。
    RUN_STATE["oneshot"] = True
    RUN_STATE["app"] = app
    if dialog_open(app):
        app.win.show_hidden()
    else:
        RUN_STATE["app"] = None
        app.win.close()
