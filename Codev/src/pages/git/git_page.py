"""Git 源代码管理页交互（变更列表由 source_control 驱动）。"""

import os



class GitPage:
    """Git 源代码管理页交互（变更列表由 source_control 驱动）。"""

    def __init__(self, app):
        self.app = app

    def on_git_write(self):
        if self.app.nav_mode == "files":
            self.app.file_tree_panel._refresh_tree_status()

    def open_change(self, repo, change, cached):
        if self.app.nav_mode != "git":
            return
        if change is None:
            self.app.current_file = None
            self.app.editor_key = ""
            self.app.file_tips.hide_file_tip()
            size = self.app.design_client_size()
            self.app.file_editor._sync_code_editor(size[0], size[1])
            self.app.win.layout()
            self.app.win.invalidate()
            return
        path = os.path.join(repo, change["path"])
        node = self.app.file_tree_panel._load_file_node({"label": os.path.basename(path), "path": path})
        # 版本管理只读取指定的 Git 版本。无扩展名的文本同样可比较，
        # 二进制和超限文件留在提示页，避免退回磁盘路径而展示错误的版本。
        if node.get("media", "") == "":
            node["supported"] = True
        node["change"] = change
        node["cached"] = cached
        node["deleted"] = change["kind"] == "D"
        node["left_label"] = "暂存区"
        if cached:
            node["left_label"] = "HEAD"
        elif change["kind"] == "!":
            node["left_label"] = "当前分支"
        if not change["base"]:
            node["left_label"] = "新增文件"
        node["right_label"] = "已暂存" if cached else "工作区"
        if node["deleted"]:
            node["right_label"] += " · 已删除"
        if change["original"]:
            node["left_label"] += " · " + change["original"]
        self.app.file_tree_panel.open_file(node)
