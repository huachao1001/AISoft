"""文件树右键菜单与重命名/删除操作混入类。"""

import os

import ui
import src.codex_data as codex_data
from src.common import _px


class _TreeActionExtras:
    def on_tree_right_click(self, ev):
        if self.nav_mode != "files":
            return
        index = int(ev[0])
        row = self.file_model.row(index)
        if row is None:
            return
        pos = self.design_pos([ev[1], ev[2]])
        size = self.design_client_size()
        popup = self.tree_menu.find("treeContextPopup")
        width = 188
        height = 128
        x = max(4, min(pos[0], size[0] - 4 - width))
        y = max(36, min(pos[1], size[1] - 4 - height))
        popup.x = _px(x)
        popup.y = _px(y)
        self.tree_menu_target = index
        self.tree_menu.visible = True
        self.win.layout()
        self.win.invalidate()

    def close_tree_menu(self, ev):
        if self.tree_menu.visible:
            self.tree_menu.visible = False
            self.tree_menu_target = -1
            self.win.invalidate()

    def _tree_menu_row(self):
        if self.tree_menu_target < 0:
            return None
        return self.file_model.row(self.tree_menu_target)

    def on_tree_menu_open(self, ev):
        index = self.tree_menu_target
        row = self._tree_menu_row()
        self.close_tree_menu(None)
        if row is None:
            return
        if row["dir"]:
            self.file_tree.toggle(index)
        else:
            self.open_file(self._load_file_node(row))

    def on_tree_menu_reveal(self, ev):
        row = self._tree_menu_row()
        self.close_tree_menu(None)
        if row is None:
            return
        path = row["path"]
        if not os.path.exists(path):
            self.show_toast("文件或目录不存在")
            return
        if not os.launch("explorer.exe", '/select,"' + path + '"'):
            self.show_toast("无法打开资源管理器")

    def on_tree_menu_rename(self, ev):
        row = self._tree_menu_row()
        self.close_tree_menu(None)
        if row is None or self.tree_dialog is not None:
            return
        path = row["path"]
        if not os.path.exists(path):
            self.show_toast("文件或目录不存在")
            return
        content = ui.load("layouts/rename_dialog")
        input_view = content.find("renameInput")
        input_view.text = os.path.basename(path)
        input_view.on_submit = self.confirm_tree_rename
        content.find("cancel").on_click = self.cancel_tree_dialog
        content.find("confirm").on_click = self.confirm_tree_rename
        dialog = ui.window("重命名")
        if self.app_icon is not None:
            dialog.icon = self.app_icon
        dialog.owner = self.win
        dialog.width = 420
        dialog.height = 168
        dialog.center_on_screen = True
        dialog.resizable = False
        dialog.maximizable = False
        dialog.set_content(content)
        dialog.key = self.on_tree_dialog_key
        dialog.close = self.cancel_tree_dialog
        if not dialog.present():
            self.show_toast("无法打开重命名窗口")
            return
        self.tree_dialog = dialog
        self.tree_dialog_action = "rename"
        self.tree_dialog_target = path
        self.tree_dialog_input = input_view
        self.win.enabled = False

    def on_tree_menu_delete(self, ev):
        row = self._tree_menu_row()
        self.close_tree_menu(None)
        if row is None or self.tree_dialog is not None:
            return
        path = row["path"]
        if not os.path.exists(path):
            self.show_toast("文件或目录不存在")
            return
        content = ui.load("layouts/delete_confirm")
        content.find("question").text = "确认删除“" + os.path.basename(path) + "”？"
        content.find("target").text = path
        content.find("cancel").on_click = self.cancel_tree_dialog
        content.find("confirm").on_click = self.confirm_tree_delete
        dialog = ui.window("删除")
        if self.app_icon is not None:
            dialog.icon = self.app_icon
        dialog.owner = self.win
        dialog.width = 420
        dialog.height = 168
        dialog.center_on_screen = True
        dialog.resizable = False
        dialog.maximizable = False
        dialog.set_content(content)
        dialog.key = self.on_tree_dialog_key
        dialog.close = self.cancel_tree_dialog
        if not dialog.present():
            self.show_toast("无法打开删除确认窗口")
            return
        self.tree_dialog = dialog
        self.tree_dialog_action = "delete"
        self.tree_dialog_target = path
        self.tree_dialog_input = None
        self.win.enabled = False

    def on_tree_dialog_key(self, ev):
        if ev[0] == "Escape":
            self.cancel_tree_dialog(ev)
        elif ev[0] == "Return":
            if self.tree_dialog_action == "rename":
                self.confirm_tree_rename(ev)
            else:
                self.confirm_tree_delete(ev)

    def cancel_tree_dialog(self, ev):
        dialog = self.tree_dialog
        if dialog is not None:
            self.tree_dialog = None
            self.tree_dialog_action = ""
            self.tree_dialog_target = ""
            self.tree_dialog_input = None
            self.win.enabled = True
            dialog.close()
            self.win.invalidate()

    def confirm_tree_rename(self, ev):
        dialog = self.tree_dialog
        if dialog is None:
            return
        path = self.tree_dialog_target
        new_name = self.tree_dialog_input.text.strip() if self.tree_dialog_input is not None else ""
        self.cancel_tree_dialog(ev)
        if not os.path.exists(path):
            self.show_toast("文件或目录不存在")
            return
        if (new_name == "" or new_name == "." or new_name == ".." or
                "/" in new_name or "\\" in new_name or "\x00" in new_name):
            self.show_toast("请输入有效的名称")
            return
        target = os.path.join(os.path.dirname(path), new_name)
        if target == path:
            return
        if os.path.exists(target):
            self.show_toast("同名文件或目录已存在")
            return
        ok = False
        try:
            ok = os.rename(path, target)
        except Exception:
            ok = False
        if not ok:
            self.show_toast("重命名失败")
            return
        self._after_tree_fs_change(path, target, "已重命名")

    def confirm_tree_delete(self, ev):
        dialog = self.tree_dialog
        if dialog is None:
            return
        path = self.tree_dialog_target
        self.cancel_tree_dialog(ev)
        if not os.path.exists(path):
            self.show_toast("文件或目录不存在")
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
            self.show_toast("删除失败")
            return
        self._after_tree_fs_change(path, "", "已删除")

    def _after_tree_fs_change(self, old_path, new_path, message):
        prefix = old_path + "\\"
        prefix_alt = old_path + "/"
        if self.current_file is not None:
            current = str(self.current_file.get("path", ""))
            under_old = (current == old_path or current.startswith(prefix) or
                         current.startswith(prefix_alt))
            if new_path == "" and under_old:
                self.current_file = None
                self.editor_key = ""
            elif new_path != "" and current == old_path:
                self.current_file = None
                self.editor_key = ""
        self.file_model.refresh_disk()
        self._sync_file_tree()
        self.file_tree.notify()
        self.file_tree.selected = -1
        self._refresh_tree_status()
        try:
            self.scm.notify_external_change()
        except Exception:
            pass
        size = self.design_client_size()
        self._sync_code_editor(size[0], size[1])
        self.win.layout()
        self.win.invalidate()
        self.show_toast(message)
