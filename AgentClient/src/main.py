"""AgentClient 主窗口：微信风格界面的装配、自绘与交互。

界面控件保持 1 倍设计尺寸，默认窗口只放大宽高到 1080x760；左侧导航、
会话列表与输入面板宽度固定，右侧聊天区随窗口伸展。

窗口保留系统边框（四边缩放由系统处理），客户区使用 DWM Acrylic 做内容透明：
顶部、左侧栏以及右/下边缘不铺底色，露出亚克力模糊；内容面板保持不透明。
右上角标题栏按钮使用 AiPy 原生 Button role，图标由系统图标字体提供。
左侧导航与功能图标使用 SVG 矢量图，主题主色为蓝色；会话列表使用 ListView，
文件目录使用 AiPy 原生 TreeView：顶部显示当前项目并提供项目列表，目录节点不显示
文件夹图标，点击目录只折叠/展开；点击文件在右侧直接用铺满预览区的代码编辑器
展示正文（无标题/文件信息栏），文本类文件按后缀直接预览，不支持的格式提供
“以文本形式打开 / 以十六进制形式打开”；聊天区与文件预览均支持滚轮滚动、
文本选择、Ctrl+C 复制与编辑光标。
"""

import json
import os
import os.path
import os.filedialog
import threading
import time

import fs
import ui
import src.codex_data as codex_data
import src.model_store as model_store


DESIGN_W = 783
DESIGN_H = 556
WINDOW_W = 1080
WINDOW_H = 760
CHAT_CONTENT_MAX_WIDTH = 736
UI_SCALE = 1.0


def _px(value):
    return int(value * UI_SCALE + 0.5)


class _ScaledPainter:
    """把逻辑坐标按 UI_SCALE 换算成 AiPy 设计值后再交给画布。"""

    def __init__(self, painter):
        self._p = painter

    def width(self):
        return int(self._p.width / UI_SCALE + 0.5)

    def height(self):
        return int(self._p.height / UI_SCALE + 0.5)

    def _span(self, start, length):
        a = _px(start)
        b = _px(start + length)
        return a, b - a

    def fill_rect(self, x, y, w, h, color):
        sx, sw = self._span(x, w)
        sy, sh = self._span(y, h)
        self._p.fill_rect(sx, sy, sw, sh, color)

    def fill_round_rect(self, x, y, w, h, radius, color):
        sx, sw = self._span(x, w)
        sy, sh = self._span(y, h)
        self._p.fill_round_rect(sx, sy, sw, sh, _px(radius), color)

    def stroke_round_rect(self, x, y, w, h, radius, width, color):
        sx, sw = self._span(x, w)
        sy, sh = self._span(y, h)
        self._p.stroke_round_rect(sx, sy, sw, sh, _px(radius),
                                  max(1, _px(width)), color)

    def text(self, value, x, y, w, h, size, color, align):
        sx, sw = self._span(x, w)
        sy, sh = self._span(y, h)
        self._p.text(value, sx, sy, sw, sh, _px(size), color, align)

    def push_clip(self, x, y, w, h):
        sx, sw = self._span(x, w)
        sy, sh = self._span(y, h)
        self._p.push_clip(sx, sy, sw, sh)

    def pop_clip(self):
        self._p.pop_clip()

    def draw_image(self, icon, x, y, w, h, turns):
        sx, sw = self._span(x, w)
        sy, sh = self._span(y, h)
        self._p.draw_image(icon, sx, sy, sw, sh, turns)


# 内容透明窗口的亚克力着色色（ARGB，主色 #FBF8F8，55% 不透明）：
# 暖白主色搭配 0x8C（140/255 ≈ 55%）透明度，在纯黑与纯白背景下都能柔和透出背景。
CHROME_BG = "#8CFBF8F8"
LIST_BG = "#E6E6E8"
CHAT_BG = "#FAFAFA"
PRIMARY = "#2E7CF6"
PRIMARY_DARK = "#2468D8"
PRIMARY_HOVER = "#2670E8"
CHAT_USER_BG = "#F1F2F3"
CHAT_TEXT = "#202124"
CHAT_HINT = "#898F94"
CARD_BG = "#EEEEF0"
TEXT_DARK = "#19191A"
TEXT_BODY = "#161616"
TEXT_MUTED = "#9F9FA6"
DIVIDER = "#DDDDDF"
SELECTED_TITLE = "#EAF3FF"
SELECTED_SUB = "#C0DBFF"
SELECTION_BG = "#662E7CF6"
HOVER_BG = "#33A6A6A6"
NAV_ACTIVE = PRIMARY
NAV_ACTIVE_HOVER = "#4A8DF8"
NAV_INACTIVE = "#34363A"
NAV_INACTIVE_HOVER = "#282A2E"

ICON_FILES = [
    "bg_avatar_me.png",
    "app_icon.png",
    "icon_file.svg",
    "icon_html.svg",
    "icon_folder.svg",
    "icon_voice.svg",
    "nav_chat.svg",
    "nav_chat_fill.svg",
    "nav_file_fill.svg",
    "nav_model.svg",
    "nav_model_fill.svg",
]

STAMP_SIZES = {
    "bg_avatar_me.png": (36, 36),
    "app_icon.png": (36, 36),
}

MAX_TEXT_PREVIEW = 8 * 1024 * 1024
MAX_HEX_PREVIEW = 64 * 1024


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


def _read_file_worker(path, generation, mode, supported, size):
    """在后台完成读取、解码和 Git 区段提取，一次发布同一版本的左右文本。"""
    try:
        limit = MAX_HEX_PREVIEW
        if supported:
            limit = MAX_TEXT_PREVIEW
            if size <= limit:
                diff = ui.git_file_diff(path, limit)
                if diff is not None:
                    text = _preview_text(diff[1], False)
                    before = None
                    if diff[2] != "":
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
TEXT_FILE_EXTS.update({
    "txt": True, "log": True, "csv": True, "tsv": True, "tex": True,
})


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


def _file_tree_icon(name):
    lower = name.lower()
    if (lower.endswith(".html") or lower.endswith(".htm") or
            lower.endswith(".vue") or lower.endswith(".svelte")):
        return "icon_html.svg"
    if (lower.endswith(".mp3") or lower.endswith(".wav") or
            lower.endswith(".ogg") or lower.endswith(".flac") or
            lower.endswith(".m4a")):
        return "icon_voice.svg"
    return "icon_file.svg"


def _truncate_text(text, limit):
    value = str(text)
    if limit <= 0 or len(value) <= limit:
        return value
    if limit <= 3:
        return value[:limit]
    return value[:limit - 3] + "..."


def _highlight_config_path():
    return os.path.join(_theme_data_dir(), "highlight.json")


def _project_settings_path():
    return os.path.join(model_store.data_dir(), "projects.json")


def _project_paths(paths, require_existing):
    unique = []
    seen = {}
    if isinstance(paths, list):
        for path in paths:
            if not isinstance(path, str) or not path or "\x00" in path:
                continue
            if require_existing and not os.path.isdir(path):
                continue
            key = codex_data.project_key(path)
            if key and not seen.get(key):
                seen[key] = True
                unique.append(path)
    return unique


def _load_project_settings():
    data = model_store.read_json_file(_project_settings_path()) or {}
    current = data.get("current", "")
    # 暂时离线的目录保留在配置里，交给 build_projects 判断是否显示。
    return [_project_paths(data.get("paths", []), False),
            current if isinstance(current, str) else ""]


def _theme_data_dir():
    return model_store.data_dir()


def _theme_config_path():
    return os.path.join(_theme_data_dir(), "theme.json")


def _themes_dir():
    return os.path.join(_theme_data_dir(), "themes")


# 内置主题：主题文件只需给出相对基础主题的差异部分。
# 可用配色键：editor_background（编辑区底色）+ token 颜色
# （plain/keyword/type/function/string/number/comment/operator/punctuation/
# property/tag/attribute/variable/constant/preprocessor/decorator/builtin）
# + 编辑器颜色（line_number/active_line_number/active_line/gutter/selection/
# caret/scroll_track/scroll_thumb）。
BUILTIN_THEMES = {
    "vscode-light": {
        "name": "VS Code Light+",
        "type": "light",
        "colors": {
            "editor_background": "#FFFFFF",
            "plain": "#1F2328",
            "keyword": "#0000FF",
            "type": "#267F99",
            "function": "#795E26",
            "string": "#A31515",
            "number": "#098658",
            "comment": "#008000",
            "operator": "#1F2328",
            "punctuation": "#1F2328",
            "property": "#0451A5",
            "tag": "#800000",
            "attribute": "#E50000",
            "variable": "#001080",
            "constant": "#0070C1",
            "preprocessor": "#AF00DB",
            "decorator": "#795E26",
            "builtin": "#795E26",
            "line_number": "#237893",
            "active_line_number": "#0B216F",
            "active_line": "#F7F7F7",
            "gutter": "#FFFFFF",
            "selection": "#ADD6FF",
            "caret": "#1F2328",
            "scroll_track": "#F7F7F7",
            "scroll_thumb": "#C8C8C8",
        },
    },
    "vscode-dark": {
        "name": "VS Code Dark+",
        "type": "dark",
        "colors": {
            "editor_background": "#1E1E1E",
            "plain": "#D4D4D4",
            "keyword": "#569CD6",
            "type": "#4EC9B0",
            "function": "#DCDCAA",
            "string": "#CE9178",
            "number": "#B5CEA8",
            "comment": "#6A9955",
            "operator": "#D4D4D4",
            "punctuation": "#D4D4D4",
            "property": "#9CDCFE",
            "tag": "#569CD6",
            "attribute": "#9CDCFE",
            "variable": "#9CDCFE",
            "constant": "#4FC1FF",
            "preprocessor": "#C586C0",
            "decorator": "#DCDCAA",
            "builtin": "#DCDCAA",
            "line_number": "#858585",
            "active_line_number": "#C6C6C6",
            "active_line": "#282828",
            "gutter": "#1E1E1E",
            "selection": "#264F78",
            "caret": "#AEAFAD",
            "scroll_track": "#1E1E1E",
            "scroll_thumb": "#424242",
        },
    },
    "monokai": {
        "name": "Monokai",
        "type": "dark",
        "colors": {
            "editor_background": "#272822",
            "plain": "#F8F8F2",
            "keyword": "#F92672",
            "type": "#66D9EF",
            "function": "#A6E22E",
            "string": "#E6DB74",
            "number": "#AE81FF",
            "comment": "#75715E",
            "operator": "#F8F8F2",
            "punctuation": "#F8F8F2",
            "property": "#66D9EF",
            "tag": "#F92672",
            "attribute": "#A6E22E",
            "variable": "#F8F8F2",
            "constant": "#AE81FF",
            "preprocessor": "#75715E",
            "decorator": "#A6E22E",
            "builtin": "#66D9EF",
            "line_number": "#7E7D76",
            "active_line_number": "#F8F8F2",
            "active_line": "#3E3D32",
            "gutter": "#272822",
            "selection": "#49483E",
            "caret": "#F8F8F0",
            "scroll_track": "#272822",
            "scroll_thumb": "#555549",
        },
    },
    "solarized-light": {
        "name": "Solarized Light",
        "type": "light",
        "colors": {
            "editor_background": "#FDF6E3",
            "plain": "#657B83",
            "keyword": "#859900",
            "type": "#B58900",
            "function": "#268BD2",
            "string": "#2AA198",
            "number": "#D33682",
            "comment": "#93A1A1",
            "operator": "#859900",
            "punctuation": "#657B83",
            "property": "#268BD2",
            "tag": "#268BD2",
            "attribute": "#B58900",
            "variable": "#268BD2",
            "constant": "#CB4B16",
            "preprocessor": "#CB4B16",
            "decorator": "#CB4B16",
            "builtin": "#B58900",
            "line_number": "#93A1A1",
            "active_line_number": "#586E75",
            "active_line": "#EEE8D5",
            "gutter": "#FDF6E3",
            "selection": "#DFCA88",
            "caret": "#586E75",
            "scroll_track": "#FDF6E3",
            "scroll_thumb": "#93A1A1",
        },
    },
}

_THEME_COLOR_KEY_LIST = (
    "plain", "keyword", "type", "function", "string", "number", "comment",
    "operator", "punctuation", "property", "tag", "attribute", "variable",
    "constant", "preprocessor", "decorator", "builtin", "line_number",
    "active_line_number", "active_line", "gutter", "selection", "caret",
    "scroll_track", "scroll_thumb",
)

_THEME_COLOR_ALIASES = {
    "editor.background": "editor_background",
    "editor.foreground": "plain",
    "editor_foreground": "plain",
    "editor.line_number": "line_number",
    "editor.linenumber": "line_number",
    "editor.active_line_number": "active_line_number",
    "editor.activenumber": "active_line_number",
    "editor.active_line": "active_line",
    "editor.activeline": "active_line",
    "editor.selection": "selection",
    "editor.selectionbackground": "selection",
    "editor.caret": "caret",
    "editorcursor.foreground": "caret",
    "editor.gutter": "gutter",
    "editor.scroll_track": "scroll_track",
    "editor.scrolltrack": "scroll_track",
    "editor.scroll_thumb": "scroll_thumb",
    "editor.scrollthumb": "scroll_thumb",
    "operators": "operator",
    "line_highlight": "active_line",
    "text": "plain",
}


def _normalize_theme_colors(colors):
    out = {}
    if not isinstance(colors, dict):
        return out
    for raw_key in colors:
        key = str(raw_key).strip().lower()
        if key.startswith("token."):
            key = key[6:]
        elif key.startswith("editor."):
            key = "editor_" + key[7:]
        elif key.startswith("editor_") and key != "editor_background":
            short = key[7:]
            if short in _THEME_COLOR_KEY_LIST:
                key = short
        if key in _THEME_COLOR_ALIASES:
            key = _THEME_COLOR_ALIASES[key]
        value = colors[raw_key]
        if key == "editor_background" or key in _THEME_COLOR_KEY_LIST:
            if isinstance(value, str) and value.strip() != "":
                out[key] = value.strip()
    return out


def _clone_languages(languages):
    out = {}
    if not isinstance(languages, dict):
        return out
    for name in languages:
        rules = languages[name]
        if not isinstance(rules, dict):
            continue
        copied = {}
        for key in rules:
            value = rules[key]
            if key == "colors" and isinstance(value, dict):
                copied[key] = dict(value)
            elif isinstance(value, list):
                copied[key] = list(value)
            else:
                copied[key] = value
        out[name] = copied
    return out


def _merge_theme(base, override):
    result = {
        "name": base.get("name", "Custom"),
        "type": base.get("type", "light"),
        "colors": dict(base.get("colors", {})),
        "languages": _clone_languages(base.get("languages", None)),
    }
    if not isinstance(override, dict):
        return result
    if isinstance(override.get("name", None), str):
        result["name"] = override["name"]
    if isinstance(override.get("type", None), str):
        result["type"] = override["type"]
    colors = _normalize_theme_colors(override.get("colors", None))
    if colors:
        result["colors"].update(colors)
        if "editor_background" in colors and "gutter" not in colors:
            result["colors"]["gutter"] = colors["editor_background"]
    languages = override.get("languages", None)
    if isinstance(languages, dict):
        for name in languages:
            rules = languages[name]
            if not isinstance(rules, dict):
                continue
            current = result["languages"].get(name, None)
            if current is None:
                current = {}
                result["languages"][name] = current
            for key in rules:
                value = rules[key]
                if key == "colors" and isinstance(value, dict):
                    target = current.get("colors", None)
                    if not isinstance(target, dict):
                        target = {}
                        current["colors"] = target
                    for ckey in value:
                        target[ckey] = value[ckey]
                elif isinstance(value, list):
                    current[key] = list(value)
                else:
                    current[key] = value
    return result


def _read_json_file(path):
    if not os.path.isfile(path):
        return None
    text = ""
    try:
        with fs.open(path, "r", "utf-8") as handle:
            text = handle.read()
    except Exception:
        return None
    if not isinstance(text, str) or text.strip() == "":
        return None
    try:
        data = json.loads(text)
    except Exception:
        return None
    if isinstance(data, dict):
        return data
    return None


def _find_theme(name):
    if not isinstance(name, str) or name.strip() == "":
        return None
    key = name.strip()
    low = key.lower()
    candidates = [key]
    if low.endswith(".json"):
        candidates.append(os.path.join(_themes_dir(), key))
    else:
        candidates.append(key + ".json")
        candidates.append(os.path.join(_themes_dir(), key + ".json"))
    for path in candidates:
        data = _read_json_file(path)
        if data is not None:
            return data
    if low in BUILTIN_THEMES:
        return BUILTIN_THEMES[low]
    return None


def _builtin_theme_copy(key):
    source = BUILTIN_THEMES.get(key, None)
    if not isinstance(source, dict):
        source = BUILTIN_THEMES["vscode-light"]
    return {
        "name": source.get("name", key),
        "type": source.get("type", "light"),
        "colors": dict(source.get("colors", {})),
        "languages": _clone_languages(source.get("languages", None)),
    }


def _build_theme(data, depth):
    if isinstance(data, dict) and not isinstance(data.get("colors", None), dict):
        legacy = data.get("highlight_colors", None)
        if isinstance(legacy, dict):
            data = dict(data)
            data["colors"] = legacy
    base = _builtin_theme_copy("vscode-light")
    if depth < 8 and isinstance(data, dict):
        parent_name = data.get("extends", None)
        if isinstance(parent_name, str) and parent_name.strip() != "":
            parent = _find_theme(parent_name)
            if parent is not None:
                base = _build_theme(parent, depth + 1)
    return _merge_theme(base, data)


def _load_theme_config():
    data = _read_json_file(_theme_config_path())
    if data is None:
        data = _read_json_file(_highlight_config_path())
    if data is None:
        return _builtin_theme_copy("vscode-light")
    ref = data.get("theme", None)
    if isinstance(ref, str) and ref.strip() != "":
        target = _find_theme(ref)
        if target is None:
            return _builtin_theme_copy("vscode-light")
        base = _build_theme(target, 0)
        inline = {}
        for key in ("name", "type", "colors", "languages"):
            value = data.get(key, None)
            if value is not None:
                inline[key] = value
        return _merge_theme(base, inline)
    if isinstance(ref, dict):
        base = _build_theme(ref, 0)
        inline = {}
        for key in ("name", "type", "colors", "languages"):
            value = data.get(key, None)
            if value is not None:
                inline[key] = value
        return _merge_theme(base, inline)
    return _build_theme(data, 0)


_REGEX_SPECIAL = "\\.^$|?*+()[]{}"


def _regex_escape(text):
    out = []
    for ch in str(text):
        if ch in _REGEX_SPECIAL:
            out.append("\\")
        out.append(ch)
    return "".join(out)


def _as_text_list(value):
    if isinstance(value, str):
        return [value]
    out = []
    if isinstance(value, list):
        for item in value:
            if isinstance(item, str):
                out.append(item)
    return out


def _theme_language_config(rules):
    """把主题里的语言覆盖项转成 CodeEditor 的配置接口格式（rules 正则列表）。"""
    out = {}
    for key in ("base", "case_insensitive", "font_size", "bold",
                "line_height", "line_numbers", "read_only", "highlight"):
        if key in rules:
            out[key] = rules[key]
    colors = rules.get("colors", None)
    if isinstance(colors, dict):
        out["colors"] = dict(colors)
    out_rules = []
    raw_rules = rules.get("rules", None)
    if isinstance(raw_rules, list):
        for item in raw_rules:
            if isinstance(item, dict):
                out_rules.append(dict(item))
    for field, kind in (("keywords", "keyword"), ("types", "type"),
                        ("builtins", "builtin"), ("constants", "constant")):
        words = _as_text_list(rules.get(field, None))
        if len(words) > 0:
            parts = []
            for word in words:
                parts.append(_regex_escape(word))
            out_rules.append({
                "type": kind,
                "regex": "\\b(?:" + "|".join(parts) + ")\\b",
            })
    comments = _as_text_list(rules.get("line_comment", None))
    if len(comments) == 0:
        comments = _as_text_list(rules.get("line_comments", None))
    if len(comments) > 0:
        parts = []
        for marker in comments:
            parts.append(_regex_escape(marker) + ".*$")
        out_rules.append({"type": "comment",
                          "regex": "(?:" + "|".join(parts) + ")"})
    blocks = rules.get("block_comment", None)
    if blocks is None:
        blocks = rules.get("block_comments", None)
    if isinstance(blocks, list):
        for item in blocks:
            if isinstance(item, list) and len(item) >= 2:
                start = str(item[0])
                end = str(item[1])
                out_rules.append({"type": "comment",
                                  "regex": _regex_escape(start),
                                  "end": _regex_escape(end)})
            elif isinstance(item, str) and len(blocks) >= 2 and \
                    len(blocks) % 2 == 0:
                continue
        has_pair_list = False
        for item in blocks:
            if isinstance(item, list):
                has_pair_list = True
                break
        if len(blocks) >= 2 and len(blocks) % 2 == 0 and not has_pair_list:
            i = 0
            while i + 1 < len(blocks):
                start = str(blocks[i])
                end = str(blocks[i + 1])
                out_rules.append({"type": "comment",
                                  "regex": _regex_escape(start),
                                  "end": _regex_escape(end)})
                i = i + 2
    for delim in _as_text_list(rules.get("strings", None)):
        if delim == "":
            continue
        d = _regex_escape(delim)
        if len(delim) >= 3:
            out_rules.append({"type": "string", "regex": d, "end": d})
        elif len(delim) == 1:
            out_rules.append({
                "type": "string",
                "regex": d + "(?:\\\\.|[^" + d + "\\\\])*" + d,
            })
    operators = rules.get("operators", None)
    if isinstance(operators, list):
        operator_parts = []
        for item in operators:
            operator_parts.append(str(item))
        operators = "".join(operator_parts)
    if isinstance(operators, str) and operators != "":
        cls = []
        for ch in operators:
            if ch in "\\-]^":
                cls.append("\\")
            cls.append(ch)
        out_rules.append({"type": "operator",
                          "regex": "[" + "".join(cls) + "]+"})
    out_rules.append({
        "type": "number",
        "regex": "\\b(?:0[xX][0-9A-Fa-f]+|\\d+(?:\\.\\d+)?"
                 "(?:[eE][+-]?\\d+)?)\\b",
    })
    out["rules"] = out_rules
    return out


def _file_preview_geometry(width, height):
    right = width - 4
    x = 317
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


MODEL_PROVIDER_ROW_H = 48
MODEL_MODEL_ROW_H = 42


def _model_page_geometry(width, height):
    right = width - 4
    x = 317
    w = right - x
    if w < 280:
        w = 280
    pad = 14
    gap = 10
    inner_w = w - pad * 2
    col_w = (inner_w - gap) // 2
    if col_w < 150:
        col_w = 150
    p_x = x + pad
    m_x = p_x + col_w + gap
    label_y = 88
    btn1_y = 108
    btn2_y = 136
    list_y = 168
    status_y = height - 30
    list_h = status_y - list_y - 6
    if list_h < 60:
        list_h = 60
    provider_buttons = [
        {"key": "import", "text": "导入配置", "x": p_x, "y": btn1_y,
         "w": 64, "h": 24},
        {"key": "provider_add", "text": "+ Provider", "x": p_x + 70,
         "y": btn1_y, "w": col_w - 70, "h": 24},
        {"key": "provider_edit", "text": "编辑", "x": p_x, "y": btn2_y,
         "w": 56, "h": 24},
        {"key": "provider_delete", "text": "删除", "x": p_x + 62,
         "y": btn2_y, "w": 56, "h": 24},
    ]
    model_buttons = [
        {"key": "model_add", "text": "+ 模型", "x": m_x, "y": btn1_y,
         "w": 58, "h": 24},
        {"key": "model_edit", "text": "编辑", "x": m_x + 64, "y": btn1_y,
         "w": 48, "h": 24},
        {"key": "model_delete", "text": "删除", "x": m_x + 118, "y": btn1_y,
         "w": 48, "h": 24},
        {"key": "model_current", "text": "设为当前", "x": m_x, "y": btn2_y,
         "w": 66, "h": 24},
        {"key": "model_test", "text": "测试连接", "x": m_x + 72, "y": btn2_y,
         "w": 76, "h": 24},
    ]
    return {
        "x": x,
        "w": w,
        "p_x": p_x,
        "m_x": m_x,
        "col_w": col_w,
        "label_y": label_y,
        "list_y": list_y,
        "list_h": list_h,
        "status_y": status_y,
        "provider_buttons": provider_buttons,
        "model_buttons": model_buttons,
    }


def _model_modal_geometry(width, height, kind):
    right = width - 4
    area_x = 317
    area_w = right - area_x
    if area_w < 280:
        area_w = 280
    card_w = 460
    if card_w > area_w - 36:
        card_w = area_w - 36
    if card_w < 240:
        card_w = 240
    confirm = kind == "confirm_provider" or kind == "confirm_model"
    card_h = 166
    if not confirm:
        card_h = 274 if kind == "provider" else 216
    area_top = 80
    area_bottom = height - 4
    card_x = area_x + (area_w - card_w) // 2
    card_y = area_top + (area_bottom - area_top - card_h) // 2
    if card_y < 88:
        card_y = 88
    input_x = card_x + 24
    input_w = card_w - 48
    input1_y = card_y + 60
    input2_y = card_y + 116
    input3_y = card_y + 172
    button_y = card_y + card_h - 48
    button_w = 86
    button_h = 30
    confirm_x = card_x + card_w - 24 - button_w
    cancel_x = confirm_x - 8 - button_w
    return {
        "area_x": area_x,
        "area_top": area_top,
        "area_w": area_w,
        "area_h": area_bottom - area_top,
        "card_x": card_x,
        "card_y": card_y,
        "card_w": card_w,
        "card_h": card_h,
        "input_x": input_x,
        "input_w": input_w,
        "input_h": 30,
        "input1_y": input1_y,
        "input2_y": input2_y,
        "input3_y": input3_y,
        "button_y": button_y,
        "button_w": button_w,
        "button_h": button_h,
        "cancel_x": cancel_x,
        "confirm_x": confirm_x,
        "confirm": confirm,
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


def _file_preview_state(node, mode, geo):
    supported = _is_text_name(node["name"])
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

def _clamp(value, low, high):
    if value < low:
        return low
    if value > high:
        return high
    return value


def _char_width(ch, size):
    code = ord(ch)
    if code >= 0x2E80:
        return float(size)
    if ch == " ":
        return size * 0.32
    if ch in "ilI.,:;'|!":
        return size * 0.30
    if ch in "mwMW@#":
        return size * 0.86
    if code >= 65 and code <= 90:
        return size * 0.64
    return size * 0.56


def _text_width(text, size):
    total = 0.0
    for ch in text:
        total += _char_width(ch, size)
    return total


def _in_rect(x, y, rx, ry, rw, rh):
    return x >= rx and x < rx + rw and y >= ry and y < ry + rh


def _input_top(height):
    return height - 164


def _input_width(width):
    iw = width - 336
    if iw < 200:
        iw = 200
    return iw


def _send_x(width):
    return 324 + _input_width(width) - 60


def _nav_items():
    return [
        ("nav_file", 3, 94, 54, 36),
        ("nav_chat", 3, 142, 54, 36),
        ("nav_model", 3, 190, 54, 36),
    ]


def _nav_hit(x, y):
    items = _nav_items()
    for item in items:
        if _in_rect(x, y, item[1], item[2], item[3], item[4]):
            return item[0]
    return ""


def _tool_items(input_top, send_x):
    ix = 324
    iy = input_top
    return [
        ("smile", ix + 5, iy + 113, 34, 34),
        ("cube", ix + 42, iy + 113, 34, 34),
        ("folder", ix + 77, iy + 114, 34, 34),
        ("scissors", ix + 114, iy + 112, 46, 36),
        ("mic", ix + 164, iy + 113, 32, 34),
        ("voice", send_x - 42, iy + 113, 36, 34),
    ]


def _tool_hit(x, y, input_top, send_x):
    items = _tool_items(input_top, send_x)
    for item in items:
        if _in_rect(x, y, item[1], item[2], item[3], item[4]):
            return item[0]
    return ""


def _chat_formats(end):
    # 每条消息独立解析，流式回复里还没写完的代码围栏不能吞掉后面的状态。
    formats = []
    for role in ["user", "attachments", "assistant", "output", "fold",
                 "trace", "entries", "status", "detail"]:
        rule = {
            "name": role, "scope": "block", "group": 1,
            "regex": "^:::" + role + "\\n([\\s\\S]*?)\\n" + end + "$",
            "markdown": "block", "pad_x": 0, "pad_y": 0,
            "margin_top": 0, "margin_bottom": 17,
        }
        if role in ["user", "attachments"]:
            rule["align"] = "right"
            rule["width"] = "fit"
            rule["max_width_percent"] = 70
        if role == "attachments":
            rule["markdown"] = True
            rule["margin_bottom"] = 6
        elif role == "user":
            rule["bg"] = CHAT_USER_BG
            rule["border_radius"] = 20
            rule["pad_x"] = 16
            rule["pad_y"] = 9
            rule["margin_bottom"] = 24
        elif role == "output":
            rule["markdown"] = False
            rule["trailing_link"] = True
            rule["font_size"] = 14
            rule["bold"] = True
            rule["color"] = CHAT_TEXT
            rule["border_color"] = "#E6E9ED"
            rule["border_width"] = 1
            rule["border_radius"] = 16
            rule["pad_x"] = 16
            rule["pad_y"] = 14
        elif role == "fold" or role == "trace":
            rule["markdown"] = True
            rule["font_size"] = 13
            rule["color"] = CHAT_HINT
            rule["margin_bottom"] = 14
        elif role == "entries":
            rule["pad_x"] = 7
            rule["margin_bottom"] = 16
        elif role == "status" or role == "detail":
            rule["markdown"] = False
            rule["font_size"] = 12 if role == "status" else 11
            rule["color"] = PRIMARY if role == "status" else TEXT_MUTED
            rule["margin_bottom"] = 2
        formats.append(rule)
    # 只给活动链接着灰色，普通链接沿用预览的主题色。
    formats.append({"name": "activity_link", "scope": "inline",
                    "regex": "⟦(.+?)⟧", "group": 1, "color": CHAT_HINT})
    formats.append({"name": "tool_link", "scope": "inline",
                    "regex": "⟪(.+?)⟫", "group": 1, "color": CHAT_TEXT})
    return formats


def _elapsed_text(ms):
    if ms < 1000:
        return "不到 1 秒"
    seconds = ms // 1000
    minutes = seconds // 60
    if minutes == 0:
        return str(seconds) + " 秒"
    result = str(minutes) + " 分"
    if seconds % 60 != 0:
        result += " " + str(seconds % 60) + " 秒"
    return result


def _has_activity(steps):
    # 开始通知可能早于首段文字，空摘要和空进度不显示展开箭头。
    for step in steps:
        if "text" not in step or step["text"].strip() != "":
            return True
    return False


def _activity_icon(kind):
    return "![ ](icon:" + kind + ")"


def _activity_header(title, icon, target, url, links):
    leading = _activity_icon(icon) + "  " if icon != "" else ""
    if target is None:
        return ":::fold\n" + leading + title
    links[url] = target
    arrow = "down" if target.get("expanded", False) else "right"
    return (":::fold\n[" + leading + "⟦" + title + "⟧ " +
            _activity_icon(arrow) + "](" + url + ")")


def _trace_literal(text, compact=True):
    # 命令和路径可能含有 Markdown 链接、反引号等，始终按原文显示。
    if compact:
        text = codex_data.collapse_text(text, 160)
    for char in "\\[]_*~<>!&`":
        text = text.replace(char, "\\" + char)
    return text


def _group_type(kind):
    if kind in ["files", "command", "tool"]:
        return "operation"
    return kind


def _entry(kind, text, width, target=""):
    # 为图标和缩进留出空间，路径太长时缩略，避免两端对齐把命令拆成疏松的两行。
    remaining = width - 76
    for i in range(min(161, len(text))):
        char = text[i]
        if char > "~":
            remaining -= 14
        elif char in " iIlrtf.,:;/\\-":
            remaining -= 5
        elif char in "mwMW@":
            remaining -= 12
        else:
            remaining -= 8
        if remaining < 0 or i == 160:
            text = text[:i] + "…"
            break
    value = _trace_literal(text, False)
    if target != "":
        if kind == "tool":
            value = "⟪" + value + "⟫"
        value = "[" + value + "](" + target + ")"
    return "![ ](entry:" + kind + ")  " + value


def _command_entry(step, prefix, width, url, links):
    command = step["label"]
    # 列表中只占一行，展开后保留脚本的空行、缩进和 Markdown 特殊字符。
    first = command.split("\n")[0]
    entry = _entry("command", prefix + first, width)
    if "\n" not in command and not entry.endswith("…"):
        return entry
    entry = _entry("command", prefix + first, width - 52)
    if not entry.endswith("…"):
        entry += "…"
    links[url] = step
    if not step.get("command_expanded", False):
        return entry + "  [展开](" + url + ")"
    return entry + "  [收起](" + url + ")" + _literal_block(command)


def _literal_block(value):
    fence = "```"
    while fence in value:
        fence += "`"
    return "\n\n" + fence + "\n" + value + "\n" + fence + "\n"


def _tool_name(step):
    server = step.get("server", "")
    name = step.get("label", "")
    if server and name.lower().startswith(server.lower() + "_"):
        name = name[len(server) + 1:]
    return (server + " " + name).strip() or "工具"


def _tool_entry(step, prefix, width, url, links):
    label = prefix + _tool_name(step)
    if not (step.get("script") or step.get("query") or step.get("output")):
        return _entry("tool", label, width)
    links[url] = step
    opened = step.get("tool_expanded", False)
    arrow = "down" if opened else "right"
    entry = _entry("tool", label, width - 24, url) + "  [" + _activity_icon(arrow) + "](" + url + ")"
    if not opened:
        return entry
    for key in ["query", "script", "output"]:
        value = step.get(key, "")
        if not value:
            continue
        title = "查询" if key == "query" else ("脚本" if key == "script" else "返回文本")
        if key == "output" and (len(value) > 1600 or value.count("\n") > 16):
            full = step.get("output_expanded", False)
            target = url + "/output"
            links[target] = step
            title += "  [" + ("收起全文" if full else "显示全文") + "](" + target + ")"
            if not full:
                value = "\n".join(value[:1600].split("\n")[:16]) + "\n…"
        entry += "\n\n> " + title + _literal_block(value)
    return entry


def _thumbnail(images, kind, name, source):
    alias = kind + ":" + str(len(images))
    images[alias] = source
    return "[![" + name + "](" + alias + ")](" + alias + ")"


def _group_parts(parts, steps, url, links, images, width):
    counts = {}
    files = []
    details = []
    thumbnails = []
    expanded = steps[0].get("expanded", False)
    for step in steps:
        kind = step["kind"]
        if kind == "files" and step.get("paths"):
            for path in step["paths"]:
                if path not in files:
                    files.append(path)
                    if expanded:
                        target = url + "/file/" + str(len(files))
                        links[target] = {"kind": "file", "path": path}
                        details.append(_entry(kind, path, width, target))
            continue
        key = "tool:" + step.get("server", "") if kind == "tool" else kind
        counts[key] = counts.get(key, 0) + 1
        if not expanded:
            continue
        if kind == "image" and step.get("path"):
            path = step["path"].replace("\\", "/")
            name = path.split("/")[-1].replace("[", "(").replace("]", ")")
            thumbnails.append(_thumbnail(images, "preview", codex_data.collapse_text(name, 60), path))
            continue
        label = step.get("label", "")
        if label != "" or (kind == "tool" and (step.get("script") or step.get("query") or step.get("output"))):
            prefix = ""
            ms = step.get("duration_ms", None)
            if kind == "command":
                prefix = "已运行 "
                if ms is not None:
                    prefix = "已在 " + str(max(1, (ms + 500) // 1000)) + "s 内运行 "
            if step.get("failed"):
                prefix = "执行失败 "
            if kind == "command":
                target = url + "/command/" + str(len(details))
                details.append(_command_entry(step, prefix, width, target, links))
            elif kind == "tool":
                target = url + "/tool/" + str(len(details))
                details.append(_tool_entry(step, prefix, width, target, links))
            else:
                details.append(_entry(kind, prefix + label, width))

    title = []
    icon = steps[0]["kind"]
    if len(files) > 0 or "files" in counts:
        icon = "files"
        title.append("已编辑 " + str(len(files) + counts.get("files", 0)) + " 个文件")
    for key in counts:
        count = str(counts[key])
        if key == "command":
            title.append("已运行 " + count + " 条命令")
        elif key == "image":
            title.append("已查看 " + count + " 张图像")
        elif key == "search":
            title.append("已搜索 " + count + " 次")
        elif key == "tool:":
            title.append("已调用 " + count + " 次工具")
        elif key.startswith("tool:"):
            icon = "tool"
            label = "已使用 " + _trace_literal(key[5:]) + " 集成"
            if count != "1":
                label += " " + count + " 次"
            title.append(label)
    target = None
    if steps[0]["kind"] == "tool" and len(counts) == 1 and not files:
        name = _tool_name(steps[0])
        if _all_same_tool(steps, name):
            title = [_trace_literal(name) + " · " + str(len(steps)) + " 次调用"]
    for step in steps:
        if (step.get("label") or step.get("path") or step.get("paths") or
                step.get("script") or step.get("query") or step.get("output")):
            target = steps[0]
            break
    parts.append(_activity_header("  ".join(title), icon, target, url, links))
    if len(thumbnails) > 0:
        details.append("  ".join(thumbnails))
    if len(details) > 0:
        parts.append(":::entries\n> " + "\n> ".join(details))


def _all_same_tool(steps, name):
    for step in steps:
        if step["kind"] != "tool" or _tool_name(step) != name:
            return False
    return True


def _activity_parts(parts, activity, links, running, url, images, width):
    steps = activity.get("steps", [])
    ms = activity.get("duration_ms", None)
    title = "正在思考" if running else "思考过程"
    if ms is not None:
        title = "用时 " + _elapsed_text(ms)
    if not _has_activity(steps):
        if ms is not None or running:
            parts.append(":::fold\n" + title)
        return
    parts.append(_activity_header(title, "", activity, url, links))
    if not activity.get("expanded", False):
        return

    # 同一回合的查看记录合成一个图库，放在首次查看的位置。其他操作按相邻分组。
    gallery = []
    for step in steps:
        if step["kind"] == "image":
            gallery.append(step)
    i = 0
    while i < len(steps):
        step = steps[i]
        kind = step["kind"]
        if kind in ["progress", "summary"]:
            if step["text"].strip() != "":
                role = "assistant" if kind == "progress" else "trace"
                parts.append(":::" + role + "\n" + step["text"])
            i += 1
        elif kind == "choice":
            parts.append(":::trace\n已选择 " + _trace_literal(step["text"]))
            i += 1
        elif kind == "image":
            if len(gallery) > 0:
                _group_parts(parts, gallery, url + "/images", links, images, width)
                gallery = []
            i += 1
        elif kind == "compact":
            parts.append(_activity_header("上下文已自动压缩", kind, None, "", links))
            i += 1
        else:
            j = i + 1
            while j < len(steps) and _group_type(steps[j]["kind"]) == _group_type(kind):
                j += 1
            _group_parts(parts, steps[i:j], url + "/" + str(i), links, images, width)
            i = j


def _entry_icons():
    resources = {
        "command": "images/activity_command.svg",
        "files": "images/activity_files.svg",
        "image": "images/activity_image.svg",
        "search": "images/activity_search.svg",
        "compact": "images/activity_compact.svg",
        "tool": "images/activity_tool.svg",
        "down": "images/activity_down.svg",
        "right": "images/activity_right.svg",
    }
    icons = {}
    for name in resources:
        picture = ui.icon(resources[name])
        icons["icon:" + name] = {"image": picture, "tint": CHAT_HINT}
        if name in ["command", "files", "tool", "search"]:
            icons["entry:" + name] = {"image": picture, "width": 14, "height": 14,
                                     "margin_y": 10, "tint": CHAT_HINT}
    return icons


def _decode_file_url(text):
    # 只解码路径。网址交给默认浏览器，不能把其中的 %26 等提前还原成分隔符。
    if "%" not in text:
        return text
    digits = "0123456789abcdef"
    result = []
    i = 0
    while i < len(text):
        encoded = []
        while i + 2 < len(text) and text[i] == "%":
            a = digits.find(text[i + 1].lower())
            b = digits.find(text[i + 2].lower())
            if a < 0 or b < 0:
                break
            encoded.append(chr(a * 16 + b))
            i += 3
        if encoded:
            try:
                result.append("".join(encoded).encode("latin-1").decode("utf-8"))
            except Exception:
                return ""
        else:
            result.append(text[i])
            i += 1
    return "".join(result)


def _chat_file_path(target, cwd):
    path = target.strip().replace("\\", "/")
    if path.lower().startswith("file:///"):
        path = path[8:]
    elif path.lower().startswith("file://localhost/"):
        path = path[17:]
    elif path.lower().startswith("file:/") and not path.lower().startswith("file://"):
        path = path[6:]
    if path.startswith("//") or "\x00" in path or "\n" in path or "\r" in path:
        return ""
    # Markdown 的行号、页内锚点不属于文件名。保留实际文件名里的井号。
    if "#" in path and not os.path.isfile(os.path.join(cwd, path)):
        path = path.split("#")[0]
    path = _decode_file_url(path).replace("\\", "/")
    if path.startswith("/") and path[2:4] == ":/":
        path = path[1:]
    if not path or path.startswith("//") or "\x00" in path or "\n" in path or "\r" in path:
        return ""
    # 兼容代码引用中的 file.cpp:42 和 file.cpp:42:9。
    for n in range(2):
        tail = path.split(":")[-1]
        if tail == "" or tail == path or not tail.isdigit():
            break
        path = path[:-len(tail) - 1]
    if ":" in path and (path[1:3] != ":/" or ":" in path[2:]):
        return ""
    if not path or path.startswith("#"):
        return ""
    path = os.path.abspath(os.path.join(cwd, path))
    if os.path.isfile(path) or os.path.isdir(path):
        return path
    return ""


def _chat_picture(source, max_edge=320):
    if source.startswith("data:image/"):
        return ui.picture(source, max_edge)
    if source.startswith("file:///"):
        source = _decode_file_url(source[8:])
    if len(source) < 4 or source[1:3] != ":/" or ":" in source[2:]:
        return None
    if source.split(".")[-1].lower() not in ["png", "jpg", "jpeg", "gif", "bmp", "webp"]:
        return None
    if not os.path.isfile(source):
        return None
    size = os.path.getsize(source)
    if size <= 0 or size > 12 * 1024 * 1024:
        return None
    return ui.picture(fs.read_range(source, 0, size), max_edge)


def _chat_images(paths, icons, previous):
    # 仅保留当前文档的缩略图。展开操作记录时，用户附件无需重复解码。
    sources = {}
    for key in icons:
        sources[key] = icons[key]
    loaded = {}
    for alias in paths:
        source = paths[alias]
        if source not in loaded:
            if len(loaded) >= 24:
                continue
            if source in previous:
                loaded[source] = previous[source]
            else:
                try:
                    picture = _chat_picture(source)
                except Exception:
                    picture = None
                loaded[source] = picture
        if loaded[source] is not None:
            sources[alias] = {"image": loaded[source], "width": 109, "height": 80,
                              "margin_y": 3, "border_radius": 10, "border_color": "#DDE0E3"}
    return [sources, loaded]


def _user_attachments(parts, images, attachments, text):
    thumbnails = []
    for i in range(len(attachments)):
        number = str(i + 1)
        source = attachments[i]
        label = "图片 " + number
        if source != "":
            label = _thumbnail(images, "attachment", label, source)
        thumbnails.append(label)
        # 只去掉行首与真实附件一一对应的占位符，保留正文和代码中的图片引用。
        prefix = "[Image #" + number + "]"
        if text == prefix or (text.startswith(prefix) and text[len(prefix)] in " \t\r\n"):
            text = text[len(prefix):].lstrip()
    parts.append(":::attachments\n" + "  ".join(thumbnails))
    return text


def _output_file_path(attributes):
    # 按引号分隔属性，路径可以含空格、中文、等号和右花括号。
    fields = attributes.replace("\\\n", " ").split('"')
    values = {}
    i = 0
    while i + 1 < len(fields):
        key = fields[i].strip().replace(" ", "").replace("\t", "")
        if key.startswith("\\"):
            key = key[1:]
        if not key.endswith("="):
            return ""
        values[key[:-1]] = fields[i + 1]
        i += 2
    if i >= len(fields) or fields[i].strip() or values.get("purpose") != "output":
        return ""
    path = values.get("path", "").replace("\\", "/")
    if not path or path.endswith("/") or "\n" in path or "\x00" in path:
        return ""
    return path


def _assistant_parts(parts, text, links):
    marker = ":codex-file-citation{"
    if marker not in text:
        parts.append(":::assistant\n" + text)
        return
    # 保留代码围栏和行内代码中的原始指令。流式输出未闭合时仍按普通文本显示。
    rows = text.replace("\r\n", "\n").replace("\r", "\n").split("\n")
    body = []
    fence = ""
    i = 0
    while i < len(rows):
        row = rows[i]
        i += 1
        stripped = row.strip()
        if fence:
            if stripped.startswith(fence) and stripped.replace(fence[0], "") == "":
                fence = ""
        elif stripped.startswith("```") or stripped.startswith("~~~"):
            fence = stripped[:3]
            while stripped.startswith(fence + fence[0]):
                fence += fence[0]
        elif marker in row and not row.startswith("    ") and not row.startswith("\t"):
            pos = row.find(marker)
            if row[:pos].count("`") % 2 == 0:
                rest = row[pos + len(marker):]
                stop = i
                # 允许属性间直接换行或用反斜杠续行，避免吞掉后续整段消息。
                while stop < len(rows) and stop < i + 3 and "}" not in rest:
                    rest += "\n" + rows[stop]
                    stop += 1
                end = rest.find("}")
                while end >= 0 and rest[:end].count('"') % 2 != 0:
                    more = rest[end + 1:].find("}")
                    end = end + 1 + more if more >= 0 else -1
                if end >= 0:
                    path = _output_file_path(rest[:end])
                    if path:
                        body.append(row[:pos])
                        prefix = "\n".join(body).rstrip()
                        if prefix:
                            parts.append(":::assistant\n" + prefix)
                        key = "agentclient:output/" + str(len(links))
                        links[key] = {"kind": "file", "path": path}
                        name = path.split("/")[-1]
                        parts.append(":::output\n" + name + "\n[打开](" + key + ")")
                        body = []
                        i = stop
                        suffix = rest[end + 1:].lstrip()
                        if suffix:
                            rows[stop - 1] = suffix
                            i -= 1
                        continue
        body.append(row)
    tail = "\n".join(body)
    if tail.strip():
        parts.append(":::assistant\n" + tail)


def _chat_document(messages, pending_text, live_items, status_text, status_detail,
                   run, links, images=None, width=736):
    if images is None:
        images = {}
    items = messages[:]
    if pending_text != "":
        pending = {"role": "user", "text": pending_text}
        if run is not None:
            activity = run["activity"]
            thinking = run.get("status") in ["thinking", "tool"] and not run.get("cancelled")
            if thinking or len(activity["steps"]) > 0:
                pending["activity"] = activity
                pending["running"] = thinking
            if thinking:
                status_text = ""
                status_detail = ""
        items.append(pending)
    for item in live_items:
        text = str(item.get("text", ""))
        if text.strip() != "":
            items.append({"role": "assistant", "text": text})

    parts = []
    turn = 0
    for item in items:
        role = "user" if item.get("role") == "user" else "assistant"
        text = str(item.get("text", ""))
        if role == "user" and item.get("images"):
            text = _user_attachments(parts, images, item["images"], text)
        if text != "" and role == "assistant":
            _assistant_parts(parts, text, links)
        elif text != "":
            parts.append(":::" + role + "\n" + text)
        if role == "user" and "activity" in item:
            _activity_parts(parts, item["activity"], links, item.get("running", False),
                            "agentclient:activity/" + str(turn), images, width)
            turn += 1
    if status_text != "":
        parts.append(":::status\n" + _truncate_text(status_text, 68))
        if status_detail != "":
            parts.append(":::detail\n" + _truncate_text(status_detail, 108))

    # 只在显示文档中包裹消息。正文中的独立 ::: 行也必须能原样展示。
    end = ":::"
    if len(parts) == 0:
        return ["", end]
    for i in range(len(parts)):
        parts[i] = parts[i].replace("\r\n", "\n").replace("\r", "\n")
    content = "\n".join(parts) + "\n"
    while "\n" + end + "\n" in content:
        end = end + ":"
    return [("\n" + end + "\n").join(parts) + "\n" + end, end]


class AgentClientBase:
    def __init__(self):
        self.win = ui.window("AgentClient")
        self.win.width = _px(WINDOW_W)
        self.win.height = _px(WINDOW_H)
        self.win.min_width = _px(720)
        self.win.min_height = _px(500)
        self.win.center_on_screen = True
        self.win.background = CHROME_BG
        self.win.system_frame = False
        self.win.transparent = True

        app_icon = ui.icon("images/app_icon.png")
        if app_icon is not None:
            self.win.icon = app_icon

        self.icons = {}
        for name in ICON_FILES:
            self.icons[name] = ui.icon("images/" + name)

        self.root = ui.load("layouts/main")
        self.win.set_content(self.root)

        self.surface = self.root.find("surface")
        self.chat_list = self.root.find("chatList")
        self.file_tree = self.root.find("fileTree")
        self.project_info = self.root.find("projectInfo")
        self.project_name = self.root.find("projectName")
        self.project_switch = self.root.find("projectSwitch")
        self.project_add = self.root.find("projectAdd")
        self.project_dialog = None
        self.dropped_projects = []
        self.search_input = self.root.find("searchInput")
        self.composer_input = self.root.find("composerInput")
        self.title_bar = self.root.find("titleBar")
        self.title_min = self.root.find("titleMin")
        self.title_max = self.root.find("titleMax")
        self.title_close = self.root.find("titleClose")
        self.sidebar_drag = self.root.find("sidebarDrag")
        self.nav_chat = self.root.find("navChat")
        self.nav_file = self.root.find("navFile")
        self.nav_model = self.root.find("navModel")
        self.nav_settings = self.root.find("navSettings")
        self.icon_search = self.root.find("iconSearch")
        self.icon_plus = self.root.find("iconPlus")
        self.icon_chat_menu = self.root.find("iconChatMenu")
        self.tool_smile = self.root.find("toolSmile")
        self.tool_cube = self.root.find("toolCube")
        self.tool_folder = self.root.find("toolFolder")
        self.tool_scissors = self.root.find("toolScissors")
        self.tool_mic = self.root.find("toolMic")
        self.tool_voice = self.root.find("toolVoice")
        self.chat_preview = ui.markdown_preview("")
        self.chat_preview.x = _px(317)
        self.chat_preview.y = _px(80)
        self.chat_preview.background = "#FFFFFF"
        self.chat_preview.border_width = 0
        self.chat_preview.font_size = _px(14)
        self.chat_preview.line_height = _px(23)
        self.chat_image_paths = {}
        self.chat_thumbnails = {}
        self.entry_icons = _entry_icons()
        self.chat_preview.image_sources = self.entry_icons
        self.chat_preview.pad_y = _px(18)
        self.chat_preview.selectable = True
        self.chat_preview.selection_color = SELECTION_BG
        self.chat_preview.on_link = self.on_chat_link
        self.chat_preview.on_scroll = self.on_chat_scroll
        self.history_generation = 0
        self.history_before = 0
        self.history_busy = False
        self.activity_links = {}
        self.chat_document = ""
        self.chat_end = ""
        self.root.add(self.chat_preview)
        self.code_editor = self.root.find("codeEditor")
        self.code_editor.visible = False
        self.code_editor.background = "transparent"
        self.code_editor.border_width = 0
        # git 修改对比：有未提交改动时自动替换右侧预览。
        self.diff_view = ui.diff_view("", "", "plaintext")
        self.diff_view.visible = False
        self.diff_view.background = "transparent"
        self.diff_view.border_width = 0
        self.root.add(self.diff_view)
        self.project_menu = ui.load("layouts/project_menu")
        self.project_menu.on_click = self.close_project_menu
        self.project_popup = self.project_menu.find("projectPopup")
        self.project_list = self.project_menu.find("projectList")
        self.project_list.row_factory = self.make_project_row
        self.project_list.on_bind = self.bind_project_row
        self.project_list.on_select = self.on_project_select
        self.project_list.on_activate = self.on_project_select
        self.root.add(self.project_menu)
        self.picture_panel = ui.view()
        self.picture_panel.visible = False
        self.picture_panel.y = _px(32)
        self.picture_panel.background = "#FFFFFF"
        self.photo = ui.photo()
        self.photo.y = _px(46)
        self.photo.interactive = True
        self.photo.zoom_badge = True
        self.picture_panel.add(self.photo)
        self.photo_fit = self._picture_button("适应窗口")
        self.photo_actual = self._picture_button("原始大小")
        self.photo_close = self._picture_button("关闭  Esc")
        self.photo_fit.on_click = self.on_photo_fit
        self.photo_actual.on_click = self.on_photo_actual
        self.photo_close.on_click = self.close_picture
        self.picture_panel.on_click = self.on_picture_background
        self.root.add(self.picture_panel)

        self.model_name_input = self.root.find("modelNameInput")
        self.model_base_input = self.root.find("modelBaseInput")
        self.model_key_input = self.root.find("modelKeyInput")
        self.model_model_id_input = self.root.find("modelModelIdInput")
        self.model_model_name_input = self.root.find("modelModelNameInput")
        self.model_inputs = [self.model_name_input, self.model_base_input,
                             self.model_key_input, self.model_model_id_input,
                             self.model_model_name_input]
        for control in self.model_inputs:
            control.visible = False

        self.home = os.path.expanduser("~")
        self.codex_home = codex_data.default_codex_home()
        self.temp_root = codex_data.default_temp_dir()
        self.codex = codex_data.CodexClient(self.codex_home, self.temp_root)
        self.codex.set_listener(self._on_codex_run_event)
        self.codex.cleanup_stale()
        self.model_store = model_store.load_store()

        try:
            self.all_sessions = self.codex.scan_sessions()
        except Exception:
            self.all_sessions = []
        self.added_paths, last_project = _load_project_settings()
        self.projects = self._collect_projects()
        if not self.projects:
            self.projects = self._fallback_projects("")
        self.project_index = max(0, self._find_project_index(last_project))
        self.project = self.projects[self.project_index]
        self.file_model = codex_data.FileTreeModel(self.project.get("path", ""))
        # 启动即建立常驻 Codex 连接，后续聊天复用同一进程。
        try:
            self.codex.start_connection(
                model_store.current_choice(self.model_store),
                self.project.get("path", ""))
        except Exception:
            pass

        self.project_drafts = {}
        self.sessions = codex_data.project_sessions(self.all_sessions, self.project["path"])
        self.current = 0 if len(self.sessions) > 0 else -1
        self.new_session = len(self.sessions) == 0
        self.current_session = None
        if self.current >= 0:
            self.current_session = self.sessions[self.current]
        self.messages = []
        self.pending_text = ""
        self.live_items = []
        self.run_status_text = ""
        self.run_status_detail = ""
        if self.current_session is not None:
            self._load_current_messages()

        self.nav_mode = "chat"
        self.search_text = ""
        self.query = ""
        self.filtered = list(range(len(self.sessions)))
        self.composer_text = ""
        self.composer_active = False
        self.hover = ""
        self.toast = ""
        self.toast_until = 0.0
        self.current_file = None
        self.file_mode = "auto"
        self.file_scroll = 0
        self.editor_key = ""
        self.editor_background = "#FFFFFF"
        self.editor_theme = {}
        self.file_generation = 0
        self.file_read_inflight = 0
        self.file_read_polling = False
        self.active_run = None
        self.closing = False

        self.model_selected_provider = -1
        self.model_selected_model = -1
        self.model_provider_scroll = 0
        self.model_model_scroll = 0
        self.model_modal = ""
        self.model_modal_action = ""
        self.model_modal_error = ""
        self.model_edit_provider_id = ""
        self.model_edit_model_id = ""
        self.model_test_run = None
        self.model_test_state = ""
        self.model_test_message = ""
        self.model_test_started = 0.0
        self._sync_model_selection()

        self.chat_list.row_factory = self.make_list_row
        self.chat_list.count_source = self.list_count
        self.chat_list.item_source = self.list_item
        self.chat_list.on_bind = self.bind_list_row
        self.chat_list.on_select = self.on_list_select
        self.chat_list.selected = -1

        self.file_tree.row_factory = self.make_file_tree_row
        self.file_tree.on_bind = self.bind_file_tree_row
        self.file_tree.on_select = self.on_file_tree_select
        self.file_tree.on_expand = self.on_file_tree_expand
        self.file_tree.dir_suffix = "/"
        # 点击目录行即选中并折叠/展开；点击箭头只折叠/展开，符合资源管理器习惯。
        self.file_tree.toggle_on_press = True
        self.file_tree.items = self.file_model.items
        self.file_tree.expanded = False
        self.file_tree.visible = False
        self.project_name.text = self.project["name"]

        self.surface.on_paint = self.paint_surface
        self.surface.on_click = self.on_surface_click
        self.surface.on_mouse_move = self.on_surface_move
        self.surface.on_mouse_leave = self.on_surface_leave
        self.surface.on_wheel = self.on_any_wheel
        self.root.on_wheel = self.on_any_wheel
        self.search_input.on_input = self.on_search_input
        self.composer_input.on_input = self.on_composer_input
        self.composer_input.on_submit = self.on_composer_submit
        self.composer_input.cue = "输入消息，Enter 发送"
        self.nav_chat.on_click = self.on_nav_chat
        self.nav_file.on_click = self.on_nav_file
        self.nav_model.on_click = self.on_nav_model
        self.nav_settings.on_click = self.on_nav_settings
        self.project_switch.on_click = self.on_project_switch
        self.project_add.on_click = self.on_project_add
        for control in self.model_inputs:
            control.on_submit = self.on_model_input_submit
        self.win.close = self.on_close
        self.win.resize = self.on_resize
        self.win.key = self.on_window_key
        self.win.drop = self.on_project_drop

        self._load_highlight_config()
        self._scale_controls()
        size = self.design_client_size()
        self._sync_model_inputs(size[0], size[1])

    def design_client_px(self):
        size = self.win.client_size()
        dpi = self.win.dpi()
        if dpi <= 0:
            dpi = 96
        if size is not None and size[0] > 0 and size[1] > 0:
            return [int(size[0] * 96.0 / dpi + 0.5),
                    int(size[1] * 96.0 / dpi + 0.5)]
        return [_px(WINDOW_W), _px(WINDOW_H)]

    def design_client_size(self):
        dw, dh = self.design_client_px()
        return [int(dw / UI_SCALE + 0.5), int(dh / UI_SCALE + 0.5)]

    def design_pos(self, ev):
        dpi = self.win.dpi()
        if dpi <= 0:
            dpi = 96
        x = int(ev[0] * 96.0 / dpi / UI_SCALE + 0.5)
        y = int(ev[1] * 96.0 / dpi / UI_SCALE + 0.5)
        return [x, y]

    def _load_current_messages(self):
        self._reset_history()
        self.messages = []
        if self.current_session is None:
            return
        path = self.current_session.get("path", "")
        if path != "":
            try:
                self.messages, self.history_before = codex_data.load_session_page(path)
            except Exception:
                self.messages = []
        latest = ""
        for i in range(len(self.messages) - 1, -1, -1):
            item = self.messages[i]
            if item.get("role", "") == "user":
                latest = codex_data.collapse_text(item.get("text", ""), 120)
                break
        if latest != "":
            self.current_session["preview"] = latest
            title = self.current_session.get("title", "")
            if title == "" or title == "Codex 会话":
                self.current_session["title"] = codex_data.collapse_text(latest, 38)

    def _sync_model_selection(self):
        selection = model_store.first_selection(self.model_store)
        self.model_selected_provider = selection[0]
        self.model_selected_model = selection[1]

    def _model_label(self):
        choice = model_store.current_choice(self.model_store)
        if choice is None:
            return "Codex 默认模型"
        provider = choice["provider"]
        model = choice["model"]
        return str(provider.get("name", provider.get("id", ""))) + " / " + str(
            model.get("name", model.get("id", "")))

    def _current_project_cwd(self):
        path = self.project.get("path", "")
        if isinstance(path, str) and path != "" and os.path.isdir(path):
            return path
        if self.current_session is not None:
            cwd = self.current_session.get("cwd", "")
            if isinstance(cwd, str) and cwd != "" and os.path.isdir(cwd):
                return cwd
        if isinstance(self.home, str) and os.path.isdir(self.home):
            return self.home
        return os.path.abspath("")

    def _find_session_index(self, session_id):
        if not isinstance(session_id, str) or session_id == "":
            return -1
        for i in range(len(self.sessions)):
            if self.sessions[i].get("id", "") == session_id:
                return i
        return -1

    def _find_project_index(self, path):
        key = codex_data.project_key(path)
        for i in range(len(self.projects)):
            if codex_data.project_key(self.projects[i]["path"]) == key:
                return i
        return -1

    def _collect_projects(self):
        sources = list(self.all_sessions)
        for path in self.added_paths:
            sources.append({"cwd": path})
        return self.codex.build_projects(sources)

    def _fallback_projects(self, preferred_path):
        fallback = preferred_path
        if (not isinstance(fallback, str) or fallback == "" or
                not os.path.isdir(fallback)):
            fallback = os.path.abspath("")
        name = os.path.basename(fallback)
        if name == "":
            name = fallback
        return [{"name": name, "path": fallback, "updated_at": ""}]

    def _refresh_sessions(self, select_id, preferred_cwd, fallback_new):
        target_path = self.project["path"]
        if not os.path.isdir(target_path):
            target_path = preferred_cwd
        if not select_id and self.current_session is not None:
            select_id = self.current_session["id"]
        try:
            sessions = self.codex.scan_sessions()
            if isinstance(sessions, list):
                self.all_sessions = sessions
            self.projects = self._collect_projects()
        except Exception:
            pass
        if not self.projects:
            self.projects = self._fallback_projects(target_path)
        index = self._find_project_index(target_path)
        if index < 0 and target_path and os.path.isdir(target_path):
            index = len(self.projects)
            self.projects.extend(self._fallback_projects(target_path))
        self._apply_project(max(0, index))
        return self._load_project_sessions(select_id, fallback_new)

    def _load_project_sessions(self, select_id, keep_new):
        self.sessions = codex_data.project_sessions(self.all_sessions, self.project["path"])
        index = self._find_session_index(select_id)
        if index < 0 and not keep_new and self.sessions:
            index = 0
        self.current = index
        self.current_session = self.sessions[index] if index >= 0 else None
        self.new_session = index < 0
        self._load_current_messages()
        self._refresh_filtered()
        return index

    def _new_codex_session(self):
        if (self.active_run is not None and
                not self.active_run.get("finished", False)):
            self.show_toast("Codex 正在运行，请先停止或等待完成")
            return
        self.new_session = True
        self.current = -1
        self.current_session = None
        self._reset_history()
        self.messages = []
        self.pending_text = ""
        self.live_items = []
        self.run_status_text = ""
        self.run_status_detail = ""
        self.hover = ""
        self._clear_composer()
        self.chat_list.selected = -1
        self.chat_list.notify()
        size = self.design_client_size()
        self._sync_chat_preview(size[0], size[1], True)
        self.win.invalidate()
        self.show_toast("已新建会话")

    def _update_session_from_text(self, text):
        if self.current_session is None:
            return
        preview = codex_data.collapse_text(text, 120)
        self.current_session["preview"] = preview
        title = self.current_session.get("title", "")
        if title == "" or title == "Codex 会话":
            self.current_session["title"] = codex_data.collapse_text(text, 38)

    def _scale_controls(self):
        self.chat_list.x = _px(60)
        self.chat_list.y = _px(80)
        self.chat_list.width = _px(256)
        self.chat_list.row_height = _px(56)
        self.chat_list.pad_x = _px(0)

        self.file_tree.x = _px(60)
        self.file_tree.y = _px(80)
        self.file_tree.width = _px(256)
        self.file_tree.row_height = _px(20)
        self.file_tree.pad_x = _px(8)
        self.file_tree.indent = _px(6)
        self.file_tree.font_size = _px(12)

        self.project_switch.x = _px(182)
        self.project_switch.y = _px(40)
        self.project_switch.width = _px(88)
        self.project_switch.height = _px(32)
        self.project_switch.font_size = _px(12)
        self.project_switch.icon_size = _px(10)
        self.project_add.x = _px(276)
        self.project_add.y = _px(40)
        self.project_add.width = _px(32)
        self.project_add.height = _px(32)
        self.project_add.icon_size = _px(20)

        self.search_input.x = _px(100)
        self.search_input.y = _px(43)
        self.search_input.width = _px(162)
        self.search_input.height = _px(26)
        self.search_input.font_size = _px(12)

        self.composer_input.x = _px(337)
        self.composer_input.height = _px(34)
        self.composer_input.font_size = _px(14)

        self.sidebar_drag.x = 0
        self.sidebar_drag.y = _px(32)
        self.sidebar_drag.width = _px(60)

        nav = (
            (self.nav_file, 3, 94, 54, 36, 30),
            (self.nav_chat, 3, 142, 54, 36, 30),
            (self.nav_model, 3, 190, 54, 36, 30),
        )
        for control, x, y, w, h, icon_size in nav:
            control.x = _px(x)
            control.y = _px(y)
            control.width = _px(w)
            control.height = _px(h)
            control.icon_size = _px(icon_size)

        self.nav_settings.x = _px(8)
        self.nav_settings.width = _px(44)
        self.nav_settings.height = _px(32)
        self.nav_settings.icon_size = _px(20)

        self.icon_search.x = _px(82)
        self.icon_search.y = _px(47)
        self.icon_search.width = _px(18)
        self.icon_search.height = _px(18)

        self.icon_plus.x = _px(280)
        self.icon_plus.y = _px(46)
        self.icon_plus.width = _px(22)
        self.icon_plus.height = _px(22)

        for control, x, w, h in (
                (self.tool_smile, 336, 20, 20),
                (self.tool_cube, 373, 20, 20),
                (self.tool_folder, 408, 20, 20),
                (self.tool_scissors, 451, 20, 20),
                (self.tool_mic, 495, 16, 20),
                (self.tool_voice, 974, 20, 20)):
            control.x = _px(x)
            control.width = _px(w)
            control.height = _px(h)

        self.title_bar.height = _px(32)
        for control, w in ((self.title_min, 44), (self.title_max, 44),
                           (self.title_close, 46)):
            control.y = 0
            control.width = _px(w)
            control.height = _px(32)

        for control in self.model_inputs:
            control.font_size = _px(13)

        size = self.design_client_size()
        self._sync_code_editor(size[0], size[1])
        self._sync_model_inputs(size[0], size[1])

    def _load_highlight_config(self):
        theme = _load_theme_config()
        self.editor_theme = theme
        self.editor_background = "#FFFFFF"
        colors = {}
        theme_colors = theme.get("colors", None)
        if isinstance(theme_colors, dict):
            for key in theme_colors:
                value = theme_colors[key]
                if key == "editor_background":
                    self.editor_background = value
                else:
                    colors[key] = value
        if not isinstance(colors.get("gutter", None), str):
            colors["gutter"] = self.editor_background
        self.code_editor.highlight_colors = colors
        self.chat_preview.highlight_colors = colors
        languages = theme.get("languages", None)
        if isinstance(languages, dict):
            for name in languages:
                rules = languages[name]
                if isinstance(rules, dict):
                    rules = _theme_language_config(rules)
                    self.code_editor.set_highlight(name, rules)

    def _sync_code_editor(self, width, height):
        node = self.current_file
        if self.nav_mode != "files" or node is None or node["dir"]:
            if self.code_editor.visible:
                self.code_editor.visible = False
            if self.diff_view.visible:
                self.diff_view.visible = False
            self.editor_key = ""
            return
        geo = _file_preview_geometry(width, height)
        state = _file_preview_state(node, self.file_mode, geo)
        view = state["view"]
        if view == "prompt" or node.get(view) is None:
            if self.code_editor.visible:
                self.code_editor.visible = False
            if self.diff_view.visible:
                self.diff_view.visible = False
            self.editor_key = ""
            return

        # 正文区域直接铺满右侧内容区，编辑器自身保持透明，不绘制卡片边框。
        self.code_editor.x = _px(geo["x"])
        self.code_editor.y = _px(state["view_top"])
        self.code_editor.width = _px(geo["w"])
        self.code_editor.height = _px(state["view_h"])
        self.code_editor.font_size = _px(14)
        self.code_editor.line_height = 0
        self.code_editor.tab_size = 4
        self.code_editor.pad_x = _px(12)
        self.code_editor.read_only = True

        self.diff_view.x = self.code_editor.x
        self.diff_view.y = self.code_editor.y
        self.diff_view.width = self.code_editor.width
        self.diff_view.height = self.code_editor.height
        key = str(node["generation"]) + "|" + view
        if key == self.editor_key:
            return
        self.editor_key = key
        before = node.get("git_before")
        if before is not None:
            self.diff_view.font_size = _px(14)
            self.diff_view.highlight_colors = self.code_editor.highlight_colors
            self.diff_view.before_title = "修改前 (HEAD)"
            self.diff_view.after_title = "修改后 (当前)"
            self.diff_view.language = _editor_language(node["name"])
            self.diff_view.set_texts(before, node["text"], node["ranges"])
            self.diff_view.visible = True
            self.code_editor.visible = False
            return

        self.diff_view.visible = False
        self.code_editor.visible = True
        if view == "hex":
            self.code_editor.language = "plaintext"
            self.code_editor.line_numbers = False
            self.code_editor.highlight = False
        else:
            self.code_editor.language = _editor_language(node["name"])
            self.code_editor.line_numbers = True
            self.code_editor.highlight = state["supported"]
        self.code_editor.text = node[view]
        self.code_editor.scroll = 0
        self.code_editor.scroll_x = 0

    def sync_chrome(self):
        design_w, design_h = self.design_client_px()
        size = self.design_client_size()
        width = size[0]
        height = size[1]

        self.chat_list.x = _px(60)
        self.chat_list.y = _px(80)
        self.chat_list.width = _px(256)
        list_h = height - 109
        if list_h < 80:
            list_h = 80
        self.chat_list.height = _px(list_h)
        self.file_tree.x = _px(60)
        self.file_tree.y = _px(80)
        self.file_tree.width = _px(256)
        self.file_tree.height = _px(list_h)

        self.sidebar_drag.height = _px(height - 32)
        self.nav_settings.x = _px(8)
        self.nav_settings.y = _px(height - 46)

        self.title_min.x = design_w - _px(134)
        self.title_max.x = design_w - _px(90)
        self.title_close.x = design_w - _px(46)

        self.icon_chat_menu.x = _px(width - 62)
        self.icon_chat_menu.y = _px(46)

        composer_w = width - 359
        if composer_w < 180:
            composer_w = 180
        self.composer_input.x = _px(337)
        self.composer_input.y = _px(height - 155)
        self.composer_input.width = _px(composer_w)

        tool_y = height - 44
        self.tool_smile.x = _px(336)
        self.tool_smile.y = _px(tool_y)
        self.tool_cube.x = _px(373)
        self.tool_cube.y = _px(tool_y)
        self.tool_folder.x = _px(408)
        self.tool_folder.y = _px(tool_y)
        self.tool_scissors.x = _px(451)
        self.tool_scissors.y = _px(tool_y)
        self.tool_mic.x = _px(495)
        self.tool_mic.y = _px(tool_y)
        self.tool_voice.x = _px(_send_x(width) - 34)
        self.tool_voice.y = _px(tool_y)

        self._sync_chat_preview(width, height, False)
        self._layout_picture(width, height)
        self._sync_code_editor(width, height)
        self._sync_model_inputs(width, height)
        self.win.layout()
        self.code_editor.invalidate()
        self.diff_view.invalidate()

    def run(self):
        # 窗口创建前按 96 DPI 测量，实际缩放下的末尾位置要等客户区就绪后再取。
        self.win.create_hidden()
        self.sync_chrome()
        self.chat_preview.scroll = self.chat_preview.max_scroll
        self.win.reveal()
        self.win.show()

    def stamp(self, p, name, x, y):
        sizes = STAMP_SIZES[name]
        p.draw_image(self.icons[name], x, y, sizes[0], sizes[1], 0)

    def list_count(self):
        return len(self.filtered)

    def list_item(self, index):
        if index < 0 or index >= len(self.filtered):
            return -1
        return self.filtered[index]

    def make_list_row(self, index):
        return ui.load("layouts/chat_row")

    def bind_list_row(self, view, index, item):
        data_idx = item
        if data_idx is None or data_idx < 0 or data_idx >= len(self.sessions):
            return
        row = self.sessions[data_idx]
        selected = (data_idx == self.current and not self.new_session)
        if selected:
            view.background = PRIMARY
            title_color = SELECTED_TITLE
            sub_color = SELECTED_SUB
        else:
            view.background = "transparent"
            title_color = TEXT_DARK
            sub_color = TEXT_MUTED

        title = view.find("rowTitle")
        if title is not None:
            title.text = row.get("title", "Codex 会话")
            title.foreground = title_color
        preview = view.find("rowPreview")
        if preview is not None:
            preview.visible = True
            preview.text = row.get("preview", "")
            preview.foreground = sub_color

    def on_list_select(self, index):
        if index < 0 or index >= len(self.filtered):
            return
        if (self.active_run is not None and
                not self.active_run.get("finished", False)):
            self.chat_list.selected = -1
            self.chat_list.notify()
            self.show_toast("Codex 正在运行，请先停止或等待完成")
            return
        data_idx = self.filtered[index]
        self.chat_list.selected = -1
        self.current = data_idx
        self.current_session = self.sessions[data_idx]
        self.new_session = False
        self.pending_text = ""
        self.live_items = []
        self.run_status_text = ""
        self.run_status_detail = ""
        self.hover = ""
        self._clear_composer()
        self._load_current_messages()
        size = self.design_client_size()
        self._sync_chat_preview(size[0], size[1], True)
        self.chat_list.notify()
        self.win.invalidate()

    def make_file_tree_row(self, index):
        return ui.load("layouts/file_tree_row")

    def bind_file_tree_row(self, view, index, item):
        node = self.file_model.row(index)
        if node is None:
            return
        label = view.find("treeLabel")
        if label is not None:
            label.text = node.get("label", "")
        icon = view.find("treeIcon")
        if icon is not None:
            # 目录不显示文件夹图标：隐藏图标控件，名称紧随折叠箭头，
            # 左边的尖括号就是目录的图标；文件继续显示矢量文件图标。
            icon.visible = not node["dir"]
            icon_name = "icon_file.svg"
            if not node["dir"]:
                icon_name = _file_tree_icon(node.get("label", ""))
            icon.icon = self.icons[icon_name]
            icon.foreground = "#4B4F58"

    def _load_file_node(self, node):
        path = node.get("path", "")
        self.file_generation = self.file_generation + 1
        try:
            size = os.path.getsize(path)
        except Exception:
            size = 0
        return {
            "name": node.get("label", ""),
            "path": path,
            "dir": False,
            "size": size,
            "generation": self.file_generation,
            "supported": _is_text_name(node.get("label", "")),
        }

    def on_file_tree_select(self, index):
        node = self.file_model.row(index)
        if node is None:
            return
        if node["dir"]:
            # 目录点击只折叠/展开，不切换右侧编辑器当前内容。
            self.hover = ""
            self.win.invalidate()
            return
        self.file_scroll = 0
        self.current_file = self._load_file_node(node)
        self.file_mode = "text" if self.current_file["supported"] else "auto"
        self._start_async_file_read(self.current_file)
        self.editor_key = ""
        self.hover = ""
        size = self.design_client_size()
        self._sync_code_editor(size[0], size[1])
        self.win.layout()
        self.win.invalidate()

    def _start_async_file_read(self, node):
        mode = self.file_mode
        if mode == "auto" or mode in node or node.get(mode + "_loading", False):
            return
        node[mode + "_loading"] = True
        task = threading.start(
            "_read_file_worker", node["path"], node["generation"], mode,
            node["supported"], node["size"])
        if not task:
            node[mode + "_loading"] = False
            return
        self.file_read_inflight = self.file_read_inflight + 1
        if not self.file_read_polling:
            self.file_read_polling = True
            self.win.after(30, self._poll_file_read)

    def _poll_file_read(self, ev):
        while True:
            result = threading.poll()
            if result is None:
                break
            if self.file_read_inflight > 0:
                self.file_read_inflight = self.file_read_inflight - 1
            self._apply_file_read_result(result)
        if self.file_read_inflight > 0:
            self.win.after(60, self._poll_file_read)
        else:
            self.file_read_polling = False

    def _apply_file_read_result(self, result):
        if not isinstance(result, list):
            return
        if len(result) == 5 and result[0] == "history":
            self._apply_history_page(result)
            return
        node = self.current_file
        if (len(result) != 6 or result[0] != "file" or node is None or
                node["generation"] != result[1]):
            return
        mode = result[2]
        node[mode + "_loading"] = False
        if result[3] is not None:
            node[mode] = result[3]
            node["git_before"] = result[4]
            node["ranges"] = result[5]
        if self.file_mode != mode or self.nav_mode != "files":
            return
        size = self.design_client_size()
        self._sync_code_editor(size[0], size[1])
        self.win.layout()
        self.win.invalidate()

    def on_file_tree_expand(self, index):
        added = self.file_model.expand(index)
        if added > 0:
            self.file_tree.items = self.file_model.items
            self.win.layout()
            self.win.invalidate()

    def _refresh_filtered(self):
        items = []
        q = self.query
        for i in range(len(self.sessions)):
            row = self.sessions[i]
            name = str(row.get("title", "")).lower()
            preview = str(row.get("preview", "")).lower()
            if q == "" or q in name or q in preview:
                items.append(i)
        self.filtered = items
        self.chat_list.selected = -1
        self.chat_list.scroll = 0
        self.chat_list.notify()

    def _picture_button(self, text):
        button = ui.button(text)
        button.y = _px(7)
        button.width = _px(90)
        button.height = _px(32)
        button.background = "#F1F2F3"
        button.hover_background = "#E2E5E9"
        button.foreground = CHAT_TEXT
        button.border_width = 0
        button.border_radius = _px(8)
        button.font_size = _px(13)
        self.picture_panel.add(button)
        return button

    def _layout_picture(self, width, height):
        self.picture_panel.width = _px(width)
        self.picture_panel.height = _px(height - 32)
        self.photo.width = _px(width)
        self.photo.height = _px(height - 78)
        self.photo_fit.x = _px(12)
        self.photo_actual.x = _px(110)
        self.photo_close.x = _px(width - 102)

    def _open_picture(self, source):
        # 点击才解码大图，关闭时释放。滚动中的聊天文档继续只持有小图。
        try:
            picture = _chat_picture(source, 8192)
        except Exception:
            picture = None
        if picture is None:
            self.show_toast("图片已失效或无法预览")
            return
        self.photo.image = picture
        # Markdown 仍持有上次点击的焦点，暂停它的快捷键以便 Esc 能关闭预览。
        self.chat_preview.enabled = False
        self.picture_panel.visible = True
        self.win.layout()
        self.photo.fit = True
        self.win.invalidate()

    def on_photo_fit(self, ev):
        self.photo.fit = True

    def on_photo_actual(self, ev):
        self.photo.zoom = 1.0

    def close_picture(self, ev):
        self.picture_panel.visible = False
        self.chat_preview.enabled = True
        self.photo.image = None
        self.win.layout()
        self.win.invalidate()

    def on_picture_background(self, ev):
        # 工具栏空白处也应拦截点击，避免触发下层聊天操作。
        return

    def on_window_key(self, ev):
        if self.picture_panel.visible and ev[0] == "Escape":
            self.close_picture(ev)
        elif self.project_menu.visible and ev[0] == "Escape":
            self.close_project_menu(ev)

    def _open_chat_target(self, url):
        if not url or "\x00" in url or "\r" in url or "\n" in url:
            self.show_toast("链接格式无效")
            return
        lower = url.lower()
        if (lower.startswith("https://") or lower.startswith("http://") or
                lower.startswith("mailto:")):
            target = url
        else:
            cwd = self.current_session.get("cwd", "") if self.current_session is not None else ""
            target = _chat_file_path(url, cwd or self._current_project_cwd())
        if not target or not os.filedialog.open_with(target):
            self.show_toast("无法打开链接或文件")

    def on_chat_link(self, url):
        if url in self.chat_image_paths:
            self._open_picture(self.chat_image_paths[url])
            return
        activity = self.activity_links.get(url, None)
        if activity is None:
            self._open_chat_target(url)
            return
        if activity.get("kind") == "file":
            self._open_chat_target(activity["path"])
            return
        # 查看历史时保持标题位置。当前回合沿用预览的跟随逻辑，贴底时显示新展开的内容。
        scroll = self.chat_preview.scroll
        key = "expanded"
        if "/command/" in url:
            key = "command_expanded"
        elif "/tool/" in url:
            key = "output_expanded" if url.endswith("/output") else "tool_expanded"
        activity[key] = not activity.get(key, False)
        size = self.design_client_size()
        self._sync_chat_preview(size[0], size[1], False)
        if self.active_run is None or activity is not self.active_run["activity"]:
            self.chat_preview.scroll = min(scroll, self.chat_preview.max_scroll)
        self.win.invalidate()

    def _reset_history(self):
        self.history_generation = self.history_generation + 1
        self.history_before = 0
        self.history_busy = False

    def on_chat_scroll(self, offset):
        if (offset > _px(240) or self.history_before <= 0 or self.history_busy or
                self.nav_mode != "chat" or self.closing or self.current_session is None):
            return
        self.history_busy = True
        path = self.current_session.get("path", "")
        task = threading.start("_history_worker", path, self.history_before, self.history_generation)
        if not task:
            self.history_busy = False
            self.show_toast("无法读取更早的消息")
            return
        # 文件预览和会话加载共用一个线程池，结果统一从同一个队列取走。
        self.file_read_inflight = self.file_read_inflight + 1
        if not self.file_read_polling:
            self.file_read_polling = True
            self.win.after(45, self._poll_file_read)

    def _apply_history_page(self, result):
        if result[1] != self.history_generation or result[2] != self.history_before:
            return
        if self.closing or self.nav_mode != "chat" or result[3] < 0:
            self.history_busy = False
            if result[3] < 0 and not self.closing:
                self.show_toast("读取历史消息失败")
            return
        self.history_before = result[3]
        if result[4]:
            view = self.chat_preview
            # 以当前可见内容距文档末尾的距离为锚点，加载期间继续滚动也不会跳。
            distance = view.max_scroll - view.scroll
            selected = view.selected
            if selected:
                selection = view.selection
                old_size = len(view.plain_text.encode("utf-8"))
            self.messages = result[4] + self.messages
            size = self.design_client_size()
            self._sync_chat_preview(size[0], size[1], False)
            view.scroll = max(0, view.max_scroll - distance)
            if selected:
                shift = len(view.plain_text.encode("utf-8")) - old_size
                view.selection = [selection[0] + shift, selection[1] + shift]
                if view.selected != selected:
                    view.selection = None
            self.win.invalidate()
        self.history_busy = False
        self.on_chat_scroll(self.chat_preview.scroll)

    def _sync_chat_preview(self, width, height, reset):
        view = self.chat_preview
        view.visible = self.nav_mode == "chat"
        if not view.visible:
            return

        w = _px(max(1, width - 4 - 317))
        h = _px(max(1, _input_top(height) - 80))
        padding = max(_px(18), (w - _px(CHAT_CONTENT_MAX_WIDTH) + 1) // 2)
        self.activity_links = {}
        images = {}
        document, end = _chat_document(self.messages, self.pending_text,
                                       self.live_items, self.run_status_text,
                                       self.run_status_detail, self.active_run,
                                       self.activity_links, images, w - 2 * padding)
        # 原生预览在替换文档时会重置选区和滚动位置。向上翻阅时保留阅读位置。
        scroll = view.scroll
        follow = reset or self.chat_document == "" or scroll >= view.max_scroll - 1
        changed = document != self.chat_document
        selected = view.selected if changed and not reset else ""
        if selected != "":
            selection = view.selection
        if reset:
            view.selection = None
        resized = view.width != w or view.height != h
        if resized:
            # 只收窄正文，预览仍占满聊天区，滚动条保持贴边。
            view.pad_x = padding
            view.width = w
            view.height = h
        if end != self.chat_end:
            view.render_style = {
                "custom_formats": _chat_formats(end), "link_underline": False,
                "font_family": "Microsoft YaHei UI", "body": CHAT_TEXT, "strong": CHAT_TEXT,
                "inline_code": CHAT_TEXT, "inline_code_font": "Consolas",
                "inline_code_bg": "#E9EAEB", "inline_code_border": "",
                "inline_code_border_width": 0, "inline_code_radius": 5,
                "quote_bar": "#E7E9EB", "quote_bar_width": 1, "quote_indent": 17,
                "quote_text": CHAT_HINT, "quote_bottom_gap": 0,
            }
            self.chat_end = end
        if images != self.chat_image_paths:
            sources, self.chat_thumbnails = _chat_images(images, self.entry_icons, self.chat_thumbnails)
            view.image_sources = sources
            self.chat_image_paths = images
        if changed:
            view.text = document
            self.chat_document = document
        if resized:
            self.win.layout()
        if changed or resized or reset:
            view.scroll = view.max_scroll if follow else min(scroll, view.max_scroll)
        if selected != "":
            view.selection = selection
            if view.selected != selected:
                view.selection = None
        # 最近一轮有时只有几行，尚未产生滚动范围时也要补齐首屏。
        if self.history_before and view.scroll <= _px(240):
            self.on_chat_scroll(view.scroll)

    def paint_surface(self, painter):
        p = _ScaledPainter(painter)
        width = p.width()
        height = p.height()
        if width < 140 or height < 220:
            return
        self.paint_shell(p, width, height)
        self.paint_nav(p, width, height)
        self.paint_header(p, width, height)
        self.paint_list(p, width, height)
        if self.nav_mode == "chat":
            if self.chat_document == "":
                p.text("暂无消息，在下方输入内容开始新的 Codex 会话",
                       317, 150, width - 321, 24, 13, TEXT_MUTED, "center")
            self.paint_input(p, width, height)
        elif self.nav_mode == "files":
            self.paint_file_preview(p, width, height)
        else:
            self.paint_model_page(p, width, height)
        self.paint_toast(p, width, height)

    def paint_shell(self, p, width, height):
        # 顶部、左侧栏和右/下 4px 边缘不铺底色：由 DWM Acrylic 呈现透明模糊。
        right = width - 4
        bottom = height - 4
        panel_w = right - 60
        panel_h = bottom - 32
        if panel_w < 20 or panel_h < 20:
            return

        p.fill_round_rect(60, 32, panel_w, panel_h, 8, CHAT_BG)

        list_w = 256
        p.fill_round_rect(60, 32, list_w, panel_h, 8, LIST_BG)
        p.fill_rect(68, 32, 248, panel_h, LIST_BG)

        strip_top = bottom - 17
        if strip_top > 80:
            strip_start = strip_top - 8
            strip_h = bottom - strip_start
            p.fill_round_rect(60, strip_start, list_w, strip_h, 8, CARD_BG)
            p.fill_rect(68, strip_start, 248, strip_h, CARD_BG)
            p.fill_rect(60, strip_start, list_w, 8, LIST_BG)

        p.fill_rect(316, 32, 1, panel_h, "#F3F3F4")

    def paint_nav(self, p, width, height):
        items = _nav_items()
        for item in items:
            if self.hover == item[0]:
                p.fill_round_rect(item[1] + 2, item[2] + 1, item[3] - 4,
                                  item[4] - 2, 8, HOVER_BG)
        self.stamp(p, "bg_avatar_me.png", 12, 42)

    def paint_header(self, p, width, height):
        right = width - 4
        chat_active = self.nav_mode == "chat"
        if chat_active:
            p.fill_round_rect(73, 43, 194, 26, 5, "#F7F7F8")
            p.stroke_round_rect(73, 43, 194, 26, 5, 1, "#DFDFE2")
            if self.hover == "plus":
                p.fill_round_rect(276, 43, 29, 29, 14, HOVER_BG)

        if chat_active:
            if self.new_session or self.current_session is None:
                title = "新会话"
            else:
                title = str(self.current_session.get("title", "Codex 会话"))
            title_w = right - 330 - 300
            if title_w < 120:
                title_w = 120
        elif self.nav_mode == "model":
            title = "模型配置"
            title_w = right - 330 - 300
            if title_w < 120:
                title_w = 120
        elif self.current_file is not None:
            title = str(self.current_file.get("name", ""))
            if (self.current_file["supported"] and
                    self.current_file["size"] > MAX_TEXT_PREVIEW):
                title = title + " · 仅预览前 8 MB"
            title_w = right - 330 - 80
            if title_w < 160:
                title_w = 160
        else:
            title = self.project["name"] + " · 文件"
            title_w = right - 330 - 80
            if title_w < 160:
                title_w = 160
        p.text(title, 330, 44, title_w, 24, 14, TEXT_BODY, "left")

        if self.nav_mode != "files" and right > 640:
            label = self._model_label()
            label_w = 232
            if chat_active:
                label_w = 220
            p.text(label, right - 80 - label_w, 48, label_w, 18, 11,
                   TEXT_MUTED, "right")

        if chat_active and self.hover == "chat_menu":
            p.fill_round_rect(right - 72, 40, 52, 32, 6, HOVER_BG)
        if right > 317:
            p.fill_rect(317, 79, right - 317, 1, "#F0F0F0")

    def paint_list(self, p, width, height):
        if self.nav_mode == "chat" and len(self.filtered) == 0:
            tip = "没有找到相关聊天" if self.query else "当前项目暂无会话"
            p.text(tip, 60, 150, 256, 24, 13,
                   TEXT_MUTED, "center")

class AgentClientApp(AgentClientBase):
    def paint_file_preview(self, p, width, height):
        right = width - 4
        geo = _file_preview_geometry(width, height)
        x = geo["x"]
        w = geo["w"]
        body_y = geo["body_y"]
        body_h = geo["body_h"]
        node = self.current_file
        if node is None or node["dir"]:
            p.text("从左侧选择一个文件查看内容", 317,
                   body_y + body_h // 2 - 12,
                   right - 317, 24, 13, TEXT_MUTED, "center")
            return

        state = _file_preview_state(node, self.file_mode, geo)
        view = state["view"]
        # 编辑区直接铺满右侧内容区，无卡片/描边，底色来自当前主题；
        # 不支持格式的提示页固定浅色底，保证深色主题下提示文字可读。
        edit_bg = self.editor_background
        if view == "prompt":
            edit_bg = "#FFFFFF"
        p.fill_rect(x, body_y, w, body_h - 8, edit_bg)
        corner = [5, 3, 2, 2, 1, 1, 1, 0]
        for i in range(8):
            p.fill_rect(x, body_y + body_h - 8 + i, w - corner[i], 1,
                        edit_bg)

        content_y = body_y
        content_bottom = body_y + body_h

        if not state["supported"]:
            p.fill_rect(x, content_y, w, geo["notice_h"] - 1, "#FFF7E8")
            p.fill_rect(x, content_y + geo["notice_h"] - 1, w, 1,
                        "#F0E0C0")

        if not state["supported"]:
            ext = _file_ext(node["name"]).upper()
            if ext == "":
                ext = "未知"
            label = "不支持的格式（" + ext + "）· "
            if view == "text":
                label = label + "当前以文本形式打开"
            elif view == "hex":
                label = label + "当前以十六进制形式打开"
            else:
                label = label + "请选择打开方式"
            if view != "prompt" and node.get("size", 0) > MAX_HEX_PREVIEW:
                label = label + " · 仅预览前 64 KB"
            label_w = w - 310
            if label_w < 80:
                label_w = 80
            p.text(label, x + 14, content_y + 10, label_w, 20, 12,
                   "#8A5A00", "left")
            buttons = _file_notice_buttons(geo, content_y)
            for b in buttons:
                active = b["key"] == view
                hovered = self.hover == "file_btn_" + b["key"]
                fill = "#FFFFFF"
                ink = "#34363A"
                if active:
                    fill = PRIMARY_HOVER if hovered else PRIMARY
                    ink = "#FFFFFF"
                elif hovered:
                    fill = "#F0F3F8"
                p.fill_round_rect(b["x"], b["y"], b["w"], b["h"], 5, fill)
                if not active:
                    p.stroke_round_rect(b["x"], b["y"], b["w"], b["h"], 5, 1,
                                        "#D8DCE3")
                p.text(b["text"], b["x"], b["y"], b["w"], b["h"], 12, ink,
                       "center")
            if view == "prompt":
                top = state["view_top"]
                mid = top + (content_bottom - top) // 2
                p.text("该文件格式不支持直接预览", x + 24, mid - 34, w - 48,
                       24, 15, TEXT_DARK, "center")
                p.text("请选择“以文本形式打开”或“以十六进制形式打开”查看原始内容",
                       x + 24, mid - 2, w - 48, 22, 13, TEXT_MUTED, "center")
        if view != "prompt" and node.get(view) is None:
            label = "读取文件失败"
            if node.get(view + "_loading", False):
                label = "正在读取文件…"
            p.text(label, x, state["view_top"] + state["view_h"] // 2 - 12,
                   w, 24, 13, TEXT_MUTED, "center")
        # 其余情况由上层透明的 CodeEditor 绘制正文、行号与滚动条。
        return

    def _paint_model_button(self, p, button, hover_key, primary, danger):
        hovered = self.hover == hover_key
        ink = "#34363A"
        fill = "#FFFFFF"
        border = "#D5D9E2"
        if primary:
            fill = PRIMARY_HOVER if hovered else PRIMARY
            ink = "#FFFFFF"
            border = ""
        elif danger:
            fill = "#F4D6D3" if hovered else "#FAE8E6"
            ink = "#B42318"
            border = "#E9C1BD"
        elif hovered:
            fill = "#EAF2FF"
            border = "#B8CFF5"
        p.fill_round_rect(button["x"], button["y"], button["w"],
                          button["h"], 5, fill)
        if border != "":
            p.stroke_round_rect(button["x"], button["y"], button["w"],
                                button["h"], 5, 1, border)
        p.text(button["text"], button["x"], button["y"], button["w"],
               button["h"], 11, ink, "center")

    def paint_model_page(self, p, width, height):
        g = _model_page_geometry(width, height)
        providers = self.model_store.get("providers", [])
        p.push_clip(g["x"], 82, g["w"], height - 86)

        p.text("Providers (" + str(len(providers)) + ")", g["p_x"],
               g["label_y"], g["col_w"], 18, 13, TEXT_DARK, "left")
        selected_provider = None
        if (self.model_selected_provider >= 0 and
                self.model_selected_provider < len(providers)):
            selected_provider = providers[self.model_selected_provider]
        model_heading = "Models"
        if selected_provider is not None:
            model_heading = "Models · " + str(
                selected_provider.get("name", selected_provider.get("id", "")))
        p.text(_truncate_text(model_heading, 34), g["m_x"], g["label_y"],
               g["col_w"], 18, 13, TEXT_DARK, "left")

        provider_keys = {}
        for button in g["provider_buttons"]:
            key = button["key"]
            provider_keys[key] = True
            primary = key == "import" or key == "provider_add"
            danger = key == "provider_delete"
            self._paint_model_button(p, button, "mbtn_" + key,
                                     primary, danger)
        for button in g["model_buttons"]:
            key = button["key"]
            primary = key == "model_add"
            danger = key == "model_delete"
            self._paint_model_button(p, button, "mbtn_" + key,
                                     primary, danger)

        p.push_clip(g["p_x"], g["list_y"], g["col_w"], g["list_h"])
        if len(providers) == 0:
            p.text("暂无 Provider，可导入 opencode 配置或新增", g["p_x"],
                   g["list_y"] + 26, g["col_w"], 24, 12, TEXT_MUTED,
                   "center")
        current_pid = self.model_store.get("current_provider", "")
        i = 0
        while i < len(providers):
            provider = providers[i]
            row_y = g["list_y"] + i * MODEL_PROVIDER_ROW_H - self.model_provider_scroll
            i = i + 1
            if row_y + MODEL_PROVIDER_ROW_H < g["list_y"]:
                continue
            if row_y > g["list_y"] + g["list_h"]:
                break
            selected = (i - 1) == self.model_selected_provider
            if selected:
                p.fill_round_rect(g["p_x"], row_y + 2, g["col_w"], 44, 6,
                                  "#E2EDFF")
                p.fill_round_rect(g["p_x"] + 1, row_y + 8, 3, 32, 2,
                                  PRIMARY)
            elif provider.get("id", "") == current_pid:
                p.fill_round_rect(g["p_x"], row_y + 2, g["col_w"], 44, 6,
                                  "#F0F3F7")
            name = str(provider.get("name", provider.get("id", "")))
            p.text(_truncate_text(name, 30), g["p_x"] + 10, row_y + 5,
                   g["col_w"] - 52, 18, 13, TEXT_DARK, "left")
            if provider.get("id", "") == current_pid:
                p.text("当前", g["p_x"] + g["col_w"] - 46, row_y + 7,
                       38, 16, 10, PRIMARY, "right")
            base_url = str(provider.get("base_url", ""))
            if base_url == "":
                base_url = "Codex 默认配置"
            p.text(_truncate_text(base_url, 54), g["p_x"] + 10, row_y + 25,
                   g["col_w"] - 20, 16, 11, TEXT_MUTED, "left")
        p.pop_clip()

        models = []
        if selected_provider is not None:
            models = selected_provider.get("models", [])
        p.push_clip(g["m_x"], g["list_y"], g["col_w"], g["list_h"])
        if len(models) == 0:
            p.text("暂无模型，请先新增模型", g["m_x"], g["list_y"] + 26,
                   g["col_w"], 24, 12, TEXT_MUTED, "center")
        current_mid = self.model_store.get("current_model", "")
        i = 0
        while i < len(models):
            model = models[i]
            row_y = g["list_y"] + i * MODEL_MODEL_ROW_H - self.model_model_scroll
            i = i + 1
            if row_y + MODEL_MODEL_ROW_H < g["list_y"]:
                continue
            if row_y > g["list_y"] + g["list_h"]:
                break
            selected = (i - 1) == self.model_selected_model
            is_current = (selected_provider is not None and
                          selected_provider.get("id", "") == current_pid and
                          model.get("id", "") == current_mid)
            if selected:
                p.fill_round_rect(g["m_x"], row_y + 2, g["col_w"], 38, 6,
                                  "#E2EDFF")
                p.fill_round_rect(g["m_x"] + 1, row_y + 8, 3, 26, 2,
                                  PRIMARY)
            elif is_current:
                p.fill_round_rect(g["m_x"], row_y + 2, g["col_w"], 38, 6,
                                  "#F0F3F7")
            name = str(model.get("name", model.get("id", "")))
            p.text(_truncate_text(name, 30), g["m_x"] + 10, row_y + 4,
                   g["col_w"] - 54, 18, 13, TEXT_DARK, "left")
            if is_current:
                p.text("当前", g["m_x"] + g["col_w"] - 46, row_y + 6,
                       38, 16, 10, PRIMARY, "right")
            p.text(_truncate_text(str(model.get("id", "")), 50),
                   g["m_x"] + 10, row_y + 21, g["col_w"] - 20, 16, 11,
                   TEXT_MUTED, "left")
        p.pop_clip()

        current_label = "当前模型：" + self._model_label()
        p.text(_truncate_text(current_label, 56), g["p_x"], g["status_y"],
               g["col_w"], 18, 11, TEXT_MUTED, "left")
        if self.model_test_state == "running":
            p.text("正在测试所选模型连接…", g["m_x"], g["status_y"],
                   g["col_w"], 18, 11, "#8A5A00", "left")
        elif self.model_test_message != "":
            color = "#1B7F4B"
            if self.model_test_state == "error":
                color = "#B42318"
            p.text(_truncate_text(self.model_test_message, 64), g["m_x"],
                   g["status_y"], g["col_w"], 18, 11, color, "left")

        if self.model_modal != "":
            self._paint_model_modal(p, width, height)
        p.pop_clip()

    def _paint_model_modal(self, p, width, height):
        kind = self.model_modal
        mg = _model_modal_geometry(width, height, kind)
        p.fill_rect(mg["area_x"], mg["area_top"], mg["area_w"],
                    mg["area_h"], "#55000000")
        p.fill_round_rect(mg["card_x"], mg["card_y"], mg["card_w"],
                          mg["card_h"], 10, "#FFFFFF")
        p.stroke_round_rect(mg["card_x"], mg["card_y"], mg["card_w"],
                            mg["card_h"], 10, 1, "#D5D9E2")
        if kind == "provider":
            title = "新增 Provider"
            if self.model_modal_action == "edit":
                title = "编辑 Provider"
        elif kind == "model":
            title = "新增模型"
            if self.model_modal_action == "edit":
                title = "编辑模型"
        elif kind == "confirm_provider":
            title = "删除 Provider"
        else:
            title = "删除模型"
        p.text(title, mg["card_x"] + 24, mg["card_y"] + 16,
               mg["card_w"] - 48, 24, 15, TEXT_DARK, "left")

        if kind == "provider":
            p.text("Provider 名称", mg["input_x"], mg["input1_y"] - 20,
                   mg["input_w"], 16, 11, TEXT_MUTED, "left")
            p.text("Base URL", mg["input_x"], mg["input2_y"] - 20,
                   mg["input_w"], 16, 11, TEXT_MUTED, "left")
            key_label = "API Key"
            if self.model_modal_action == "edit":
                key_label = "API Key（留空保留原值）"
            p.text(key_label, mg["input_x"], mg["input3_y"] - 20,
                   mg["input_w"], 16, 11, TEXT_MUTED, "left")
            for y in (mg["input1_y"], mg["input2_y"], mg["input3_y"]):
                p.fill_round_rect(mg["input_x"], y, mg["input_w"], mg["input_h"],
                                  5, "#F4F6F9")
                p.stroke_round_rect(mg["input_x"], y, mg["input_w"],
                                    mg["input_h"], 5, 1, "#D5D9E2")
        elif kind == "model":
            p.text("Model ID", mg["input_x"], mg["input1_y"] - 20,
                   mg["input_w"], 16, 11, TEXT_MUTED, "left")
            p.text("显示名称（可选）", mg["input_x"], mg["input2_y"] - 20,
                   mg["input_w"], 16, 11, TEXT_MUTED, "left")
            for y in (mg["input1_y"], mg["input2_y"]):
                p.fill_round_rect(mg["input_x"], y, mg["input_w"], mg["input_h"],
                                  5, "#F4F6F9")
                p.stroke_round_rect(mg["input_x"], y, mg["input_w"],
                                    mg["input_h"], 5, 1, "#D5D9E2")
        else:
            target = ""
            if kind == "confirm_provider":
                providers = self.model_store.get("providers", [])
                if (self.model_selected_provider >= 0 and
                        self.model_selected_provider < len(providers)):
                    target = str(providers[self.model_selected_provider].get(
                        "name", ""))
                message = ("确认删除 Provider “" + _truncate_text(target, 24)
                           + "” 及其下所有模型？")
            else:
                providers = self.model_store.get("providers", [])
                if (self.model_selected_provider >= 0 and
                        self.model_selected_provider < len(providers)):
                    models = providers[self.model_selected_provider].get(
                        "models", [])
                    if (self.model_selected_model >= 0 and
                            self.model_selected_model < len(models)):
                        target = str(models[self.model_selected_model].get(
                            "id", ""))
                message = "确认删除模型 “" + _truncate_text(target, 26) + "”？"
            p.text(message, mg["card_x"] + 24, mg["card_y"] + 54,
                   mg["card_w"] - 48, 44, 13, TEXT_BODY, "left")

        if self.model_modal_error != "":
            p.text(_truncate_text(self.model_modal_error, 52),
                   mg["input_x"] if not mg["confirm"] else mg["card_x"] + 24,
                   mg["button_y"] - 24,
                   mg["input_w"] if not mg["confirm"] else mg["card_w"] - 48,
                   18, 11, "#B42318", "left")

        cancel_button = {
            "key": "modal_cancel", "text": "取消",
            "x": mg["cancel_x"], "y": mg["button_y"],
            "w": mg["button_w"], "h": mg["button_h"],
        }
        confirm_button = {
            "key": "modal_confirm",
            "text": "确认删除" if mg["confirm"] else "保存",
            "x": mg["confirm_x"], "y": mg["button_y"],
            "w": mg["button_w"], "h": mg["button_h"],
        }
        self._paint_model_button(p, cancel_button, "mbtn_modal_cancel",
                                 False, False)
        self._paint_model_button(
            p, confirm_button, "mbtn_modal_confirm", not mg["confirm"],
            mg["confirm"])

    def _provider_at_selection(self):
        providers = self.model_store.get("providers", [])
        index = self.model_selected_provider
        if index >= 0 and index < len(providers):
            return providers[index]
        return None

    def _model_at_selection(self):
        provider = self._provider_at_selection()
        if provider is None:
            return None
        models = provider.get("models", [])
        index = self.model_selected_model
        if index >= 0 and index < len(models):
            return models[index]
        return None

    def _ensure_model_selection(self):
        providers = self.model_store.get("providers", [])
        if len(providers) == 0:
            self.model_selected_provider = -1
            self.model_selected_model = -1
            return
        pi = self.model_selected_provider
        if pi < 0 or pi >= len(providers):
            pi = 0
        models = providers[pi].get("models", [])
        mi = self.model_selected_model
        if len(models) == 0:
            mi = -1
        elif mi < 0 or mi >= len(models):
            mi = 0
        self.model_selected_provider = pi
        self.model_selected_model = mi

    def _select_provider_index(self, index):
        providers = self.model_store.get("providers", [])
        if index < 0 or index >= len(providers):
            self.model_selected_provider = -1
            self.model_selected_model = -1
            return
        self.model_selected_provider = index
        models = providers[index].get("models", [])
        self.model_selected_model = 0 if len(models) > 0 else -1
        self.model_provider_scroll = 0
        self.model_model_scroll = 0

    def _select_model_by_ids(self, provider_id, model_id):
        pi = model_store.find_provider(self.model_store, provider_id)
        if pi < 0:
            self._ensure_model_selection()
            return
        providers = self.model_store.get("providers", [])
        provider = providers[pi]
        mi = model_store.find_model(provider, model_id)
        self.model_selected_provider = pi
        if mi < 0 and len(provider.get("models", [])) > 0:
            mi = 0
        self.model_selected_model = mi
        self.model_model_scroll = 0

    def _model_page_button_at(self, x, y, width, height):
        g = _model_page_geometry(width, height)
        for button in g["provider_buttons"]:
            if _in_rect(x, y, button["x"], button["y"], button["w"],
                        button["h"]):
                return button["key"]
        for button in g["model_buttons"]:
            if _in_rect(x, y, button["x"], button["y"], button["w"],
                        button["h"]):
                return button["key"]
        return ""

    def _model_modal_button_at(self, x, y, width, height):
        mg = _model_modal_geometry(width, height, self.model_modal)
        if _in_rect(x, y, mg["cancel_x"], mg["button_y"], mg["button_w"],
                    mg["button_h"]):
            return "modal_cancel"
        if _in_rect(x, y, mg["confirm_x"], mg["button_y"], mg["button_w"],
                    mg["button_h"]):
            return "modal_confirm"
        return ""

    def _sync_model_inputs(self, width, height):
        for control in self.model_inputs:
            control.visible = False
        if self.nav_mode != "model":
            return
        if self.model_modal != "provider" and self.model_modal != "model":
            return
        mg = _model_modal_geometry(width, height, self.model_modal)
        positions = []
        if self.model_modal == "provider":
            positions = [
                (self.model_name_input, mg["input1_y"]),
                (self.model_base_input, mg["input2_y"]),
                (self.model_key_input, mg["input3_y"]),
            ]
        else:
            positions = [
                (self.model_model_id_input, mg["input1_y"]),
                (self.model_model_name_input, mg["input2_y"]),
            ]
        for control, y in positions:
            control.x = _px(mg["input_x"] + 8)
            control.y = _px(y)
            control.width = _px(mg["input_w"] - 16)
            control.height = _px(mg["input_h"])
            control.visible = True
            control.font_size = _px(13)
            control.pad_x = 0

    def _open_model_modal(self, kind, action):
        self.model_modal = kind
        self.model_modal_action = action
        self.model_modal_error = ""
        self.model_edit_provider_id = ""
        self.model_edit_model_id = ""
        for control in self.model_inputs:
            control.text = ""
        if kind == "provider":
            self.model_name_input.cue = "例如：OpenAI"
            self.model_base_input.cue = "https://api.openai.com/v1"
            self.model_key_input.cue = "sk-..."
            if action == "edit":
                provider = self._provider_at_selection()
                if provider is None:
                    self._close_model_modal()
                    self.show_toast("请先选择 Provider")
                    return
                self.model_edit_provider_id = provider.get("id", "")
                self.model_name_input.text = str(
                    provider.get("name", provider.get("id", "")))
                self.model_base_input.text = str(
                    provider.get("base_url", ""))
                self.model_key_input.cue = "留空保留已保存的 Key"
        elif kind == "model":
            self.model_model_id_input.cue = "例如：gpt-5-codex"
            self.model_model_name_input.cue = "可选，默认同 Model ID"
            if action == "edit":
                model = self._model_at_selection()
                if model is None:
                    self._close_model_modal()
                    self.show_toast("请先选择模型")
                    return
                self.model_edit_model_id = str(model.get("id", ""))
                self.model_model_id_input.text = str(model.get("id", ""))
                self.model_model_name_input.text = str(model.get("name", ""))
        size = self.design_client_size()
        self._sync_model_inputs(size[0], size[1])
        self.win.layout()
        self.win.invalidate()

    def _close_model_modal(self):
        self.model_modal = ""
        self.model_modal_action = ""
        self.model_modal_error = ""
        self.model_edit_provider_id = ""
        self.model_edit_model_id = ""
        self.model_key_input.text = ""
        for control in self.model_inputs:
            control.visible = False
        self.win.invalidate()

    def _save_model_modal(self):
        kind = self.model_modal
        if kind == "provider":
            name = str(self.model_name_input.text).strip()
            base = str(self.model_base_input.text).strip()
            key = str(self.model_key_input.text).strip()
            if name == "":
                self.model_modal_error = "请输入 Provider 名称"
                self.win.invalidate()
                return
            if base == "":
                self.model_modal_error = "请输入 Base URL"
                self.win.invalidate()
                return
            if (not base.startswith("http://") and
                    not base.startswith("https://")):
                self.model_modal_error = "Base URL 需以 http:// 或 https:// 开头"
                self.win.invalidate()
                return
            pid = self.model_edit_provider_id
            if pid == "":
                pid = model_store.make_unique_provider_id(
                    self.model_store, name)
            model_store.upsert_provider(self.model_store, pid, name, base,
                                        key)
            self._close_model_modal()
            self._select_provider_index(
                model_store.find_provider(self.model_store, pid))
            self.show_toast("Provider 已保存")
            return
        if kind == "model":
            provider = self._provider_at_selection()
            if provider is None:
                self.model_modal_error = "请先选择 Provider"
                self.win.invalidate()
                return
            model_id = str(self.model_model_id_input.text).strip()
            model_name = str(self.model_model_name_input.text).strip()
            if model_id == "":
                self.model_modal_error = "请输入 Model ID"
                self.win.invalidate()
                return
            provider_id = provider.get("id", "")
            if (self.model_modal_action == "edit" and
                    self.model_edit_model_id != ""):
                if (model_id != self.model_edit_model_id and
                        model_store.find_model(provider, model_id) >= 0):
                    self.model_modal_error = "Model ID 已存在"
                    self.win.invalidate()
                    return
                if not model_store.update_model(
                        self.model_store, provider_id,
                        self.model_edit_model_id, model_id, model_name):
                    self.model_modal_error = "模型不存在或更新失败"
                    self.win.invalidate()
                    return
            else:
                model_store.upsert_model(self.model_store, provider_id,
                                         model_id, model_name, 200000, 32000)
            self._close_model_modal()
            self._select_model_by_ids(provider_id, model_id)
            self.show_toast("模型已保存")

    def _delete_model_entity(self):
        kind = self.model_modal
        if kind == "confirm_provider":
            provider = self._provider_at_selection()
            if provider is not None:
                pid = provider.get("id", "")
                model_store.delete_provider(self.model_store, pid)
                self._ensure_model_selection()
                self.show_toast("Provider 已删除")
        elif kind == "confirm_model":
            provider = self._provider_at_selection()
            model = self._model_at_selection()
            if provider is not None and model is not None:
                model_store.delete_model(self.model_store, provider.get("id", ""),
                                         model.get("id", ""))
                self._ensure_model_selection()
                self.show_toast("模型已删除")
        self._close_model_modal()

    def _start_model_test(self):
        if (self.model_test_run is not None and
                not self.model_test_run.get("finished", False)):
            self.show_toast("连接测试正在进行")
            return
        provider = self._provider_at_selection()
        model = self._model_at_selection()
        if provider is None or model is None:
            self.show_toast("请先选择 Provider 和模型")
            return
        if str(provider.get("base_url", "")).strip() == "":
            self.show_toast("请先填写 Provider 的 Base URL")
            return
        choice = {
            "provider": provider,
            "model": model,
            "provider_id": provider.get("id", ""),
            "model_id": model.get("id", ""),
        }
        cwd = self._current_project_cwd()
        try:
            run = self.codex.start_run(cwd, "Reply with exactly OK.", "",
                                       choice, "test", "")
        except Exception as exc:
            message = model_store.sanitize_text(str(exc), self.model_store)
            self.model_test_state = "error"
            self.model_test_message = "连接失败：" + _truncate_text(message, 100)
            self.win.invalidate()
            return
        if run.get("finished", False):
            message = model_store.sanitize_text(
                run.get("error_text", "") or "无法启动测试", self.model_store)
            self.model_test_state = "error"
            self.model_test_message = "连接失败：" + _truncate_text(message, 100)
            self.win.invalidate()
            return
        self.model_test_run = run
        self.model_test_state = "running"
        self.model_test_message = "正在测试连接…"
        self.model_test_started = time.time()
        self.win.invalidate()

    def _finish_model_test(self, run):
        if run is None or run is not self.model_test_run:
            return
        self.model_test_run = None
        if run.get("cancelled", False):
            self.model_test_state = ""
            self.model_test_message = "测试已停止"
            self.win.invalidate()
            return
        error_text = model_store.sanitize_text(
            run.get("error_text", "") or "", self.model_store)
        warnings = run.get("warnings", [])
        if error_text == "" and run.get("exit_code", 0) != 0 and len(warnings) > 0:
            error_text = model_store.sanitize_text(
                str(warnings[len(warnings) - 1]), self.model_store)
        if error_text == "" and run.get("exit_code", 0) != 0:
            error_text = "Codex CLI 返回退出码 " + str(run.get("exit_code", -1))
        if error_text != "":
            self.model_test_state = "error"
            self.model_test_message = "连接失败：" + _truncate_text(
                codex_data.collapse_text(error_text, 120), 110)
        else:
            answer = ""
            messages = run.get("messages", [])
            if len(messages) > 0:
                answer = model_store.sanitize_text(
                    str(messages[len(messages) - 1]), self.model_store)
            self.model_test_state = "ok"
            self.model_test_message = "连接成功"
            if answer.strip() != "":
                self.model_test_message = (
                    "连接成功：" + _truncate_text(
                        codex_data.collapse_text(answer, 64), 72))
        self.win.invalidate()

    def _on_model_page_button(self, key):
        if key == "import":
            result = model_store.import_opencode(self.model_store)
            message = model_store.sanitize_text(
                result.get("message", "导入完成"), self.model_store)
            self._ensure_model_selection()
            self.win.invalidate()
            self.show_toast(message)
            return
        if key == "provider_add":
            self._open_model_modal("provider", "add")
            return
        if key == "provider_edit":
            if self._provider_at_selection() is None:
                self.show_toast("请先选择 Provider")
                return
            self._open_model_modal("provider", "edit")
            return
        if key == "provider_delete":
            if self._provider_at_selection() is None:
                self.show_toast("请先选择 Provider")
                return
            self.model_modal = "confirm_provider"
            self.model_modal_action = "delete"
            self.model_modal_error = ""
            size = self.design_client_size()
            self._sync_model_inputs(size[0], size[1])
            self.win.invalidate()
            return
        if key == "model_add":
            if self._provider_at_selection() is None:
                self.show_toast("请先选择或新增 Provider")
                return
            self._open_model_modal("model", "add")
            return
        if key == "model_edit":
            if self._model_at_selection() is None:
                self.show_toast("请先选择模型")
                return
            self._open_model_modal("model", "edit")
            return
        if key == "model_delete":
            if self._model_at_selection() is None:
                self.show_toast("请先选择模型")
                return
            self.model_modal = "confirm_model"
            self.model_modal_action = "delete"
            self.model_modal_error = ""
            size = self.design_client_size()
            self._sync_model_inputs(size[0], size[1])
            self.win.invalidate()
            return
        if key == "model_current":
            provider = self._provider_at_selection()
            model = self._model_at_selection()
            if provider is None or model is None:
                self.show_toast("请先选择 Provider 和模型")
                return
            model_store.set_current(self.model_store, provider.get("id", ""),
                                    model.get("id", ""))
            self.show_toast("已设为当前模型")
            self.win.invalidate()
            return
        if key == "model_test":
            self._start_model_test()

    def on_model_input_submit(self, text):
        if self.model_modal == "provider" or self.model_modal == "model":
            self._save_model_modal()

    def paint_input(self, p, width, height):
        ix = 324
        iy = _input_top(height)
        iw = _input_width(width)
        ih = 152

        for i in range(6, 0, -1):
            top_off = 2
            if i <= 2:
                top_off = 0
            rect_h = ih + i + 2 - top_off
            p.fill_round_rect(ix - i, iy + top_off, iw + i * 2, rect_h,
                              10 + i, "#01000000")

        p.fill_round_rect(ix, iy, iw, ih, 10, CHAT_BG)
        p.stroke_round_rect(ix, iy, iw, ih, 10, 1, "#E0E0E0")

        sx = _send_x(width)
        tools = _tool_items(iy, sx)
        for item in tools:
            if self.hover == "tool_" + item[0]:
                p.fill_round_rect(item[1] + 4, item[2] + 4, item[3] - 8,
                                  item[4] - 8, 6, HOVER_BG)

        by = iy + 116
        running = (self.active_run is not None and
                   not self.active_run.get("finished", False))
        if running:
            bg = "#D9534F"
            if self.hover == "send":
                bg = "#C64541"
            fg = "#FFFFFF"
            label = "停止"
        elif self.composer_active:
            bg = PRIMARY
            if self.hover == "send":
                bg = PRIMARY_HOVER
            fg = "#FFFFFF"
            label = "发送"
        else:
            bg = "#EDEDED"
            if self.hover == "send":
                bg = "#E6E6E6"
            fg = "#A5A5A5"
            label = "发送"
        p.fill_round_rect(sx, by, 48, 27, 4, bg)
        p.text(label, sx + 1, by + 2, 48, 27, 12, fg, "center")

    def paint_toast(self, p, width, height):
        if self.toast == "":
            return
        tw = min(max(76, int(_text_width(self.toast, 12) + 28.5)), width - 357)
        tx = 317 + (width - 4 - 317 - tw) // 2
        # 预览区是独立控件，会遮住底层画布。把提示放在预览区域上方。
        ty = 42 if self.nav_mode in ["chat", "files"] else height - 52
        if ty < 12:
            ty = 12
        p.fill_round_rect(tx, ty, tw, 28, 6, "#E6161616")
        p.text(self.toast, tx, ty, tw, 28, 12, "#FFFFFF", "center")

    def _hover_target(self, x, y, width, height):
        right = width - 4
        input_top = _input_top(height)
        chat_active = self.nav_mode == "chat"

        if chat_active and _in_rect(x, y, 274, 40, 32, 34):
            return "plus"
        if chat_active and _in_rect(x, y, right - 72, 40, 52, 32):
            return "chat_menu"

        nav = _nav_hit(x, y)
        if nav != "":
            return nav
        if self.nav_mode == "model":
            if self.model_modal != "":
                modal_key = self._model_modal_button_at(x, y, width, height)
                if modal_key != "":
                    return "mbtn_" + modal_key
                return ""
            page_key = self._model_page_button_at(x, y, width, height)
            if page_key != "":
                return "mbtn_" + page_key
            return ""
        if self.nav_mode == "files":
            node = self.current_file
            if (node is not None and not node["dir"]
                    and not _is_text_name(node["name"])):
                geo = _file_preview_geometry(width, height)
                content_y = geo["body_y"]
                for b in _file_notice_buttons(geo, content_y):
                    if _in_rect(x, y, b["x"], b["y"], b["w"], b["h"]):
                        return "file_btn_" + b["key"]
            return ""
        if not chat_active:
            return ""

        sx = _send_x(width)
        if _in_rect(x, y, sx, input_top + 116, 48, 27):
            return "send"

        tool = _tool_hit(x, y, input_top, sx)
        if tool != "":
            return "tool_" + tool
        return ""

    def on_surface_move(self, ev):
        pos = self.design_pos(ev)
        size = self.design_client_size()
        target = self._hover_target(pos[0], pos[1], size[0], size[1])
        if target != self.hover:
            self.hover = target
            self.win.invalidate()

    def on_surface_leave(self, ev):
        if self.hover != "":
            self.hover = ""
            self.win.invalidate()

    def on_any_wheel(self, ev):
        if self.nav_mode != "model" or self.model_modal != "" or len(ev) < 3:
            return
        delta = ev[0]
        pos = self.design_pos([ev[1], ev[2]])
        x = pos[0]
        y = pos[1]
        size = self.design_client_size()
        width = size[0]
        height = size[1]
        right = width - 4
        if x < 317 or x >= right or y < 80 or y >= height - 4:
            return
        if delta == 0:
            return
        step = int(delta * 0.5)
        if delta > 0 and step <= 0:
            step = 1
        if delta < 0 and step >= 0:
            step = -1
        g = _model_page_geometry(width, height)
        changed = False
        if x >= g["p_x"] and x < g["p_x"] + g["col_w"]:
            before = self.model_provider_scroll
            providers = self.model_store.get("providers", [])
            max_scroll = len(providers) * MODEL_PROVIDER_ROW_H - g["list_h"]
            if max_scroll < 0:
                max_scroll = 0
            self.model_provider_scroll = _clamp(
                before + step, 0, max_scroll)
            changed = self.model_provider_scroll != before
        elif x >= g["m_x"] and x < g["m_x"] + g["col_w"]:
            provider = self._provider_at_selection()
            count = 0
            if provider is not None:
                count = len(provider.get("models", []))
            max_scroll = count * MODEL_MODEL_ROW_H - g["list_h"]
            if max_scroll < 0:
                max_scroll = 0
            before = self.model_model_scroll
            self.model_model_scroll = _clamp(
                before + step, 0, max_scroll)
            changed = self.model_model_scroll != before
        if changed:
            self.win.invalidate()

    def on_search_input(self, text):
        if text is None:
            text = ""
        self.search_text = text
        self.query = text.strip().lower()
        self._refresh_filtered()
        self.win.invalidate()

    def on_composer_input(self, text):
        if text is None:
            text = ""
        self.composer_text = text
        active = text.strip() != ""
        if active != self.composer_active:
            self.composer_active = active
            self.win.invalidate()

    def _clear_composer(self):
        self.composer_input.text = ""
        self.composer_text = ""
        self.composer_active = False

    def on_composer_submit(self, text):
        if text is None:
            text = ""
        msg = text.strip()
        if msg == "":
            return
        if (self.active_run is not None and
                not self.active_run.get("finished", False)):
            self.show_toast("Codex 正在运行，请点击停止")
            return
        cwd = self._current_project_cwd()
        session_id = ""
        session_provider = ""
        if not self.new_session and self.current_session is not None:
            session_id = str(self.current_session.get("id", ""))
            session_provider = str(
                self.current_session.get("model_provider", ""))
        choice = model_store.current_choice(self.model_store)
        try:
            run = self.codex.start_run(cwd, msg, session_id, choice, "run",
                                       session_provider)
        except Exception as exc:
            message = model_store.sanitize_text(str(exc), self.model_store)
            self.show_toast("启动失败：" + _truncate_text(message, 60))
            return
        if run.get("finished", False):
            message = model_store.sanitize_text(
                str(run.get("error_text", "") or "无法启动 Codex CLI"),
                self.model_store)
            self.codex.cleanup_run(run)
            self.show_toast("启动失败：" + _truncate_text(message, 60))
            return
        self.active_run = run
        self.pending_text = msg
        self.live_items = []
        self.live_has_activity = False
        self.run_status_text = "正在启动 Codex…"
        self.run_status_detail = ""
        self._clear_composer()
        self.hover = ""
        size = self.design_client_size()
        self._sync_chat_preview(size[0], size[1], True)
        self.win.invalidate()

    def _stop_active_run(self):
        run = self.active_run
        if run is None or run.get("finished", False):
            return
        try:
            self.codex.stop_run(run, False)
        except Exception:
            pass
        self.run_status_text = "正在停止…"
        self.run_status_detail = ""
        size = self.design_client_size()
        self._sync_chat_preview(size[0], size[1], False)
        self.win.invalidate()
        self.show_toast("正在停止 Codex…")

    def _on_codex_run_event(self, run):
        if self.closing or run is None:
            return
        if self.model_test_run is not None and run is self.model_test_run:
            if run.get("finished", False):
                self._finish_model_test(run)
            return
        if run is not self.active_run:
            return
        if run.get("finished", False):
            self._finish_active_run(run)
            return
        if run.get("cancelled", False):
            status_text = "正在停止…"
            status_detail = ""
        else:
            status_text = str(run.get("status_text", "") or "")
            status_detail = str(run.get("status_detail", "") or "")
        live_items = []
        for item in run.get("live_items", []):
            if item.get("kind") == "progress":
                continue
            text = str(item.get("text", ""))
            if text.strip() == "":
                continue
            live_items.append({
                "id": item.get("id", ""),
                "text": text,
                "done": bool(item.get("done", False)),
            })
        # 折叠期间首个可见步骤需要把灰色标题变成链接，之后的增量无需重排。
        has_activity = _has_activity(run["activity"]["steps"])
        changed = (run["activity"].get("expanded", False) or
                   has_activity != self.live_has_activity or
                   status_text != self.run_status_text or
                   status_detail != self.run_status_detail or
                   live_items != self.live_items)
        self.run_status_text = status_text
        self.run_status_detail = status_detail
        self.live_items = live_items
        self.live_has_activity = has_activity
        if changed:
            size = self.design_client_size()
            self._sync_chat_preview(size[0], size[1], False)
            self.win.invalidate()

    def _finish_active_run(self, run):
        if run is None or run is not self.active_run:
            return
        self.active_run = None
        self.live_items = []
        self.run_status_text = ""
        self.run_status_detail = ""
        submitted = self.pending_text
        self.pending_text = ""
        cancelled = run.get("cancelled", False)
        was_new = self.new_session or self.current_session is None
        old_session_id = ""
        if self.current_session is not None and not was_new:
            old_session_id = str(self.current_session.get("id", ""))
        target_id = str(run.get("thread_id", ""))
        if target_id == "":
            target_id = old_session_id
        cwd = str(run.get("cwd", ""))
        self._refresh_sessions(target_id, cwd, was_new)

        error_text = model_store.sanitize_text(
            str(run.get("error_text", "") or ""), self.model_store)
        warnings = run.get("warnings", [])
        if not cancelled and error_text == "" and run.get("exit_code", 0) != 0:
            if len(warnings) > 0:
                error_text = model_store.sanitize_text(
                    str(warnings[len(warnings) - 1]), self.model_store)
            else:
                error_text = "Codex CLI 返回退出码 " + str(
                    run.get("exit_code", -1))
        run_messages = []
        for item in run.get("messages", []):
            cleaned = model_store.sanitize_text(str(item), self.model_store)
            if cleaned.strip() != "":
                run_messages.append(cleaned)

        if was_new and self.current_session is None:
            self.messages = []
        if submitted != "":
            user = None
            for i in range(len(self.messages) - 1, -1, -1):
                if self.messages[i]["role"] == "user":
                    if self.messages[i]["text"].strip() == submitted.strip():
                        user = self.messages[i]
                    break
            if user is None:
                user = {"role": "user", "text": submitted}
                self.messages.append(user)

            # 会话可能还没写完，缺少步骤或耗时时沿用本次实时通知。
            saved = user.get("activity", {})
            current = run["activity"]
            if len(saved.get("steps", [])) == 0:
                saved["steps"] = current["steps"]
            if saved.get("duration_ms") is None:
                saved["duration_ms"] = current.get("duration_ms")
            saved["expanded"] = current.get("expanded", False)
            if saved["expanded"]:
                # 完成时切换到落盘数据，保留实时回复中已经展开的分组。
                for i in range(min(len(saved["steps"]), len(current["steps"]))):
                    source = current["steps"][i]
                    dest = saved["steps"][i]
                    if source["kind"] == dest["kind"]:
                        for key in ["expanded", "command_expanded", "tool_expanded", "output_expanded"]:
                            if source.get(key):
                                dest[key] = True
            user["activity"] = saved

        if cancelled:
            self.show_toast("已停止")
        elif error_text != "":
            self.messages.append({"role": "assistant",
                                  "text": "执行失败：" + error_text})
            self.show_toast("执行失败：" + _truncate_text(
                codex_data.collapse_text(error_text, 80), 60))
        else:
            need_append = len(run_messages) > 0
            if need_append and len(self.messages) > 0:
                last = self.messages[len(self.messages) - 1]
                if last.get("role", "") == "assistant":
                    need_append = False
            if need_append:
                for message in run_messages:
                    self.messages.append({"role": "assistant",
                                          "text": message})
            if len(warnings) > 0:
                warning = model_store.sanitize_text(
                    str(warnings[len(warnings) - 1]), self.model_store)
                self.show_toast(_truncate_text(
                    codex_data.collapse_text(warning, 80), 60))
            else:
                self.show_toast("Codex 已完成")
        if self.current_session is not None:
            self._update_session_from_text(submitted)
        self._refresh_filtered()
        size = self.design_client_size()
        self._sync_chat_preview(size[0], size[1], False)
        self.chat_list.notify()
        self.win.invalidate()

    def on_nav_chat(self, ev):
        self._activate_nav("chat")

    def on_nav_file(self, ev):
        self._activate_nav("files")

    def on_nav_model(self, ev):
        self._activate_nav("model")

    def make_project_row(self, index):
        return ui.load("layouts/project_row")

    def bind_project_row(self, view, index, path):
        current = codex_data.project_key(path) == codex_data.project_key(self.project["path"])
        title = view.find("projectTitle")
        title.text = self.menu_projects[index]["name"]
        title.foreground = PRIMARY_DARK if current else TEXT_DARK
        view.find("projectPath").text = path
        view.find("projectCurrent").visible = current

    def on_project_switch(self, ev):
        if self.nav_mode != "files" or not self.projects:
            return
        if self.project_menu.visible:
            self.close_project_menu(ev)
            return
        # 打开后即使会话刷新、项目重新排序，也按菜单里看到的路径切换。
        self.menu_projects = list(self.projects)
        paths = []
        for project in self.menu_projects:
            paths.append(project["path"])
        self.project_list.height = self.project_list.row_height * min(7, len(paths))
        self.project_popup.height = self.project_list.height + _px(10)
        self.project_list.items = paths
        self.project_list.selected = self.project_index
        self.project_menu.visible = True
        self.win.layout()
        self.win.invalidate()

    def close_project_menu(self, ev):
        self.project_menu.visible = False
        self.win.invalidate()

    def on_project_add(self, ev):
        path = os.filedialog.folder("选择项目文件夹", self.project["path"])
        if path:
            self._add_projects([path])

    def on_project_drop(self, paths):
        if self.project_dialog is not None or self.closing:
            return
        folders = _project_paths(paths, True)
        if not folders:
            return
        self.close_project_menu(None)
        content = ui.load("layouts/project_confirm")
        question = "将这个文件夹添加为新项目并切换过去吗？"
        if len(folders) > 1:
            question = "添加这 " + str(len(folders)) + " 个项目并切换到第一个项目吗？"
        elif self._find_project_index(folders[0]) >= 0:
            question = "该文件夹已在项目列表中，切换到这个项目吗？"
            content.find("confirm").text = "切换项目"
        content.find("question").text = question
        lines = []
        for folder in folders:
            line = ""
            width = 0
            for ch in folder:
                if width + _char_width(ch, 12) > 418:
                    lines.append(line)
                    line = "    "
                    width = 16
                line += ch
                width += _char_width(ch, 12)
            lines.append(line)
        folders_view = content.find("folders")
        folders_view.items = lines
        folders_view.row_height = 40 if len(lines) == 1 else 24
        folders_view.height = folders_view.row_height * min(5, len(lines))
        button_y = 74 + folders_view.height
        content.find("cancel").y = button_y
        content.find("confirm").y = button_y
        content.find("cancel").on_click = self.cancel_project_drop
        content.find("confirm").on_click = self.confirm_project_drop
        dialog = ui.window("添加项目")
        dialog.owner = self.win
        dialog.width = 520
        dialog.height = button_y + 52
        dialog.center_on_screen = True
        dialog.resizable = False
        dialog.maximizable = False
        dialog.set_content(content)
        dialog.key = self.on_project_dialog_key
        dialog.close = self.cancel_project_drop
        if not dialog.present():
            self.show_toast("无法打开项目确认窗口")
            return
        self.dropped_projects = folders
        self.project_dialog = dialog
        self.win.enabled = False

    def on_project_dialog_key(self, ev):
        if ev[0] == "Escape":
            self.cancel_project_drop(ev)
        elif ev[0] == "Return":
            self.confirm_project_drop(ev)

    def cancel_project_drop(self, ev):
        dialog = self.project_dialog
        if dialog is not None:
            self.project_dialog = None
            self.dropped_projects = []
            self.win.enabled = True
            dialog.close()

    def confirm_project_drop(self, ev):
        folders = self.dropped_projects
        self.cancel_project_drop(ev)
        if folders:
            self._add_projects(folders)

    def _add_projects(self, folders):
        # 对话框打开期间目录可能被移走，不能悄悄改为切换到下一项。
        paths = _project_paths(folders, True)
        if not paths or len(paths) != len(folders):
            self.show_toast("项目目录已不可用")
            return
        if not self._can_switch_project():
            return
        self.added_paths = _project_paths(self.added_paths + paths, False)
        self.projects = self._collect_projects()
        index = self._find_project_index(paths[0])
        if index < 0:
            self.show_toast("项目目录已不可用")
            return
        if self.picture_panel.visible:
            self.close_picture(None)
        self._switch_project(index)
        self._activate_nav("files")

    def on_project_select(self, row):
        if not self.project_menu.visible or row < 0 or row >= len(self.menu_projects):
            return
        self.close_project_menu(None)
        path = self.menu_projects[row]["path"]
        index = self._find_project_index(path)
        if index < 0 or not os.path.isdir(path):
            self.show_toast("项目目录已不可用")
            return
        if index != self.project_index and self._can_switch_project():
            self._switch_project(index)

    def _can_switch_project(self):
        if self.active_run is not None and not self.active_run.get("finished", False):
            self.show_toast("Codex 正在运行，请先停止或等待完成")
            return False
        return True

    def _switch_project(self, index):
        path = self.projects[index]["path"]
        try:
            saved = model_store.write_json_file(_project_settings_path(), {
                "paths": self.added_paths, "current": path})
        except Exception:
            saved = False
        if not saved:
            self.show_toast("无法保存项目设置，本次切换仅在当前窗口生效")
        if codex_data.project_key(self.project["path"]) == codex_data.project_key(path):
            self._apply_project(index)
            return
        # 草稿与原会话一起恢复，避免切换项目后误发送。
        key = codex_data.project_key(self.project["path"])
        session_id = self.current_session["id"] if self.current_session else ""
        self.project_drafts[key] = [session_id, self.composer_input.text]
        self._apply_project(index)
        draft = self.project_drafts.get(codex_data.project_key(path))
        self._load_project_sessions(draft[0] if draft else "", draft is not None and not draft[0])
        self._clear_composer()
        if draft and draft[1] and (not draft[0] or self._find_session_index(draft[0]) >= 0):
            self.composer_input.text = draft[1]
            self.on_composer_input(draft[1])
        self.pending_text = ""
        self.live_items = []
        self.run_status_text = ""
        self.run_status_detail = ""
        self.chat_preview.text = ""
        self.chat_document = ""
        self.win.invalidate()

    def _apply_project(self, index):
        project = self.projects[index]
        same_path = codex_data.project_key(self.project["path"]) == codex_data.project_key(project["path"])
        self.project_index = index
        self.project = project
        self.project_name.text = project["name"]
        if same_path:
            return
        self.file_model = codex_data.FileTreeModel(project.get("path", ""))
        self.current_file = None
        self.file_mode = "auto"
        self.file_scroll = 0
        self.editor_key = ""
        self.file_tree.items = self.file_model.items
        self.file_tree.expanded = False
        self.file_tree.selected = -1
        self.win.layout()
        size = self.design_client_size()
        self._sync_code_editor(size[0], size[1])
        self.win.layout()
        self.win.invalidate()

    def _activate_nav(self, mode):
        if mode != "chat" and mode != "files" and mode != "model":
            return
        if self.model_modal != "":
            self._close_model_modal()
        if self.nav_mode != mode:
            self.nav_mode = mode
            if self.search_text != "":
                self.search_input.text = ""
                self.search_text = ""
                self.query = ""
            self._refresh_filtered()
            self.hover = ""
        chat_active = self.nav_mode == "chat"
        file_active = self.nav_mode == "files"
        model_active = self.nav_mode == "model"
        self.chat_list.visible = chat_active
        self.file_tree.visible = file_active
        self.project_menu.visible = False
        self.project_info.visible = file_active
        self.project_switch.visible = file_active
        self.project_add.visible = file_active
        self.search_input.visible = chat_active
        self.composer_input.visible = chat_active
        self.icon_search.visible = chat_active
        self.icon_plus.visible = chat_active
        self.icon_chat_menu.visible = chat_active
        self.tool_smile.visible = chat_active
        self.tool_cube.visible = chat_active
        self.tool_folder.visible = chat_active
        self.tool_scissors.visible = chat_active
        self.tool_mic.visible = chat_active
        self.tool_voice.visible = chat_active
        self.chat_preview.selection = None
        chat_icon = "nav_chat_fill.svg" if chat_active else "nav_chat.svg"
        file_icon = "nav_file_fill.svg" if file_active else "icon_folder.svg"
        model_icon = "nav_model_fill.svg" if model_active else "nav_model.svg"
        self.nav_chat.icon = self.icons[chat_icon]
        self.nav_file.icon = self.icons[file_icon]
        self.nav_model.icon = self.icons[model_icon]
        self.nav_chat.foreground = NAV_ACTIVE if chat_active else NAV_INACTIVE
        self.nav_chat.hover_foreground = (NAV_ACTIVE_HOVER if chat_active
                                          else NAV_INACTIVE_HOVER)
        self.nav_file.foreground = NAV_ACTIVE if file_active else NAV_INACTIVE
        self.nav_file.hover_foreground = (NAV_ACTIVE_HOVER if file_active
                                          else NAV_INACTIVE_HOVER)
        self.nav_model.foreground = NAV_ACTIVE if model_active else NAV_INACTIVE
        self.nav_model.hover_foreground = (NAV_ACTIVE_HOVER if model_active
                                           else NAV_INACTIVE_HOVER)
        size = self.design_client_size()
        self._sync_chat_preview(size[0], size[1], False)
        self._sync_code_editor(size[0], size[1])
        self._sync_model_inputs(size[0], size[1])
        self.win.layout()
        self.win.invalidate()

    def on_nav_settings(self, ev):
        self.show_toast("设置")

    def on_surface_click(self, ev):
        pos = self.design_pos(ev)
        x = pos[0]
        y = pos[1]
        size = self.design_client_size()
        width = size[0]
        height = size[1]
        right = width - 4
        input_top = _input_top(height)

        nav = _nav_hit(x, y)
        if nav != "":
            if nav == "nav_file":
                self._activate_nav("files")
            elif nav == "nav_chat":
                self._activate_nav("chat")
            elif nav == "nav_model":
                self._activate_nav("model")
            return

        if self.nav_mode == "chat":
            if _in_rect(x, y, 274, 40, 32, 34):
                self._new_codex_session()
                return
            if _in_rect(x, y, right - 72, 40, 52, 32):
                self._refresh_sessions("", "", self.new_session)
                size = self.design_client_size()
                self._sync_chat_preview(size[0], size[1], False)
                self.chat_list.notify()
                self.win.invalidate()
                self.show_toast("已刷新会话列表")
                return

        if self.nav_mode == "model":
            if self.model_modal != "":
                key = self._model_modal_button_at(x, y, width, height)
                if key == "modal_cancel":
                    self._close_model_modal()
                    self._sync_model_inputs(width, height)
                    self.win.layout()
                elif key == "modal_confirm":
                    if (self.model_modal == "confirm_provider" or
                            self.model_modal == "confirm_model"):
                        self._delete_model_entity()
                    else:
                        self._save_model_modal()
                    self._sync_model_inputs(width, height)
                    self.win.layout()
                self.win.invalidate()
                return
            key = self._model_page_button_at(x, y, width, height)
            if key != "":
                self._on_model_page_button(key)
                self._sync_model_inputs(width, height)
                self.win.layout()
                self.win.invalidate()
                return
            g = _model_page_geometry(width, height)
            if y >= g["list_y"] and y < g["list_y"] + g["list_h"]:
                if x >= g["p_x"] and x < g["p_x"] + g["col_w"]:
                    providers = self.model_store.get("providers", [])
                    index = int((y - g["list_y"] +
                                 self.model_provider_scroll) //
                                MODEL_PROVIDER_ROW_H)
                    if index >= 0 and index < len(providers):
                        self._select_provider_index(index)
                        self.win.invalidate()
                    return
                if x >= g["m_x"] and x < g["m_x"] + g["col_w"]:
                    provider = self._provider_at_selection()
                    if provider is None:
                        return
                    models = provider.get("models", [])
                    index = int((y - g["list_y"] +
                                 self.model_model_scroll) //
                                MODEL_MODEL_ROW_H)
                    if index >= 0 and index < len(models):
                        self.model_selected_model = index
                        self.win.invalidate()
                    return
            return

        if self.nav_mode == "files":
            node = self.current_file
            if (node is not None and not node["dir"]
                    and not _is_text_name(node["name"])):
                geo = _file_preview_geometry(width, height)
                content_y = geo["body_y"]
                btns = _file_notice_buttons(geo, content_y)
                for b in btns:
                    if _in_rect(x, y, b["x"], b["y"], b["w"], b["h"]):
                        if self.file_mode != b["key"]:
                            self.file_mode = b["key"]
                            self._start_async_file_read(node)
                            self.file_scroll = 0
                            self._sync_code_editor(width, height)
                            self.win.layout()
                            self.win.invalidate()
                        return
            return

        if self.nav_mode != "chat":
            return
        sx = _send_x(width)
        if _in_rect(x, y, sx, input_top + 116, 48, 27):
            if (self.active_run is not None and
                    not self.active_run.get("finished", False)):
                self._stop_active_run()
            else:
                self.on_composer_submit(self.composer_input.text)
            return

        tool = _tool_hit(x, y, input_top, sx)
        if tool == "smile":
            self.composer_input.text = self.composer_input.text + "[微笑]"
            self.composer_text = self.composer_input.text
            self.composer_active = self.composer_text.strip() != ""
            self.win.invalidate()
        elif tool == "cube":
            self.show_toast("小程序面板")
        elif tool == "folder":
            self.show_toast("发送文件")
        elif tool == "scissors":
            if self.composer_input.text != "":
                self._clear_composer()
                self.show_toast("已剪切输入内容")
            else:
                self.show_toast("截图 (Ctrl+Alt+A)")
        elif tool == "mic":
            self.show_toast("按住说话")
        elif tool == "voice":
            self.show_toast("语音输入")

    def on_close(self, ev):
        if self.closing:
            return
        self.closing = True
        self.cancel_project_drop(None)
        run = self.active_run
        if run is not None:
            try:
                if not run.get("finished", False):
                    self.codex.stop_run(run, True)
                self.codex.cleanup_run(run)
            except Exception:
                pass
            self.active_run = None
        test_run = self.model_test_run
        if test_run is not None:
            try:
                if not test_run.get("finished", False):
                    self.codex.stop_run(test_run, True)
                self.codex.cleanup_run(test_run)
            except Exception:
                pass
            self.model_test_run = None
        try:
            self.codex.shutdown()
        except Exception:
            pass
        try:
            self.codex.cleanup_stale()
        except Exception:
            pass
        self.win.close()

    def show_toast(self, text):
        self.toast = text
        self.toast_until = time.time() + 1.8
        self.win.after(1850, self.clear_toast)
        self.win.invalidate()

    def clear_toast(self, ev):
        if self.toast == "":
            return
        remain = int((self.toast_until - time.time()) * 1000.0 + 0.5)
        if remain > 10:
            self.win.after(remain, self.clear_toast)
            return
        self.toast = ""
        self.win.invalidate()

    def on_resize(self, ev):
        self.sync_chrome()
        self.win.invalidate()


def main():
    app = AgentClientApp()
    app.run()


if __name__ == "__main__":
    main()
