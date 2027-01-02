"""项目拖放确认弹窗与添加流程。"""

import ui

from src.common import _char_width
from src.theme import _project_paths



class ProjectDrop:
    """项目拖放确认弹窗与添加流程。"""

    def __init__(self, app):
        self.app = app

    def on_project_drop(self, paths):
        if self.app.project_dialog is not None or self.app.closing:
            return
        if self.app.nav_mode == "remote":
            self.app.agent.workspace.remote.attachments.add(paths)
            return
        if self.app.nav_mode == "chat" and len(paths) > 0:
            self.app.chat_composer.attachments.add(paths)
            return
        folders = _project_paths(paths, True)
        if not folders:
            return
        self.app.project_menu_page.close_project_menu(None)
        content = ui.load("layouts/project_confirm")
        question = "将这个文件夹添加为新项目并切换过去吗？"
        if len(folders) > 1:
            question = "添加这 " + str(len(folders)) + " 个项目并切换到第一个项目吗？"
        elif self.app.project_state._find_project_index(folders[0]) >= 0:
            question = "该文件夹已在项目列表中，切换到这个项目吗？"
            content.find("confirm").text = "切换项目"
        content.find("question").text = question
        lines = []
        for folder in folders:
            line = ""
            width = 0
            for ch in folder:
                if width + _char_width(ch, 12) > 418:
                    lines.append(line)
                    line = "    "
                    width = 16
                line += ch
                width += _char_width(ch, 12)
            lines.append(line)
        folders_view = content.find("folders")
        folders_view.items = lines
        folders_view.row_height = 40 if len(lines) == 1 else 24
        folders_view.height = folders_view.row_height * min(5, len(lines))
        button_y = 74 + folders_view.height
        content.find("cancel").y = button_y
        content.find("confirm").y = button_y
        content.find("cancel").on_click = self.cancel_project_drop
        content.find("confirm").on_click = self.confirm_project_drop
        dialog = self.app.dialogs.present("添加项目", content, 520, button_y + 52,
                                      self.on_project_dialog_key,
                                      self.cancel_project_drop)
        if dialog is None:
            self.app.show_toast("无法打开项目确认窗口")
            return
        self.app.dropped_projects = folders
        self.app.project_dialog = dialog
        self.app.win.enabled = False

    def on_project_dialog_key(self, ev):
        if ev[0] == "Escape":
            self.cancel_project_drop(ev)
        elif ev[0] == "Return":
            self.confirm_project_drop(ev)

    def cancel_project_drop(self, ev):
        dialog = self.app.project_dialog
        if dialog is not None:
            self.app.project_dialog = None
            self.app.dropped_projects = []
            self.app.win.enabled = True
            dialog.close()

    def confirm_project_drop(self, ev):
        folders = self.app.dropped_projects
        self.cancel_project_drop(ev)
        if folders:
            self.app.project_state._add_projects(folders)
