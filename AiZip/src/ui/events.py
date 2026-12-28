"""事件接线：把窗口与控件的事件绑到方法上。

── 为什么单独一个模块 ──
`wire()` 是「这个界面有哪几个可交互点」的唯一清单。它与具体动作的实现
分开之后，读 `wire()` 就能看全交互面，不必在两千行里找。
"""

import ui

import src.ui.shared as shared

class EventsMixin:
    """见模块说明。方法由 `AiZipApp` 多继承组合。"""

    def wire(self):
        self.list.on_activate = self.on_activate
        self.list.on_select = self.on_select
        self.tree.on_select = self.on_tree_select
        # 树的图标模板：箭头与缩进由 TreeView 自己画，模板只管「图标 + 名字」。
        self.tree.row_factory = self.make_tree_row
        self.tree.on_bind = self.bind_tree_row
        # 目录名不带尾斜杠，所以「有子节点」只能靠「下一行更深」判断。整棵树
        # 一次铺满之后那条判据成立，不必再用后缀标记。
        self.tree.dir_suffix = ""

        # ── 工具栏按原版的 7 个动作接线 ──
        #
        # 原版 `attachToolBar` 的顺序与这里一致。`btnOpen` 不在工具栏里
        # （原版只在首页有「打开压缩包...」），所以它只剩首页那一个入口。
        self.root.find("btnHomeOpen").on_click = self.on_open
        self.root.find("btnRefresh").on_click = self.on_refresh
        self.root.find("btnExtractSel").on_click = self.on_extract_selected
        self.root.find("btnExtractAll").on_click = self.on_extract
        self.root.find("btnAdd").on_click = self.on_add
        self.root.find("btnAddFolder").on_click = self.on_add_folder
        self.root.find("btnDelete").on_click = self.on_delete
        self.root.find("btnExport").on_click = self.on_export
        # 按住列表行拖出到资源管理器：回调返回落地后的真实路径，库再交给
        # 系统 OLE 拖放。没有这一条时拖拽什么都不会发生。
        self.list.on_drag_start = self.on_row_drag_start

        # 搜索框：边输入边过滤当前目录的列表。
        #
        # 事件名是 `on_input`（每次内容变化后一次，参数是新文本），不是
        # `on_change`——后者是滑块/选择类控件的属性变更。
        self.search_box = self.root.find("searchBox")
        self.search_box.on_input = self.on_search
        # 过滤词。空串表示不过滤；导航到别的目录时清空（见 navigate）。
        self.search_text = ""

        # 窗口事件名不带 on_ 前缀。
        self.win.close = self.on_close
        self.win.key = self.on_key
        self.win.drop = self.on_drop
        self.win.resize = self.on_resize
        # 工具栏的 7 个按钮：随窗口宽度在「图标 + 文字」与「只图标」间切换。
        # 见 on_resize。
        self.toolbar_buttons = []
        for one in ("btnRefresh", "btnExtractSel", "btnExtractAll", "btnAdd",
                    "btnAddFolder", "btnDelete", "btnExport"):
            self.toolbar_buttons.append(self.root.find(one))
        self.toolbar_compact = False

    def on_resize(self, event):
        """窗口尺寸变了：工具栏按可用宽度在「图标 + 文字」与「只图标」之间切。

        ── 为什么必须在脚本里做 ──
        `ui` 的 `LinearLayout` 里 `match` 在主轴上是「吃剩余空间」，没有
        「放不下就收缩」这回事；按钮又是固定内边距按内容撑开的。7 个带文字的
        按钮加搜索框实测要 1091px 起步，而窗口最小宽度是 860——窄窗口下搜索框
        会被推到客户区外，用户看不到它、也点不到最右两个按钮。原版
        `AiUI::ButtonBar` 的做法就是放不下时撤掉文字只留图标，这里照同一条
        规则：撤文字之后 764px 就够。

        ── 为什么启动时也调它 ──
        `AiZipApp.__init__` 末尾拿 `None` 当事件调一次：窗口还没建、`resize`
        不会自己来，而初始尺寸可能已经被脚本改小（或高 DPI 下客户区更窄）。
        """
        # 客户区尺寸在窗口建好之前是 0（`client_size` 读的是真实窗口），
        # 那时退回根布局的宽度——`win.layout()` 已经按初始尺寸排过，两者一致。
        width = self.win.client_size()[0]
        if width <= 0:
            box = self.root.bounds
            width = box[2] - box[0]
        if width <= 0:
            return
        # 判据是**设计值**：阈值按 96 DPI 量出来，而 `bounds` / `client_size`
        # 都是物理像素。不换算的话 150% 屏上 1180 会读成 1770，永远判成
        # 「够宽」——于是高 DPI 下又溢出了。
        dpi = self.win.dpi()
        if dpi <= 0:
            dpi = 96
        design_width = width * 96 // dpi
        compact = design_width < shared.TOOLBAR_NORMAL_MIN_WIDTH
        if compact == self.toolbar_compact:
            return
        self.toolbar_compact = compact
        for button in self.toolbar_buttons:
            button.icon_placement = "none" if compact else "left"
            button.padding_left = 8 if compact else 12
            button.padding_right = 8 if compact else 12
        self.win.layout()
        self.win.invalidate()

    def on_close(self, event):
        # 设了 close 回调之后窗口不会自己关——必须显式调 close()。
        self.shutdown()
        self.win.close()

    def on_key(self, event):
        key = event[0] if event is not None and len(event) > 0 else ""
        if key == "Backspace":
            self.on_up(None)
            return True
        return False

    def on_drop(self, event):
        """文件拖进窗口。

        ── 三条规则照抄原版 ──
        1. 拖进**单个压缩包** → 打开它（用户的意图是切换目标）
        2. 正在浏览某个包、拖进**非压缩包** → 加进这个包
        3. 其余情况（一堆文件、或首页） → 压它们

        ── 规则 2 为什么排除压缩包 ──
        把一个包塞进另一个包是合法操作，但用户拖一个 .7z 进来几乎总是想
        「看里面的东西」。两者按同一个动作处理会让最常见的意图失败。
        """
        import src.core.launch as launch
        import src.archive.mirror as mirror_module
        paths = []
        for item in event:
            # 从本窗口拖出去又拖回来的内容只是预览/镜像目录里的副本，不是
            # 新文件。放行会走「加进这个包」，等于把包内内容复制一份再塞
            # 回去；源与目标还可能是同一个文件。
            if mirror_module.is_stage_path(item):
                continue
            paths.append(item)
        if len(paths) == 0:
            return

        # 规则 2 的前提：已经在看某个包。
        browsing = self.archive is not None
        single_archive = len(paths) == 1 and launch.is_archive(paths[0])

        if browsing and not single_archive:
            self.add_to_archive(paths)
            return
        if single_archive:
            self.open_path(paths[0])
            return

        sources = self.usable_sources(paths)
        if len(sources) == 0:
            self.set_status("拖进来的东西都找不到了")
            return
        self.begin_compress(sources)

    # ── 包内编辑 ──
