"""浏览：导航、选中、搜索过滤、打开包。

── 为什么单独一个模块 ──
这一组全是只读操作：它们改变「看哪一层、选哪一行」，不改包的内容。
搜索过滤也在这里——它是「当前层里挑子集」，与导航是同一条数据流的
两个入口。
"""

import ui
import src.core.util as util
import os
import os.path

import src.ui.shared as shared
import src.ui.entries as entries

class BrowseMixin:
    """见模块说明。方法由 `AiZipApp` 多继承组合。"""

    def on_activate(self, index):
        if index < 0 or index >= len(self.rows):
            return
        item = self.rows[index]
        if not item["is_dir"]:
            # ── 包内文件：解到预览目录，交给系统默认程序 ──
            #
            # 包内条目没有磁盘路径，`ShellExecute` 拿不到一个能打开的东西，
            # 所以必须先把这一条落到磁盘上。这与原版 `AppMakeEditable` 是
            # 同一条思路，只是落到预览目录而不是编辑镜像——「看一眼」不该
            # 把包标记成已修改。
            self.open_archive_file(item)
            return
        # ── 行的 path 是**当前目录内的相对名** ──
        #
        # `children_of` 返回的是「这一层的直接子项」，`path` 是相对当前目录的
        # 那一段（在 `a` 里看 `b`，它就是 `"b"`）。直接交给 `navigate` 会把
        # 当前目录切成 `"b"`，于是：
        #   · 面包屑只剩 `pkg.zip > b`（第 1 层 a 丢了）；
        #   · 再双击 `c` 又变成 `"c"`，永远进不到 `a/b/c`。
        # 用户看到的正是「面包屑永远 2 级」——而面包屑本身没问题，错的是
        # 交给它的那条路径。
        self.navigate(util.archive_join_dir(self.current_dir, item["path"]))

    def open_archive_file(self, item):
        """把包内一个文件解到预览目录并用默认程序打开。"""
        import src.archive.mirror as mirror_module

        # 包内真实路径（界面显示的是剥掉公共顶层之后的）。行里的 path 只是
        # **当前目录内的相对名**，在子目录里双击时必须先拼上 current_dir，
        # 否则查不到条目——症状是双击任何子目录里的文件都提示「找不到这一项」。
        relative = util.archive_join_dir(self.current_dir, item["path"])
        inner = self.top_prefix + relative

        # 新增条目（镜像里只记了 source）：直接交给系统程序打开源文件。
        current_index = -1
        i = 0
        while i < len(self.raw_entries):
            if self.raw_entries[i]["path"] == inner:
                current_index = i
                break
            i = i + 1
        if current_index >= 0:
            source = self.raw_entries[current_index].get("source", "")
            if source != "":
                if not os.path.exists(source):
                    self.set_status("源文件已经不存在：" + source)
                    return
                if not self.open_with_enabled:
                    self.set_status("已解压 " + item["display"])
                    return
                import os.filedialog as filedialog
                if filedialog.open_with(source):
                    self.set_status("已打开 " + item["display"])
                else:
                    self.set_status("没有程序能打开 " + item["display"])
                return

        # 从内核取条目要按原始条目表的下标：删除过条目之后 raw_entries 的
        # 行号已经与内核里的下标错位，直接拿它会把别的条目解出来。
        original = self.raw_entries
        if self.mirror is not None:
            original = self.mirror.original
        real_index = -1
        i = 0
        while i < len(original):
            path = original[i]["path"]
            if path == inner or path == inner + "/":
                real_index = i
                break
            i = i + 1
        if real_index < 0:
            self.set_status("找不到这一项在包里的位置")
            return

        preview = mirror_module.preview_dir_for(self.archive_path)
        if preview == "":
            self.set_status("无法准备预览目录")
            return
        if not os.path.isdir(preview):
            os.makedirs(preview)

        # ── 大文件要看得见在动 ──
        #
        # 解压本身是同步的：几 KB 的文件一瞬间就完了，弹个进度框只会闪一下
        # （比不弹更让人怀疑）。而几百 MB 的文件要等十几秒，那时没有任何
        # 反馈，用户会以为程序卡死、然后去点第二次。
        #
        # 阈值取 1MB：它同时是「明显要等」与「弹框会闪」之间那个分界。
        if item["size"] > shared.LARGE_FILE_BYTES:
            self.ensure_dialogs()
            progress = self.progress_dialog
            progress.open("正在打开 " + item["display"], None)
            self.win.layout()
            status, error = self.archive.extract(preview, [real_index], "",
                                                self.on_extract_progress)
            progress.close()
        else:
            self.set_status("正在打开 " + item["display"] + "…")
            status, error = self.archive.extract(preview, [real_index], "", None)
        if status != "ok":
            if status == "wrong_password":
                self.pending_extract_dir = preview
                self.ask_extract_password(preview)
            else:
                self.set_status("打开失败：" + error)
            return

        # 解出来的落盘路径 = 预览目录 + 包内相对路径。分隔符统一成 `\`：
        # `ShellExecuteW` 认 `/`，但拼错了不容易一眼看出来，所以按平台走。
        disk = os.path.join(preview, inner.replace("/", "\\"))
        if not os.path.isfile(disk):
            self.set_status("解压后找不到文件：" + disk)
            return
        # ── 用系统默认程序打开 ──
        #
        # 包内条目没有磁盘路径，`ShellExecute` 拿不到能打开的东西，所以上面
        # 先把它落到预览目录。这一步是整个动作里唯一与外部世界交互的地方。
        #
        # `open_with_enabled` 是给测试留的开关：自动化里不该真的弹出记事本
        # 或「打开方式」对话框，而解压与拼路径仍要走真实代码——那才是这条
        # 逻辑会出错的地方。
        if not self.open_with_enabled:
            self.set_status("已解压 " + item["display"])
            return
        import os.filedialog as filedialog
        if filedialog.open_with(disk):
            self.set_status("已打开 " + item["display"])
        else:
            self.set_status("没有程序能打开 " + item["display"])

    def on_select(self, index):
        if index < 0 or index >= len(self.rows):
            self.refresh_buttons()
            return
        item = self.rows[index]
        if not item["is_dir"]:
            self.set_status(item["display"] + "  " + util.format_size(item["size"]))
        # 反向同步：右侧选中的是哪一项，左侧树就高亮哪一行。
        #
        # ── 为什么按完整路径找 ──
        # 列表里存的是相对名（`guide.md`），树里存的是完整包内路径
        # （`docs/guide.md`）。同名文件在不同目录各有一份时，只比名字会
        # 高亮到别人的那一行。
        #
        # 关掉回声：给 `tree.selected` 赋值同样会触发树的 `on_select`，
        # 那条路会再 navigate 一次、把刚选好的行清掉。
        echo = self.selection_echo
        self.selection_echo = True
        self.select_tree_path(util.archive_join_dir(self.current_dir, item["display"]))
        self.selection_echo = echo
        self.refresh_buttons()

    def select_tree_path(self, path):
        """把树的选中放到某个完整包内路径上；找不到就清掉选中。

        ── 为什么要清掉 ──
        在根目录点空白处取消选中之后，若树还亮着上一行，两个控件对「选中
        了谁」给出两个答案，用户不知道该信哪个。
        """
        if self.tree is None:
            return
        i = 0
        while i < len(self.tree_paths):
            if self.tree_paths[i] == path:
                self.tree.selected = i
                return
            i = i + 1
        self.tree.selected = -1

    def refresh_buttons(self):
        """按当前状态决定哪些按钮可点。

        ── 为什么要有这一层 ──
        原版 `refreshToolBar` 逐项算：根目录下没选中东西时「删除选中」和
        「导出压缩包」是灰的。一个看起来能按却没反应的按钮比一个明显不可用
        的按钮更让人困惑——用户会以为程序卡了。

        ── 判据与原版逐条对应 ──
          browsing       = 已经打开了包（不在首页）
          hasSelection   = 列表里选中了一项
          hasPending     = 镜像目录里有未导出的改动
        `提取选中` 还需要选中的是能解的东西：目录可以（整棵树解出来），
        文件也可以，所以只要有选中就成立。
        """
        browsing = self.archive is not None
        has_selection = self.list.selected >= 0
        pending = self.mirror is not None and self.mirror.dirty

        self.root.find("btnRefresh").enabled = browsing
        self.root.find("btnExtractSel").enabled = browsing and has_selection
        self.root.find("btnExtractAll").enabled = browsing
        # 「添加」在包里是往里加东西，首页时不可用（没有目标包）。
        self.root.find("btnAdd").enabled = browsing
        self.root.find("btnAddFolder").enabled = browsing
        self.root.find("btnDelete").enabled = browsing and has_selection
        # 导出始终可见，但只有真的攒下改动才可点。
        self.root.find("btnExport").enabled = browsing and pending

    def on_up(self, event):
        if self.archive is None:
            return
        if shared.dialog_open(self):
            return
        self.navigate(util.parent_node(self.current_dir))

    def navigate(self, directory):
        self.current_dir = directory
        # 换目录时清空过滤：搜索是「在眼前这一层里找」，留着上一个目录的
        # 关键词会让新目录一进去就少一半东西，而用户看不出为什么。
        self.search_text = ""
        if self.search_box is not None:
            self.search_box.text = ""
        self.dir_children = []
        children = util.children_of(self.all_entries, directory)
        for child in children:
            row = dict(child)
            row["display"] = child["path"]
            self.dir_children.append(row)
        self.apply_filter()
        self.list.selected = -1
        self.list.notify()
        # 换目录本来就要把树选中挪到这一层，所以这一段一律静音：树若真的
        # 收到回调只会再 navigate 一次，那是纯回声。
        echo = self.selection_echo
        self.selection_echo = True
        self.sync_tree_selection()
        self.selection_echo = echo
        self.refresh_buttons()
        self.win.layout()

    def apply_filter(self):
        """按 `search_text` 过滤当前目录的子项，结果放进 `self.rows`。"""
        needle = entries.lower(self.search_text)
        self.rows = []
        for row in self.dir_children:
            if needle == "" or entries.lower(row["display"]).find(needle) >= 0:
                self.rows.append(row)
        self.set_status(util.format_count(len(self.rows)))

    def on_search(self, event):
        """搜索框内容变化：重新过滤当前层。

        ── 参数是**字符串**，不是列表 ──

        `ui` 的 `Input.on_input` 由 `input.cpp` 触发，那里的调用是
        `onInput(Value(text))`——一个字符串值。早先这里按 `event[0]` 取，
        对字符串取下标拿到的**是第一个字符**：输入 `apple` 过滤词变成 `a`，
        输入中文更糟，取到的是半个 UTF-8 字节，一个名字都匹配不上。

        用户报的是「搜索框失效」：中文搜什么都是空结果，英文只剩首字母
        生效。判据必须落在**多字符输入**上——只测一个字符时两种写法
        结果相同，看不出这个缺陷。

        `event is None` 是探针直接调它时的形状，那时读控件的当前文本。
        """
        if event is None:
            self.search_text = self.search_box.text
        else:
            self.search_text = event
        self.apply_filter()
        self.list.selected = -1
        self.list.notify()
        self.win.layout()

    def package_title(self):
        if self.archive_path is None:
            return "爱压"
        return util.archive_name(self.archive_path.replace("\\", "/"))

    # ── 打开 ──

    def on_open(self, event):
        """首页「打开压缩包...」：弹系统文件选择框。

        ── 为什么不再靠命令行参数 ──
        那条路是「拖到 exe 上」与「打开方式」的入口，它由 `perform_pending`
        处理。而按钮本身是用户明确说「我要现在选一个」——那时没有任何路径
        可给，只能用系统对话框问一次。
        """
        if shared.dialog_open(self):
            return
        import os.filedialog as filedialog
        path = filedialog.open("打开压缩包", shared.ARCHIVE_FILTERS, "", False)
        if path is None:
            # 取消不是错误，状态栏也不需要说一句「你取消了」——
            # 用户自己按的取消，他最清楚。
            return
        self.open_path(path)

    def open_path(self, path):
        """打开一个压缩包。成功返回 True。

        ── 内核按内容识别，不看扩展名 ──
        `aizip_open` 会把所有 handler 都试一遍，所以改过名的 zip（甚至没有
        扩展名）也能打开。这比「只看后缀」正确：后缀是用户随手可以改的，
        文件开头那几个字节才是它到底是什么。

        ── 为什么还要求「有格式名」 ──
        7-Zip 里有一批 handler 是**分析器**而非归档格式（PE、PNG、FAT 这类）。
        它们会把任意一个可执行文件或图片「成功打开」成一个单条目虚拟包，于是
        「双击一个 exe，爱压说打开成功、里面只有一个 exe」——用户要的是判断
        「这是不是压缩包」，而分析器对这个问题的回答永远是「是」。

        判据是 `format_name()`：真实归档格式都有名字（ZIP / 7Z / TAR…），
        分析器没有（见 z7api.cpp 的 `FormatNameFromClsid`）。这不完美——它
        依赖那张名字表，漏一个新格式会让它被当成「打不开」——但比放行一切
        分析器安全得多，而且漏掉的表现是明确提示，不是错误地打开一个假包。
        """
        self.close_archive()
        archive = self.kernel.open(path, "")
        if archive is None:
            self.set_status("打开失败：" + self.kernel.error())
            return False
        if archive.format_name() == "":
            # 命中的是分析器，不是一个真的归档。当成「不是压缩文件」处理。
            archive.close()
            self.set_status("这不是压缩文件")
            return False

        self.archive = archive
        self.archive_path = path
        # 两份条目表：
        #   raw_entries  —— 包内原始路径（`editfiles/a.txt`），编辑与导出用它
        #   all_entries  —— 剥掉公共顶层目录之后（`a.txt`），界面列目录用它
        #
        # ── 为什么必须分开 ──
        # 显示时剥掉公共顶层是「用户不该看到多余的一层」，但编辑与导出必须
        # 按**真实路径**做：镜像目录里的落盘路径、重打包喂给内核的路径，都是
        # 包内原始路径。用剥离后的路径去解压会得到一个只存在于想象中的目录。
        raw = archive.entries()
        self.raw_entries = raw
        top_dir, entries = util.strip_top_dir(raw)
        # 剥离掉的公共顶层目录名。编辑时要把界面的相对路径加回它——
        # 镜像与导出按真实路径做，而界面显示的是剥过的。
        self.top_prefix = "" if top_dir == "" else top_dir + "/"
        self.all_entries = entries

        self.set_browsing(True)
        self.update_title()
        self.refresh_tree()
        self.navigate("")
        self.set_status(archive.format_name() + " · " + util.format_count(archive.count()))
        self.win.layout()
        return True

    def set_browsing(self, browsing):
        """在「首页」与「浏览包」之间切换。

        ── 工具栏和面包屑在首页要隐藏 ──
        原版 `refreshStage()` 里明确写了这一点：没有打开包时那些按钮全是
        灰的（提取、删除、导出都无对象），面包屑也没有路径可显示。留着它们
        只会让首页多一排看得见、点不动的灰块。状态栏留下——它显示「就绪」
        这类现状说明。

        ── 标题栏高度要跟着工具栏走 ──
        浏览态里标题栏是「标题行 36 + 工具栏 52」= 88px，那样整条都是拖动区
        与按钮区。首页没有工具栏，88px 就会在标题下面多出一块纯白空白——
        看起来像「标题栏做高了」。所以两种状态各给一个高度。
        """
        self.home_pane.visible = browsing == False
        self.browse_pane.visible = browsing
        self.toolbar.visible = browsing
        if self.title_bar is not None:
            self.title_bar.height = shared.TITLE_BAR_HEIGHT_BROWSING if browsing \
                else shared.TITLE_BAR_HEIGHT_HOME
            self.win.layout()
        # 首页与浏览态的按钮可用性完全不同（没有包时几乎全灰）。放在这里
        # 而不是每个调用点各写一遍：`set_browsing` 是两种状态的唯一汇合点。
        self.refresh_buttons()

    def update_title(self):
        """窗口标题：原版是 `<包名> - 爱压`，首页是 `爱压`。

        ── 为什么包名在前 ──
        任务栏上挤着十几个窗口时，用户扫的是每一段的开头。包名是这一段里
        唯一有区别的信息，程序名对每个窗口都一样——放前面才看得见。
        """
        if self.title is None:
            return
        if self.archive_path is None:
            self.title.text = "爱压"
            return
        self.title.text = self.package_title() + " - 爱压"

    def close_archive(self):
        if self.archive is not None:
            self.archive.close()
            self.archive = None
        self.archive_path = None
        self.all_entries = []
        self.raw_entries = []
        self.top_prefix = ""
        self.mirror = None
        self.rows = []
        self.current_dir = ""
        self.tree_items = []
        self.tree_paths = []
        self.tree_is_dir = []
        self.tree_sizes = []
        self.set_browsing(False)
        self.update_title()

    # ── 压缩 / 解压 ──
