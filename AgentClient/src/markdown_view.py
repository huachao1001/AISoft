"""聊天区 Markdown 渲染：把 AI 回复解析为自绘文本行与色块。

用户消息仍由 main.py 的 _add_message 画成气泡；AI 回复不走气泡，而是
调用本模块的 add_markdown 直接按 Markdown 排版到聊天区：

- 块级：标题、段落、围栏代码块、引用、无序/有序/任务列表、表格、分隔线
- 行内：粗体（双描边模拟）、斜体、删除线、行内代码、链接、自动链接

模块只依赖传入的 model（lines / blocks）与纯 Python，不依赖 ui，便于单测。
"""

MD_BODY = "#1F1F24"
MD_STRONG = "#111114"
MD_MUTED = "#6E6E76"
MD_INLINE_CODE = "#B23A48"
MD_LINK = "#1F6FEB"
MD_CODE_TEXT = "#24292F"
MD_CODE_BG = "#F1F2F5"
MD_CODE_BORDER = "#E2E4E9"
MD_QUOTE_TEXT = "#55555D"
MD_QUOTE_BAR = "#C9CDD5"
MD_RULE = "#E2E3E7"
MD_TABLE_SEP = "#B8BAC2"

BODY_SIZE = 14
BODY_LINE_H = 21
CODE_SIZE = 13
CODE_LINE_H = 19
HEADING_SIZES = [20, 18, 16, 15, 14, 14]
INLINE_ESCAPABLE = "\\`*_{}[]()#+-.!~|>"


def char_width(ch, size):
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


def text_width(text, size):
    total = 0.0
    for ch in text:
        total = total + char_width(ch, size)
    return total


def _is_word_char(ch):
    code = ord(ch)
    return ((code >= 48 and code <= 57) or
            (code >= 65 and code <= 90) or
            (code >= 97 and code <= 122) or code == 95)


def _is_digit_char(ch):
    code = ord(ch)
    return code >= 48 and code <= 57


def _find_from(text, sub, start):
    if start <= 0:
        return text.find(sub)
    if start >= len(text):
        return -1
    pos = text[start:].find(sub)
    if pos < 0:
        return -1
    return start + pos


def _starts_at(text, sub, start):
    if start < 0 or start + len(sub) > len(text):
        return False
    return text[start:start + len(sub)] == sub


def _push_char(chars, colors, bolds, ch, color, bold):
    chars.append(ch)
    colors.append(color)
    bolds.append(bold)


def _parse_inline_into(text, base_color, base_bold, chars, colors, bolds):
    n = len(text)
    i = 0
    while i < n:
        ch = text[i]
        if ch == "\\" and i + 1 < n and text[i + 1] in INLINE_ESCAPABLE:
            _push_char(chars, colors, bolds, text[i + 1], base_color,
                       base_bold)
            i = i + 2
            continue
        if ch == "`":
            tick = 1
            while i + tick < n and text[i + tick] == "`":
                tick = tick + 1
            fence = "`" * tick
            end = _find_from(text, fence, i + tick)
            if end >= 0:
                inner = text[i + tick:end]
                if (len(inner) >= 2 and inner.startswith(" ") and
                        inner.endswith(" ") and inner.strip() != ""):
                    inner = inner[1:len(inner) - 1]
                for c in inner:
                    _push_char(chars, colors, bolds, c, MD_INLINE_CODE,
                               base_bold)
                i = end + tick
                continue
            k = 0
            while k < tick:
                _push_char(chars, colors, bolds, "`", base_color, base_bold)
                k = k + 1
            i = i + tick
            continue
        if ch == "[" or (ch == "!" and i + 1 < n and text[i + 1] == "["):
            is_image = ch == "!"
            label_start = i + 2 if is_image else i + 1
            end_label = _find_from(text, "]", label_start)
            if (end_label >= 0 and end_label + 1 < n and
                    text[end_label + 1] == "("):
                end_url = _find_from(text, ")", end_label + 2)
                if end_url >= 0:
                    label = text[label_start:end_label]
                    url = text[end_label + 2:end_url].strip()
                    if is_image:
                        shown = label.strip()
                        if shown == "":
                            shown = "图片"
                        for c in shown:
                            _push_char(chars, colors, bolds, c, MD_LINK,
                                       base_bold)
                    else:
                        _parse_inline_into(label, MD_LINK, base_bold, chars,
                                           colors, bolds)
                    if url != "" and (is_image or url != label.strip()):
                        tail = " (" + url + ")"
                        for c in tail:
                            _push_char(chars, colors, bolds, c, MD_MUTED,
                                       base_bold)
                    i = end_url + 1
                    continue
        if ch == "<":
            end = _find_from(text, ">", i + 1)
            if end > i + 1:
                inner = text[i + 1:end]
                if (inner.startswith("http://") or
                        inner.startswith("https://") or
                        inner.startswith("mailto:") or
                        ("@" in inner and " " not in inner)):
                    for c in inner:
                        _push_char(chars, colors, bolds, c, MD_LINK,
                                   base_bold)
                    i = end + 1
                    continue
        is_url_start = False
        if _starts_at(text, "http://", i) or _starts_at(text, "https://", i):
            if i == 0 or text[i - 1] in " \t\n([<\"'":
                is_url_start = True
        if is_url_start:
            j = i
            while j < n and text[j] not in " \t\n<>\"'":
                j = j + 1
            url = text[i:j]
            while len(url) > 0 and url[len(url) - 1] in ".,;:!?":
                url = url[:len(url) - 1]
                j = j - 1
            while len(url) > 0 and url[len(url) - 1] == ")" and "(" not in url:
                url = url[:len(url) - 1]
                j = j - 1
            for c in url:
                _push_char(chars, colors, bolds, c, MD_LINK, base_bold)
            i = j
            continue
        if _starts_at(text, "***", i) or _starts_at(text, "___", i):
            delim = text[i:i + 3]
            end = _find_from(text, delim, i + 3)
            if end > i + 3:
                _parse_inline_into(text[i + 3:end], base_color, True, chars,
                                   colors, bolds)
                i = end + 3
                continue
        if _starts_at(text, "**", i) or _starts_at(text, "__", i):
            delim = text[i:i + 2]
            word_block = (delim == "__" and i > 0 and
                          _is_word_char(text[i - 1]))
            if not word_block:
                end = _find_from(text, delim, i + 2)
                if end > i + 2:
                    _parse_inline_into(text[i + 2:end], base_color, True,
                                       chars, colors, bolds)
                    i = end + 2
                    continue
        if _starts_at(text, "~~", i):
            end = _find_from(text, "~~", i + 2)
            if end > i + 2:
                _parse_inline_into(text[i + 2:end], MD_MUTED, base_bold,
                                   chars, colors, bolds)
                i = end + 2
                continue
        if ch == "*" or ch == "_":
            can_open = i + 1 < n and text[i + 1] not in " \t"
            if ch == "_" and i > 0 and _is_word_char(text[i - 1]):
                can_open = False
            if can_open:
                end = _find_from(text, ch, i + 1)
                can_close = end > i + 1 and text[end - 1] not in " \t"
                if can_close and ch == "_" and end + 1 < n and _is_word_char(
                        text[end + 1]):
                    can_close = False
                if can_close:
                    _parse_inline_into(text[i + 1:end], base_color, base_bold,
                                       chars, colors, bolds)
                    i = end + 1
                    continue
        _push_char(chars, colors, bolds, ch, base_color, base_bold)
        i = i + 1


def parse_inline(text, base_color, base_bold):
    chars = []
    colors = []
    bolds = []
    _parse_inline_into(text, base_color, base_bold, chars, colors, bolds)
    plain = "".join(chars)
    spans = []
    idx = 0
    total = len(chars)
    while idx < total:
        start = idx
        col = colors[idx]
        bd = bolds[idx]
        idx = idx + 1
        while idx < total and colors[idx] == col and bolds[idx] == bd:
            idx = idx + 1
        spans.append([start, idx, col, bd])
    return [plain, spans]


def _add_line(model, text, segments, x, y, size, color, h, max_w, bold):
    line = {
        "text": text,
        "x": x,
        "y": y,
        "size": size,
        "color": color,
        "h": h,
        "max_w": max_w,
        "segments": segments,
        "doc_start": 0,
    }
    if bold:
        line["bold"] = True
    model["lines"].append(line)


def _line_segments(plain, colors, bolds, lstart, lend, line_x, size,
                   base_color, base_bold):
    uniform = True
    idx = lstart
    while idx < lend:
        if colors[idx] != base_color or bolds[idx] != base_bold:
            uniform = False
            break
        idx = idx + 1
    if uniform:
        return None
    segs = []
    idx = lstart
    while idx < lend:
        seg_start = idx
        col = colors[idx]
        bd = bolds[idx]
        idx = idx + 1
        while idx < lend and colors[idx] == col and bolds[idx] == bd:
            idx = idx + 1
        seg_x = line_x + text_width(plain[lstart:seg_start], size)
        segs.append([seg_x, plain[seg_start:idx], col, bd])
    return segs


def _add_runs(model, plain, spans, x, top, first_w, cont_x, cont_w,
              size, line_h, base_color, base_bold):
    if first_w < 20:
        first_w = 20
    if cont_w < 20:
        cont_w = 20
    total = len(plain)
    if total == 0:
        _add_line(model, "", None, x, top, size, base_color, line_h,
                  first_w, base_bold)
        return top + line_h
    colors = []
    bolds = []
    idx = 0
    while idx < total:
        colors.append(base_color)
        bolds.append(base_bold)
        idx = idx + 1
    for sp in spans:
        start = sp[0]
        end = sp[1]
        if start < 0:
            start = 0
        if end > total:
            end = total
        idx = start
        while idx < end:
            colors[idx] = sp[2]
            bolds[idx] = sp[3]
            idx = idx + 1
    y = top
    line_start = 0
    line_x = x
    limit = first_w
    width = 0.0
    i = 0
    while i < total:
        ch = plain[i]
        cw = char_width(ch, size)
        if i > line_start and width + cw > limit:
            segs = _line_segments(plain, colors, bolds, line_start, i,
                                  line_x, size, base_color, base_bold)
            _add_line(model, plain[line_start:i], segs, line_x, y, size,
                      base_color, line_h, limit, base_bold)
            y = y + line_h
            line_start = i
            line_x = cont_x
            limit = cont_w
            width = 0.0
        width = width + cw
        i = i + 1
    segs = _line_segments(plain, colors, bolds, line_start, total, line_x,
                          size, base_color, base_bold)
    _add_line(model, plain[line_start:total], segs, line_x, y, size,
              base_color, line_h, limit, base_bold)
    return y + line_h


def _add_inline(model, text, x, top, max_w, size, line_h, base_color,
                base_bold):
    parsed = parse_inline(text, base_color, base_bold)
    return _add_runs(model, parsed[0], parsed[1], x, top, max_w, x, max_w,
                     size, line_h, base_color, base_bold)


def _heading(raw):
    s = raw.lstrip()
    count = 0
    while count < len(s) and count < 6 and s[count] == "#":
        count = count + 1
    if count == 0:
        return None
    if count < len(s) and s[count] != " " and s[count] != "\t":
        return None
    text = s[count:].strip()
    end = len(text)
    while end > 0 and text[end - 1] == "#":
        end = end - 1
    if end < len(text) and (end == 0 or text[end - 1] == " " or
                            text[end - 1] == "\t"):
        text = text[:end].strip()
    return [count, text]


def _fence(raw):
    s = raw.lstrip()
    if len(s) < 3:
        return None
    if s[0] != "`" and s[0] != "~":
        return None
    ch = s[0]
    count = 0
    while count < len(s) and s[count] == ch:
        count = count + 1
    if count < 3:
        return None
    return [ch, count, s[count:].strip()]


def _is_fence_close(raw, ch, count):
    s = raw.strip()
    if len(s) < count:
        return False
    for c in s:
        if c != ch:
            return False
    return True


def _is_rule(raw):
    s = raw.strip()
    if len(s) < 3:
        return False
    ch = s[0]
    if ch != "-" and ch != "*" and ch != "_":
        return False
    count = 0
    for c in s:
        if c == " " or c == "\t":
            continue
        if c != ch:
            return False
        count = count + 1
    return count >= 3


def _is_quote(raw):
    return raw.lstrip().startswith(">")


def _strip_quote(raw):
    s = raw.lstrip()
    while s.startswith(">"):
        s = s[1:]
        if s.startswith(" "):
            s = s[1:]
        s = s.lstrip()
    return s


def _list_item(raw):
    s = raw.lstrip()
    indent = len(raw) - len(s)
    if len(s) < 2:
        return None
    marker = ""
    rest = ""
    if s[0] == "-" or s[0] == "*" or s[0] == "+":
        if s[1] != " " and s[1] != "\t":
            return None
        marker = "•"
        rest = s[1:].lstrip()
        if rest.startswith("[ ]"):
            marker = "[ ]"
            rest = rest[3:].lstrip()
        elif rest.startswith("[x]") or rest.startswith("[X]"):
            marker = "[x]"
            rest = rest[3:].lstrip()
    else:
        digits_end = 0
        while digits_end < len(s) and _is_digit_char(s[digits_end]):
            digits_end = digits_end + 1
        if digits_end == 0 or digits_end >= len(s):
            return None
        ch = s[digits_end]
        if ch != "." and ch != ")":
            return None
        if (digits_end + 1 >= len(s) or
                (s[digits_end + 1] != " " and s[digits_end + 1] != "\t")):
            return None
        marker = s[:digits_end + 1]
        rest = s[digits_end + 1:].lstrip()
    depth = indent // 2
    if depth > 4:
        depth = 4
    return [depth, marker, rest]


def _table_sep(raw):
    s = raw.strip()
    if len(s) == 0 or "|" not in s or "-" not in s:
        return False
    for c in s:
        if c != "|" and c != "-" and c != ":" and c != " " and c != "\t":
            return False
    return True


def _table_cells(raw):
    s = raw.strip()
    if s.startswith("|"):
        s = s[1:]
    if s.endswith("|"):
        s = s[:len(s) - 1]
    cells = s.split("|")
    out = []
    for cell in cells:
        out.append(cell.strip())
    return out


def _table_row_runs(cells, header):
    parts = []
    spans = []
    offset = 0
    idx = 0
    base_color = MD_STRONG if header else MD_BODY
    while idx < len(cells):
        if idx > 0:
            sep = "  │  "
            parts.append(sep)
            spans.append([offset, offset + len(sep), MD_TABLE_SEP, False])
            offset = offset + len(sep)
        parsed = parse_inline(cells[idx], base_color, header)
        parts.append(parsed[0])
        for sp in parsed[1]:
            spans.append([sp[0] + offset, sp[1] + offset, sp[2], sp[3]])
        offset = offset + len(parsed[0])
        idx = idx + 1
    return ["".join(parts), spans]


def _add_plain(model, text, x, top, max_w, size, line_h, color):
    if max_w < 20:
        max_w = 20
    total = len(text)
    if total == 0:
        _add_line(model, "", None, x, top, size, color, line_h, max_w, False)
        return top + line_h
    y = top
    line_start = 0
    width = 0.0
    i = 0
    while i < total:
        cw = char_width(text[i], size)
        if i > line_start and width + cw > max_w:
            _add_line(model, text[line_start:i], None, x, y, size, color,
                      line_h, max_w, False)
            y = y + line_h
            line_start = i
            width = 0.0
        width = width + cw
        i = i + 1
    _add_line(model, text[line_start:total], None, x, y, size, color,
              line_h, max_w, False)
    return y + line_h


def add_markdown(model, text, x, top, max_w):
    if "blocks" not in model:
        model["blocks"] = []
    if max_w < 40:
        max_w = 40
    clean = text.replace("\r\n", "\n").replace("\r", "\n")
    src = clean.split("\n")
    n = len(src)
    start_y = top
    y = top
    prev_blank = True
    i = 0
    while i < n:
        raw = src[i]
        stripped = raw.strip()
        if stripped == "":
            if not prev_blank and y > start_y:
                y = y + 6
            prev_blank = True
            i = i + 1
            continue

        fence = _fence(raw)
        if fence is not None:
            fch = fence[0]
            fcount = fence[1]
            code_lines = []
            j = i + 1
            while j < n:
                if _is_fence_close(src[j], fch, fcount):
                    j = j + 1
                    break
                code_lines.append(src[j].replace("\t", "    "))
                j = j + 1
            if y > start_y:
                y = y + 6
            card_top = y
            inner_x = x + 10
            inner_w = max_w - 20
            y = y + 8
            for code_line in code_lines:
                y = _add_plain(model, code_line, inner_x, y, inner_w,
                               CODE_SIZE, CODE_LINE_H, MD_CODE_TEXT)
            if len(code_lines) == 0:
                y = _add_plain(model, "", inner_x, y, inner_w, CODE_SIZE,
                               CODE_LINE_H, MD_CODE_TEXT)
            y = y + 8
            model["blocks"].append({
                "x": x, "y": card_top, "w": max_w, "h": y - card_top,
                "r": 6, "fill": MD_CODE_BG, "stroke": MD_CODE_BORDER,
            })
            y = y + 8
            prev_blank = True
            i = j
            continue

        head = _heading(raw)
        if head is not None:
            level = head[0]
            htext = head[1]
            if y > start_y:
                y = y + 4
            if htext != "":
                size = HEADING_SIZES[level - 1]
                line_h = size + 8
                parsed = parse_inline(htext, MD_STRONG, True)
                y = _add_runs(model, parsed[0], parsed[1], x, y, max_w, x,
                              max_w, size, line_h, MD_STRONG, True)
                y = y + 2
            prev_blank = False
            i = i + 1
            continue

        if (stripped.startswith("|") and i + 1 < n and
                _table_sep(src[i + 1])):
            if y > start_y:
                y = y + 2
            header_done = False
            j = i
            while j < n:
                row = src[j].strip()
                if row == "" or "|" not in row:
                    break
                if _table_sep(src[j]):
                    j = j + 1
                    continue
                cells = _table_cells(src[j])
                runs = _table_row_runs(cells, not header_done)
                y = _add_runs(model, runs[0], runs[1], x + 2, y, max_w - 4,
                              x + 2, max_w - 4, BODY_SIZE, BODY_LINE_H,
                              MD_BODY, False)
                header_done = True
                j = j + 1
            y = y + 8
            prev_blank = True
            i = j
            continue

        if _is_quote(raw):
            if y > start_y and not prev_blank:
                y = y + 2
            q_top = y
            j = i
            while j < n and _is_quote(src[j]):
                inner = _strip_quote(src[j])
                if inner == "":
                    y = _add_plain(model, "", x + 12, y, max_w - 12,
                                   BODY_SIZE, BODY_LINE_H, MD_QUOTE_TEXT)
                else:
                    y = _add_inline(model, inner, x + 12, y, max_w - 12,
                                    BODY_SIZE, BODY_LINE_H, MD_QUOTE_TEXT,
                                    False)
                j = j + 1
            model["blocks"].append({
                "x": x, "y": q_top, "w": 3, "h": y - q_top, "r": 1,
                "fill": MD_QUOTE_BAR, "stroke": "",
            })
            y = y + 4
            prev_blank = True
            i = j
            continue

        if _is_rule(raw):
            if y > start_y:
                y = y + 4
            model["blocks"].append({
                "x": x, "y": y, "w": max_w, "h": 1, "r": 0,
                "fill": MD_RULE, "stroke": "",
            })
            y = y + 10
            prev_blank = True
            i = i + 1
            continue

        item = _list_item(raw)
        if item is not None:
            depth = item[0]
            marker = item[1]
            body = item[2]
            list_x = x + 6 + depth * 14
            prefix = marker + " "
            prefix_w = text_width(prefix, BODY_SIZE)
            text_x = list_x + prefix_w
            if text_x > x + max_w - 40:
                text_x = x + max_w - 40
            parsed = parse_inline(body, MD_BODY, False)
            plain = prefix + parsed[0]
            spans = [[0, len(prefix), MD_MUTED, False]]
            for sp in parsed[1]:
                spans.append([sp[0] + len(prefix), sp[1] + len(prefix),
                              sp[2], sp[3]])
            first_w = max_w - (list_x - x)
            cont_w = max_w - (text_x - x)
            y = _add_runs(model, plain, spans, list_x, y, first_w, text_x,
                          cont_w, BODY_SIZE, BODY_LINE_H, MD_BODY, False)
            y = y + 2
            prev_blank = False
            i = i + 1
            continue

        parsed = parse_inline(stripped, MD_BODY, False)
        y = _add_runs(model, parsed[0], parsed[1], x, y, max_w, x, max_w,
                      BODY_SIZE, BODY_LINE_H, MD_BODY, False)
        prev_blank = False
        i = i + 1
    return y
