"""包内条目的数据辅助：图标、类型名、路径切分、树的展开。

── 为什么单独一个模块 ──
这些函数全是「给定条目、算出要显示什么」的纯逻辑，不碰窗口也不碰磁盘。
放进主窗口类里会占掉 VM 的 64 个成员槽（见 `shared` 的说明），而它们
本来就没有状态可言。

`lower` / `upper` / `extension_of` 手写是因为本语言没有 `str.lower` /
`str.find`——用 `split` 也能做，但多段扩展名会被切碎。这些是所有模块
共用的小工具，所以和条目函数放在一起，而不是散在各处各写一遍。
"""

import ui

import src.core.util as util


def icon_for(item):
    """一行该显示的图标。

    ── 为什么不能直接 `ui.icon("file:" + 扩展名)` ──
    没有扩展名时那是 `file:`，而 `ui` 按「`file:` 后面必须还有东西」判定，
    于是走到「不认识的名字」分支**抛异常**。异常发生在 `bind_view` 中途，
    后面几项保持上一行的值——用户看到「图标与类型串台」的根源就在这里。

    `document` 是内置的「泛化文件」图标，正好是这种情况该显示的：资源管理器
    里无后缀文件用的也是泛化图标。
    """
    if item["is_dir"]:
        return ui.icon("folder")
    ext = extension_of(item["path"])
    if ext == "":
        return ui.icon("document")
    return ui.icon("file:" + ext)

def type_name_for(path, is_dir):
    """「类型」列的文字：与原版 `TypeNameFor` 同一套规则。

    ── 为什么不是直接显示扩展名 ──
    资源管理器那一列写的是「文本文档」「压缩文件」这种**可读的类型**，
    而主列表要看起来像资源管理器。扩展名在「名称」列里已经有了，再列
    一遍只是重复。
    """
    if is_dir:
        return "文件夹"
    ext = extension_of(path)
    if ext == "":
        return "文件"
    lowered = lower(ext)
    if lowered == ".zip" or lowered == ".7z" or lowered == ".rar":
        return "压缩文件"
    # 原版把扩展名转大写再去掉点：`.txt` → `TXT 文件`。
    return upper(ext[1:]) + " 文件"

def base_name_of(inner_path):
    """包内路径的最后一段：`a/b/c` → `c`。

    ── 为什么不用 util.archive_name ──
    那个是给「磁盘上的包路径」用的（会处理扩展名），而这里的输入是包内
    相对路径——它没有扩展名的概念，`docs.v2` 就该显示成 `docs.v2`。
    """
    cut = -1
    for i in range(len(inner_path)):
        if inner_path[i] == "/":
            cut = i
    if cut < 0:
        return inner_path
    return inner_path[cut + 1:]

def row_index_of(rows, name):
    """在列表数据里按相对名找行下标；找不到返回 -1。

    ── 为什么单独一个模块级函数 ──
    `AiZipApp` 已经有 60 个方法，而 VM 的类成员上限是 64。这只是一次
    线性查找，没有状态可言，放进类里是在消耗那四个名额。
    """
    i = 0
    while i < len(rows):
        if rows[i]["display"] == name:
            return i
        i = i + 1
    return -1

def indent_text(depth):
    """树的缩进文本：每层两个空格。

    ── 为什么是空格而不是模板里的占位 View ──
    `TreeView` 的层级**由文本自己表达**（它数行首空格算深度，见
    `depthOf`）。箭头、缩进位移都由它按这个深度画，所以数据侧只需把层级
    编进字符串——这也是它对「每行一个模板」的唯一要求。
    """
    out = ""
    i = 0
    while i < depth:
        out = out + "  "
        i = i + 1
    return out

def directory_exists_in(entries, directory):
    """包内某个目录现在还在吗（按界面的相对路径问）。

    ── 为什么不能只筛 `is_dir` 条目 ──
    真实压缩包通常不写目录条目：`a/b/mid.txt` 只是一条文件记录。只按
    `is_dir` 找的话，刷新时会把一个「明明还有文件在里面」的目录判成
    不存在，然后把用户踢回根目录。

    ── 为什么是模块级函数 ──
    纯逻辑、只读参数。放在 `AiZipApp` 里会占一个方法名额，而编译器的
    类成员上限是 64——那个上限一碰就报「类成员过多（编译器 bug）」，
    加一个功能就要挤掉另一个。
    """
    prefix = directory + "/"
    for entry in entries:
        path = entry["path"]
        if entry["is_dir"] and path == directory:
            return True
        # 任意一条更深的路径都说明这个目录还在。
        if path.startswith(prefix):
            return True
    return False

def tree_children(entries, directory):
    """某一层里的直接子项（目录与文件都在），按「目录在前、名字排」排好。

    ── 为什么从条目路径反推 ──
    真实压缩包通常不写目录条目：`a/b/c.txt` 只是一条文件记录，`a/` 与
    `a/b/` 一个条目都没有。只筛 `is_dir` 的话树里除了根什么都没有。

    `util.children_of` 已经做了同样的反推，这里把结果整理成树需要的形状：
    每项带完整包内路径，供 `tree_paths` 查回。
    """
    out = []
    for child in util.children_of(entries, directory):
        item = dict(child)
        if directory == "":
            item["path"] = child["path"]
        else:
            item["path"] = directory + "/" + child["path"]
        out.append(item)
    return out

def lower(text):
    """小写。本语言没有 str.lower，手写一遍。"""
    out = ""
    for i in range(len(text)):
        ch = text[i]
        if ch >= "A" and ch <= "Z":
            out = out + chr(ord(ch) + 32)
        else:
            out = out + ch
    return out

def upper(text):
    """大写。"""
    out = ""
    for i in range(len(text)):
        ch = text[i]
        if ch >= "a" and ch <= "z":
            out = out + chr(ord(ch) - 32)
        else:
            out = out + ch
    return out

def extension_of(name):
    """取扩展名（含点）。没有扩展名时返回空串。

    ── 为什么手写循环找点 ──
    本语言的字符串没有 `find`（会报「字符串没有方法 find」）。用 `split`
    也行，但多段扩展名会被切碎，手写一遍更直白。
    """
    dot = -1
    for i in range(len(name)):
        if name[i] == ".":
            dot = i
    if dot < 0:
        return ""
    return name[dot:]

def collect_tree(entries, directory, depth, items, paths, is_dir, sizes):
    """把 `directory` 的直接子项（连同其子树）按深度优先追加进四个同序列表。

    ── 深度优先而不是先铺一层 ──
    树的行是「父行紧跟其全部后代」的扁平序列，`TreeView` 靠缩进认父子。
    广度优先会把不同分支交错在一起，缩进一乱整棵树就散了。

    ── 为什么是模块级函数 ──
    四个平行列表就是树的全部状态。用模块级函数收它，`AiZipApp` 少占一个
    方法名额（类成员上限 64，见 `directory_exists_in` 的说明）。
    """
    children = tree_children(entries, directory)
    i = 0
    while i < len(children):
        child = children[i]
        items.append(indent_text(depth) + base_name_of(child["path"]))
        paths.append(child["path"])
        is_dir.append(child["is_dir"])
        sizes.append(child["size"])
        if child["is_dir"]:
            collect_tree(entries, child["path"], depth + 1, items, paths, is_dir, sizes)
        i = i + 1
