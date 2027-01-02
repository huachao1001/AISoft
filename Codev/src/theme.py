"""主题、语言高亮和项目设置配置。"""

import json
import os
import os.path

import fs

import src.codex_data as codex_data
import src.model_store as model_store


def _highlight_config_path():
    return os.path.join(_theme_data_dir(), "highlight.json")

def _project_settings_path():
    return os.path.join(model_store.data_dir(), "projects.json")

def _view_modes_path():
    return os.path.join(model_store.data_dir(), "view_modes.json")

def _load_view_modes():
    data = model_store.read_json_file(_view_modes_path()) or {}
    raw = data.get("modes", data)
    result = {}
    if isinstance(raw, dict):
        for key in raw:
            value = raw[key]
            if isinstance(value, str) and value != "":
                result[str(key).lower()] = value
    return result

def _save_view_modes(modes):
    data = {}
    if isinstance(modes, dict):
        for key in modes:
            value = modes[key]
            if isinstance(value, str) and value != "":
                data[str(key).lower()] = value
    return model_store.write_json_file(_view_modes_path(), {"modes": data})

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

def theme_choices():
    """列出可选编辑器主题：内置主题在前，本地 themes 目录的自定义主题在后。"""
    result = []
    builtin_order = ["vscode-light", "vscode-dark", "monokai", "solarized-light"]
    for key in builtin_order:
        source = BUILTIN_THEMES.get(key, None)
        if not isinstance(source, dict):
            continue
        colors = source.get("colors", {})
        result.append({
            "key": key,
            "name": str(source.get("name", key)),
            "type": str(source.get("type", "light")),
            "custom": False,
            "background": str(colors.get("editor_background", "#FFFFFF")),
            "keyword": str(colors.get("keyword", "#0000FF")),
            "string": str(colors.get("string", "#A31515")),
            "comment": str(colors.get("comment", "#008000")),
        })
    directory = _themes_dir()
    if os.path.isdir(directory):
        names = os.listdir(directory)
        if names is not None:
            for name in sorted(names):
                if not str(name).lower().endswith(".json"):
                    continue
                key = str(name)[:-5]
                if key.lower() in BUILTIN_THEMES:
                    continue
                raw = _read_json_file(os.path.join(directory, name))
                if not isinstance(raw, dict):
                    continue
                resolved = _build_theme(raw, 0)
                colors = resolved.get("colors", {})
                result.append({
                    "key": key,
                    "name": str(resolved.get("name", key)),
                    "type": str(resolved.get("type", "light")),
                    "custom": True,
                    "background": str(colors.get("editor_background", "#FFFFFF")),
                    "keyword": str(colors.get("keyword", "#0000FF")),
                    "string": str(colors.get("string", "#A31515")),
                    "comment": str(colors.get("comment", "#008000")),
                })
    return result

def current_theme_key():
    """读取当前配置引用的主题键，未配置时返回默认浅色主题。"""
    data = _read_json_file(_theme_config_path())
    if data is None:
        data = _read_json_file(_highlight_config_path())
    if isinstance(data, dict):
        ref = data.get("theme", None)
        if isinstance(ref, str) and ref.strip() != "":
            return ref.strip()
    return "vscode-light"

def save_theme_selection(key):
    """把用户选择的主题键写入 theme.json，返回是否保存成功。"""
    if not isinstance(key, str) or key.strip() == "":
        return False
    target = key.strip()
    found = None
    choices = theme_choices()
    i = 0
    while i < len(choices):
        if choices[i].get("key", "") == target:
            found = target
            break
        i = i + 1
    if found is None:
        return False
    # 选择内置或自定义主题时写回引用键，让文件编辑器与聊天代码块立即统一配色。
    return model_store.write_json_file(_theme_config_path(), {"theme": found})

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
