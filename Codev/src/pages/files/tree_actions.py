"""文件树右键菜单、重命名与删除对话框操作。"""

import os

import ui

import src.codex_data as codex_data


class TreeActions:
    """文件树右键菜单、重命名与删除对话框操作。"""

    def __init__(self, app):
        self.app = app

    def on_tree_right_click(self, ev):
        if self.app.nav_mode != "files":
            return
        index = int(ev[0])
        row = self.app.file_model.row(index)
        if row is None:
            return
        pos = self.app.design_pos([ev[1], ev[2]])
        size = self.app.design_client_size()
        self.app.tree_menu_target = index
        self.app.popups.show_anchored(self.app.tree_menu, "treeContextPopup",
                                  pos[0], pos[1], size[0], size[1], 188, 128)

    def close_tree_menu(self, ev):
        if self.app.tree_menu.visible:
            self.app.tree_menu_target = -1
            self.app.popups.hide(self.app.tree_menu)

    def _tree_menu_row(self):
        if self.app.tree_menu_target < 0:
            return None
        return self.app.file_model.row(self.app.tree_menu_target)

    def on_tree_menu_open(self, ev):
        index = self.app.tree_menu_target
        row = self._tree_menu_row()
        self.close_tree_menu(None)
        if row is None:
            return
        if row["dir"]:
            self.app.file_tree.toggle(index)
        else:
            self.app.file_tree_panel.open_file(self.app.file_tree_panel._load_file_node(row))

    def on_tree_menu_reveal(self, ev):
        row = self._tree_menu_row()
        self.close_tree_menu(None)
        if row is None:
            return
        path = row["path"]
        if not os.path.exists(path):
            self.app.show_toast("文件或目录不存在")
            return
        if not os.launch("explorer.exe", '/select,"' + path + '"'):
            self.app.show_toast("无法打开资源管理器")

    def on_tree_menu_rename(self, ev):
        row = self._tree_menu_row()
        self.close_tree_menu(None)
        if row is None or self.app.tree_dialog is not None:
            return
        path = row["path"]
        if not os.path.exists(path):
            self.app.show_toast("文件或目录不存在")
            return
        content = ui.load("layouts/rename_dialog")
        input_view = content.find("renameInput")
        input_view.text = os.path.basename(path)
        input_view.on_submit = self.confirm_tree_rename
        content.find("cancel").on_click = self.cancel_tree_dialog
        content.find("confirm").on_click = self.confirm_tree_rename
        dialog = self.app.dialogs.present("重命名", content, 420, 168,
                                      self.on_tree_dialog_key,
                                      self.cancel_tree_dialog)
        if dialog is None:
            self.app.show_toast("无法打开重命名窗口")
            return
        self.app.tree_dialog = dialog
        self.app.tree_dialog_action = "rename"
        self.app.tree_dialog_target = path
        self.app.tree_dialog_input = input_view
        self.app.win.enabled = False

    def on_tree_menu_delete(self, ev):
        row = self._tree_menu_row()
        self.close_tree_menu(None)
        if row is None or self.app.tree_dialog is not None:
            return
        path = row["path"]
        if not os.path.exists(path):
            self.app.show_toast("文件或目录不存在")
            return
        content = ui.load("layouts/delete_confirm")
        content.find("question").text = "确认删除“" + os.path.basename(path) + "”？"
        content.find("target").text = path
        content.find("cancel").on_click = self.cancel_tree_dialog
        content.find("confirm").on_click = self.confirm_tree_delete
        dialog = self.app.dialogs.present("删除", content, 420, 168,
                                      self.on_tree_dialog_key,
                                      self.cancel_tree_dialog)
        if dialog is None:
            self.app.show_toast("无法打开删除确认窗口")
            return
        self.app.tree_dialog = dialog
        self.app.tree_dialog_action = "delete"
        self.app.tree_dialog_target = path
        self.app.tree_dialog_input = None
        self.app.win.enabled = False

    def on_tree_dialog_key(self, ev):
        if ev[0] == "Escape":
            self.cancel_tree_dialog(ev)
        elif ev[0] == "Return":
            if self.app.tree_dialog_action == "rename":
                self.confirm_tree_rename(ev)
            else:
                self.confirm_tree_delete(ev)

    def cancel_tree_dialog(self, ev):
        dialog = self.app.tree_dialog
        if dialog is not None:
            self.app.tree_dialog = None
            self.app.tree_dialog_action = ""
            self.app.tree_dialog_target = ""
            self.app.tree_dialog_input = None
            self.app.win.enabled = True
            dialog.close()
            self.app.win.invalidate()

    def confirm_tree_rename(self, ev):
        dialog = self.app.tree_dialog
        if dialog is None:
            return
        path = self.app.tree_dialog_target
        new_name = self.app.tree_dialog_input.text.strip() if self.app.tree_dialog_input is not None else ""
        self.cancel_tree_dialog(ev)
        if not os.path.exists(path):
            self.app.show_toast("文件或目录不存在")
            return
        if (new_name == "" or new_name == "." or new_name == ".." or
                "/" in new_name or "\\" in new_name or "\x00" in new_name):
            self.app.show_toast("请输入有效的名称")
            return
        target = os.path.join(os.path.dirname(path), new_name)
        if target == path:
            return
        if os.path.exists(target):
            self.app.show_toast("同名文件或目录已存在")
            return
        ok = False
        try:
            ok = os.rename(path, target)
        except Exception:
            ok = False
        if not ok:
            self.app.show_toast("重命名失败")
            return
        self._after_tree_fs_change(path, target, "已重命名")

    def confirm_tree_delete(self, ev):
        dialog = self.app.tree_dialog
        if dialog is None:
            return
        path = self.app.tree_dialog_target
        self.cancel_tree_dialog(ev)
        if not os.path.exists(path):
            self.app.show_toast("文件或目录不存在")
            return
        ok = False
        try:
            if os.path.isdir(path):
                codex_data.remove_tree(path)
                ok = not os.path.exists(path)
            else:
                ok = os.remove(path)
        except Exception:
            ok = False
        if not ok:
            self.app.show_toast("删除失败")
            return
        self._after_tree_fs_change(path, "", "已删除")

    def _after_tree_fs_change(self, old_path, new_path, message):
        prefix = old_path + "\\"
        prefix_alt = old_path + "/"
        if self.app.current_file is not None:
            current = str(self.app.current_file.get("path", ""))
            under_old = (current == old_path or current.startswith(prefix) or
                         current.startswith(prefix_alt))
            if new_path == "" and under_old:
                self.app.current_file = None
                self.app.editor_key = ""
            elif new_path != "" and current == old_path:
                self.app.current_file = None
                self.app.editor_key = ""
        self.app.file_model.refresh_disk()
        self.app.file_tree_panel._sync_file_tree()
        self.app.file_tree.notify()
        self.app.file_tree.selected = -1
        self.app.file_tree_panel._refresh_tree_status()
        try:
            self.app.scm.notify_external_change()
        except Exception:
            pass
        size = self.app.design_client_size()
        self.app.file_editor._sync_code_editor(size[0], size[1])
        self.app.win.layout()
        self.app.win.invalidate()
        self.app.show_toast(message)
