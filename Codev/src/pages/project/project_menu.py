"""项目切换按钮与项目下拉菜单。"""

import os
import os.filedialog
import os.path

import ui

import src.codex_data as codex_data
from src.common import PRIMARY_DARK, TEXT_DARK, _px



class ProjectMenu:
    """项目切换按钮与项目下拉菜单。"""

    def __init__(self, app):
        self.app = app

    def make_project_row(self, index):
        return ui.load("layouts/project_row")

    def bind_project_row(self, view, index, path):
        current = codex_data.project_key(path) == codex_data.project_key(self.app.project["path"])
        title = view.find("projectTitle")
        title.text = self.app.menu_projects[index]["name"]
        title.foreground = PRIMARY_DARK if current else TEXT_DARK
        view.find("projectPath").text = path
        view.find("projectCurrent").visible = current

    def on_project_switch(self, ev):
        if self.app.nav_mode != "files" or not self.app.projects:
            return
        if self.app.project_menu.visible:
            self.close_project_menu(ev)
            return
        # 打开后即使会话刷新、项目重新排序，也按菜单里看到的路径切换。
        self.app.menu_projects = list(self.app.projects)
        paths = []
        for project in self.app.menu_projects:
            paths.append(project["path"])
        self.app.project_list.height = self.app.project_list.row_height * min(7, len(paths))
        self.app.project_popup.height = self.app.project_list.height + _px(10)
        self.app.project_list.items = paths
        self.app.project_list.selected = self.app.project_index
        self.app.project_menu.visible = True
        self.app.win.layout()
        self.app.win.invalidate()

    def close_project_menu(self, ev):
        self.app.project_menu.visible = False
        self.app.win.invalidate()

    def on_project_select(self, row):
        if not self.app.project_menu.visible or row < 0 or row >= len(self.app.menu_projects):
            return
        self.close_project_menu(None)
        path = self.app.menu_projects[row]["path"]
        index = self.app.project_state._find_project_index(path)
        if index < 0 or not os.path.isdir(path):
            self.app.show_toast("项目目录已不可用")
            return
        if index != self.app.project_index and self.app.project_state._can_switch_project():
            self.app.project_state._switch_project(index)
