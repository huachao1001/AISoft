"""Codex CLI 数据访问与后台执行。

会话直接读取 ``~/.codex/sessions`` 下的 rollout JSONL，只保留用户会话并过滤
Guardian / subagent 子会话；项目来自这些会话的真实 ``cwd``。聊天历史按尾部
窗口读取，避免把上百 MB 的会话一次读进内存。发送消息通过 Codex CLI 的
``exec`` / ``exec resume`` 执行，JSONL 输出写入临时目录后由界面轮询。
"""

import json
import os
import os.path
import time

import fs


SKIP_DIRS = {
    ".git": True,
    "node_modules": True,
    "__pycache__": True,
    ".venv": True,
    "venv": True,
    ".cache": True,
    ".conda": True,
    ".nuget": True,
    ".rustup": True,
}

INJECTED_PREFIXES = [
    "# AGENTS.md instructions",
    "<environment_context>",
    "<skills_instructions>",
    "<permissions instructions>",
    "<app-context>",
    "<multi_agent",
    "<user_shell>",
    "<turn_aborted>",
]


def default_codex_home():
    override = os.getenv("AGENTCLIENT_CODEX_HOME", "")
    if override.strip() != "":
        return os.path.abspath(os.path.expanduser(override.strip()))
    return os.path.join(os.path.expanduser("~"), ".codex")


def default_temp_dir():
    override = os.getenv("AGENTCLIENT_TEMP_DIR", "")
    if override.strip() != "":
        return os.path.abspath(os.path.expanduser(override.strip()))
    local = os.getenv("LOCALAPPDATA", "")
    if local.strip() != "":
        return os.path.join(local, "Temp", "AgentClient")
    return os.path.join(os.path.expanduser("~"), "AppData", "Local", "Temp",
                        "AgentClient")


def decode_bytes(data):
    if isinstance(data, str):
        return data
    try:
        return data.decode("utf-8")
    except Exception:
        return data.decode("latin-1")


def read_text_range(path, offset, length):
    data = fs.read_range(path, offset, length)
    if data is None:
        return None
    return decode_bytes(data)


def read_text_file(path, max_bytes):
    if not os.path.isfile(path):
        return None
    size = os.path.getsize(path)
    if size < 0:
        return None
    length = size
    if max_bytes > 0 and length > max_bytes:
        length = max_bytes
    return read_text_range(path, 0, length)


def read_tail_text(path, max_bytes):
    """读取文件尾部，并保证 UTF-8 码点与 JSONL 行首不被截断。"""
    if path is None or path == "" or not os.path.isfile(path):
        return ""
    size = os.path.getsize(path)
    if size <= 0:
        return ""
    start = size - max_bytes
    if start < 0:
        start = 0
    if start == 0:
        return read_text_range(path, 0, size)
    shift = 0
    while shift < 5:
        left = start + shift
        if left >= size:
            return ""
        data = fs.read_range(path, left, size - left)
        if data is None:
            return ""
        try:
            text = data.decode("utf-8")
        except Exception:
            shift = shift + 1
            continue
        cut = text.find("\n")
        if cut >= 0:
            return text[cut + 1:]
        return ""
    data = fs.read_range(path, start, size - start)
    if data is None:
        return ""
    return data.decode("latin-1")


def parse_jsonl(text):
    rows = []
    if not isinstance(text, str) or text == "":
        return rows
    for line in text.splitlines():
        line = line.strip()
        if line == "":
            continue
        try:
            obj = json.loads(line)
        except Exception:
            continue
        if isinstance(obj, dict):
            rows.append(obj)
    return rows


def write_text_file(path, text):
    parent = os.path.dirname(path)
    if parent != "" and not os.path.isdir(parent):
        os.makedirs(parent)
    try:
        with fs.open(path, "w", "utf-8") as handle:
            handle.write(text)
        return True
    except Exception:
        return False


def remove_file(path):
    if path is None or path == "":
        return False
    if os.path.isfile(path):
        try:
            os.remove(path)
            return True
        except Exception:
            return False
    return False


def remove_tree(path):
    """只清理本程序创建的临时运行目录。"""
    if path is None or path == "" or not os.path.isdir(path):
        return True
    entries = os.listdir(path)
    if entries is None:
        return False
    for name in entries:
        full = os.path.join(path, name)
        if os.path.isdir(full):
            remove_tree(full)
        else:
            remove_file(full)
    try:
        os.rmdir(path)
        return True
    except Exception:
        return False


def _is_user_session(payload):
    source_kind = payload.get("thread_source", "")
    if source_kind == "user":
        return True
    if source_kind == "":
        source = payload.get("source", "")
        if isinstance(source, dict):
            return False
        origin = str(payload.get("originator", "")).lower()
        if origin == "codex desktop" or origin == "codex-tui":
            return True
    return False


def _rollout_files(codex_home):
    root = os.path.join(codex_home, "sessions")
    found = []
    if not os.path.isdir(root):
        return found
    stack = [root]
    while len(stack) > 0:
        folder = stack.pop()
        entries = os.listdir(folder)
        if entries is None:
            continue
        for name in entries:
            full = os.path.join(folder, name)
            if os.path.isdir(full):
                stack.append(full)
            elif name.startswith("rollout-") and name.endswith(".jsonl"):
                found.append(full)
    found.sort()
    found.reverse()
    return found


def _read_session_meta(path):
    if not os.path.isfile(path):
        return None
    # session_meta 会内嵌完整的开发指令，首行可能远超 64 KB。按块读到换行，
    # 上限 4 MB，既能容纳超长元数据，又不会把整份 rollout 读进内存。
    chunk_size = 64 * 1024
    max_bytes = 4 * 1024 * 1024
    offset = 0
    parts = []
    while offset < max_bytes:
        want = chunk_size
        if max_bytes - offset < want:
            want = max_bytes - offset
        data = fs.read_range(path, offset, want)
        if data is None or len(data) == 0:
            break
        # AiPy 的 bytes 只实现了 decode；按 latin-1 转成一一对应的字符串，
        # 这样就能用字符串方法定位换行，最后再还原原始 UTF-8 字节。
        chunk = data.decode("latin-1")
        cut = chunk.find("\n")
        if cut >= 0:
            parts.append(chunk[:cut])
            break
        parts.append(chunk)
        offset = offset + len(data)
        if len(data) < want:
            break
    if len(parts) == 0:
        return None
    line = "".join(parts)
    if line.endswith("\r"):
        line = line[:len(line) - 1]
    raw = line.encode("latin-1")
    line = decode_bytes(raw)
    try:
        obj = json.loads(line)
    except Exception:
        return None
    if isinstance(obj, dict) and obj.get("type", "") == "session_meta":
        payload = obj.get("payload", None)
        if isinstance(payload, dict):
            return payload
    return None


def _read_session_index(codex_home):
    path = os.path.join(codex_home, "session_index.jsonl")
    text = read_tail_text(path, 8 * 1024 * 1024)
    result = {}
    for obj in parse_jsonl(text):
        sid = obj.get("id", "")
        if sid == "":
            continue
        result[sid] = {
            "title": str(obj.get("thread_name", "")),
            "updated_at": str(obj.get("updated_at", "")),
        }
    return result


def _read_history(codex_home):
    path = os.path.join(codex_home, "history.jsonl")
    text = read_tail_text(path, 16 * 1024 * 1024)
    latest = {}
    for obj in parse_jsonl(text):
        sid = obj.get("session_id", "")
        if sid == "":
            continue
        text_value = str(obj.get("text", ""))
        if text_value.strip() == "":
            continue
        latest[sid] = text_value
    return latest


def collapse_text(text, limit):
    cleaned = text.replace("\r", " ").replace("\n", " ").replace("\t", " ")
    while cleaned.find("  ") >= 0:
        cleaned = cleaned.replace("  ", " ")
    cleaned = cleaned.strip()
    if limit > 0 and len(cleaned) > limit:
        cleaned = cleaned[:limit]
    return cleaned


def _timeline_key(session):
    value = session.get("updated_at", "")
    if value == "":
        value = session.get("created_at", "")
    return value


def scan_codex_sessions(codex_home):
    index = _read_session_index(codex_home)
    history = _read_history(codex_home)
    files = _rollout_files(codex_home)
    sessions = []
    for path in files:
        payload = _read_session_meta(path)
        if payload is None or not _is_user_session(payload):
            continue
        sid = str(payload.get("session_id", ""))
        if sid == "":
            sid = str(payload.get("id", ""))
        if sid == "":
            continue
        cwd = str(payload.get("cwd", ""))
        if cwd == "":
            roots = payload.get("runtime_workspace_roots", None)
            if isinstance(roots, list) and len(roots) > 0:
                cwd = str(roots[0])
        created = str(payload.get("timestamp", ""))
        idx = index.get(sid, None)
        updated = created
        title = ""
        if idx is not None:
            title = idx.get("title", "")
            if idx.get("updated_at", "") != "":
                updated = idx.get("updated_at", "")
        preview = history.get(sid, "")
        if preview == "":
            preview = _latest_user_preview(path)
        if title == "" or title == "Guardian review":
            if preview != "":
                title = collapse_text(preview, 38)
            elif cwd != "":
                title = os.path.basename(cwd)
            else:
                title = "Codex 会话"
        sessions.append({
            "id": sid,
            "title": title,
            "preview": collapse_text(preview, 120),
            "cwd": cwd,
            "path": path,
            "filename": os.path.basename(path),
            "created_at": created,
            "updated_at": updated,
            "originator": str(payload.get("originator", "")),
            "source": payload.get("source", ""),
        })
        if len(sessions) >= 100:
            break
    sessions.sort(key=_timeline_key, reverse=True)
    return sessions


def _latest_user_preview(path):
    """没有 history.jsonl 记录时，从 rollout 尾部找最近一条真实用户消息。"""
    text = read_tail_text(path, 256 * 1024)
    messages = parse_session_messages(text)
    index = len(messages) - 1
    while index >= 0:
        if messages[index].get("role", "") == "user":
            return collapse_text(str(messages[index].get("text", "")), 120)
        index = index - 1
    return ""


def build_projects(sessions):
    projects = []
    seen = {}
    counts = {}
    for session in sessions:
        cwd = session.get("cwd", "")
        if cwd == "" or not os.path.isdir(cwd):
            continue
        if seen.get(cwd, False):
            continue
        seen[cwd] = True
        name = os.path.basename(cwd)
        if name == "":
            name = cwd
        counts[name] = counts.get(name, 0) + 1
        projects.append({
            "name": name,
            "path": cwd,
            "updated_at": session.get("updated_at", ""),
        })
    for project in projects:
        if counts.get(project["name"], 0) > 1:
            parent = os.path.basename(os.path.dirname(project["path"]))
            if parent != "":
                project["name"] = project["name"] + " · " + parent
    if len(projects) == 0:
        cwd = os.path.abspath("")
        if os.path.isdir(cwd):
            name = os.path.basename(cwd)
            if name == "":
                name = cwd
            projects.append({"name": name, "path": cwd, "updated_at": ""})
    return projects


def _is_injected_text(text):
    stripped = text.lstrip()
    for prefix in INJECTED_PREFIXES:
        if stripped.startswith(prefix):
            return True
    return False


def parse_session_messages(text):
    messages = []
    for obj in parse_jsonl(text):
        if obj.get("type", "") != "response_item":
            continue
        payload = obj.get("payload", None)
        if not isinstance(payload, dict):
            continue
        if payload.get("type", "") != "message":
            continue
        role = payload.get("role", "")
        if role != "user" and role != "assistant":
            continue
        content = payload.get("content", None)
        parts = []
        if isinstance(content, list):
            for item in content:
                if not isinstance(item, dict):
                    continue
                kind = item.get("type", "")
                if kind != "input_text" and kind != "output_text" and kind != "text":
                    continue
                value = str(item.get("text", ""))
                if value.strip() == "":
                    continue
                if role == "user" and _is_injected_text(value):
                    continue
                parts.append(value.strip())
        if len(parts) == 0:
            continue
        messages.append({
            "role": role,
            "text": "\n".join(parts),
            "time": str(obj.get("timestamp", "")),
        })
    return messages


def load_session_messages(path):
    if path is None or path == "" or not os.path.isfile(path):
        return []
    size = os.path.getsize(path)
    if size <= 0:
        return []
    window = 2 * 1024 * 1024
    messages = []
    while True:
        text = read_tail_text(path, window)
        messages = parse_session_messages(text)
        if len(messages) >= 55 or window >= size or window >= 16 * 1024 * 1024:
            break
        window = window * 2
    if len(messages) > 80:
        messages = messages[len(messages) - 80:]
    return messages


class FileTreeModel:
    """真实磁盘文件树：按需读目录，单目录链自动压缩。"""

    def __init__(self, root):
        self.root = root
        self.rows = []
        self.items = []
        self.loaded = {}
        self.scanned = {}
        if root != "" and os.path.isdir(root):
            self.rows = self._build_children(root, 0)
        self._sync()

    def _skip(self, name):
        return SKIP_DIRS.get(name, False)

    def _scan(self, path):
        cached = self.scanned.get(path, None)
        if cached is not None:
            return cached
        dirs = []
        files = []
        entries = os.listdir(path)
        if entries is not None:
            for name in entries:
                if self._skip(name):
                    continue
                full = os.path.join(path, name)
                if os.path.isdir(full):
                    dirs.append(name)
                else:
                    files.append(name)
        dirs.sort()
        files.sort()
        result = [dirs, files]
        self.scanned[path] = result
        return result

    def _compact_dir(self, full_path, name):
        labels = [name]
        current = full_path
        while True:
            found = self._scan(current)
            dirs = found[0]
            files = found[1]
            if len(dirs) == 1 and len(files) == 0:
                current = os.path.join(current, dirs[0])
                labels.append(dirs[0])
            else:
                break
        return {
            "label": "/".join(labels),
            "path": current,
            "dir": True,
        }

    def _build_children(self, path, depth):
        found = self._scan(path)
        rows = []
        for name in found[0]:
            entry = self._compact_dir(os.path.join(path, name), name)
            entry["depth"] = depth
            rows.append(entry)
        for name in found[1]:
            rows.append({
                "label": name,
                "path": os.path.join(path, name),
                "dir": False,
                "depth": depth,
            })
        return rows

    def _sync(self):
        items = []
        for row in self.rows:
            prefix = ""
            i = 0
            while i < row["depth"]:
                prefix = prefix + "  "
                i = i + 1
            text = prefix + row["label"]
            if row["dir"]:
                text = text + "/"
            items.append(text)
        self.items = items

    def expand(self, index):
        if index < 0 or index >= len(self.rows):
            return 0
        row = self.rows[index]
        if not row["dir"]:
            return 0
        path = row["path"]
        if self.loaded.get(path, False):
            return 0
        self.loaded[path] = True
        children = self._build_children(path, row["depth"] + 1)
        if len(children) == 0:
            return 0
        before = len(self.rows)
        self.rows[index + 1:index + 1] = children
        self._sync()
        return len(self.rows) - before

    def count(self):
        return len(self.rows)

    def label(self, index):
        if index < 0 or index >= len(self.rows):
            return ""
        return self.rows[index]["label"]

    def path_of(self, index):
        if index < 0 or index >= len(self.rows):
            return ""
        return self.rows[index]["path"]

    def is_dir(self, index):
        if index < 0 or index >= len(self.rows):
            return False
        return self.rows[index]["dir"]

    def row(self, index):
        if index < 0 or index >= len(self.rows):
            return None
        return self.rows[index]


def _toml_escape(value):
    return value.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n").replace("\r", "\\r")


def _ps_quote(value):
    return "'" + value.replace("'", "''") + "'"


def _win_arg(value):
    text = str(value)
    return '"' + text.replace('"', '\\"') + '"'


KILL_TREE_PS1 = r'''param([int]$RootPid)
$source = @"
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public static class AgentClientProcessTree {
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct PROCESSENTRY32W {
        public uint dwSize;
        public uint cntUsage;
        public uint th32ProcessID;
        public IntPtr th32DefaultHeapID;
        public uint th32ModuleID;
        public uint cntThreads;
        public uint th32ParentProcessID;
        public int pcPriClassBase;
        public uint dwFlags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)]
        public string szExeFile;
    }
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern IntPtr CreateToolhelp32Snapshot(uint flags, uint pid);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool Process32FirstW(IntPtr snapshot, ref PROCESSENTRY32W entry);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool Process32NextW(IntPtr snapshot, ref PROCESSENTRY32W entry);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool CloseHandle(IntPtr handle);
    public static int[] Descendants(int root) {
        var children = new Dictionary<int, List<int>>();
        IntPtr snap = CreateToolhelp32Snapshot(0x2, 0);
        if (snap == new IntPtr(-1)) return new int[] { root };
        var entry = new PROCESSENTRY32W();
        entry.dwSize = (uint)Marshal.SizeOf(typeof(PROCESSENTRY32W));
        try {
            if (Process32FirstW(snap, ref entry)) {
                do {
                    int pid = (int)entry.th32ProcessID;
                    int ppid = (int)entry.th32ParentProcessID;
                    List<int> list;
                    if (!children.TryGetValue(ppid, out list)) {
                        list = new List<int>();
                        children[ppid] = list;
                    }
                    list.Add(pid);
                } while (Process32NextW(snap, ref entry));
            }
        } finally { CloseHandle(snap); }
        var result = new List<int>();
        var queue = new Queue<int>();
        queue.Enqueue(root);
        while (queue.Count > 0) {
            int current = queue.Dequeue();
            result.Add(current);
            List<int> list;
            if (children.TryGetValue(current, out list)) {
                foreach (int child in list) queue.Enqueue(child);
            }
        }
        int[] ids = result.ToArray();
        Array.Reverse(ids);
        return ids;
    }
}
"@
Add-Type -TypeDefinition $source -Language CSharp
[AgentClientProcessTree]::Descendants($RootPid) | ForEach-Object {
    Stop-Process -Id $_ -Force -ErrorAction SilentlyContinue
}
'''


class CodexClient:
    def __init__(self, codex_home, temp_dir):
        self.codex_home = codex_home
        self.temp_dir = temp_dir
        self.run_seq = 0
        if not os.path.isdir(self.temp_dir):
            os.makedirs(self.temp_dir)

    def scan_sessions(self):
        return scan_codex_sessions(self.codex_home)

    def build_projects(self, sessions):
        return build_projects(sessions)

    def load_messages(self, session):
        return load_session_messages(session.get("path", ""))

    def cleanup_stale(self):
        """清理上次异常退出留下的临时 profile 与运行目录。"""
        self._cleanup_profiles()
        runs = os.path.join(self.temp_dir, "runs")
        if not os.path.isdir(runs):
            return
        entries = os.listdir(runs)
        if entries is None:
            return
        for name in entries:
            folder = os.path.join(runs, name)
            if not os.path.isdir(folder):
                continue
            # 启动时本进程还没有任何运行中的任务，runs 下的目录必然来自
            # 上次异常退出，全部回收，避免残留 prompt / API profile / 日志。
            remove_tree(folder)

    def _cleanup_profiles(self):
        if not os.path.isdir(self.codex_home):
            return
        entries = os.listdir(self.codex_home)
        if entries is None:
            return
        for name in entries:
            if name.startswith("agentclient-") and name.endswith(".config.toml"):
                remove_file(os.path.join(self.codex_home, name))

    def _write_profile(self, run_id, provider, model, test_only):
        pid = str(provider.get("id", ""))
        mid = str(model.get("id", ""))
        lines = [
            'model_provider = "' + _toml_escape(pid) + '"',
            'model = "' + _toml_escape(mid) + '"',
        ]
        if test_only:
            lines.append('approval_policy = "never"')
        lines.append("")
        lines.append('[model_providers."' + _toml_escape(pid) + '"]')
        name = provider.get("name", "")
        if name == "":
            name = pid
        lines.append('name = "' + _toml_escape(str(name)) + '"')
        lines.append('base_url = "' + _toml_escape(str(provider.get("base_url", ""))) + '"')
        wire_api = str(provider.get("wire_api", "responses"))
        if wire_api != "responses" and wire_api != "chat":
            wire_api = "responses"
        lines.append('wire_api = "' + wire_api + '"')
        lines.append('requires_openai_auth = false')
        key = str(provider.get("api_key", ""))
        if key != "":
            lines.append('experimental_bearer_token = "' + _toml_escape(key) + '"')
        lines.append("")
        name_tag = "agentclient-" + run_id
        path = os.path.join(self.codex_home, name_tag + ".config.toml")
        write_text_file(path, "\n".join(lines))
        return name_tag, path

    def _write_runner(self, run):
        ps = []
        ps.append("$ErrorActionPreference = 'Stop'")
        ps.append("$outPath = " + _ps_quote(run["output_path"]))
        ps.append("$errPath = " + _ps_quote(run["error_path"]))
        ps.append("$exitPath = " + _ps_quote(run["exit_path"]))
        ps.append("$pidPath = " + _ps_quote(run["pid_path"]))
        ps.append("$promptPath = " + _ps_quote(run["prompt_path"]))
        ps.append("$workDir = " + _ps_quote(run["cwd"]))
        ps.append("try { [IO.File]::WriteAllText($pidPath, [string]$PID) } catch { }")
        ps.append("try {")
        ps.append("  $cmd = Get-Command codex.cmd -ErrorAction SilentlyContinue")
        ps.append("  if ($null -eq $cmd) { $cmd = Get-Command codex.exe -ErrorAction SilentlyContinue }")
        ps.append("  if ($null -eq $cmd) { $cmd = Get-Command codex -ErrorAction SilentlyContinue }")
        ps.append("  if ($null -eq $cmd) { [IO.File]::WriteAllText($exitPath, '-127'); exit }")
        ps.append("  $env:CODEX_HOME = " + _ps_quote(run["codex_home"]))
        args = run["args"]
        rendered = []
        for arg in args:
            rendered.append(_ps_quote(arg))
        ps.append("  $argList = @(" + ",".join(rendered) + ")")
        ps.append("  $quoted = @()")
        ps.append("  foreach ($a in $argList) {")
        ps.append("    if ($a -match '[\\s\"]') { $quoted += ('\"' + ($a -replace '\"','\\\"') + '\"') } else { $quoted += $a }")
        ps.append("  }")
        ps.append("  $argText = $quoted -join ' '")
        ps.append("  $psi = New-Object System.Diagnostics.ProcessStartInfo")
        ps.append("  $psi.FileName = $env:ComSpec")
        ps.append("  $psi.Arguments = '/d /s /c \"\"' + $cmd.Source + '\" ' + $argText + ' < \"' + $promptPath + '\" > \"' + $outPath + '\" 2> \"' + $errPath + '\"\"'")
        ps.append("  $psi.WorkingDirectory = $workDir")
        ps.append("  $psi.UseShellExecute = $false")
        ps.append("  $psi.CreateNoWindow = $true")
        ps.append("  $p = [System.Diagnostics.Process]::Start($psi)")
        ps.append("  $p.WaitForExit()")
        ps.append("  [IO.File]::WriteAllText($exitPath, [string]$p.ExitCode)")
        ps.append("} catch {")
        ps.append("  [IO.File]::WriteAllText($exitPath, '-1')")
        ps.append("  try { [IO.File]::AppendAllText($errPath, $_.Exception.ToString()) } catch {}")
        ps.append("}")
        write_text_file(run["script_path"], "\n".join(ps))

    def start_run(self, cwd, prompt, session_id, model_choice, kind):
        if cwd is None or cwd == "" or not os.path.isdir(cwd):
            cwd = os.path.expanduser("~")
        self.run_seq = self.run_seq + 1
        run_id = str(int(time.time())) + "-" + str(self.run_seq)
        run_dir = os.path.join(self.temp_dir, "runs", run_id)
        os.makedirs(run_dir)
        run = {
            "id": run_id,
            "kind": kind,
            "cwd": cwd,
            "session_id": session_id,
            "dir": run_dir,
            "output_path": os.path.join(run_dir, "output.jsonl"),
            "error_path": os.path.join(run_dir, "error.log"),
            "exit_path": os.path.join(run_dir, "exit.txt"),
            "pid_path": os.path.join(run_dir, "pid.txt"),
            "prompt_path": os.path.join(run_dir, "prompt.txt"),
            "script_path": os.path.join(run_dir, "run.ps1"),
            "kill_path": os.path.join(run_dir, "kill_tree.ps1"),
            "codex_home": self.codex_home,
            "profile_path": "",
            "profile_name": "",
            "args": [],
            "messages": [],
            "warnings": [],
            "seen_items": {},
            "thread_id": "",
            "finished": False,
            "cancelled": False,
            "exit_code": None,
            "error_text": "",
            "started": time.time(),
        }
        write_text_file(run["prompt_path"], prompt)
        if model_choice is not None:
            provider = model_choice.get("provider", None)
            model = model_choice.get("model", None)
            if isinstance(provider, dict) and isinstance(model, dict):
                profile_name, profile_path = self._write_profile(
                    run_id, provider, model, kind == "test")
                run["profile_name"] = profile_name
                run["profile_path"] = profile_path

        args = []
        if run["profile_name"] != "":
            args.append("-p")
            args.append(run["profile_name"])
        args.append("-C")
        args.append(cwd)
        args.append("exec")
        if session_id != "" and session_id is not None:
            args.append("resume")
            args.append("--approvals-reviewer")
            args.append("auto-review")
            args.append("--all")
            args.append("--json")
            args.append("--skip-git-repo-check")
            if kind == "test":
                args.append("--ephemeral")
            args.append(session_id)
            args.append("-")
        else:
            args.append("--approve-for-me")
            args.append("--json")
            args.append("--skip-git-repo-check")
            if kind == "test":
                args.append("--ephemeral")
            args.append("-")
        run["args"] = args
        self._write_runner(run)
        write_text_file(run["kill_path"], KILL_TREE_PS1)
        launched = os.launch(
            "powershell.exe",
            "-NoProfile -ExecutionPolicy Bypass -File " +
            _win_arg(run["script_path"]), cwd)
        if not launched:
            run["finished"] = True
            run["exit_code"] = -1
            run["error_text"] = "无法启动 PowerShell 执行 Codex CLI"
        return run

    def stop_run(self, run):
        if run is None or run.get("finished", False):
            return
        run["cancelled"] = True
        if run.get("cancel_started", 0) <= 0:
            run["cancel_started"] = time.time()
        killed = self._kill_run(run)
        if killed:
            self._finish_cancelled(run)

    def _kill_run(self, run):
        pid = ""
        if os.path.isfile(run["pid_path"]):
            try:
                with fs.open(run["pid_path"], "r", "utf-8") as handle:
                    pid = handle.read().strip()
            except Exception:
                pid = ""
        if pid != "":
            code = os.run("taskkill.exe", "/PID " + pid + " /T /F", "")
            if code != 0 and code != 128:
                kill_path = run.get("kill_path", "")
                if kill_path != "" and os.path.isfile(kill_path):
                    code = os.run(
                        "powershell.exe",
                        "-NoProfile -ExecutionPolicy Bypass -File " +
                        _win_arg(kill_path) + " " + pid, "")
            if code != 0 and code != 128:
                return False
            # taskkill 返回时目标进程的句柄可能尚未完全释放，给系统一小段
            # 时间关闭 stdout/stderr，再由 cleanup_run 做短重试。
            time.sleep(0.08)
            return True
        return False

    def _finish_cancelled(self, run):
        if run.get("finished", False):
            return
        run["exit_code"] = -1
        run["finished"] = True
        self.cleanup_run(run)

    def poll_run(self, run):
        if run is None:
            return run
        if run.get("finished", False):
            return run
        if run.get("cancelled", False):
            killed = self._kill_run(run)
            if killed:
                self._finish_cancelled(run)
                return run
        out_path = run["output_path"]
        if os.path.isfile(out_path):
            size = os.path.getsize(out_path)
            if size > 0:
                limit = size
                if limit > 4 * 1024 * 1024:
                    limit = 4 * 1024 * 1024
                data = fs.read_range(out_path, 0, limit)
                if data is not None:
                    try:
                        text = data.decode("utf-8")
                    except Exception:
                        text = ""
                    if text != "":
                        for obj in parse_jsonl(text):
                            kind = obj.get("type", "")
                            if kind == "thread.started":
                                tid = str(obj.get("thread_id", ""))
                                if tid != "":
                                    run["thread_id"] = tid
                            elif kind == "item.completed":
                                item = obj.get("item", None)
                                if not isinstance(item, dict):
                                    continue
                                iid = str(item.get("id", ""))
                                itype = item.get("type", "")
                                msg = ""
                                if itype == "agent_message":
                                    msg = str(item.get("text", ""))
                                elif itype == "error":
                                    msg = str(item.get("message", ""))
                                dedupe_key = iid
                                if dedupe_key == "":
                                    dedupe_key = itype + "|" + msg
                                if dedupe_key != "" and run["seen_items"].get(
                                        dedupe_key, False):
                                    continue
                                if dedupe_key != "":
                                    run["seen_items"][dedupe_key] = True
                                if itype == "agent_message":
                                    if msg.strip() != "":
                                        run["messages"].append(msg)
                                elif itype == "error":
                                    if msg != "":
                                        run["warnings"].append(msg)
                            elif kind == "turn.failed":
                                err = obj.get("error", None)
                                if isinstance(err, dict):
                                    run["error_text"] = str(err.get("message", ""))
                                else:
                                    run["error_text"] = str(err)
                            elif kind == "error":
                                run["warnings"].append(str(obj.get("message", "")))
        if run.get("cancelled", False):
            cancel_started = run.get("cancel_started", 0)
            if cancel_started <= 0:
                cancel_started = time.time()
                run["cancel_started"] = cancel_started
            # 尚未写出 PID 文件时 taskkill 无从下手；给 PowerShell 一小段
            # 启动宽限，超时后直接终结界面状态，避免永远停在“正在停止”。
            if time.time() - cancel_started >= 3.0:
                self._finish_cancelled(run)
                return run
        if os.path.isfile(run["exit_path"]):
            code = 0
            try:
                with fs.open(run["exit_path"], "r", "utf-8") as handle:
                    value = handle.read().strip()
                code = int(value)
            except Exception:
                code = -1
            run["exit_code"] = code
            run["finished"] = True
            if code != 0 and run["error_text"] == "":
                err = ""
                if os.path.isfile(run["error_path"]):
                    err = read_text_file(run["error_path"], 64 * 1024)
                    if err is None:
                        err = ""
                run["error_text"] = collapse_text(err, 800)
            self.cleanup_run(run)
        return run

    def cleanup_run(self, run):
        if run is None:
            return
        profile = run.get("profile_path", "")
        if profile != "":
            remove_file(profile)
            run["profile_path"] = ""
        target = run.get("dir", "")
        remove_tree(target)
        attempts = 0
        while target != "" and os.path.isdir(target) and attempts < 20:
            time.sleep(0.05)
            remove_tree(target)
            attempts = attempts + 1
        if target != "" and not os.path.isdir(target):
            parent = os.path.dirname(target)
            if os.path.basename(parent) == "runs":
                try:
                    os.rmdir(parent)
                except Exception:
                    pass
