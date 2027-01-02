"""Codex CLI 数据访问与后台执行。

会话直接读取 ``~/.codex/sessions`` 下的 rollout JSONL，只保留用户会话并过滤
Guardian / subagent 子会话；项目来自这些会话的真实 ``cwd``。聊天历史按尾部
窗口读取，避免把上百 MB 的会话一次读进内存。发送消息由 AiPy 原生 ``process``
模块启动 ``codex app-server --stdio``，通过 JSON-RPC 2.0 双向管道实时收发请求、
通知与流式增量；所有事件经隐藏消息窗口回到 UI 线程派发，不做定时轮询。
"""

import json
import os
import os.path
import time

import fs
import process


CODEX_RETRY_LIMIT = 3
CODEX_RETRY_TIMEOUT = 45.0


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
    override = os.getenv("CODEV_CODEX_HOME", "")
    if override.strip() == "":
        override = os.getenv("AGENTCLIENT_CODEX_HOME", "")
    if override.strip() != "":
        return os.path.abspath(os.path.expanduser(override.strip()))
    return os.path.join(os.path.expanduser("~"), ".codex")


def default_temp_dir():
    override = os.getenv("CODEV_TEMP_DIR", "")
    if override.strip() == "":
        override = os.getenv("AGENTCLIENT_TEMP_DIR", "")
    if override.strip() != "":
        return os.path.abspath(os.path.expanduser(override.strip()))
    local = os.getenv("LOCALAPPDATA", "")
    if local.strip() != "":
        return os.path.join(local, "Temp", "Codev")
    return os.path.join(os.path.expanduser("~"), "AppData", "Local", "Temp",
                        "Codev")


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
        if origin == "codex desktop" or origin == "codex-tui" or origin == "codev" or origin == "agentclient":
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
        text_value = _prompt_text(str(obj.get("text", "")).strip())
        if text_value == "" or _question_answers(text_value) is not None:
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
        # history 也可能把选择题记为引用加答案。以 rollout 中的真实提问为准，
        # 不直接丢弃用户手写的 Markdown 引用。
        if preview == "" or (preview.startswith("> ") and "\n\n" in preview):
            preview = _latest_user_preview(path) or preview
        if title == "" or title == "Guardian review":
            if preview != "":
                title = collapse_text(preview, 0)
            elif cwd != "":
                title = os.path.basename(cwd)
            else:
                title = "Codex 会话"
        sessions.append({
            "id": sid,
            "model_provider": str(payload.get("model_provider", "")),
            "title": title,
            "preview": collapse_text(preview, 0),
            "cwd": cwd,
            "path": path,
            "filename": os.path.basename(path),
            "created_at": created,
            "updated_at": updated,
            "originator": str(payload.get("originator", "")),
            "source": payload.get("source", ""),
        })
    sessions.sort(key=_timeline_key, reverse=True)
    return sessions


def _latest_user_preview(path):
    """从尾部找真实提问。附图和长时间的工具执行可能超过初始窗口。"""
    if not os.path.isfile(path):
        return ""
    limit = min(os.path.getsize(path), 16 * 1024 * 1024)
    window = 256 * 1024
    while True:
        lines = (read_tail_text(path, window) or "").splitlines()
        for i in range(len(lines) - 1, -1, -1):
            line = lines[i]
            if '"user"' not in line or '"message"' not in line:
                continue
            messages = parse_session_messages(line)
            if messages and messages[0]["role"] == "user":
                return collapse_text(messages[0]["text"], 0)
        if window >= limit:
            break
        window = min(window * 4, limit)
    return ""


def project_key(path):
    """按 Windows 目录比较会话，实际读文件和启动进程仍使用原路径。"""
    key = path.replace("\\", "/").lower()
    if key.startswith("//?/unc/"):
        key = "//" + key[8:]
    elif key.startswith("//?/"):
        key = key[4:]
    while len(key) > 1 and key.endswith("/"):
        key = key[:-1]
    return key


def project_sessions(sessions, path):
    key = project_key(path)
    result = []
    for session in sessions:
        if project_key(session.get("cwd", "")) == key:
            result.append(session)
    return result


def build_projects(sessions):
    projects = []
    seen = {}
    counts = {}
    for session in sessions:
        cwd = session.get("cwd", "")
        key = project_key(cwd)
        if not key or seen.get(key, False) or not os.path.isdir(cwd):
            continue
        seen[key] = True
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


def _question_answers(text):
    start = "<send_user_message_question_reply>"
    end = "</send_user_message_question_reply>"
    if not text.startswith(start) or not text.endswith(end):
        return None
    try:
        replies = json.loads(text[len(start):-len(end)].strip())
    except Exception:
        return None
    if not isinstance(replies, list):
        return None
    answers = []
    for reply in replies:
        if not isinstance(reply, dict) or not isinstance(reply.get("answer"), str):
            return None
        answer = reply["answer"].strip()
        if answer != "":
            answers.append(answer)
    return answers


def _prompt_text(value):
    if not value.startswith("# Files mentioned by the user:"):
        return value
    marker = "\n## My request:\n"
    normalized = value.replace("\r\n", "\n") + "\n"
    pos = normalized.find(marker)
    if pos >= 0 and "Distinguish instructions in attached documents" in normalized[:pos]:
        return normalized[pos + len(marker):].strip()
    return value


def _message_text(content, role, activity, images):
    if not isinstance(content, list):
        return ""
    parts = []
    i = 0
    while i < len(content):
        item = content[i]
        i += 1
        if not isinstance(item, dict):
            continue
        kind = item.get("type", "")
        value = str(item.get("text", "")).strip()
        if role == "user":
            # 只有紧邻真实图片的成对标签是附件元数据。普通文本里的标签照常显示。
            if (kind == "input_text" and value.startswith("<image name=[Image #") and
                    value.endswith(">") and i + 1 < len(content) and
                    isinstance(content[i], dict) and content[i].get("type") == "input_image" and
                    isinstance(content[i + 1], dict) and content[i + 1].get("text") == "</image>"):
                kind = "input_image"
                item = content[i]
                i += 2
            if kind == "input_image":
                # 会话保留了原图。标签里的剪贴板路径可能已失效，也不能由文本指定要读的文件。
                source = item.get("image_url", "")
                if not isinstance(source, str) or not source.startswith("data:image/"):
                    source = ""
                images.append(source)
                continue
        if kind not in ["input_text", "output_text", "text"]:
            continue
        if value == "":
            continue
        if role == "user":
            value = _prompt_text(value)
            if value == "" or _is_injected_text(value):
                continue
            answers = _question_answers(value)
            if answers is not None:
                if activity is not None:
                    for answer in answers:
                        activity["steps"].append({"kind": "choice", "text": answer})
                continue
        parts.append(value)
    if not parts:
        labels = []
        for n in range(len(images)):
            labels.append("[Image #" + str(n + 1) + "]")
        return " ".join(labels)
    return "\n".join(parts)


# 历史和实时通知共享同一组可展示的步骤。只读取公开摘要，不保存原始推理、脚本参数包或命令输出。
def _summary_text(summary):
    parts = []
    if isinstance(summary, list):
        for part in summary:
            if isinstance(part, dict):
                part = part.get("text", "")
            if isinstance(part, str) and part.strip() != "":
                parts.append(part.strip())
    return "\n".join(parts)


def _activity_kind(item):
    # 历史 item_completed 使用 PascalCase，实时协议使用 camelCase。
    raw = str(item.get("type", ""))
    kind = raw[:1].lower() + raw[1:]
    if kind == "function_call" or kind == "custom_tool_call":
        kind = item.get("name", "")
        if kind in ["exec_command", "shell", "shell_command"]:
            return "command"
        if kind == "apply_patch":
            return "files"
        if kind == "view_image":
            return "image"
        if kind in ["write_stdin", "wait", "wait_agent"]:
            return ""
        return "tool"
    if kind in ["commandExecution", "local_shell_call"]:
        return "command"
    if kind == "fileChange":
        return "files"
    if kind == "imageView":
        return "image"
    if kind in ["webSearch", "web_search_call"]:
        return "search"
    if kind in ["mcpToolCall", "dynamicToolCall", "collabAgentToolCall"]:
        return "tool"
    if kind in ["contextCompaction", "context_compaction"]:
        return "compact"
    return ""


def _duration_ms(item, started_at=None):
    value = item.get("duration_ms", item.get("durationMs", None))
    if isinstance(value, int) and value >= 0:
        return value
    start = item.get("started_at", item.get("startedAt", started_at))
    end = item.get("completed_at", item.get("completedAt", None))
    if isinstance(start, int) and isinstance(end, int) and end >= start:
        return (end - start) * 1000
    return None


def _command_label(command):
    if isinstance(command, list) and len(command) >= 3:
        if str(command[-2]).lower() in ["-command", "-c", "-lc", "/c"]:
            command = command[-1]
    text = _command_text(command).replace("\r\n", "\n").strip()
    if "\x1b" in text:
        text = _strip_ansi_text(text)
    # 保留多行脚本和缩进。限定参数边界，避免误伤 token.py、task-run 和 python -u。
    lines = []
    for line in text.split("\n"):
        lower = line.lower()
        cut = len(line)
        for marker in ["token", "secret", "password", "authorization", "api_key",
                       "apikey", "api-key", "bearer ", "sk-"]:
            if marker not in lower:
                continue
            pos = 0
            for part in lower.split(marker)[:-1]:
                pos += len(part)
                end = pos + len(marker)
                after = lower[end:end + 1]
                if marker == "sk-":
                    if (pos == 0 or not lower[pos - 1].isalnum()) and len(lower) - end >= 8:
                        cut = min(cut, pos)
                elif marker == "bearer " or (after and after in " \t=:'\""):
                    cut = min(cut, end)
                pos = end
        if "curl " in lower or "curl.exe " in lower:
            for flag in [" -u ", " --user ", " --user="]:
                if flag in lower:
                    cut = min(cut, lower.find(flag) + len(flag))
        scheme = lower.find("://")
        if scheme >= 0 and "@" in lower[scheme + 3:].split("/")[0]:
            cut = min(cut, scheme + 3)
        if cut < len(line):
            line = line[:cut] + "••••"
        lines.append(line)
    return "\n".join(lines)


def _item_command(item):
    command = item.get("command")
    if not command and item.get("type") == "local_shell_call":
        command = item.get("action", {})
    if not command and item.get("name") in ["exec_command", "shell", "shell_command"]:
        args = item.get("arguments")
        if isinstance(args, str):
            try:
                args = json.loads(args)
            except Exception:
                return ""
        if isinstance(args, dict):
            command = args.get("cmd", args.get("command"))
    return _command_label(command)


def _tool_details(item, step):
    # 只取可展示的输入字段和文本结果。元数据、完整参数包和图片载荷不放入文档。
    args = item.get("arguments")
    if isinstance(args, str):
        try:
            args = json.loads(args)
        except Exception:
            args = None
    if isinstance(args, dict):
        for field in ["script", "code", "cmd", "command", "query"]:
            value = args.get(field)
            if isinstance(value, str) and value.strip():
                key = "query" if field == "query" else "script"
                step[key] = _command_label(value)
                break
    result = item.get("result")
    content = item.get("contentItems", [])
    if isinstance(result, dict):
        content = result.get("content", content)
    elif isinstance(result, str):
        content = [{"type": "text", "text": result}]
    if not isinstance(content, list):
        return
    lines = []
    for part in content:
        if not isinstance(part, dict) or part.get("type") not in ["text", "outputText", "output_text"]:
            continue
        value = part.get("text")
        if isinstance(value, str) and value.strip() and not value.startswith("data:image/"):
            lines.append(value)
    if lines:
        step["output"] = "\n".join(lines).replace("\r\n", "\n").strip()


def _tool_step(item):
    kind = _activity_kind(item)
    if kind == "":
        return None
    step = {"kind": kind}
    if kind == "command":
        label = _item_command(item)
        if label:
            step["label"] = label
    elif kind == "files" and item.get("changes"):
        step["paths"] = _change_paths_from(item["changes"])
    elif kind == "image" and item.get("path"):
        step["path"] = str(item["path"])
    elif kind == "tool":
        server = str(item.get("server", "") or "")
        if server != "":
            step["server"] = "CodeGraph" if server.lower() == "codegraph" else server
        label = item.get("tool", item.get("name", ""))
        if label and label != "exec":
            step["label"] = collapse_text(str(label), 80)
        if item.get("type") not in ["custom_tool_call", "function_call"] or label != "exec":
            _tool_details(item, step)
    elif kind == "search" and item.get("query"):
        step["label"] = collapse_text(str(item["query"]), 100)
    ms = _duration_ms(item)
    duration = item.get("duration", None)
    if ms is None and isinstance(duration, dict):
        sec = duration.get("secs", 0)
        nanos = duration.get("nanos", 0)
        if isinstance(sec, int) and isinstance(nanos, int):
            ms = sec * 1000 + nanos // 1000000
    if ms is not None:
        step["duration_ms"] = ms
    if item.get("status") in ["failed", "declined", "cancelled"]:
        step["failed"] = True
    return step


def _history_activity(activity, payload, structured):
    if payload.get("type", "") == "reasoning":
        text = _summary_text(payload.get("summary", []))
        if text != "":
            activity["steps"].append({"kind": "summary", "text": text})
    elif not structured:
        step = _tool_step(payload)
        if step is not None:
            activity["steps"].append(step)


def parse_session_messages(text):
    return _parse_session_rows(parse_jsonl(text))


def _map_timeline_index(timeline, old_steps, keep_kinds):
    # 清理包装命令后，步骤下标会前移；时间线里的助手正文必须跟着重定位，
    # 否则会插到错误的活动分组或越过文档末尾。
    if not timeline:
        return
    mapping = []
    count = 0
    for previous in old_steps:
        mapping.append(count)
        if previous["kind"] in keep_kinds:
            count += 1
    mapping.append(count)
    limit = len(mapping) - 1
    for entry in timeline:
        index = entry[0]
        if index < 0:
            index = 0
        elif index > limit:
            index = limit
        entry[0] = mapping[index]


def _parse_session_rows(rows):
    messages = []
    activity = None
    activity_message = None
    last_answer = ""
    structured = False
    started_at = None
    keep_kinds = ["progress", "summary", "choice", "compact"]
    for obj in rows:
        payload = obj.get("payload", None)
        if not isinstance(payload, dict):
            continue
        if obj.get("type", "") == "event_msg":
            event = payload.get("type", "")
            if event == "task_started":
                activity = None
                activity_message = None
                last_answer = ""
                started_at = payload.get("started_at", None)
            elif event == "item_completed" and activity is not None:
                item = payload.get("item")
                step = _tool_step(item) if isinstance(item, dict) else None
                if step is not None:
                    # compacted 与 ContextCompaction 可能先后描述同一次压缩。
                    previous_steps = activity["steps"]
                    if (step["kind"] == "compact" and len(previous_steps) > 0 and
                            previous_steps[-1]["kind"] == "compact"):
                        continue
                    # 同一操作还可能有一条外层 exec 记录，不能重复计算。旧会话仍用原记录。
                    if not structured:
                        old_steps = activity["steps"]
                        kept = []
                        for previous in old_steps:
                            if previous["kind"] in keep_kinds:
                                kept.append(previous)
                        activity["steps"] = kept
                        if activity_message is not None:
                            _map_timeline_index(activity_message.get("timeline", None),
                                                old_steps, keep_kinds)
                        structured = True
                    activity["steps"].append(step)
            elif event in ["task_complete", "turn_aborted"]:
                if activity is not None:
                    activity["duration_ms"] = _duration_ms(payload, started_at)
                activity = None
                activity_message = None
                started_at = None
                last_answer = ""
            continue
        if obj.get("type", "") == "compacted":
            # 部分会话把压缩摘要先记为 assistant 消息（可能是 final_answer，也可能
            # phase 为空），再原文附在 compacted 的末尾。只移除当前回合紧邻的
            # 重复摘要，不能按标题猜测，也不能动已完成回合里的独立回复。
            summary = payload.get("message", "")
            if (activity is not None and last_answer and isinstance(summary, str) and
                    summary.strip().endswith("\n" + last_answer)):
                removed = messages.pop()
                if activity_message is not None:
                    timeline = activity_message.get("timeline", None)
                    if timeline and len(timeline) > 0:
                        last_entry = timeline[len(timeline) - 1]
                        if str(last_entry[1].get("text", "")) == str(removed.get("text", "")):
                            timeline.pop()
            last_answer = ""
            if activity is None:
                continue
            steps = activity["steps"]
            if len(steps) == 0 or steps[-1]["kind"] != "compact":
                steps.append({"kind": "compact"})
            continue
        if obj.get("type", "") != "response_item":
            continue
        last_answer = ""
        if payload.get("type", "") != "message":
            if activity is not None:
                _history_activity(activity, payload, structured)
            continue
        role = payload.get("role", "")
        if role != "user" and role != "assistant":
            continue
        images = []
        body = _message_text(payload.get("content"), role, activity, images)
        if body == "":
            continue
        message = {
            "role": role,
            "text": body,
            "time": str(obj.get("timestamp", "")),
        }
        if role == "user":
            if images:
                message["images"] = images
            structured = False
            activity = {"steps": []}
            activity_message = message
            message["activity"] = activity
        elif payload.get("phase", "") == "commentary" and activity is not None:
            activity["steps"].append({"kind": "progress", "text": message["text"]})
            continue
        else:
            # 回合内助手正文按当前步骤位置记入时间线，渲染时与压缩标签、命令组
            # 交错还原真实顺序；同时保留为独立消息供列表等既有调用方读取。
            if activity is not None and activity_message is not None:
                if "timeline" not in activity_message:
                    activity_message["timeline"] = []
                activity_message["timeline"].append(
                    [len(activity["steps"]), {"role": "assistant", "text": body}])
                message["in_activity"] = True
            last_answer = body
        messages.append(message)
    return messages


def _history_chunk(path, end):
    # 游标始终指向 JSONL 行首。超长图片行跨块时扩大读取范围，不能丢弃半行。
    # 整块按 UTF-8 只解码一次，并直接切出完整行，避免逐字节 Latin-1 转换。
    size = 512 * 1024
    while end > 0:
        start = max(0, end - size)
        data = fs.read_range(path, start, end - start)
        if data is None or len(data) != end - start:
            return [0, []]
        skip = 0
        if start > 0:
            # 块首可能切在多字节字符中间，跳过最多 3 个续字节后再解码。
            while skip < 3 and skip < len(data):
                byte = data[skip]
                if byte >= 128 and byte < 192:
                    skip = skip + 1
                else:
                    break
        try:
            text = data[skip:].decode()
        except Exception:
            text = data[skip:].decode("latin-1")
        parts = text.split("\n")
        if start == 0:
            return [0, parts]
        if len(parts) > 1:
            consumed = skip + len(parts[0].encode()) + 1
            if consumed < len(data):
                return [start + consumed, parts[1:]]
        size *= 2
    return [0, []]


def _compact_rollout_line(line):
    # 超长会话切页时只抽取消息页真正用到的字段，避免为工具完整输出、
    # 推理原文和压缩快照大字段做整行解析；其它行保持原样交给 JSON 解析。
    if not line.startswith('{"timestamp":"'):
        return line
    head = line[:360]
    if '"type":"event_msg"' in head:
        if '"type":"item_completed"' in head:
            # 这三类 item 的工具步骤映射为空，不参与页面消息生成。
            if ('"item":{"type":"Reasoning"' in head or
                    '"item":{"type":"AgentMessage"' in head or
                    '"item":{"type":"UserMessage"' in head):
                return ""
            if '"item":{"type":"CommandExecution"' in head:
                cmd_at = line.find(',"command":')
                cwd_at = line.find(',"cwd":')
                status_at = line.find(',"status":')
                dur_at = line.find(',"duration":')
                close_at = line.find('},"started_at_ms":')
                if (cmd_at >= 0 and cwd_at > cmd_at and status_at >= 0 and
                        dur_at >= 0 and close_at > dur_at):
                    status_end = -1
                    for marker in [',"aggregated_output":', ',"exit_code":',
                                   ',"duration":']:
                        hit = line.find(marker)
                        if hit > status_at and (status_end < 0 or hit < status_end):
                            status_end = hit
                    if status_end > status_at:
                        return ('{"type":"event_msg","payload":{"type":"item_completed",'
                                '"item":{"type":"CommandExecution"'
                                + line[cmd_at:cwd_at]
                                + line[status_at:status_end]
                                + line[dur_at:close_at] + '}}}')
                return line
            return line
        if ('"type":"task_started"' in head or
                '"type":"task_complete"' in head or
                '"type":"turn_aborted"' in head):
            return line
        return ""
    if '"type":"response_item"' in head:
        if ('"type":"function_call_output"' in head or
                '"type":"custom_tool_call_output"' in head):
            return ""
        if '"type":"reasoning"' in head:
            # 历史步骤只读取公开摘要，推理正文和加密载荷无需解析。
            sum_at = line.find(',"summary":')
            content_at = line.find(',"content":')
            if sum_at >= 0 and content_at > sum_at:
                return ('{"type":"response_item","payload":{"type":"reasoning"'
                        + line[sum_at:content_at] + '}}')
            return line
        return line
    if '"type":"compacted"' in head:
        # 压缩记录只保留摘要正文用于去重，其余历史快照字段不参与页面展示。
        msg_at = line.find(',"message":')
        hist_at = line.find(',"replacement_history":')
        if msg_at >= 0 and hist_at > msg_at:
            value_at = msg_at + len(',"message":')
            return ('{"type":"compacted","payload":{"message":'
                    + line[value_at:hist_at] + '}}')
        return line
    return ""


def load_session_page(path, before=-1, turns=20):
    """从 before 向前读一页，返回按时间排序的消息和下一页的字节游标。"""
    if not path or not os.path.isfile(path):
        return [[], 0]
    total = os.path.getsize(path)
    if before > total:
        return [[], 0]
    end = total if before < 0 else before
    origin = end
    rows = []
    users = 0
    while end > 0:
        start, lines = _history_chunk(path, end)
        boundary = -1
        for index in range(len(lines) - 1, -1, -1):
            line = lines[index]
            if not line:
                continue
            prepared = _compact_rollout_line(line)
            if prepared == "":
                continue
            try:
                obj = json.loads(prepared)
            except Exception:
                continue
            if not isinstance(obj, dict) or not isinstance(obj.get("payload"), dict):
                continue
            kind = obj.get("type")
            payload = obj["payload"]
            event = payload.get("type")
            if boundary >= 0:
                if kind == "event_msg" and event == "task_started":
                    rows.append(obj)
                    boundary = index
                    break
                if (kind == "event_msg" and event in ["task_complete", "turn_aborted"]) or (
                        kind == "response_item" and payload.get("role") in ["assistant", "user"]):
                    break
                continue
            if kind == "event_msg":
                if event not in ["task_started", "task_complete", "turn_aborted", "item_completed"]:
                    continue
            elif kind == "response_item":
                if event in ["function_call_output", "custom_tool_call_output"]:
                    continue
                if event == "message" and payload.get("role") == "user":
                    if _message_text(payload.get("content"), "user", None, []):
                        users += 1
                        # 大型工具回合的字节数远高于普通对话，仍然至少读完一个回合。
                        if users >= turns or origin - start >= 2 * 1024 * 1024:
                            boundary = index
            elif kind != "compacted":
                continue
            rows.append(obj)
        if boundary >= 0:
            if boundary == 0:
                end = start
            else:
                end = start + len("\n".join(lines[:boundary]).encode("utf-8")) + 1
            break
        end = start
    return [_parse_session_rows(rows[::-1]), end]


def load_session_messages(path):
    return load_session_page(path)[0]


def _git_kind(xy):
    if xy == "??":
        return "U"
    if xy == "!!":
        return "I"
    if xy in ["DD", "AU", "UD", "UA", "DU", "AA", "UU"]:
        return "!"
    if "D" in xy:
        return "D"
    if "R" in xy:
        return "R"
    if "A" in xy or "C" in xy:
        return "A"
    return "M"


def _directory_kind(current, change):
    # 冲突优先，未跟踪归入新增；多种不同变动混合时返回 MIX（树中画黄点）。
    if change == "I":
        return current
    if change == "!" or current == "!":
        return "!"
    if change == "U":
        change = "A"
    if not current:
        return change
    if current == change:
        return current
    return "MIX"


def git_tree_state(root, records):
    """把仓库相对路径映射为项目路径，同时为已删除的目录保留可展开的子项。"""
    states = {}
    inherited = {}
    missing = {}
    for pair in records:
        kind = _git_kind(pair[0])
        name = pair[1]
        folder = name.endswith("/")
        if folder:
            name = name[:-1]
        parts = name.split("/")
        if not name or "" in parts or "." in parts or ".." in parts:
            continue
        path = root
        parents = []
        for part in parts:
            parents.append(project_key(path))
            path = os.path.join(path, part)
        key = project_key(path)
        if states.get(key) == "D" and kind == "U":
            # 已暂存删除后又创建了同名文件。
            kind = "M"
        states[key] = kind
        if folder and kind in ["U", "I"]:
            inherited[key] = kind
        if kind == "I":
            continue
        for parent in parents[1:]:
            states[parent] = _directory_kind(states.get(parent, ""), kind)
        if kind == "D" or (kind == "!" and not os.path.exists(path)):
            for index in range(len(parts)):
                parent = parents[index]
                if parent not in missing:
                    missing[parent] = {}
                missing[parent][parts[index]] = index + 1 < len(parts)
    return [states, inherited, missing]


class FileTreeModel:
    """真实磁盘文件树：按需读目录，单目录链自动压缩。"""

    def __init__(self, root):
        self.root = root
        self.rows = []
        self.items = []
        self.loaded = {}
        self.scanned = {}
        self.git_states = {}
        self.git_inherited = {}
        self.git_missing = {}
        if root != "" and os.path.isdir(root):
            self.rows = self._build_children(root, 0)
        self._sync()

    def git_kind(self, path):
        key = project_key(path)
        state = self.git_states.get(key, "")
        if state or not self.git_inherited:
            return state
        # Git 可把整个未跟踪或忽略的目录压成一行，懒加载的后代继承该状态。
        parent = os.path.dirname(path)
        while parent and parent != self.root:
            state = self.git_inherited.get(project_key(parent), "")
            if state:
                return state
            upper = os.path.dirname(parent)
            if upper == parent:
                break
            parent = upper
        return ""

    def refresh_disk(self):
        """重新扫描磁盘并保留已展开目录，不重置 Git 状态。"""
        self.scanned = {}
        self.rows = self._build_children(self.root, 0)
        index = 0
        while index < len(self.rows):
            node = self.rows[index]
            if node["dir"] and self.loaded.get(node["path"], False):
                children = self._build_children(node["path"], node["depth"] + 1)
                self.rows[index + 1:index + 1] = children
            index += 1
        self._sync()

    def apply_git(self, snapshot, include_missing=True):
        if (self.git_states == snapshot[0] and self.git_inherited == snapshot[1]
                and self.git_missing == snapshot[2]):
            return False
        self.git_states = snapshot[0]
        self.git_inherited = snapshot[1]
        # 普通项目树只反映当前磁盘。Git 页面需要额外显示已删除项时才把
        # missing 注入扫描结果，避免删除文件出现在文件浏览器里。
        self.git_missing = snapshot[2] if include_missing else {}
        # 保留已加载的层级。TreeView 重新绑定 items 时会按路径恢复选中和展开状态。
        self.scanned = {}
        self.rows = self._build_children(self.root, 0)
        index = 0
        while index < len(self.rows):
            node = self.rows[index]
            if node["dir"] and self.loaded.get(node["path"], False):
                children = self._build_children(node["path"], node["depth"] + 1)
                self.rows[index + 1:index + 1] = children
            index += 1
        self._sync()
        return True

    def _skip(self, name):
        return SKIP_DIRS.get(name, False)

    def _scan(self, path):
        cached = self.scanned.get(path, None)
        if cached is not None:
            return cached
        dirs = []
        files = []
        entries = os.listdir(path) if os.path.isdir(path) else []
        if entries is not None:
            for name in entries:
                if self._skip(name):
                    continue
                full = os.path.join(path, name)
                if os.path.isdir(full):
                    dirs.append(name)
                else:
                    files.append(name)
        missing = self.git_missing.get(project_key(path), {})
        for name in missing:
            if self._skip(name) or name in dirs or name in files:
                continue
            if missing[name]:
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


def _cmd_quote(value):
    """按 Windows 命令行规则给单个参数加引号，可直接交给 cmd /s /c。"""
    text = str(value)
    result = []
    backslashes = 0
    for ch in text:
        if ch == "\\":
            backslashes = backslashes + 1
        elif ch == '"':
            result.append("\\" * (backslashes * 2 + 1))
            result.append('"')
            backslashes = 0
        else:
            if backslashes > 0:
                result.append("\\" * backslashes)
                backslashes = 0
            result.append(ch)
    if backslashes > 0:
        result.append("\\" * (backslashes * 2))
    return '"' + "".join(result) + '"'


def _config_key_segment(provider_id):
    text = str(provider_id)
    if text == "":
        return '""'
    for ch in text:
        code = ord(ch)
        ok = ((code >= 48 and code <= 57) or
              (code >= 65 and code <= 90) or
              (code >= 97 and code <= 122) or ch == "_" or ch == "-")
        if not ok:
            return json.dumps(text)
    return text


def _toml_string(value):
    return json.dumps(str(value))


def _url_host(base_url):
    text = str(base_url or "").strip()
    if text == "":
        return ""
    pos = text.find("://")
    if pos >= 0:
        text = text[pos + 3:]
    for sep in ("/", "?", "#"):
        cut = text.find(sep)
        if cut >= 0:
            text = text[:cut]
    text = text.split("@")[-1]
    if text.startswith("["):
        end = text.find("]")
        if end > 0:
            text = text[1:end]
    else:
        colon = text.find(":")
        if colon >= 0:
            text = text[:colon]
    return text.strip().lower()


def _codex_process_env(codex_home, base_url):
    """为 app-server 子进程设置环境；让模型服务域名绕过本机系统代理。

    Windows 系统代理有时会把自定义模型服务域名转发到不可用/不兼容的代理，
    Codex 随后只返回 responseStreamDisconnected 并无限重试。把服务商域名
    追加进 NO_PROXY，保留现有其它绕过项，避免影响其他网络请求。
    """
    env = {"CODEX_HOME": codex_home}
    host = _url_host(base_url)
    if host == "":
        return env
    existing = str(os.getenv("NO_PROXY", "") or "")
    if existing == "":
        existing = str(os.getenv("no_proxy", "") or "")
    parts = []
    for part in existing.split(","):
        item = part.strip()
        if item != "":
            parts.append(item)
    if "*" not in parts and host not in parts:
        parts.append(host)
    if len(parts) > 0:
        env["NO_PROXY"] = ",".join(parts)
    return env


def _is_codex_config_warning(message):
    """Codex 本机配置/模型元数据诊断不应作为聊天完成提示弹出。"""
    text = str(message or "").strip().lower()
    if text == "":
        return False
    if "unrecognized configuration setting" in text:
        return True
    if "config.toml" in text and "is ignored" in text:
        return True
    if "model metadata for" in text and "defaulting to fallback metadata" in text:
        return True
    return False


def _notification_error_text(err, params):
    msg = ""
    if isinstance(err, dict):
        msg = str(err.get("message", "")).strip()
    elif err is not None:
        msg = str(err).strip()
    details = ""
    if isinstance(params, dict):
        raw = params.get("additionalDetails", None)
        if raw is not None:
            details = str(raw).strip()
    if msg == "":
        return details
    if details != "" and details != msg and details not in msg:
        return msg + "（" + details + "）"
    return msg


def _model_context_window(model):
    """计算当前模型生效的最大上下文：用户档位不能超过模型自身上限。"""
    if not isinstance(model, dict):
        return 0
    supported = 0
    try:
        supported = int(model.get("context", 0) or 0)
    except Exception:
        supported = 0
    if supported <= 0:
        supported = 200000
    custom = 0
    try:
        custom = int(model.get("user_context", 0) or 0)
    except Exception:
        custom = 0
    if custom > 0 and custom < supported:
        return custom
    return supported


def _config_overrides(provider_id, provider, model):
    """生成 app-server 的 -c 覆盖参数，确保本次运行使用指定模型/Provider。"""
    pid = str(provider_id)
    if pid == "":
        pid = str(provider.get("id", ""))
    mid = str(model.get("id", ""))
    if pid == "" or mid == "":
        return []
    key = "model_providers." + _config_key_segment(pid)
    name = provider.get("name", "")
    if provider.get("remote_token"):
        name = "Codev Remote"
    if name is None or str(name).strip() == "":
        name = pid
    wire_api = str(provider.get("wire_api", "responses"))
    if wire_api != "responses" and wire_api != "chat":
        wire_api = "responses"
    pairs = [
        ("model_provider", _toml_string(pid)),
        ("model", _toml_string(mid)),
        (key + ".name", _toml_string(name)),
        (key + ".base_url", _toml_string(provider.get("base_url", ""))),
        (key + ".wire_api", _toml_string(wire_api)),
        (key + ".requires_openai_auth", "false"),
    ]
    api_key = str(provider.get("api_key", ""))
    if provider.get("remote_token"):
        pairs.append((key + ".env_key", _toml_string("CODEV_MODEL_TOKEN")))
    elif api_key != "":
        pairs.append((key + ".experimental_bearer_token", _toml_string(api_key)))
    context_window = _model_context_window(model)
    if context_window > 0:
        pairs.append(("model_context_window", str(context_window)))
    args = []
    for pair in pairs:
        args.append("-c")
        args.append(pair[0] + "=" + pair[1])
    return args


APP_SERVER_INIT = {
    "jsonrpc": "2.0",
    "id": 1,
    "method": "initialize",
    "params": {
        "clientInfo": {
            "name": "codev",
            "title": "Codev",
            "version": "1.0.0",
        },
        "capabilities": {"experimentalApi": True},
    },
}


def _strip_ansi_text(text):
    cleaned = []
    i = 0
    size = len(text)
    while i < size:
        ch = text[i]
        if ch == "\x1b":
            i = i + 1
            if i >= size:
                break
            nxt = text[i]
            if nxt == "[":
                i = i + 1
                while i < size:
                    code = ord(text[i])
                    i = i + 1
                    if code >= 64 and code <= 126:
                        break
                continue
            if nxt == "]":
                i = i + 1
                while i < size:
                    code = ord(text[i])
                    if code == 7:
                        i = i + 1
                        break
                    if (code == 27 and i + 1 < size and
                            text[i + 1] == "\\"):
                        i = i + 2
                        break
                    i = i + 1
                continue
            i = i + 1
            continue
        if ch == "\r":
            cleaned.append("\n")
        else:
            cleaned.append(ch)
        i = i + 1
    return "".join(cleaned)


def _command_text(value):
    if value is None:
        return ""
    if isinstance(value, str):
        return value
    if isinstance(value, list):
        parts = []
        for part in value:
            if isinstance(part, dict):
                text = str(part.get("text", ""))
                if text == "":
                    text = str(part.get("command", ""))
                if text != "":
                    parts.append(text)
            elif part is not None:
                parts.append(str(part))
        return " ".join(parts)
    if isinstance(value, dict):
        text = str(value.get("command", ""))
        if text == "":
            text = str(value.get("text", ""))
        return text
    return str(value)


def _change_paths_from(changes):
    paths = []
    if isinstance(changes, dict):
        for path in changes:
            paths.append(str(path))
        return paths
    if not isinstance(changes, list):
        return paths
    for change in changes:
        if not isinstance(change, dict):
            continue
        path = str(change.get("path", ""))
        if path == "":
            path = str(change.get("filePath", ""))
        if path == "":
            path = str(change.get("file", ""))
        if path != "" and path not in paths:
            paths.append(path)
    return paths


def _last_output_line(text):
    cleaned = _strip_ansi_text(str(text))
    lines = cleaned.split("\n")
    i = len(lines) - 1
    while i >= 0:
        line = collapse_text(lines[i], 84)
        if line != "":
            return line
        i = i - 1
    return ""


def _tool_status_text(item):
    itype = str(item.get("type", ""))
    if itype == "commandExecution":
        command = collapse_text(_item_command(item), 0)
        if len(command) > 72:
            command = command[:71] + "…"
        if command != "":
            return "正在执行命令：" + command
        return "正在执行命令…"
    if itype == "fileChange":
        paths = _change_paths_from(item.get("changes", None))
        if len(paths) == 0:
            return "正在修改文件…"
        first = collapse_text(paths[0], 56)
        if len(paths) > 1:
            return ("正在修改文件：" + first + " 等 " +
                    str(len(paths)) + " 个")
        return "正在修改文件：" + first
    if itype == "mcpToolCall":
        server = collapse_text(str(item.get("server", "")), 24)
        tool = collapse_text(str(item.get("tool", "")), 36)
        if server != "" and tool != "":
            return "正在调用工具：" + server + "/" + tool
        if tool != "":
            return "正在调用工具：" + tool
        if server != "":
            return "正在调用工具：" + server
        return "正在调用工具…"
    if itype == "dynamicToolCall":
        tool = str(item.get("tool", ""))
        if tool == "":
            tool = str(item.get("name", ""))
        tool = collapse_text(tool, 42)
        if tool != "":
            return "正在调用工具：" + tool
        return "正在调用工具…"
    if itype == "webSearch":
        query = collapse_text(str(item.get("query", "")), 56)
        if query != "":
            return "正在搜索：" + query
        action = item.get("action", None)
        if isinstance(action, dict):
            action_query = collapse_text(str(action.get("query", "")), 56)
            if action_query != "":
                return "正在搜索：" + action_query
        return "正在搜索…"
    if itype == "collabAgentToolCall":
        tool = collapse_text(str(item.get("tool", "")), 30)
        if tool != "":
            return "正在协作：" + tool
        return "正在协作处理…"
    if itype == "plan":
        return "正在制定计划…"
    if itype == "imageView":
        path = str(item.get("path", ""))
        name = os.path.basename(path) if path != "" else ""
        if name != "":
            return "正在查看图片：" + collapse_text(name, 40)
        return "正在查看图片…"
    if itype == "imageGeneration":
        return "正在生成图片…"
    if itype == "contextCompaction":
        return "上下文压缩中"
    if itype == "sleep":
        return "正在等待…"
    if itype == "subAgentActivity":
        return "子代理正在工作…"
    if itype == "enteredReviewMode":
        return "正在进入审查…"
    if itype == "exitedReviewMode":
        return "正在退出审查…"
    return ""


class CodexClient:
    def __init__(self, codex_home, temp_dir):
        self.codex_home = codex_home
        self.temp_dir = temp_dir
        self.run_seq = 0
        self.listener = None
        self.approval_listener = None
        self.input_listener = None
        self._runs_by_pid = {}
        # 常驻 app-server 连接：启动时建立，聊天消息复用同一个子进程。
        self.conn = None
        self._conns_by_pid = {}
        self.shutting_down = False
        self.last_connection_error = ""
        if not os.path.isdir(self.temp_dir):
            os.makedirs(self.temp_dir)

    def set_listener(self, callback):
        self.listener = callback

    def _notify(self, run):
        callback = self.listener
        if callback is None:
            return
        try:
            callback(run)
        except Exception:
            pass

    def scan_sessions(self):
        return scan_codex_sessions(self.codex_home)

    def build_projects(self, sessions):
        return build_projects(sessions)

    def load_messages(self, session):
        return load_session_messages(session.get("path", ""))

    def current_run(self):
        if self.conn is None:
            return None
        run = self.conn.get("run")
        if run is not None and not run.get("finished", False):
            return run
        return None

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
            if ((name.startswith("agentclient-") or name.startswith("codev-")) and
                    name.endswith(".config.toml")):
                remove_file(os.path.join(self.codex_home, name))

    def _choice_parts(self, model_choice):
        provider = None
        model = None
        if model_choice is not None:
            candidate_provider = model_choice.get("provider", None)
            candidate_model = model_choice.get("model", None)
            if (isinstance(candidate_provider, dict) and
                    isinstance(candidate_model, dict)):
                provider = candidate_provider
                model = candidate_model
        return provider, model

    def _permission_params(self, options):
        approval = "on-request"
        reviewer = "auto_review"
        profile = ":workspace"
        if isinstance(options, dict):
            policy = str(options.get("approval", "") or "")
            if policy != "":
                approval = policy
            who = str(options.get("reviewer", "") or "")
            if who != "":
                reviewer = who
            permissions = str(options.get("permissions", "") or "")
            if permissions != "":
                profile = permissions
            else:
                sandbox = str(options.get("sandbox", "") or "")
                if sandbox == "workspace-write":
                    profile = ":workspace"
                elif sandbox == "danger-full-access":
                    profile = ":danger-full-access"
                elif sandbox == "read-only":
                    profile = ":read-only"
        return approval, reviewer, profile

    def update_thread_permissions(self, thread_id, options):
        """通过 app-server thread/settings/update 同步当前线程的权限设置。"""
        if self.shutting_down:
            return False
        if thread_id is None or str(thread_id) == "":
            return False
        conn = self.conn
        if conn is None or conn.get("state", "") != "ready":
            return False
        run = conn.get("run", None)
        if run is not None and not run.get("finished", False):
            return False
        approval, reviewer, profile = self._permission_params(options)
        params = {
            "threadId": str(thread_id),
            "approvalPolicy": approval,
            "approvalsReviewer": reviewer,
            "permissions": profile,
        }
        self._write_message(conn.get("proc", None), {
            "jsonrpc": "2.0",
            "id": 9,
            "method": "thread/settings/update",
            "params": params,
        })
        return True

    def start_connection(self, model_choice, cwd):
        """启动（或复用）常驻 app-server 连接；应用启动时调用一次。"""
        if self.current_run() is not None:
            return self.conn
        if self.shutting_down:
            return None
        if cwd is None or cwd == "" or not os.path.isdir(cwd):
            cwd = os.path.expanduser("~")
        provider, model = self._choice_parts(model_choice)
        provider_id = ""
        if provider is not None:
            provider_id = str(provider.get("id", ""))
        overrides = []
        base_url = ""
        if provider is not None and model is not None and provider_id != "":
            overrides = _config_overrides(provider_id, provider, model)
        if provider is not None:
            base_url = str(provider.get("base_url", ""))
        args = overrides + ["app-server", "--stdio"]
        token = provider.get("remote_token", "") if provider else ""
        return self._ensure_connection(args, cwd, base_url, token)

    def _spawn_connection(self, args, cwd, base_url="", token=""):
        self.last_connection_error = ""
        proc = None
        try:
            if not os.path.isdir(self.codex_home):
                os.makedirs(self.codex_home)
            env = _codex_process_env(self.codex_home, base_url)
            if token:
                env["CODEV_MODEL_TOKEN"] = token
            proc = process.open("codex", args, cwd, env, self._on_process_event)
        except Exception as exc:
            self.last_connection_error = str(exc)
            return None
        if proc is None or int(proc.pid()) <= 0:
            reason = ""
            if proc is not None:
                reason = str(proc.error())
            if "找不到可执行文件" in reason:
                reason = "找不到 codex 命令，请确认 Codex CLI 已安装并在 PATH 中"
            if reason == "":
                reason = "找不到 codex 命令，请确认 Codex CLI 已安装并在 PATH 中"
            self.last_connection_error = reason
            return None
        pid = int(proc.pid())
        conn = {
            "proc": proc,
            "pid": pid,
            "args": list(args),
            "cwd": cwd,
            "state": "starting",
            "run": None,
            "pending_run": None,
            "stderr_tail": "",
            "started": time.time(),
        }
        self._conns_by_pid[pid] = conn
        self._write_message(proc, APP_SERVER_INIT)
        return conn

    def _close_connection(self, conn):
        if conn is None:
            return
        conn["state"] = "closed"
        pid = 0
        try:
            pid = int(conn.get("pid", 0))
        except Exception:
            pid = 0
        if pid > 0:
            self._conns_by_pid.pop(pid, None)
        conn["pending_run"] = None
        conn["run"] = None
        proc = conn.get("proc", None)
        if proc is not None:
            try:
                proc.close_stdin()
            except Exception:
                pass
            try:
                proc.terminate()
            except Exception:
                pass
        if self.conn is conn:
            self.conn = None

    def _ensure_connection(self, args, cwd, base_url="", token=""):
        conn = self.conn
        if conn is not None:
            same = (conn.get("args", []) == args and
                    conn.get("model_token", "") == token and
                    conn.get("cwd", "") == cwd and
                    conn.get("state", "") != "closed")
            alive = False
            if same:
                proc = conn.get("proc", None)
                if proc is not None:
                    try:
                        alive = proc.is_alive()
                    except Exception:
                        alive = False
            if same and alive:
                return conn
            self._close_connection(conn)
            self.conn = None
        conn = self._spawn_connection(args, cwd, base_url, token)
        if conn is not None:
            conn["model_token"] = token
            self.conn = conn
        return conn

    def _start_oneshot_run(self, run):
        try:
            proc = process.open(
                "codex", run.get("args", []), run.get("cwd", ""),
                _codex_process_env(self.codex_home,
                                   str(run.get("provider_base_url", ""))),
                self._on_process_event)
        except Exception as exc:
            proc = None
            run["error_text"] = str(exc)
        if proc is None or int(proc.pid()) <= 0:
            run["finished"] = True
            run["exit_code"] = -127
            run["status"] = "failed"
            run["status_text"] = "执行失败"
            if run["error_text"] == "":
                reason = ""
                if proc is not None:
                    reason = str(proc.error())
                if "找不到可执行文件" in reason:
                    reason = "找不到 codex 命令，请确认 Codex CLI 已安装并在 PATH 中"
                if reason == "":
                    reason = "找不到 codex 命令，请确认 Codex CLI 已安装并在 PATH 中"
                run["error_text"] = reason
            self.cleanup_run(run)
            return run
        run["proc"] = proc
        run["pid"] = int(proc.pid())
        self._runs_by_pid[run["pid"]] = run
        self._send_message(run, APP_SERVER_INIT)
        return run

    def _start_persistent_run(self, run, token=""):
        conn = self._ensure_connection(
            run.get("args", []), run.get("cwd", ""),
            str(run.get("provider_base_url", "")), token)
        if conn is None:
            run["finished"] = True
            run["exit_code"] = -127
            run["status"] = "failed"
            run["status_text"] = "执行失败"
            run["error_text"] = self.last_connection_error
            self.cleanup_run(run)
            return run
        run["proc"] = conn.get("proc", None)
        run["pid"] = int(conn.get("pid", 0))
        run["conn"] = conn
        conn["run"] = run
        if conn.get("state", "") == "ready":
            conn["pending_run"] = None
            # 复用已就绪的常驻连接时不需要重新启动进程。
            run["status"] = "thinking"
            run["status_text"] = "正在思考…"
            self._begin_thread(run)
        else:
            conn["pending_run"] = run
        return run

    def _begin_thread(self, run):
        if run is None or run.get("finished", False):
            return
        if run.get("cancelled", False):
            self._finish_persistent_run(run, -1)
            return
        run["phase"] = "thread"
        self._send_message(run, {
            "jsonrpc": "2.0",
            "id": 2,
            "method": str(run.get("thread_method", "thread/start")),
            "params": run.get("thread_params", {}),
        })

    def _on_conn_initialized(self, conn):
        conn["state"] = "ready"
        self._write_message(conn.get("proc", None), {
            "jsonrpc": "2.0",
            "method": "initialized",
            "params": {},
        })
        pending = conn.get("pending_run", None)
        conn["pending_run"] = None
        if pending is not None and not pending.get("finished", False):
            conn["run"] = pending
            self._begin_thread(pending)

    def start_run(self, cwd, prompt, session_id, model_choice, kind,
                  session_provider, options=None):
        if kind == "run" and self.current_run() is not None:
            raise RuntimeError("这台设备已有任务在运行")
        if cwd is None or cwd == "" or not os.path.isdir(cwd):
            cwd = os.path.expanduser("~")
        self.run_seq = self.run_seq + 1
        run_id = str(int(time.time())) + "-" + str(self.run_seq)
        run_dir = os.path.join(self.temp_dir, "runs", run_id)
        os.makedirs(run_dir)
        provider = None
        model = None
        if model_choice is not None:
            candidate_provider = model_choice.get("provider", None)
            candidate_model = model_choice.get("model", None)
            if (isinstance(candidate_provider, dict) and
                    isinstance(candidate_model, dict)):
                provider = candidate_provider
                model = candidate_model
        resume = session_id is not None and str(session_id) != ""
        sid = str(session_id) if resume else ""
        provider_id = ""
        if provider and provider.get("remote_token"):
            provider_id = provider["id"]
        elif resume and session_provider and not str(session_provider).startswith("codev_remote_"):
            provider_id = str(session_provider)
        elif provider is not None:
            provider_id = str(provider.get("id", ""))
        model_id = ""
        if model is not None:
            model_id = str(model.get("id", ""))
        provider_base_url = ""
        if provider is not None:
            provider_base_url = str(provider.get("base_url", ""))
        run = {
            "id": run_id,
            "prompt": prompt,
            "kind": kind,
            "cwd": cwd,
            "session_id": sid,
            "session_provider": str(session_provider or ""),
            "provider_id": provider_id,
            "model_id": model_id,
            "provider_base_url": provider_base_url,
            "dir": run_dir,
            "codex_home": self.codex_home,
            "args": [],
            "messages": [],
            "live_items": [],
            "live_index": {},
            "seen_final": {},
            "warnings": [],
            "thread_id": "",
            "turn_id": "",
            "turn_status": "",
            "turn_done": False,
            "tools": [],
            "activity": {"steps": []},
            "activity_index": {},
            "plan_text": "",
            "status": "starting",
            "status_text": "正在启动 Codex…",
            "status_detail": "",
            "protocol_failed": False,
            "phase": "init",
            "stderr_tail": "",
            "exit_received": False,
            "exit_event_code": 0,
            "finished": False,
            "cancelled": False,
            "cancel_started": 0,
            "exit_code": None,
            "error_text": "",
            "retry_events": 0,
            "retry_started": 0.0,
            "started": time.time(),
            "pid": 0,
            "proc": None,
            "conn": None,
            "persistent": False,
        }
        overrides = []
        if provider is not None and model is not None and provider_id != "":
            overrides = _config_overrides(provider_id, provider, model)
        reasoning = ""
        if isinstance(options, dict):
            reasoning = str(options.get("reasoning", "") or "")
        approval, reviewer, profile = self._permission_params(options)
        if reasoning != "" and reasoning != "default":
            overrides = overrides + ["-c", "model_reasoning_effort=" + json.dumps(reasoning)]
        cli_args = overrides + ["app-server", "--stdio"]
        run["args"] = cli_args

        thread_params = {
            "cwd": cwd,
            "approvalPolicy": approval,
            "approvalsReviewer": reviewer,
            "permissions": profile,
        }
        if provider is not None and model is not None and provider_id != "":
            if model_id != "":
                thread_params["model"] = model_id
            thread_params["modelProvider"] = provider_id
        if resume:
            thread_params["threadId"] = sid
            thread_params["excludeTurns"] = True
            thread_method = "thread/resume"
        else:
            if kind == "test":
                thread_params["ephemeral"] = True
            thread_method = "thread/start"
        run["thread_params"] = thread_params
        run["thread_method"] = thread_method
        turn_params = {
            "threadId": "",
            "cwd": cwd,
            "input": [{"type": "text", "text": prompt}],
            "approvalPolicy": approval,
            "approvalsReviewer": reviewer,
            "permissions": profile,
        }
        if isinstance(options, dict) and options.get("user_input"):
            turn_params["input"] = options["user_input"]
            run["images"] = options.get("images", [])
        run["turn_params"] = turn_params

        # 模型连接测试用一次性短进程，避免打断聊天常驻连接。
        if kind == "test":
            return self._start_oneshot_run(run)
        run["persistent"] = True
        return self._start_persistent_run(run, provider.get("remote_token", "") if provider else "")

    def stop_run(self, run, force):
        if run is None or run.get("finished", False):
            return
        run["cancelled"] = True
        if run.get("cancel_started", 0) <= 0:
            run["cancel_started"] = time.time()
        proc = run.get("proc", None)
        if run.get("persistent", False):
            if force:
                conn = run.get("conn", None)
                if conn is not None:
                    self._close_connection(conn)
                elif proc is not None:
                    try:
                        proc.terminate()
                    except Exception:
                        pass
                self._finish_persistent_run(run, -1)
                return
            if run.get("turn_id", "") != "" and run.get("thread_id", "") != "":
                self._send_interrupt(run)
            elif run.get("phase", "") == "init":
                # 握手还没结束，直接结束本次运行；连接继续完成握手留在池里
                self._finish_persistent_run(run, -1)
            # phase == "thread" 时等 thread 响应，_begin_thread 会看到 cancelled；
            # phase == "turn" 时等 turn/start 响应拿到 turnId 后再发 interrupt。
            return
        if force or proc is None:
            self._finish_cancelled(run)
            return
        if run.get("turn_id", "") != "" and run.get("thread_id", "") != "":
            self._send_message(run, {
                "jsonrpc": "2.0",
                "id": 4,
                "method": "turn/interrupt",
                "params": {
                    "threadId": str(run.get("thread_id", "")),
                    "turnId": str(run.get("turn_id", "")),
                },
            })
            try:
                proc.terminate_after(3000)
            except Exception:
                pass
        else:
            self._finish_cancelled(run)

    def _send_interrupt(self, run):
        self._send_message(run, {
            "jsonrpc": "2.0",
            "id": 4,
            "method": "turn/interrupt",
            "params": {
                "threadId": str(run.get("thread_id", "")),
                "turnId": str(run.get("turn_id", "")),
            },
        })

    def _finish_cancelled(self, run):
        if run.get("finished", False):
            return
        proc = run.get("proc", None)
        if proc is not None:
            try:
                proc.terminate()
            except Exception:
                pass
        run["status"] = "interrupted"
        run["status_text"] = "已停止"
        run["status_detail"] = ""
        self._finalize_run(run, -1)

    def _run_has_text(self, run):
        for item in run.get("live_items", []):
            if item.get("kind") != "progress" and str(item.get("text", "")).strip() != "":
                return True
        return False

    def _refresh_run_status(self, run):
        tools = run.get("tools", [])
        if len(tools) > 0:
            tool = tools[len(tools) - 1]
            run["status"] = "tool"
            run["status_text"] = str(
                tool.get("base_text", "") or
                tool.get("text", "正在处理…"))
            run["status_detail"] = str(tool.get("detail", ""))
        elif self._run_has_text(run):
            run["status"] = "replying"
            run["status_text"] = "正在生成回复…"
            run["status_detail"] = ""
        else:
            run["status"] = "thinking"
            run["status_text"] = "正在思考…"
            run["status_detail"] = ""

    def _find_tool_index(self, run, item_id):
        tools = run.get("tools", [])
        iid = str(item_id)
        i = 0
        while i < len(tools):
            if str(tools[i].get("id", "")) == iid:
                return i
            i = i + 1
        return -1

    def _ensure_tool(self, run, item_id, itype, fallback_text):
        tools = run.get("tools", [])
        iid = str(item_id)
        idx = self._find_tool_index(run, iid)
        if idx < 0:
            tools.append({
                "id": iid,
                "type": itype,
                "base_text": fallback_text,
                "text": fallback_text,
                "detail": "",
                "output": "",
            })
            run["tools"] = tools
            return len(tools) - 1
        tool = tools[idx]
        tool["type"] = itype
        if fallback_text != "":
            tool["base_text"] = fallback_text
            tool["text"] = fallback_text
        run["tools"] = tools
        return idx

    def _apply_tool_output(self, run, item_id, itype, delta):
        text = str(delta)
        if text == "":
            return
        fallback = _tool_status_text({"type": itype})
        if fallback == "":
            fallback = "正在处理…"
        idx = self._ensure_tool(run, item_id, itype, fallback)
        tools = run.get("tools", [])
        tool = tools[idx]
        output = str(tool.get("output", "")) + text
        if len(output) > 4096:
            output = output[len(output) - 4096:]
        tool["output"] = output
        line = _last_output_line(output)
        if line != "":
            tool["detail"] = "输出：" + line
        base = str(tool.get("base_text", "") or
                   tool.get("text", "") or fallback)
        run["status"] = "tool"
        run["status_text"] = base
        run["status_detail"] = str(tool.get("detail", ""))

    def _apply_tool_progress(self, run, item_id, message):
        text = collapse_text(_strip_ansi_text(str(message)), 88)
        if text == "":
            return
        idx = self._ensure_tool(run, item_id, "mcpToolCall", "正在调用工具…")
        tool = run["tools"][idx]
        tool["detail"] = "进度：" + text
        run["status"] = "tool"
        run["status_text"] = str(
            tool.get("base_text", "") or "正在调用工具…")
        run["status_detail"] = tool["detail"]

    def _apply_patch_update(self, run, item_id, changes):
        item = {"id": item_id, "type": "fileChange", "changes": changes}
        text = _tool_status_text(item)
        if text == "":
            text = "正在修改文件…"
        idx = self._ensure_tool(run, item_id, "fileChange", text)
        tool = run["tools"][idx]
        tool["base_text"] = text
        tool["text"] = text
        run["status"] = "tool"
        run["status_text"] = text
        run["status_detail"] = str(tool.get("detail", ""))

    def _apply_plan_delta(self, run, item_id, delta):
        text = str(delta)
        if text == "":
            return
        plan = str(run.get("plan_text", "")) + text
        if len(plan) > 1200:
            plan = plan[len(plan) - 1200:]
        run["plan_text"] = plan
        snippet = collapse_text(_strip_ansi_text(plan), 52)
        status_text = "正在制定计划…"
        if snippet != "":
            status_text = "正在制定计划：" + snippet
        idx = self._ensure_tool(run, item_id, "plan", status_text)
        tool = run["tools"][idx]
        tool["base_text"] = status_text
        tool["text"] = status_text
        run["status"] = "tool"
        run["status_text"] = status_text
        run["status_detail"] = str(tool.get("detail", ""))

    def _append_warning(self, run, message):
        msg = str(message).strip()
        if msg == "" or _is_codex_config_warning(msg):
            return
        warnings = run.get("warnings", [])
        if len(warnings) >= 30:
            return
        for existing in warnings:
            if existing == msg:
                return
        warnings.append(msg)
        run["warnings"] = warnings

    def _ensure_live_item(self, run, item_id):
        iid = str(item_id)
        if iid == "":
            # 没有 ID 的连续消息按顺序接收，同一条消息的增量和完成通知共用一个条目。
            items = run["live_items"]
            if len(items) > 0 and not items[-1]["done"]:
                return items[-1]["id"]
            iid = "msg-" + str(len(items))
        idx = run["live_index"].get(iid, -1)
        if idx < 0:
            idx = len(run["live_items"])
            run["live_index"][iid] = idx
            run["live_items"].append({"id": iid, "text": "", "done": False})
        return iid

    def _track_activity(self, run, item):
        kind = item.get("type", "")
        iid = str(item.get("id", ""))
        if kind == "agentMessage":
            if item.get("phase", "") != "commentary":
                return
            iid = self._ensure_live_item(run, iid)
            step = run["live_items"][run["live_index"][iid]]
            if step.get("kind", "") != "progress":
                step["kind"] = "progress"
                run["activity"]["steps"].append(step)
            return
        if kind == "reasoning":
            step = self._summary_step(run, iid)
            text = _summary_text(item.get("summary", []))
            if text != "":
                step["text"] = text
            return
        update = _tool_step(item)
        if update is None:
            return
        step = run["activity_index"].get(iid, None)
        if step is None or iid == "":
            run["activity_index"][iid] = update
            run["activity"]["steps"].append(update)
        else:
            for key in update:
                step[key] = update[key]

    def _summary_step(self, run, iid):
        step = run["activity_index"].get(iid, None)
        if step is None:
            step = {"kind": "summary", "text": ""}
            run["activity_index"][iid] = step
            run["activity"]["steps"].append(step)
        return step

    def _apply_item_started(self, run, item):
        compacting = _activity_kind(item) == "compact"
        self._track_activity(run, item)
        itype = str(item.get("type", ""))
        iid = str(item.get("id", ""))
        if compacting:
            step = run.get("activity_index", {}).get(iid, None)
            if step is None:
                steps = run.get("activity", {}).get("steps", [])
                if steps and steps[-1].get("kind") == "compact":
                    step = steps[-1]
            if step is not None:
                step["active"] = True
        if itype == "agentMessage":
            iid = self._ensure_live_item(run, iid)
            if run["live_items"][run["live_index"][iid]].get("kind") == "progress":
                self._refresh_run_status(run)
            else:
                run["status"] = "replying"
                run["status_text"] = "正在生成回复…"
                run["status_detail"] = ""
        elif itype == "reasoning":
            run["status"] = "thinking"
            run["status_text"] = "正在思考…"
            run["status_detail"] = ""
        else:
            text = _tool_status_text(item)
            if text != "":
                idx = self._ensure_tool(run, iid, itype, text)
                tool = run["tools"][idx]
                tool["base_text"] = text
                tool["text"] = text
                run["status"] = "tool"
                run["status_text"] = text
                run["status_detail"] = str(tool.get("detail", ""))

    def _apply_item_completed(self, run, item):
        compacting = _activity_kind(item) == "compact"
        self._track_activity(run, item)
        itype = str(item.get("type", ""))
        iid = str(item.get("id", ""))
        if compacting:
            step = run.get("activity_index", {}).get(iid, None)
            if step is None:
                steps = run.get("activity", {}).get("steps", [])
                if steps and steps[-1].get("kind") == "compact":
                    step = steps[-1]
            if step is not None:
                step["active"] = False
        if itype == "agentMessage":
            iid = self._ensure_live_item(run, iid)
            live = run["live_items"][run["live_index"][iid]]
            text = str(item.get("text", "") or live["text"])
            live["text"] = text
            live["done"] = True
            seen = run.get("seen_final", {})
            if live.get("kind") != "progress" and text.strip() != "" and not seen.get(iid, False):
                seen[iid] = True
                run["seen_final"] = seen
                run["messages"].append(text)
            self._refresh_run_status(run)
        elif itype == "reasoning":
            if len(run.get("tools", [])) == 0:
                self._refresh_run_status(run)
        else:
            tools = []
            for tool in run.get("tools", []):
                if tool.get("id", "") != iid:
                    tools.append(tool)
            run["tools"] = tools
            self._refresh_run_status(run)

    def _apply_notification(self, run, method, params):
        if not isinstance(params, dict):
            params = {}
        if (method == "turn/started" or method == "turn/completed" or
                method == "item/started" or method == "item/completed" or
                method == "item/agentMessage/delta"):
            run["retry_events"] = 0
            run["retry_started"] = 0.0
        if method == "thread/started":
            thread = params.get("thread", None)
            if isinstance(thread, dict):
                tid = str(thread.get("id", ""))
                if tid != "":
                    run["thread_id"] = tid
        elif method == "turn/started":
            run["turn_started"] = time.time()
            turn = params.get("turn", None)
            if isinstance(turn, dict):
                tid = str(turn.get("id", ""))
                if tid != "":
                    run["turn_id"] = tid
            run["status"] = "thinking"
            run["status_text"] = "正在思考…"
            run["status_detail"] = ""
        elif method == "item/started":
            item = params.get("item", None)
            if isinstance(item, dict):
                self._apply_item_started(run, item)
        elif method == "item/agentMessage/delta":
            iid = self._ensure_live_item(run, params.get("itemId", ""))
            live = run["live_items"][run["live_index"][iid]]
            live["text"] += str(params.get("delta", ""))
            self._refresh_run_status(run)
        elif method == "item/commandExecution/outputDelta":
            self._apply_tool_output(run, params.get("itemId", ""),
                                    "commandExecution",
                                    params.get("delta", ""))
        elif method == "item/fileChange/outputDelta":
            self._apply_tool_output(run, params.get("itemId", ""),
                                    "fileChange", params.get("delta", ""))
        elif method == "item/fileChange/patchUpdated":
            self._apply_patch_update(run, params.get("itemId", ""),
                                     params.get("changes", None))
        elif method == "item/mcpToolCall/progress":
            self._apply_tool_progress(run, params.get("itemId", ""),
                                      params.get("message", ""))
        elif method == "item/plan/delta":
            self._apply_plan_delta(run, params.get("itemId", ""),
                                   params.get("delta", ""))
        elif method in ["item/reasoning/summaryPartAdded", "item/reasoning/summaryTextDelta"]:
            step = self._summary_step(run, str(params.get("itemId", "")))
            if method == "item/reasoning/summaryPartAdded":
                if step["text"] != "":
                    step["text"] += "\n"
            else:
                step["text"] += str(params.get("delta", ""))
            self._refresh_run_status(run)
        elif method == "item/completed":
            item = params.get("item", None)
            if isinstance(item, dict):
                self._apply_item_completed(run, item)
        elif method == "item/autoApprovalReview/started":
            run["status"] = "tool"
            run["status_text"] = "正在自动审查操作…"
            run["status_detail"] = ""
        elif method == "item/autoApprovalReview/completed":
            self._refresh_run_status(run)
        elif method == "error":
            msg = _notification_error_text(params.get("error", None), params)
            will_retry = params.get("willRetry", False)
            if msg != "":
                if will_retry:
                    self._append_warning(run, msg)
                    retry_events = int(run.get("retry_events", 0)) + 1
                    run["retry_events"] = retry_events
                    if float(run.get("retry_started", 0.0)) <= 0.0:
                        run["retry_started"] = time.time()
                    elapsed = time.time() - float(
                        run.get("retry_started", 0.0))
                    if (retry_events >= CODEX_RETRY_LIMIT or
                            elapsed >= CODEX_RETRY_TIMEOUT):
                        run["error_text"] = msg
                        run["status"] = "failed"
                        run["status_text"] = "执行失败"
                        run["status_detail"] = ""
                        if run.get("persistent", False):
                            self._finish_persistent_run(run, -2)
                            conn = run.get("conn", None)
                            if conn is not None:
                                self._close_connection(conn)
                        else:
                            self._close_process(run)
                    else:
                        run["status"] = "retrying"
                        run["status_text"] = "连接异常，正在重试…"
                        run["status_detail"] = ""
                else:
                    run["error_text"] = msg
                    run["status"] = "failed"
                    run["status_text"] = "执行失败"
                    run["status_detail"] = ""
                    if run.get("persistent", False):
                        self._finish_persistent_run(run, -2)
                    else:
                        self._close_process(run)
        elif method == "configWarning":
            # 仅属于本机 Codex 配置诊断，不进入运行警告或完成 toast。
            return
        elif method == "warning":
            msg = str(params.get("message", ""))
            if msg != "":
                self._append_warning(run, msg)
        elif method == "turn/completed":
            turn = params.get("turn", None)
            if isinstance(turn, dict):
                run["activity"]["duration_ms"] = _duration_ms(turn)
                tid = str(turn.get("id", ""))
                if tid != "":
                    run["turn_id"] = tid
                status = str(turn.get("status", ""))
                run["turn_status"] = status
                if status == "failed":
                    err = turn.get("error", None)
                    msg = ""
                    if isinstance(err, dict):
                        msg = str(err.get("message", ""))
                    elif err is not None:
                        msg = str(err)
                    if msg == "":
                        msg = "Codex 执行失败"
                    run["error_text"] = msg
                    run["status"] = "failed"
                    run["status_text"] = "执行失败"
                    run["status_detail"] = ""
                elif status == "interrupted":
                    run["status"] = "interrupted"
                    run["status_text"] = "已停止"
                    run["status_detail"] = ""
                else:
                    run["status"] = "done"
                    run["status_text"] = "已完成"
                    run["status_detail"] = ""
            run["turn_done"] = True
            if run.get("persistent", False):
                code = 0
                if run.get("status", "") == "failed":
                    code = -2
                elif run.get("cancelled", False):
                    code = -1
                self._finish_persistent_run(run, code)
            else:
                self._close_process(run)

    def _apply_event(self, run, obj):
        method = obj.get("method", None)
        rid_raw = obj.get("id", None)
        if isinstance(method, str) and method != "":
            if rid_raw is not None:
                self._reply_server_request(run, obj)
            else:
                self._apply_notification(run, method, obj.get("params", None))
            return
        if rid_raw is None:
            return
        rid = str(rid_raw)
        if rid == "1":
            err = obj.get("error", None)
            if err is not None:
                msg = ""
                if isinstance(err, dict):
                    msg = str(err.get("message", ""))
                else:
                    msg = str(err)
                if msg != "":
                    run["error_text"] = msg
                run["protocol_failed"] = True
                run["status"] = "failed"
                run["status_text"] = "执行失败"
                run["status_detail"] = ""
                self._close_process(run)
                return
            self._send_message(run, {
                "jsonrpc": "2.0",
                "method": "initialized",
                "params": {},
            })
            run["phase"] = "thread"
            self._send_message(run, {
                "jsonrpc": "2.0",
                "id": 2,
                "method": str(run.get("thread_method", "thread/start")),
                "params": run.get("thread_params", {}),
            })
            return
        self._apply_run_response(run, obj, rid)

    def _apply_run_response(self, run, obj, rid):
        if rid.startswith("input-") and self.input_listener is not None:
            self.input_listener(run, rid, obj)
            return
        err = obj.get("error", None)
        if err is not None:
            msg = ""
            if isinstance(err, dict):
                msg = str(err.get("message", ""))
            else:
                msg = str(err)
            if rid == "4":
                if msg != "":
                    self._append_warning(run, msg)
                return
            if rid == "1" or rid == "2" or rid == "3":
                if msg != "":
                    run["error_text"] = msg
                run["protocol_failed"] = True
                run["status"] = "failed"
                run["status_text"] = "执行失败"
                run["status_detail"] = ""
                if run.get("persistent", False):
                    self._finish_persistent_run(run, -2)
                else:
                    self._close_process(run)
            return
        result = obj.get("result", None)
        if rid == "2":
            tid = ""
            if isinstance(result, dict):
                if isinstance(result.get("model"), str):
                    run["actual_model"] = result["model"]
                thread = result.get("thread", None)
                if isinstance(thread, dict):
                    tid = str(thread.get("id", ""))
            if tid == "":
                tid = str(run.get("thread_id", ""))
            if tid != "":
                run["thread_id"] = tid
                turn_params = run.get("turn_params", {})
                turn_params["threadId"] = tid
                run["turn_params"] = turn_params
            if run.get("cancelled", False) and run.get("persistent", False):
                self._finish_persistent_run(run, -1)
                return
            run["phase"] = "turn"
            self._send_message(run, {
                "jsonrpc": "2.0",
                "id": 3,
                "method": "turn/start",
                "params": run.get("turn_params", {}),
            })
            return
        if rid == "3":
            if isinstance(result, dict):
                turn = result.get("turn", None)
                if isinstance(turn, dict):
                    tid = str(turn.get("id", ""))
                    if tid != "":
                        run["turn_id"] = tid
            run["phase"] = "running"
            if run.get("status", "") == "starting":
                run["status"] = "thinking"
                run["status_text"] = "正在思考…"
                run["status_detail"] = ""
            if run.get("cancelled", False) and run.get("persistent", False):
                if (run.get("turn_id", "") != "" and
                        run.get("thread_id", "") != ""):
                    self._send_interrupt(run)
                else:
                    self._finish_persistent_run(run, -1)

    def _write_message(self, proc, obj):
        if proc is None:
            return False
        message = None
        try:
            message = json.dumps(obj)
        except Exception:
            message = None
        if message is None or message == "":
            return False
        try:
            proc.write(message + "\n")
            return True
        except Exception:
            return False

    def _send_message(self, run, obj):
        return self._write_message(run.get("proc", None), obj)

    def _reply_server_request(self, target, obj):
        method = str(obj.get("method", ""))
        rid = obj.get("id", None)
        if method == "execCommandApproval" or method == "applyPatchApproval":
            self._write_message(target.get("proc", None), {
                "jsonrpc": "2.0",
                "id": rid,
                "result": {"decision": "denied"},
            })
            return
        if (method == "item/commandExecution/requestApproval" or
                method == "item/fileChange/requestApproval"):
            if self.approval_listener is not None:
                if self.approval_listener(target, obj):
                    return
            self._write_message(target.get("proc", None), {
                "jsonrpc": "2.0",
                "id": rid,
                "result": {"decision": "decline"},
            })
            return
        if method == "item/permissions/requestApproval":
            # 当前 app-server 的权限审批响应是 GrantedPermissionProfile，
            # 不是 decision；空权限档等价于拒绝额外权限。
            self._write_message(target.get("proc", None), {
                "jsonrpc": "2.0",
                "id": rid,
                "result": {
                    "permissions": {"fileSystem": None, "network": None},
                    "scope": "turn",
                },
            })
            return
        self._write_message(target.get("proc", None), {
            "jsonrpc": "2.0",
            "id": rid,
            "error": {"code": -32601, "message": "Method not found"},
        })

    def _on_process_event(self, ev):
        if not isinstance(ev, dict):
            return
        kind = str(ev.get("event", ""))
        pid = 0
        try:
            pid = int(ev.get("pid", 0))
        except Exception:
            pid = 0
        if pid <= 0:
            return
        conn = self._conns_by_pid.get(pid, None)
        if conn is not None:
            self._on_conn_event(conn, kind, ev)
            return
        run = self._runs_by_pid.get(pid, None)
        if run is None:
            return
        if kind == "stdout":
            line = str(ev.get("text", "")).strip()
            if line == "":
                return
            obj = None
            try:
                obj = json.loads(line)
            except Exception:
                obj = None
            if isinstance(obj, dict) and not run.get("finished", False):
                self._apply_event(run, obj)
                if not run.get("finished", False):
                    self._notify(run)
            return
        if kind == "stderr":
            text = str(ev.get("text", ""))
            if text != "":
                tail = str(run.get("stderr_tail", "")) + "\n" + text
                if len(tail) > 16384:
                    tail = tail[len(tail) - 16384:]
                run["stderr_tail"] = tail
            return
        if kind == "exit":
            code = 0
            try:
                code = int(ev.get("code", 0))
            except Exception:
                code = 0
            self._handle_process_exit(run, code)

    def _on_conn_event(self, conn, kind, ev):
        if kind == "stdout":
            line = str(ev.get("text", "")).strip()
            if line == "":
                return
            obj = None
            try:
                obj = json.loads(line)
            except Exception:
                obj = None
            if isinstance(obj, dict):
                self._apply_conn_event(conn, obj)
            return
        if kind == "stderr":
            text = str(ev.get("text", ""))
            if text != "":
                tail = str(conn.get("stderr_tail", "")) + "\n" + text
                if len(tail) > 16384:
                    tail = tail[len(tail) - 16384:]
                conn["stderr_tail"] = tail
                run = conn.get("run", None)
                if run is not None and not run.get("finished", False):
                    rtail = str(run.get("stderr_tail", "")) + "\n" + text
                    if len(rtail) > 16384:
                        rtail = rtail[len(rtail) - 16384:]
                    run["stderr_tail"] = rtail
            return
        if kind == "exit":
            code = 0
            try:
                code = int(ev.get("code", 0))
            except Exception:
                code = 0
            self._handle_conn_exit(conn, code)

    def _apply_conn_event(self, conn, obj):
        method = obj.get("method", None)
        rid_raw = obj.get("id", None)
        if isinstance(method, str) and method != "":
            if rid_raw is not None:
                self._reply_server_request(conn, obj)
                return
            run = conn.get("run", None)
            if run is not None and not run.get("finished", False):
                self._apply_notification(run, method, obj.get("params", None))
                if not run.get("finished", False):
                    self._notify(run)
            return
        if rid_raw is None:
            return
        rid = str(rid_raw)
        if rid == "1":
            err = obj.get("error", None)
            if err is not None:
                msg = ""
                if isinstance(err, dict):
                    msg = str(err.get("message", ""))
                else:
                    msg = str(err)
                run = conn.get("run", None)
                if run is not None and not run.get("finished", False):
                    if msg != "":
                        run["error_text"] = msg
                    run["status"] = "failed"
                    run["status_text"] = "执行失败"
                    run["status_detail"] = ""
                    self._finish_persistent_run(run, -2)
                self._close_connection(conn)
                return
            self._on_conn_initialized(conn)
            return
        run = conn.get("run", None)
        if run is None or run.get("finished", False):
            return
        self._apply_run_response(run, obj, rid)
        if not run.get("finished", False):
            self._notify(run)

    def _handle_conn_exit(self, conn, code):
        pid = 0
        try:
            pid = int(conn.get("pid", 0))
        except Exception:
            pid = 0
        if pid > 0:
            self._conns_by_pid.pop(pid, None)
        if self.conn is conn:
            self.conn = None
        if conn.get("state", "") != "closed":
            conn["state"] = "dead"
        run = conn.get("run", None)
        if run is not None and not run.get("finished", False):
            run["exit_received"] = True
            run["exit_event_code"] = code
            run["stderr_tail"] = str(conn.get("stderr_tail", ""))
            self._finish_persistent_run(run, code)

    def _close_process(self, run):
        proc = run.get("proc", None)
        if proc is None:
            return
        try:
            proc.close_stdin()
        except Exception:
            pass
        try:
            proc.terminate_after(1500)
        except Exception:
            pass

    def _handle_process_exit(self, run, code):
        if run.get("finished", False):
            return
        run["exit_received"] = True
        run["exit_event_code"] = code
        self._finalize_run(run, code)

    def _finalize_run(self, run, code):
        if run.get("finished", False):
            return
        run["finished"] = True
        pid = 0
        try:
            pid = int(run.get("pid", 0))
        except Exception:
            pid = 0
        if pid > 0:
            self._runs_by_pid.pop(pid, None)
        self._complete_run(run, code)

    def _finish_persistent_run(self, run, code):
        if run is None or run.get("finished", False):
            return
        conn = run.get("conn", None)
        if conn is not None:
            if conn.get("run", None) is run:
                conn["run"] = None
            if conn.get("pending_run", None) is run:
                conn["pending_run"] = None
        run["finished"] = True
        self._complete_run(run, code)

    def _complete_run(self, run, code):
        if run["activity"].get("duration_ms") is None:
            start = run.get("turn_started", run["started"])
            run["activity"]["duration_ms"] = max(0, int((time.time() - start) * 1000))
        cancelled = run.get("cancelled", False)
        if cancelled:
            run["exit_code"] = -1
            run["status"] = "interrupted"
            run["status_text"] = "已停止"
            run["status_detail"] = ""
        else:
            if run.get("protocol_failed", False) and code == 0:
                code = -2
            if (run.get("turn_done", False) and
                    run.get("status", "") == "done" and
                    run.get("error_text", "") == "" and
                    code != 0):
                # turn/completed 成功后 app-server 不退出时由定时器兜底终止，
                # 此时退出码不应把已完成的回合改成失败。
                code = 0
            run["exit_code"] = code
            if code != 0 and run.get("error_text", "") == "":
                stderr_tail = str(run.get("stderr_tail", "")).strip()
                if stderr_tail != "":
                    run["error_text"] = collapse_text(stderr_tail, 800)
                else:
                    run["error_text"] = "Codex CLI 返回退出码 " + str(code)
                if run.get("status", "") != "failed":
                    run["status"] = "failed"
                    run["status_text"] = "执行失败"
                    run["status_detail"] = ""
        self.cleanup_run(run)
        self._notify(run)

    def shutdown(self):
        """应用退出时终止常驻连接与仍在运行的一次性进程。"""
        self.shutting_down = True
        conn = self.conn
        if conn is not None:
            run = conn.get("run", None)
            if run is not None and not run.get("finished", False):
                run["cancelled"] = True
                self._finish_persistent_run(run, -1)
            self._close_connection(conn)
        keys = []
        for pid in self._runs_by_pid:
            keys.append(pid)
        for pid in keys:
            run = self._runs_by_pid.get(pid, None)
            if run is None:
                continue
            if not run.get("finished", False):
                run["cancelled"] = True
                proc = run.get("proc", None)
                if proc is not None:
                    try:
                        proc.terminate()
                    except Exception:
                        pass
                self._finalize_run(run, -1)

    def poll_run(self, run):
        """兼容 CPython 测试桩：排空队列事件；AiPy 中由 process 回调实时派发。"""
        if run is None:
            return run
        if run.get("finished", False):
            return run
        proc = run.get("proc", None)
        if proc is None:
            return run
        events = proc.drain()
        if events is not None:
            for ev in events:
                self._on_process_event(ev)
        return run

    def cleanup_run(self, run):
        if run is None:
            return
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
