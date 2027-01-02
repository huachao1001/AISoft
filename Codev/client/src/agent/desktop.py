"""AiPy 消息循环上的进程适配。网络数据必须先由 C++ 网关鉴权。"""

import json
import os
import os.path
import sys

import agentui
import process

import src.model_store as model_store
from src.agent.requests import AgentRequests
from src.pages.remote.remote_setup import RemoteSetup
from src.workspace import WorkspaceManager


class DesktopAgent:
    def __init__(self, app):
        self.app = app
        self.proc = None
        self.online = False
        self.status = "尚未连接公网服务器"
        self.server = ""
        self.device = ""
        self.devices = []
        self.path = os.path.join(model_store.data_dir(), "remote.json")
        self.preference = os.path.join(model_store.data_dir(), "remote-start.json")
        self.setup = RemoteSetup(self)
        self.requests = AgentRequests(self)
        self.workspace = WorkspaceManager(self)
        self.refresh_pending = False
        self.background_enabled = False

    def autostart(self):
        pref = model_store.read_json_file(self.preference)
        if pref is not None and not pref.get("enabled", True):
            self.status = "共享已停止"
            return
        self.start()

    def executable(self):
        return os.path.join(os.path.dirname(sys.executable()), "codev-gateway.exe")

    def start(self):
        if self.proc is not None:
            return
        if not os.path.isfile(self.path):
            self.status = "尚未连接公网服务器"
            return
        exe = self.executable()
        self.status = "网关启动失败，请检查程序与配置"
        if not os.path.isfile(exe):
            return
        try:
            proc = process.open(exe, ["run", self.path], os.path.dirname(exe), {}, self.on_event)
            if proc is not None and proc.pid() > 0:
                self.proc = proc
                self.background_enabled = True
                self.status = "连接中…"
        except Exception:
            pass

    def stop(self):
        self.requests.decline()
        self.requests.approvers = {}
        proc = self.proc
        self.proc = None
        self.online = False
        self.devices = []
        self.background_enabled = False
        self.status = "共享已停止"
        self.workspace.links.status({})
        self.workspace.devices_changed()
        if proc is not None:
            proc.close_stdin()
            proc.terminate()

    def toggle_sharing(self):
        enabled = self.proc is None
        model_store.write_json_file(self.preference, {"enabled": enabled})
        if enabled:
            self.start()
        else:
            self.stop()
        self.workspace.devices.refresh()

    def background(self):
        if self.background_enabled and self.proc is not None:
            return agentui.background(self.app.win)
        return False

    def send(self, data):
        if self.proc is not None and self.online:
            self.app.codex._write_message(self.proc, data)

    def on_event(self, ev):
        if self.proc is None or ev.get("pid") != self.proc.pid():
            return
        if ev.get("event") == "exit":
            self.proc = None
            self.stop()
            self.status = "网关已退出，请检查登录与配置"
            if ev.get("code") == 42:
                self.start()
            self.app.win.invalidate()
            return
        if ev.get("event") != "stdout":
            return
        data = json.loads(ev.get("text", ""))
        if data.get("type") == "identity":
            self.server = data["server"]
            self.device = data["id"]
        elif data.get("type") == "status":
            self.online = data["online"]
            self.devices = data.get("devices", [])
            self.status = "服务器连接中断，正在重连…"
            if self.online:
                self.status = "已连接服务器 · 在线设备自动同步"
            else:
                self.requests.decline()
            self.workspace.links.status(data)
            self.requests.refresh_approvers()
            self.workspace.devices_changed()
            self.app.win.invalidate()
        elif data.get("type") == "call":
            self.requests.handle(data)
        elif data.get("type") in ["response", "update"]:
            self.workspace.receive(data)

    def request_approval(self, target, obj):
        return self.requests.request_approval(target, obj)

    def on_run(self, run):
        if run.get("kind") == "run":
            self.requests.inputs.pump(run)
        self.app.chat_run._on_codex_run_event(run)
        if run.get("kind") != "run":
            return
        if run.get("finished", False):
            self.requests.finish(run)
        elif not self.refresh_pending and (self.online or self.workspace.remote.hosted == run["id"]):
            self.refresh_pending = True
            self.app.win.after(60, self.flush)

    def flush(self, ev):
        self.refresh_pending = False
        run = self.app.codex.current_run()
        if run is not None and (self.online or self.workspace.remote.hosted == run["id"]):
            self.requests.publish(run)
