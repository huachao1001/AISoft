"""AgentClient 核心逻辑单元测试（标准 Python + AiPy 运行时桩）。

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
import time
import types
import unittest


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

    if "ui" not in sys.modules:
        ui_mod = types.ModuleType("ui")
        ui_mod.window = lambda *a, **k: None
        ui_mod.icon = lambda *a, **k: None
        ui_mod.load = lambda *a, **k: None
        sys.modules["ui"] = ui_mod


_install_runtime_stubs()

import src.codex_data as codex_data  # noqa: E402
import src.model_store as model_store  # noqa: E402
import src.main as app_main  # noqa: E402
import src.markdown_view as markdown_view  # noqa: E402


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
        for key in ("AGENTCLIENT_CODEX_HOME", "AGENTCLIENT_TEMP_DIR",
                    "AGENTCLIENT_DATA_DIR", "AGENTCLIENT_OPENCODE_CONFIG",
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
        os.environ["AGENTCLIENT_CODEX_HOME"] = "  C:/tmp/codex-home  "
        os.environ["AGENTCLIENT_TEMP_DIR"] = "C:/tmp/ac-temp"
        os.environ["AGENTCLIENT_DATA_DIR"] = "C:/tmp/ac-data"
        os.environ["AGENTCLIENT_OPENCODE_CONFIG"] = "C:/tmp/oc.json"
        self.assertEqual(codex_data.default_codex_home(),
                         os.path.abspath("C:/tmp/codex-home"))
        self.assertEqual(codex_data.default_temp_dir(),
                         os.path.abspath("C:/tmp/ac-temp"))
        self.assertEqual(model_store.data_dir(),
                         os.path.abspath("C:/tmp/ac-data"))
        self.assertEqual(model_store.opencode_candidates()[0],
                         os.path.abspath("C:/tmp/oc.json"))
        self.assertTrue(model_store.models_path().endswith("models.json"))

    def test_windows_fallbacks(self):
        os.environ["LOCALAPPDATA"] = "C:/Users/x/AppData/Local"
        os.environ["APPDATA"] = "C:/Users/x/AppData/Roaming"
        self.assertEqual(codex_data.default_temp_dir(),
                         os.path.join("C:/Users/x/AppData/Local", "Temp",
                                      "AgentClient"))
        self.assertEqual(model_store.data_dir(),
                         os.path.join("C:/Users/x/AppData/Roaming", "AgentClient"))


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
        self.assertLessEqual(len(loaded), 80)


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
thread_req = read_msg()
if thread_req is None:
    sys.exit(0)
thread_method = thread_req.get("method", "")
thread_params = thread_req.get("params", {})
if not isinstance(thread_params, dict):
    thread_params = {}
thread_id = str(thread_params.get("threadId", "") or "fake-new-thread")
if mode == "fail":
    thread_id = "thread-fail"
if mode == "resume_error":
    emit({"jsonrpc": "2.0", "method": "thread/started",
          "params": {"thread": {"id": thread_id}}})
    emit({"jsonrpc": "2.0", "id": thread_req.get("id", 2),
          "error": {"code": -32600, "message": "Cannot change this thread's "
                   "model provider from `custom` to `ls-token` on resume. "
                   "(code -32600)"}})
    time.sleep(0.3)
    sys.exit(0)
emit({"jsonrpc": "2.0", "method": "thread/started",
      "params": {"thread": {"id": thread_id}}})
emit({"jsonrpc": "2.0", "id": thread_req.get("id", 2),
      "result": {"thread": {"id": thread_id}}})
turn_req = read_msg()
if turn_req is None:
    sys.exit(0)
turn_params = turn_req.get("params", {})
if not isinstance(turn_params, dict):
    turn_params = {}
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
    "args": args,
    "overrides": overrides,
    "thread_method": thread_method,
    "thread_params": thread_params,
    "turn_params": turn_params,
    "prompt": prompt.strip(),
}
log_entry(entry)
if mode == "fail":
    emit({"jsonrpc": "2.0", "method": "warning",
          "params": {"message": "bad key sk-client-secret-123"}})
    emit({"jsonrpc": "2.0", "id": turn_req.get("id", 3),
          "error": {"code": -32000,
                    "message": "401 unauthorized sk-client-secret-123"}})
    time.sleep(0.3)
    sys.exit(2)
emit({"jsonrpc": "2.0", "method": "turn/started",
      "params": {"turn": {"id": "turn-1", "status": "inProgress", "items": []}}})
emit({"jsonrpc": "2.0", "id": turn_req.get("id", 3),
      "result": {"turn": {"id": "turn-1", "status": "inProgress", "items": []}}})
if run_mode == "slow":
    stopped = []
    def watch():
        while True:
            msg = read_msg()
            if msg is None:
                return
            if msg.get("method") == "turn/interrupt":
                stopped.append(True)
                emit({"jsonrpc": "2.0", "method": "turn/completed",
                      "params": {"turn": {"id": "turn-1",
                                          "status": "interrupted",
                                          "items": []}}})
                return
    thread = threading.Thread(target=watch)
    thread.daemon = True
    thread.start()
    deadline = time.time() + 30
    while len(stopped) == 0 and time.time() < deadline:
        time.sleep(0.05)
    sys.exit(0)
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
      "params": {"turn": {"id": "turn-1", "status": "completed", "items": []}}})
while True:
    msg = read_msg()
    if msg is None:
        break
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

    def _wait_log_entries(self, count=1, timeout=10.0):
        deadline = time.time() + timeout
        while time.time() < deadline:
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
        self.assertEqual(codex_data._config_overrides("", provider,
                                                      {"id": ""}), [])
        self.assertEqual(codex_data._cmd_quote("a b"), '"a b"')
        self.assertEqual(codex_data._cmd_quote('sk-"q"\\k'),
                         '"sk-\\"q\\"\\k"')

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
        self.assertEqual(params.get("sandbox"), "workspace-write")
        self.assertNotIn("threadId", params)
        self.assertNotIn("ephemeral", params)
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
        entries = self._wait_log_entries(1)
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
        deadline = time.time() + 8
        while time.time() < deadline and self._pid_alive(child_pid):
            time.sleep(0.1)
        self.assertFalse(self._pid_alive(child_pid))

    def test_stop_run_force(self):
        run = self.client.start_run(self.cwd, "FAKE_SLOW_STOP", "", None,
                                    "run", "")
        entries = self._wait_log_entries(1)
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

class ModelStoreTests(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="ac_model_")
        self._saved = {k: os.environ.get(k) for k in (
            "AGENTCLIENT_DATA_DIR", "AGENTCLIENT_OPENCODE_CONFIG")}
        os.environ["AGENTCLIENT_DATA_DIR"] = os.path.join(self.root, "data")
        self.opencode_path = os.path.join(self.root, "opencode.json")
        os.environ["AGENTCLIENT_OPENCODE_CONFIG"] = self.opencode_path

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
        self.assertEqual(provider["models"][1]["context"],
                         model_store.DEFAULT_CONTEXT)
        list_provider = model_store.normalize_provider({
            "wire_api": "chat",
            "models": [{"id": "x", "name": "X"}, {"name": "no id"}],
        }, "p2")
        self.assertEqual(list_provider["wire_api"], "chat")
        self.assertEqual([m["id"] for m in list_provider["models"]], ["x"])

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
                         "DeepSeek / DeepSeek Flash")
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
                         "Local API / Local One")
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


class MainLogicTests(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="ac_theme_")
        self._saved_data = os.environ.get("AGENTCLIENT_DATA_DIR")
        os.environ["AGENTCLIENT_DATA_DIR"] = self.root

    def tearDown(self):
        if self._saved_data is None:
            os.environ.pop("AGENTCLIENT_DATA_DIR", None)
        else:
            os.environ["AGENTCLIENT_DATA_DIR"] = self._saved_data
        shutil.rmtree(self.root, ignore_errors=True)

    def test_acrylic_color_contract(self):
        self.assertEqual(app_main.CHROME_BG, "#8CFBF8F8")
        self.assertEqual(int(app_main.CHROME_BG[1:3], 16), 0x8C)
        self.assertEqual(app_main.CHROME_BG[3:].upper(), "FBF8F8")

    def test_default_theme(self):
        theme = app_main._load_theme_config()
        self.assertEqual(theme["name"], "VS Code Light+")
        self.assertEqual(theme["colors"]["keyword"], "#0000FF")
        self.assertEqual(theme["colors"]["editor_background"], "#FFFFFF")
        self.assertIn("vscode-dark", app_main.BUILTIN_THEMES)
        self.assertIn("monokai", app_main.BUILTIN_THEMES)
        self.assertIn("solarized-light", app_main.BUILTIN_THEMES)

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
        theme = app_main._load_theme_config()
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
        theme = app_main._load_theme_config()
        self.assertEqual(theme["name"], "VS Code Dark+")
        self.assertEqual(theme["colors"]["keyword"], "#FFAA00")
        self.assertEqual(theme["colors"]["plain"], "#D4D4D4")
        self.assertEqual(theme["colors"]["editor_background"], "#1E1E1E")

    def test_legacy_highlight_json(self):
        write_text(os.path.join(self.root, "highlight.json"), json.dumps({
            "highlight_colors": {"keyword": "#123456"},
            "languages": {"demo": {"keywords": ["xx"]}},
        }))
        theme = app_main._load_theme_config()
        self.assertEqual(theme["colors"]["keyword"], "#123456")
        self.assertEqual(theme["languages"]["demo"]["keywords"], ["xx"])
        self.assertEqual(theme["colors"]["plain"], "#1F2328")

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
            self.assertEqual(app_main._editor_language(name), expected[0], name)
            self.assertEqual(app_main._is_text_name(name), expected[1], name)

    def test_file_preview_state_and_hex(self):
        geo = app_main._file_preview_geometry(1080, 760)
        self.assertEqual(geo["x"], 317)
        self.assertEqual(geo["w"], 1080 - 4 - 317)
        self.assertEqual(geo["body_y"], 80)
        state = app_main._file_preview_state({"name": "a.py"}, "auto", geo)
        self.assertEqual(state["view"], "text")
        self.assertTrue(state["supported"])
        self.assertEqual(state["notice_h"], 0)
        self.assertEqual(state["view_top"], 80)
        prompt = app_main._file_preview_state({"name": "a.bin"}, "auto", geo)
        self.assertEqual(prompt["view"], "prompt")
        self.assertFalse(prompt["supported"])
        self.assertEqual(prompt["notice_h"], 40)
        self.assertEqual(prompt["view_top"], 120)
        self.assertEqual(app_main._file_preview_state(
            {"name": "a.bin"}, "text", geo)["view"], "text")
        self.assertEqual(app_main._file_preview_state(
            {"name": "a.bin"}, "hex", geo)["view"], "hex")
        raw = bytes([0, 1, 31, 32, 65, 126, 127, 255]) + b"ABCDEFGH"
        dump = app_main._hex_dump_model(raw)
        lines = dump["text"].splitlines()
        self.assertEqual(len(lines), 1)
        self.assertTrue(lines[0].startswith(
            "00000000  00 01 1F 20 41 7E 7F FF"))
        self.assertIn("|... A~..ABCDEFGH|", lines[0])
        dump2 = app_main._hex_dump_model(b"A" * 16 + b"B" * 16)
        lines2 = dump2["text"].splitlines()
        self.assertEqual(len(lines2), 2)
        self.assertTrue(lines2[0].startswith("00000000  41 41 41"))
        self.assertTrue(lines2[1].startswith("00000010  42 42 42"))

    def test_sanitize_editor_text_for_clipboard_safe_binary(self):
        raw = "A\x00B\x01C\n\tD\x7fE\x85F"
        cleaned = app_main._sanitize_editor_text(raw)
        self.assertEqual(cleaned, "A\ufffdB\ufffdC\n\tD\ufffdE\ufffdF")
        self.assertEqual(app_main._sanitize_editor_text(None), "")

    def test_wrap_text_and_geometry_helpers(self):
        lines = app_main._wrap_text("hello world", 1000, 14)
        self.assertEqual(lines, ["hello world"])
        long_text = "中文测试" * 50
        wrapped = app_main._wrap_text(long_text, 120, 14)
        self.assertGreater(len(wrapped), 1)
        self.assertEqual("".join(wrapped), long_text)
        self.assertEqual(app_main._input_top(760), 596)
        self.assertEqual(app_main._send_x(1080), 324 + (1080 - 336) - 60)
        self.assertEqual(app_main._nav_hit(30, 112), "nav_file")
        self.assertEqual(app_main._nav_hit(30, 160), "nav_chat")
        self.assertEqual(app_main._nav_hit(30, 207), "nav_model")

    def _new_chat_model(self):
        return {
            "bubbles": [],
            "tails": [],
            "avatars": [],
            "blocks": [],
            "lines": [],
            "text": "",
            "natural_h": 0,
            "empty": False,
            "status": None,
        }

    def test_markdown_chat_rendering(self):
        markdown = (
            "## 标题\n"
            "\n"
            "这是 **加粗**、*斜体*、~~删除~~、`inline` 与 "
            "[链接](https://example.com)。\n"
            "裸链接 https://openai.com.\n"
            "\n"
            "- 项一\n"
            "- 项二 **重点**\n"
            "  - 子项\n"
            "\n"
            "1. 第一\n"
            "2. 第二\n"
            "\n"
            "- [ ] 待办\n"
            "- [x] 完成\n"
            "\n"
            "```python\n"
            "def hello():\n"
            "    print(\"hi\")\n"
            "```\n"
            "\n"
            "> 引用第一行\n"
            "> 引用 **第二行**\n"
            "\n"
            "| 列A | 列B |\n"
            "| --- | --- |\n"
            "| 值1 | *值2* |\n"
            "\n"
            "---\n"
            "结尾"
        )
        model = self._new_chat_model()
        app_main._build_real_chat(
            model, 1076, 1000,
            [{"role": "user", "text": "**用户原文**"},
             {"role": "assistant", "text": markdown}],
            "待发送气泡", [{"text": "流式 **回复**"}], "正在生成回复…")
        rendered = "\n".join([line["text"] for line in model["lines"]])
        # 用户历史与待发送消息保留原文并走气泡；AI 消息无气泡/头像
        self.assertEqual(len(model["bubbles"]), 2)
        self.assertTrue(all(a["name"] == "bg_avatar_me.png"
                            for a in model["avatars"]))
        self.assertIn("**用户原文**", rendered)
        self.assertIn("待发送气泡", rendered)
        for token in ("标题", "这是 加粗、斜体、删除、inline 与 链接",
                      "(https://example.com)", "https://openai.com",
                      "• 项一", "项二 重点", "子项", "1. 第一", "2. 第二",
                      "[ ] 待办", "[x] 完成", "def hello():",
                      "print(\"hi\")", "引用第一行", "引用 第二行",
                      "列A", "列B", "值1", "值2", "结尾", "流式 回复"):
            self.assertIn(token, rendered)
        ai_text = rendered.replace("**用户原文**", "")
        for marker in ("##", "**", "`", "---", "> ", "| ---"):
            self.assertNotIn(marker, ai_text)
        # 标题字号更大且为粗体
        headings = [line for line in model["lines"] if line["text"] == "标题"]
        self.assertEqual(len(headings), 1)
        self.assertEqual(headings[0]["size"], markdown_view.HEADING_SIZES[1])
        self.assertTrue(headings[0].get("bold", False))
        # 行内粗体与行内代码用 segments 区分
        styled = [line for line in model["lines"]
                  if line["segments"] is not None]
        bold_segs = [seg for line in styled for seg in line["segments"]
                     if len(seg) > 3 and seg[3]]
        self.assertTrue(any(seg[1] == "加粗" for seg in bold_segs))
        code_segs = [seg for line in styled for seg in line["segments"]
                     if seg[2] == markdown_view.MD_INLINE_CODE]
        self.assertTrue(any(seg[1] == "inline" for seg in code_segs))
        # 代码块底色、引用竖线与分隔线
        fills = [block["fill"] for block in model["blocks"]]
        self.assertIn(markdown_view.MD_CODE_BG, fills)
        self.assertIn(markdown_view.MD_QUOTE_BAR, fills)
        self.assertIn(markdown_view.MD_RULE, fills)
        code_blocks = [block for block in model["blocks"]
                       if block["fill"] == markdown_view.MD_CODE_BG]
        self.assertGreater(code_blocks[0]["h"], 40)
        # 状态行与 Markdown 左对齐
        self.assertEqual(model["status"]["x"], 331)
        self.assertGreater(model["natural_h"], 300)

    def test_markdown_only_assistant_has_no_bubbles(self):
        model = self._new_chat_model()
        app_main._build_real_chat(
            model, 1076, 1000,
            [{"role": "assistant", "text": "# 只有 AI\n\n正文"}],
            "", [], "")
        self.assertEqual(model["bubbles"], [])
        self.assertEqual(model["tails"], [])
        self.assertEqual(model["avatars"], [])
        self.assertTrue(any(line["text"] == "只有 AI"
                            for line in model["lines"]))
        self.assertTrue(any(line["text"] == "正文"
                            for line in model["lines"]))

    def test_markdown_wrapping_and_metrics(self):
        for sample in ("hello world", "中文测试", "a_b*c`d` https://openai.com"):
            for ch in sample:
                self.assertEqual(app_main._char_width(ch, 14),
                                 markdown_view.char_width(ch, 14))
            self.assertAlmostEqual(app_main._text_width(sample, 14),
                                   markdown_view.text_width(sample, 14),
                                   places=6)
        model = {"lines": [], "blocks": []}
        long_line = "很长的段落内容" * 80
        end = markdown_view.add_markdown(model, long_line, 331, 18, 200)
        self.assertGreater(end, 18)
        self.assertGreater(len(model["lines"]), 4)
        for line in model["lines"]:
            self.assertLessEqual(
                markdown_view.text_width(line["text"], line["size"]), 201)
        joined = "".join([line["text"] for line in model["lines"]])
        self.assertEqual(joined, long_line)

    def test_markdown_streaming_partial(self):
        model = {"lines": [], "blocks": []}
        end1 = markdown_view.add_markdown(model, "**正在生成", 331, 18, 500)
        self.assertGreater(end1, 18)
        end2 = markdown_view.add_markdown(
            model, "```python\nprint(1)", 331, end1, 500)
        self.assertGreater(end2, end1)
        self.assertTrue(any(block["fill"] == markdown_view.MD_CODE_BG
                            for block in model["blocks"]))

    def test_chat_model_cache_invalidation(self):
        class Dummy:
            pass
        dummy = Dummy()
        dummy.messages = [{"role": "assistant", "text": "**缓存**"}]
        dummy.pending_text = ""
        dummy.live_items = []
        dummy.run_status_text = ""
        dummy._chat_cache = None
        first = app_main.AgentClientApp.build_chat_model(dummy, 1080, 760)
        second = app_main.AgentClientApp.build_chat_model(dummy, 1080, 760)
        self.assertIs(first, second)
        dummy.live_items = [{"id": "a", "text": "新内容", "done": False}]
        third = app_main.AgentClientApp.build_chat_model(dummy, 1080, 760)
        self.assertIsNot(first, third)
        self.assertIn("新内容", third["text"])
        fourth = app_main.AgentClientApp.build_chat_model(dummy, 1000, 760)
        self.assertIsNot(third, fourth)


if __name__ == "__main__":
    unittest.main(verbosity=2)
