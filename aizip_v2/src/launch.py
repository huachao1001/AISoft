"""启动动作：命令行怎么解析、右键菜单要注册什么。

── 为什么单独一个模块 ──
这一层全是纯字符串计算（路径 → 主名、扩展名判定、输出名），能脱离界面
与内核单独验。界面层只负责「按动作调哪个对话框」，内核层只管压/解本身。

── 动作名从哪来 ──
与原版 AiZip 一字不差：`-compress` / `-compress-zip` / `-extract` /
`-extract-here` / `-extract-to-folder`。这五个开关是资源管理器右键菜单
（以及用户手写快捷方式）与程序之间的**约定**，改一个就等于让旧快捷方式
失效，所以照抄。
"""

import os.path


# 解压只对「单个压缩包」有明确语义：多选时「解压到哪里」指向不明。
# 这张表必须与内核的 aizip_is_archive_path 保持同一套后缀——两边不一致的
# 症状是「右键菜单给了『解压到此处』，点了却报不是压缩包」。
ARCHIVE_EXTENSIONS = (
    ".zip", ".7z", ".rar", ".tar", ".gz", ".tgz", ".bz2", ".tbz2",
    ".xz", ".txz", ".cab", ".iso", ".wim", ".img", ".jar", ".apk",
    ".aar", ".epub", ".lzh", ".arj", ".z", ".001",
)

# 双段扩展名：`a.tar.gz` 的主名是 `a`，不是 `a.tar`。
# 漏掉这一条的症状是「解压目录叫 a.tar，用户以为多了一层」。
DOUBLE_EXTENSIONS = (".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst", ".tar.z")

ACTION_COMPRESS = "-compress"
ACTION_QUICK_ZIP = "-compress-zip"
ACTION_EXTRACT = "-extract"
ACTION_EXTRACT_HERE = "-extract-here"
ACTION_EXTRACT_TO_FOLDER = "-extract-to-folder"

# 卸载：撤销右键菜单与文件关联，然后退出，不开窗口。
#
# ── 为什么它也在这一层 ──
# 它是安装器唯一能调到的入口（安装器的卸载路径只能通过 [config] 模块的
# `AiSetupConfigRemove`，而那个模块最终就是起一个 `AiZip.exe --uninstall`）。
# 与其它动作一样是「命令行约定」，所以和它们放在同一张表里。
#
# 前面用两个短横线：单横线那几个是**外壳**调用的历史开关（原版遗留），
# 而这是给人/安装器写的，双横线才符合常见 CLI 习惯，一眼能看出不是文件路径。
ACTION_UNINSTALL = "--uninstall"

# 只写注册表、不建窗口的一次性动作。静默安装用它：安装器在无人值守的机器上
# 不能启动一个需要人关的 GUI，所以配置模块带 AISETUP_CONFIG_INLINE 时改调
# 这个动作，写完菜单与关联就退出。
ACTION_INSTALL_INTEGRATION = "--install-integration"

ACTIONS = (ACTION_COMPRESS, ACTION_QUICK_ZIP, ACTION_EXTRACT,
           ACTION_EXTRACT_HERE, ACTION_EXTRACT_TO_FOLDER, ACTION_UNINSTALL,
           ACTION_INSTALL_INTEGRATION)


def lower(text):
    """ASCII 小写。

    ── 为什么不用 text.lower() ──
    `lower()` 对中文没有影响，但它也会处理其他 Unicode 区块，而扩展名比较
    只关心 ASCII。手写一遍让「这条判据只看 A-Z」写在代码里。
    """
    out = ""
    for ch in text:
        if ch >= "A" and ch <= "Z":
            out = out + chr(ord(ch) + 32)
        else:
            out = out + ch
    return out


def normalize(path):
    """把磁盘路径的分隔符统一成 `/`，方便按段切。"""
    return path.replace("\\", "/")


def base_name(path):
    """取最后一段（去尾部分隔符）。"""
    normalized = normalize(path)
    # 先剥掉尾部分隔符，否则 `C:/d/e/` 的最后一段是空串。
    while normalized.endswith("/"):
        normalized = normalized[:len(normalized) - 1]
    parts = normalized.split("/")
    return parts[len(parts) - 1]


def file_stem(path):
    """主名：去目录、去扩展名。`a.tar.gz` → `a`。"""
    name = base_name(path)
    lowered = lower(name)
    for ext in DOUBLE_EXTENSIONS:
        if lowered.endswith(ext) and len(name) > len(ext):
            return name[:len(name) - len(ext)]
    dot = -1
    for i in range(len(name) - 1, 0, -1):
        if name[i] == ".":
            dot = i
            break
    if dot < 0:
        return name
    return name[:dot]


def extension(path):
    """含点的小写扩展名。没有扩展名时返回空串。"""
    name = base_name(path)
    dot = -1
    for i in range(len(name) - 1, 0, -1):
        if name[i] == ".":
            dot = i
            break
    if dot < 0:
        return ""
    return lower(name[dot:])


def is_archive(path):
    """这个名字看起来是不是压缩包（只按后缀，不看内容）。"""
    ext = extension(path)
    if ext == "":
        return False
    for candidate in ARCHIVE_EXTENSIONS:
        if ext == candidate:
            return True
    return False


def parent_dir(path):
    """去最后一段。没有分隔符时返回空串。"""
    normalized = normalize(path)
    while normalized.endswith("/"):
        normalized = normalized[:len(normalized) - 1]
    parts = normalized.split("/")
    if len(parts) <= 1:
        return ""
    rebuilt = ""
    for i in range(len(parts) - 1):
        if i > 0:
            rebuilt = rebuilt + "/"
        rebuilt = rebuilt + parts[i]
    return rebuilt


def compress_target_name(paths):
    """压缩输出名（不含扩展名）。

    ── 多选取父目录名 ──
    用第一个文件的名字会让用户以为只压了那一个，看不出整批都进去了。
    """
    if len(paths) == 0:
        return "archive"
    if len(paths) > 1:
        name = base_name(parent_dir(paths[0]))
        if name == "":
            return "archive"
        return name
    # 单选取「主名」，目录取目录名（目录名本身就没有扩展名可去）。
    name = file_stem(paths[0])
    if name == "":
        return "archive"
    return name


def extract_folder_name(path):
    """「解压到 <这个名字>」里的目录名：压缩包主名。"""
    name = file_stem(path)
    if name == "":
        return "archive"
    return name


def parse_args(args):
    """把 argv 解析成 (动作, 路径表, 有没有显式写开关)。

    ── 为什么要把「显式」单独返回 ──
    没有开关时按后缀推断成 `-extract` 只是**为了排序与记录**，它的语义是
    「打开这个包看看」，不是「立刻解压」。原版把这两件事分开记
    （`req.action` 与 `req.explicitAction`），因为它们的界面后果完全不同：

        双击 a.zip              → 打开包浏览
        aizip.exe -extract a.zip → 弹出「解压到哪」对话框

    混成一个值时的症状是「双击压缩包不打开，反而问我要解到哪」——用户会
    以为这个程序不能双击打开文件。

    ── 多个开关取第一个 ──
    原版就是这么做的，而且多个开关同时出现本身是用户写错了。取第一个让
    「`-extract a.7z -compress`」这种行为可预测。
    """
    return parse_args_impl(args)


def parse_args_impl(args):
    action = ""
    explicit = False
    paths = []
    for i in range(1, len(args)):
        token = args[i]
        if token == "":
            continue
        if token[0] == "-":
            lowered = lower(token)
            if action == "":
                for candidate in ACTIONS:
                    if lowered == candidate:
                        action = candidate
                        explicit = True
                        break
            continue
        paths.append(token)

    if action == "" and len(paths) > 0 and is_archive(paths[0]):
        action = ACTION_EXTRACT
    return (action, paths, explicit)
