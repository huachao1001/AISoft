"""文件读取任务池、音频变化与异步结果应用。"""

import os
import os.path
import threading

from src.file_helpers import _file_ext, _read_file_tree_worker



class FileIO:
    """文件读取任务池、音频变化与异步结果应用。"""

    def __init__(self, app):
        self.app = app

    def on_audio_change(self, ev):
        node = self.app.current_file
        if node is None or node.get("media") != "audio":
            return
        if _file_ext(node.get("name", "")).lower() != "pcm":
            return
        channels = int(self.app.audio_player.pcm_channels)
        rate = int(self.app.audio_player.pcm_sample_rate)
        if (int(node.get("pcm_channels", 1)) == channels and
                int(node.get("pcm_sample_rate", 16000)) == rate):
            return
        old_path = str(node.get("play_path", ""))
        node["pcm_channels"] = channels
        node["pcm_sample_rate"] = rate
        node["wave_data"] = None
        node["wave_failed"] = False
        node["play_path"] = ""
        node["wave_generation"] = -1
        node["wave_key"] = ""
        size = self.app.design_client_size()
        self.app.file_editor._sync_code_editor(size[0], size[1])
        self.app.win.layout()
        self.app.win.invalidate()
        if old_path:
            try:
                os.remove(old_path)
            except Exception:
                pass

    def _start_async_file_read(self, node):
        mode = self.app.file_mode
        if mode == "auto" or mode in node or node.get(mode + "_loading", False):
            return
        git_kind = node.get("git_kind", "")
        changed = git_kind in ["M", "A", "D", "R", "U", "!"]
        # 小文件且没有 Git 变更时直接读取，避免线程池在原生窗口刚切换时出现首个结果延迟。
        # 有变更的文件需要查询 Git 差异，放到后台任务避免阻塞界面。
        if "change" not in node and not changed and node.get("size", 0) <= 256 * 1024:
            self._apply_file_read_result(
                _read_file_tree_worker(node["path"], node["generation"], mode,
                                       node["supported"], node["size"]))
            return
        node[mode + "_loading"] = True
        if "change" in node:
            change = node["change"]
            task = threading.start("_read_change_worker", node["path"],
                                   node["generation"], change["base"], change["target"],
                                   node["size"])
        elif changed:
            task = threading.start("_read_file_worker", node["path"],
                                   node["generation"], mode, node["supported"],
                                   node["size"], git_kind)
        else:
            task = threading.start(
                "_read_file_tree_worker", node["path"], node["generation"],
                mode, node["supported"], node["size"])
        if not task:
            node[mode + "_loading"] = False
            return
        self._watch_file_task()

    def _watch_file_task(self):
        self.app.file_read_inflight = self.app.file_read_inflight + 1
        if not self.app.file_read_polling:
            self.app.file_read_polling = True
            self.app.win.after(30, self._poll_file_read)

    def _poll_file_read(self, ev):
        while True:
            result = threading.poll()
            if result is None:
                break
            if self.app.file_read_inflight > 0:
                self.app.file_read_inflight = self.app.file_read_inflight - 1
            self._apply_file_read_result(result)
        if self.app.file_read_inflight > 0:
            self.app.win.after(60, self._poll_file_read)
        else:
            self.app.file_read_polling = False

    def _apply_file_read_result(self, result):
        if not isinstance(result, list):
            return
        if len(result) == 3 and result[0] == "tree":
            self.app.file_tree_panel._apply_tree_status(result)
            return
        if len(result) == 5 and result[0] == "history":
            self.app.chat_history._apply_history_page(result)
            return
        if len(result) == 6 and result[0] == "audio_wave":
            node = self.app.current_file
            if (node is not None and
                    str(node.get("path", "")) == str(result[2]) and
                    str(node.get("wave_key", "")) == str(result[5])):
                old_path = str(node.get("play_path", ""))
                new_path = str(result[4]) if result[4] is not None else ""
                node["wave_data"] = result[3]
                node["wave_failed"] = result[3] is None
                node["play_path"] = new_path
                size = self.app.design_client_size()
                self.app.file_editor._sync_code_editor(size[0], size[1])
                self.app.win.layout()
                self.app.win.invalidate()
                if old_path and old_path != new_path:
                    try:
                        os.remove(old_path)
                    except Exception:
                        pass
            return
        node = self.app.current_file
        if (len(result) != 6 or result[0] != "file" or node is None or
                node["generation"] != result[1]):
            return
        mode = result[2]
        node[mode + "_loading"] = False
        if result[3] is not None:
            node[mode] = result[3]
            node["git_before"] = result[4]
            node["ranges"] = result[5]
        if self.app.file_mode != mode or self.app.nav_mode not in ["files", "git"]:
            return
        size = self.app.design_client_size()
        self.app.file_editor._sync_code_editor(size[0], size[1])
        self.app.win.layout()
        self.app.win.invalidate()
