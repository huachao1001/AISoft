"""文件树、文件读取和文件预览相关的纯函数。"""

import os

import fs
import ui

import src.codex_data as codex_data
import src.common as common


def _history_worker(path, before, generation):
    try:
        messages, cursor = codex_data.load_session_page(path, before)
        return ["history", generation, before, cursor, messages]
    except Exception:
        return ["history", generation, before, -1, []]

def _preview_text(raw, truncated):
    # 截断位置可能正好落在 UTF-8 码点内部，不能让整份预览因此回退到 Latin-1。
    if truncated and len(raw) > 3:
        end = len(raw)
        while end > len(raw) - 4 and 128 <= raw[end - 1] < 192:
            end = end - 1
        lead = raw[end - 1]
        count = len(raw) - end + 1
        if ((194 <= lead <= 223 and count < 2) or
                (224 <= lead <= 239 and count < 3) or
                (240 <= lead <= 244 and count < 4)):
            raw = raw[:end - 1]
    return _sanitize_editor_text(codex_data.decode_bytes(raw))

def _git_status_worker(root, generation):
    try:
        records = ui.git_status(root)
        if records is not None:
            return ["tree", generation, codex_data.git_tree_state(root, records)]
    except Exception:
        pass
    return ["tree", generation, None]

def _read_change_worker(path, generation, base, target, size):
    try:
        if target is None and size > common.MAX_TEXT_PREVIEW:
            return ["file", generation, "text", None, None, ""]
        diff = ui.git_file_diff(path, common.MAX_TEXT_PREVIEW, base, target)
        if diff is not None:
            return ["file", generation, "text", _preview_text(diff[1], False),
                    _preview_text(diff[0], False), diff[2]]
    except Exception:
        pass
    return ["file", generation, "text", None, None, ""]

def _read_file_worker(path, generation, mode, supported, size, git_kind=""):
    """读取单个文件并保留旧调用者需要的 Git 差异语义。"""
    try:
        limit = common.MAX_HEX_PREVIEW
        if supported:
            limit = common.MAX_TEXT_PREVIEW
            if size <= limit:
                diff = ui.git_file_diff(path, limit)
                if diff is not None:
                    text = _preview_text(diff[1], False)
                    before = None
                    # 删除文件没有工作区版本，Git 接口只返回 HEAD 正文，没有区段头。
                    # 新增、未跟踪和重命名文件在 HEAD 中不存在，用空正文作为修改前版本。
                    if (diff[2] != "" or (len(diff[1]) == 0 and (len(diff[0]) > 0 or not os.path.isfile(path)))
                            or git_kind in ["A", "U", "R"]):
                        before = _preview_text(diff[0], False)
                    return ["file", generation, mode, text, before, diff[2]]
        raw = fs.read_range(path, 0, limit)
        if raw is not None:
            if mode == "hex":
                text = _hex_dump_model(raw)["text"]
            else:
                text = _preview_text(raw, size > limit)
            return ["file", generation, mode, text, None, ""]
    except Exception:
        pass
    return ["file", generation, mode, None, None, ""]

def _read_file_tree_worker(path, generation, mode, supported, size):
    """文件树预览的快速读取任务，只访问工作区文件，不调用 Git。"""
    try:
        limit = common.MAX_HEX_PREVIEW if not supported else common.MAX_TEXT_PREVIEW
        raw = fs.read_range(path, 0, limit)
        if raw is not None:
            if mode == "hex":
                text = _hex_dump_model(raw)["text"]
            else:
                text = _preview_text(raw, size > limit)
            return ["file", generation, mode, text, None, ""]
    except Exception:
        pass
    return ["file", generation, mode, None, None, ""]

HEX_BYTE_TEXT = []

HEX_ASCII_TEXT = []

for _byte_value in range(256):
    HEX_BYTE_TEXT.append("{:02X}".format(_byte_value))
    if _byte_value >= 32 and _byte_value <= 126:
        HEX_ASCII_TEXT.append(chr(_byte_value))
    else:
        HEX_ASCII_TEXT.append(".")

_LANGUAGE_BY_EXT = {
    "py": "python", "pyw": "python",
    "html": "html", "htm": "html", "vue": "html", "svelte": "html",
    "xml": "xml", "svg": "xml", "xhtml": "xml", "xaml": "xml",
    "plist": "xml", "csproj": "xml", "props": "xml", "targets": "xml",
    "xsl": "xml", "xslt": "xml",
    "css": "css", "scss": "css", "less": "css",
    "js": "javascript", "mjs": "javascript", "cjs": "javascript",
    "jsx": "javascript",
    "ts": "typescript", "tsx": "typescript", "mts": "typescript",
    "cts": "typescript",
    "json": "json", "jsonc": "json",
    "md": "markdown", "markdown": "markdown", "rst": "markdown",
    "adoc": "markdown",
    "c": "c",
    "cpp": "cpp", "cc": "cpp", "cxx": "cpp", "h": "cpp", "hh": "cpp",
    "hpp": "cpp", "hxx": "cpp",
    "java": "java",
    "cs": "csharp",
    "go": "go",
    "rs": "rust",
    "kt": "kotlin", "kts": "kotlin",
    "rb": "ruby", "rake": "ruby", "gemspec": "ruby",
    "php": "php", "phtml": "php",
    "sql": "sql",
    "sh": "shell", "bash": "shell", "zsh": "shell", "fish": "shell",
    "bat": "batch", "cmd": "batch",
    "ps1": "powershell", "ps": "powershell", "psm1": "powershell",
    "psd1": "powershell",
    "yml": "yaml", "yaml": "yaml",
    "toml": "toml",
    "ini": "ini", "cfg": "ini", "conf": "ini", "properties": "ini",
    "env": "ini", "gitignore": "ini", "editorconfig": "ini",
    "dockerignore": "ini",
    "swift": "swift",
    "dart": "dart",
    "scala": "scala", "sc": "scala",
    "groovy": "groovy", "gradle": "groovy",
    "lua": "lua",
    "pl": "perl", "pm": "perl",
    "r": "r",
    "m": "matlab",
    "mm": "objectivec",
    "hs": "haskell", "lhs": "haskell",
    "ex": "elixir", "exs": "elixir",
    "erl": "erlang", "hrl": "erlang",
    "zig": "zig",
    "graphql": "graphql", "gql": "graphql",
    "proto": "protobuf",
    "nginx": "nginx", "nginxconf": "nginx",
    "asm": "assembly", "s": "assembly",
    "sol": "solidity",
    "jl": "julia",
    "mk": "makefile", "cmake": "cmake",
}

_SPECIAL_LANGUAGE_BY_NAME = {
    "dockerfile": "dockerfile",
    "makefile": "makefile",
    "gnumakefile": "makefile",
    "cmakelists.txt": "cmake",
    "jenkinsfile": "groovy",
    "gemfile": "ruby",
    "rakefile": "ruby",
    "vagrantfile": "ruby",
    "podfile": "ruby",
    "nginx.conf": "nginx",
}

TEXT_FILE_EXTS = {}

for _ext in _LANGUAGE_BY_EXT:
    TEXT_FILE_EXTS[_ext] = True

def _file_ext(name):
    parts = name.split(".")
    if len(parts) < 2:
        return ""
    return parts[len(parts) - 1].lower()

def _is_text_name(name):
    base = name.replace("\\", "/").split("/")[-1].lower()
    if base in _SPECIAL_LANGUAGE_BY_NAME:
        return True
    if base.startswith("dockerfile.") or base.startswith("makefile."):
        return True
    return TEXT_FILE_EXTS.get(_file_ext(base), False)

def _looks_like_text(raw):
    """未知后缀内容探测：无 NUL 且控制字符占比极低时按文本处理。"""
    if raw is None:
        return False
    total = len(raw)
    if total == 0:
        return True
    limit = total
    if limit > 4096:
        limit = 4096
    controls = 0
    for index in range(limit):
        value = raw[index]
        if value == 0:
            return False
        if value == 127 or (value < 32 and value not in (9, 10, 12, 13)):
            controls = controls + 1
    return controls * 50 <= limit

def _editor_language(name):
    base = name.replace("\\", "/").split("/")[-1].lower()
    special = _SPECIAL_LANGUAGE_BY_NAME.get(base, None)
    if special is not None:
        return special
    if base.startswith("dockerfile."):
        return "dockerfile"
    if base.startswith("makefile."):
        return "makefile"
    return _LANGUAGE_BY_EXT.get(_file_ext(base), "plaintext")

GIT_TREE_COLORS = {
    "A": "#00762E", "U": "#007453", "R": "#7322D0",
    "M": "#B45309", "D": "#D00023", "!": "#B80071", "I": "#8C8C8C",
    "MIX": "#B45309",
}

def _file_view_key(name):
    """文件视图偏好键：有扩展名按扩展名，无扩展名按文件名。"""
    base = str(name).replace("\\", "/").split("/")[-1].lower()
    ext = _file_ext(base)
    if ext != "":
        return ext
    return base

def _file_tree_icon(name):
    return common._file_type_icon(name)[0]

def _file_preview_geometry(width, height, sidebar_width=256):
    right = width - 4
    x = 61 + sidebar_width
    card_w = right - x
    if card_w < 160:
        card_w = 160
    bottom = height - 4
    body_y = 80
    body_h = bottom - body_y
    if body_h < 80:
        body_h = 80
    return {
        "x": x,
        "w": card_w,
        "body_y": body_y,
        "body_h": body_h,
        "notice_h": 40,
    }

def _hex_dump_model(content):
    if isinstance(content, str):
        data = content.encode("utf-8")
    else:
        data = content
    total = len(data)
    parts = []
    offset = 0
    while offset < total:
        end = offset + 16
        if end > total:
            end = total
        chunk = data[offset:end]
        count = len(chunk)
        cells = []
        chars = []
        index = 0
        while index < count:
            byte_value = chunk[index]
            cells.append(HEX_BYTE_TEXT[byte_value])
            chars.append(HEX_ASCII_TEXT[byte_value])
            index = index + 1
        pad = count
        while pad < 16:
            cells.append("  ")
            pad = pad + 1
        row = "{:08X}".format(offset) + "  " + " ".join(cells)
        row = row + "  |" + "".join(chars) + "|"
        parts.append(row)
        offset = end
    return {"text": "\n".join(parts), "lines": []}

FILE_VIEW_LABELS = {
    "source": "当前源码", "preview": "Markdown 预览", "split": "源码与预览",
    "head": "原始版本 (HEAD)", "diff": "差异视图", "photo": "查看图片",
    "audio": "音频预览", "video": "视频预览",
}

def _has_long_line(body):
    if len(body) > 16384:
        for line in body.split("\n"):
            if len(line) > 16384:
                return True
    return False

def _file_views(node):
    if node is None or node["dir"]:
        return []
    ext = _file_ext(node["name"])
    deleted = node.get("deleted", False)
    if not deleted and node.get("media") == "audio":
        return ["audio"]
    if not deleted and node.get("media") == "video":
        return ["video"]
    if ext == "svg" and not deleted and 0 < node.get("size", 0) <= 12 * 1024 * 1024:
        if node.get("text") is None and node.get("supported", False):
            return ["photo"]
        views = []
        if not deleted:
            views.append("source")
        if node.get("git_before") is not None:
            is_new = (node.get("git_before", "") == "" and not deleted and
                      node.get("git_kind", "") in ["A", "U", "R"])
            if ("change" not in node or node["change"]["base"]) and not is_new:
                views.append("head")
            if not deleted or node["git_before"]:
                views.append("diff")
        views.append("photo")
        return views
    if not node["supported"]:
        if not deleted and ext in common.IMAGE_EXTS and node["size"] > 0 and node["size"] <= 12 * 1024 * 1024:
            return ["photo"]
        return []
    if node.get("text") is None:
        return []
    views = []
    if not deleted:
        views.append("source")
    if node.get("git_before") is not None:
        is_new = (node.get("git_before", "") == "" and not deleted and
                  node.get("git_kind", "") in ["A", "U", "R"])
        if ("change" not in node or node["change"]["base"]) and not is_new:
            views.append("head")
        if not deleted or node["git_before"]:
            views.append("diff")
    if ext in ["md", "markdown"] and views:
        views.append("preview")
        views.append("split")
    return views

def _file_display(node):
    if "display" in node:
        return node["display"]
    pref = node.get("display_pref", "")
    if pref != "" and pref in _file_views(node):
        return pref
    if not node.get("deleted", False):
        media = node.get("media", "")
        if media == "audio":
            return "audio"
        if media == "video":
            return "video"
        if (media == "image" and
                _file_ext(node.get("name", "")).lower() != "svg"):
            return "photo"
    if node.get("git_before") is not None:
        if node.get("deleted", False) and not node["git_before"]:
            return "head"
        if (node.get("git_before", "") == "" and "change" not in node and
                node.get("git_kind", "") in ["A", "U", "R"]):
            return "source"
        return "diff"
    return "source"

def _file_view_buttons(node, width):
    modes = _file_views(node)
    x = width - 16 - 34 * len(modes)
    buttons = []
    for mode in modes:
        buttons.append([mode, x])
        x += 34
    return buttons

def _file_view_at(node, x, y, width):
    if y >= 41 and y < 71:
        for mode, left in _file_view_buttons(node, width):
            if common._in_rect(x, y, left, 41, 30, 30):
                return mode
    return ""

def _file_preview_state(node, mode, geo):
    media = node.get("media", "")
    if not node.get("deleted", False):
        if media == "audio" and mode == "audio":
            return {"supported": False, "view": "audio",
                    "notice_h": 0, "view_top": geo["body_y"],
                    "view_h": geo["body_h"]}
        if media == "video":
            return {"supported": False, "view": "video",
                    "notice_h": 0, "view_top": geo["body_y"],
                    "view_h": geo["body_h"]}
        if (media == "image" and
                _file_ext(node.get("name", "")).lower() != "svg"):
            return {"supported": False, "view": "image",
                    "notice_h": 0, "view_top": geo["body_y"],
                    "view_h": geo["body_h"]}
    supported = node.get("supported", _is_text_name(node["name"]))
    if supported:
        view = "text"
    elif mode == "text":
        view = "text"
    elif mode == "hex":
        view = "hex"
    else:
        view = "prompt"
    content_y = geo["body_y"]
    content_bottom = geo["body_y"] + geo["body_h"]
    notice_h = 0
    if not supported:
        notice_h = geo["notice_h"]
    view_top = content_y + notice_h
    view_h = content_bottom - view_top
    if view_h < 40:
        view_h = 40
    return {
        "view": view,
        "supported": supported,
        "notice_h": notice_h,
        "view_top": view_top,
        "view_h": view_h,
    }

def _sanitize_editor_text(text):
    """把文本剪贴板无法承载的控制字符替换为可见替代符，保留换行与 Tab。"""
    if not isinstance(text, str):
        return ""
    # 用原生子串查找跳过不存在的控制字符，避免在脚本中逐字符构造列表。
    for code in range(160):
        if code < 9 or code == 11 or code == 12 or 14 <= code < 32 or code >= 127:
            ch = chr(code)
            if ch in text:
                text = "\ufffd".join(text.split(ch))
    return text

def _file_notice_buttons(geo, content_y):
    x = geo["x"]
    w = geo["w"]
    hex_w = 138
    text_w = 118
    gap = 8
    right = x + w - 12
    hex_x = right - hex_w
    text_x = hex_x - gap - text_w
    by = content_y + 7
    return [
        {"key": "text", "text": "以文本形式打开", "x": text_x, "y": by,
         "w": text_w, "h": 26},
        {"key": "hex", "text": "以十六进制形式打开", "x": hex_x, "y": by,
         "w": hex_w, "h": 26},
    ]
