"""对话框宿主：把一份布局显示成独立窗口或内容区 overlay。

── 为什么单独一个模块 ──
「弹窗怎么建、建在哪、怎么关」与「弹窗里填什么」是两件事。前者只关心
窗口与消息循环，后者关心压缩参数、解压目录这些业务字段。混在一起时，
改一个参数框的字段要翻过三百行窗口代码才能找到它。
"""

import ui

import src.ui.shared as shared

class DialogHostMixin:
    """见模块说明。方法由 `AiZipApp` 多继承组合。"""

    def ensure_dialogs(self):
        if self.compress_dialog is None:
            import src.ui.dialogs as dialogs
            self.compress_dialog = dialogs.CompressDialog(self)
            self.extract_dialog = dialogs.ExtractDialog(self)
            self.input_dialog = dialogs.InputDialog(self)
            self.progress_dialog = dialogs.ProgressDialog(self)
            self.message_dialog = dialogs.MessageDialog(self)

    def show_dialog(self, dialog_root, progress):
        """把一份对话框显示出来。

        ── 默认走独立窗口 ──
        `DIALOG_AS_WINDOW["on"]` 为真时开一个独立小窗（`ui.window` +
        `present()`）；为假时挂进内容区的 `dialogHost`。

        ── 为什么默认是独立窗口 ──
        用户明确要求「弹窗是新窗口，不要在界面里再弹一个内部界面」。独立
        窗口还顺带解决了几件事：能拖到另一块屏幕、能单独最小化、不再需要
        遮罩去挡主界面。

        ── overlay 为什么还留着 ──
        它不受 owner / 消息循环这些平台行为影响，是「最坏情况下也能用」的
        那条路——独立窗口建窗失败时 `show_dialog_window` 会自动退回来。

        ── 为什么每次都要清空再挂 ──
        四份布局各自是一棵树，同一时刻只该有一份在 `dialogHost` 里。留着旧
        的那份会让它继续参与命中测试——即使不可见也要遍历一遍，而更糟的是
        `find(id)` 可能摸到上一个对话框的控件。独立窗口那条路每次新建窗口，
        所以那棵树是新的；但 overlay 那条必须显式清。

        ── `progress` 是干什么的 ──
        只有进度框要关掉系统标题栏（它短命、自带 role="close"）。这个参数
        必须由调用方显式传：本语言没有默认参数，而且「哪一份布局是进度框」
        不该靠树里的 id 去猜。
        """
        if shared.DIALOG_AS_WINDOW["on"]:
            self.show_dialog_window(dialog_root, progress)
            return
        self.dialog_host.clear()
        self.dialog_host.add(dialog_root)
        self.dialog_host.visible = True
        self.active_dialog = dialog_root
        self.win.layout()
        self.win.invalidate()

    def show_dialog_window(self, dialog_root, progress):
        """把弹窗做成独立小窗：建窗、显示，但不进自己的消息循环。

        ── 为什么不能给它跑 `show()` ──
        一个线程只有一条消息队列。弹窗自己跑循环，主窗口就冻住了——压缩时
        用户看不到进度、也点不到取消。所以它用 `present()`（建窗 + 显示），
        消息交给主窗口那条循环派发。

        ── 尺寸从哪来 ──
        弹窗布局的根是 `match/match` 的遮罩 + 一张固定尺寸的卡片。独立窗口时
        遮罩没有意义（窗本来就是那一块），所以窗口尺寸取**卡片的固定尺寸**：
        它写在四份布局里，脚本不重复一遍数字。

        ── 遮罩要藏起来 ──
        窗口就开成卡片那么大，遮罩铺满整块会连同卡片边缘一起刷黑。它存在的
        理由只是「压暗底下的主界面」，而这里底下没有主界面。
        """
        box = dialog_root.find("card")
        if box is None:
            box = dialog_root.find("bar")
        width = 560
        height = 176
        if box is not None:
            width = box.width
            height = box.height
            # 设计值是 int；-1/-2（wrap/match）不能当窗口尺寸用，退回默认。
            if width is None or width < 0:
                width = 560
            if height is None or height < 0:
                height = 176
        mask = dialog_root.find("mask")
        if mask is not None:
            mask.visible = False
        win = ui.window("AiZip")
        win.width = width
        win.height = height
        win.min_width = width
        win.min_height = height
        win.resizable = False
        win.maximizable = False
        # ── 屏幕居中 ──
        #
        # 早先这里什么都不设，位置由系统按 `CW_USEDEFAULT` 决定——那是「第几个
        # 窗口就右移下移一点」的层叠规则。主窗口先建、弹窗随后建出来，大窗口
        # 看不出那段偏移，560×176 的参数框一眼就偏。用户报的是「弹窗没居中」。
        win.center_on_screen = True
        # ── 进度框关掉系统标题栏 ──
        #
        # 它是一个「做完就自己消失」的短命窗口，系统标题栏（带 − □ ×）既占
        # 一条高度，又和右上角那个 role="close" 重复。关掉之后布局根节点的
        # `dragable` 让整块都能拖。
        #
        # 只对进度框这么做：四个参数框仍然要系统标题栏（用户可能想最小化、
        # 想右键系统菜单），它们的设计尺寸也是按「带标题栏」量的。
        if progress:
            win.system_frame = False
        win.set_content(dialog_root)
        app_icon = ui.icon("aizip.ico")
        if app_icon is not None:
            win.icon = app_icon
        # 挂到主窗口下面：点主窗口时弹窗不会沉到后面（否则用户会以为程序卡住）。
        win.owner = self.win
        # 点 × 等于取消。不接这条的话窗口是关掉了，但 `shared.DIALOG_WINDOW` 还留着
        # 它，`shared.dialog_open()` 一直为真——主界面从此点不动。见 shared.dialog_window_closing。
        shared.DIALOG_WINDOW["win"] = win
        shared.DIALOG_WINDOW["app"] = self
        shared.DIALOG_WINDOW["on_close"] = None
        win.close = shared.dialog_window_closing
        self.active_dialog = dialog_root
        if not win.present():
            # 建窗失败就退回 overlay：宁可显示得不对，也不能让用户点了没反应。
            shared.DIALOG_WINDOW["win"] = None
            shared.DIALOG_WINDOW["app"] = None
            shared.DIALOG_AS_WINDOW["on"] = False
            if mask is not None:
                mask.visible = True
            self.dialog_host.clear()
            self.dialog_host.add(dialog_root)
            self.dialog_host.visible = True
            self.win.layout()
            self.win.invalidate()
            return
        # 弹窗是独立窗口，系统不会替我们挡住主窗口——关掉主窗口的输入才算模态。
        # 关弹窗时在 hide_dialog 里启用回来。
        self.win.enabled = False

    def hide_dialog(self):
        dialog_win = shared.DIALOG_WINDOW["win"]
        if dialog_win is not None:
            # 先清表再关窗：`close()` 会同步派发 WM_DESTROY，而关闭回调里如果
            # 再看一眼这张表，它必须已经是「没有弹窗」的样子。
            shared.DIALOG_WINDOW["win"] = None
            shared.DIALOG_WINDOW["app"] = None
            shared.DIALOG_WINDOW["on_close"] = None
            dialog_win.close()
        self.win.enabled = True
        self.dialog_host.clear()
        self.dialog_host.visible = False
        self.active_dialog = None
        self.win.layout()
        self.win.invalidate()
        # ── 一次性动作：弹窗真关完了就退出 ──
        #
        # 见 shared.close_oneshot_when_idle。排到下一轮再判断，是因为「确定」通常
        # 紧接着又开一个弹窗（参数框→进度框），当场关主窗会把后者的消息
        # 循环宿主一起带走。
        if shared.RUN_STATE["oneshot"] and shared.RUN_STATE["app"] is not None:
            self.win.after(0, shared.close_oneshot_when_idle)

    # ── 事件接线 ──
