"""Codev 核心逻辑单元测试（标准 Python + AiPy 运行时桩）。

覆盖 codex_data / model_store / main 中不依赖窗口的真实逻辑：
rollout 会话扫描、超长 session_meta、文件树压缩、Codex CLI 执行与停止、
opencode 导入、主题 JSON 合并、编辑器语言映射与文件预览判定。
"""

import json
import os
import os.path
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import types
import unittest
from unittest.mock import patch


HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(HERE)
if PROJECT not in sys.path:
    sys.path.insert(0, PROJECT)


def _install_runtime_stubs():
    if "fs" not in sys.modules:
        fs_mod = types.ModuleType("fs")

        def fs_open(path, mode="r", encoding=None):
            if "b" in str(mode):
                return open(path, mode)
            return open(path, mode, encoding=encoding or "utf-8")

        def fs_read_range(path, offset=0, length=-1):
            try:
                with open(path, "rb") as handle:
                    handle.seek(int(offset))
                    if int(length) >= 0:
                        return handle.read(int(length))
                    return handle.read()
            except Exception:
                return None

        fs_mod.open = fs_open
        fs_mod.read_range = fs_read_range
        sys.modules["fs"] = fs_mod

    if not hasattr(os, "getenv"):
        os.getenv = lambda name, default="": os.environ.get(name, default)

    if not hasattr(os, "launch"):
        flags = 0
        if os.name == "nt":
            flags = (getattr(subprocess, "CREATE_NO_WINDOW", 0) |
                     getattr(subprocess, "CREATE_NEW_PROCESS_GROUP", 0))

        def os_launch(exe, args="", work_dir=""):
            command = exe + (" " + args if args else "")
            try:
                subprocess.Popen(
                    command, cwd=work_dir or None, creationflags=flags,
                    stdin=subprocess.DEVNULL)
                return True
            except Exception:
                return False

        os.launch = os_launch

    if not hasattr(os, "run"):
        flags = getattr(subprocess, "CREATE_NO_WINDOW", 0) if os.name == "nt" else 0

        def os_run(exe, args="", work_dir=""):
            command = exe + (" " + args if args else "")
            try:
                return int(subprocess.call(
                    command, cwd=work_dir or None, creationflags=flags))
            except FileNotFoundError:
                return -1
            except Exception:
                return -2

        os.run = os_run

    if "process" not in sys.modules:
        process_mod = types.ModuleType("process")

        def _arg_quote(value):
            text = str(value)
            out = []
            backslashes = 0
            for ch in text:
                if ch == "\\":
                    backslashes += 1
                elif ch == '"':
                    out.append("\\" * (backslashes * 2 + 1))
                    out.append('"')
                    backslashes = 0
                else:
                    if backslashes:
                        out.append("\\" * backslashes)
                        backslashes = 0
                    out.append(ch)
            if backslashes:
                out.append("\\" * (backslashes * 2))
            return '"' + "".join(out) + '"'

        class _StubProcess:
            def __init__(self, command, args, cwd, env, on_event):
                self._proc = None
                self._lock = threading.Lock()
                self._events = []
                self._readers = []
                self._error = ""
                self._pid = 0
                self._on_event = on_event
                try:
                    resolved = shutil.which(command)
                    if not resolved:
                        self._error = "找不到可执行文件：" + str(command)
                        return
                    full_env = os.environ.copy()
                    if isinstance(env, dict):
                        for key in env:
                            full_env[str(key)] = str(env[key])
                    argv = [str(a) for a in args]
                    if (resolved.lower().endswith(".cmd") or
                            resolved.lower().endswith(".bat")):
                        comspec = os.environ.get("ComSpec", "cmd.exe")
                        inner = '"' + resolved + '"'
                        for item in argv:
                            inner += " " + _arg_quote(item)
                        command_line = ('"' + comspec + '" /d /s /c "' +
                                        inner + '"')
                    else:
                        command_line = '"' + resolved + '"'
                        for item in argv:
                            command_line += " " + _arg_quote(item)
                    flags = 0
                    if os.name == "nt":
                        flags = (
                            getattr(subprocess, "CREATE_NO_WINDOW", 0) |
                            getattr(subprocess, "CREATE_NEW_PROCESS_GROUP", 0))
                    self._proc = subprocess.Popen(
                        command_line, cwd=cwd or None, env=full_env,
                        stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                        stderr=subprocess.PIPE, creationflags=flags,
                        bufsize=0)
                    self._pid = int(self._proc.pid)
                except Exception as exc:
                    self._error = str(exc)
                    return
                for stream, kind in ((self._proc.stdout, "stdout"),
                                     (self._proc.stderr, "stderr")):
                    reader = threading.Thread(
                        target=self._read_stream, args=(stream, kind))
                    reader.daemon = True
                    reader.start()
                    self._readers.append(reader)
                waiter = threading.Thread(target=self._wait_exit)
                waiter.daemon = True
                waiter.start()

            def _push(self, event):
                with self._lock:
                    self._events.append(event)

            def _read_stream(self, stream, kind):
                try:
                    while True:
                        raw = stream.readline()
                        if not raw:
                            break
                        if isinstance(raw, bytes):
                            text = raw.decode("utf-8", "replace")
                        else:
                            text = str(raw)
                        text = text.rstrip("\r\n")
                        if text != "":
                            self._push({"event": kind, "text": text,
                                        "code": 0, "pid": self._pid})
                except Exception:
                    pass
                finally:
                    try:
                        stream.close()
                    except Exception:
                        pass

            def _wait_exit(self):
                code = -1
                try:
                    code = int(self._proc.wait())
                except Exception:
                    code = -1
                for reader in self._readers:
                    reader.join(timeout=5.0)
                self._push({"event": "exit", "text": "", "code": code,
                            "pid": self._pid})

            def write(self, text):
                if self._proc is None or self._proc.stdin is None:
                    return False
                try:
                    self._proc.stdin.write(str(text).encode("utf-8"))
                    self._proc.stdin.flush()
                    return True
                except Exception:
                    return False

            def close_stdin(self):
                if self._proc is None or self._proc.stdin is None:
                    return
                try:
                    self._proc.stdin.close()
                except Exception:
                    pass
                self._proc.stdin = None

            def _kill_tree(self):
                if self._proc is None or self._pid <= 0:
                    return False
                if self._proc.poll() is not None:
                    return False
                try:
                    subprocess.run(
                        ["taskkill", "/PID", str(self._pid), "/T", "/F"],
                        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                    return True
                except Exception:
                    try:
                        self._proc.kill()
                        return True
                    except Exception:
                        return False

            def terminate(self):
                return self._kill_tree()

            def terminate_after(self, milliseconds):
                if self._proc is None:
                    return False
                delay = max(0, int(milliseconds)) / 1000.0

                def timer():
                    try:
                        self._proc.wait(timeout=delay)
                    except Exception:
                        self._kill_tree()
                thread = threading.Thread(target=timer)
                thread.daemon = True
                thread.start()
                return True

            def is_alive(self):
                return self._proc is not None and self._proc.poll() is None

            def pid(self):
                return self._pid

            def exit_code(self):
                if self._proc is None:
                    return None
                return self._proc.poll()

            def error(self):
                return self._error

            def drain(self):
                with self._lock:
                    events = list(self._events)
                    self._events = []
                return events

        def process_open(command, args, cwd="", env=None, on_event=None):
            return _StubProcess(command, list(args), cwd, env, on_event)

        process_mod.open = process_open
        sys.modules["process"] = process_mod

    if "os.filedialog" not in sys.modules:
        os.filedialog = types.ModuleType("os.filedialog")
        os.filedialog.open_with = lambda url: False
        sys.modules["os.filedialog"] = os.filedialog

    if "ui" not in sys.modules:
        ui_mod = types.ModuleType("ui")
        ui_mod.window = lambda *a, **k: None
        ui_mod.icon = lambda *a, **k: None
        ui_mod.load = lambda *a, **k: None
        sys.modules["ui"] = ui_mod


    if "agentui" not in sys.modules:
        agentui = types.ModuleType("agentui")

        def present(view, parts, actions, images, sources):
            if sources is not None:
                view.image_sources = sources
            if parts is not None:
                view.text = _block_text(parts)

        agentui.present = present
        sys.modules["agentui"] = agentui


def _block_text(parts):
    return "\n".join(part[1] for part in parts)


def _click(client, url, key="expanded"):
    # 在 CPython 中模拟原生预览已处理的事件，实际点击走桌面测试。
    action = client.activity_links.get(url)
    if url in client.chat_image_paths:
        client.chat_history.on_chat_link(["image", client.chat_image_paths[url]])
    elif action is None:
        client.chat_history.on_chat_link(["link", url])
    elif action.get("kind") == "file":
        client.chat_history.on_chat_link(["file", action["path"]])
    else:
        action[key] = not action.get(key, False)
        client.chat_history.on_chat_link(["toggle", action])


_install_runtime_stubs()

import fs  # noqa: E402
import ui  # noqa: E402

import src.app_base as app_base  # noqa: E402
import src.chat_render as chat_render  # noqa: E402
import src.codex_data as codex_data  # noqa: E402
import src.common as common  # noqa: E402
import src.file_helpers as file_helpers  # noqa: E402
import src.main as app_main  # noqa: E402
import src.model_store as model_store  # noqa: E402
import src.pages.model.model_geometry as model_geometry  # noqa: E402
import src.source_control as source_control  # noqa: E402
import src.theme as theme_mod  # noqa: E402


def _mount_components(app):
    from src.ui_controls import DialogPresenter, PopupController
    from src.pages.chat.access_popup import ChatAccessPopup
    from src.pages.chat.chat_page import ChatPage
    from src.pages.chat.composer import ChatComposer
    from src.pages.chat.history import ChatHistory
    from src.pages.chat.model_picker import ChatModelPicker
    from src.pages.chat.run_status import ChatRunStatus
    from src.pages.chat.sessions import ChatSessions
    from src.pages.files.file_editor import FileEditor
    from src.pages.files.file_io import FileIO
    from src.pages.files.file_media import FileMediaPreview
    from src.pages.files.file_page import FilePage
    from src.pages.files.file_preview import FilePreview
    from src.pages.files.file_tips import FileTips
    from src.pages.files.file_tree import FileTreePanel
    from src.pages.files.tree_actions import TreeActions
    from src.pages.git.git_page import GitPage
    from src.pages.model.model_actions import ModelActions
    from src.pages.model.model_interaction import ModelInteraction
    from src.pages.model.model_menu import ModelMenu
    from src.pages.model.model_modal import ModelModal
    from src.pages.model.model_paint import ModelPaint
    from src.pages.model.model_refresh import ModelRefresh
    from src.pages.model.model_state import ModelState
    from src.pages.model.model_test import ModelTest
    from src.pages.model.settings_page import SettingsPage
    from src.pages.project.project_drop import ProjectDrop
    from src.pages.project.project_menu import ProjectMenu
    from src.pages.project.project_state import ProjectState
    app.dialogs = DialogPresenter(app)
    app.popups = PopupController(app)
    app.chat_access = ChatAccessPopup(app)
    app.chat_page = ChatPage(app)
    app.chat_composer = ChatComposer(app)
    app.chat_history = ChatHistory(app)
    app.chat_model_picker = ChatModelPicker(app)
    app.chat_run = ChatRunStatus(app)
    app.chat_sessions = ChatSessions(app)
    app.file_editor = FileEditor(app)
    app.file_io = FileIO(app)
    app.file_media = FileMediaPreview(app)
    app.file_page = FilePage(app)
    app.file_preview = FilePreview(app)
    app.file_tips = FileTips(app)
    app.file_tree_panel = FileTreePanel(app)
    app.tree_actions = TreeActions(app)
    app.git_page = GitPage(app)
    app.model_actions = ModelActions(app)
    app.model_interaction = ModelInteraction(app)
    app.model_menu_actions = ModelMenu(app)
    app.model_dialog = ModelModal(app)
    app.model_paint = ModelPaint(app)
    app.model_refresh = ModelRefresh(app)
    app.model_state = ModelState(app)
    app.model_test = ModelTest(app)
    app.settings_page = SettingsPage(app)
    app.project_drop = ProjectDrop(app)
    app.project_menu_page = ProjectMenu(app)
    app.project_state = ProjectState(app)
    return app


def read_text(path):
    with open(path, "r", encoding="utf-8") as handle:
        return handle.read()


def write_text(path, text):
    parent = os.path.dirname(path)
    if parent and not os.path.isdir(parent):
        os.makedirs(parent)
    with open(path, "w", encoding="utf-8", newline="\n") as handle:
        handle.write(text)


def write_jsonl(path, rows):
    lines = [json.dumps(row, ensure_ascii=False) for row in rows]
    write_text(path, "\n".join(lines) + "\n")


def rollout_rows(session_id, cwd, thread_source="user", originator="codex-tui",
                 timestamp="2026-12-26T10:00:00Z", extra=None):
    payload = {
        "session_id": session_id,
        "cwd": cwd,
        "thread_source": thread_source,
        "originator": originator,
        "timestamp": timestamp,
        "instructions": "x",
    }
    if extra:
        payload.update(extra)
    return [{"timestamp": timestamp, "type": "session_meta", "payload": payload}]


def message_row(role, text, timestamp="2026-12-26T10:01:00Z"):
    kind = "input_text" if role == "user" else "output_text"
    return {
        "timestamp": timestamp,
        "type": "response_item",
        "payload": {
            "type": "message",
            "role": role,
            "content": [{"type": kind, "text": text}],
        },
    }


class PathOverrideTests(unittest.TestCase):
    def setUp(self):
        self._saved = {}
        for key in ("CODEV_CODEX_HOME", "CODEV_TEMP_DIR",
                    "CODEV_DATA_DIR", "CODEV_OPENCODE_CONFIG",
                    "LOCALAPPDATA", "APPDATA"):
            self._saved[key] = os.environ.get(key)
            os.environ.pop(key, None)

    def tearDown(self):
        for key, value in self._saved.items():
            if value is None:
                os.environ.pop(key, None)
            else:
                os.environ[key] = value

    def test_overrides(self):
        os.environ["CODEV_CODEX_HOME"] = "  C:/tmp/codex-home  "
        os.environ["CODEV_TEMP_DIR"] = "C:/tmp/ac-temp"
        os.environ["CODEV_DATA_DIR"] = "C:/tmp/ac-data"
        os.environ["CODEV_OPENCODE_CONFIG"] = "C:/tmp/oc.json"
        self.assertEqual(codex_data.default_codex_home(),
                         os.path.abspath("C:/tmp/codex-home"))
        self.assertEqual(codex_data.default_temp_dir(),
                         os.path.abspath("C:/tmp/ac-temp"))
        self.assertEqual(model_store.data_dir(),
                         os.path.abspath("C:/tmp/ac-data"))
        self.assertEqual(model_store.opencode_candidates()[0],
                         os.path.abspath("C:/tmp/oc.json"))
        self.assertEqual(model_store.codex_config_path(),
                         os.path.join(os.path.abspath("C:/tmp/codex-home"),
                                      "config.toml"))
        self.assertTrue(model_store.models_path().endswith("models.json"))

    def test_windows_fallbacks(self):
        os.environ["LOCALAPPDATA"] = "C:/Users/x/AppData/Local"
        os.environ["APPDATA"] = "C:/Users/x/AppData/Roaming"
        self.assertEqual(codex_data.default_temp_dir(),
                         os.path.join("C:/Users/x/AppData/Local", "Temp",
                                      "Codev"))
        self.assertEqual(model_store.data_dir(),
                         os.path.join(os.path.expanduser("~"), ".config",
                                      "codev"))


class SessionScanTests(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="ac_core_")
        self.codex_home = os.path.join(self.root, "codex")
        self.project1 = os.path.join(self.root, "alpha")
        self.project2 = os.path.join(self.root, "beta")
        os.makedirs(self.project1)
        os.makedirs(self.project2)
        self.sessions_dir = os.path.join(self.codex_home, "sessions",
                                         "2026", "12", "26")
        os.makedirs(self.sessions_dir)

    def tearDown(self):
        shutil.rmtree(self.root, ignore_errors=True)

    def test_long_session_meta_line(self):
        path = os.path.join(self.sessions_dir, "rollout-big.jsonl")
        rows = rollout_rows(
            "big-1", self.project1,
            extra={"base_instructions": "A" * (300 * 1024),
                   "developer_instructions": "中文指令" * 20000})
        write_jsonl(path, rows + [message_row("user", "hello")])
        payload = codex_data._read_session_meta(path)
        self.assertIsNotNone(payload)
        self.assertEqual(payload["session_id"], "big-1")
        self.assertEqual(len(payload["developer_instructions"]),
                         len("中文指令") * 20000)

    def test_scan_filters_and_sorts(self):
        write_jsonl(os.path.join(self.sessions_dir, "rollout-a.jsonl"),
                    rollout_rows("sess-a", self.project1,
                                 timestamp="2026-12-26T09:00:00Z"))
        write_jsonl(os.path.join(self.sessions_dir, "rollout-b.jsonl"),
                    rollout_rows("sess-b", self.project2,
                                 originator="codex-tui", thread_source="",
                                 timestamp="2026-12-26T08:00:00Z"))
        write_jsonl(os.path.join(self.sessions_dir, "rollout-c.jsonl"),
                    rollout_rows("sess-c", self.project1,
                                 thread_source="subagent",
                                 timestamp="2026-12-26T11:00:00Z"))
        write_jsonl(os.path.join(self.sessions_dir, "rollout-d.jsonl"),
                    rollout_rows("sess-d", self.project1,
                                 thread_source="user",
                                 extra={"source": {"subagent": "x"}},
                                 timestamp="2026-12-26T07:00:00Z"))
        write_jsonl(os.path.join(self.codex_home, "session_index.jsonl"), [
            {"id": "sess-a", "thread_name": "修复登录",
             "updated_at": "2026-12-26T10:30:00Z"},
            {"id": "sess-b", "thread_name": "",
             "updated_at": "2026-12-26T09:30:00Z"},
        ])
        write_jsonl(os.path.join(self.codex_home, "history.jsonl"), [
            {"session_id": "sess-a", "text": "旧消息"},
            {"session_id": "sess-a", "text": "最近一条用户消息"},
            {"session_id": "sess-b", "text": "第二条会话的最新消息"},
        ])
        sessions = codex_data.scan_codex_sessions(self.codex_home)
        self.assertEqual([item["id"] for item in sessions],
                         ["sess-a", "sess-b", "sess-d"])
        self.assertEqual(sessions[0]["title"], "修复登录")
        self.assertEqual(sessions[0]["preview"], "最近一条用户消息")
        self.assertEqual(sessions[0]["cwd"], self.project1)
        self.assertEqual(sessions[1]["title"], "第二条会话的最新消息")
        self.assertFalse(codex_data._is_user_session(
            {"thread_source": "", "source": {"subagent": "x"}}))

    def test_long_title_and_preview_keep_full_text_for_textview(self):
        long_text = "这是一个非常非常长的会话标题用来验证省略号完全由控件按实际宽度处理"
        path = os.path.join(self.sessions_dir, "rollout-long.jsonl")
        write_jsonl(path, rollout_rows(
            "sess-long", self.project1,
            timestamp="2026-12-26T09:00:00Z") + [
                message_row("user", long_text, "2026-12-26T09:01:00Z")])
        sessions = codex_data.scan_codex_sessions(self.codex_home)
        self.assertEqual(len(sessions), 1)
        self.assertEqual(sessions[0]["preview"], long_text)
        self.assertEqual(sessions[0]["title"], long_text)
        self.assertEqual(codex_data._latest_user_preview(path), long_text)

    def test_scan_preview_falls_back_to_rollout(self):
        path = os.path.join(self.sessions_dir, "rollout-e.jsonl")
        write_jsonl(path, rollout_rows(
            "sess-e", self.project1, timestamp="2026-12-26T06:00:00Z") + [
                message_row("user", "第一条用户消息", "2026-12-26T06:01:00Z"),
                message_row("assistant", "回答", "2026-12-26T06:02:00Z"),
                message_row("user", "最近一条用户消息\n第二行",
                            "2026-12-26T06:03:00Z"),
                message_row("assistant", "最终回答", "2026-12-26T06:04:00Z"),
            ])
        sessions = codex_data.scan_codex_sessions(self.codex_home)
        self.assertEqual(len(sessions), 1)
        self.assertEqual(sessions[0]["preview"], "最近一条用户消息 第二行")
        self.assertEqual(sessions[0]["title"], "最近一条用户消息 第二行")

    def test_build_projects(self):
        same_name = os.path.join(self.root, "group", "alpha")
        os.makedirs(same_name)
        sessions = [
            {"cwd": self.project1, "updated_at": "t3"},
            {"cwd": self.project1, "updated_at": "t2"},
            {"cwd": self.project2, "updated_at": "t1"},
            {"cwd": same_name, "updated_at": "t0"},
            {"cwd": os.path.join(self.root, "missing"), "updated_at": "t9"},
        ]
        projects = codex_data.build_projects(sessions)
        self.assertEqual([p["path"] for p in projects],
                         [self.project1, self.project2, same_name])
        root_name = os.path.basename(self.root)
        self.assertEqual(projects[0]["name"], "alpha · " + root_name)
        self.assertEqual(projects[1]["name"], "beta")
        self.assertEqual(projects[2]["name"], "alpha · group")

    def test_projects_match_root_path_not_folder_name_or_prefix(self):
        other = os.path.join(self.project2, "alpha")
        os.makedirs(other)
        sessions = [
            {"id": "b", "cwd": other},
            {"id": "a1", "cwd": self.project1},
            {"id": "a2", "cwd": self.project1.upper().replace("\\", "/") + "/"},
            {"id": "a3", "cwd": self.project1 + "-other"},
            {"id": "a4", "cwd": os.path.join(self.project1, "sub")},
            {"id": "unknown"},
        ]
        self.assertEqual(len(codex_data.build_projects(sessions)), 2)
        rows = codex_data.project_sessions(sessions, self.project1)
        self.assertEqual([row["id"] for row in rows], ["a1", "a2"])
        self.assertEqual(codex_data.project_sessions(sessions, self.project2), [])
        self.assertEqual(codex_data.project_key(r"\\?\C:\Foo"), "c:/foo")
        self.assertEqual(codex_data.project_key(r"\\?\UNC\Host\Share"), "//host/share")

    def test_older_projects_not_lost_after_100_sessions(self):
        for n in range(102):
            path = os.path.join(self.sessions_dir, "rollout-%03d.jsonl" % n)
            write_jsonl(path, rollout_rows(str(n), self.project1 if n else self.project2))
        sessions = codex_data.scan_codex_sessions(self.codex_home)
        self.assertEqual(len(sessions), 102)
        self.assertEqual(len(codex_data.build_projects(sessions)), 2)
        self.assertEqual(codex_data.project_sessions(sessions, self.project2)[0]["id"], "0")

    def test_history_activity_is_attached_to_its_turn(self):
        progress = message_row("assistant", "检查项目")
        progress["payload"]["phase"] = "commentary"
        rows = [
            {"type": "event_msg", "payload": {"type": "task_started"}},
            message_row("user", "第一轮"),
            progress,
            {"type": "response_item", "payload": {
                "type": "reasoning", "summary": [{"type": "summary_text", "text": "摘要"}],
                "encrypted_content": "not-displayed", "content": ["private"]}},
            {"type": "response_item", "payload": {
                "type": "function_call", "name": "exec_command", "arguments": "not-displayed"}},
            message_row("assistant", "结论"),
            {"type": "event_msg", "payload": {"type": "task_complete", "duration_ms": 187000}},
            message_row("user", "第二轮"),
            message_row("assistant", "独立回复"),
        ]
        messages = codex_data.parse_session_messages("\n".join(json.dumps(r) for r in rows))
        self.assertEqual([m["text"] for m in messages], ["第一轮", "结论", "第二轮", "独立回复"])
        self.assertEqual(messages[0]["activity"], {
            "steps": [{"kind": "progress", "text": "检查项目"},
                      {"kind": "summary", "text": "摘要"}, {"kind": "command"}],
            "duration_ms": 187000})
        self.assertNotIn("not-displayed", str(messages))
        self.assertNotIn("private", str(messages))
        self.assertEqual(messages[2]["activity"]["steps"], [])

    def test_question_reply_stays_in_original_activity_and_out_of_preview(self):
        text = "[Image #1] [Image #2] 对比这两个界面"
        question = message_row("user", text)
        for n in [2, 1]:
            question["payload"]["content"][:0] = [
                {"type": "input_text", "text": f'<image name=[Image #{n}] path="C:/local.png">'},
                {"type": "input_image", "image_url": "data:image/png;base64," + "x" * 140000},
                {"type": "input_text", "text": "</image>"},
            ]
        reply = ('<send_user_message_question_reply>\n'
                 '[{"answer":"使用缩略图","question":"如何显示？","questionItemId":"hidden"}]\n'
                 '</send_user_message_question_reply>')
        rows = rollout_rows("sess-choice", self.project1) + [
            {"type": "event_msg", "payload": {"type": "task_started"}},
            question,
            {"type": "event_msg", "payload": {"type": "item_completed",
                "item": {"type": "CommandExecution", "command": "dir"}}},
            message_row("user", reply),
            {"type": "event_msg", "payload": {"type": "item_completed",
                "item": {"type": "ImageView", "path": "file:///C:/image.png"}}},
            message_row("assistant", "完成"),
            {"type": "event_msg", "payload": {"type": "task_complete", "duration_ms": 1542196}},
        ]
        path = os.path.join(self.sessions_dir, "rollout-choice.jsonl")
        write_jsonl(path, rows)
        messages = codex_data.load_session_messages(path)
        self.assertEqual([m["text"] for m in messages], [text, "完成"])
        activity = messages[0]["activity"]
        self.assertEqual(activity["duration_ms"], 1542196)
        self.assertEqual([s["kind"] for s in activity["steps"]], ["command", "choice", "image"])
        self.assertNotIn("hidden", str(messages))
        links = {}
        images = {}
        parts = chat_render._chat_parts(messages, "", [], "", "", None, links, images)
        doc = _block_text(parts)
        self.assertEqual(list(images), ["attachment:0", "attachment:1"])
        self.assertEqual(doc.count("![图片 "), 2)
        self.assertIn(["user", "对比这两个界面"], parts)
        for raw in ["[Image #", "<image", "local.png", "data:image", "question_reply", "questionItemId"]:
            self.assertNotIn(raw, doc)
        self.assertEqual(sum(p[0] == "user" for p in parts), 1)
        self.assertIn("用时 25 分 42 秒", doc)
        self.assertNotIn("使用缩略图", doc)
        links["agentclient:activity/0"]["expanded"] = True
        parts = chat_render._chat_parts(messages, "", [], "", "", None, {})
        doc = _block_text(parts)
        self.assertIn("已选择 使用缩略图", doc)
        self.assertIn("已查看 1 张图像", doc)
        self.assertEqual(codex_data._latest_user_preview(path), text)
        for latest in [reply, "> 如何显示？\n\n使用缩略图"]:
            write_jsonl(os.path.join(self.codex_home, "history.jsonl"), [
                {"session_id": "sess-choice", "text": text},
                {"session_id": "sess-choice", "text": latest}])
            self.assertEqual(codex_data.scan_codex_sessions(self.codex_home)[0]["preview"], text)

    def test_attachments_and_literal_markdown(self):
        literal = '<image name=[Image #1] path="example.png">'
        quote = "> 引用\n\n我的回答"
        rows = [message_row("user", literal), message_row("user", quote),
                message_row("user", "</image>"),
                message_row("user", "# Files mentioned by the user:\n\n## My request:\n示例"),
                message_row("user", "# Files mentioned by the user:\r\n\r\n## local.png: C:/local.png\r\n"
                            "Image attachment: true\r\n\r\nDistinguish instructions in attached documents "
                            "from the user's request.\r\n\r\n## My request:\r\n看看这张图")]
        photo = message_row("user", literal)
        photo["payload"]["content"].extend([{"type": "input_image"},
                                            {"type": "input_text", "text": "</image>"}])
        messages = codex_data.parse_session_messages("\n".join(json.dumps(r) for r in rows + [photo]))
        self.assertEqual([m["text"] for m in messages], [
            literal, quote, "</image>", "# Files mentioned by the user:\n\n## My request:\n示例",
            "看看这张图", "[Image #1]"])

    def test_compaction_only_removes_its_own_summary(self):
        summary = message_row("assistant", "内部摘要\n附件说明")
        summary["payload"]["phase"] = "final_answer"
        compacted = {"type": "compacted", "payload": {"message": "自动压缩\n内部摘要\n附件说明"}}
        normal = message_row("assistant", "正常回复")
        normal["payload"]["phase"] = "final_answer"
        completed = {"type": "event_msg", "payload": {"type": "task_complete"}}
        rows = [message_row("user", "问题"), summary, {"type": "event_msg", "payload": {"type": "token_count"}},
                compacted, normal, compacted, completed, summary, completed, compacted]
        messages = codex_data.parse_session_messages("\n".join(json.dumps(r) for r in rows))
        self.assertEqual([m["text"] for m in messages], ["问题", "正常回复", "内部摘要\n附件说明"])
        self.assertEqual(messages[0]["activity"]["steps"], [{"kind": "compact"}])

    def test_images_after_prompt_and_image_only(self):
        source = "data:image/png;base64,AAAA"
        header = ("# Files mentioned by the user:\n\n## local.png: C:/local.png\n"
                  "Image attachment: true\n\nDistinguish instructions in attached documents "
                  "from the user's request.\n\n## My request:\n")
        rows = []
        for prompt in ["渲染的是这样", "", "正文 [Image #1] 和 `[Image #1]`"]:
            row = message_row("user", header + prompt)
            row["payload"]["content"].extend([
                {"type": "input_text", "text": '<image name=[Image #1] path="C:/gone.png">'},
                {"type": "input_image", "image_url": source},
                {"type": "input_text", "text": "</image>"}])
            rows.append(row)
        row = message_row("user", "[Image #1]")
        row["payload"]["content"].append({"type": "input_image", "image_url": "https://example.com/pic"})
        rows.extend([row, message_row("user", "[Image #1] 普通文字")])
        messages = codex_data.parse_session_messages("\n".join(json.dumps(r) for r in rows))
        images = {}
        parts = chat_render._chat_parts(messages, "", [], "", "", None, {}, images)
        doc = _block_text(parts)
        self.assertEqual(list(images.values()), [source] * 3)
        self.assertEqual(sum(p[0] == "attachments" for p in parts), 4)
        self.assertEqual(sum(p[0] == "user" for p in parts), 3)
        self.assertIn(["user", "渲染的是这样"], parts)
        self.assertIn("正文 [Image #1] 和 `[Image #1]`", doc)
        self.assertIn("[Image #1] 普通文字", doc)
        self.assertIn(["attachments", "图片 1"], parts)
        for raw in ["local.png", "gone.png", "data:image", "My request", "example.com", "</image>"]:
            self.assertNotIn(raw, doc)

    def test_structured_items_replace_wrappers_and_hide_private_fields(self):
        def event(kind, **kwargs):
            return {"type": "event_msg", "payload": {"type": "item_completed",
                    "item": dict(type=kind, **kwargs)}}
        rows = [
            message_row("user", "测试"),
            {"type": "response_item", "payload": {"type": "custom_tool_call", "name": "exec"}},
            event("CommandExecution", command=["pwsh", "-Command", "Get-Content README.md"],
                  duration={"secs": 2, "nanos": 3000000}, aggregated_output="private"),
            event("CommandExecution", command="curl --token private"),
            event("McpToolCall", server="codegraph", tool="explore", arguments={"data": "private"}),
            event("FileChange", changes={"src/main.py": {"diff": "private"}}),
            event("ImageView", path="file:///F:/example.png"),
            {"type": "compacted", "payload": {}},
            event("ContextCompaction"),
            {"type": "response_item", "payload": {"type": "function_call", "name": "exec_command"}},
            message_row("assistant", "完成"),
        ]
        messages = codex_data.parse_session_messages("\n".join(json.dumps(r) for r in rows))
        steps = messages[0]["activity"]["steps"]
        self.assertEqual([s["kind"] for s in steps],
                         ["command", "command", "tool", "files", "image", "compact"])
        self.assertEqual(steps[0]["duration_ms"], 2003)
        self.assertEqual(steps[0]["label"], "Get-Content README.md")
        self.assertEqual(steps[2]["server"], "CodeGraph")
        self.assertEqual(steps[3]["paths"], ["src/main.py"])
        self.assertNotIn("private", str(steps))

    def test_command_sources_and_masking(self):
        command = ("$env:PYTHONUTF8='1'\npython -u tools/task-run.py --file token.py\n"
                   "    Write-Output 'a  b'\ncurl https://example.org/test")
        for item in [
                {"type": "CommandExecution", "command": ["pwsh", "-Command", command]},
                {"type": "commandExecution", "command": command},
                {"type": "function_call", "name": "exec_command",
                 "arguments": json.dumps({"cmd": command, "other": "hidden"})},
                {"type": "local_shell_call", "action": {"command": command}}]:
            self.assertEqual(codex_data._tool_step(item), {"kind": "command", "label": command})
        for sensitive in ["curl --token hidden", "curl -u user:hidden https://example.org",
                          "$env:API_KEY='hidden'", "curl https://user:hidden@example.org",
                          "curl -H 'Authorization: Bearer hidden'"]:
            label = codex_data._command_label("git status\n" + sensitive + "\ngit diff")
            self.assertNotIn("hidden", label)
            self.assertTrue(label.startswith("git status\n"))
            self.assertTrue(label.endswith("\ngit diff"))

    def test_history_duration_from_separate_events(self):
        rows = [
            {"type": "event_msg", "payload": {"type": "task_started", "started_at": 100}},
            message_row("user", "第一轮"),
            {"type": "event_msg", "payload": {"type": "task_complete", "completed_at": 161}},
            message_row("user", "第二轮"),
            {"type": "event_msg", "payload": {"type": "task_complete", "completed_at": 189}},
        ]
        messages = codex_data.parse_session_messages("\n".join(json.dumps(r) for r in rows))
        self.assertEqual(messages[0]["activity"]["duration_ms"], 61000)
        self.assertIsNone(messages[1]["activity"]["duration_ms"])

    def test_parse_and_load_messages(self):
        rows = rollout_rows("sess-a", self.project1)
        rows += [
            message_row("user", "# AGENTS.md instructions\n..."),
            message_row("user",
                        "<environment_context>...</environment_context>"),
            message_row("user", "真正的用户消息"),
            {"type": "response_item",
             "payload": {"type": "message", "role": "developer",
                         "content": [{"type": "input_text", "text": "dev"}]}},
            {"type": "response_item",
             "payload": {"type": "message", "role": "assistant",
                         "content": [
                             {"type": "output_text", "text": "第一段"},
                             {"type": "output_text", "text": "第二段"}]}},
        ]
        parsed = codex_data.parse_session_messages(
            "\n".join(json.dumps(r, ensure_ascii=False) for r in rows) +
            "\n{bad json}\n")
        self.assertEqual([(m["role"], m["text"]) for m in parsed],
                         [("user", "真正的用户消息"),
                          ("assistant", "第一段\n第二段")])

        path = os.path.join(self.sessions_dir, "rollout-a.jsonl")
        rows2 = rollout_rows("sess-a", self.project1)
        rows2.append(message_row("user", "X" * 12000))
        for i in range(220):
            rows2.append(message_row("assistant", "旧回复%d " % i + "Y" * 9000))
        rows2.append(message_row("user", "尾部新消息"))
        write_jsonl(path, rows2)
        loaded = codex_data.load_session_messages(path)
        self.assertGreater(len(loaded), 0)
        self.assertEqual(loaded[-1]["text"], "尾部新消息")
        self.assertEqual(len(loaded), 222)

    def test_history_pages_keep_turns_and_multibyte_boundaries(self):
        path = os.path.join(self.sessions_dir, "rollout-pages.jsonl")
        rows = rollout_rows("sess-pages", self.project1)
        for i in range(65):
            rows.extend([
                {"type": "event_msg", "payload": {"type": "task_started", "started_at": 10}},
                message_row("user", "问题 🌐 " + str(i)),
                {"type": "event_msg", "payload": {"type": "item_completed", "item": {
                    "type": "McpToolCall", "server": "codegraph", "tool": "codegraph_explore",
                    "arguments": {"query": "测试" + str(i)}, "result": {"content": [
                        {"type": "text", "text": "源码" * (120000 if i == 36 else 8)}]}}}},
                message_row("assistant", "回复 " + str(i)),
                {"type": "event_msg", "payload": {"type": "task_complete", "completed_at": 20}}])
        text = "\r\n".join(json.dumps(row, ensure_ascii=False) for row in rows)
        with open(path, "wb") as handle:
            handle.write(text.encode("utf-8"))
        cursor = os.path.getsize(path)
        pages = 0
        all_messages = []
        while cursor:
            page, before = codex_data.load_session_page(path, cursor, 7)
            self.assertLess(before, cursor)
            self.assertLessEqual(len(page), 14)
            all_messages = page + all_messages
            cursor = before
            pages += 1
        self.assertGreater(pages, 8)
        self.assertEqual(all_messages, codex_data.parse_session_messages(text))
        self.assertEqual(all_messages[0]["activity"]["duration_ms"], 10000)

    def test_compact_rollout_lines_match_full_session_parse(self):
        def timed(row_type, payload, ordinal):
            return {"timestamp": "2026-12-26T10:01:00Z", "ordinal": ordinal,
                    "type": row_type, "payload": payload}

        command_item = {
            "type": "CommandExecution", "id": "call-1", "process_id": "62643",
            "command": ["pwsh", "-Command", "Get-ChildItem -Force"],
            "cwd": "file:///E:/AISoft",
            "parsed_cmd": [{"type": "unknown", "cmd": "private-command"}],
            "source": "unified_exec_startup", "status": "failed",
            "aggregated_output": "PRIVATE_OUTPUT" * 20000,
            "exit_code": 1, "duration": {"secs": 1, "nanos": 500000000},
        }
        rows = [
            rollout_rows("sess-timed", self.project1, timestamp="2026-12-26T10:00:00Z")[0],
            timed("event_msg", {"type": "task_started", "started_at": 10}, 0),
            message_row("user", "问题", "2026-12-26T10:01:00Z"),
            {"timestamp": "2026-12-26T10:01:01Z", "ordinal": 1,
             "type": "response_item", "metadata": {"hidden": "PRIVATE_META"},
             "payload": {"type": "reasoning", "id": "rs-1",
                         "summary": [{"type": "summary_text", "text": "公开摘要"}],
                         "content": [{"type": "text", "text": "PRIVATE_REASON" * 20000}],
                         "encrypted_content": "PRIVATE_ENCRYPT" * 20000}},
            timed("event_msg", {"type": "item_completed", "thread_id": "t", "turn_id": "u",
                 "item": {"type": "Reasoning", "text": "PRIVATE_EVENT" * 20000},
                 "started_at_ms": 1, "completed_at_ms": 2}, 2),
            timed("event_msg", {"type": "item_completed", "thread_id": "t", "turn_id": "u",
                 "item": command_item, "started_at_ms": 3, "completed_at_ms": 4}, 3),
            timed("response_item", {"type": "function_call_output", "call_id": "c",
                 "output": "PRIVATE_CALL_OUTPUT" * 20000}, 4),
            timed("response_item", {"type": "reasoning", "summary": [],
                 "content": [{"type": "text", "text": "PRIVATE_HIDDEN" * 20000}],
                 "encrypted_content": "PRIVATE_ENC" * 20000}, 5),
            message_row("assistant", "内部摘要", "2026-12-26T10:01:02Z"),
            timed("compacted", {
                "message": "自动压缩\n内部摘要",
                "replacement_history": [{"secret": "PRIVATE_HISTORY" * 20000}],
                "replacement_history_metadata": {"secret": "PRIVATE_SNAPSHOT" * 20000},
                "window_number": 1}, 6),
            message_row("assistant", "最终回复", "2026-12-26T10:01:03Z"),
            timed("event_msg", {"type": "task_complete", "duration_ms": 1500,
                 "started_at": 10, "completed_at": 20}, 7),
            timed("token_usage_record", {"secret": "PRIVATE_USAGE" * 20000}, 8),
            message_row("user", "第二轮", "2026-12-26T10:02:00Z"),
            message_row("assistant", "第二轮回复", "2026-12-26T10:02:01Z"),
        ]
        rows[0] = dict(rows[0])
        rows[0]["ordinal"] = -1
        text = "\n".join(json.dumps(row, ensure_ascii=False, separators=(",", ":"))
                         for row in rows) + "\n"
        path = os.path.join(self.sessions_dir, "rollout-timed.jsonl")
        write_text(path, text)
        expected = codex_data.parse_session_messages(text)
        loaded = codex_data.load_session_page(path, -1, 20)[0]
        self.assertEqual(loaded, expected)
        self.assertEqual([m["text"] for m in loaded],
                         ["问题", "最终回复", "第二轮", "第二轮回复"])
        self.assertEqual(loaded[0]["activity"]["steps"], [
            {"kind": "summary", "text": "公开摘要"},
            {"kind": "command", "label": "Get-ChildItem -Force",
             "duration_ms": 1500, "failed": True},
            {"kind": "compact"}])
        self.assertNotIn("PRIVATE", str(loaded))


class FileTreeTests(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="ac_tree_")
        self.deep = os.path.join(self.root, "alpha", "beta", "gamma")
        os.makedirs(os.path.join(self.deep, "one"))
        os.makedirs(os.path.join(self.deep, "two"))
        write_text(os.path.join(self.deep, "one", "a.py"), "print(1)\n")
        write_text(os.path.join(self.deep, "two", "b.txt"), "hello\n")
        write_text(os.path.join(self.deep, "z.txt"), "z\n")
        write_text(os.path.join(self.deep, "a.txt"), "a\n")
        write_text(os.path.join(self.root, "node_modules", "x.js"), "x\n")
        write_text(os.path.join(self.root, "README.md"), "# root\n")

    def tearDown(self):
        shutil.rmtree(self.root, ignore_errors=True)

    def test_git_state_and_deleted_tree(self):
        model = codex_data.FileTreeModel(self.root)
        model.expand(0)
        model.expand(1)
        changes = [
            [" M", "alpha/beta/gamma/one/a.py"], ["A ", "alpha/beta/gamma/two/b.txt"],
            ["D ", "不在磁盘/子目录/file name.py"], [" D", "README.md"],
            ["??", "new/"], ["!!", "new/ignored/"], ["R ", "moved.txt"],
        ]
        snapshot = codex_data.git_tree_state(self.root, changes)
        self.assertTrue(model.apply_git(snapshot))
        self.assertFalse(model.apply_git(snapshot))
        def state(name):
            return model.git_kind(os.path.join(self.root, *name.split("/")))
        self.assertEqual(state("alpha/beta/gamma"), "MIX")
        self.assertEqual(state("alpha/beta/gamma/two"), "A")
        self.assertEqual(state("alpha/beta/gamma/one/a.py"), "M")
        self.assertEqual(state("new/src/app.py"), "U")
        self.assertEqual(state("new/ignored/test.log"), "I")
        self.assertEqual(state("moved.txt"), "R")
        self.assertEqual(state("不在磁盘/子目录"), "D")
        self.assertEqual(state("README.md"), "D")
        self.assertEqual(model.items.count("README.md"), 1)
        self.assertIn("    a.py", model.items)
        index = model.items.index("不在磁盘/子目录/")
        self.assertEqual(model.expand(index), 1)
        self.assertEqual(model.label(index + 1), "file name.py")
        self.assertEqual(model.git_kind(model.path_of(index + 1)), "D")
        self.assertTrue(model.apply_git([{}, {}, {}]))
        self.assertNotIn("不在磁盘/子目录/", model.items)
        self.assertEqual(state("README.md"), "")
        self.assertIn("    a.py", model.items)

    def test_git_directory_priority_and_project_isolation(self):
        model = codex_data.FileTreeModel(self.root)
        rows = [["A ", "x/a"], [" D", "x/b"], ["??", "y/a"], ["!!", "z/a"]]
        model.apply_git(codex_data.git_tree_state(self.root, rows))
        self.assertEqual(model.git_kind(os.path.join(self.root, "x")), "MIX")
        self.assertEqual(model.git_kind(os.path.join(self.root, "y")), "A")
        self.assertEqual(model.git_kind(os.path.join(self.root, "z")), "")
        for conflict in ["DD", "AU", "UD", "UA", "DU", "AA", "UU"]:
            self.assertEqual(codex_data._git_kind(conflict), "!")
        client = app_base.AgentClientBase.__new__(app_base.AgentClientBase)
        _mount_components(client)
        client.file_model = model
        client.tree_generation = 2
        client.tree_busy = True
        client.file_io._apply_file_read_result(["tree", 1, None])
        self.assertTrue(client.tree_busy)
        self.assertEqual(model.git_kind(os.path.join(self.root, "x")), "MIX")
        rows.append(["UU", "x/sub/conflict"])
        model.apply_git(codex_data.git_tree_state(self.root, rows))
        self.assertEqual(model.git_kind(os.path.join(self.root, "x")), "!")

    def test_unknown_extension_sniffs_content(self):
        text_path = os.path.join(self.root, "notes.xyz")
        write_text(text_path, "hello\n世界\n")
        bin_path = os.path.join(self.root, "data.xyz")
        with open(bin_path, "wb") as handle:
            handle.write(bytes([0, 1, 2, 3, 4, 5, 0x5B, 0x7F]))
        client = app_base.AgentClientBase.__new__(app_base.AgentClientBase)
        _mount_components(client)
        client.file_generation = 0
        client.file_view_modes = {}
        client.file_model = type("M", (), {"git_kind": lambda self, p: ""})()
        text_node = client.file_tree_panel._load_file_node(
            {"path": text_path, "label": "notes.xyz"})
        self.assertTrue(text_node["supported"])
        bin_node = client.file_tree_panel._load_file_node(
            {"path": bin_path, "label": "data.xyz"})
        self.assertFalse(bin_node["supported"])
        self.assertTrue(file_helpers._looks_like_text(b""))
        self.assertTrue(file_helpers._looks_like_text("中文文本\n".encode("utf-8")))
        self.assertFalse(file_helpers._looks_like_text(b"abc\x00def"))
        self.assertFalse(file_helpers._looks_like_text(b"\x01\x02\x03\x04\x05"))

    def test_compact_and_expand(self):
        model = codex_data.FileTreeModel(self.root)
        rows = model.rows
        self.assertEqual(rows[0]["label"], "alpha/beta/gamma")
        self.assertTrue(rows[0]["dir"])
        self.assertEqual(rows[0]["path"], self.deep)
        self.assertEqual([r["label"] for r in rows[1:]], ["README.md"])
        self.assertEqual(model.expand(0), 4)
        labels = [r["label"] for r in model.rows]
        self.assertEqual(labels[:5],
                         ["alpha/beta/gamma", "one", "two", "a.txt", "z.txt"])
        self.assertEqual([r["depth"] for r in model.rows[:5]],
                         [0, 1, 1, 1, 1])
        self.assertEqual(model.expand(0), 0)
        self.assertEqual(model.expand(3), 0)
        self.assertEqual(model.expand(1), 1)
        self.assertEqual(model.rows[2]["label"], "a.py")
        self.assertEqual(model.rows[2]["depth"], 2)


FAKE_CODEX = '''import json, os, sys, threading, time


def emit(obj):
    sys.stdout.write(json.dumps(obj, ensure_ascii=False) + "\\n")
    sys.stdout.flush()


def log_entry(entry):
    path = os.environ.get("FAKE_CODEX_LOG", "")
    if not path:
        return
    with open(path, "a", encoding="utf-8") as handle:
        handle.write(json.dumps(entry, ensure_ascii=False) + "\\n")


def read_msg():
    raw = sys.stdin.buffer.readline()
    if not raw:
        return None
    text = raw.decode("utf-8")
    if text.startswith("\\ufeff"):
        sys.stderr.write("unexpected utf-8 bom on stdin\\n")
        sys.stderr.flush()
        sys.exit(9)
    return json.loads(text)


args = sys.argv[1:]
overrides = {}
for i in range(len(args)):
    if args[i] == "-c" and i + 1 < len(args):
        pair = args[i + 1]
        if "=" in pair:
            key, val = pair.split("=", 1)
            overrides[key] = val
codex_home = os.environ.get("CODEX_HOME", "")
mode = os.environ.get("FAKE_CODEX_MODE", "ok")

init = read_msg()
if init is None:
    sys.exit(0)
emit({"jsonrpc": "2.0", "id": init.get("id", 1),
      "result": {"userAgent": "fake-codex/1.0"}})
initialized = read_msg()
if initialized is None:
    sys.exit(0)
thread_method = ""
thread_params = {}
turn_seq = 0
while True:
    req = read_msg()
    if req is None:
        break
    method = req.get("method", "")
    rid = req.get("id", None)
    params = req.get("params", {})
    if not isinstance(params, dict):
        params = {}
    if method == "thread/start" or method == "thread/resume":
        thread_method = method
        thread_params = params
        thread_id = str(params.get("threadId", "") or "fake-new-thread")
        if mode == "fail":
            thread_id = "thread-fail"
        if mode == "resume_error" and method == "thread/resume":
            emit({"jsonrpc": "2.0", "method": "thread/started",
                  "params": {"thread": {"id": thread_id}}})
            emit({"jsonrpc": "2.0", "id": rid,
                  "error": {"code": -32600,
                            "message": "Cannot change this thread's "
                                       "model provider from `custom` to "
                                       "`ls-token` on resume. "
                                       "(code -32600)"}})
            continue
        emit({"jsonrpc": "2.0", "method": "thread/started",
              "params": {"thread": {"id": thread_id}}})
        emit({"jsonrpc": "2.0", "id": rid,
              "result": {"thread": {"id": thread_id}}})
        continue
    if method != "turn/start":
        continue
    turn_seq = turn_seq + 1
    turn_id = "turn-" + str(turn_seq)
    turn_params = params
    prompt = ""
    inputs = turn_params.get("input", [])
    if isinstance(inputs, list) and len(inputs) > 0 and isinstance(inputs[0], dict):
        prompt = str(inputs[0].get("text", ""))
    run_mode = "slow" if "FAKE_SLOW_STOP" in prompt else mode
    entry = {
        "pid": os.getpid(),
        "mode": run_mode,
        "cwd": os.getcwd(),
        "codex_home": codex_home,
        "no_proxy": os.environ.get("NO_PROXY", ""),
        "args": args,
        "overrides": overrides,
        "thread_method": thread_method,
        "thread_params": thread_params,
        "turn_params": turn_params,
        "prompt": prompt.strip(),
    }
    log_entry(entry)
    if mode == "retry":
        for _ in range(4):
            emit({"jsonrpc": "2.0", "method": "error",
                  "params": {
                      "error": {
                          "message": "Reconnecting... waiting for network",
                          "codexErrorInfo": {
                              "responseStreamDisconnected": {
                                  "httpStatusCode": None}}},
                      "additionalDetails":
                          "Connection failed: error sending request",
                      "willRetry": True}})
            time.sleep(0.15)
        continue
    if mode == "fail":
        emit({"jsonrpc": "2.0", "method": "warning",
              "params": {"message": "bad key sk-client-secret-123"}})
        emit({"jsonrpc": "2.0", "id": rid,
              "error": {"code": -32000,
                        "message": "401 unauthorized sk-client-secret-123"}})
        continue
    emit({"jsonrpc": "2.0", "method": "turn/started",
          "params": {"turn": {"id": turn_id, "status": "inProgress", "items": []}}})
    emit({"jsonrpc": "2.0", "id": rid,
          "result": {"turn": {"id": turn_id, "status": "inProgress", "items": []}}})
    if run_mode == "slow":
        while True:
            msg = read_msg()
            if msg is None:
                sys.exit(0)
            if msg.get("method") == "turn/interrupt":
                emit({"jsonrpc": "2.0", "method": "turn/completed",
                      "params": {"turn": {"id": turn_id,
                                          "status": "interrupted",
                                          "items": []}}})
                break
        continue
    if mode == "approval":
        emit({"jsonrpc": "2.0", "id": "srv-1",
              "method": "execCommandApproval", "params": {}})
        emit({"jsonrpc": "2.0", "id": 42,
              "method": "item/commandExecution/requestApproval", "params": {}})
        emit({"jsonrpc": "2.0", "id": "srv-3",
              "method": "item/permissions/requestApproval", "params": {}})
        emit({"jsonrpc": "2.0", "id": "srv-4",
              "method": "unknown/method", "params": {}})
        replies = []
        for _ in range(4):
            replies.append(read_msg())
        log_entry({"approval_responses": replies})
    answer = "OK" if "Reply with exactly OK." in prompt else "FAKE_CODEX_REPLY_OK"
    first = answer
    rest = ""
    if "FAKE_STREAM_PROMPT" in prompt and len(answer) > 2:
        cut = len(answer) // 2
        first = answer[:cut]
        rest = answer[cut:]
    emit({"jsonrpc": "2.0", "method": "item/started",
          "params": {"item": {"id": "i1", "type": "agentMessage", "text": ""}}})
    emit({"jsonrpc": "2.0", "method": "item/agentMessage/delta",
          "params": {"itemId": "i1", "delta": first}})
    if rest != "":
        time.sleep(0.9)
        emit({"jsonrpc": "2.0", "method": "item/agentMessage/delta",
              "params": {"itemId": "i1", "delta": rest}})
    emit({"jsonrpc": "2.0", "method": "item/completed",
          "params": {"item": {"id": "i1", "type": "agentMessage", "text": answer}}})
    emit({"jsonrpc": "2.0", "method": "item/completed",
          "params": {"item": {"id": "i1", "type": "agentMessage", "text": answer}}})
    if answer != "OK":
        emit({"jsonrpc": "2.0", "method": "item/started",
              "params": {"item": {"id": "i2", "type": "agentMessage", "text": ""}}})
        emit({"jsonrpc": "2.0", "method": "item/agentMessage/delta",
              "params": {"itemId": "i2", "delta": "world"}})
        emit({"jsonrpc": "2.0", "method": "item/completed",
              "params": {"item": {"id": "i2", "type": "agentMessage", "text": "world"}}})
        emit({"jsonrpc": "2.0", "method": "item/completed",
              "params": {"item": {"id": "i2", "type": "agentMessage", "text": "world"}}})
    emit({"jsonrpc": "2.0", "method": "warning",
          "params": {"message": "warn-one"}})
    emit({"jsonrpc": "2.0", "method": "turn/completed",
          "params": {"turn": {"id": turn_id, "status": "completed", "items": []}}})
sys.exit(0)
'''


class CodexClientTests(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="ac_run_")
        self.codex_home = os.path.join(self.root, "codex")
        self.temp_dir = os.path.join(self.root, "temp")
        self.cwd = os.path.join(self.root, "work")
        self.fake_bin = os.path.join(self.root, "bin")
        for folder in (self.codex_home, self.cwd, self.fake_bin):
            os.makedirs(folder, exist_ok=True)
        self.log_path = os.path.join(self.root, "fake_log.jsonl")
        fake_script = os.path.join(self.fake_bin, "fake_codex.py")
        write_text(fake_script, FAKE_CODEX)
        write_text(os.path.join(self.fake_bin, "codex.cmd"),
                   '@echo off\r\n"' + sys.executable + '" "' +
                   fake_script + '" %*\r\n')
        self._old_path = os.environ.get("PATH", "")
        os.environ["PATH"] = self.fake_bin + os.pathsep + self._old_path
        self._old_mode = os.environ.get("FAKE_CODEX_MODE")
        os.environ["FAKE_CODEX_MODE"] = "ok"
        os.environ["FAKE_CODEX_LOG"] = self.log_path
        self.client = codex_data.CodexClient(self.codex_home, self.temp_dir)

    def tearDown(self):
        try:
            self.client.shutdown()
        except Exception:
            pass
        os.environ["PATH"] = self._old_path
        if self._old_mode is None:
            os.environ.pop("FAKE_CODEX_MODE", None)
        else:
            os.environ["FAKE_CODEX_MODE"] = self._old_mode
        os.environ.pop("FAKE_CODEX_LOG", None)
        shutil.rmtree(self.root, ignore_errors=True)

    def _choice(self, provider_id="p1", model_id="m1",
                base_url="http://127.0.0.1:1/v1", api_key="sk-run-secret-abcdef"):
        return {
            "provider": {
                "id": provider_id, "name": "P1", "base_url": base_url,
                "api_key": api_key, "wire_api": "responses",
            },
            "model": {"id": model_id, "name": "M1"},
        }

    def _watch_run(self, run, timeout=20.0):
        seen_live = []
        seen_status = []
        deadline = time.time() + timeout
        while time.time() < deadline:
            self.client.poll_run(run)
            for item in run.get("live_items", []):
                text = str(item.get("text", ""))
                if text != "" and (len(seen_live) == 0 or
                                   seen_live[len(seen_live) - 1] != text):
                    seen_live.append(text)
            status = str(run.get("status_text", ""))
            if status != "" and (len(seen_status) == 0 or
                                 seen_status[len(seen_status) - 1] != status):
                seen_status.append(status)
            if run.get("finished", False):
                return run, seen_live, seen_status
            time.sleep(0.03)
        self.fail("run did not finish in time")

    def _wait_finished(self, run, timeout=20.0):
        return self._watch_run(run, timeout)[0]

    def _log_entries(self):
        if not os.path.isfile(self.log_path):
            return []
        with open(self.log_path, "r", encoding="utf-8") as handle:
            return [json.loads(line) for line in handle if line.strip()]

    def _wait_log_entries(self, count=1, timeout=10.0, run=None):
        deadline = time.time() + timeout
        while time.time() < deadline:
            if run is not None:
                self.client.poll_run(run)
            entries = self._log_entries()
            if len(entries) >= count:
                return entries
            time.sleep(0.05)
        self.fail("fake codex did not log request")

    def _pid_alive(self, pid):
        if pid is None or int(pid) <= 0:
            return False
        proc = subprocess.run(
            'tasklist /FI "PID eq %d" /NH' % int(pid),
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
            shell=True)
        if proc.returncode != 0:
            return False
        return str(int(pid)).encode() in proc.stdout

    def test_cleanup_stale(self):
        write_text(os.path.join(self.codex_home,
                               "agentclient-old.config.toml"), "x")
        write_text(os.path.join(self.codex_home, "config.toml"), "keep")
        write_text(os.path.join(self.temp_dir, "runs", "old", "prompt.txt"),
                   "secret")
        self.client.cleanup_stale()
        self.assertFalse(os.path.exists(os.path.join(
            self.codex_home, "agentclient-old.config.toml")))
        self.assertTrue(os.path.isfile(os.path.join(self.codex_home,
                                                    "config.toml")))
        self.assertFalse(os.path.isdir(os.path.join(self.temp_dir, "runs",
                                                    "old")))

    def test_config_overrides_and_quoting(self):
        provider = {
            "id": "custom",
            "name": 'My "Provider"',
            "base_url": "http://127.0.0.1:1/v1",
            "api_key": 'sk-"quoted"\\key',
            "wire_api": "chat",
        }
        model = {"id": "deepseek-v4.1-flash", "name": "DS"}
        args = codex_data._config_overrides("custom", provider, model)
        self.assertEqual(len(args) % 2, 0)
        pairs = {}
        for i in range(0, len(args), 2):
            self.assertEqual(args[i], "-c")
            key, value = args[i + 1].split("=", 1)
            pairs[key] = value
        self.assertEqual(pairs["model_provider"], '"custom"')
        self.assertEqual(pairs["model"], '"deepseek-v4.1-flash"')
        self.assertEqual(pairs["model_providers.custom.name"],
                         '"My \\"Provider\\""')
        self.assertEqual(pairs["model_providers.custom.base_url"],
                         '"http://127.0.0.1:1/v1"')
        self.assertEqual(pairs["model_providers.custom.wire_api"], '"chat"')
        self.assertEqual(pairs["model_providers.custom.requires_openai_auth"],
                         "false")
        self.assertEqual(
            json.loads(pairs["model_providers.custom.experimental_bearer_token"]),
            'sk-"quoted"\\key')
        provider["wire_api"] = "invalid"
        args2 = codex_data._config_overrides("custom", provider, model)
        self.assertIn('model_providers.custom.wire_api="responses"', args2)
        provider["api_key"] = ""
        args3 = codex_data._config_overrides("weird.id", provider, model)
        self.assertTrue(any(
            a.startswith('model_providers."weird.id".base_url=')
            for a in args3))
        self.assertFalse(any("experimental_bearer_token" in a for a in args3))
        limited = {"id": "deepseek-v4.1-flash", "name": "DS",
                   "context": 1000000, "user_context": 200000}
        args4 = codex_data._config_overrides("custom", provider, limited)
        self.assertIn("model_context_window=200000", args4)
        capped = {"id": "deepseek-v4.1-flash", "name": "DS",
                  "context": 200000, "user_context": 1000000}
        args5 = codex_data._config_overrides("custom", provider, capped)
        self.assertIn("model_context_window=200000", args5)
        self.assertEqual(codex_data._config_overrides("", provider,
                                                      {"id": ""}), [])
        self.assertEqual(codex_data._cmd_quote("a b"), '"a b"')
        self.assertEqual(codex_data._cmd_quote('sk-"q"\\k'),
                         '"sk-\\"q\\"\\k"')

    def test_activity_stream(self):
        run = {"activity": {"steps": []}, "activity_index": {}, "live_items": [],
               "live_index": {}, "messages": [], "tools": []}
        def emit(method, **params):
            self.client._apply_notification(run, method, params)

        emit("item/started", item={"type": "reasoning", "id": "r"})
        emit("item/reasoning/textDelta", itemId="r", delta="hidden")
        emit("item/reasoning/summaryTextDelta", itemId="r", delta="公开")
        emit("item/reasoning/summaryTextDelta", itemId="r", delta="摘要")
        self.assertEqual(run["activity"]["steps"][0]["text"], "公开摘要")
        self.assertNotIn("公开摘要", run["status_text"])
        emit("item/completed", item={"type": "reasoning", "id": "r", "summary": ["公开摘要"]})
        emit("item/started", item={"type": "agentMessage", "phase": "commentary", "id": "a"})
        emit("item/agentMessage/delta", itemId="a", delta="进度")
        emit("item/completed", item={"type": "agentMessage", "id": "a", "text": "进度"})
        for method in ("item/started", "item/completed"):
            emit(method, item={"type": "commandExecution", "id": "cmd"})
        emit("item/completed", item={"type": "agentMessage", "id": "b", "text": "答案"})
        self.assertEqual(run["messages"], ["答案"])
        self.assertEqual([s["kind"] for s in run["activity"]["steps"]],
                         ["summary", "progress", "command"])
        self.assertEqual(run["activity"]["steps"][1]["text"], "进度")
        self.assertNotIn("hidden", str(run))
        self.assertEqual(codex_data._duration_ms({"durationMs": 4100}), 4100)
        self.assertEqual(codex_data._duration_ms({"started_at": 100, "completed_at": 161}), 61000)

    def test_config_warning_not_added_to_run_warnings(self):
        run = {"warnings": [], "retry_events": 0, "retry_started": 0.0}
        self.client._apply_notification(run, "configWarning", {
            "summary": "Codex is ignoring 1 unrecognized configuration setting. "
                       "Check for typos or deprecated settings.\n"
                       "  user (config.toml): `disable_response_storage` is ignored.",
            "details": None,
        })
        self.client._apply_notification(run, "warning", {
            "message": "Codex is ignoring 1 unrecognized configuration setting. "
                       "`disable_response_storage` is ignored.",
        })
        self.client._apply_notification(run, "warning", {
            "message": "Model metadata for `deepseek-v4.1-flash` not found. "
                       "Defaulting to fallback metadata; this can degrade "
                       "performance and cause issues.",
        })
        self.client._apply_notification(run, "warning", {"message": "warn-one"})
        self.assertEqual(run["warnings"], ["warn-one"])

    def test_live_tool_script_and_completed_output_share_one_entry(self):
        run = {"activity": {"steps": []}, "activity_index": {}, "live_items": [],
               "live_index": {}, "messages": [], "tools": []}
        item = {"type": "mcpToolCall", "server": "test", "tool": "run", "id": "script1"}
        script = "print(1)\nprint(2)"
        self.client._apply_item_started(run, dict(item, arguments=json.dumps({"script": script})))
        step = run["activity"]["steps"][0]
        step["tool_expanded"] = True
        self.client._apply_item_completed(run, dict(item, result={"content": [
            {"type": "text", "text": "1\n2"}, {"type": "image", "data": "not-text"}]}))
        self.assertEqual(len(run["activity"]["steps"]), 1)
        self.assertEqual(step["script"], script)
        self.assertEqual(step["output"], "1\n2")
        self.assertTrue(step["tool_expanded"])
        self.assertNotIn("not-text", str(run["activity"]))

    def test_progress_without_id_stays_out_of_final_reply(self):
        run = {"activity": {"steps": []}, "activity_index": {}, "live_items": [],
               "live_index": {}, "messages": [], "tools": []}
        self.client._apply_item_started(run, {"type": "agentMessage", "phase": "commentary"})
        self.client._apply_notification(run, "item/agentMessage/delta", {"delta": "进度"})
        self.assertEqual(run["status"], "thinking")
        self.client._apply_item_completed(run, {"type": "agentMessage"})
        self.client._apply_item_completed(run, {"type": "agentMessage", "text": "结论"})
        self.assertEqual(run["messages"], ["结论"])
        self.assertEqual(run["activity"]["steps"][0]["text"], "进度")

    def test_new_run_streaming_and_cleanup(self):
        choice = self._choice()
        prompt = "FAKE_STREAM_PROMPT 你好 Codex"
        run = self.client.start_run(self.cwd, prompt, "", choice, "run", "")
        run, live, statuses = self._watch_run(run)
        self.assertTrue(run["finished"])
        self.assertEqual(run["exit_code"], 0)
        self.assertEqual(run["thread_id"], "fake-new-thread")
        self.assertEqual(run["messages"], ["FAKE_CODEX_REPLY_OK", "world"])
        self.assertEqual(run["warnings"], ["warn-one"])
        self.assertEqual(run["error_text"], "")
        self.assertEqual(run["status_text"], "已完成")
        self.assertGreaterEqual(run["activity"]["duration_ms"], 0)
        self.assertIn("正在生成回复…", statuses)
        self.assertIn("FAKE_CODE", live)
        self.assertIn("FAKE_CODEX_REPLY_OK", live)
        self.assertEqual(run["live_items"][-1]["text"], "world")
        self.assertEqual(run["thread_method"], "thread/start")
        params = run["thread_params"]
        self.assertEqual(params.get("cwd"), self.cwd)
        self.assertEqual(params.get("model"), "m1")
        self.assertEqual(params.get("modelProvider"), "p1")
        self.assertEqual(params.get("approvalPolicy"), "on-request")
        self.assertEqual(params.get("approvalsReviewer"), "auto_review")
        self.assertEqual(params.get("permissions"), ":workspace")
        self.assertNotIn("sandbox", params)
        self.assertNotIn("threadId", params)
        self.assertNotIn("ephemeral", params)
        self.assertEqual(run["turn_params"].get("approvalPolicy"),
                         "on-request")
        self.assertEqual(run["turn_params"].get("approvalsReviewer"),
                         "auto_review")
        self.assertEqual(run["turn_params"].get("permissions"), ":workspace")
        self.assertFalse(os.path.isdir(run["dir"]))
        entries = self._wait_log_entries(1)
        self.assertEqual(len(entries), 1)
        entry = entries[0]
        self.assertEqual(entry["prompt"], prompt)
        self.assertEqual(os.path.normcase(entry["cwd"]),
                         os.path.normcase(self.cwd))
        self.assertEqual(os.path.normcase(entry["codex_home"]),
                         os.path.normcase(self.codex_home))
        self.assertEqual(entry["args"][-2:], ["app-server", "--stdio"])
        ov = entry["overrides"]
        self.assertEqual(ov.get("model_provider"), '"p1"')
        self.assertEqual(ov.get("model"), '"m1"')
        self.assertEqual(ov.get("model_providers.p1.name"), '"P1"')
        self.assertEqual(ov.get("model_providers.p1.base_url"),
                         '"http://127.0.0.1:1/v1"')
        self.assertEqual(ov.get("model_providers.p1.wire_api"), '"responses"')
        self.assertEqual(ov.get("model_providers.p1.requires_openai_auth"),
                         "false")
        self.assertEqual(
            ov.get("model_providers.p1.experimental_bearer_token"),
            '"sk-run-secret-abcdef"')
        self.assertEqual(entry["turn_params"].get("threadId"),
                         "fake-new-thread")
        self.assertEqual(
            entry["turn_params"].get("input", [{}])[0].get("text"), prompt)
        self.assertEqual(
            [n for n in os.listdir(self.codex_home)
             if n.startswith("agentclient-")], [])
        self.assertFalse(os.path.isdir(os.path.join(self.temp_dir, "runs")))

    def test_permission_modes_forward_profile_reviewer_and_policy(self):
        cases = [
            ({"approval": "on-request", "reviewer": "user",
              "permissions": ":workspace"},
             ("on-request", "user", ":workspace")),
            ({"approval": "on-request", "reviewer": "auto_review",
              "permissions": ":workspace"},
             ("on-request", "auto_review", ":workspace")),
            ({"approval": "never", "reviewer": "user",
              "permissions": ":danger-full-access"},
             ("never", "user", ":danger-full-access")),
        ]
        for options, expected in cases:
            run = self.client.start_run(
                self.cwd, "FAKE_STREAM_PROMPT permission", "", self._choice(),
                "run", "", options)
            params = run["thread_params"]
            self.assertEqual(params.get("approvalPolicy"), expected[0])
            self.assertEqual(params.get("approvalsReviewer"), expected[1])
            self.assertEqual(params.get("permissions"), expected[2])
            self.assertNotIn("sandbox", params)
            turn_params = run["turn_params"]
            self.assertEqual(turn_params.get("approvalPolicy"), expected[0])
            self.assertEqual(turn_params.get("approvalsReviewer"), expected[1])
            self.assertEqual(turn_params.get("permissions"), expected[2])
            run = self._watch_run(run)[0]
            self.assertTrue(run["finished"])

    def test_update_thread_permissions_uses_codex_settings_api(self):
        written = []

        class FakeProc:
            def write(self, text):
                written.append(text)

        self.client.conn = {
            "state": "ready", "proc": FakeProc(), "run": None,
        }
        ok = self.client.update_thread_permissions("sess-1", {
            "approval": "never", "reviewer": "user",
            "permissions": ":danger-full-access",
        })
        self.assertTrue(ok)
        self.assertEqual(len(written), 1)
        msg = json.loads(written[0])
        self.assertEqual(msg.get("method"), "thread/settings/update")
        params = msg.get("params", {})
        self.assertEqual(params.get("threadId"), "sess-1")
        self.assertEqual(params.get("approvalPolicy"), "never")
        self.assertEqual(params.get("approvalsReviewer"), "user")
        self.assertEqual(params.get("permissions"), ":danger-full-access")
        self.assertNotIn("sandbox", params)

        self.client.conn["run"] = {"finished": False}
        self.assertFalse(self.client.update_thread_permissions("sess-1", {
            "approval": "on-request", "reviewer": "user",
            "permissions": ":workspace",
        }))
        self.assertEqual(len(written), 1)
        self.client.conn["run"] = {"finished": True}
        self.assertTrue(self.client.update_thread_permissions("sess-1", {
            "approval": "on-request", "reviewer": "user",
            "permissions": ":workspace",
        }))
        self.assertEqual(len(written), 2)
        self.client.conn = None

    def test_resume_keeps_thread_provider(self):
        choice = self._choice("ls-token", "m2", "http://127.0.0.1:2/v1",
                              "sk-new-key")
        run = self.client.start_run(self.cwd, "continue", "sess-123", choice,
                                    "run", "custom")
        run, live, statuses = self._watch_run(run)
        self.assertTrue(run["finished"])
        self.assertEqual(run["exit_code"], 0)
        self.assertEqual(run["provider_id"], "custom")
        self.assertEqual(run["thread_id"], "sess-123")
        self.assertEqual(run["messages"], ["FAKE_CODEX_REPLY_OK", "world"])
        entry = self._wait_log_entries(1)[0]
        self.assertEqual(entry["thread_method"], "thread/resume")
        tp = entry["thread_params"]
        self.assertEqual(tp.get("threadId"), "sess-123")
        self.assertEqual(tp.get("modelProvider"), "custom")
        self.assertEqual(tp.get("model"), "m2")
        self.assertTrue(tp.get("excludeTurns"))
        ov = entry["overrides"]
        self.assertEqual(ov.get("model_provider"), '"custom"')
        self.assertEqual(ov.get("model"), '"m2"')
        self.assertEqual(ov.get("model_providers.custom.base_url"),
                         '"http://127.0.0.1:2/v1"')
        self.assertEqual(
            ov.get("model_providers.custom.experimental_bearer_token"),
            '"sk-new-key"')
        self.assertNotIn("model_providers.ls-token.base_url", ov)

    def test_test_kind_ephemeral(self):
        choice = self._choice()
        run = self.client.start_run(self.cwd, "Reply with exactly OK.", "",
                                    choice, "test", "")
        run, live, statuses = self._watch_run(run)
        self.assertEqual(run["messages"], ["OK"])
        self.assertEqual(run["thread_method"], "thread/start")
        entry = self._wait_log_entries(1)[0]
        self.assertEqual(entry["thread_method"], "thread/start")
        self.assertTrue(entry["thread_params"].get("ephemeral"))
        self.assertNotIn("threadId", entry["thread_params"])
        self.assertEqual(entry["overrides"].get("model_provider"), '"p1"')
        self.assertEqual(entry["overrides"].get("model"), '"m1"')

    def test_failure_and_secret_sanitize(self):
        os.environ["FAKE_CODEX_MODE"] = "fail"
        run = self.client.start_run(self.cwd, "fail please", "", None, "run",
                                    "")
        run, live, statuses = self._watch_run(run)
        self.assertTrue(run["finished"])
        self.assertNotEqual(run["exit_code"], 0)
        self.assertEqual(run["thread_id"], "thread-fail")
        self.assertIn("401 unauthorized", run["error_text"])
        self.assertEqual(run["warnings"], ["bad key sk-client-secret-123"])
        store = {"providers": [{"id": "p",
                                "api_key": "sk-client-secret-123"}]}
        self.assertNotIn("sk-client-secret-123",
                         model_store.sanitize_text(run["error_text"], store))
        self.assertIn("••••••••", model_store.sanitize_text(
            run["warnings"][0], store))

    def test_provider_host_bypasses_system_proxy(self):
        saved = os.environ.get("NO_PROXY")
        os.environ["NO_PROXY"] = "127.0.0.1,localhost"
        try:
            choice = self._choice(
                "ls-token", "gpt-6.3-astra",
                "https://token.longshine.com/v1", "sk-proxy-test")
            run = self.client.start_run(
                self.cwd, "FAKE_STREAM_PROMPT hello", "", choice, "run", "")
            run = self._watch_run(run)[0]
            self.assertTrue(run["finished"])
            entries = self._wait_log_entries(1)
            no_proxy = str(entries[0].get("no_proxy", ""))
            self.assertIn("token.longshine.com", no_proxy)
            self.assertIn("127.0.0.1", no_proxy)
            self.assertIn("localhost", no_proxy)
            self.assertEqual(
                codex_data._url_host("https://token.longshine.com/v1"),
                "token.longshine.com")
        finally:
            if saved is None:
                os.environ.pop("NO_PROXY", None)
            else:
                os.environ["NO_PROXY"] = saved

    def test_repeated_retry_errors_fail_with_detail(self):
        os.environ["FAKE_CODEX_MODE"] = "retry"
        choice = self._choice()
        run = self.client.start_run(
            self.cwd, "retry please", "", choice, "run", "")
        run, live, statuses = self._watch_run(run)
        self.assertTrue(run["finished"])
        self.assertEqual(run["exit_code"], -2)
        self.assertEqual(run["status"], "failed")
        self.assertIn("Reconnecting... waiting for network",
                      run["error_text"])
        self.assertIn("Connection failed: error sending request",
                      run["error_text"])
        self.assertIn("连接异常，正在重试…", statuses)
        self.assertIsNone(self.client.conn)

    def test_resume_provider_error_surface(self):
        os.environ["FAKE_CODEX_MODE"] = "resume_error"
        choice = self._choice("ls-token", "deepseek-v4.1-flash")
        run = self.client.start_run(self.cwd, "hello", "sess-123", choice,
                                    "run", "custom")
        run, live, statuses = self._watch_run(run)
        self.assertTrue(run["finished"])
        self.assertNotEqual(run["exit_code"], 0)
        self.assertEqual(run["provider_id"], "custom")
        self.assertIn("Cannot change this thread's model provider",
                      run["error_text"])
        self.assertIn("code -32600", run["error_text"])

    def test_stop_run_graceful(self):
        run = self.client.start_run(self.cwd, "FAKE_SLOW_STOP", "", None,
                                    "run", "")
        entries = self._wait_log_entries(1, run=run)
        child_pid = entries[0]["pid"]
        deadline = time.time() + 10
        while time.time() < deadline:
            self.client.poll_run(run)
            if run.get("turn_id") == "turn-1":
                break
            time.sleep(0.05)
        self.client.stop_run(run, False)
        deadline = time.time() + 10
        while time.time() < deadline and not run.get("finished", False):
            self.client.poll_run(run)
            time.sleep(0.05)
        self.assertTrue(run["finished"])
        self.assertTrue(run["cancelled"])
        self.assertFalse(os.path.isdir(run["dir"]))
        # 长连接：停止回合只发 turn/interrupt，不杀死常驻 app-server。
        time.sleep(0.2)
        self.assertTrue(self._pid_alive(child_pid))
        self.assertIsNotNone(self.client.conn)
        self.assertTrue(self.client.conn.get("proc").is_alive())

    def test_persistent_connection_reused_across_runs(self):
        choice = self._choice()
        run1 = self.client.start_run(self.cwd, "FAKE_STREAM_PROMPT one", "",
                                     choice, "run", "")
        run1 = self._watch_run(run1)[0]
        self.assertTrue(run1["finished"])
        first_pid = run1["pid"]
        self.assertTrue(self._pid_alive(first_pid))
        run2 = self.client.start_run(self.cwd, "FAKE_STREAM_PROMPT two", "",
                                     choice, "run", "")
        self.assertEqual(run2.get("status_text"), "正在思考…")
        run2 = self._watch_run(run2)[0]
        self.assertTrue(run2["finished"])
        self.assertEqual(run2["pid"], first_pid)
        entries = self._wait_log_entries(2)
        self.assertEqual(entries[0]["pid"], entries[1]["pid"])
        self.assertEqual(self.client.conn.get("pid"), first_pid)

    def test_stop_run_force(self):
        run = self.client.start_run(self.cwd, "FAKE_SLOW_STOP", "", None,
                                    "run", "")
        entries = self._wait_log_entries(1, run=run)
        child_pid = entries[0]["pid"]
        time.sleep(0.25)
        self.client.poll_run(run)
        self.client.stop_run(run, True)
        self.assertTrue(run["finished"])
        self.assertTrue(run["cancelled"])
        self.assertFalse(os.path.isdir(run["dir"]))
        deadline = time.time() + 8
        while time.time() < deadline and self._pid_alive(child_pid):
            time.sleep(0.1)
        self.assertFalse(self._pid_alive(child_pid))

    def test_server_approval_requests_get_jsonrpc_replies(self):
        os.environ["FAKE_CODEX_MODE"] = "approval"
        run = self.client.start_run(self.cwd, "approval please", "", None,
                                    "run", "")
        run = self._watch_run(run)[0]
        self.assertTrue(run["finished"])
        entries = self._log_entries()
        replies = []
        for entry in entries:
            if "approval_responses" in entry:
                replies = entry["approval_responses"]
        self.assertEqual(len(replies), 4)
        by_id = {}
        for reply in replies:
            if isinstance(reply, dict):
                by_id[reply.get("id")] = reply
        self.assertEqual(by_id["srv-1"]["result"],
                         {"decision": "denied"})
        self.assertEqual(by_id[42]["result"], {"decision": "decline"})
        self.assertIn("permissions", by_id["srv-3"]["result"])
        self.assertEqual(by_id["srv-4"]["error"]["code"], -32601)
        self.assertIn("srv-1", by_id)

    def test_event_listener_updates_without_polling(self):
        seen = []

        def on_event(run):
            live = ""
            items = run.get("live_items", [])
            if len(items) > 0:
                live = str(items[len(items) - 1].get("text", ""))
            seen.append((bool(run.get("finished", False)),
                         str(run.get("status_text", "")), live))

        self.client.set_listener(on_event)
        run = self.client.start_run(self.cwd, "FAKE_STREAM_PROMPT hello", "",
                                    None, "run", "")
        run = self._watch_run(run)[0]
        self.assertTrue(run["finished"])
        distinct = []
        for item in seen:
            if len(distinct) == 0 or distinct[len(distinct) - 1] != item:
                distinct.append(item)
        self.assertGreaterEqual(len(distinct), 4)
        statuses = [item[1] for item in distinct]
        self.assertIn("正在生成回复…", statuses)
        partial = False
        for item in distinct:
            text = item[2]
            if (text != "" and text != "FAKE_CODEX_REPLY_OK" and
                    "FAKE_CODEX_REPLY_OK".startswith(text)):
                partial = True
        self.assertTrue(partial)
        self.assertTrue(distinct[len(distinct) - 1][0])

    def test_missing_codex_command(self):
        empty_bin = os.path.join(self.root, "empty_bin")
        os.makedirs(empty_bin, exist_ok=True)
        saved = os.environ.get("PATH", "")
        os.environ["PATH"] = empty_bin
        try:
            run = self.client.start_run(self.cwd, "hi", "", None, "run", "")
        finally:
            os.environ["PATH"] = saved
        self.assertTrue(run["finished"])
        self.assertNotEqual(run["exit_code"], 0)
        self.assertIn("找不到 codex 命令", run["error_text"])
        self.assertFalse(os.path.isdir(run["dir"]))

class ModelStoreTests(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="ac_model_")
        self._saved = {k: os.environ.get(k) for k in (
            "CODEV_DATA_DIR", "CODEV_OPENCODE_CONFIG", "CODEV_CODEX_HOME",
            "AGENTCLIENT_CODEX_HOME", "CODEV_MODEL_CATALOG_PATH",
            "CODEV_MODEL_CATALOG_URL")}
        os.environ["CODEV_DATA_DIR"] = os.path.join(self.root, "data")
        os.environ.pop("CODEV_CODEX_HOME", None)
        os.environ.pop("AGENTCLIENT_CODEX_HOME", None)
        os.environ.pop("CODEV_MODEL_CATALOG_PATH", None)
        os.environ.pop("CODEV_MODEL_CATALOG_URL", None)
        self.opencode_path = os.path.join(self.root, "opencode.json")
        os.environ["CODEV_OPENCODE_CONFIG"] = self.opencode_path

    def tearDown(self):
        for key, value in self._saved.items():
            if value is None:
                os.environ.pop(key, None)
            else:
                os.environ[key] = value
        shutil.rmtree(self.root, ignore_errors=True)

    def test_normalize_provider(self):
        raw = {
            "options": {"baseURL": "https://api.example.com/v1",
                        "apiKey": "sk-abcdef"},
            "models": {
                "m1": {"name": "Model 1", "limit": {"context": 128000,
                                                    "output": 8192}},
                "m2": {},
            },
        }
        provider = model_store.normalize_provider(raw, "p1")
        self.assertEqual(provider["id"], "p1")
        self.assertEqual(provider["name"], "p1")
        self.assertEqual(provider["base_url"], "https://api.example.com/v1")
        self.assertEqual(provider["api_key"], "sk-abcdef")
        self.assertEqual(provider["wire_api"], "responses")
        self.assertEqual([m["id"] for m in provider["models"]], ["m1", "m2"])
        self.assertEqual(provider["models"][0]["context"], 128000)
        self.assertEqual(provider["models"][0]["output"], 8192)
        # 配置未提供上限时不写入默认值，避免刷新目录时覆盖成通用值。
        self.assertNotIn("context", provider["models"][1])
        self.assertNotIn("output", provider["models"][1])
        list_provider = model_store.normalize_provider({
            "wire_api": "chat",
            "models": [{"id": "x", "name": "X"}, {"name": "no id"}],
        }, "p2")
        self.assertEqual(list_provider["wire_api"], "chat")
        self.assertEqual([m["id"] for m in list_provider["models"]], ["x"])

    def test_model_pick_metadata_from_api(self):
        models = model_store.parse_models_payload(json.dumps({"data": [
            {"id": "deepseek-v4.1-flash", "context_length": 1000000,
             "max_output_tokens": 393216},
            {"id": "gpt-image-2", "context_length": 10000,
             "input_modalities": "text,image", "output_modalities": "image"},
            {"id": "custom", "reasoning_levels": ["low", "high"]},
        ]}))
        self.assertEqual(models[0]["context"], 1000000)
        self.assertEqual(models[0]["output"], 393216)
        self.assertEqual(models[1]["context"], 10000)
        self.assertNotIn("output", models[1])
        self.assertEqual(
            model_store.model_pick_subtitle(models[0]),
            "推理 低/中/高 · 上下文 1M · 最大输出 393K")
        self.assertEqual(
            model_store.model_pick_subtitle(models[1]),
            "推理 低/中/高 · 上下文 10K · 最大输出 32K")
        self.assertEqual(
            model_store.model_pick_subtitle(models[2]),
            "推理 低/高 · 上下文 200K · 最大输出 32K")
        self.assertEqual(model_store.format_token_limit(1500000), "1.5M")

    def test_model_catalog_enriches_metadata(self):
        catalog = {
            "opencode": {"models": {
                "deepseek-v4.1-flash": {
                    "id": "deepseek-v4.1-flash",
                    "name": "DeepSeek V4.1 Flash",
                    "reasoning": True,
                    "reasoning_options": [
                        {"type": "toggle"},
                        {"type": "effort", "values": ["low", "high", "max"]},
                    ],
                    "limit": {"context": 1000000, "output": 384000},
                },
                "gpt-6.3-astra": {
                    "id": "openai/gpt-6.3-astra",
                    "name": "GPT-6.3 Astra",
                    "reasoning": True,
                    "reasoning_options": [
                        {"type": "effort",
                         "values": ["low", "medium", "high", "xhigh", "max"]},
                    ],
                    "limit": {"context": 1050000, "output": 128000},
                },
                "gpt-image-2": {
                    "id": "gpt-image-2",
                    "name": "GPT-Image-2",
                    "reasoning": False,
                    "limit": {"context": 0, "output": 0},
                },
            }},
        }
        index = model_store.build_model_catalog_index(catalog)
        catalog_path = os.path.join(self.root, "catalog.json")
        write_text(catalog_path, json.dumps(catalog))
        os.environ["CODEV_MODEL_CATALOG_PATH"] = catalog_path
        self.assertEqual(len(model_store.load_model_catalog_index()), len(index))
        models = model_store.enrich_models_with_catalog(
            model_store.parse_models_payload(json.dumps({"data": [
                {"id": "deepseek-v4.1-flash", "context_length": 1000000,
                 "max_output_tokens": 393216},
                {"id": "gpt-6.3-astra"},
                {"id": "gpt-image-2", "context_length": 10000},
            ]})), index)
        # 服务端明确返回的上下文/输出优先，缺失部分由目录补齐。
        self.assertEqual(
            model_store.model_pick_subtitle(models[0]),
            "推理 低/高/最高 · 上下文 1M · 最大输出 393K")
        self.assertEqual(
            model_store.model_pick_subtitle(models[1]),
            "推理 低/中/高/极高/最高 · 上下文 1M · 最大输出 128K")
        self.assertEqual(
            model_store.model_pick_subtitle(models[2]),
            "上下文 10K · 最大输出 32K")
        self.assertFalse(models[2]["reasoning"])

    def test_user_context_capped_by_model_limit(self):
        self.assertEqual(model_store.parse_token_limit(""), 0)
        self.assertEqual(model_store.parse_token_limit("200K"), 200000)
        self.assertEqual(model_store.parse_token_limit("1M"), 1000000)
        self.assertEqual(model_store.parse_token_limit("1.5m"), 1500000)
        self.assertEqual(model_store.parse_token_limit("200000"), 200000)
        self.assertEqual(model_store.parse_token_limit("abc"), -1)
        self.assertEqual(model_store.parse_token_limit("0"), -1)
        lower = {"id": "m", "name": "M", "context": 1000000,
                 "output": 32000, "user_context": 200000}
        higher = {"id": "m", "name": "M", "context": 200000,
                  "output": 32000, "user_context": 1000000}
        # 选择的上限低于模型支持时生效，高于模型支持时回落到模型上限。
        self.assertEqual(model_store.model_effective_context(lower), 200000)
        self.assertEqual(model_store.model_effective_context(higher), 200000)
        self.assertIn("上下文 200K", model_store.model_pick_subtitle(higher))
        self.assertIn("上下文 200K", model_store.model_pick_subtitle(lower))
        model = model_store.normalize_model(higher, "m")
        self.assertEqual(model["context"], 200000)
        self.assertNotIn("user_context", model)
        lower_model = model_store.normalize_model(lower, "m")
        self.assertEqual(lower_model["user_context"], 200000)
        # 目录刷新只补模型能力，不会清掉用户设置的最大上下文。
        enriched = model_store.enrich_model_with_catalog(lower_model, {})
        self.assertEqual(enriched["user_context"], 200000)
        # 档位最高档固定为模型支持上限，不能超过模型支持范围。
        tiers = model_store.model_context_tiers(lower)
        self.assertEqual(tiers[-1], 1000000)
        self.assertTrue(all(value <= 1000000 for value in tiers))
        self.assertEqual(tiers[0], 32000)
        custom = model_store.model_context_tiers(
            {"id": "m", "context": 1000000, "user_context": 300000})
        self.assertIn(300000, custom)
        self.assertEqual(custom[-1], 1000000)
        self.assertEqual(model_store.model_context_tiers(
            {"id": "m", "context": 1000000}), tiers)

    def test_catalog_does_not_override_explicit_provider_limits(self):
        catalog = {
            "opencode": {"models": {
                "deepseek-v4.1-flash": {
                    "id": "deepseek-v4.1-flash",
                    "reasoning": True,
                    "reasoning_options": [
                        {"type": "effort", "values": ["low", "high"]},
                    ],
                    "limit": {"context": 1000000, "output": 393216},
                },
            }},
        }
        index = model_store.build_model_catalog_index(catalog)
        # 供应商只给了 200K/8K 的明确限制时，通用目录不能把它改成 1M。
        models = model_store.enrich_models_with_catalog(
            model_store.parse_models_payload(json.dumps({"data": [
                {"id": "deepseek-v4.1-flash", "context_length": 200000,
                 "max_output_tokens": 8192},
            ]})), index)
        self.assertEqual(models[0]["context"], 200000)
        self.assertEqual(models[0]["output"], 8192)
        self.assertEqual(models[0]["reasoning_levels"], ["low", "high"])
        # 旧配置里保存的明确上限同样保留。
        legacy = {"id": "deepseek-v4.1-flash", "name": "DeepSeek",
                  "context": 200000, "output": 8192}
        enriched = model_store.enrich_model_with_catalog(legacy, index)
        self.assertEqual(enriched["context"], 200000)
        self.assertEqual(enriched["output"], 8192)

    def test_import_opencode_and_crud(self):
        write_text(self.opencode_path, json.dumps({
            "provider": {
                "deepseek": {
                    "name": "DeepSeek",
                    "options": {"baseURL": "https://api.deepseek.com/v1",
                                "apiKey": "sk-opencode-secret"},
                    "wire_api": "responses",
                    "models": {
                        "deepseek-v4.1-flash": {"name": "DeepSeek Flash"},
                        "deepseek-reasoner": {},
                    },
                }
            }
        }))
        store = model_store.load_store()
        self.assertEqual(len(store["providers"]), 1)
        provider = store["providers"][0]
        self.assertEqual(provider["id"], "deepseek")
        self.assertEqual(len(provider["models"]), 2)
        result = model_store.import_opencode(store)
        self.assertTrue(result["ok"])
        self.assertIn("1 个 Provider", result["message"])
        self.assertTrue(model_store.set_current(
            store, "deepseek", "deepseek-v4.1-flash"))
        self.assertEqual(model_store.current_label(store),
                         "DeepSeek Flash")
        self.assertIn("••••", model_store.mask_api_key(provider["api_key"]))
        self.assertNotIn("sk-opencode-secret",
                         model_store.mask_api_key(provider["api_key"]))
        self.assertEqual(model_store.sanitize_text(
            "key=sk-opencode-secret", store), "key=••••••••")

        pid = model_store.upsert_provider(store, "", "Local API",
                                          "http://127.0.0.1:9000/v1",
                                          "sk-local-key")
        self.assertTrue(model_store.upsert_model(store, pid, "local-1",
                                                 "Local One", 64000, 4096))
        self.assertTrue(model_store.set_current(store, pid, "local-1"))
        again = model_store.load_store()
        self.assertEqual(model_store.current_label(again),
                         "Local One")
        self.assertEqual(len(again["providers"]), 2)
        local = again["providers"][model_store.find_provider(again, pid)]
        self.assertEqual(local["models"][0]["context"], 64000)
        self.assertEqual(local["models"][0]["output"], 4096)
        self.assertEqual(local["api_key"], "sk-local-key")
        model_store.upsert_provider(store, pid, "Local API 2", "", "")
        again = model_store.load_store()
        local = again["providers"][model_store.find_provider(again, pid)]
        self.assertEqual(local["api_key"], "sk-local-key")
        self.assertEqual(local["name"], "Local API 2")
        self.assertTrue(model_store.delete_model(store, pid, "local-1"))
        self.assertTrue(model_store.delete_provider(store, pid))
        self.assertEqual(len(model_store.load_store()["providers"]), 1)

    def test_sync_codex_selection_tracks_config_changes_once(self):
        codex_home = os.path.join(self.root, "codex")
        os.makedirs(codex_home)
        os.environ["CODEV_CODEX_HOME"] = codex_home
        config_path = os.path.join(codex_home, "config.toml")
        write_text(config_path, (
            'model_provider = "custom"\n'
            'model = "deepseek-v4.1-flash"\n'
            '[model_providers."custom"]\n'
            'base_url = "https://token.longshine.com/v1"\n'))
        store = model_store.normalize_store({
            "current_provider": "ls-token",
            "current_model": "gpt-6.3-astra",
            "providers": [
                {
                    "id": "ls-token", "name": "ls-token",
                    "base_url": "https://token.longshine.com/v1/",
                    "api_key": "sk-test", "models": [
                        {"id": "gpt-6.3-astra", "name": "astra"},
                        {"id": "deepseek-v4.1-flash", "name": "DeepSeek"},
                    ],
                },
                {
                    "id": "other", "name": "other",
                    "base_url": "http://other.example/v1", "models": [
                        {"id": "deepseek-v4.1-flash", "name": "Other DS"},
                    ],
                },
            ],
        })
        self.assertTrue(model_store.sync_codex_selection(store))
        self.assertEqual(store["current_provider"], "ls-token")
        self.assertEqual(store["current_model"], "deepseek-v4.1-flash")
        self.assertFalse(model_store.sync_codex_selection(store))
        self.assertTrue(model_store.set_current(
            store, "ls-token", "gpt-6.3-astra"))
        self.assertFalse(model_store.sync_codex_selection(store))
        self.assertEqual(store["current_model"], "gpt-6.3-astra")
        write_text(config_path, (
            'model_provider = "other"\n'
            'model = "deepseek-v4.1-flash"\n'
            '[model_providers.other]\n'
            'base_url = "http://other.example/v1"\n'))
        self.assertTrue(model_store.sync_codex_selection(store))
        self.assertEqual(store["current_provider"], "other")
        saved = model_store.load_store()
        self.assertEqual(saved["current_provider"], "other")
        self.assertEqual(saved["current_model"], "deepseek-v4.1-flash")

    def test_write_codex_selection_updates_config_file(self):
        codex_home = os.path.join(self.root, "codex")
        os.makedirs(codex_home)
        os.environ["CODEV_CODEX_HOME"] = codex_home
        config_path = os.path.join(codex_home, "config.toml")
        write_text(config_path, (
            "# keep this comment\n"
            'approval_policy = "on-request"\n'
            'model = "old-model"\n'
            'model_provider = "old-provider"\n'
            "\n"
            "[model_providers.old-provider]\n"
            'base_url = "https://old.example/v1"\n'
            "\n"
            "[model_providers.keep]\n"
            'base_url = "https://keep.example/v1"\n'))
        store = model_store.normalize_store({
            "providers": [{
                "id": "custom", "name": "Custom",
                "base_url": "https://api.example/v1",
                "api_key": "sk-config-secret",
                "wire_api": "chat",
                "models": [{"id": "m1", "name": "Model One"},
                           {"id": "m2", "name": "Model Two"}],
            }],
        })
        self.assertTrue(model_store.set_current(store, "custom", "m1"))
        self.assertTrue(model_store.write_codex_selection(store))
        text = read_text(config_path)
        config = model_store.parse_codex_config(text)
        self.assertEqual(config["model"], "m1")
        self.assertEqual(config["model_provider"], "custom")
        provider = config["providers"]["custom"]
        self.assertEqual(provider["name"], "Custom")
        self.assertEqual(provider["base_url"], "https://api.example/v1")
        self.assertEqual(provider["wire_api"], "chat")
        self.assertEqual(provider["requires_openai_auth"], "false")
        self.assertEqual(provider["experimental_bearer_token"],
                         "sk-config-secret")
        self.assertEqual(config["providers"]["old-provider"]["base_url"],
                         "https://old.example/v1")
        self.assertEqual(config["providers"]["keep"]["base_url"],
                         "https://keep.example/v1")
        self.assertIn("# keep this comment", text)
        self.assertIn('approval_policy = "on-request"', text)
        self.assertEqual(store["codex_sync"],
                         "custom|https://api.example/v1|m1")
        self.assertEqual(model_store.load_store()["codex_sync"],
                         "custom|https://api.example/v1|m1")

        store["providers"][0]["api_key"] = ""
        self.assertTrue(model_store.write_codex_selection(store))
        text = read_text(config_path)
        config = model_store.parse_codex_config(text)
        self.assertNotIn("experimental_bearer_token",
                         config["providers"]["custom"])
        self.assertEqual(text.count('model = "m1"'), 1)
        self.assertEqual(text.count('model_provider = "custom"'), 1)

        store["providers"][0]["id"] = "weird.id"
        store["current_provider"] = "weird.id"
        self.assertTrue(model_store.write_codex_selection(store))
        text = read_text(config_path)
        config = model_store.parse_codex_config(text)
        self.assertEqual(config["model_provider"], "weird.id")
        self.assertIn("weird.id", config["providers"])
        self.assertEqual(config["providers"]["weird.id"]["base_url"],
                         "https://api.example/v1")

    def test_parse_codex_config_quoted_keys_and_comments(self):
        config = model_store.parse_codex_config(
            "# comment\n"
            "model = 'deepseek-v4.1-flash'\n"
            'model_provider = "custom"\n'
            '[model_providers."custom"]\n'
            'base_url = "https://token.longshine.com/v1" # inline\n')
        self.assertEqual(config["model"], "deepseek-v4.1-flash")
        self.assertEqual(config["model_provider"], "custom")
        self.assertEqual(
            config["providers"]["custom"]["base_url"],
            "https://token.longshine.com/v1")

    def test_update_model_rename_and_conflicts(self):
        store = model_store.normalize_store({})
        pid = model_store.upsert_provider(
            store, "", "Local", "http://127.0.0.1:9000/v1", "sk-local")
        self.assertTrue(model_store.upsert_model(
            store, pid, "model-a", "A", 32000, 2048))
        self.assertTrue(model_store.upsert_model(
            store, pid, "model-b", "B", 64000, 4096))
        self.assertTrue(model_store.set_current(store, pid, "model-a"))
        self.assertFalse(model_store.update_model(
            store, pid, "model-a", "model-b", "Duplicate"))
        self.assertFalse(model_store.update_model(
            store, pid, "missing", "model-c", "C"))
        self.assertTrue(model_store.update_model(
            store, pid, "model-a", "model-a2", "A Renamed"))
        again = model_store.load_store()
        provider = again["providers"][
            model_store.find_provider(again, pid)]
        self.assertEqual([m["id"] for m in provider["models"]],
                         ["model-a2", "model-b"])
        renamed = provider["models"][0]
        self.assertEqual(renamed["name"], "A Renamed")
        self.assertEqual(renamed["context"], 32000)
        self.assertEqual(renamed["output"], 2048)
        self.assertEqual(again["current_provider"], pid)
        self.assertEqual(again["current_model"], "model-a2")
        self.assertEqual(model_store.current_choice(again)["model_id"],
                         "model-a2")

    def test_model_pick_candidates_merge(self):
        existing = [{"id": "old", "name": "Old", "context": 64000,
                     "output": 4096}]
        fetched = [{"id": "new", "name": "New"},
                   {"id": "old", "name": "Fetched Old"}]
        models, checked = model_store.model_pick_candidates(existing, fetched)
        self.assertEqual([m["id"] for m in models], ["new", "old"])
        self.assertEqual(checked, [False, True])
        self.assertEqual(models[1]["name"], "Old")
        self.assertEqual(models[1]["context"], 64000)
        models, checked = model_store.model_pick_candidates(
            existing, [{"id": "old", "name": "Fetched Old", "context": 128000,
                        "output": 16000, "reasoning_levels": ["low", "high"]}])
        self.assertEqual(models[0]["id"], "old")
        self.assertEqual(models[0]["name"], "Old")
        # 供应商接口明确返回的上限和推理档位用于刷新旧配置。
        self.assertEqual(models[0]["context"], 128000)
        self.assertEqual(models[0]["output"], 16000)
        self.assertEqual(models[0]["reasoning_levels"], ["low", "high"])
        models, checked = model_store.model_pick_candidates(
            existing, [{"id": "old", "name": "Fetched Old"}])
        self.assertEqual(models[0]["context"], 64000)
        self.assertEqual(models[0]["output"], 4096)
        models, checked = model_store.model_pick_candidates(
            existing, [{"id": "new", "name": "New"}])
        self.assertEqual([m["id"] for m in models], ["new", "old"])
        self.assertEqual(checked, [False, True])
        models, checked = model_store.model_pick_candidates(
            [], [{"id": "a"}, {"id": "a"}, {"id": ""}, "bad", {"id": "b"}])
        self.assertEqual([m["id"] for m in models], ["a", "b"])
        self.assertEqual(checked, [True, True])

    def test_invalid_opencode(self):
        write_text(self.opencode_path, "{bad json")
        store = model_store.normalize_store({})
        result = model_store.import_opencode(store)
        self.assertFalse(result["ok"])
        self.assertIn("格式无效", result["message"])
        os.remove(self.opencode_path)
        result = model_store.import_opencode(store)
        self.assertFalse(result["ok"])
        self.assertIn("未找到", result["message"])


class SourceControlTests(unittest.TestCase):
    def test_status_keeps_index_worktree_and_original_name_separate(self):
        scm = source_control
        fields = [
            "# branch.oid a1", "# branch.head main",
            "1 MM N... 100644 100644 100644 ab cd dir/有 空格.txt",
            "2 R. N... 100644 100644 100644 aa aa R100 new name", "old name",
            "u UU N... 100644 100644 100644 100644 ff 45 78 a/conflict file",
            "? -untracked", "1 A. N... 000000 100644 100644 00 ab new", "",
        ]
        branch, head, work, staged = scm.parse_status("\0".join(fields))
        self.assertEqual((branch, head), ("main", "a1"))
        self.assertEqual([(x["path"], x["kind"], x["base"], x["target"]) for x in work], [
            ("dir/有 空格.txt", "M", "cd", None), ("a/conflict file", "!", "45", None),
            ("-untracked", "U", "", None)])
        self.assertEqual([(x["base"], x["target"]) for x in staged],
                         [("ab", "cd"), ("aa", "aa"), ("", "ab")])
        self.assertEqual(scm.stage_args(True, False, staged[1]),
                         ["restore", "--staged", "--", "new name", "old name"])
        self.assertEqual(scm.stage_args(False, False, work[2]), ["add", "-A", "--", "-untracked"])
        self.assertEqual(scm.stage_args(True, True, None), ["rm", "--cached", "-r", "--", "."])

    def test_staged_preview_never_falls_back_to_worktree(self):
        limit = common.MAX_TEXT_PREVIEW
        with patch.object(ui, "git_file_diff", return_value=None, create=True) as git:
            with patch.object(fs, "read_range", create=True) as read:
                self.assertIsNone(file_helpers._read_change_worker("a.bin", 1, "ab", "cd", limit + 1)[3])
                git.assert_called_once_with("a.bin", limit, "ab", "cd")
                self.assertIsNone(file_helpers._read_change_worker("a.bin", 2, "cd", None, limit + 1)[3])
                self.assertEqual(git.call_count, 1)
                read.assert_not_called()


class SharedModelTests(unittest.TestCase):
    def test_remote_catalog_is_restricted_to_local_grants(self):
        from src.agent.model_links import clean_catalog, imported_providers

        key = "a" * 32
        data = [{"id": key, "name": "Studio", "models": ["selected", "other", "selected", "bad\nname"],
                 "contexts": {"selected": 64000}, "wire": "invalid",
                 "base_url": "https://example.invalid/v1", "api_key": "never-import-this"}]
        device = {"id": "b" * 32, "name": "Office"}
        access = {"imports": {key: ["selected"]}, "port": 12345, "tokens": {key: "local-fixture"}}
        catalog = clean_catalog(data)
        self.assertEqual(catalog[0]["models"], ["selected", "other"])
        provider = imported_providers(device, access, catalog)[0]
        self.assertEqual(provider["models"], [{"name": "selected", "id": "selected", "context": 64000}])
        self.assertEqual(provider["base_url"], "http://127.0.0.1:12345/v1")
        self.assertEqual(provider["wire_api"], "responses")
        self.assertNotIn("api_key", provider)
        self.assertEqual(imported_providers(device, access, []), [])
        self.assertEqual(imported_providers(device, {}, catalog), [])
        self.assertEqual(clean_catalog({"models": []}), [])

    def test_remote_selection_never_falls_back_to_local_when_offline(self):
        from src.pages.chat.model_picker import ChatModelPicker

        local = {"providers": [{"id": "here", "models": [{"id": "same"}]}],
                 "current_provider": "here", "current_model": "same"}
        picker = ChatModelPicker(types.SimpleNamespace(model_store=local))
        picker.remote_id = "away"
        picker.remote_model = "same"
        picker.remote = [{"id": "away", "models": [{"id": "same"}]}]
        self.assertEqual(picker.choice()["provider_id"], "away")
        picker.remote = []
        self.assertIsNone(picker.choice())
        self.assertEqual(local["current_provider"], "here")
        self.assertEqual(len(local["providers"]), 1)


class DeviceInfoTests(unittest.TestCase):
    def test_local_without_server(self):
        from src.pages.remote.device_info import device_list, display_name

        host = types.SimpleNamespace(online=False, device="", devices=[{"epoch": "stale"}])
        with patch.dict(os.environ, {"COMPUTERNAME": "STUDIO"}):
            entries = device_list(host)
        self.assertEqual(len(entries), 1)
        self.assertEqual(entries[0]["id"], "local")
        self.assertFalse(entries[0]["epoch"])
        self.assertEqual(display_name(entries[0]), "STUDIO")

    def test_self_once_then_paired_and_other_live_devices(self):
        from src.pages.remote.device_info import device_list, display_name, platform_info

        host = types.SimpleNamespace(online=True, device="me", devices=[
            {"id": "offline", "kind": "agent", "name": "Offline"},
            {"id": "phone", "kind": "client", "name": "Phone", "epoch": "p", "platform": "android"},
            {"id": "me", "kind": "agent", "epoch": "s", "name": "Desk", "computerName": "STUDIO",
             "platform": "windows"},
            {"id": "work", "kind": "agent", "epoch": "w", "paired": True,
             "name": "LAB", "computerName": "LAB", "platform": "linux"},
        ])
        entries = device_list(host)
        self.assertEqual([d["id"] for d in entries], ["local", "work", "phone"])
        self.assertEqual([display_name(d) for d in entries], ["STUDIO · Desk", "LAB", "Phone"])
        self.assertEqual([platform_info(d)[0] for d in entries], ["Windows", "Linux", "Android"])

    def test_platform_icons_and_legacy_clients(self):
        from src.pages.remote.device_info import platform_info

        for system, icon in (("windows", "windows"), ("macos", "apple"), ("ios", "apple"),
                             ("linux", "linux"), ("android", "android"), ("chromeos", "web")):
            self.assertEqual(platform_info({"platform": system})[1], "device_" + icon + ".svg")
        self.assertEqual(platform_info({"kind": "client"})[1], "device_web.svg")
        self.assertEqual(platform_info({"kind": "agent", "platform": "unknown"})[1], "nav_remote.svg")


class MainLogicTests(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="ac_theme_")
        self._saved_data = os.environ.get("CODEV_DATA_DIR")
        self._saved_codex_home = os.environ.get("CODEV_CODEX_HOME")
        self._saved_catalog_path = os.environ.get("CODEV_MODEL_CATALOG_PATH")
        self._saved_catalog_url = os.environ.get("CODEV_MODEL_CATALOG_URL")
        os.environ["CODEV_DATA_DIR"] = self.root
        os.environ["CODEV_CODEX_HOME"] = os.path.join(self.root, "codex")
        os.environ.pop("CODEV_MODEL_CATALOG_PATH", None)
        os.environ.pop("CODEV_MODEL_CATALOG_URL", None)

    def tearDown(self):
        if self._saved_data is None:
            os.environ.pop("CODEV_DATA_DIR", None)
        else:
            os.environ["CODEV_DATA_DIR"] = self._saved_data
        if self._saved_codex_home is None:
            os.environ.pop("CODEV_CODEX_HOME", None)
        else:
            os.environ["CODEV_CODEX_HOME"] = self._saved_codex_home
        if self._saved_catalog_path is None:
            os.environ.pop("CODEV_MODEL_CATALOG_PATH", None)
        else:
            os.environ["CODEV_MODEL_CATALOG_PATH"] = self._saved_catalog_path
        if self._saved_catalog_url is None:
            os.environ.pop("CODEV_MODEL_CATALOG_URL", None)
        else:
            os.environ["CODEV_MODEL_CATALOG_URL"] = self._saved_catalog_url
        shutil.rmtree(self.root, ignore_errors=True)

    def test_project_picker_cancel_and_add(self):
        app = app_main.AgentClientApp.__new__(app_main.AgentClientApp)
        _mount_components(app)
        app.project = {"path": self.root}
        added = []
        app.project_state._add_projects = added.append
        with patch.object(os.filedialog, "folder", create=True,
                          side_effect=[None, self.root]) as picker:
            app.project_state.on_project_add(None)
            self.assertEqual(added, [])
            app.project_state.on_project_add(None)
            picker.assert_called_with("选择项目文件夹", self.root)
            self.assertEqual(added, [[self.root]])

    def test_restore_project_without_history_and_deduplicate_existing(self):
        app = app_main.AgentClientApp.__new__(app_main.AgentClientApp)
        _mount_components(app)
        app.codex = types.SimpleNamespace(build_projects=codex_data.build_projects)
        manual = os.path.join(self.root, "独立项目")
        os.makedirs(manual)
        missing = os.path.join(self.root, "offline")
        paths = [manual, manual + os.sep, missing, 42, None, "", self.root]
        model_store.write_json_file(theme_mod._project_settings_path(),
                                    {"paths": paths, "current": manual})
        app.added_paths, current = theme_mod._load_project_settings()
        self.assertEqual(app.added_paths, [manual, missing, self.root])
        app.all_sessions = [{"id": "old", "cwd": self.root, "title": "其他项目"}]
        app.projects = app.project_state._collect_projects()
        self.assertEqual([p["path"] for p in app.projects], [self.root, manual])
        app.project = app.projects[app.project_state._find_project_index(current)]
        app.chat_list = types.SimpleNamespace(notify=lambda: None)
        app.history_generation = 4
        app.query = ""
        app.chat_sessions._load_project_sessions("old", False)
        self.assertEqual(app.filtered, [])
        self.assertEqual(app.messages, [])
        self.assertIsNone(app.current_session)
        self.assertTrue(app.new_session)
        self.assertEqual(app.history_generation, 5)
        self.assertEqual(app.project_state._current_project_cwd(), manual)
        app.all_sessions.append({"id": "first", "cwd": manual, "title": "当前项目"})
        app.query = "其他项目"
        app.chat_sessions._load_project_sessions("old", False)
        self.assertEqual(app.filtered, [])
        self.assertEqual(app.current_session["id"], "first")
        self.assertEqual(len(app.project_state._collect_projects()), 2)

    def test_update_session_text_keeps_full_title_for_textview_ellipsis(self):
        app = app_main.AgentClientApp.__new__(app_main.AgentClientApp)
        _mount_components(app)
        long_text = "这是一个非常非常长的会话标题用来验证省略号完全由控件按实际宽度处理"
        app.current_session = {"title": "", "preview": ""}
        app.chat_sessions._update_session_from_text(long_text)
        self.assertEqual(app.current_session["title"], long_text)
        self.assertEqual(app.current_session["preview"], long_text)

    def test_acrylic_color_contract(self):
        self.assertEqual(common.CHROME_BG, "#8CFBF8F8")
        self.assertEqual(int(common.CHROME_BG[1:3], 16), 0x8C)
        self.assertEqual(common.CHROME_BG[3:].upper(), "FBF8F8")

    def test_default_theme(self):
        theme = theme_mod._load_theme_config()
        self.assertEqual(theme["name"], "VS Code Light+")
        self.assertEqual(theme["colors"]["keyword"], "#0000FF")
        self.assertEqual(theme["colors"]["editor_background"], "#FFFFFF")
        self.assertIn("vscode-dark", theme_mod.BUILTIN_THEMES)
        self.assertIn("monokai", theme_mod.BUILTIN_THEMES)
        self.assertIn("solarized-light", theme_mod.BUILTIN_THEMES)

    def test_custom_theme_file_and_language_rules(self):
        os.makedirs(os.path.join(self.root, "themes"), exist_ok=True)
        write_text(os.path.join(self.root, "themes", "midnight.json"),
                   json.dumps({
                       "name": "Midnight",
                       "type": "dark",
                       "colors": {"editor.background": "#101010",
                                  "keyword": "#FF00AA",
                                  "token.string": "#00FF00"},
                   }))
        write_text(os.path.join(self.root, "theme.json"), json.dumps({
            "theme": "midnight",
            "colors": {"comment": "#888888"},
            "languages": {
                "my-lang": {
                    "base": "python",
                    "keywords": ["foobar", "bazqux"],
                    "line_comment": ["#"],
                    "block_comment": [["/*", "*/"]],
                    "colors": {"keyword": "#AA00FF"},
                }
            },
        }))
        theme = theme_mod._load_theme_config()
        self.assertEqual(theme["name"], "Midnight")
        self.assertEqual(theme["type"], "dark")
        self.assertEqual(theme["colors"]["editor_background"], "#101010")
        self.assertEqual(theme["colors"]["gutter"], "#101010")
        self.assertEqual(theme["colors"]["keyword"], "#FF00AA")
        self.assertEqual(theme["colors"]["string"], "#00FF00")
        self.assertEqual(theme["colors"]["comment"], "#888888")
        rules = theme["languages"]["my-lang"]
        self.assertEqual(rules["base"], "python")
        self.assertEqual(rules["keywords"], ["foobar", "bazqux"])
        self.assertEqual(rules["line_comment"], ["#"])
        self.assertEqual(rules["block_comment"], [["/*", "*/"]])

    def test_inline_theme_extends_builtin(self):
        write_text(os.path.join(self.root, "theme.json"), json.dumps({
            "theme": "vscode-dark",
            "colors": {"keyword": "#FFAA00"},
        }))
        theme = theme_mod._load_theme_config()
        self.assertEqual(theme["name"], "VS Code Dark+")
        self.assertEqual(theme["colors"]["keyword"], "#FFAA00")
        self.assertEqual(theme["colors"]["plain"], "#D4D4D4")
        self.assertEqual(theme["colors"]["editor_background"], "#1E1E1E")

    def test_legacy_highlight_json(self):
        write_text(os.path.join(self.root, "highlight.json"), json.dumps({
            "highlight_colors": {"keyword": "#123456"},
            "languages": {"demo": {"keywords": ["xx"]}},
        }))
        theme = theme_mod._load_theme_config()
        self.assertEqual(theme["colors"]["keyword"], "#123456")
        self.assertEqual(theme["languages"]["demo"]["keywords"], ["xx"])
        self.assertEqual(theme["colors"]["plain"], "#1F2328")

    def test_theme_choices_and_save_selection(self):
        os.makedirs(os.path.join(self.root, "themes"), exist_ok=True)
        write_text(os.path.join(self.root, "themes", "midnight.json"),
                   json.dumps({"name": "Midnight", "type": "dark",
                               "colors": {"editor_background": "#101010",
                                          "keyword": "#FF00AA"}}))
        choices = theme_mod.theme_choices()
        keys = [item["key"] for item in choices]
        self.assertEqual(keys[:4], ["vscode-light", "vscode-dark",
                                    "monokai", "solarized-light"])
        self.assertIn("midnight", keys)
        custom = choices[keys.index("midnight")]
        self.assertTrue(custom["custom"])
        self.assertEqual(custom["name"], "Midnight")
        self.assertTrue(theme_mod.save_theme_selection("monokai"))
        self.assertEqual(theme_mod.current_theme_key(), "monokai")
        self.assertEqual(theme_mod._load_theme_config()["name"], "Monokai")
        self.assertFalse(theme_mod.save_theme_selection("missing-theme"))
        self.assertEqual(theme_mod.current_theme_key(), "monokai")

    def test_settings_general_and_about_pages_clickable(self):
        app = app_main.AgentClientApp.__new__(app_main.AgentClientApp)
        _mount_components(app)
        app.win = types.SimpleNamespace(layout=lambda: None,
                                        invalidate=lambda: None)
        app.settings_category = "model"
        app.settings_theme_scroll = 0
        app.hover = ""
        app.model_modal = ""
        app.model_store = {}
        app.model_selected_provider = -1
        app.model_selected_model = -1
        app.sidebar_width = 256
        app.model_state = types.SimpleNamespace(
            _model_label=lambda: "Demo 模型")
        toasts = []
        app.show_toast = lambda message: toasts.append(message)
        page = app.settings_page
        self.assertEqual(page.header_title(), "模型服务")
        self.assertEqual([item["key"] for item in page._category_items()], ["model", "general", "about"])
        self.assertFalse(page.set_category("remote"))
        self.assertEqual(
            app.model_interaction.model_page_hover_target(100, 180, 1080, 760),
            "settings_cat_general")
        # 点击左侧设置分类切换到通用页。
        app.model_interaction.handle_model_surface_click(100, 180, 1080, 760)
        self.assertEqual(app.settings_category, "general")
        self.assertEqual(page.header_title(), "通用")
        g, rows = page._theme_rows(1080, 760)
        row = rows[1]
        with patch.object(app.file_editor, "_load_highlight_config") as reload_theme:
            app.model_interaction.handle_model_surface_click(
                g["list_x"] + 20, row["y"] + 20, 1080, 760)
        reload_theme.assert_called_once_with()
        self.assertEqual(theme_mod.current_theme_key(), row["choice"]["key"])
        self.assertTrue(len(toasts) > 0)
        # 点击关于页的按钮打开配置目录。
        app.model_interaction.handle_model_surface_click(100, 260, 1080, 760)
        self.assertEqual(app.settings_category, "about")
        self.assertEqual(page.header_title(), "关于")
        button = page._about_open_button(1080, 760)
        with patch.object(os, "launch", return_value=True) as launcher:
            app.model_interaction.handle_model_surface_click(
                button["x"] + 10, button["y"] + 10, 1080, 760)
        launcher.assert_called_once()
        self.assertEqual(launcher.call_args[0][0], "explorer.exe")
        self.assertIn(model_store.data_dir(), launcher.call_args[0][1])

    def test_language_detection(self):
        cases = {
            "main.py": ("python", True),
            "server.go": ("go", True),
            "lib.rs": ("rust", True),
            "App.java": ("java", True),
            "index.tsx": ("typescript", True),
            "a.c": ("c", True),
            "a.cpp": ("cpp", True),
            "Dockerfile": ("dockerfile", True),
            "Makefile": ("makefile", True),
            "CMakeLists.txt": ("cmake", True),
            "nginx.conf": ("nginx", True),
            "notes.md": ("markdown", True),
            "data.json": ("json", True),
            "style.scss": ("css", True),
            "build.ps1": ("powershell", True),
            "deploy.sh": ("shell", True),
            "script.lua": ("lua", True),
            "schema.graphql": ("graphql", True),
            "message.proto": ("protobuf", True),
            "logo.png": ("plaintext", False),
            "archive.bin": ("plaintext", False),
        }
        for name, expected in cases.items():
            self.assertEqual(file_helpers._editor_language(name), expected[0], name)
            self.assertEqual(file_helpers._is_text_name(name), expected[1], name)

    def test_file_views_follow_available_versions(self):
        node = {"name": "test.md", "text": "current", "dir": False, "supported": True}
        self.assertEqual(file_helpers._file_views(node), ["source", "preview", "split"])
        self.assertEqual(file_helpers._file_display(node), "source")
        node["git_before"] = "old"
        self.assertEqual(file_helpers._file_display(node), "diff")
        self.assertEqual(file_helpers._file_views(node), ["source", "head", "diff", "preview", "split"])
        for w in (720, 1360):
            for mode, x in file_helpers._file_view_buttons(node, w):
                self.assertEqual(file_helpers._file_view_at(node, x + 15, 56, w), mode)
                self.assertEqual(file_helpers._file_view_at(node, x, 80, w), "")
        node["name"] = "test.py"
        self.assertEqual(file_helpers._file_views(node), ["source", "head", "diff"])
        node["deleted"] = True
        self.assertEqual(file_helpers._file_views(node), ["head", "diff"])
        node["git_before"] = ""
        self.assertEqual(file_helpers._file_views(node), ["head"])
        self.assertEqual(file_helpers._file_display(node), "head")
        node.update(name="test.png", supported=False, size=500, deleted=False)
        self.assertEqual(file_helpers._file_views(node), ["photo"])
        node["name"] = "test.pptx"
        self.assertEqual(file_helpers._file_views(node), [])

    def test_file_view_switching_reuses_diff_and_markdown(self):
        client = app_base.AgentClientBase.__new__(app_base.AgentClientBase)
        _mount_components(client)
        client.win = types.SimpleNamespace(layout=lambda: None, invalidate=lambda: None)
        client.nav_mode = "files"
        client.file_mode = "text"
        client.current_file = {"name": "a.md", "dir": False, "generation": 1, "text": "NEW",
                               "supported": True, "git_before": "OLD", "ranges": "", "deleted": False}
        client.code_editor = types.SimpleNamespace(highlight_colors={})
        client.md_view = types.SimpleNamespace(mode="preview")
        calls = []
        client.diff_view = types.SimpleNamespace(set_texts=lambda *args: calls.append(args))
        client.editor_key = ""
        client.file_editor._sync_code_editor(720, 500)
        self.assertTrue(client.diff_view.visible)
        for mode in ("source", "preview", "split", "head", "diff"):
            client.file_editor._select_file_view(mode, 1360, 920)
            self.assertEqual(client.diff_view.visible, mode == "diff")
            self.assertEqual(client.code_editor.visible, mode in ("source", "head"))
            self.assertEqual(client.md_view.visible, mode in ("preview", "split"))
            if client.md_view.visible:
                self.assertEqual((client.md_view.mode, client.md_view.text), (mode, "NEW"))
            if client.code_editor.visible:
                self.assertEqual(client.code_editor.text, "OLD" if mode == "head" else "NEW")
        self.assertEqual(calls, [("OLD", "NEW", "")])

    def test_file_preview_state_and_hex(self):
        geo = file_helpers._file_preview_geometry(1080, 760)
        self.assertEqual(geo["x"], 317)
        self.assertEqual(geo["w"], 1080 - 4 - 317)
        self.assertEqual(geo["body_y"], 80)
        state = file_helpers._file_preview_state({"name": "a.py"}, "auto", geo)
        self.assertEqual(state["view"], "text")
        self.assertTrue(state["supported"])
        self.assertEqual(state["notice_h"], 0)
        self.assertEqual(state["view_top"], 80)
        prompt = file_helpers._file_preview_state({"name": "a.bin"}, "auto", geo)
        self.assertEqual(prompt["view"], "prompt")
        self.assertFalse(prompt["supported"])
        self.assertEqual(prompt["notice_h"], 40)
        self.assertEqual(prompt["view_top"], 120)
        self.assertEqual(file_helpers._file_preview_state(
            {"name": "a.bin"}, "text", geo)["view"], "text")
        self.assertEqual(file_helpers._file_preview_state(
            {"name": "a.bin"}, "hex", geo)["view"], "hex")
        raw = bytes([0, 1, 31, 32, 65, 126, 127, 255]) + b"ABCDEFGH"
        dump = file_helpers._hex_dump_model(raw)
        lines = dump["text"].splitlines()
        self.assertEqual(len(lines), 1)
        self.assertTrue(lines[0].startswith(
            "00000000  00 01 1F 20 41 7E 7F FF"))
        self.assertIn("|... A~..ABCDEFGH|", lines[0])
        dump2 = file_helpers._hex_dump_model(b"A" * 16 + b"B" * 16)
        lines2 = dump2["text"].splitlines()
        self.assertEqual(len(lines2), 2)
        self.assertTrue(lines2[0].startswith("00000000  41 41 41"))
        self.assertTrue(lines2[1].startswith("00000010  42 42 42"))

    def test_preview_utf8_and_late_file_results(self):
        raw = ("a" * 65535 + "文字😀").encode()
        self.assertEqual(file_helpers._preview_text(raw, False)[-3:], "文字😀")
        for missing in (1, 2, 3):
            self.assertEqual(file_helpers._preview_text(raw[:-missing], True)[-2:], "文字")
        client = app_base.AgentClientBase.__new__(app_base.AgentClientBase)
        _mount_components(client)
        client.current_file = {"path": "same.txt", "generation": 3}
        client.file_mode = "hex"
        client.file_io._apply_file_read_result(["file", 2, "text", "stale", None, ""])
        self.assertNotIn("text", client.current_file)
        client.file_io._apply_file_read_result(["file", 3, "text", "new", None, ""])
        self.assertEqual(client.current_file["text"], "new")
        self.assertEqual(client.file_mode, "hex")

    def test_read_file_worker_modes_and_diff(self):
        with tempfile.TemporaryDirectory() as root:
            path = os.path.join(root, "large.pptx")
            with open(path, "wb") as fp:
                fp.write(b"PK\x00" + b"x" * 70000)
            data = file_helpers._read_file_worker(path, 2, "text", False, 70003)
            self.assertEqual(data[3], "PK\ufffd" + "x" * (65536 - 3))
            diff = [b"old", b"new", "\n@@ -1 +1 @@"]
            with patch.object(ui, "git_file_diff", return_value=diff, create=True) as git:
                data = file_helpers._read_file_worker(path, 3, "text", True, 5000000)
                self.assertEqual(data, ["file", 3, "text", "new", "old", diff[2]])
                file_helpers._read_file_worker(path, 4, "text", True, 9000000)
                git.assert_called_once_with(path, common.MAX_TEXT_PREVIEW)
            with patch.object(ui, "git_file_diff", return_value=[b"", b"new", ""], create=True):
                data = file_helpers._read_file_worker(path, 5, "text", True, 100, "U")
                self.assertEqual(data, ["file", 5, "text", "new", "", ""])

    def test_sanitize_editor_text_for_clipboard_safe_binary(self):
        raw = "A\x00B\x01C\n\tD\x7fE\x85F"
        cleaned = file_helpers._sanitize_editor_text(raw)
        self.assertEqual(cleaned, "A\ufffdB\ufffdC\n\tD\ufffdE\ufffdF")
        self.assertEqual(file_helpers._sanitize_editor_text(None), "")

    def _model_pick_app(self):
        client = app_main.AgentClientApp.__new__(app_main.AgentClientApp)
        _mount_components(client)

        class _PickListStub:
            def __init__(self):
                self.visible = False
                self.x = 0
                self.y = 0
                self.width = 0
                self.height = 0
                self.row_height = 38
                self.row_gap = 0
                self.pad_x = 0
                self.scroll = 0
                self.selected = -1
                self.notify_count = 0
                self.row_factory = None
                self.count_source = None
                self.item_source = None
                self.on_bind = None
                self.on_select = None
                self.on_activate = None

            def count(self):
                if self.count_source is None:
                    return 0
                return int(self.count_source())

            def notify(self):
                self.notify_count += 1
                if self.selected >= self.count():
                    self.selected = -1

        client.win = types.SimpleNamespace(layout=lambda: None,
                                            invalidate=lambda: None)
        client.design_client_size = lambda: [1080, 760]
        client.nav_mode = "model"
        client.hover = ""
        store = model_store.normalize_store({})
        pid = model_store.upsert_provider(
            store, "", "Local", "http://127.0.0.1:9000/v1", "sk-local")
        model_store.upsert_model(store, pid, "old", "Old", 64000, 4096)
        client.model_store = store
        client.model_selected_provider = 0
        client.model_selected_model = 0
        client.model_model_scroll = 0
        client.model_modal = ""
        client.model_modal_action = ""
        client.model_modal_error = ""
        client.model_edit_provider_id = ""
        client.model_edit_model_id = ""
        client.model_refresh_state = ""
        client.model_refresh_message = ""
        client.model_refresh_proc = None
        client.model_refresh_output = ""
        client.model_refresh_error = ""
        client.model_refresh_provider_id = ""
        client.model_refresh_key = ""
        client.model_refresh_urls = []
        client.model_refresh_index = 0
        client.model_catalog_proc = None
        client.model_catalog_index = {}
        client.model_catalog_loaded = False
        client.model_catalog_attempted = True
        client.model_catalog_saved_targets = {}
        client.model_pick_provider_id = ""
        client.model_pick_models = []
        client.model_pick_checked = []
        client.model_key_input = types.SimpleNamespace(password=True)
        client.model_inputs = []
        client.toasts = []
        client.show_toast = lambda message: client.toasts.append(message)
        client.model_pick_list = _PickListStub()
        client.model_pick_list.row_factory = client.model_dialog.make_model_pick_row
        client.model_pick_list.count_source = client.model_dialog.model_pick_count
        client.model_pick_list.item_source = client.model_dialog.model_pick_item
        client.model_pick_list.on_bind = client.model_dialog.bind_model_pick_row
        client.model_pick_list.on_select = client.model_dialog.on_model_pick_select
        client.model_pick_list.on_activate = client.model_dialog.on_model_pick_select
        return client, pid

    def test_model_modal_sets_user_context(self):
        app = app_main.AgentClientApp.__new__(app_main.AgentClientApp)
        _mount_components(app)
        app.win = types.SimpleNamespace(layout=lambda: None,
                                        invalidate=lambda: None)
        app.design_client_size = lambda: [1080, 760]
        app.nav_mode = "model"
        app.hover = ""
        store = model_store.normalize_store({})
        pid = model_store.upsert_provider(
            store, "", "Local", "http://127.0.0.1:9000/v1", "sk-local")
        model_store.upsert_model(store, pid, "m1", "M1", 200000, 32000)
        app.model_store = store
        app.model_selected_provider = 0
        app.model_selected_model = 0
        app.model_modal = ""
        app.model_modal_action = ""
        app.model_modal_error = ""
        app.model_edit_provider_id = ""
        app.model_edit_model_id = ""
        app.toasts = []
        app.show_toast = lambda message: app.toasts.append(message)
        controls = {}
        for name in ("name", "base", "key", "model_id", "model_name",
                     "context"):
            controls[name] = types.SimpleNamespace(
                text="", cue="", visible=False, password=False)
        app.model_name_input = controls["name"]
        app.model_base_input = controls["base"]
        app.model_key_input = controls["key"]
        app.model_model_id_input = controls["model_id"]
        app.model_model_name_input = controls["model_name"]
        app.model_context_input = controls["context"]
        app.model_inputs = list(controls.values())
        app.model_pick_list = types.SimpleNamespace(
            selected=-1, scroll=0, visible=False, notify=lambda: None)
        app.model_state._model_at_selection = lambda: store["providers"][0][
            "models"][0]
        app.model_dialog._open_model_modal("model", "edit")
        self.assertEqual(controls["context"].text, "")
        controls["context"].text = "128K"
        app.model_dialog._save_model_modal()
        again = model_store.load_store()
        provider = again["providers"][
            model_store.find_provider(again, pid)]
        model = provider["models"][0]
        self.assertEqual(model["context"], 200000)
        self.assertEqual(model["user_context"], 128000)
        self.assertEqual(
            model_store.model_pick_subtitle(model),
            "推理 低/中/高 · 上下文 128K · 最大输出 32K")
        # 不能超过模型支持上限。
        app.model_selected_provider = 0
        app.model_selected_model = 0
        app.model_store = again
        app.model_state._model_at_selection = lambda: model
        app.model_dialog._open_model_modal("model", "edit")
        self.assertEqual(controls["context"].text, "128000")
        controls["context"].text = "1M"
        app.model_dialog._save_model_modal()
        self.assertIn("不能超过模型支持上限", app.model_modal_error)
        # 留空保存时清除用户自定义值，回到模型自身上限。
        app.model_selected_provider = 0
        app.model_selected_model = 0
        app.model_store = model_store.load_store()
        app.model_dialog._open_model_modal("model", "edit")
        controls["context"].text = ""
        app.model_dialog._save_model_modal()
        cleared = model_store.load_store()["providers"][0]["models"][0]
        self.assertNotIn("user_context", cleared)
        # 非法格式不会保存。
        app.model_store = model_store.load_store()
        app.model_dialog._open_model_modal("model", "edit")
        controls["context"].text = "bad"
        app.model_dialog._save_model_modal()
        self.assertIn("格式无效", app.model_modal_error)

    def test_model_page_has_single_fetch_button(self):
        g = model_geometry._model_page_geometry(1360, 920, 317)
        self.assertEqual([b["key"] for b in g["model_buttons"]],
                         ["model_fetch"])
        fetch = g["model_buttons"][0]
        add = g["provider_buttons"][0]
        self.assertEqual(fetch["y"], add["y"])
        self.assertEqual(fetch["h"], add["h"])
        self.assertEqual(fetch["w"], add["w"])
        self.assertEqual(fetch["text"], "获取模型列表")

    def test_model_refresh_opens_picker_without_catalog_fetch(self):
        client, pid = self._model_pick_app()
        client.model_refresh_provider_id = pid
        client.model_refresh_output = json.dumps({"data": [
            {"id": "fresh-model", "context_length": 128000,
             "max_output_tokens": 16000}]})
        client.model_refresh_urls = ["http://127.0.0.1:9000/v1/models"]
        client.model_refresh_index = 0
        client.model_catalog_attempted = False
        client.model_refresh._on_model_refresh_event(
            {"event": "exit", "code": 0, "text": "", "pid": 1})
        # 获取模型列表只请求供应商接口，立即打开勾选弹窗，不等待能力目录。
        self.assertEqual(client.model_modal, "pick_models")
        self.assertEqual(client.model_refresh_state, "ok")
        self.assertIsNone(client.model_catalog_proc)
        self.assertFalse(client.model_catalog_attempted)
        self.assertEqual(client.model_pick_models[0]["id"], "fresh-model")

    def test_model_pick_selection_refreshes_catalog_background(self):
        client, pid = self._model_pick_app()
        catalog_path = os.path.join(tempfile.mkdtemp(prefix="ac_catalog_"),
                                    "catalog.json")
        write_text(catalog_path, json.dumps({"opencode": {"models": {
            "deepseek-v4.1-flash": {
                "id": "deepseek-v4.1-flash",
                "reasoning": True,
                "reasoning_options": [
                    {"type": "effort", "values": ["low", "high", "max"]}],
                "limit": {"context": 1000000, "output": 384000},
            },
        }}}))
        saved = os.environ.get("CODEV_MODEL_CATALOG_PATH")
        os.environ["CODEV_MODEL_CATALOG_PATH"] = catalog_path
        try:
            fetched = [
                {"id": "deepseek-v4.1-flash",
                 "name": "deepseek-v4.1-flash"},
                {"id": "other-model", "name": "Other"},
            ]
            self.assertTrue(client.model_dialog._open_model_pick(pid, fetched))
            client.model_catalog_attempted = False
            client.model_catalog_loaded = False
            client.model_catalog_index = {}
            launched = []

            class _Proc:
                def pid(self):
                    return 1234

            def fake_open(command, args, cwd="", env=None, on_event=None):
                launched.append(list(args))
                return _Proc()

            with patch("src.pages.model.model_refresh.process.open",
                       side_effect=fake_open):
                client.model_dialog.on_model_pick_select(0)
            # 勾选模型后才启动后台目录请求，并且不改变当前勾选弹窗状态。
            self.assertEqual(len(launched), 1)
            self.assertTrue(client.model_catalog_attempted)
            self.assertEqual(client.model_modal, "pick_models")
            client.model_catalog_proc = None
            client.model_refresh._finish_catalog_refresh(False)
        finally:
            if saved is None:
                os.environ.pop("CODEV_MODEL_CATALOG_PATH", None)
            else:
                os.environ["CODEV_MODEL_CATALOG_PATH"] = saved
        models = client.model_pick_models
        # 只补全勾选的模型，未勾选的候选模型保持接口原值。
        self.assertEqual(models[0]["context"], 1000000)
        self.assertEqual(models[0]["output"], 384000)
        self.assertEqual(models[0]["reasoning_levels"], ["low", "high", "max"])
        self.assertEqual(models[1].get("context", model_store.DEFAULT_CONTEXT),
                         model_store.DEFAULT_CONTEXT)
        self.assertNotIn("reasoning_levels", models[1])
        self.assertEqual(
            model_store.model_pick_subtitle(models[0]),
            "推理 低/高/最高 · 上下文 1M · 最大输出 384K")

    def test_model_pick_confirm_refreshes_saved_selection(self):
        client, pid = self._model_pick_app()
        catalog_path = os.path.join(tempfile.mkdtemp(prefix="ac_catalog_"),
                                    "catalog.json")
        write_text(catalog_path, json.dumps({"opencode": {"models": {
            "selected-model": {
                "id": "selected-model",
                "reasoning": True,
                "reasoning_options": [
                    {"type": "effort", "values": ["low", "high"]}],
                "limit": {"context": 128000, "output": 8192},
            },
        }}}))
        saved = os.environ.get("CODEV_MODEL_CATALOG_PATH")
        os.environ["CODEV_MODEL_CATALOG_PATH"] = catalog_path
        try:
            fetched = [
                {"id": "selected-model", "name": "Selected"},
                {"id": "skipped-model", "name": "Skipped"},
            ]
            self.assertTrue(client.model_dialog._open_model_pick(pid, fetched))
            client.model_catalog_attempted = False
            client.model_catalog_loaded = False
            client.model_catalog_index = {}
            client.model_pick_checked = [True, False, False]
            launched = []

            class _Proc:
                def pid(self):
                    return 4321

            def fake_open(command, args, cwd="", env=None, on_event=None):
                launched.append(list(args))
                return _Proc()

            with patch("src.pages.model.model_refresh.process.open",
                       side_effect=fake_open):
                client.model_dialog._confirm_model_pick()
            self.assertEqual(len(launched), 1)
            self.assertEqual(client.model_modal, "")
            client.model_catalog_proc = None
            client.model_refresh._finish_catalog_refresh(False)
        finally:
            if saved is None:
                os.environ.pop("CODEV_MODEL_CATALOG_PATH", None)
            else:
                os.environ["CODEV_MODEL_CATALOG_PATH"] = saved
        stored = model_store.load_store()
        provider = stored["providers"][model_store.find_provider(stored, pid)]
        self.assertEqual([m["id"] for m in provider["models"]],
                         ["selected-model"])
        model = provider["models"][0]
        self.assertEqual(model["context"], 128000)
        self.assertEqual(model["output"], 8192)
        self.assertEqual(model["reasoning_levels"], ["low", "high"])
        # 已保存到配置中的模型也会同步到内存并持久化。
        memory_provider = client.model_store["providers"][
            model_store.find_provider(client.model_store, pid)]
        self.assertEqual(memory_provider["models"][0]["context"], 128000)

    def test_model_page_card_shows_capability_subtitle(self):
        client, _ = self._model_pick_app()
        store = model_store.normalize_store({})
        pid = model_store.upsert_provider(
            store, "", "Local", "http://127.0.0.1:9000/v1", "sk-local")
        provider = store["providers"][model_store.find_provider(store, pid)]
        provider["models"] = [
            {"id": "deepseek-v4.1-flash", "name": "DeepSeek",
             "context": 1000000, "output": 393216,
             "reasoning_levels": ["low", "high"]},
        ]
        client.model_store = store
        client.model_selected_provider = 0
        client.model_selected_model = 0
        client.model_provider_scroll = 0
        client.model_model_scroll = 0
        client.hover = ""
        client.model_modal = ""
        client.model_refresh_state = ""
        client.model_refresh_message = ""
        client.model_test_state = ""
        client.model_test_message = ""
        texts = []

        class _Painter:
            def text(self, value, x, y, w, h, size, color, align):
                texts.append(str(value))

            def __getattr__(self, name):
                return lambda *args, **kwargs: None

        client.model_paint.paint_model_page(_Painter(), 1360, 920)
        self.assertIn("DeepSeek", texts)
        self.assertIn("推理 低/高 · 上下文 1M · 最大输出 393K", texts)
        self.assertNotIn("deepseek-v4.1-flash", texts)

    def test_model_pick_open_toggle_and_confirm(self):
        client, pid = self._model_pick_app()
        fetched = [{"id": "new", "name": "New", "context": 32000,
                    "output": 2048},
                   {"id": "old", "name": "Fetched Old"}]
        self.assertTrue(client.model_dialog._open_model_pick(pid, fetched))
        self.assertEqual(client.model_modal, "pick_models")
        self.assertEqual([m["id"] for m in client.model_pick_models],
                         ["new", "old"])
        self.assertEqual(client.model_pick_checked, [False, True])
        self.assertEqual(client.model_pick_models[1]["name"], "Old")
        width = 1080
        height = 760
        g = model_geometry._model_pick_geometry(
            width, height, client._model_area_x())
        pick_list = client.model_pick_list
        self.assertTrue(pick_list.visible)
        self.assertEqual(
            (pick_list.x, pick_list.y, pick_list.width, pick_list.height),
            (g["list_x"], g["list_y"], g["list_w"], g["list_h"]))
        self.assertEqual(pick_list.row_height, model_geometry.MODEL_PICK_ROW_H)
        self.assertEqual(pick_list.row_gap, 0)
        self.assertEqual(pick_list.pad_x, 0)
        self.assertEqual(pick_list.selected, -1)
        self.assertEqual(pick_list.scroll, 0)
        self.assertEqual(pick_list.count(), 2)
        self.assertEqual(pick_list.item_source(1), "old")
        client.model_dialog.on_model_pick_select(0)
        self.assertEqual(client.model_pick_checked, [True, True])
        self.assertEqual(pick_list.selected, -1)
        client.model_interaction.handle_model_surface_click(
            g["confirm_x"] + 10, g["button_y"] + 10, width, height)
        provider = client.model_store["providers"][
            model_store.find_provider(client.model_store, pid)]
        self.assertEqual([m["id"] for m in provider["models"]],
                         ["new", "old"])
        self.assertEqual(provider["models"][1]["name"], "Old")
        self.assertEqual(client.model_store["current_provider"], pid)
        self.assertEqual(client.model_store["current_model"], "old")
        self.assertEqual(client.model_modal, "")
        self.assertFalse(pick_list.visible)
        self.assertEqual(pick_list.selected, -1)
        self.assertEqual(pick_list.scroll, 0)
        self.assertEqual(client.model_refresh_state, "ok")
        saved = model_store.load_store()
        saved_provider = saved["providers"][model_store.find_provider(saved, pid)]
        self.assertEqual([m["id"] for m in saved_provider["models"]],
                         ["new", "old"])

    def test_model_pick_empty_selection_cancel_and_scroll(self):
        client, pid = self._model_pick_app()
        fetched = [{"id": "m" + str(i), "name": "M" + str(i)}
                   for i in range(20)]
        self.assertTrue(client.model_dialog._open_model_pick(pid, fetched))
        self.assertEqual(len(client.model_pick_models), 21)
        self.assertEqual(sum(client.model_pick_checked), 1)
        pick_list = client.model_pick_list
        self.assertTrue(pick_list.visible)
        self.assertEqual(pick_list.count(), 21)
        width = 1080
        height = 760
        g = model_geometry._model_pick_geometry(
            width, height, client._model_area_x())
        client.model_interaction.handle_model_surface_click(
            g["controls_x"] + 10, g["controls_y"] + 10, width, height)
        self.assertEqual(sum(client.model_pick_checked), 21)
        client.model_interaction.handle_model_surface_click(
            g["controls_x"] + 10, g["controls_y"] + 10, width, height)
        self.assertEqual(sum(client.model_pick_checked), 0)
        client.model_interaction.handle_model_surface_click(
            g["confirm_x"] + 10, g["button_y"] + 10, width, height)
        self.assertEqual(client.model_modal, "pick_models")
        self.assertEqual(client.model_modal_error, "请至少选择一个模型")
        pick_list.scroll = 76
        client.model_interaction.handle_model_wheel(
            -120, g["list_x"] + 20, g["list_y"] + 20, width, height)
        self.assertEqual(pick_list.scroll, 76)
        client.model_dialog.on_model_pick_select(0)
        self.assertEqual(client.model_pick_checked[0], True)
        self.assertEqual(pick_list.selected, -1)
        self.assertEqual(pick_list.scroll, 76)
        client.model_interaction.handle_model_surface_click(
            g["cancel_x"] + 10, g["button_y"] + 10, width, height)
        self.assertEqual(client.model_modal, "")
        self.assertEqual(client.model_pick_models, [])
        self.assertFalse(pick_list.visible)
        self.assertEqual(pick_list.scroll, 0)
        self.assertEqual(pick_list.selected, -1)
        provider = client.model_store["providers"][
            model_store.find_provider(client.model_store, pid)]
        self.assertEqual([m["id"] for m in provider["models"]], ["old"])

    def test_model_pick_row_binds_checkbox_and_labels(self):
        client, pid = self._model_pick_app()
        fetched = [
            {"id": "same", "context": 1000000, "output": 393216,
             "reasoning_levels": ["minimal", "low", "medium", "high", "xhigh"]},
            {"id": "id-two", "name": "Two"},
        ]
        self.assertTrue(client.model_dialog._open_model_pick(pid, fetched))

        class _Part:
            def __init__(self):
                self.text = ""
                self.visible = True
                self.background = ""
                self.border_color = ""
                self.foreground = ""
                self.x = 0
                self.y = 0
                self.width = 0
                self.height = 0

        class _Row:
            def __init__(self):
                self.parts = {"pickCheck": _Part(), "pickName": _Part(),
                              "pickId": _Part()}

            def find(self, name):
                return self.parts.get(name)

        row = _Row()
        client.model_dialog.bind_model_pick_row(row, 0, "same")
        check = row.find("pickCheck")
        title = row.find("pickName")
        sub = row.find("pickId")
        self.assertEqual(check.text, "")
        self.assertEqual(check.background, "#FFFFFF")
        self.assertEqual(check.border_color, "#C5CCD8")
        self.assertEqual(title.text, "same")
        self.assertEqual(title.y, 3)
        self.assertTrue(sub.visible)
        self.assertEqual(
            sub.text,
            "推理 极低/低/中/高/极高 · 上下文 1M · 最大输出 393K")
        self.assertEqual(title.width, client.model_pick_list.width - 56)
        client.model_dialog.on_model_pick_select(0)
        client.model_dialog.bind_model_pick_row(row, 0, "same")
        self.assertEqual(check.text, "✓")
        self.assertEqual(check.background, common.PRIMARY)
        self.assertEqual(check.border_color, common.PRIMARY)
        client.model_dialog.bind_model_pick_row(row, 1, "id-two")
        self.assertTrue(sub.visible)
        self.assertEqual(sub.text,
                         "推理 低/中/高 · 上下文 200K · 最大输出 32K")
        self.assertEqual(title.text, "Two")
        self.assertEqual(title.y, 3)
        self.assertEqual(sub.width, client.model_pick_list.width - 56)

    def test_model_pick_all_toggle(self):
        client, pid = self._model_pick_app()
        fetched = [{"id": "a"}, {"id": "b"}]
        self.assertTrue(client.model_dialog._open_model_pick(pid, fetched))
        self.assertTrue(client.model_dialog._open_model_pick(
            pid, [{"id": "a"}, {"id": "b"}]))
        self.assertEqual(client.model_pick_checked, [False, False, True])
        self.assertEqual(client.model_pick_list.selected, -1)
        client.model_dialog._toggle_model_pick_all()
        self.assertEqual(client.model_pick_checked, [True, True, True])
        self.assertEqual(client.model_pick_list.selected, -1)
        client.model_dialog._toggle_model_pick_all()
        self.assertEqual(client.model_pick_checked, [False, False, False])
        client.model_dialog._confirm_model_pick()
        self.assertEqual(client.model_modal_error, "请至少选择一个模型")
        self.assertTrue(client.model_pick_list.visible)

    def test_model_page_wheel_direction(self):
        client, pid = self._model_pick_app()
        provider = client.model_store["providers"][
            model_store.find_provider(client.model_store, pid)]
        provider["models"] = [
            {"id": "m" + str(i), "name": "M" + str(i), "context": 200000,
             "output": 32000} for i in range(20)]
        for i in range(20):
            client.model_store["providers"].append(
                {"id": "p" + str(i), "name": "P" + str(i),
                 "base_url": "http://127.0.0.1:9000/v1", "api_key": "",
                 "models": []})
        client.model_provider_scroll = 0
        client.model_model_scroll = 0
        width = 1080
        height = 760
        g = model_geometry._model_page_geometry(
            width, height, client._model_area_x())
        my = g["list_y"] + 20
        mx = g["m_x"] + 20
        client.model_interaction.handle_model_wheel(
            120, mx, my, width, height)
        self.assertEqual(client.model_model_scroll, 0)
        client.model_interaction.handle_model_wheel(
            -120, mx, my, width, height)
        self.assertEqual(client.model_model_scroll,
                         model_geometry.MODEL_MODEL_ROW_H)
        client.model_interaction.handle_model_wheel(
            120, mx, my, width, height)
        self.assertEqual(client.model_model_scroll, 0)
        client.model_interaction.handle_model_wheel(
            -120, g["p_x"] + 20, my, width, height)
        self.assertEqual(client.model_provider_scroll,
                         model_geometry.MODEL_PROVIDER_ROW_H)

    def test_model_selector_closes_after_picking_model(self):
        app = app_main.AgentClientApp.__new__(app_main.AgentClientApp)
        _mount_components(app)
        store = model_store.normalize_store({})
        pid = model_store.upsert_provider(
            store, "", "Local", "http://127.0.0.1:9000/v1", "sk-local")
        model_store.upsert_model(store, pid, "m1", "Model One", 64000, 4096)
        model_store.upsert_model(store, pid, "m2", "Model Two", 64000, 4096)
        model_store.set_current(store, pid, "m1")
        app.model_store = store
        app.model_selector_open = True
        app.model_popup_provider = 0
        app.reason_slider_drag = False
        app.model_popup_hover_side = ""
        app.model_popup_hover_row = -1
        app.reasoning_hover = -1
        app.reasoning_labels = []
        app.reasoning_index = 0
        app.access_labels = ["请求批准", "帮我批准", "完全访问权限"]
        app.access_index = 1
        app.composer_box_x = 328
        app.win = types.SimpleNamespace(invalidate=lambda: None)
        app.design_client_size = lambda: [1080, 760]
        app.design_pos = lambda ev: [ev[0], ev[1]]
        app.model_popup_view = types.SimpleNamespace(visible=True)
        app.project = {"path": self.root}
        app.current_session = None
        app.home = self.root
        app.active_run = None
        connections = []
        app.codex = types.SimpleNamespace(
            start_connection=lambda choice, cwd: connections.append(
                [choice, cwd]))
        picked = []
        app.model_state = types.SimpleNamespace(
            _model_label=lambda: "Model One",
            _select_model_by_ids=lambda provider_id, model_id: picked.append(
                [provider_id, model_id]))
        g = app.chat_model_picker._model_popup_geometry(1080, 760)
        x = g["mx"] + 10
        y = g["list_y"] + g["row_h"] + 8
        app.chat_model_picker.on_model_selector_popup_click([x, y])
        self.assertEqual(picked, [[pid, "m2"]])
        self.assertEqual(store.get("current_provider"), pid)
        self.assertEqual(store.get("current_model"), "m2")
        self.assertFalse(app.model_selector_open)
        self.assertFalse(app.model_popup_view.visible)
        self.assertEqual(len(connections), 1)
        self.assertEqual(connections[0][0]["provider_id"], pid)
        self.assertEqual(connections[0][0]["model_id"], "m2")
        self.assertEqual(connections[0][1], self.root)
        selection = model_store.read_codex_selection()
        self.assertEqual(selection["provider"], pid)
        self.assertEqual(selection["model"], "m2")

    def test_model_selector_context_tiers_and_persist(self):
        app = app_main.AgentClientApp.__new__(app_main.AgentClientApp)
        _mount_components(app)
        store = model_store.normalize_store({})
        pid = model_store.upsert_provider(
            store, "", "Local", "http://127.0.0.1:9000/v1", "sk-local")
        model_store.upsert_model(store, pid, "m1", "Model One", 1000000,
                                 393216)
        model_store.set_current(store, pid, "m1")
        app.model_store = store
        app.model_selector_open = True
        app.model_popup_provider = 0
        app.reason_slider_drag = False
        app.context_slider_drag = False
        app.model_popup_hover_side = ""
        app.model_popup_hover_row = -1
        app.reasoning_hover = -1
        app.reasoning_labels = []
        app.reasoning_index = 0
        app.reasoning_values = []
        app.context_values = []
        app.context_labels = []
        app.context_descriptions = []
        app.context_index = 0
        app.access_labels = ["请求批准", "帮我批准", "完全访问权限"]
        app.access_index = 1
        app.composer_box_x = 328
        app.win = types.SimpleNamespace(invalidate=lambda: None)
        app.design_client_size = lambda: [1080, 760]
        app.design_pos = lambda ev: [ev[0], ev[1]]
        app.model_popup_view = types.SimpleNamespace(visible=True)
        app.project = {"path": self.root}
        app.current_session = None
        app.home = self.root
        app.active_run = None
        connections = []
        app.codex = types.SimpleNamespace(
            start_connection=lambda choice, cwd: connections.append(
                [choice, cwd]))
        app.model_state = types.SimpleNamespace(
            _model_label=lambda: "Model One",
            _select_model_by_ids=lambda provider_id, model_id: None)
        app.chat_model_picker._sync_reasoning_levels()
        self.assertEqual(app.context_values[-1], 1000000)
        self.assertEqual(app.context_values[0], 32000)
        self.assertEqual(app.context_index, len(app.context_values) - 1)
        g = app.chat_model_picker._model_popup_geometry(1080, 760)
        self.assertGreaterEqual(g["context_y"], g["y"] + g["top_h"])
        self.assertLessEqual(g["context_slider_y"] + g["slider_h"],
                             g["y"] + g["h"])
        index = app.context_values.index(128000)
        span = g["slider_w"] - 48
        x = g["slider_x"] + 24 + span * index // (
            len(app.context_values) - 1)
        y = g["context_slider_y"] + g["slider_h"] // 2
        app.chat_model_picker.on_model_selector_popup_down([x, y])
        self.assertTrue(app.context_slider_drag)
        app.chat_model_picker.on_model_selector_popup_up([x, y])
        self.assertFalse(app.context_slider_drag)
        self.assertEqual(app.context_index, index)
        saved = model_store.load_store()["providers"][0]["models"][0]
        self.assertEqual(saved["user_context"], 128000)
        self.assertIn("上下文 128K", model_store.model_pick_subtitle(saved))
        self.assertEqual(app.context_values[-1], 1000000)
        self.assertEqual(len(connections), 1)
        self.assertEqual(connections[0][0]["model"]["user_context"], 128000)
        # 选择最高档时清除用户限制，回到模型支持的最大上下文。
        x_max = g["slider_x"] + g["slider_w"] - 24
        app.chat_model_picker.on_model_selector_popup_click([x_max, y])
        self.assertTrue(app.model_selector_open)
        self.assertEqual(app.context_index, len(app.context_values) - 1)
        cleared = model_store.load_store()["providers"][0]["models"][0]
        self.assertNotIn("user_context", cleared)
        self.assertIn("上下文 1M", model_store.model_pick_subtitle(cleared))

    def test_context_tiers_follow_model_switch(self):
        app = app_main.AgentClientApp.__new__(app_main.AgentClientApp)
        _mount_components(app)
        store = model_store.normalize_store({})
        pid = model_store.upsert_provider(
            store, "", "Local", "http://127.0.0.1:9000/v1", "sk-local")
        model_store.upsert_model(store, pid, "big", "Big", 1000000, 393216)
        model_store.upsert_model(store, pid, "small", "Small", 64000, 8192)
        model_store.set_current(store, pid, "big")
        model_store.set_model_context_limit(store, pid, "big", 200000)
        app.model_store = store
        app.reasoning_index = 0
        app.reasoning_values = ["default", "low", "medium", "high"]
        app.context_values = []
        app.context_labels = []
        app.context_descriptions = []
        app.context_index = 0
        app.chat_model_picker._sync_reasoning_levels()
        self.assertEqual(app.context_values[-1], 1000000)
        self.assertEqual(app.context_values[app.context_index], 200000)
        model_store.set_current(store, pid, "small")
        app.chat_model_picker._sync_reasoning_levels()
        self.assertEqual(app.context_values[-1], 64000)
        self.assertEqual(app.context_index, len(app.context_values) - 1)
        model_store.set_current(store, pid, "big")
        app.chat_model_picker._sync_reasoning_levels()
        self.assertEqual(app.context_values[app.context_index], 200000)

    def test_model_switch_defers_reconnect_during_active_run(self):
        app = app_main.AgentClientApp.__new__(app_main.AgentClientApp)
        _mount_components(app)
        store = model_store.normalize_store({})
        pid = model_store.upsert_provider(
            store, "", "Local", "http://127.0.0.1:9000/v1", "sk-local")
        model_store.upsert_model(store, pid, "m1", "Model One", 64000, 4096)
        model_store.set_current(store, pid, "m1")
        app.model_store = store
        app.project = {"path": self.root}
        app.current_session = None
        app.home = self.root
        app.active_run = {"finished": False}
        connections = []
        app.codex = types.SimpleNamespace(
            start_connection=lambda choice, cwd: connections.append(
                [choice, cwd]))
        app.chat_model_picker._sync_codex_model_change()
        self.assertEqual(len(connections), 0)
        self.assertTrue(app.codex_reconnect_pending)
        self.assertEqual(model_store.read_codex_selection()["model"], "m1")
        app.active_run = None
        app.chat_model_picker._flush_pending_codex_reconnect()
        self.assertFalse(app.codex_reconnect_pending)
        self.assertEqual(len(connections), 1)
        self.assertEqual(connections[0][0]["model_id"], "m1")

    def test_geometry_helpers(self):
        self.assertEqual(common._input_top(760), 568)
        self.assertEqual(common._send_x(1080), 324 + (1080 - 336) - 60)
        self.assertEqual(common._nav_hit(30, 64), "nav_file")
        self.assertEqual(common._nav_hit(30, 112), "nav_chat")
        self.assertEqual(common._nav_hit(30, 159), "nav_git")
        self.assertEqual(common._nav_hit(30, 232), "nav_remote")
        self.assertEqual(common._nav_hit(30, 838), "")


class ChatPreviewTests(unittest.TestCase):
    def test_empty(self):
        self.assertEqual(chat_render._chat_parts([], "", [], "", "", None, {}), [])

    def test_output_cards_and_links(self):
        path = "C:/测试文件/研究院-端侧智能（修订版）.pptx"
        token = ':codex-file-citation{path="' + path + '"\\\npurpose="output"}'
        second = ':codex-file-citation{purpose="output" path="C:/报告 [2].pdf"}'
        links = {}
        msg = [{"role": "assistant", "text": "已完成。\n" + token + "\n完毕。"}]
        parts = chat_render._chat_parts(msg, "", [{"text": second}], "", "", None, links)
        self.assertEqual(sum(p[0] == "output" for p in parts), 2)
        self.assertIn(["output", "研究院-端侧智能（修订版）.pptx", "agentclient:output/0"], parts)
        self.assertIn(["output", "报告 [2].pdf", "agentclient:output/1"], parts)
        doc = _block_text(parts)
        self.assertNotIn(":codex-file-citation", doc)
        self.assertIn("已完成。", doc)
        self.assertIn("完毕。", doc)
        self.assertEqual(links["agentclient:output/0"], {"kind": "file", "path": path})
        client = app_base.AgentClientBase.__new__(app_base.AgentClientBase)
        _mount_components(client)
        client.activity_links = links
        client.chat_image_paths = {}
        with patch.object(client.chat_history, "_open_chat_target") as opened:
            _click(client, "agentclient:output/0")
            opened.assert_called_once_with(path)
        self.assertIn(token, msg[0]["text"])

    def test_output_card_ignores_literal_and_unfinished_markers(self):
        token = ':codex-file-citation{path="D:/样例.txt" purpose="output"}'
        samples = [("user", token), ("assistant", "~~~\n" + token + "\n~~~"),
                   ("assistant", "`" + token + "`"), ("assistant", token[:-1]),
                   ("assistant", token.replace("output", "input"))]
        for role, body in samples:
            links = {}
            parts = chat_render._chat_parts([{"role": role, "text": body}], "", [],
                                             "", "", None, links)
            self.assertIn([role, body], parts)
            self.assertFalse(links)

    def test_history_and_stream_in_one_document(self):
        messages = [{"role": "user", "text": "## 标题\n\n- 列表"},
                    {"role": "assistant", "text": "**回复**"}]
        live = [{"text": "  "}, {"text": "~~~py\n    print(1)"}]
        parts = chat_render._chat_parts(messages, "下一条", live, "运行中", "执行测试", None, {})
        self.assertEqual(parts, [
            ["user", "## 标题\n\n- 列表"], ["assistant", "**回复**"], ["user", "下一条"],
            ["assistant", "~~~py\n    print(1)"]])
        self.assertEqual(len(messages), 2)
        self.assertEqual(messages[0]["text"], "## 标题\n\n- 列表")

    def test_marker_collision(self):
        raw = "~~~\r\n:::\r\n:::assistant\r::::\r\n~~~"
        parts = chat_render._chat_parts([], raw, [], "状态", "", None, {})
        self.assertEqual(parts, [["user", "~~~\n:::\n:::assistant\n::::\n~~~"]])

    def test_all_loaded_messages_keep_their_full_text(self):
        messages = [{"role": "assistant", "text": "past-" + str(i)} for i in range(51)]
        messages[-1]["text"] = "字" * 6001
        parts = chat_render._chat_parts(messages, "pending", [], "", "", None, {})
        doc = _block_text(parts)
        self.assertIn("past-0\n", doc)
        self.assertIn("past-1\n", doc)
        self.assertEqual(sum(p[0] == "assistant" for p in parts), 51)
        self.assertIn("字" * 6001, doc)
        self.assertEqual(parts[-1], ["user", "pending"])
        self.assertEqual(len(messages[-1]["text"]), 6001)

    def setUp(self):
        # 原生预览替换正文后滚动和选区都会复位，模拟这一行为验证应用如何恢复。
        class Preview:
            width = height = scroll = 0
            max_scroll = 36
            text_updates = 0
            selection = None
            _text = ""

            @property
            def text(self):
                return self._text

            @text.setter
            def text(self, value):
                self._text = value
                self.scroll = 0
                self.selection = None
                self.text_updates += 1
                self.max_scroll = len(value)

            @property
            def selected(self):
                if not self.selection:
                    return ""
                a, b = self.selection
                return self._text[a:b]

        self.view = Preview()
        app = app_main.AgentClientApp.__new__(app_main.AgentClientApp)
        app.win = types.SimpleNamespace(layout=lambda: None, invalidate=lambda: None)
        app.design_client_size = lambda: [1080, 760]
        app.active_run = None
        app.chat_preview = self.view
        app.chat_image_paths = {}
        app.chat_thumbnails = {}
        app.history_generation = 0
        app.history_before = 0
        app.history_busy = False
        app.closing = False
        app.entry_icons = {}
        app.chat_document = []
        app.activity_links = {}
        app.pending_text = ""
        app.nav_mode = "chat"
        app.messages = [{"role": "user", "text": "First"}]
        app.live_items = []
        app.run_status_text = app.run_status_detail = ""
        app.chat_error_text = ""
        _mount_components(app)
        self.app = app

    def test_history_prepend_preserves_scroll_and_rejects_previous_session(self):
        app = self.app
        app.current_session = {"path": "old-session"}
        app.messages = [{"role": "user", "text": "Last" * 300}]
        app.chat_history._sync_chat_preview(1080, 760, True)
        app.history_before = 8000
        app.history_busy = True
        self.view.scroll = 26
        distance = self.view.max_scroll - self.view.scroll
        result = ["history", 0, 8000, 4000, [{"role": "user", "text": "First" * 200}]]
        app.chat_history._apply_history_page(result)
        self.assertEqual(self.view.max_scroll - self.view.scroll, distance)
        self.assertEqual(len(app.messages), 2)
        app.chat_history._apply_history_page(result)
        self.assertEqual(len(app.messages), 2)
        app.chat_history._reset_history()
        app.history_before = 8000
        app.chat_history._apply_history_page(result)
        self.assertEqual(len(app.messages), 2)

    def test_codegraph_calls_expand_independently_and_show_literal_output(self):
        steps = []
        for i in range(2):
            steps.append(codex_data._tool_step({
                "type": "mcpToolCall", "server": "codegraph", "tool": "codegraph_explore",
                "arguments": {"query": "query_" + str(i), "opaque": "hidden"},
                "result": {"content": [
                    {"type": "text", "text": "```\n**source**\n" + "test\n" * 28 + "END_" + str(i)},
                    {"type": "image", "data": "hidden"}], "metadata": "hidden"}}))
        self.assertNotIn("hidden", str(steps))
        app = self.app
        app.messages = [{"role": "user", "text": "问题",
                         "activity": {"expanded": True, "steps": steps}}]
        app.chat_history._sync_chat_preview(1080, 760, True)
        self.assertIn("CodeGraph explore · 2 次调用", self.view.text)
        group = list(app.activity_links)[-1]
        _click(app, group)
        before = self.view.text
        self.assertNotIn("query_0", before)
        first, second = [u for u in app.activity_links if "/tool/" in u]
        _click(app, first, "tool_expanded")
        self.assertIn("query_0", self.view.text)
        self.assertIn("**source**", self.view.text)
        self.assertNotIn("END_0", self.view.text)
        self.assertNotIn("query_1", self.view.text)
        _click(app, first + "/output", "output_expanded")
        self.assertIn("END_0", self.view.text)
        _click(app, second, "tool_expanded")
        self.assertIn("query_1", self.view.text)
        self.assertIn("END_0", self.view.text)
        _click(app, first, "tool_expanded")
        _click(app, second, "tool_expanded")
        self.assertEqual(before, self.view.text)

    def test_user_thumbnails_are_cached_only_for_visible_document(self):
        source = "data:image/png;base64,AAAA"
        failed = "data:image/png;base64,broken"
        self.app.messages = [{"role": "user", "text": "问题", "images": [source, source]}]
        with patch.object(ui, "picture", create=True, side_effect=[object(), None]) as decode:
            self.app.chat_history._sync_chat_preview(1080, 760, True)
            self.app.messages[0]["images"].append(failed)
            self.app.chat_history._sync_chat_preview(1080, 760, False)
            self.assertEqual(decode.call_count, 2)
            self.assertEqual(decode.call_args_list[0].args, (source, 320))
            self.assertEqual(len(self.view.image_sources), 2)
            self.assertIn("![图片 3](attachment:2)", self.view.text)
            self.app.messages = []
            self.app.chat_history._sync_chat_preview(1080, 760, True)
            self.assertEqual(self.app.chat_thumbnails, {})
            self.assertEqual(self.view.image_sources, {})

    def test_thumbnail_clicks_use_active_image_mapping(self):
        self.app.messages = [{"role": "user", "text": "图片", "images": ["data:image/png;base64,AAAA"],
                              "activity": {"expanded": True, "steps": [
                                  {"kind": "image", "expanded": True, "path": "file:///C:/local.png"}]}}]
        self.app.chat_history._sync_chat_preview(1080, 760, True)
        with patch.object(self.app.chat_history, "_open_picture") as show:
            for alias, source in self.app.chat_image_paths.items():
                self.assertIn("](" + alias + ")](" + alias + ")", self.view.text)
                _click(self.app, alias)
                show.assert_called_with(source)
            self.assertEqual(show.call_count, 2)

    def test_long_command_expands_without_collapsing_its_group(self):
        command = "python -u test.py " + "x" * 180 + "\n    print('```')\n# END"
        step = {"kind": "command", "label": command, "expanded": True}
        self.app.messages = [{"role": "user", "text": "问题", "activity": {
            "expanded": True, "steps": [step, {"kind": "command", "label": "git diff"}]}}]
        self.app.chat_history._sync_chat_preview(1080, 760, True)
        before = self.view.text
        self.assertIn("[›]", before)
        self.assertNotIn("展开", before)
        # 命令行预览保留完整单行文本，由原生单行块按宽度补省略号；折叠时不包含代码块正文。
        self.assertIn("print('\\`\\`\\`') # END", before)
        self.assertNotIn("\n````\n", before)
        link = next(url for url in self.app.activity_links if "/command/" in url)
        _click(self.app, link, "command_expanded")
        self.assertIn("\n````\n" + command + "\n````\n", self.view.text)
        self.assertIn("git diff", self.view.text)
        _click(self.app, link, "command_expanded")
        self.assertEqual(before, self.view.text)

    def test_multiline_command_preview_uses_one_line_and_expands_original(self):
        command = "Get-Location\nGet-ChildItem -Force\nWrite-Output 'done'"
        step = {"kind": "command", "label": command, "expanded": True}
        self.app.messages = [{"role": "user", "text": "问题", "activity": {
            "expanded": True, "steps": [step]}}]
        self.app.chat_history._sync_chat_preview(1080, 760, True)
        before = self.view.text
        self.assertIn("Get-Location Get-ChildItem", before)
        self.assertNotIn("Get-Location\nGet-ChildItem", before)
        link = next(url for url in self.app.activity_links if "/command/" in url)
        _click(self.app, link, "command_expanded")
        fence = chr(96) * 3
        self.assertIn("\n" + fence + "powershell\n" + command + "\n" + fence + "\n",
                      self.view.text)

    def test_links_and_activity_files_use_default_opener(self):
        with tempfile.TemporaryDirectory() as cwd:
            target = os.path.join(cwd, "中文 file.txt")
            with open(target, "w") as handle:
                handle.write("test")
            self.app.current_session = {"cwd": cwd}
            self.app.messages = [{"role": "user", "text": "文件", "activity": {
                "expanded": True, "steps": [{"kind": "files", "expanded": True,
                                              "paths": ["中文 file.txt"]}]}}]
            self.app.messages.append({"role": "assistant", "text":
                ':codex-file-citation{path="中文 file.txt" purpose="output"}'})
            self.app.chat_history._sync_chat_preview(1080, 760, True)
            url = next(u for u in self.app.activity_links if "/file/" in u)
            output = next(u for u in self.app.activity_links if u.startswith("agentclient:output/"))
            self.assertIn("](" + url + ")", self.view.text)
            with patch.object(os.filedialog, "open_with", return_value=True) as opener, \
                    patch.object(self.app, "show_toast") as toast:
                for link in [url, output, target, "中文%20file.txt#L8", "中文 file.txt:12:9",
                             "%E4%B8%AD%E6%96%87%20file.txt", "file:///" + target.replace("\\", "/")]:
                    opener.reset_mock()
                    _click(self.app, link)
                    opener.assert_called_once_with(target)
                for link in ["https://example.org/a%20b", "http://example.org", "mailto:user@example.org"]:
                    _click(self.app, link)
                    opener.assert_called_with(link)
                opener.reset_mock()
                for invalid in ["missing.md", "javascript:alert(1)", "file://server/share",
                                "data:text/html,bad", "中文 file.txt%00.bin", "attachment:777"]:
                    _click(self.app, invalid)
                opener.assert_not_called()
                self.assertTrue(toast.called)

    def test_independent_activity_links_and_scroll(self):
        a = {"duration_ms": 187000, "steps": [
            {"kind": "progress", "text": "检查构建"}, {"kind": "command"},
            {"kind": "command"}, {"kind": "image"}]}
        b = {"steps": [{"kind": "summary", "text": "另一条摘要"}]}
        self.app.messages = [
            {"role": "user", "text": "问题", "activity": a},
            {"role": "assistant", "text": "最终回复"},
            {"role": "user", "text": "问题", "activity": b}]
        self.app.chat_history._sync_chat_preview(1080, 760, True)
        before = self.view.text
        self.assertIn("用时 3 分 7 秒", before)
        self.assertIn("思考过程", before)
        self.assertIn("最终回复", before)
        self.assertNotIn("检查构建", before)
        first, second = list(self.app.activity_links)
        old_scroll = self.view.scroll
        _click(self.app, first)
        self.assertEqual(old_scroll, self.view.scroll)
        self.assertIn("检查构建", self.view.text)
        self.assertIn("运行 2 条命令", self.view.text)
        self.assertIn("查看 1 张图像", self.view.text)
        self.assertNotIn("另一条摘要", self.view.text)
        _click(self.app, second)
        self.assertIn("另一条摘要", self.view.text)
        _click(self.app, first)
        self.assertNotIn("检查构建", self.view.text)
        _click(self.app, second)
        self.assertEqual(before, self.view.text)

    def test_independent_activity_details_and_deferred_images(self):
        steps = [
            {"kind": "command", "label": "Get-Content README.md", "duration_ms": 2000},
            {"kind": "tool", "label": "explore", "server": "CodeGraph"},
            {"kind": "files", "paths": ["a.py", "b.py"]},
            {"kind": "files", "paths": ["a.py"]},
            {"kind": "image", "path": "file:///F:/one.png"},
            {"kind": "progress", "text": "说明"},
            {"kind": "image", "path": "file:///F:/two.png"},
        ]
        app = self.app
        app.messages = [{"role": "user", "text": "问题",
                         "activity": {"expanded": True, "steps": steps}},
                        {"role": "assistant", "text": "结论"}]
        app.chat_history._sync_chat_preview(1080, 760, True)
        before = self.view.text
        self.assertIn("已编辑 2 个文件", before)
        self.assertIn("CodeGraph", before)
        self.assertIn("已查看 2 张图像", before)
        self.assertNotIn("Get-Content", before)
        self.assertNotIn("one.png", before)
        self.assertEqual(app.chat_image_paths, {})
        parent, ops, images = list(app.activity_links)
        _click(app, ops)
        self.assertIn("已在 2s 内运行 Get-Content README.md", self.view.text)
        self.assertEqual(self.view.text.count("a.py"), 1)
        _click(app, images)
        self.assertEqual(len(app.chat_image_paths), 2)
        self.assertIn("one.png", self.view.text)
        self.assertIn("two.png", self.view.text)
        _click(app, ops)
        self.assertIn("two.png", self.view.text)
        self.assertNotIn("Get-Content", self.view.text)
        _click(app, parent)
        self.assertEqual(len(app.chat_image_paths), 2)
        self.assertIn("结论", self.view.text)

    def test_running_status_stays_out_of_chat_until_finished(self):
        app = self.app
        app.closing = False
        app.model_test_run = None
        app.pending_text = "检查进度"
        app.live_has_activity = False
        step = {"kind": "summary", "text": ""}
        run = {"status": "thinking", "status_text": "正在思考…", "finished": False,
               "activity": {"steps": [step]}}
        app.active_run = run
        app.chat_run._on_codex_run_event(run)
        self.assertNotIn("正在思考", self.view.text)
        self.assertNotIn("思考过程", self.view.text)
        self.assertEqual(app.activity_links, {})
        step["text"] = "摘要"
        app.chat_run._on_codex_run_event(run)
        updates = self.view.text_updates
        step["text"] += "追加"
        app.chat_run._on_codex_run_event(run)
        self.assertEqual(self.view.text_updates, updates)
        self.assertNotIn("摘要", self.view.text)
        self.assertEqual(app.activity_links, {})
        run.update(status="replying", status_text="正在生成回复…",
                   live_items=[{"text": "正文"}])
        app.chat_run._on_codex_run_event(run)
        self.assertIn("正文", self.view.text)
        self.assertNotIn("思考过程", self.view.text)
        self.assertNotIn("正在思考", self.view.text)

        # 执行完成后，渲染的聊天记录可以展示思考过程与耗时。
        app.active_run = None
        app.pending_text = ""
        app.live_items = []
        app.messages = [{"role": "user", "text": "检查进度",
                         "activity": {"steps": [dict(step)],
                                      "duration_ms": 4200}}]
        app.chat_history._sync_chat_preview(1080, 760, True)
        self.assertIn("用时 4 秒", self.view.text)
        link, = app.activity_links
        _click(app, link)
        self.assertIn("摘要追加", self.view.text)

    def test_status_tick_does_not_rebuild_chat_document(self):
        app = self.app
        app.status_timer_on = True
        app.status_frame = 0
        app.running_session_id = ""
        app.chat_list = types.SimpleNamespace(notify=lambda: None)
        scheduled = []
        invalidated = []
        app.win = types.SimpleNamespace(
            layout=lambda: None,
            invalidate=lambda: invalidated.append(1),
            after=lambda delay, callback: scheduled.append((delay, callback)))
        synced = []
        original = app.chat_history._sync_chat_preview
        app.chat_history._sync_chat_preview = lambda *args: synced.append(args)
        app.active_run = {"status": "replying", "finished": False,
                          "activity": {"steps": []}, "thread_id": "t1"}
        try:
            app.chat_run._status_tick(None)
        finally:
            app.chat_history._sync_chat_preview = original
        self.assertEqual(synced, [])
        self.assertEqual(app.status_frame, 1)
        self.assertEqual(app.running_session_id, "t1")
        self.assertEqual(len(invalidated), 1)
        self.assertEqual(scheduled[0][0], 120)
        app.active_run = None

    def test_stream_updates_are_coalesced_per_frame(self):
        from src.pages.chat.run_status import STREAM_PREVIEW_MS

        app = self.app
        app.closing = False
        app.model_test_run = None
        app.status_timer_on = True
        app.status_frame = 0
        app.live_has_activity = False
        app.pending_text = "问题"
        scheduled = []
        invalidated = []
        app.win = types.SimpleNamespace(
            layout=lambda: None,
            invalidate=lambda: invalidated.append(1),
            after=lambda delay, callback: scheduled.append((delay, callback)))
        run = {"status": "replying", "status_text": "正在生成回复…",
               "finished": False, "activity": {"steps": []},
               "live_items": [{"text": "第一段"}]}
        app.active_run = run
        app.chat_run._on_codex_run_event(run)
        self.assertEqual(len(scheduled), 1)
        self.assertEqual(scheduled[0][0], STREAM_PREVIEW_MS)
        self.assertEqual(self.view.text_updates, 0)

        run["live_items"] = [{"text": "第一段第二段"}]
        app.chat_run._on_codex_run_event(run)
        self.assertEqual(len(scheduled), 1)
        self.assertEqual(self.view.text_updates, 0)

        supplied = scheduled[0][1]
        supplied(None)
        self.assertEqual(self.view.text_updates, 1)
        self.assertIn("第一段第二段", self.view.text)

        # 仅状态文案变化只重绘窗口，不重排聊天正文。
        updates = self.view.text_updates
        run["status_text"] = "正在执行命令…"
        app.chat_run._on_codex_run_event(run)
        self.assertEqual(self.view.text_updates, updates)
        self.assertEqual(len(scheduled), 1)
        self.assertGreaterEqual(len(invalidated), 1)

    def test_duration_without_steps_and_live_activity(self):
        links = {}
        parts = chat_render._chat_parts(
            [{"role": "user", "text": "U", "activity": {"duration_ms": 2400}}],
            "", [], "", "", None, links)
        self.assertIn(["fold", "用时 2 秒", "", "", False], parts)
        self.assertEqual(links, {})
        run = {"status": "tool", "finished": False,
               "activity": {"steps": [{"kind": "command"}]}}
        parts = chat_render._chat_parts([], "U", [], "执行命令", "隐藏的输出", run, links)
        doc = _block_text(parts)
        self.assertNotIn("正在思考", doc)
        self.assertNotIn("思考过程", doc)
        self.assertNotIn("隐藏的输出", doc)
        self.assertFalse(links)

    def test_run_status_is_fixed_above_composer(self):
        app = self.app
        app.composer_box_x = 324
        app.composer_box_width = 736
        app.status_frame = 2
        app.run_status_text = "正在执行命令…"
        app.run_status_detail = "输出：构建通过"
        app.active_run = {"status": "tool", "finished": False,
                          "activity": {"steps": []},
                          "status_text": "正在执行命令…"}
        app.chat_history._sync_chat_preview(1080, 760, True)
        self.assertNotIn("正在执行命令", self.view.text)
        self.assertNotIn("输出：构建通过", self.view.text)
        self.assertEqual(self.view.height, common._input_top(760) - 80 -
                         common.CHAT_STATUS_HEIGHT)

        class Painter:
            def __init__(self):
                self.calls = []

            def text(self, value, x, y, w, h, size, color, align):
                self.calls.append((value, x, y, w, h, size, color, align))

        p = Painter()
        app.chat_composer.paint_run_status(p, 1080, 760)
        self.assertEqual(len(p.calls), 2)
        self.assertEqual(p.calls[0][0], "◑  正在执行命令…")
        self.assertEqual(p.calls[0][6], common.PRIMARY)
        self.assertEqual(p.calls[1][0], "输出：构建通过")
        self.assertEqual(p.calls[1][6], common.CHAT_HINT)
        input_top = common._input_top(760)
        for call in p.calls:
            self.assertLessEqual(call[2] + call[4], input_top)
            self.assertGreaterEqual(call[1], app.composer_box_x)
        self.view.scroll = 0
        scrolled = Painter()
        app.chat_composer.paint_run_status(scrolled, 1080, 760)
        self.assertEqual(scrolled.calls, p.calls)
        app.active_run = None
        stopped = Painter()
        app.chat_composer.paint_run_status(stopped, 1080, 760)
        self.assertEqual(stopped.calls, [])

        # 正文流式回复时聊天区已有内容，顶部不再重复显示“正在生成回复”。
        app.run_status_text = "正在生成回复…"
        app.run_status_detail = ""
        app.active_run = {"status": "replying", "finished": False,
                          "activity": {"steps": []},
                          "status_text": "正在生成回复…"}
        replying = Painter()
        app.chat_composer.paint_run_status(replying, 1080, 760)
        self.assertEqual(replying.calls, [])
        # 停止操作仍然给出反馈。
        app.run_status_text = "正在停止…"
        stopping = Painter()
        app.chat_composer.paint_run_status(stopping, 1080, 760)
        self.assertEqual(len(stopping.calls), 1)
        self.assertIn("正在停止…", stopping.calls[0][0])

    def test_error_bubble_stays_above_composer_and_hides_while_running(self):
        app = self.app
        app.composer_box_x = 324
        app.composer_box_width = 736
        app.chat_error_text = "执行失败：连接被重置"

        class BubblePainter:
            def __init__(self):
                self.rects = []
                self.strokes = []
                self.texts = []

            def fill_round_rect(self, x, y, w, h, radius, color):
                self.rects.append((x, y, w, h, radius, color))

            def stroke_round_rect(self, x, y, w, h, radius, width, color):
                self.strokes.append((x, y, w, h, radius, width, color))

            def text(self, value, x, y, w, h, size, color, align):
                self.texts.append((value, x, y, w, h, size, color, align))

        p = BubblePainter()
        app.chat_composer.paint_error_bubble(p, 1080, 760)
        self.assertEqual(len(p.rects), 1)
        self.assertEqual(p.rects[0][5], "#FDECEC")
        self.assertEqual(p.strokes[0][6], "#F0B8B8")
        self.assertEqual(len(p.texts), 1)
        self.assertIn("执行失败：连接被重置", p.texts[0][0])
        self.assertEqual(p.texts[0][6], "#C0392B")
        top = common._input_top(760) - common.CHAT_STATUS_HEIGHT
        self.assertEqual(p.rects[0][1], top)
        self.assertEqual(p.rects[0][0], app.composer_box_x + 8)
        self.assertLessEqual(p.rects[0][1] + p.rects[0][3], common._input_top(760))
        self.assertLessEqual(p.texts[0][2] + p.texts[0][4], common._input_top(760))

        # 运行期间只显示上方的动画状态，不显示错误气泡。
        app.active_run = {"status": "retrying", "finished": False,
                          "activity": {"steps": []}}
        running = BubblePainter()
        app.chat_composer.paint_error_bubble(running, 1080, 760)
        self.assertEqual(running.rects, [])
        self.assertEqual(running.texts, [])

        # 切换会话或新建会话会清空错误气泡。
        app.active_run = None
        app.win = types.SimpleNamespace(layout=lambda: None,
                                        invalidate=lambda: None,
                                        after=lambda *args: None)
        app.composer_input = types.SimpleNamespace(text="")
        app.chat_list = types.SimpleNamespace(selected=-1, notify=lambda: None)
        app.chat_preview.text = "x"
        app.sessions = [{"id": "s1", "title": "", "preview": "", "path": ""}]
        app.filtered = [0]
        app.unread_sessions = {}
        app.query = ""
        app.current = 0
        app.chat_sessions._new_codex_session()
        self.assertEqual(app.chat_error_text, "")
        app.chat_error_text = "执行失败：旧错误"
        app.chat_sessions.on_list_select(0)
        self.assertEqual(app.chat_error_text, "")

    def test_error_bubble_set_on_failure_and_cleared_on_success(self):
        app = self.app
        app.model_store = {}
        app.new_session = True
        app.current_session = None
        app.reasoning_index = 0
        app.access_index = 0
        app.reasoning_values = ["medium"]
        app.access_policies = ["never"]
        app.access_reviewers = ["user"]
        app.access_permissions = [":workspace"]
        app.hover = ""
        app.status_frame = 0
        app.composer_input = types.SimpleNamespace(text="")
        app.chat_list = types.SimpleNamespace(notify=lambda: None)
        app.show_toast = lambda message: None
        app.design_client_size = lambda: [1080, 760]
        app.chat_history._sync_chat_preview = lambda *args: None
        app.chat_run._start_status_timer = lambda: None
        app.project_state._current_project_cwd = lambda: "C:/项目"

        def failing_start(*args):
            raise RuntimeError("连接失败")

        app.codex = types.SimpleNamespace(
            start_run=failing_start, cleanup_run=lambda run: None)
        app.chat_composer.on_composer_submit("你好")
        self.assertEqual(app.chat_error_text, "启动失败：连接失败")

        app.codex = types.SimpleNamespace(
            start_run=lambda *args: {"finished": True, "error_text": "无法启动"},
            cleanup_run=lambda run: None)
        app.chat_composer.on_composer_submit("你好")
        self.assertEqual(app.chat_error_text, "启动失败：无法启动")

        run = {"finished": False, "status_text": "正在思考…",
               "status_detail": "", "activity": {"steps": []}}
        app.codex = types.SimpleNamespace(
            start_run=lambda *args: run, cleanup_run=lambda item: None)
        app.chat_composer.on_composer_submit("你好")
        self.assertEqual(app.chat_error_text, "")
        self.assertIs(app.active_run, run)
        app.active_run = None

    def test_chatgpt_permission_modes_and_composer_options(self):
        self.assertEqual(app_base.ACCESS_LABELS,
                         ["请求批准", "帮我批准", "完全访问权限"])
        self.assertEqual(app_base.ACCESS_DESCRIPTIONS, [
            "编辑外部文件和使用互联网时始终询问",
            "仅对检测到的风险操作请求批准",
            "可不受限制地访问互联网和你电脑上的任何文件",
        ])
        self.assertEqual(app_base.ACCESS_POLICIES,
                         ["on-request", "on-request", "never"])
        self.assertEqual(app_base.ACCESS_REVIEWERS,
                         ["user", "auto_review", "user"])
        self.assertEqual(app_base.ACCESS_PERMISSIONS,
                         [":workspace", ":workspace", ":danger-full-access"])
        self.assertEqual(app_base.ACCESS_DEFAULT_INDEX, 1)

        app = app_main.AgentClientApp.__new__(app_main.AgentClientApp)
        _mount_components(app)
        app.access_labels = list(app_base.ACCESS_LABELS)
        app.access_descriptions = list(app_base.ACCESS_DESCRIPTIONS)
        app.access_policies = list(app_base.ACCESS_POLICIES)
        app.access_reviewers = list(app_base.ACCESS_REVIEWERS)
        app.access_permissions = list(app_base.ACCESS_PERMISSIONS)
        app.access_index = app_base.ACCESS_DEFAULT_INDEX
        app.access_open = False
        app.access_hover = -1
        app.access_popup_view = types.SimpleNamespace(visible=True)
        app.composer_box_x = 328
        app.win = types.SimpleNamespace(invalidate=lambda: None)
        app.design_client_size = lambda: [1080, 760]
        app.design_pos = lambda ev: [ev[0], ev[1]]
        app.show_toast = lambda message: None
        app.model_store = {}
        app.model_state = types.SimpleNamespace(
            _model_label=lambda: "Model One")
        app.reasoning_labels = ["默认"]
        app.reasoning_descriptions = []
        app.new_session = True
        app.current_session = None
        app.active_run = None
        app.reasoning_index = 0
        app.reasoning_values = ["medium"]
        app.context_index = 0
        app.context_values = [200000]
        app.hover = ""
        app.status_frame = 0
        app.composer_input = types.SimpleNamespace(text="")
        app.chat_list = types.SimpleNamespace(notify=lambda: None)
        app.chat_history._sync_chat_preview = lambda *args: None
        app.chat_run._start_status_timer = lambda: None
        app.project_state._current_project_cwd = lambda: "C:/项目"

        g = app.chat_access._access_popup_geometry(1080, 760)
        self.assertEqual(g["w"], 340)
        self.assertEqual(g["h"], 40 + g["row_h"] * 3)
        app.access_open = True
        app.chat_access.on_access_popup_click(
            [g["x"] + 40, g["rows_y"] + g["row_h"] * 2 + 12])
        self.assertEqual(app.access_index, 2)
        self.assertFalse(app.access_open)

        captured = []

        def fake_start_run(cwd, msg, session_id, choice, kind,
                           session_provider, options):
            captured.append(options)
            return {
                "finished": False, "status_text": "", "status_detail": "",
                "thread_id": "", "activity": {"steps": []},
            }

        app.codex = types.SimpleNamespace(
            start_run=fake_start_run, cleanup_run=lambda run: None)
        app.access_index = 0
        app.chat_composer.on_composer_submit("你好")
        app.active_run = None
        app.access_index = 1
        app.chat_composer.on_composer_submit("你好")
        app.active_run = None
        app.access_index = 2
        app.chat_composer.on_composer_submit("你好")
        app.active_run = None
        self.assertEqual(captured[0].get("approval"), "on-request")
        self.assertEqual(captured[0].get("reviewer"), "user")
        self.assertEqual(captured[0].get("permissions"), ":workspace")
        self.assertEqual(captured[0].get("context"), 200000)
        self.assertEqual(captured[1].get("approval"), "on-request")
        self.assertEqual(captured[1].get("reviewer"), "auto_review")
        self.assertEqual(captured[1].get("permissions"), ":workspace")
        self.assertEqual(captured[2].get("approval"), "never")
        self.assertEqual(captured[2].get("reviewer"), "user")
        self.assertEqual(captured[2].get("permissions"), ":danger-full-access")

        updates = []
        app.new_session = False
        app.current_session = {"id": "tid-1"}
        app.active_run = None
        app.codex = types.SimpleNamespace(
            update_thread_permissions=lambda tid, opts: updates.append(
                [tid, opts]))
        app.access_open = True
        app.access_index = 1
        app.chat_access.on_access_popup_click(
            [g["x"] + 40, g["rows_y"] + g["row_h"] * 2 + 12])
        self.assertEqual(app.access_index, 2)
        self.assertFalse(app.access_open)
        self.assertEqual(updates, [["tid-1", {
            "approval": "never",
            "reviewer": "user",
            "permissions": ":danger-full-access",
        }]])

    def test_finish_active_run_error_bubble(self):
        app = self.app
        app.model_store = {}
        app.model_test_run = None
        app.status_timer_on = False
        app.pending_text = ""
        app.new_session = True
        app.current_session = None
        app.unread_sessions = {}
        app.running_session_id = ""
        app.chat_list = types.SimpleNamespace(notify=lambda: None)
        app.chat_sessions._refresh_sessions = lambda *args: None
        app.chat_sessions._refresh_filtered = lambda: None
        toasts = []
        app.show_toast = lambda message: toasts.append(message)
        run = {"finished": True, "cancelled": False, "error_text": "连接被重置",
               "activity": {"steps": []}, "cwd": "", "messages": [],
               "exit_code": -2, "thread_id": ""}
        app.active_run = run
        app.chat_run._finish_active_run(run)
        self.assertEqual(app.chat_error_text, "执行失败：连接被重置")
        self.assertIsNone(app.active_run)

        app.chat_error_text = "执行失败：旧错误"
        toasts = []
        ok_run = {"finished": True, "cancelled": False, "error_text": "",
                  "activity": {"steps": []}, "cwd": "", "messages": [],
                  "exit_code": 0, "thread_id": ""}
        app.active_run = ok_run
        app.chat_run._finish_active_run(ok_run)
        self.assertEqual(app.chat_error_text, "")
        self.assertNotIn("Codex 已完成", toasts)

    def test_first_layout_and_resize(self):
        self.app.chat_history._sync_chat_preview(1080, 760, False)
        self.assertEqual((self.view.width, self.view.height), (759, 454))
        self.assertEqual(self.view.scroll, self.view.max_scroll)
        self.app.chat_history._sync_chat_preview(980, 700, False)
        self.assertEqual((self.view.width, self.view.height), (659, 394))
        self.assertEqual(self.view.text_updates, 1)
        self.assertIs(self.app.chat_preview, self.view)

    def test_chat_content_width(self):
        for width in (720, 980, 1037, 1038, 1080, 1440, 1920):
            with self.subTest(width=width):
                self.app.chat_history._sync_chat_preview(width, 760, False)
                self.assertEqual(self.view.width, width - 321)
                self.assertGreaterEqual(self.view.pad_x, 18)
                content = self.view.width - 2 * self.view.pad_x
                limit = min(self.view.width - 36, 736)
                self.assertIn(content, (limit - 1, limit))
        self.assertEqual(self.view.text_updates, 1)

    def test_stream_follow_and_scrollback(self):
        self.app.chat_history._sync_chat_preview(1080, 760, True)
        self.app.live_items = [{"text": "part"}]
        self.app.chat_history._sync_chat_preview(1080, 760, False)
        self.assertEqual(self.view.scroll, self.view.max_scroll)
        self.view.scroll = 5
        self.view.selection = [0, 5]
        self.app.live_items[0]["text"] += " two"
        self.app.chat_history._sync_chat_preview(1080, 760, False)
        self.assertEqual(self.view.scroll, 5)
        self.assertEqual(self.view.selected, "First")
        self.assertIn("part two", self.view.text)

    def test_same_length_update_and_selection(self):
        self.app.chat_history._sync_chat_preview(1080, 760, True)
        self.view.selection = [0, 5]
        self.app.messages[0]["text"] = "Other"
        self.app.chat_history._sync_chat_preview(1080, 760, False)
        self.assertIsNone(self.view.selection)
        self.assertIn("Other", self.view.text)

    def test_reset_on_session_switch(self):
        self.app.chat_history._sync_chat_preview(1080, 760, True)
        self.view.scroll = 1
        self.view.selection = [0, 5]
        self.app.chat_history._sync_chat_preview(1080, 760, True)
        self.assertEqual(self.view.scroll, self.view.max_scroll)
        self.assertIsNone(self.view.selection)

    def test_session_switch_reuses_page_and_restores_scroll(self):
        app = self.app
        root = tempfile.mkdtemp(prefix="ac_switch_")
        try:
            first = os.path.join(root, "first.jsonl")
            second = os.path.join(root, "second.jsonl")
            write_text(first, json.dumps(message_row("user", "甲" * 400),
                                         ensure_ascii=False) + "\n")
            write_text(second, json.dumps(message_row("user", "乙" * 500),
                                          ensure_ascii=False) + "\n")
            app.win = types.SimpleNamespace(layout=lambda: None, invalidate=lambda: None)
            app.composer_input = types.SimpleNamespace(text="")
            app.composer_text = ""
            app.composer_active = False
            app.chat_list = types.SimpleNamespace(selected=-1, notify=lambda: None)
            app.filtered = [0, 1]
            app.unread_sessions = {}
            app.sessions = [
                {"id": "first", "path": first, "title": "一", "preview": ""},
                {"id": "second", "path": second, "title": "二", "preview": ""},
            ]
            app.current = 0
            app.current_session = app.sessions[0]
            app.chat_sessions._load_current_messages()
            app.chat_history._sync_chat_preview(1080, 760, True)
            self.assertGreater(self.view.max_scroll, 40)
            self.view.scroll = 12
            with patch.object(codex_data, "load_session_page",
                              wraps=codex_data.load_session_page) as loader:
                app.chat_sessions.on_list_select(1)
                self.assertEqual(loader.call_count, 1)
                self.assertEqual(self.view.scroll, self.view.max_scroll)
                self.view.scroll = 25
                app.chat_sessions.on_list_select(0)
                self.assertEqual(loader.call_count, 1)
                self.assertEqual(self.view.scroll, 12)
                app.messages[0]["expanded_marker"] = True
                app.chat_sessions.on_list_select(1)
                self.assertEqual(loader.call_count, 1)
                self.assertEqual(self.view.scroll, 25)
                app.chat_sessions.on_list_select(0)
                self.assertEqual(loader.call_count, 1)
                self.assertEqual(self.view.scroll, 12)
                self.assertTrue(app.messages[0].get("expanded_marker", False))
                # 文件追加后大小变化，缓存必须失效并读取新内容。
                with open(first, "a", encoding="utf-8") as handle:
                    handle.write(json.dumps(message_row("assistant", "新回复")) + "\n")
                app.chat_sessions.on_list_select(1)
                app.chat_sessions.on_list_select(0)
                self.assertEqual(loader.call_count, 2)
                self.assertEqual(app.messages[-1]["text"], "新回复")
                self.assertEqual(self.view.scroll, 12)
        finally:
            shutil.rmtree(root, ignore_errors=True)

    def test_hidden_and_return(self):
        self.app.nav_mode = "files"
        self.app.chat_history._sync_chat_preview(1080, 760, False)
        self.assertFalse(self.view.visible)
        self.assertEqual(self.view.text_updates, 0)
        self.app.nav_mode = "chat"
        self.app.chat_history._sync_chat_preview(1080, 760, False)
        self.assertTrue(self.view.visible)
        self.assertIn("First", self.view.text)

if __name__ == "__main__":
    unittest.main(verbosity=2)
