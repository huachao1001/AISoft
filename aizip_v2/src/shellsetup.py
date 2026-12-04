"""资源管理器右键菜单：注册与撤销。

── 为什么用静态动词而不是 IContextMenu 扩展 ──
原版 AiZip 的菜单是**动态**的：选中一个 .7z 时显示四项解压，选中别的
显示两项压缩。那需要 `IContextMenu` 扩展——一个由资源管理器加载的进程内
DLL。它必须按位数各编一份、注册 CLSID、还要处理在资源管理器进程里崩溃的
隔离问题。

本项目的交付模型是「一个 exe，不往用户机器上装 DLL」（见 AGENTS.md 的
`os.shellmenu` 一节）。所以这里用静态动词：**每条动作注册一项**，菜单项
固定，点了启动我们自己的 exe。

代价：菜单上同时出现压缩项与解压项，用户可能对一个 .txt 点「解压到此处」。
那一步由程序在启动时判断（`launch.parse_args` + 内核的格式探测），给一句
明确的「这不是压缩包」而不是假装在解压。
"""

import os.fileassoc
import os.shellmenu


# 菜单项 id。与原版的动作名对应，但**不能**直接用 `-compress` 这种带短横线
# 的写法当注册表键名（多数工具都接受，但带短横线的键名在某些外壳里会被
# 当成选项）。所以用点分形式，映射关系写在 `VALUE` 里。
#
# ── 五项目标与原版一字不差 ──
# 原版（`shell_menu_model.cpp`）对单个压缩包给：
#     打开压缩文件 / 解压到... / 解压到「名字」 / 解压到当前目录
# 对其它选择给：
#     压缩到「名字.zip」 / 添加到压缩文件...
# 所以这里也按类型分成两组：`archive_only` 的项只在压缩包上出现，
# `other_only` 的项只在非压缩包上出现。判据交给 `AppliesTo`（见
# `archive_filter`），外壳在弹菜单那一刻求值。
#
# ── 为什么 label 是写死的，而原版是动态的 ──
# 原版用 `IContextMenu` 扩展，能在弹出菜单那一刻读选中项、把「解压到 a」
# 里的 a 换成包名。静态动词在注册表里就定死了，改不了。
#
# 取舍：装一个进程内 DLL 才能动态，而本项目的交付模型是「一个 exe」。
# 所以标签用**不含具体文件名**的说法（「解压到同名文件夹」而不是
# 「解压到 a」），点下去由程序自己算出那个名字——用户看到的结果一样。
ITEMS = (
    # 原版对单个压缩包的第一项是「打开压缩文件」，动作是**空开关**：
    # 不带开关 + 一个压缩包路径，`launch` 按后缀就推断成「打开」。
    ("aizip.open", "用 AiZip 打开压缩文件", "", "files", "archive"),
    ("aizip.extract", "用 AiZip 解压到...", "-extract", "files", "archive"),
    ("aizip.extract.to",
     "用 AiZip 解压到同名文件夹", "-extract-to-folder", "files", "archive"),
    ("aizip.extract.here", "用 AiZip 解压到当前目录", "-extract-here", "files",
     "archive"),
    # 压缩入口只对非压缩包显示：对一个 .7z 再「添加到压缩文件」没有意义，
    # 而原版也不会给——它的两项压缩入口出现在 `else` 分支里。
    ("aizip.compress", "用 AiZip 添加到压缩文件...", "-compress", "files",
     "other"),
    ("aizip.compress.zip", "用 AiZip 压缩", "-compress-zip", "files", "other"),
    # 目录只给压缩入口（「解压一个目录」没有意义），所以不受 AppliesTo 约束。
    ("aizip.compress.dir", "用 AiZip 添加到压缩文件...", "-compress",
     "directories", ""),
    ("aizip.compress.zip.dir", "用 AiZip 压缩", "-compress-zip", "directories", ""),
)

# 关联的扩展名：这些会被双击打开成 AiZip。
#
# ── 与原版 `kArchiveExts` 同一张表 ──
# 改一处必须同步另一处。少了某个后缀的症状是「双击 .txz 打开了别的程序」，
# 而用户不会想到是安装包漏了一行。
ASSOCIATIONS = (".zip", ".7z", ".rar", ".tar", ".gz", ".tgz", ".bz2",
                ".tbz2", ".xz", ".txz", ".cab", ".iso", ".wim", ".img",
                ".jar", ".apk", ".aar", ".epub", ".lzh", ".arj", ".z", ".001")


def archive_filter():
    """GAppliesTo 用的 AQS：只匹配压缩包后缀。

    ── 为什么需要它 ──
    原版对单个压缩包只给 4 项解压、对普通文件只给 2 项压缩（见
    `shell_menu_model.cpp` 的 `aiuiBuildShellMenu`）。那靠的是
    `IContextMenu` 扩展在弹菜单那一刻现算。静态动词没有扩展 DLL，能做到
    同一件事的只有 `AppliesTo`（Win7 起的机制，由外壳按 AQS 求值）。

    ── 为什么用通配而不是逐条列举 ──
    AQS 里 `OR` 串 22 条会变成一条几百字符的注册表值，而通配一条就够：
    表里的后缀没有共同特征（`.7z` 与 `.tar` 毫无关系），但**它们全都是
    「已知压缩包后缀」**，所以逐条 `System.FileName:"*.7z" OR ...`。

    `System.FileName` 是带扩展名的文件名，通配按整串匹配（`*.7z`），
    所以 `a.7z`、`A.7Z` 都命中，而 `a.7z.txt` 不命中。
    """
    parts = []
    for ext in ASSOCIATIONS:
        if len(parts) > 0:
            parts.append(" OR ")
        parts.append('System.FileName:"*' + ext + '"')
    return "".join(parts)


def quote(text):
    """给命令行参数加双引号。

    ── 为什么一律加，不判断「需不需要」 ──
    路径里带空格是常态（`Program Files`、中文桌面路径），而漏掉一次的症状
    是「右键点某个文件没反应」——那条命令行被外壳按空格切开了。全部加引号
    的代价只是看着多两个字符。
    """
    return '"' + text + '"'


def item_applies_to(kind):
    """菜单项的 `AppliesTo` 值。`kind` 是 `ITEM_KIND` 里那三个。"""
    if kind == "archive":
        return archive_filter()
    if kind == "other":
        # 非压缩包：`NOT` 整条压缩包条件。AQS 支持 `NOT (...)`，括号不可省
        # ——`NOT a OR b` 会被解析成 `(NOT a) OR b`，于是条件形同虚设。
        return "NOT (" + archive_filter() + ")"
    return ""


def install(exe_path):
    """装菜单项与文件关联。返回失败原因列表（空表示全成功）。

    ── 为什么要先查再写 ──
    每次启动都全量重写这 30 项（8 菜单 + 22 关联）实测要 ~950ms，而其中
    绝大多数项根本没变。窗口在 `show()` 之前等这 950ms，用户看到的就是
    「双击后卡一秒多才出现窗口」。

    所以每一项先读回现值，与目标值一致就跳过。读取是一次注册表查询，
    写入是「打开 + 两次写 + 关」再加一次 `SHChangeNotify`——后者会通知
    整个外壳刷新图标缓存，单价约 10ms，22 次叠起来就是两百多毫秒。

    ── 为什么比对的是命令行而不是「键存在」 ──
    exe 挪了位置之后键还在、命令行里的路径却过期了。只判 `has` 会把这种
    情况当成「已装好」跳过，症状是「把程序换个目录，右键菜单就失灵」。

    ── 为什么仍然保留「先删再加」 ──
    这一项要重写时才删——删是为了处理「这一版删掉了一个旧 id」那种情况，
    而 `add` 对同 id 是覆盖，删不删都等价。判断为「已一致」时两者都不做。
    """
    errors = []
    for item_id, label, action, target, kind in ITEMS:
        command = quote(exe_path) + " " + action + " " + '"%1"'
        applies_to = item_applies_to(kind)
        # `target == "background"` 时没有 %1，只有 %V；这里不注册背景项，
        # 所以不需要那条分支。
        if os.shellmenu.command(item_id, target) == command and \
                os.shellmenu.label(item_id, target) == label and \
                os.shellmenu.applies_to(item_id, target) == applies_to:
            continue
        remove(item_id, target)
        problem = os.shellmenu.add(item_id, label, command, target, applies_to)
        if problem != "":
            errors.append(item_id + ": " + problem)

    for ext in ASSOCIATIONS:
        # `owned` 的判据是「启动命令里是不是本 exe」，正好是这里要问的
        # 那句：换了目录之后 owned 为假，关联会被重写。
        if os.fileassoc.owned(ext):
            continue
        problem = os.fileassoc.register(ext, "")
        if problem != "":
            errors.append(ext + ": " + problem)
    return errors


def uninstall():
    """撤掉菜单项与文件关联。幂等，返回失败原因列表（空表示全成功）。

    ── 为什么返回错误而不是静默 ──
    卸载器读返回值决定要不要告诉用户「还有东西没清干净」或者直接
    重来一次。上一版什么都不返回，于是 `AiSetupConfigRemove` 永远报成功——
    用户看到「卸载完成」而右键菜单还在，那是最难解释的一种失败。

    ── 顺序：先菜单后关联 ──
    菜单项引用 exe 路径，关联引用 ProgID。两者没有依赖，但菜单在先能让
    卸载途中被打断时（用户急着关进程）先恢复右键菜单这个更显眼的部分。
    """
    errors = []
    for item_id, _label, _action, target, _kind in ITEMS:
        problem = os.shellmenu.remove(item_id, target)
        if problem != "":
            errors.append(item_id + ": " + problem)
    for ext in ASSOCIATIONS:
        problem = os.fileassoc.unregister(ext)
        if problem != "":
            errors.append(ext + ": " + problem)
    return errors


def remove(item_id, target):
    """删一项。不存在时什么也不做（`remove` 本身幂等）。"""
    os.shellmenu.remove(item_id, target)


def installed_ids(target):
    """本程序在那个目标下装了哪些项。"""
    return os.shellmenu.entries(target)
