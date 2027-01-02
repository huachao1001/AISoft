"""本机设备登录和项目授权，密码与配对密钥通过 stdin 交给网关。"""

import os
import os.path

import process
import ui

import src.model_store as model_store


class RemoteSetup:
    def __init__(self, host):
        self.host = host
        self.win = None
        self.proc = None
        self.action = ""

    def open(self):
        if self.win is not None:
            return
        self.login = not os.path.isfile(self.host.path)
        app = self.host.app
        self.folder = app.project.get("path", "")
        root = ui.load("layouts/remote_setup")
        self.root = root
        root.find("accept").visible = not self.login
        root.find("revoke").visible = not self.login
        root.find("pair").visible = not self.login
        root.find("pair").on_click = self.pair
        if self.login:
            root.find("intro").text = "登录 Codev 公网服务器"
            root.find("hint").text = "登录后将自动同步同一账号的在线设备。"
            root.find("first").cue = "服务器地址（https://域名或 IP:端口）"
            root.find("second").cue = "账号"
            root.find("third").cue = "这台电脑的名称"
            root.find("third").text = os.getenv("COMPUTERNAME", "")
            root.find("secret").cue = "密码"
            root.find("confirm").text = "登录"
        else:
            root.find("intro").visible = False
            root.find("selfID").visible = True
            root.find("selfID").text = self.host.device
            root.find("hint").text = "上方为本机 ID，可复制。当前项目  " + self.folder
            root.find("first").cue = "对方设备 ID（第二栏为项目名，第三栏为权限）"
            root.find("second").text = os.path.basename(self.folder)
            root.find("third").text = "read"
            root.find("secret").cue = "接收对方授权时，在这里粘贴配对密钥"
            root.find("confirm").text = "授权项目"
            root.find("note").text = "仅配对不授予项目权限。模型在设备页单独共享。read,run 可执行任务。"
        root.find("confirm").on_click = self.confirm
        root.find("accept").on_click = self.accept
        root.find("revoke").on_click = self.revoke
        root.find("cancel").on_click = self.close
        title = "Codev · 登录服务器" if self.login else "Codev · 设备授权"
        self.win = app.dialogs.present(title, root, 500, 388, self.key, self.close)
        if self.win is not None:
            app.win.enabled = False

    def key(self, ev):
        if ev[0] == "Escape":
            self.close(None)

    def close(self, ev):
        if self.win is not None and self.proc is None:
            self.host.app.win.enabled = True
            win = self.win
            self.win = None
            self.root.find("secret").text = ""
            self.root.find("second").text = ""
            win.close()

    def confirm(self, ev):
        first = self.root.find("first").text.strip()
        second = self.root.find("second").text.strip()
        third = self.root.find("third").text.strip()
        if self.login:
            self.launch(["login", self.host.path, first, second, third], self.root.find("secret").text)
        else:
            self.launch(["grant-project", self.host.path, first, third, second, self.folder], "")

    def pair(self, ev):
        self.launch(["pair", self.host.path, self.root.find("first").text.strip()], "")

    def accept(self, ev):
        self.launch(["accept", self.host.path, self.root.find("first").text.strip()],
                    self.root.find("secret").text.strip())

    def revoke(self, ev):
        self.launch(["revoke", self.host.path, self.root.find("first").text.strip()], "")

    def launch(self, args, secret):
        if self.proc is not None:
            return
        exe = self.host.executable()
        self.action = args[0]
        self.response = ""
        self.root.find("secret").text = ""
        try:
            self.proc = process.open(exe, args, os.path.dirname(exe), {}, self.event)
            if self.proc is not None and self.proc.pid() > 0:
                if secret:
                    self.proc.write(secret + "\n")
                self.proc.close_stdin()
                self.root.find("note").text = "正在处理…"
                return
        except Exception:
            pass
        self.proc = None
        self.root.find("note").text = "无法启动网关，请检查安装目录"

    def event(self, ev):
        if self.proc is None or ev.get("pid") != self.proc.pid():
            return
        if ev.get("event") == "stdout":
            self.response = ev.get("text", "").strip()
        if ev.get("event") != "exit":
            return
        self.proc = None
        if ev.get("code") != 0:
            self.root.find("note").text = "操作失败，请检查服务器、登录信息、设备 ID 和权限"
            return
        if self.action == "login":
            self.close(None)
            model_store.write_json_file(self.host.preference, {"enabled": True})
            self.host.start()
            self.host.app._activate_nav("devices")
            return
        if self.action in ["grant-project", "pair"]:
            self.root.find("second").text = self.response
            self.response = ""
            self.root.find("confirm").enabled = False
            self.root.find("accept").enabled = False
            self.root.find("pair").enabled = False
            self.root.find("note").text = "请复制第二栏密钥，私下交给对应设备。关闭后不再显示。"
        else:
            self.close(None)
            self.host.app.show_toast("设备授权已更新")
