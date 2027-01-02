"""远程项目只调用网关，不解析成本机文件、Git 仓库或 Codex 会话。"""

import agentui

import src.file_helpers as file_helpers
import src.agent.attachments as attachments
from src.pages.chat.attachment_strip import AttachmentStrip
from src.agent.turn_inputs import input_text
from src.pages.remote.device_info import display_name
from src.pages.remote.remote_view import RemoteView


class RemoteWorkspace:
    def __init__(self, manager):
        self.manager = manager
        self.app = manager.app
        self.host = manager.host
        self.peer = ""
        self.project = ""
        self.epoch = ""
        self.name = ""
        self.online = False
        self.tab = "chat"
        self.drafts = {}
        self.attachments = AttachmentStrip(self.app, self)
        self.attachment_drafts = {}
        self.view = RemoteView(self)
        self.root = self.view.root
        self.reset()

    def reset(self):
        self.attachments.items = []
        self.attachments.offset = 0
        self.hosted = ""
        self.host_root = ""
        self.calls = {}
        self.thread = ""
        self.threads = []
        self.models = []
        self.choice = {}
        self.rights = []
        self.messages = []
        self.cursor = 0
        self.active = {}
        self.seq = -1
        self.sending = ""
        self.folder = ""
        self.files = []
        self.path = ""
        self.root.find("preview").text = ""
        self.root.find("rows").items = []
        self.root.find("prompt").text = ""
        self.view.chat.text = ""

    def matches(self, data):
        return (self.online and self.peer == data["peer"] and self.epoch == data.get("epoch")
                and self.project == data["state"].get("project"))

    def draft_key(self):
        return self.peer + "/" + str(len(self.project)) + "/" + self.project + "/" + self.thread

    def save_draft(self):
        if self.peer and self.online:
            key = self.draft_key()
            text = self.root.find("prompt").text
            if text:
                self.drafts[key] = text
            elif key in self.drafts:
                self.drafts.pop(key)
            if self.attachments.items:
                self.attachment_drafts[key] = self.attachments.items
            elif key in self.attachment_drafts:
                self.attachment_drafts.pop(key)

    def restore_draft(self):
        self.root.find("prompt").text = self.drafts.get(self.draft_key(), "")
        self.attachments.items = self.attachment_drafts.get(self.draft_key(), [])
        self.attachments.offset = 0

    def connect(self, device, project, rights, reconnect):
        previous = self.thread if reconnect else ""
        self.reset()
        self.peer = device["id"]
        self.epoch = device["epoch"]
        self.name = display_name(device)
        self.project = project
        self.rights = rights
        self.online = True
        self.thread = previous
        self.restore_draft()
        self.status("正在同步远程会话…")
        self.load()
        if reconnect and self.app.nav_mode == "remote":
            self.show(self.tab)

    def load(self):
        self.call("turn.subscribe", {"deltas": True})
        self.call("session.list", {})
        self.call("model.list", {})

    def leave(self):
        self.save_draft()
        self.peer = ""
        self.project = ""
        self.online = False
        self.reset()

    def offline(self):
        if not self.online:
            return
        self.save_draft()
        previous = self.thread
        self.reset()
        self.thread = previous
        self.online = False
        self.status("设备离线或授权已变更，请刷新或返回本机")
        self.layout()

    def back_local(self, ev):
        self.manager.return_local()

    def status(self, text):
        self.root.find("status").text = text
        self.app.win.invalidate()

    def layout(self):
        self.view.layout()

    def call(self, method, params):
        if self.hosted:
            if method == "session.history":
                page = self.host.requests.dispatch(method, self.host_root, params, False, self.host.device)
                if page:
                    self.messages = page["messages"] + self.messages
                    self.cursor = page["before"]
                    self.render()
            return
        if not self.online or not self.manager.connected(self.peer, self.epoch):
            self.offline()
            return
        params["project"] = self.project
        ticket = self.manager.send(self.peer, method, params)
        self.calls[method] = ticket

    def show(self, tab):
        self.tab = tab
        self.root.find("rows").selected = -1
        if not self.online:
            self.layout()
            return
        if tab == "chat":
            self.list_sessions()
            self.render()
        else:
            self.root.find("rows").items = []
            self.root.find("preview").text = ""
            self.root.find("header").text = self.project + " · 只读"
            if tab not in self.rights:
                self.status("执行端未授予 " + tab + " 权限")
            elif tab == "files":
                self.list_files(self.folder)
            else:
                self.status("正在读取远程仓库…")
                self.call("git.status", {})
            self.layout()

    def refresh(self, ev):
        if self.hosted:
            self.app._activate_nav("devices")
            return
        if not self.online:
            self.manager.discover(True)
            return
        self.load()
        if self.tab != "chat":
            self.show(self.tab)

    def can_run(self):
        return self.online and "run" in self.rights and (not self.hosted or self.running() or bool(self.thread))

    def running(self):
        return bool(self.active) and not self.active.get("finished")

    def list_sessions(self):
        if self.tab != "chat":
            return
        titles = []
        if self.hosted:
            titles.append("●  " + self.active.get("prompt", "当前任务"))
        for item in self.threads:
            title = item["title"] or item["id"]
            if self.thread == item["id"]:
                title = "●  " + title
            titles.append(title)
        self.root.find("rows").items = titles

    def list_files(self, folder):
        if "file.read" in self.calls:
            self.calls.pop("file.read")
        self.files = []
        self.folder = folder
        self.root.find("rows").items = []
        self.root.find("header").text = self.project + "/" + folder
        self.root.find("preview").text = ""
        self.status("读取目录中…")
        self.call("file.list", {"path": folder})

    def new_or_back(self, ev):
        if self.tab == "chat":
            if self.running() or self.sending:
                self.status("请等待当前任务完成")
            else:
                self.choose("")
        elif self.tab == "files" and "files" in self.rights:
            self.list_files("/".join(self.folder.split("/")[:-1]))

    def select(self, row):
        if row < 0 or not self.online:
            return
        if self.tab == "files" and row < len(self.files):
            item = self.files[row]
            prefix = self.folder + "/" if self.folder else ""
            self.path = prefix + item["name"]
            if item["dir"]:
                self.list_files(self.path)
            else:
                self.root.find("header").text = self.path
                self.root.find("preview").text = ""
                self.call("file.read", {"path": self.path})
        elif self.tab == "chat" and row < len(self.threads):
            if self.sending or self.running():
                self.status("当前任务正在执行，请等待完成")
                return
            self.choose(self.threads[row]["id"])

    def choose(self, sid):
        self.save_draft()
        self.thread = sid
        self.restore_draft()
        self.cursor = 0
        self.messages = []
        self.active = {}
        if "session.history" in self.calls:
            self.calls.pop("session.history")
        if sid:
            self.call("session.history", {"session": sid})
        self.list_sessions()
        self.render()

    def older(self, ev):
        if self.cursor > 0 and "session.history" not in self.calls:
            self.call("session.history", {"session": self.thread, "before": self.cursor})

    def models_menu(self, ev):
        if self.online:
            self.app.project_menu_page.open("models", True)

    def set_model(self, model):
        self.choice = model
        self.layout()

    def receive(self, ticket, method, data):
        if self.calls.get(method) != ticket or not self.online:
            return
        self.calls.pop(method)
        if method in ["turn.start", "turn.input"]:
            if not data.get("error"):
                if self.root.find("prompt").text == self.sent_draft:
                    self.root.find("prompt").text = ""
                self.attachments.items = []
                self.save_draft()
            self.sending = ""
        if data.get("error"):
            if method == "session.history" and self.active:
                return
            self.app.show_toast(data["error"])
            self.status(data["error"])
            self.layout()
            return
        result = data.get("result")
        if method == "session.list":
            self.threads = result
            self.list_sessions()
            if self.thread and not self.active and not self.messages:
                self.call("session.history", {"session": self.thread})
        elif method == "session.history":
            self.messages = result["messages"] + self.messages
            self.cursor = result["before"]
            self.render()
        elif method == "model.list":
            self.models = result
        elif method in ["turn.start", "turn.input", "turn.subscribe"]:
            if result:
                self.update(result)
            else:
                self.render()
        elif method == "file.list" and self.tab == "files":
            self.files = result
            names = []
            for item in result:
                names.append(item["name"] + ("/" if item["dir"] else ""))
            self.root.find("rows").items = names
            self.status(str(len(names)) + " 项 · 仅预览文本文件")
        elif method == "file.read" and self.tab == "files":
            viewer = self.root.find("preview")
            viewer.language = file_helpers._editor_language(self.path)
            viewer.text = result
            viewer.scroll = 0
            self.status("远程文件 · 只读")
        elif method == "git.status" and self.tab == "git":
            viewer = self.root.find("preview")
            viewer.language = "plaintext"
            viewer.text = "\n".join(result) if result else "工作区干净"
            self.status("远程 Git 状态 · 只读")
        self.layout()

    def update(self, state):
        if not state or state.get("seq", -1) <= self.seq:
            return
        if "base" in state:
            if self.active.get("run") != state["run"] or self.seq != state["base"]:
                if "turn.subscribe" not in self.calls:
                    self.call("turn.subscribe", {"deltas": True})
                return
            state["text"] = self.active["text"] + state["append"]
            state["prompt"] = state.get("prompt", self.active["prompt"])
            state["inputs"] = state.get("inputs", self.active.get("inputs", []))
        self.seq = state["seq"]
        sid = state.get("session", "")
        if sid and sid != self.thread:
            previous = self.thread
            if previous:
                self.save_draft()
            elif self.draft_key() in self.drafts:
                self.drafts.pop(self.draft_key())
            if not previous and self.draft_key() in self.attachment_drafts:
                self.attachment_drafts.pop(self.draft_key())
            self.thread = sid
            self.cursor = 0
            self.messages = []
            if "session.history" in self.calls:
                self.calls.pop("session.history")
            if not self.sending and (previous or (not self.root.find("prompt").text and not self.attachments.items)):
                self.restore_draft()
            if not self.active or self.active.get("run") != state["run"]:
                self.call("session.history", {"session": sid})
            self.list_sessions()
        if self.active and self.active["run"] != state["run"] and self.active.get("finished"):
            self.archive()
        self.active = state
        self.render()
        if state.get("finished") and not self.hosted:
            self.call("session.list", {})

    def turn_messages(self, state):
        rows = [{"role": "user", "text": state["prompt"]}]
        cursor = 0
        output = state["text"]
        for item in state.get("inputs", []):
            end = max(cursor, min(len(output), item.get("after", 0)))
            if end > cursor:
                rows.append({"role": "assistant", "text": output[cursor:end]})
            cursor = end
            rows.append({"role": "user", "text": input_text(item)})
        if cursor < len(output):
            rows.append({"role": "assistant", "text": output[cursor:]})
        return rows

    def archive(self):
        if self.active and self.active.get("session") == self.thread:
            self.messages = self.messages + self.turn_messages(self.active)
        self.active = {}

    def render(self):
        if self.tab != "chat" or not self.online:
            return
        parts = []
        for m in self.messages:
            parts.append([m["role"], m["text"]])
        state = self.active
        title = "新会话"
        for item in self.threads:
            if item["id"] == self.thread:
                title = item["title"]
        if state:
            for m in self.turn_messages(state):
                parts.append([m["role"], m["text"]])
            title = state["prompt"]
        approval = state.get("approval")
        if approval:
            parts.append(["assistant", "需要批准\n" + approval["method"] + "\n" +
                          approval["reason"] + "\n" + approval["command"]])
        scroll = self.view.chat.scroll
        follow = scroll >= self.view.chat.max_scroll - 40
        agentui.present(self.view.chat, parts, {}, {}, None)
        self.root.find("header").text = title
        status = "" if self.can_run() else "只读"
        if state:
            status = (state.get("model") or "默认模型") + "  ·  " + state["status"]
            if state.get("detail"):
                status = status + "    " + state["detail"].replace("\n", " ")
            if "run" not in self.rights or (self.running() and not state.get("interactive")):
                status = status + "  ·  只读"
        self.status(status)
        self.layout()
        self.view.chat.scroll = self.view.chat.max_scroll if follow else scroll

    def submit(self, ev):
        draft = self.root.find("prompt").text
        text = draft.strip()
        items = self.attachments.items
        if not (text or items) or not self.can_run() or self.sending:
            return
        if not attachments.valid_items(items):
            self.status("附件已移动或删除，请移除后重试")
            return
        if self.running() and not self.active.get("interactive"):
            self.status("当前任务不允许补充指令")
            return
        if self.hosted:
            run = self.app.codex.current_run()
            requests = self.host.requests
            if self.running():
                parts = attachments.user_input(text, items)[1]
                prompt = attachments.summary(text, items)
                if (run is None or run["id"] != self.hosted or
                        not requests.inputs.enqueue(run, prompt, self.host.device, parts, attachments.image_paths(items))):
                    self.status("当前任务已结束或无法接收指令")
                    return
                requests.publish(run)
            elif not self.thread or not requests.dispatch("turn.start", self.host_root,
                    {"session": self.thread, "text": text, "join": True}, False, self.host.device, items):
                self.status("会话尚未就绪或有其他任务正在执行")
                return
            self.root.find("prompt").text = ""
            self.attachments.replace([])
            self.save_draft()
            return
        params = {"text": text}
        if items:
            paths = []
            for item in items:
                paths.append(item["path"])
            snapshots = agentui.pack_attachments(paths)
            if not snapshots:
                self.status("附件无法传输。请检查路径、权限，合计不超过 1.5 MB 和 128 项。")
                return
            params["attachments"] = snapshots
        self.sent_draft = draft
        self.sending = True
        self.status("正在发送…")
        self.layout()
        if self.running():
            params["run"] = self.active["run"]
            self.call("turn.input", params)
            return
        params["session"] = self.thread
        params["join"] = True
        params["deltas"] = True
        if self.choice:
            params["provider"] = self.choice["provider"]
            params["model"] = self.choice["model"]
        self.call("turn.start", params)

    def cancel(self, ev):
        if not self.running() or not self.can_run() or not self.active.get("interactive"):
            return
        if self.hosted:
            run = self.app.codex.current_run()
            if run is not None and run["id"] == self.hosted:
                self.app.codex.stop_run(run, False)
        else:
            self.call("turn.interrupt", {"run": self.active["run"]})

    def allow(self, ev):
        self.approve(True)

    def deny(self, ev):
        self.approve(False)

    def approve(self, allow):
        approval = self.active.get("approval")
        if not approval or not self.running():
            return
        if self.hosted:
            requests = self.host.requests
            run = self.app.codex.current_run()
            if run is not None and run["id"] == self.hosted and requests.approval == approval:
                requests.resolve(allow)
        elif "approve" in self.rights:
            self.call("approval.respond", {"run": self.active["run"],
                      "approval": approval["key"], "allow": allow})
