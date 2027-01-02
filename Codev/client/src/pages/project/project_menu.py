"""本机和远程项目共用的选择器。只对本机项目解析目录。"""

import os.path

import ui

from src.common import PRIMARY_DARK, TEXT_DARK, _px
from src.pages.remote.device_info import display_name


class ProjectMenu:
    def __init__(self, app):
        self.app = app
        self.mode = ""
        self.query = ""
        self.entries = []
        self.bottom = False

    def make_project_row(self, index):
        return ui.load("layouts/project_row")

    def bind_project_row(self, view, index, item):
        if index < 0 or index >= len(self.entries):
            return
        row = self.entries[index]
        title = view.find("projectTitle")
        title.text = row["name"]
        title.foreground = PRIMARY_DARK if row["current"] else TEXT_DARK
        view.find("projectPath").text = row["detail"]
        view.find("projectCurrent").visible = row["current"]

    def on_project_switch(self, ev):
        self.toggle("all", False)

    def on_project_add(self, ev):
        self.toggle("add", False)

    def toggle(self, mode, bottom):
        if self.app.project_menu.visible:
            self.close_project_menu(None)
        else:
            self.open(mode, bottom)

    def open(self, mode, bottom):
        self.mode = mode
        self.bottom = bottom
        self.query = ""
        self.app.project_search.text = ""
        self.app.project_menu.visible = True
        if mode in ["all", "remote"]:
            self.app.agent.workspace.discover(False)
        self.refresh()
        self.app.project_list.scroll = 0

    def on_search(self, text):
        self.query = str(text or "").strip().lower()
        self.refresh()

    def row(self, kind, name, detail, value="", current=False):
        if not self.query or self.query in (name + " " + detail).lower():
            self.entries.append({"kind": kind, "name": name, "detail": detail,
                                 "value": value, "current": current})

    def add_host_actions(self):
        run = self.app.codex.current_run()
        if run is None:
            return
        if run.get("remote"):
            self.row("follow", "查看当前会话", "正在运行  ·  " + run["cwd"], run["id"])
            self.row("interrupt", "停止当前任务", "中断当前 Codex 回合", run["id"])

    def add_devices(self):
        manager = self.app.agent.workspace
        remote = manager.remote
        count = 0
        for d in self.app.agent.devices:
            if d["kind"] != "agent" or not d.get("paired") or not d.get("epoch"):
                continue
            count = count + 1
            peer = d["id"]
            label = display_name(d) + " · " + peer[:8]
            grant = manager.catalog.get(peer, {})
            projects = grant.get("projects", [])
            if not projects:
                detail = "读取授权项目中…" if grant.get("loading") else "没有可用的授权项目"
                self.row("retry", label, grant.get("error") or detail)
            else:
                for project in projects:
                    self.row("project", project, "远程  ·  " + label, [peer, d["epoch"], project],
                             remote.peer == peer and remote.project == project)
        return count

    def refresh(self):
        if not self.app.project_menu.visible:
            return
        remote = self.app.agent.workspace.remote
        self.entries = []
        if self.mode == "models":
            self.row("model", "执行端默认模型", remote.name, {}, not remote.choice)
            for model in remote.models:
                self.row("model", model["model"], model["provider"], model, remote.choice == model)
        else:
            if self.mode == "remote":
                self.add_host_actions()
            if remote.peer:
                self.row("home", "返回本机", self.app.project["name"] + " · 断开当前工作区")
            if self.mode == "all":
                for p in self.app.projects:
                    self.row("local", p["name"], "本机  ·  " + p["path"], p["path"],
                             not remote.peer and self.app.project["path"] == p["path"])
            if self.mode in ["all", "add"]:
                self.row("folder", "打开本地项目", "选择本机文件夹")
                self.row("remote", "打开远程项目", "浏览已配对的电脑和共享项目")
            if self.mode in ["all", "remote"]:
                count = self.add_devices()
                self.row("retry", "刷新远程项目", "重新查询在线电脑")
                detail = "暂无已配对的在线电脑" if count == 0 else "查看本机和在线设备"
                self.row("devices", "查看在线设备", detail)
        if not self.entries:
            self.entries.append({"kind": "none", "name": "没有匹配项", "detail": "", "current": False})
        size = self.app.design_client_size()
        n = min(min(7, len(self.entries)), max(1, (size[1] - 145) // 52))
        height = n * 52 + 50
        self.app.project_list.height = _px(n * 52)
        self.app.project_popup.height = _px(height)
        self.app.project_popup.y = _px(max(6, size[1] - height - 52) if self.bottom else 44)
        self.app.project_list.selected = -1
        labels = []
        for row in self.entries:
            labels.append(row["name"])
        self.app.project_list.items = labels
        self.app.project_list.notify()
        self.app.win.layout()
        self.app.win.invalidate()

    def close_project_menu(self, ev):
        self.app.project_menu.visible = False
        self.app.win.invalidate()

    def on_project_select(self, row):
        if not self.app.project_menu.visible or row < 0 or row >= len(self.entries):
            return
        entry = self.entries[row]
        kind = entry["kind"]
        value = entry.get("value")
        manager = self.app.agent.workspace
        if kind in ["none", "offline"]:
            return
        if kind == "retry":
            manager.discover(True)
            self.refresh()
            return
        self.close_project_menu(None)
        if kind == "remote":
            self.open("remote", self.bottom)
        elif kind == "devices":
            self.app._activate_nav("devices")
        elif kind == "home":
            manager.return_local()
        elif kind == "folder":
            self.app.project_state.on_project_add(None)
        elif kind == "local":
            index = manager.local._find_project_index(value)
            if index < 0 or not os.path.isdir(value):
                self.app.show_toast("项目目录已不可用")
            elif manager.local._can_switch_project():
                manager.return_local()
                if index != self.app.project_index:
                    manager.local._switch_project(index)
                self.app._activate_nav("files")
        elif kind == "project":
            manager.open_remote(value[0], value[1], value[2])
        elif kind == "model":
            manager.remote.set_model(value)
        elif kind in ["follow", "interrupt"]:
            run = self.app.codex.current_run()
            if run is not None and run["id"] == value and run.get("remote"):
                if kind == "follow":
                    manager.follow_host(run)
                else:
                    self.app.codex.stop_run(run, False)
