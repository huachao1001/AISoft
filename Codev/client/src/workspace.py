"""唯一的工作区切换入口。远程项目只使用设备 ID 和授权别名。"""

import os.path
import time

from src.agent.model_links import ModelLinks
from src.pages.remote.device_page import DevicePage
from src.pages.remote.remote_chat import RemoteWorkspace


class WorkspaceManager:
    def __init__(self, host):
        self.host = host
        self.app = host.app
        self.local = self.app.project_state
        self.remote = RemoteWorkspace(self)
        self.catalog = {}
        self.pending = {}
        self.serial = 0
        self.timer = False
        self.links = ModelLinks(self)
        self.devices = DevicePage(self)

    def device(self, peer):
        for d in self.host.devices:
            if d["id"] == peer and d.get("paired") and d["kind"] == "agent":
                return d
        return {}

    def connected(self, peer, epoch):
        return self.host.online and bool(epoch) and self.device(peer).get("epoch") == epoch

    def send(self, peer, method, params):
        self.serial = self.serial + 1
        ticket = str(self.serial)
        self.pending[ticket] = [peer, self.device(peer).get("epoch"), method, time.time() + 16]
        self.host.send({"type": "client", "peer": peer, "ticket": ticket,
                        "method": method, "params": params})
        if not self.timer:
            self.timer = True
            self.app.win.after(1000, self.timeout)
        return ticket

    def timeout(self, ev):
        for ticket in list(self.pending):
            if self.pending[ticket][3] < time.time():
                self.receive({"type": "response", "ticket": ticket, "error": "请求超时，请检查设备授权和网络"})
        self.timer = bool(self.pending)
        if self.timer:
            self.app.win.after(1000, self.timeout)

    def discover(self, force):
        if self.app.nav_mode == "devices":
            self.links.discover(force)
        for d in self.host.devices:
            peer = d["id"]
            if d["kind"] != "agent" or not d.get("paired") or not d.get("epoch"):
                continue
            cached = self.catalog.get(peer, {})
            if cached.get("epoch") == d["epoch"] and (not force or cached.get("loading")):
                continue
            self.catalog[peer] = {"epoch": d["epoch"], "loading": True}
            self.send(peer, "project.list", {})

    def devices_changed(self):
        for peer in list(self.catalog):
            if not self.connected(peer, self.catalog[peer]["epoch"]):
                self.catalog.pop(peer)
        for ticket in list(self.pending):
            item = self.pending[ticket]
            if not self.connected(item[0], item[1]):
                self.pending.pop(ticket)
        remote = self.remote
        if remote.peer and not remote.hosted and not self.connected(remote.peer, remote.epoch):
            remote.offline()
        if remote.peer or self.app.project_menu.visible or self.app.nav_mode == "devices":
            self.discover(False)
        self.app.project_menu_page.refresh()
        self.devices.refresh()

    def receive(self, data):
        if data["type"] == "update":
            if self.remote.matches(data):
                self.remote.update(data["state"])
            return
        ticket = data["ticket"]
        if ticket not in self.pending:
            return
        item = self.pending.pop(ticket)
        peer = item[0]
        if not self.connected(peer, item[1]):
            return
        if data.get("peer", peer) != peer or data.get("epoch", item[1]) != item[1]:
            return
        if item[2] == "model.catalog":
            self.links.receive(peer, data)
            return
        if item[2] != "project.list":
            self.remote.receive(ticket, item[2], data)
            return
        result = data.get("result") or {}
        result["epoch"] = item[1]
        result["error"] = data.get("error", "")
        self.catalog[peer] = result
        if self.remote.peer == peer:
            if self.remote.project not in result.get("projects", []):
                self.remote.offline()
            elif not self.remote.online:
                self.remote.connect(self.device(peer), self.remote.project, result["rights"], True)
        self.app.project_menu_page.refresh()
        self.devices.refresh()

    def open_remote(self, peer, epoch, project):
        if not self.local._can_switch_project():
            return
        grant = self.catalog.get(peer, {})
        if not self.connected(peer, epoch) or project not in grant.get("projects", []):
            self.app.show_toast("设备或授权已变更，请重新选择")
            return
        if self.remote.peer == peer and self.remote.project == project and self.remote.online:
            self.app._activate_nav("chat")
            return
        self.remote.leave()
        self.remote.connect(self.device(peer), project, grant["rights"], False)
        self.app._activate_nav("chat")

    def follow_host(self, run):
        if not run.get("remote") or run.get("finished") or not self.local._can_switch_project():
            return
        ws = self.remote
        ws.leave()
        ws.hosted = run["id"]
        ws.host_root = run["cwd"]
        ws.peer = "host"
        ws.name = "本机"
        ws.project = os.path.basename(run["cwd"]) or run["cwd"]
        ws.rights = ["read", "run"]
        ws.online = True
        ws.tab = "chat"
        ws.update(self.host.requests.snapshot(run))
        ws.restore_draft()
        self.app._activate_nav("chat")

    def return_local(self):
        if self.remote.peer:
            self.remote.leave()
            self.app._activate_nav("chat")

    def title(self):
        if self.app.nav_mode == "devices":
            return "远程设备"
        if self.remote.peer:
            state = "远程" if self.remote.online else "已断开"
            if self.remote.hosted:
                state = "会话"
            if self.app.nav_mode == "model":
                state = "本机设置 · " + state
            return state + "  /  " + self.remote.project
        return self.app.project["name"] + " — " + self.app.project["path"]
