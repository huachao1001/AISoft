"""设备列表保留当前工作区。只有打开授权项目时才切换会话。"""

import os.filedialog
import os.path

import ui

from src.common import _px
from src.pages.remote.content_pane import ContentPane
from src.pages.remote.device_info import device_list, display_name, platform_info
from src.pages.remote.model_panel import ModelPanel


class DevicePage(ContentPane):
    def __init__(self, manager):
        self.manager = manager
        self.app = manager.app
        self.host = manager.host
        self.root = self.app.devices_pane
        self.rows = self.root.find("devices")
        self.rows.row_factory = self.make_row
        self.rows.on_bind = self.bind_row
        self.rows.on_select = self.select
        self.projects = self.root.find("projects")
        self.projects.row_factory = self.make_project
        self.projects.on_bind = self.bind_project
        self.projects.on_select = self.open_project
        self.root.find("reload").on_click = self.reload
        self.root.find("account").on_click = self.account
        self.root.find("web").on_click = self.open_web
        self.root.find("sharing").on_click = self.toggle_sharing
        self.root.find("action").on_click = self.action
        self.entries = []
        self.aliases = []
        self.selected = ""
        self.task = ""
        self.command = ""
        self.epoch = ""
        self.models = ModelPanel(self)

    def show(self):
        self.manager.discover(False)
        run = self.app.codex.current_run()
        self.task = run["id"] if run and run.get("remote") else ""
        if self.task:
            self.selected = "local"
        elif self.manager.remote.peer and not self.manager.remote.hosted:
            self.selected = self.manager.remote.peer
        self.refresh()

    def task_changed(self, run):
        if self.app.nav_mode != "devices":
            return
        task = run["id"] if run.get("remote") and not run.get("finished") else ""
        if self.task != task:
            self.task = task
            self.refresh()

    def make_row(self, index):
        return ui.load("layouts/device_row")

    def make_project(self, index):
        return ui.load("layouts/shared_project_row")

    def bind_project(self, view, index, item):
        if index < 0 or index >= len(self.aliases):
            return
        width = self.app.design_client_size()[0] - self.app._content_x()
        view.find("projectTitle").width = _px(max(80, width - 176))
        view.find("projectTitle").text = self.aliases[index]
        view.find("open").x = _px(width - 116)

    def bind_row(self, view, index, item):
        if index < 0 or index >= len(self.entries):
            return
        device = self.entries[index]
        name = view.find("rowName")
        detail = view.find("detail")
        platform = platform_info(device)
        icon = view.find("platform")
        icon.icon = self.app.icons[platform[1]]
        icon.foreground = platform[2]
        name.width = _px(self.app._sidebar_value() - 76)
        detail.width = _px(self.app._sidebar_value() - 90)
        name.text = display_name(device)
        name.foreground = "#175EAA" if device["id"] == self.selected else "#192B42"
        view.find("dot").foreground = "#008661" if device.get("epoch") else "#9099A5"
        detail.text = self.describe(device)

    def describe(self, device):
        system = platform_info(device)[0]
        if device["id"] == "local":
            if self.task:
                return "本机  ·  会话运行中"
            return "本机  ·  " + system + ("  ·  在线" if self.host.online else "  ·  未连接")
        if device["kind"] == "client":
            return system + "  ·  网页端"
        return system + "  ·  " + ("已配对" if device.get("paired") else "未配对")

    def refresh(self):
        if self.app.nav_mode != "devices":
            return
        self.entries = device_list(self.host)
        if self.host.online and self.models.restore_peer:
            self.selected = self.models.restore_peer
            self.models.restore_peer = ""
        names = []
        index = 0
        for i in range(len(self.entries)):
            names.append(display_name(self.entries[i]))
            if self.entries[i]["id"] == self.selected:
                index = i
        self.root.find("label").text = "在线设备  " + str(len(names)) if self.host.online else "在线设备"
        self.rows.items = names
        self.selected = self.entries[index]["id"]
        self.rows.selected = index
        self.select(index)

    def select(self, index):
        if index < 0 or index >= len(self.entries) or self.app.nav_mode != "devices":
            return
        device = self.entries[index]
        self.selected = device["id"]
        self.models.select(device)
        self.epoch = device.get("epoch", "")
        self.aliases = []
        self.command = ""
        self.root.find("name").text = display_name(device)
        identity = self.host.device if self.selected == "local" else self.selected
        detail = self.describe(device)
        if identity:
            detail = detail + "     ID  " + identity
        self.root.find("status").text = detail
        title = "共享项目"
        hint = ""
        if self.selected == "local":
            title = self.host.server or "公网服务器"
            hint = self.host.status
            if self.task:
                title = "会话运行中"
                hint = "打开当前会话，查看输出或继续发送消息。"
                self.command = "查看当前会话"
            elif self.manager.remote.peer:
                self.command = "返回本机"
            elif not os.path.isfile(self.host.path):
                hint = "连接公网服务器后，同一账号下的在线设备会自动显示在这里。"
            elif self.host.online:
                hint = "已连接服务器。共享期间关闭窗口会收至托盘。"
        elif device["kind"] == "client":
            title = "网页客户端"
            hint = "此设备可参与会话，不能作为项目执行端。"
        elif not self.epoch:
            hint = "设备离线，重新上线后会自动更新。"
        elif not device.get("paired"):
            hint = "配对后可互相共享模型。只使用模型时，请在设备授权中选择「仅配对」。"
            self.command = "设备授权"
        else:
            grant = self.manager.catalog.get(self.selected, {})
            if grant.get("loading"):
                hint = "正在读取共享项目…"
            elif grant.get("error"):
                hint = "暂无项目访问权限，模型共享可单独设置。"
                self.command = "设备授权"
            elif grant.get("epoch") == self.epoch and grant.get("projects"):
                self.aliases = grant["projects"]
            else:
                hint = "这台电脑还没有向你共享项目。"
                self.command = "设备授权"
        self.root.find("title").text = title
        self.root.find("hint").text = hint
        self.root.find("action").text = self.command
        self.projects.selected = -1
        self.projects.items = self.aliases
        self.rows.notify()
        self.layout()
        self.app.win.layout()
        self.app.win.invalidate()

    def open_project(self, index):
        if self.app.nav_mode == "devices" and 0 <= index and index < len(self.aliases):
            self.manager.open_remote(self.selected, self.epoch, self.aliases[index])

    def account(self, ev):
        self.host.setup.open()

    def toggle_sharing(self, ev):
        self.host.toggle_sharing()

    def open_web(self, ev):
        if self.host.server and not os.filedialog.open_with(self.host.server):
            self.app.show_toast("无法打开网页端")

    def action(self, ev):
        if self.command == "查看当前会话":
            run = self.app.codex.current_run()
            if run and self.task == run["id"]:
                self.manager.follow_host(run)
        elif self.command == "返回本机":
            self.manager.return_local()
        elif self.command == "设备授权" and self.host.online and os.path.isfile(self.host.path):
            setup = self.host.setup
            setup.open()
            if self.selected != "local" and setup.win is not None and not setup.login:
                setup.root.find("first").text = self.selected

    def reload(self, ev):
        self.manager.discover(True)
        self.refresh()

    def layout(self):
        if self.app.nav_mode != "devices":
            return
        width, height = self.app.design_client_size()
        self.fit(width, height)
        left = self.app._content_x()
        x = left + 24
        w = width - x - 28
        self.place("label", 78, 42, left - 128, 30)
        self.place("reload", left - 44, 41, 32, 32)
        configured = os.path.isfile(self.host.path)
        self.place("devices", 68, 82, left - 76, height - (180 if configured else 141))
        self.root.find("account").text = "设备授权" if configured else "服务器账号"
        self.root.find("sharing").text = "停止共享" if self.host.proc is not None else "启动共享"
        self.place("account", 72, height - 48, left - 84, 32)
        half = (left - 90) // 2
        self.place("web", 72, height - 87, half, 32, configured and bool(self.host.server))
        self.place("sharing", 78 + half, height - 87, half, 32, configured)
        self.place("name", x, 46, w, 26)
        self.place("status", x, 76, w, 22)
        self.place("rule", x, 114, w, 1)
        self.place("title", x, 134, w, 26)
        self.place("hint", x, 169, w, 23, not self.aliases)
        self.place("action", x, 212, 126, 34, bool(self.command))
        top = max(262, min(354, height // 3))
        if self.aliases:
            top = min(top, 182 + len(self.aliases) * 46)
        project_end = top - 10 if self.models.visible else height - 22
        self.place("projects", x - 8, 168, w + 16, project_end - 168, bool(self.aliases))
        self.models.layout(x, top, w, height)
