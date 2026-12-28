"""把包内条目拖出到资源管理器（自动解压到落地目录）。

── 为什么要先落地 ──
资源管理器只认磁盘上的真实路径（OLE 拖放里的 `CF_HDROP`），包内条目没有
磁盘路径，所以先把选中项解到预览目录，再把落地路径交给系统。拖到哪个目录
就等于解压到那里。

── 为什么用预览目录而不是编辑镜像 ──
镜像目录是「用户的编辑」，导出时按它重打包；拖出去看一眼/拿走一份不该让
包变成已修改。预览目录本来就是双击打开包内文件用的临时落地，两者都是只读
视图。

── 为什么新增条目直接拖源路径 ──
镜像里新增条目只记了 `source` 指向的磁盘文件（不复制），拖出它直接给源
路径即可，也保证拿到的是当前看到的那一份。
"""

import os
import os.path

import src.archive.mirror as mirror_module
import src.core.util as util
import src.ui.shared as shared


class DragOutMixin:
    """见模块说明。方法由 `AiZipApp` 多继承组合。"""

    def on_row_drag_start(self, row):
        """列表行开始拖出：返回要交给系统的磁盘路径列表。

        `drag_enabled` 是给自动化测试留的开关（与 `open_with_enabled` 同一条
        理由）：关掉后仍走完整的解压与路径准备，但不把鼠标交给系统 OLE——
        否则测试进程会卡在 `DoDragDrop` 里等人松手。
        """
        paths = self.prepare_drag_paths(row)
        if not self.drag_enabled:
            self.last_drag_paths = paths
            return []
        return paths

    def prepare_drag_paths(self, row):
        """把当前层第 row 项准备成可拖拽的真实磁盘路径。失败返回空列表。"""
        if self.archive is None or row < 0 or row >= len(self.rows):
            return []
        if shared.dialog_open(self):
            return []
        item = self.rows[row]
        relative = util.archive_join_dir(self.current_dir, item["path"])
        inner = self.top_prefix + relative

        # 当前（含未导出改动）的条目表用来判断是不是新增条目（带 source）。
        entry_index = find_raw_entry(self.raw_entries, inner)
        if entry_index >= 0:
            source = self.raw_entries[entry_index].get("source", "")
            if source != "":
                if os.path.exists(source):
                    return [source]
                self.set_status("源文件已经不存在：" + source)
                return []

        # 从内核取条目必须按**原始条目表**的下标：删除过条目之后 raw_entries
        # 的行号已经与内核里的下标错位，直接拿它会把别的条目解出来。
        original = self.raw_entries
        if self.mirror is not None:
            original = self.mirror.original
        if item["is_dir"]:
            indices = collect_dir_indices(original, inner)
        else:
            original_index = find_raw_entry(original, inner)
            indices = [] if original_index < 0 else [original_index]
        if len(indices) == 0:
            self.set_status("找不到这一项在包里的位置")
            return []

        landing = mirror_module.preview_dir_for(self.archive_path)
        if landing == "":
            self.set_status("无法准备临时目录")
            return []
        if not os.path.isdir(landing):
            os.makedirs(landing)

        total_size = 0
        for index in indices:
            total_size = total_size + original[index]["size"]
        if total_size > shared.LARGE_FILE_BYTES:
            self.ensure_dialogs()
            progress = self.progress_dialog
            progress.open("正在准备拖出", None)
            self.win.layout()
            status, error = self.archive.extract(landing, indices, "",
                                                 self.on_extract_progress)
            progress.close()
        else:
            self.set_status("正在准备拖出 " + item["display"] + "…")
            status, error = self.archive.extract(landing, indices, "", None)
        if status == "wrong_password":
            self.ask_extract_password(landing)
            return []
        if status != "ok":
            self.set_status("拖出失败：" + error)
            return []

        disk = os.path.join(landing, inner.replace("/", "\\"))
        if not os.path.exists(disk):
            self.set_status("拖出失败：找不到落地文件 " + disk)
            return []
        self.set_status("拖出 " + item["display"])
        return [disk]


def find_raw_entry(raw_entries, inner):
    """按包内真实路径找原始条目下标；找不到返回 -1。

    目录条目可能带尾斜杠（`sub/`），显示用的路径不带——两种都算命中。
    """
    i = 0
    while i < len(raw_entries):
        path = raw_entries[i]["path"]
        if path == inner or path == inner + "/":
            return i
        i = i + 1
    return -1


def collect_dir_indices(raw_entries, inner):
    """目录要连它下面所有成员一起解：只给目录自己那一条只会得到空目录。"""
    indices = []
    prefix = inner + "/"
    j = 0
    while j < len(raw_entries):
        path = raw_entries[j]["path"]
        if path == inner or path == inner + "/" or path.startswith(prefix):
            indices.append(j)
        j = j + 1
    return indices
