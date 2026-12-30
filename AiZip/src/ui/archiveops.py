"""包内编辑：添加 / 删除 / 导出 / 刷新 / 目录树。

── 为什么单独一个模块 ──
这些动作的共同点是「改包里的内容」——它们要经过镜像目录（mirror）落盘、
再重新打包。与「浏览」（只看不改）是两条完全不同的数据流，混在一处时
「这个函数会不会写磁盘」要靠读实现才知道。
"""

import ui
import src.core.util as util
import os
import os.path

import src.ui.shared as shared
import src.ui.entries as entries
from src.system.startup import export_format

class ArchiveOpsMixin:
    """见模块说明。方法由 `AiZipApp` 多继承组合。"""

    def add_to_archive(self, paths):
        """拖进来的东西加进当前打开的包（只记账，导出时才重打包）。

        ── 为什么先不重打包 ──
        用户可能连续拖三批、删两个、改个名，最后才点导出。每拖一次就重压
        一遍的话，一个 1GB 的包改个名字要等三次压缩。记账让这些操作都是
        瞬时的，代价集中在导出那一刻。
        """
        import src.archive.mirror as mirror_module
        external = []
        for item in paths:
            if not mirror_module.is_stage_path(item):
                external.append(item)
        if len(external) == 0:
            self.set_status("这些内容本来就在压缩包里，不需要再添加")
            return
        paths = external
        mirror = self.ensure_mirror()
        if mirror is None:
            self.set_status("无法准备编辑环境")
            return
        # 界面给的 current_dir 是剥离后的相对路径；镜像按真实路径做。
        # 显示根目录（current_dir 为空）也要补回公共顶层目录，否则新增条目
        # 会落到包根、与界面看到的路径对不上（拖出时找不到它）。
        inner_dir = self.current_dir
        if self.top_prefix != "":
            if inner_dir == "":
                inner_dir = self.top_prefix[:len(self.top_prefix) - 1]
            else:
                inner_dir = self.top_prefix + inner_dir
        added = mirror.add_files(paths, inner_dir)
        if added == 0:
            self.set_status("没有可添加的文件")
            return
        # 显示用的条目表从镜像里重新剥一遍，与 raw 保持同步。
        self.sync_from_mirror()
        self.navigate(self.current_dir)
        self.set_status("已添加 " + str(added) + " 项（点「导出」才写入压缩包）")

    def ensure_mirror(self):
        """确保当前包有编辑镜像。返回 None 表示无法编辑。"""
        import src.archive.mirror as mirror_module
        if self.archive is None:
            return None
        if self.mirror is not None:
            return self.mirror
        mirror = mirror_module.Mirror()
        # 用**原始**条目（带公共顶层目录）：镜像目录里的落盘路径与重打包
        # 时喂给内核的路径都必须是包内真实路径。
        mirror.prepare(self.archive_path, self.raw_entries)
        self.mirror = mirror
        return mirror

    def on_add(self, event):
        """工具栏「添加」。

        ── 一个按钮，两种意图（照抄原版）──
        原版 `btnAdd` 的点击处理写得很明确：

            if (g_app.archiveMode) { addFilesToArchive(); return; }
            ShowCompressDialog(g_app.mainWnd, selectedPaths());

        也就是「在包里 → 加进去」「不在包里 → 新建压缩包」。这两件事在
        用户看来是同一个动作（「把东西放进来」），分两个按钮反而要记
        「现在在哪一页」。

        ── 路径从哪来 ──
        两条来源：拖放进来的（`pending_paths`）与点按钮现选的。前者优先
        ——用户刚拖过东西，再弹一个框问「选什么」是多余的。没有待处理
        路径时才弹系统文件对话框。
        """
        if shared.dialog_open(self):
            return
        sources = self.usable_sources(self.pending_paths)
        if len(sources) == 0:
            picked = self.pick_files()
            if picked is None:
                return
            sources = self.usable_sources(picked)
        if len(sources) == 0:
            self.set_status("没有可用的文件")
            return
        if self.archive is not None:
            self.add_to_archive(sources)
            return
        self.begin_compress(sources)

    def pick_files(self):
        """弹「选文件」对话框（可多选）。取消返回 None。

        ── 为什么与「选目录」分开 ──
        「添加」收任意文件；「添加文件夹」只收目录。把它们合成一个对话框
        是不可能的——系统没有「文件和目录一起选」的模式（这是 Win32 的
        限制，不是本库的取舍）。
        """
        import os.filedialog as filedialog
        return filedialog.open("选择要添加的文件", shared.FILE_FILTERS, "", True)

    def pick_folder(self):
        """弹「选目录」对话框。取消返回 None。"""
        import os.filedialog as filedialog
        return filedialog.folder("选择文件夹", "")

    def on_refresh(self, event):
        """重新读一遍当前包。

        ── 为什么需要它 ──
        包可能在别处被改过（另一个工具写了同名文件、网络盘上别人更新了）。
        `刷新` 是让用户「现在再看一次」的唯一入口——没有它，用户只能关掉
        再打开，而那样会丢掉当前所在的目录。

        ── 为什么先存当前目录 ──
        `open_path` 会 `close_archive` 并把 `current_dir` 清空。刷新应当
        留在原地，所以读完再把目录恢复回去。目录已不存在（被删了）时退回
        根目录——留在一条不存在的路径上会让列表永远空着，而用户看不出原因。
        """
        if shared.dialog_open(self):
            return
        if self.archive is None or self.archive_path is None:
            self.set_status("没有打开压缩包")
            return
        directory = self.current_dir
        path = self.archive_path
        if not self.open_path(path):
            return
        if directory != "" and entries.directory_exists_in(self.all_entries, directory):
            self.navigate(directory)
        self.set_status("已刷新")

    def on_extract_selected(self, event):
        """只解压选中的那一项。

        ── 与「全部解压」的差别只在范围 ──
        目标目录的选择、密码提示、进度框完全相同，所以复用 `start_extract`
        那一条路径，只是把要解的路径传进去。

        ── 目录也算「一项」 ──
        选中一个目录再提取，语义是「把它和它下面的东西一起解出来」，与原版
        一致。所以这里不需要区分文件与目录。
        """
        if self.archive is None:
            self.set_status("请先打开一个压缩包")
            return
        if shared.dialog_open(self):
            return
        index = self.list.selected
        if index < 0 or index >= len(self.rows):
            self.set_status("请先选中要提取的条目")
            return
        self.ensure_dialogs()
        default_dir = os.path.dirname(self.archive_path)
        self.extract_dialog.open(default_dir, self.start_extract_selected)

    def start_extract_selected(self, target_dir):
        """把选中项解到 target_dir。"""
        index = self.list.selected
        if index < 0 or index >= len(self.rows):
            self.set_status("选中项已失效，请重新选择")
            return
        row = self.rows[index]
        if not os.path.isdir(target_dir):
            os.makedirs(target_dir)

        # ── 要解的是**包内真实索引**，不是界面行号 ──
        #
        # 界面显示的是「剥掉公共顶层目录之后」的条目，而行号对应的是那份
        # 剥过的表。内核要的是原始条目表里的下标，所以按路径回去查一次。
        # 行里的 path 只是当前目录内的相对名，必须先拼上 current_dir。
        relative = util.archive_join_dir(self.current_dir, row["path"])
        inner = self.top_prefix + relative
        # 删除过条目之后 raw_entries 的下标与内核错位，必须查原始条目表。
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
        if real_index < 0 and not row["is_dir"]:
            self.set_status("找不到这一项在包里的位置")
            return

        # ── 选中目录时把它下面的也带上 ──
        #
        # 只传目录自己那一条会让内核解出一个空目录——用户选目录的意图是
        # 「把它和里面的东西一起拿出来」。前缀比较必须带 `/`，否则
        # `docs` 会连 `docs2` 一起匹配。有些包不写目录条目，所以目录没有
        # 自身条目（real_index < 0）时仍要收集它的子项。
        indices = []
        prefix = inner + "/"
        j = 0
        while j < len(original):
            entry = original[j]
            if j == real_index:
                indices.append(j)
            elif row["is_dir"] and entry["path"].startswith(prefix):
                indices.append(j)
            j = j + 1
        if len(indices) == 0:
            self.set_status("找不到这一项在包里的位置")
            return

        progress = self.progress_dialog
        progress.open("正在提取", self.on_extract_cancel)
        status, error = self.archive.extract(target_dir, indices, "",
                                            self.on_extract_progress)
        progress.close()
        if status == "ok":
            self.set_status("已提取 " + row["display"] + " 到 " + target_dir)
        elif status == "canceled":
            self.set_status("已取消")
        elif status == "wrong_password":
            self.pending_extract_dir = target_dir
            self.ask_extract_password(target_dir)
        else:
            self.set_status("提取失败：" + error)

    def on_add_folder(self, event):
        """把一批目录加进当前包。

        ── 与「添加」的差别 ──
        「添加」收任意文件与目录，「添加文件夹」只收目录。分开是因为原版
        把它们做成两个按钮：一次加一整个目录与加几个文件是两种意图，而
        「添加文件夹」在文件系统模式下是不可用的（那时还没有包）。

        ── 路径来源与「添加」同一套 ──
        先看有没有拖进来的目录，没有才弹系统对话框。
        """
        if self.archive is None:
            self.set_status("请先打开一个压缩包")
            return
        if shared.dialog_open(self):
            return
        folders = []
        for item in self.pending_paths:
            if os.path.isdir(item):
                folders.append(item)
        if len(folders) == 0:
            picked = self.pick_folder()
            if picked is None:
                return
            folders.append(picked)
        self.add_to_archive(folders)

    def on_tree_select(self, index):
        """左侧树里点了一项：目录进这一层，文件切到它所在的目录并选中它。

        ── 文件为什么也要切换 ──
        树里同时展示目录与文件，点中一个文件时用户的意思是「我要看这个
        文件」——右侧列表却还停在上一次的目录里，什么都没选中。那种状态
        下「删除选中」「提取选中」都是灰的，用户得自己在右边再找一遍。
        所以切到父目录并选中它，一次点击就到位。

        ── 为什么先 navigate 再选 ──
        `navigate` 会调用 `sync_tree_selection` 把树的选中移到**当前目录**
        那一行，直接把 `tree.selected` 设成文件行会被那一步覆盖。所以先让
        navigate 走完，再按下标把选中放回文件那一行。
        """
        if index < 0 or index >= len(self.tree_paths):
            return
        # 程序自己同步选中时不要再走一遍导航（见 `selection_echo`）。
        if self.selection_echo:
            return
        path = self.tree_paths[index]
        if path == "":
            self.navigate("")
            return
        if self.tree_is_dir[index]:
            self.navigate(path)
            return

        # ── 文件：切到父目录，再选中这一项 ──
        parent = util.parent_node(path)
        name = entries.base_name_of(path)
        # 从这里开始两次选中赋值都是程序驱动的，关掉回声防止互相触发。
        self.selection_echo = True
        self.navigate(parent)
        target = entries.row_index_of(self.rows, name)
        if target < 0:
            # 父目录里没有同名项（例如搜索词挡住了它）：只报状态，不选中。
            self.selection_echo = False
            self.set_status(path + "  " + util.format_size(self.tree_sizes[index]))
            return
        self.list.selected = target
        self.tree.selected = index
        self.list.notify()
        self.selection_echo = False
        self.on_select(target)

    def make_tree_row(self, index):
        return ui.load("layouts/tree_row")

    def bind_tree_row(self, view, index, item):
        """树的图标与文字。箭头与缩进由 TreeView 自己画。

        ── 先算图标再写属性 ──
        与列表的 `bind_view` 同一个坑：`ui.icon("file:")`（没有扩展名）会抛，
        而异常发生在 `label.text` 之后、`icon.icon` 之前，那一行的图标就会
        停在**上一次复用的那个**——树里看到的是「文件带着别的目录的图标」。
        """
        label = view.find("treeName")
        icon = view.find("treeIcon")
        # 根是「包名（根目录）」，与原版一样用应用图标；目录用 folder，
        # 文件按扩展名问 shell 要关联图标。
        row_icon = ui.icon("folder")
        if index >= 0 and index < len(self.tree_paths):
            if self.tree_paths[index] == "":
                row_icon = ui.icon("aizip.ico")
            elif self.tree_is_dir[index]:
                row_icon = ui.icon("folder")
            else:
                ext = entries.extension_of(self.tree_paths[index])
                if ext == "":
                    row_icon = ui.icon("document")
                else:
                    row_icon = ui.icon("file:" + ext)
        label.text = item
        icon.icon = row_icon

    def refresh_tree(self):
        """重建树：一次性铺满全部目录与文件。

        ── 为什么不用懒加载 ──
        `TreeView` 判断「有子节点」有两条路：下一行更深（子行已在数据里），
        或目录标记后缀（还没加载）。目录名不带尾斜杠时只剩第一条，而懒加载
        的子行还没插入，于是每个目录都被判成「没有孩子」——箭头不画、点不
        开。包内条目数量有限（不像真实文件系统可能上万个），一次铺满既简单
        又准确。
        """
        self.tree_items = []
        self.tree_paths = []
        self.tree_is_dir = []
        self.tree_sizes = []
        if self.archive is None:
            self.tree.items = []
            return

        # 根节点：包名（根目录），与原版一致。
        self.tree_items.append(self.package_title() + "（根目录）")
        self.tree_paths.append("")
        self.tree_is_dir.append(True)
        self.tree_sizes.append(0)

        entries.collect_tree(self.all_entries, "", 1,
                     self.tree_items, self.tree_paths,
                     self.tree_is_dir, self.tree_sizes)

        self.tree.items = self.tree_items
        # ── 根默认展开 ──
        # `TreeView` 的 `items` 到达后每一行都是折叠的，于是刚打开包时树里
        # 只有一行「包名（根目录）」，第一层要手动点箭头才出来——而原版
        # 一打开就是展开的。`expanded = True` 只展开**子项已在数据里**的行
        # （见 expandAll），整棵树已铺满，所以这对每一层都成立。
        self.tree.expanded = True

    def sync_tree_selection(self):
        """把树的选中同步到当前目录（整棵树已铺满，只需查下标）。"""
        self.select_tree_path(self.current_dir)

    def on_delete(self, event):
        """删掉选中的条目（只记账）。"""
        if shared.dialog_open(self):
            return
        index = self.list.selected
        if index < 0 or index >= len(self.rows):
            self.set_status("请先选中要删除的条目")
            return
        row = self.rows[index]
        mirror = self.ensure_mirror()
        if mirror is None:
            self.set_status("无法准备编辑环境")
            return
        # 界面的 row["path"] 是剥离后、当前目录内的相对名；拼上当前目录与
        # 公共顶层前缀才是包内真实路径。
        inner = self.top_prefix + util.archive_join_dir(self.current_dir, row["path"])
        removed = mirror.delete([inner])
        if removed == 0:
            self.set_status("没有删掉任何东西")
            return
        self.sync_from_mirror()
        self.navigate(self.current_dir)
        self.set_status("已删除 " + str(removed) + " 项（点「导出」才写入压缩包）")

    def sync_from_mirror(self):
        """把镜像的条目表同步回界面那两份表。

        ── 为什么三份表要一起更新 ──
        `raw_entries` 给编辑用、`all_entries` 给显示用。只更新一份的症状是
        「删掉的行还在列表里」或者「导出时那份又被删了一次」。
        """
        if self.mirror is None:
            return
        self.raw_entries = self.mirror.entries
        top_dir, entries = util.strip_top_dir(self.raw_entries)
        self.all_entries = entries
        # 公共顶层目录可能因为增删而改变（例如把唯一的顶层目录删空），
        # 不跟着更新的话后续按 `top_prefix + 路径` 查原始条目会全部错位。
        self.top_prefix = "" if top_dir == "" else top_dir + "/"
        # 增删目录会改变树的形状，所以要跟着重建。
        self.refresh_tree()

    def on_export(self, event):
        """把改动写进一个新包，不动原文件。

        ── 为什么不覆盖原包 ──
        覆盖是破坏性的：写到一半崩溃就两头都没了。所以导出到一个新文件，
        用户确认无误之后自己决定要不要替换原包。

        ── 为什么先问保存位置再准备镜像 ──
        准备镜像要把整个包解一遍（大包要几秒）。用户按取消时那几秒就白费
        了，而且弹框期间他还看不见任何进度。所以顺序是「先确定写哪」再
        「准备内容」。
        """
        if self.mirror is None or not self.mirror.dirty:
            self.set_status("没有需要导出的改动")
            return
        if shared.dialog_open(self):
            return
        if not self.mirror.ensure_directory():
            self.set_status("无法创建镜像目录")
            return

        target = self.export_target()
        if target is None:
            # 用户在保存框里按了取消：不动原包，也不弹任何进度框。
            self.set_status("已取消导出")
            return

        self.ensure_dialogs()
        progress = self.progress_dialog
        # 先把「原包里还有的条目」解到镜像目录，导出时按它重打包。
        progress.open("正在准备编辑环境", None)
        status, error = self.archive.extract(self.mirror.directory, None, "",
                                            self.on_extract_progress)
        progress.close()
        if status != "ok":
            self.set_status("准备编辑环境失败：" + error)
            return

        sources = self.mirror.source_paths()
        if len(sources) == 0:
            self.set_status("没有可导出的内容")
            return

        session = self.kernel.compress_begin(sources, target, "")
        if session is None:
            self.set_status("无法开始导出：" + self.kernel.error())
            return
        session.set_level(5)
        session.set_format(export_format(self.archive_path))
        progress.open("正在导出", session.cancel)
        self.pump_compress(session, target)

    def export_target(self):
        """导出到哪：问用户一次，默认建议原包旁边的 `-export` 文件。

        ── 为什么要弹框而不是静默挑一个名字 ──
        导出是一个**交付动作**：用户拿走这个文件是要用它的（发给别人、
        上传、替换原包）。名字与位置由他决定，程序猜出来的 `-export`
        只适合当默认值。

        ── 取消表示不导出 ──
        返回 None 时 `on_export` 直接结束，一个字节都不写。
        """
        import os.filedialog as filedialog
        import src.core.launch as launch
        normalized = self.archive_path.replace("\\", "/")
        parent = launch.parent_dir(normalized)
        stem = launch.file_stem(normalized)
        ext = launch.extension(normalized)
        # 第二个参数是「文件名框里先填什么」，不是完整路径——写成完整路径时
        # 系统会把整串塞进文件名框，用户得先删掉目录部分。
        suggested = stem + "-export" + ext
        filters = ("压缩包", "*" + ext, "所有文件", "*.*")
        return filedialog.save("导出压缩包", filters, parent, suggested)

    # ── 导航 ──
