"""包内编辑：增删改都作用在一个镜像目录上，导出时重打包。

── 为什么不能直接改包 ──
7-Zip 的 C++ 接口确实支持 UpdateItems，但那条路要求同时持有**读**与**写**
的归档对象，且删除/替换的语义要按索引精确映射。它一旦写错就损坏用户的
原文件，而「改错了还能撤销」在原文件上是不成立的。

原版 AiZip 的选择是另一条路：**把包解到临时镜像目录，所有编辑都作用在
镜像上，用户点「导出」时才整目录重压一遍。**

代价：一个 2GB 的包改一个文件名要重压 2GB。
收益：原文件在整个过程中**只读**。任何一步失败（磁盘满、用户取消、崩溃）
都不会损坏它——镜像目录只是个临时垃圾，删掉重来即可。

这个取舍值得：改包是低频操作，而「原包被我弄坏了」是不可接受的。

── 镜像目录放哪 ──
`<包路径的哈希>` 命名，放程序目录下的 `.stage/`。用哈希而不是包名，是为了
让「同名但不同目录的两个包」各有各的镜像；用程序目录而不是 `%TEMP%`，
是因为 AiPy 的 `os` 库拿不到环境变量。
"""

import os
import os.path

import src.core.launch as launch
import src.core.util as util


STAGE_ROOT_NAME = ".stage"

# 镜像目录里记录「baseline」的清单文件名。
#
# ── 为什么要一份清单 ──
# 镜像目录里现有的一切都是「当前状态」，但要判断「哪些是新增的」得知道
# 「原来有什么」。没有清单时只能整目录重压，那与「记账式编辑」是同一件事
# ——都得到全量重压。清单让「只加了一个文件」可以直接显示成待添加，
# 而不是靠对比 mtime 猜。
MANIFEST_NAME = ".aizip_manifest"


def stage_root():
    """镜像目录的根：程序目录下的 `.stage/`。"""
    import sys
    exe = sys.executable()
    if exe == "":
        return ""
    parent = launch.parent_dir(exe.replace("\\", "/"))
    if parent == "":
        return ""
    return os.path.join(parent, STAGE_ROOT_NAME)


def stable_hash(text):
    """FNV-1a 32 位。不依赖 `hash()`（那在进程间不稳定）。"""
    value = 2166136261
    for ch in text:
        value = value ^ ord(ch)
        # 乘 16777619 但保持在 32 位内：手写乘法比依赖溢出行为清楚。
        value = (value * 16777619) & 0xFFFFFFFF
    return value


def stage_dir_for(archive_path):
    """某个包的镜像目录。同一个包反复进出复用同一个目录。"""
    root = stage_root()
    if root == "":
        return ""
    lowered = launch.lower(archive_path.replace("\\", "/"))
    digest = stable_hash(lowered)
    return os.path.join(root, "stage_" + str(digest))


def preview_dir_for(archive_path):
    """「打开包内文件」用的解压目录。

    ── 为什么与镜像目录分开 ──
    镜像目录是「用户的编辑」，导出时按它重打包；预览目录只是「拿去看一眼」
    的临时落地。两者混在一起时，双击一个文件会让 `mirror.dirty` 变成真
    ——下一次点「导出」就会莫名其妙多出一个「改了但没改」的包。
    """
    root = stage_root()
    if root == "":
        return ""
    lowered = launch.lower(archive_path.replace("\\", "/"))
    digest = stable_hash(lowered)
    return os.path.join(root, "preview_" + str(digest))


def is_stage_path(path):
    """路径是否落在程序自己的 `.stage/` 临时目录里（编辑镜像或预览落地）。

    ── 为什么需要它 ──
    用户把刚拖出去的内容又拖回窗口时，那批文件其实是预览目录里的副本，
    不是新文件。不滤掉的话会被当成「添加」塞回包里；源与目标还可能是同
    一个文件。整个 `.stage/` 都是本程序生成的临时内容，一律不当外部来源。
    """
    root = stage_root()
    if root == "":
        return False
    normalized = launch.lower(path.replace("\\", "/"))
    prefix = launch.lower(root.replace("\\", "/"))
    while prefix.endswith("/"):
        prefix = prefix[:len(prefix) - 1]
    return normalized == prefix or normalized.startswith(prefix + "/")


class Mirror:
    """一个包的编辑镜像。

    ── 生命周期 ──
    `prepare` 把包解到镜像目录并把条目清单写进内存；
    之后所有增删改都只动内存里的条目表（镜像目录暂不动）；
    `export` 时才把条目表 + 新增文件一起重压成新包。

    ── 为什么删改不立刻动磁盘 ──
    它们是高频误操作（手滑点错行）。每次都在镜像目录里真的删，撤销就得
    重新解压一遍。内存里记账则一键撤销。
    """

    def __init__(self):
        self.archive_path = ""
        self.directory = ""
        self.entries = []        # 当前的条目表（含用户改动）
        self.original = []       # 打开时的条目表，给「撤销」用
        self.dirty = False

    def prepare(self, archive_path, entries):
        """记录初始状态。镜像目录按需创建（第一次真的要用到才建）。"""
        self.archive_path = archive_path
        self.directory = stage_dir_for(archive_path)
        self.entries = clone_entries(entries)
        self.original = clone_entries(entries)
        self.dirty = False
        return True

    def ensure_directory(self):
        """建镜像目录。返回是否可用。

        ── 为什么不在 prepare 时就建 ──
        多数会话只看不编辑。打开一个包就解一份镜像，等于「看一眼就解压
        整个包」——那是完全不能接受的开销。
        """
        if self.directory == "":
            return False
        if not os.path.isdir(self.directory):
            os.makedirs(self.directory)
        return True

    # ── 编辑操作（都只改内存）──

    def delete(self, paths):
        """按包内路径删条目（含它们下面的所有东西）。返回删掉的条数。"""
        removed = 0
        kept = []
        for entry in self.entries:
            if matches_any(entry["path"], paths):
                removed = removed + 1
            else:
                kept.append(entry)
        self.entries = kept
        if removed > 0:
            self.dirty = True
        return removed

    def add_files(self, disk_paths, inner_dir):
        """把磁盘上的文件/目录加进包内 inner_dir 下。返回新增条数。

        ── 为什么只记路径不复制 ──
        复制一份到镜像目录意味着「导出的东西和当初拖进来的那份可能不一致」
        （用户中途改了源文件）。导出时直接从源路径读，拿到的一定是那一刻的
        内容，这也与「添加到压缩包」在别的工具里的语义一致。
        """
        added = 0
        for path in disk_paths:
            name = launch.base_name(path)
            if name == "":
                continue
            inner = name if inner_dir == "" else inner_dir + "/" + name
            is_dir = os.path.isdir(path)
            entry = {}
            entry["path"] = inner
            entry["is_dir"] = is_dir
            entry["size"] = 0 if is_dir else os.path.getsize(path)
            entry["pack_size"] = 0
            entry["mtime"] = 0
            entry["encrypted"] = False
            entry["crc"] = 0
            entry["has_crc"] = False
            entry["method"] = ""
            # 新增条目额外记源路径：导出时按它读文件。
            entry["source"] = path
            self.entries.append(entry)
            added = added + 1
        if added > 0:
            self.dirty = True
        return added

    def rename(self, old_path, new_path):
        """改一个条目的包内路径（含它下面的所有东西）。返回改了几条。

        ── 为什么要同时改磁盘上的镜像 ──
        导出时按条目表去镜像目录取文件；条目表说 `renamed/`，而磁盘上还是
        `sub/`，那条路径就不存在——`compress_begin` 会报「没有可压缩的
        文件」。所以改名必须两边一起做，哪怕镜像目录还没建（那就只改记账，
        下次导出前会整目录解出来，自然就是新名字）。
        """
        if old_path == new_path:
            return 0

        # 磁盘上真的有就先改磁盘：解压到镜像用的是包内相对路径，
        # 所以条目表的路径就是磁盘上的相对路径。
        if self.directory != "" and os.path.isdir(self.directory):
            source = os.path.join(self.directory, replace_slash(old_path))
            target = os.path.join(self.directory, replace_slash(new_path))
            if os.path.exists(source):
                if not os.path.isdir(parent_of_on_disk(target)):
                    os.makedirs(parent_of_on_disk(target))
                os.rename(source, target)

        changed = 0
        for entry in self.entries:
            entry_path = entry["path"]
            if entry_path == old_path:
                entry["path"] = new_path
                changed = changed + 1
            elif entry_path.startswith(old_path + "/"):
                entry["path"] = new_path + entry_path[len(old_path):]
                changed = changed + 1
        if changed > 0:
            self.dirty = True
        return changed

    def revert(self):
        """丢弃全部改动。"""
        self.entries = clone_entries(self.original)
        self.dirty = False

    # ── 导出 ──

    def source_paths(self):
        """重打包时要喂给内核的顶层路径列表。

        ── 为什么按顶层分组 ──
        内核收的是「磁盘路径列表」，它自己递归。所以要把条目表还原成
        「哪些顶层目录/文件参与」。

        ── 为什么只返回存在的 ──
        条目表里可能还留着磁盘上已经删掉的东西（用户删了源文件）。把不
        存在的路径传给 compress_begin 会让它整个失败并报「没有可压缩的
        文件」，而真正该发生的是「那一条没了、别的照压」。
        """
        paths = []
        seen = {}
        for entry in self.entries:
            top = top_of(entry["path"])
            if top in seen:
                continue
            source = entry.get("source", "")
            if source != "":
                if os.path.exists(source) and source not in seen:
                    seen[top] = True
                    seen[source] = True
                    paths.append(source)
                continue
            if self.directory != "":
                candidate = os.path.join(self.directory, replace_slash(top))
                if os.path.exists(candidate):
                    seen[top] = True
                    paths.append(candidate)
                else:
                    # 顶层目录条目存在但磁盘上没有：它可能是个空目录，也可能
                    # 整棵子树都被删了。前者要保留（空目录也是内容），后者
                    # 自然没有路径可加——两种都不该让本次导出失败。
                    seen[top] = True
        return paths


def top_of(inner_path):
    """包内路径的第一段。"""
    parts = inner_path.split("/")
    return parts[0]

def replace_slash(inner_path):
    """包内路径（`a/b`）转成本机磁盘路径（`a\\b`）。"""
    return inner_path.replace("/", "\\")


def parent_of_on_disk(path):
    """磁盘路径的父目录。

    ── 为什么不用 src.core.launch.parent_dir ──
    那个函数返回的是 `/` 风格，而这里要拼给 `os.makedirs` 用的是本机
    分隔符。多绕一层转换不如就地算清楚。
    """
    cut = -1
    for i in range(len(path)):
        if path[i] == "\\" or path[i] == "/":
            cut = i
    if cut <= 0:
        return "."
    return path[:cut]


def top_source(source):
    """新增条目记的源路径——它本身就是顶层（用户拖的是整个文件/目录）。"""
    return source


def matches_any(entry_path, patterns):
    """条目是否等于某个路径，或在它下面。"""
    for pattern in patterns:
        if entry_path == pattern:
            return True
        if entry_path.startswith(pattern + "/"):
            return True
    return False


def clone_entries(entries):
    """深拷贝条目表（每项是 dict，浅拷贝会让改动互相串）。"""
    out = []
    for entry in entries:
        copy = {}
        for key in entry:
            copy[key] = entry[key]
        out.append(copy)
    return out


def children(entries, directory):
    """包内某一层的直接子项（供界面列目录用）。"""
    return util.children_of(entries, directory)
