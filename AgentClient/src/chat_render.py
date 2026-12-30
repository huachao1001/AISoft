"""聊天内容转换为 MarkdownPreview 结构化块。"""

import os
import fs
import ui
import agentui
import src.codex_data as codex_data
from src.common import *
from src.common import _elapsed_text, _truncate_text, _text_width


def _has_activity(steps):
    # 开始通知可能早于首段文字，空摘要和空进度不显示展开箭头。
    for step in steps:
        if "text" not in step or step["text"].strip() != "":
            return True
    return False

def _activity_icon(kind):
    return "![ ](icon:" + kind + ")"

def _activity_arrow(expanded):
    # 折叠箭头使用同一套 SVG 资源，alt 文本保留可复制的尖括号。
    return "![⌄](icon:down)" if expanded else "![›](icon:right)"

def _activity_header(title, icon, target, url, links):
    if target is None:
        return ["fold", title, icon, "", False]
    links[url] = target
    return ["fold", title, icon, url, target.get("expanded", False)]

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

def _measure_text(text, size, dpi):
    try:
        pixel = int(size * dpi / 96)
        if pixel < 1:
            pixel = 1
        width = agentui.measure_text(text, pixel, False, False, False,
                                     "Microsoft YaHei UI")
        if dpi != 96:
            return width * 96.0 / dpi
        return width
    except Exception:
        return _text_width(text, size)

def _px_design(value, dpi):
    return int(value * dpi / 96) * 96.0 / dpi

def _entry_available(width, reserve, dpi):
    # entry 块左右各 7px 内边距，图标 14px，图标后两个空格。
    available = (width - 2 * _px_design(7, dpi) - _px_design(14, dpi) -
                 _measure_text("  ", 13, dpi) - reserve)
    return max(1, available)

def _fit_text(text, limit, dpi):
    if len(text) > 2000:
        text = text[:2000]
    if _measure_text(text, 13, dpi) <= limit:
        return text
    ellipsis = "…"
    available = limit - _measure_text(ellipsis, 13, dpi)
    if available <= 0:
        return ellipsis
    low = 0
    high = len(text)
    while low < high:
        mid = (low + high + 1) // 2
        if _measure_text(text[:mid], 13, dpi) <= available:
            low = mid
        else:
            high = mid - 1
    if low <= 0:
        return ellipsis
    return text[:low] + ellipsis

def _entry(kind, text, width, target="", reserve=0, dpi=96):
    text = _fit_text(text, _entry_available(width, reserve, dpi), dpi)
    value = _trace_literal(text, False)
    if target != "":
        if kind == "tool":
            value = "⟪" + value + "⟫"
        value = "[" + value + "](" + target + ")"
    return "![ ](entry:" + kind + ")  " + value

def _arrow_reserve(dpi):
    return _measure_text(" ", 13, dpi) + _px_design(14, dpi)

def _command_entry(step, prefix, width, url, links, include_body=True, dpi=96):
    command = step["label"]
    # 折叠标题把多行脚本压成单行并尽量填满可用宽度。展开后仍使用原始脚本。
    preview = codex_data.collapse_text(command, 0)
    label = prefix + preview
    if "\n" not in command and _measure_text(label, 13, dpi) <= _entry_available(width, 0, dpi):
        return _entry("command", label, width, "", 0, dpi)
    entry = _entry("command", label, width, url, _arrow_reserve(dpi), dpi)
    links[url] = step
    arrow = _activity_arrow(step.get("command_expanded", False))
    # 箭头紧随命令行，文字和箭头指向同一个活动链接。
    entry += " [" + arrow + "](" + url + ")"
    if not step.get("command_expanded", False):
        return entry
    return entry + (_literal_block(command, _script_language(command, "command")) if include_body else "")

def _script_language(text, kind="command"):
    value = str(text)
    lower = value.lower()
    if lower.find("#!/usr/bin/env python") == 0 or lower.find("#!/usr/bin/python") == 0:
        return "python"
    if lower.find("#!/bin/bash") == 0 or lower.find("#!/bin/sh") == 0 or lower.find("#!/usr/bin/env bash") == 0:
        return "shell"
    if lower.find("#!/usr/bin/env pwsh") == 0 or lower.find("#!/usr/bin/pwsh") == 0:
        return "powershell"
    if kind == "script":
        if lower.find("def ") >= 0 or lower.find("import ") >= 0 or lower.find("from ") >= 0 or lower.find("print(") >= 0:
            return "python"
        if lower.find("function ") >= 0 or lower.find("const ") >= 0 or lower.find("let ") >= 0 or lower.find("=>") >= 0 or lower.find("console.log") >= 0 or lower.find("require(") >= 0:
            return "javascript"
    markers = ["$env:", "$outputencoding", "$true", "$false", "$null", "$_",
               "get-content", "get-childitem", "select-object", "where-object",
               "foreach-object", "write-output", "set-content", "get-item",
               "literalpath", "select-string", "get-filehash", "get-location",
               "new-object", "invoke-webrequest", "convertto-json",
               "convertfrom-json", "powershell", "pwsh", "start-process",
               "stop-process", "test-path", "remove-item", "copy-item",
               "move-item", "new-item"]
    for marker in markers:
        if marker in lower:
            return "powershell"
    if kind == "command":
        if lower.find("@echo") == 0 or "%1" in lower or "%~dp0" in lower or lower.find("cmd /c") == 0 or lower.find("cmd.exe") == 0:
            return "batch"
        if lower.find("bash ") == 0 or lower.find("sh ") == 0 or lower.find("zsh ") == 0:
            return "shell"
        if "|" in value or ";" in value or "$" in value:
            return "powershell"
    elif kind == "script" and ("|" in value or ";" in value or "$" in value):
        return "powershell"
    return ""

def _literal_block(value, language=""):
    fence = "```"
    while fence in value:
        fence += "`"
    return "\n\n" + fence + language + "\n" + value + "\n" + fence + "\n"

def _tool_name(step):
    server = step.get("server", "")
    name = step.get("label", "")
    if server and name.lower().startswith(server.lower() + "_"):
        name = name[len(server) + 1:]
    return (server + " " + name).strip() or "工具"

def _tool_body(step, url, links):
    body = ""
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
        language = _script_language(value, "script") if key == "script" else ""
        body += "\n\n> " + title + _literal_block(value, language)
    return body

def _tool_entry(step, prefix, width, url, links, include_body=True, dpi=96):
    label = prefix + _tool_name(step)
    if not (step.get("script") or step.get("query") or step.get("output")):
        return _entry("tool", label, width, "", 0, dpi)
    links[url] = step
    opened = step.get("tool_expanded", False)
    arrow = _activity_arrow(opened)
    entry = _entry("tool", label, width, url, _arrow_reserve(dpi), dpi) + " [" + arrow + "](" + url + ")"
    if not opened:
        return entry
    return entry + (_tool_body(step, url, links) if include_body else "")

def _thumbnail(images, kind, name, source):
    alias = kind + ":" + str(len(images))
    images[alias] = source
    return "[![" + name + "](" + alias + ")](" + alias + ")"

def _group_parts(parts, steps, url, links, images, width, dpi=96):
    counts = {}
    files = []
    details = []
    thumbnails = []
    detail_index = 0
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
                        details.append(("entry", _entry(kind, path, width, target, 0, dpi)))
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
                target = url + "/command/" + str(detail_index)
                detail_index += 1
                details.append(("entry", _command_entry(step, prefix, width, target, links,
                                                        False, dpi)))
                if step.get("command_expanded", False):
                    # 展开内容紧跟对应的命令行；块级角色才能把围栏代码渲染成代码块。
                    label = step.get("label", "")
                    details.append(("entries", _literal_block(label, _script_language(label, "command"))))
            elif kind == "tool":
                target = url + "/tool/" + str(detail_index)
                detail_index += 1
                details.append(("entry", _tool_entry(step, prefix, width, target, links,
                                                     False, dpi)))
                if step.get("tool_expanded", False):
                    details.append(("entries", _tool_body(step, target, links)))
            else:
                details.append(("entry", _entry(kind, prefix + label, width, "", 0, dpi)))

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
        details.append(("entry", "  ".join(thumbnails)))
    if len(details) > 0:
        for role, detail in details:
            parts.append([role, detail])

def _all_same_tool(steps, name):
    for step in steps:
        if step["kind"] != "tool" or _tool_name(step) != name:
            return False
    return True

def _activity_parts(parts, activity, links, running, url, images, width, dpi=96):
    steps = activity.get("steps", [])
    ms = activity.get("duration_ms", None)
    title = "正在思考" if running else "思考过程"
    if ms is not None:
        title = "用时 " + _elapsed_text(ms)
    # ChatGPT 把思考摘要和工具活动当成两种不同的消息块。思考摘要默认
    # 收起，命令、工具、文件和图片则保留各自的灰色活动卡片，让用户能
    # 看到这一回合确实做了什么，并按需展开某一组详情。
    thinking_kinds = ["progress", "summary", "choice"]
    operation_kinds = ["files", "command", "tool", "image", "search"]
    has_thinking = False
    has_operations = False
    for step in steps:
        kind = step.get("kind", "")
        if kind in thinking_kinds:
            if kind == "choice" or str(step.get("text", "")).strip() != "":
                has_thinking = True
        elif kind in operation_kinds:
            has_operations = True

    if has_thinking:
        parts.append(_activity_header(title, "", activity, url, links))
    elif running:
        # 实时回合始终显示状态。只有已经有操作或非空摘要时才让它成为
        # 外层折叠入口，空摘要阶段保持纯状态行，避免产生无效链接。
        target = activity if has_operations or _has_activity(steps) else None
        parts.append(_activity_header(title, "", target, url if target is not None else "", links))
    elif ms is not None and not has_operations:
        # 没有可展开的思考内容时，耗时只是状态行，不要伪装成可点击的
        # 整块折叠按钮。操作组会在下面独立显示。
        parts.append(_activity_header(title, "", None, "", links))

    # 思考内容只受外层“思考过程”按钮控制。上下文压缩单独显示为状态胶囊，
    # 不把压缩摘要或内部内容混入助手正文。
    if has_thinking and activity.get("expanded", False):
        for step in steps:
            kind = step.get("kind", "")
            if kind in ["progress", "summary"]:
                text = str(step.get("text", ""))
                if text.strip() != "":
                    parts.append(["trace", text])
            elif kind == "choice":
                parts.append(["trace", "已选择 " + _trace_literal(step.get("text", ""))])

    # 上下文压缩是会话中的可见状态。实时 item/started 会标记 active，历史
    # compact 事件则显示完成态，按普通活动行对齐展示。
    for step in steps:
        if step.get("kind") != "compact":
            continue
        label = "上下文压缩中" if step.get("active", False) else "上下文已自动压缩"
        parts.append(["compact", "![ ](icon:compact)  " + label])

    # 同一回合的查看记录合成一个图库，放在首次查看的位置。操作组不再受
    # 外层思考块的 expanded 状态影响，组标题始终可见，详情由组自身控制。
    gallery = []
    for step in steps:
        if step.get("kind") == "image":
            gallery.append(step)
    gallery_rendered = False
    i = 0
    while i < len(steps):
        step = steps[i]
        kind = step.get("kind", "")
        if kind in thinking_kinds or kind == "compact":
            i += 1
        elif kind == "image":
            if not gallery_rendered and gallery:
                _group_parts(parts, gallery, url + "/images", links, images, width, dpi)
                gallery_rendered = True
            i += 1
        elif kind in operation_kinds:
            j = i + 1
            while (j < len(steps) and
                   steps[j].get("kind", "") in operation_kinds and
                   _group_type(steps[j].get("kind", "")) == _group_type(kind)):
                j += 1
            _group_parts(parts, steps[i:j], url + "/" + str(i), links, images, width, dpi)
            i = j
        else:
            i += 1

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
        icon_value = {"image": picture, "tint": "#00000000" if name in ["down", "right"] else CHAT_HINT}
        if name in ["down", "right"]:
            icon_value["width"] = 14
            icon_value["height"] = 14
            icon_value["margin_y"] = 4
        icons["icon:" + name] = icon_value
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
    if source.split(".")[-1].lower() not in IMAGE_EXTS:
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
            sources[alias] = loaded[source]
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
    parts.append(["attachments", "  ".join(thumbnails)])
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
        parts.append(["assistant", text])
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
                            parts.append(["assistant", prefix])
                        key = "agentclient:output/" + str(len(links))
                        links[key] = {"kind": "file", "path": path}
                        name = path.split("/")[-1]
                        parts.append(["output", name, key])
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
        parts.append(["assistant", tail])

def _chat_parts(messages, pending_text, live_items, status_text, status_detail,
                run, links, images=None, width=736, dpi=96):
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
        text = str(item.get("text", "")).replace("\r\n", "\n").replace("\r", "\n")
        if role == "user" and item.get("images"):
            text = _user_attachments(parts, images, item["images"], text)
        if text != "" and role == "assistant":
            _assistant_parts(parts, text, links)
        elif text != "":
            parts.append([role, text])
        if role == "user" and "activity" in item:
            _activity_parts(parts, item["activity"], links, item.get("running", False),
                            "agentclient:activity/" + str(turn), images, width, dpi)
            turn += 1
    if status_text != "":
        parts.append(["status", _truncate_text(status_text, 68)])
        if status_detail != "":
            parts.append(["detail", _truncate_text(status_detail, 108)])

    return parts
