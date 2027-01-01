"""文件树状态、节点加载、选择与展开。"""

import os
import os.path
import threading

import agentui
import fs

import src.file_helpers as file_helpers
from src.common import AUDIO_EXTS, IMAGE_EXTS, VIDEO_EXTS



class FileTreePanel:
    """文件树状态、节点加载、选择与展开。"""

    def __init__(self, app):
        self.app = app

    def _file_tree_statuses(self):
        result = []
        for row in self.app.file_model.rows:
            result.append(self.app.file_model.git_kind(row["path"]))
        return result

    def _sync_file_tree(self):
        self.app.file_tree.items = self.app.file_model.items
        agentui.set_tree_statuses(self.app.file_tree, self._file_tree_statuses())

    def _refresh_tree_status(self):
        if self.app.closing or self.app.nav_mode != "files" or self.app.tree_busy or not self.app.file_model.root:
            return
        task = threading.start("_git_status_worker", self.app.file_model.root,
                               self.app.tree_generation)
        if task:
            self.app.tree_busy = True
            self.app.file_io._watch_file_task()

    def _on_tree_timer(self, ev):
        self.app.tree_timer = False
        self._refresh_tree_status()

    def _apply_tree_status(self, result):
        if result[1] != self.app.tree_generation:
            return
        self.app.tree_busy = False
        if self.app.closing or self.app.nav_mode != "files":
            return
        snapshot = result[2]
        if snapshot is None:
            snapshot = [{}, {}, {}]
        if self.app.file_model.apply_git(snapshot, include_missing=False):
            self._sync_file_tree()
            # TreeView 的 items 更新不会保证回收池中的可见行立即重新绑定。
            # Git 状态变更后主动通知，确保文件和目录颜色马上刷新。
            self.app.file_tree.notify()
            self.app.win.layout()
            self.app.win.invalidate()
        if result[2] is not None and not self.app.tree_timer:
            self.app.tree_timer = True
            self.app.win.after(5000, self._on_tree_timer)

    def _load_file_node(self, node):
        path = node.get("path", "")
        self.app.file_generation = self.app.file_generation + 1
        try:
            size = os.path.getsize(path)
        except Exception:
            size = 0
        kind = self.app.file_model.git_kind(path)
        label = node.get("label", "")
        display_pref = ""
        try:
            display_pref = self.app.file_view_modes.get(file_helpers._file_view_key(label), "")
        except Exception:
            display_pref = ""
        media = ("audio" if file_helpers._file_ext(label) in AUDIO_EXTS
                 else ("video" if file_helpers._file_ext(label) in VIDEO_EXTS
                       else ("image" if file_helpers._file_ext(label) in IMAGE_EXTS
                             else "")))
        deleted = kind == "D" and not os.path.isfile(path)
        supported = file_helpers._is_text_name(label)
        if not supported and media == "" and not deleted:
            if size <= 0:
                supported = True
            else:
                sample = None
                try:
                    sample = fs.read_range(path, 0, min(size, 4096))
                except Exception:
                    sample = None
                if sample is not None and file_helpers._looks_like_text(sample):
                    supported = True
        return {
            "name": label,
            "path": path,
            "dir": False,
            "size": size,
            "generation": self.app.file_generation,
            "git_kind": kind,
            "deleted": deleted,
            "supported": supported,
            "display_pref": display_pref,
            "media": media,
        }

    def on_file_tree_select(self, index):
        # 选中状态由 TreeView 自己维护，通知回收行重新绑定后才能立即更新
        # 自定义的深色选中底色和文字颜色。
        self.app.file_tree.notify()
        node = self.app.file_model.row(index)
        if node is None:
            return
        if node["dir"]:
            # 目录点击只折叠/展开，不切换右侧编辑器当前内容。
            self.app.hover = ""
            self.app.win.invalidate()
            return
        self.open_file(self._load_file_node(node))

    def open_file(self, node):
        self.app.file_tips.hide_file_tip()
        self.app.file_scroll = 0
        old_audio_temp = ""
        if self.app.current_file is not None:
            old_audio_temp = str(self.app.current_file.get("play_path", ""))
        self.app.current_file = node
        if self.app.current_file.get("media") == "audio":
            self.app.file_mode = "audio"
        elif self.app.current_file["supported"]:
            self.app.file_mode = "text"
            self.app.file_io._start_async_file_read(self.app.current_file)
        else:
            key = file_helpers._file_view_key(self.app.current_file.get("name", ""))
            pref = ""
            try:
                pref = self.app.file_view_modes.get(key, "")
            except Exception:
                pref = ""
            if pref in ["text", "hex"]:
                self.app.file_mode = pref
                self.app.file_io._start_async_file_read(self.app.current_file)
            else:
                self.app.file_mode = "auto"
        self.app.editor_key = ""
        self.app.hover = ""
        size = self.app.design_client_size()
        self.app.file_editor._sync_code_editor(size[0], size[1])
        self.app.win.layout()
        self.app.win.invalidate()
        new_audio_temp = str(self.app.current_file.get("play_path", ""))
        if old_audio_temp and old_audio_temp != new_audio_temp:
            try:
                os.remove(old_audio_temp)
            except Exception:
                pass

    def on_file_tree_expand(self, index):
        added = self.app.file_model.expand(index)
        if added > 0:
            self._sync_file_tree()
            self.app.win.layout()
            self.app.win.invalidate()
