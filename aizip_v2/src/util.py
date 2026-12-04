"""界面层的小工具：体积格式化、时间格式化、包内路径处理。

放在单独一个模块而不是散进各个界面文件，是因为它们都要用、而且都有
「看起来显然、其实差一点」的边界：体积单位在 1024 与 1000 之间的选择、
解压时包内路径要不要剥掉公共顶层目录。
"""

import os.path


# ── 体积 ──

_UNITS = ("B", "KB", "MB", "GB", "TB", "PB")


def format_size(value):
    """字节数 → 人看的字符串。

    ── 为什么用 1024 ──
    与资源管理器、7-Zip 自己的界面一致。用 1000 会在同一个文件上给出比
    别处都小的数字，用户不会去怀疑单位，只会觉得「这个程序算错了」。

    ── 为什么小于 1024 时不给小数 ──
    `1.0 KB` 与 `1023 B` 放在一起时，前者看着比后者大、实际更小。字节
    这一档必须整数，才不会在认知上出现倒挂。

    ── 为什么手算小数而不写 "%.2f" ──
    本语言没有 `%` 的字符串格式化。所以这里先乘成整数再做除法与取余，
    自己拼出小数位——比引一个格式化函数更直接，也不必记它的规则。
    """
    if value < 0:
        return ""
    if value < 1024:
        return str(value) + " B"
    scaled = value
    unit = 0
    while scaled >= 1024 and unit + 1 < len(_UNITS):
        scaled = scaled // 1024
        unit = unit + 1

    # 三位有效数字：<10 给两位小数，<100 给一位，其余取整。
    # 用整数运算拿到那几位，避免浮点在 1023.999 上舍入成 1024.0。
    if scaled < 10:
        tenths = (value * 100) // pow(1024, unit)
        whole = tenths // 100
        rest = tenths % 100
        text = str(whole) + "." + pad2(rest)
    elif scaled < 100:
        tenths = (value * 10) // pow(1024, unit)
        whole = tenths // 10
        rest = tenths % 10
        text = str(whole) + "." + str(rest)
    else:
        text = str(scaled)

    # 去掉末尾多余的 0，但保留至少一位整数。
    text = trim_zeros(text)
    return text + " " + _UNITS[unit]


def pad2(number):
    if number < 10:
        return "0" + str(number)
    return str(number)


def trim_zeros(text):
    if "." not in text:
        return text
    while text.endswith("0"):
        text = text[:-1]
    if text.endswith("."):
        text = text[:-1]
    return text


def format_ratio(packed, size):
    """压缩率。size 为 0 时返回空串。

    ── 为什么是「压缩后 / 原始」而不是「省了多少」 ──
    与 7-Zip、WinRAR 的比率列一致。写成「省了 78%」在压缩率列里会让人
    以为压缩得很少（78 看着比 22 大），而它其实压缩得很多。
    """
    if size <= 0:
        return ""
    percent = (packed * 100) // size
    return str(percent) + "%"


def format_count(count):
    return str(count) + " 个对象"


# ── 时间 ──

def format_time(millis):
    """Unix 纪元毫秒 → `YYYY-MM-DD HH:MM`。

    自己算而不是用 time 库的格式化：`time` 库提供的接口是给「现在」用的，
    要把任意时间点按本地时区格式化就得先做时区换算，而这里只有
    「显示一个文件时间」这一个需求。手算需要知道闰年与各月天数——那是
    一段可验证的纯逻辑，比绕一圈时区 API 更清楚。
    """
    if millis <= 0:
        return ""
    total_seconds = millis // 1000
    days = total_seconds // 86400
    seconds_in_day = total_seconds % 86400

    hour = seconds_in_day // 3600
    minute = (seconds_in_day % 3600) // 60

    year, month, day = civil_from_days(days)
    return (pad4(year) + "-" + pad2(month) + "-" + pad2(day) + " " +
            pad2(hour) + ":" + pad2(minute))


def pad4(number):
    text = str(number)
    while len(text) < 4:
        text = "0" + text
    return text


def civil_from_days(days):
    """「1970-01-01 起的天数」→ (年, 月, 日)。

    这是 Howard Hinnant 的 civil_from_days 算法：把「闰年/月长」的分支
    全部折进一次整数除法，因此没有 if 链，也不会在闰年上差一天。
    """
    z = days + 719468
    era = (z if z >= 0 else z - 146096) // 146097
    doe = z - era * 146097
    yoe = (doe - doe // 1460 + doe // 36524 - doe // 146096) // 365
    y = yoe + era * 400
    doy = doe - (365 * yoe + yoe // 4 - yoe // 100)
    mp = (5 * doy + 2) // 153
    d = doy - (153 * mp + 2) // 5 + 1
    m = mp + 3 if mp < 10 else mp - 9
    return (y + 1 if m <= 2 else y, m, d)


# ── 包内路径 ──

def archive_parent(path):
    """包内路径的父目录，空串表示在包的根。

    包内路径统一用 `/`（内核产出时就是这么写的），所以这里只认 `/`。
    混进 `\\` 会让 `a/b` 与 `a\\b` 被当成两个不同的目录。

    用 split 而不是找最后一个 `/`：本语言的字符串只有 `find`（从左起），
    没有 `rfind`，而 split 天然给出「最后一段之前的所有内容」。
    """
    parts = path.split("/")
    if len(parts) <= 1:
        return ""
    return "/".join(parts[:-1])


def archive_name(path):
    """包内路径的最后一段。"""
    parts = path.split("/")
    return parts[-1]


def archive_join_dir(parent, name):
    if parent == "":
        return name
    return parent + "/" + name


def strip_top_dir(entries):
    """把条目按「公共顶层目录」折叠成一层。

    主窗口是「进包浏览」：直接列出某个目录下的内容。包内如果全部内容都在
    一个顶层目录里（`foo/a.txt`、`foo/b.txt`），进去之后应该先看到
    `a.txt`、`b.txt`，而不是先看到一个叫 `foo` 的目录——用户点开包就是想
    看里面的东西。

    返回 (公共目录名, 相对路径为键的条目表)。没有公共顶层目录时目录名为空。
    判据是「顶层只有一个名字」而不是「所有路径都以它开头」——后者在
    `foo/a` 与 `foobar` 同时存在时会错判。
    """
    tops = {}
    for entry in entries:
        path = entry["path"]
        slash = path.find("/")
        head = path if slash < 0 else path[:slash]
        if head == "":
            continue
        tops[head] = True
        # 顶层是普通文件（本身没有分隔符且不是目录）就说明包里不带公共目录。
        if slash < 0 and not entry["is_dir"]:
            return ("", entries)

    if len(tops) != 1:
        return ("", entries)

    top = list(tops.keys())[0]
    prefix = top + "/"
    out = []
    for entry in entries:
        path = entry["path"]
        # 目录条目本身（`foo` 或 `foo/`）就是「当前这一层」，跳过。
        if path == top or path == prefix:
            continue
        if not path.startswith(prefix):
            return ("", entries)
        stripped = dict(entry)
        stripped["path"] = path[len(prefix):]
        out.append(stripped)
    return (top, out)


def children_of(entries, directory):
    """某一层里的直接子项。

    目录条目与文件条目合并成一张表：包内通常既有 `foo/` 目录条目也有
    `foo/a.txt` 文件条目，而界面列出「当前目录的直接子项」时两者都要有。
    目录条目本身可能不存在（有些格式不写空目录），所以还要从文件路径里
    推断出缺失的中间目录。
    """
    prefix = "" if directory == "" else directory + "/"
    seen = {}
    order = []

    for entry in entries:
        path = entry["path"]
        if not path.startswith(prefix):
            continue
        rest = path[len(prefix):]
        # 目录条目常带尾斜杠（`docs/`）。去掉它，否则同一个目录会以
        # `docs` 与 `docs/` 两种键各出现一次。
        while rest.endswith("/"):
            rest = rest[:-1]
        if rest == "":
            continue
        slash = rest.find("/")
        if slash < 0:
            # 直接子项：文件，或正好是目录条目。
            key = rest
            if key in seen:
                continue
            seen[key] = dict(entry)
            seen[key]["path"] = rest
            order.append(key)
        else:
            # 更深一层的路径：它隐含了一个中间目录。
            key = rest[:slash]
            if key in seen:
                continue
            seen[key] = {
                "path": key,
                "is_dir": True,
                "size": 0,
                "pack_size": 0,
                "encrypted": False,
                "mtime": 0,
                "crc": 0,
                "has_crc": False,
                "method": "",
            }
            order.append(key)

    out = []
    for key in order:
        out.append(seen[key])
    # 目录在前，其余按名字排。与资源管理器一致，也是「想找的那个目录
    # 一定在顶上」的唯一排法。
    out.sort(key=lambda item: (0 if item["is_dir"] else 1, item["path"].lower()))
    return out


def all_directories(entries):
    """包里出现过的全部目录（含从文件路径推断出来的中间层），按路径排序。

    ── 为什么不能只收 `is_dir` 条目 ──
    真实压缩包通常**不写目录条目**：`7z a out.7z folder` 之后，
    `folder/a/b/c.txt` 会是一条普通文件条目，`folder/a/b/` 那三层一个条目
    都没有。只按 `is_dir` 收集的话，左侧树里只剩根节点——而点进每一层
    列表里明明都有子目录，两处对不上。

    所以这里从**每一条路径**的前缀反推目录：`a/b/c.txt` 贡献 `a`、`a/b`
    两级。目录条目本身也直接算一级（空目录只有它才不会丢）。

    判据是「这条路径有几个分隔符」，不是「这条条目是不是目录」。
    """
    found = {}
    for entry in entries:
        path = entry["path"]
        while path.endswith("/"):
            path = path[:-1]
        if path == "":
            continue
        parts = path.split("/")
        # 最后一段是文件时，它上面的每一级都是目录；是目录时，它自己的
        # 每一级也都是目录。两者都靠「逐级拼接前缀」统一处理。
        limit = len(parts) if entry["is_dir"] else len(parts) - 1
        prefix = ""
        i = 0
        while i < limit:
            part = parts[i]
            if part != "":
                if prefix == "":
                    prefix = part
                else:
                    prefix = prefix + "/" + part
                found[prefix] = True
            i = i + 1

    out = []
    for path in found:
        out.append(path)
    out.sort()
    return out


def node_depth(inner_path):
    """包内路径的层级：`a/b/c` → 3，根（空串）→ 0。"""
    if inner_path == "":
        return 0
    depth = 1
    for i in range(len(inner_path)):
        if inner_path[i] == "/":
            depth = depth + 1
    return depth


def parent_node(directory):
    """上一级目录的名字，用于「上级」按钮。已经在根时返回空串。"""
    if directory == "":
        return ""
    return archive_parent(directory)
