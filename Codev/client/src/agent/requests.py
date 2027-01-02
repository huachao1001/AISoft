"""网关已将授权项目映射为本机根目录。只转发明确列出的字段。"""

import os.path
import time

import agentui
import process

import src.codex_data as codex_data
import src.model_store as model_store
import src.source_control as source_control
from src.agent.turn_inputs import TurnInputs, can_share_turn
import src.agent.attachments as attachments


class AgentRequests:
    def __init__(self, host):
        self.host = host
        self.app = host.app
        self.approvers = {}
        self.inputs = TurnInputs(self.app.codex)
        self.app.codex.input_listener = self.inputs.response
        self.sequence = 0
        self.approval = None
        self.deadline = 0
        self.git = None
        self.git_ticket = ""
        self.git_lines = []

    def reply(self, ticket, result, error=""):
        self.host.send({"type": "reply", "ticket": ticket, "result": result, "error": error})

    def handle(self, data):
        ticket = data["ticket"]
        temporary = ""
        try:
            root = data["root"]
            if not os.path.isdir(root):
                self.reply(ticket, None, "共享目录不可用")
                return
            if data["method"] == "git.status":
                self.git_status(root, ticket)
                return
            params = data["params"]
            items = []
            if "attachments" in params:
                if data["method"] not in ["turn.start", "turn.input"]:
                    self.reply(ticket, None, "此操作不接受附件")
                    return
                staged = agentui.stage_attachments(params["attachments"])
                if not staged:
                    self.reply(ticket, None, "附件无法接收，请检查名称、数量和大小")
                    return
                temporary = staged[0]
                items = attachments.staged_items(staged[1])
            result = self.dispatch(data["method"], root, params, data["mayApprove"], data["peer"], items)
            if temporary and result is not None:
                run = self.app.codex.current_run()
                if run is not None:
                    if "attachment_dirs" not in run:
                        run["attachment_dirs"] = []
                    run["attachment_dirs"].append(temporary)
                    temporary = ""
            if result is None:
                self.reply(ticket, None, "会话或请求无效，或设备正在运行其他任务")
            else:
                self.reply(ticket, result)
        except Exception:
            self.reply(ticket, None, "执行端未能完成请求")
        if temporary:
            agentui.release_attachments(temporary)

    def clean(self, text):
        return model_store.sanitize_text(str(text), self.app.model_store)

    def sessions(self, root):
        return codex_data.project_sessions(self.app.codex.scan_sessions(), root)

    def refresh_approvers(self):
        online = {}
        for device in self.host.devices:
            peer = device["id"]
            if device.get("epoch") and device.get("paired") and peer in self.approvers:
                online[peer] = self.approvers[peer]
        self.approvers = online

    def dispatch(self, method, root, params, may_approve, peer, items=None):
        client = self.app.codex
        run = client.current_run()
        text = params.get("text", "")
        parts = None
        images = []
        if items:
            if not isinstance(text, str) or len(text) > 32000:
                return None
            parts = attachments.user_input(text, items)[1]
            text = attachments.summary(text, items)
            images = attachments.image_paths(items)
        if method in ["turn.subscribe", "turn.start"]:
            if may_approve:
                self.approvers[peer] = root
            elif peer in self.approvers:
                self.approvers.pop(peer)
        if method == "turn.subscribe":
            if run is not None and run["cwd"] == root:
                return self.snapshot(run)
            return {}
        if method == "turn.input" or (method == "turn.start" and run is not None):
            if run is None or run["cwd"] != root:
                return None
            if method == "turn.input":
                if params.get("run") != run["id"]:
                    return None
            else:
                # Two devices may hit Send before either sees turn.changed.
                sid = params.get("session", "")
                if sid and sid != (run.get("thread_id") or run.get("session_id")):
                    return None
                if params.get("join") is not True or (not sid and run.get("session_id")):
                    return None
                if params.get("model") and (params["model"] != run.get("model_id") or
                                            params.get("provider") != run.get("provider_id")):
                    return None
            if not self.inputs.enqueue(run, text, peer, parts, images):
                return None
            if self.app.active_run is run:
                self.app.chat_run._schedule_preview_refresh()
            self.publish(run)
            return self.snapshot(run)
        if method == "session.list":
            rows = []
            for item in self.sessions(root):
                rows.append({"id": item["id"], "title": self.clean(item["title"])[:180]})
                if len(rows) >= 200:
                    break
            return rows
        if method == "model.list":
            rows = []
            for provider in self.app.model_store.get("providers", []):
                for model in provider.get("models", []):
                    rows.append({"provider": provider["id"], "model": model["id"]})
            return rows
        if method in ["turn.interrupt", "approval.respond"]:
            if run is None or run["cwd"] != root or run["id"] != params.get("run"):
                return None
            if method == "turn.interrupt":
                if not can_share_turn(run):
                    return None
                client.stop_run(run, False)
                return True
            if not may_approve or self.approval is None or params.get("approval") != self.approval["key"]:
                return None
            return self.resolve(params.get("allow") is True)
        if method != "session.history" and method != "turn.start":
            return None
        sid = params.get("session", "")
        if not isinstance(sid, str):
            return None
        session = None
        if sid:
            for item in self.sessions(root):
                if item["id"] == sid:
                    session = item
                    break
            if session is None:
                return None
        if method == "session.history":
            if session is None:
                return None
            before = int(params.get("before", -1))
            if before != -1 and (before <= 0 or before > os.path.getsize(session["path"])):
                return None
            # A late subscriber receives the active turn from turn.subscribe.
            # Exclude its partially written rollout from the history page.
            if (run is not None and run["cwd"] == root and run.get("remote") and
                    sid == (run.get("thread_id") or run.get("session_id"))):
                end = run.get("history_end", 0)
                if before == -1 or before > end:
                    before = end
            page, cursor = codex_data.load_session_page(session["path"], before, 10)
            rows = []
            for entry in page:
                if entry["role"] in ["user", "assistant"]:
                    rows.append({"role": entry["role"], "text": self.clean(entry.get("text", ""))[:24000]})
            return {"messages": rows, "before": cursor}
        if run is not None or not isinstance(text, str) or not text.strip() or len(text) > 32000:
            return None
        choice = model_store.current_choice(self.app.model_store)
        if params.get("provider"):
            choice = self.model_choice(params)
            if choice is None:
                return None
        provider = ""
        if session is not None:
            provider = session.get("model_provider", "")
            if params.get("provider") and provider and provider != params["provider"]:
                return None
        options = {"approval": "on-request", "reviewer": "user", "permissions": ":workspace"}
        if parts:
            options["user_input"] = parts
            options["images"] = images
        history_end = os.path.getsize(session["path"]) if session is not None else 0
        run = client.start_run(root, text, sid, choice, "run", provider, options)
        if run.get("finished", False):
            return None
        run["remote"] = True
        run["history_end"] = history_end
        run["sender"] = peer
        self.app.show_toast("会话已开始，点击左侧远程图标查看")
        self.publish(run)
        return self.snapshot(run)

    def model_choice(self, params):
        for provider in self.app.model_store.get("providers", []):
            if provider["id"] == params.get("provider"):
                for model in provider.get("models", []):
                    if model["id"] == params.get("model"):
                        return {"provider": provider, "model": model}
        return None

    def snapshot(self, run):
        text = []
        for item in run.get("live_items", []):
            text.append(str(item.get("text", "")))
        if run.get("finished") and run.get("messages") and not run.get("supplements"):
            text = run["messages"]
        output = self.clean("\n".join(text))[:200000]
        inputs = []
        for item in run.get("supplements", []):
            # The first publication is synchronous with enqueue, before another
            # model event can arrive. Count characters after redaction.
            if "after" not in item:
                item["after"] = len(output)
            inputs.append({"text": self.clean(item["text"]),
                           "state": item["state"], "id": item["id"], "after": item["after"]})
        state = {"run": run["id"], "seq": self.sequence,
                 "inputs": inputs,
                 "interactive": can_share_turn(run), "model": run.get("actual_model") or run.get("model_id", ""),
                 "phase": run.get("status", ""), "detail": self.clean(run.get("status_detail", ""))[:512],
                 "session": run.get("thread_id") or run.get("session_id", ""),
                 "prompt": self.clean(run.get("prompt", "")),
                 "status": "等待审批" if self.approval else self.clean(run.get("status_text", "")),
                 "finished": run.get("finished", False),
                 "text": output}
        if self.approval is not None:
            state["detail"] = ""
            state["approval"] = self.approval
        return state

    def publish(self, run):
        self.sequence = self.sequence + 1
        self.host.workspace.devices.task_changed(run)
        self.app.win.invalidate()
        state = self.snapshot(run)
        view = self.host.workspace.remote
        if (view.hosted and view.host_root == run["cwd"] and view.thread and
                view.thread == state["session"] and run.get("remote")):
            view.hosted = run["id"]
        if view.hosted == run["id"]:
            view.update(state)
        self.host.send({"type": "turn", "root": run["cwd"], "state": state})

    def finish(self, run):
        for key in run.get("attachment_dirs", []):
            agentui.release_attachments(key)
        run["attachment_dirs"] = []
        self.approval = None
        self.host.workspace.devices.task_changed(run)
        if self.host.online or self.host.workspace.remote.hosted == run["id"]:
            self.publish(run)
        if run.get("remote", False) and not self.app.closing:
            self.app.show_toast("任务已结束")
            if self.app.project.get("path") == run["cwd"]:
                self.app.chat_sessions._refresh_sessions("", run["cwd"], self.app.new_session)
                self.app.chat_list.notify()
                size = self.app.design_client_size()
                self.app.chat_history._sync_chat_preview(size[0], size[1], False)

    def request_approval(self, target, obj):
        run = self.app.codex.current_run()
        if (run is None or not run.get("remote") or self.approval is not None or
                target is not run["conn"] or not self.host.online):
            return False
        eligible = self.host.workspace.remote.hosted == run["id"]
        for peer in self.approvers:
            if self.approvers[peer] == run["cwd"]:
                eligible = True
        if not eligible:
            return False
        params = obj.get("params", {})
        self.sequence = self.sequence + 1
        command = self.clean(params.get("command") or params.get("grantRoot") or "")
        reason = self.clean(params.get("reason") or "")
        if (not command and not reason) or len(command) > 8000 or len(reason) > 4096:
            return False
        self.approval = {"key": str(self.sequence), "method": obj["method"],
                         "reason": reason, "command": command}
        run["approval_id"] = obj["id"]
        self.deadline = time.time() + 120
        self.publish(run)
        self.app.win.after(120000, self.expire)
        return True

    def expire(self, ev):
        if self.approval is None:
            return
        remaining = self.deadline - time.time()
        if remaining > 0.2:
            self.app.win.after(int(remaining * 1000) + 1, self.expire)
        else:
            self.decline()

    def decline(self):
        if self.approval is not None:
            self.resolve(False)

    def resolve(self, allow):
        self.approval = None
        run = self.app.codex.current_run()
        if run is None:
            return False
        decision = "decline"
        if allow:
            decision = "accept"
        sent = self.app.codex._write_message(run["proc"], {"jsonrpc": "2.0",
                    "id": run["approval_id"], "result": {"decision": decision}})
        self.publish(run)
        return sent

    def git_status(self, root, ticket):
        if self.git is not None or not os.path.isdir(os.path.join(root, ".git")):
            self.reply(ticket, None, "请在空闲时选择 Git 仓库根目录")
            return
        self.git_lines = []
        self.git_ticket = ticket
        self.git = process.open(source_control.git_executable(),
                                ["--no-pager", "-c", "core.fsmonitor=false", "-c",
                                 "core.quotePath=false", "status", "--short", "--ignore-submodules=all"],
                                root, {"GIT_TERMINAL_PROMPT": "0"}, self.git_event)
        if self.git is None or self.git.pid() <= 0:
            self.git = None
            self.reply(ticket, None, "Git 不可用")
            return
        self.git.close_stdin()

    def git_event(self, ev):
        if self.git is None or self.git.pid() != ev.get("pid"):
            return
        if ev.get("event") == "stdout" and len(self.git_lines) < 500:
            self.git_lines.append(ev.get("text", ""))
        if ev.get("event") == "exit":
            self.git = None
            if ev.get("code") == 0:
                self.reply(self.git_ticket, self.git_lines)
            else:
                self.reply(self.git_ticket, None, "Git 读取失败")
