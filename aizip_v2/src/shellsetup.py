"""右键菜单与文件关联：注册与撤销（纯 Python，不依赖任何自定义 DLL）。

── 右键菜单 ──
菜单是**动态**的：「解压到 "a"」「压缩到 "a.zip"」要按右键那一刻的文件名
算出来，而注册表静态动词的文字在注册那一刻就定死了。能做动态文案的只有资源
管理器进程内的 COM 组件——那是一个 DLL，AiPy 自带一份通用的
（`shellmenu.dll`，`pcc --exe` 会把它放到 AiZip.exe 旁边），本文件只
负责把「这个应用的菜单长什么样」写进注册表（`os.shellmenu.register_component`）。

DLL 里没有任何 AiZip 的名字：它只读注册表里的菜单模型，把 `{stem}` 这类
占位符换成实际文件名。所以换文案、加一项都只是改下面 MODEL 里的字符串，
不用碰 C++，也不用重新分发 DLL。

── 文件关联 ──
纯注册表写入，用 `os.fileassoc` 就够了。

── 为什么两件事写在一起 ──
都是「让资源管理器知道这个程序」，安装时一起装、卸载时一起撤。分开只在两边
互相调用时才合理，而这里没有那种关系。
"""

import os.fileassoc
import os.path
import os.shellmenu
import sys


# 关联的扩展名：这些会被双击打开成 AiZip。
#
# ── 与菜单模型的压缩包后缀是同一张表 ──
# 少一个的症状各不相同：关联表少了 → 「双击 .txz 打开了别的程序」；菜单表
# 少了 → 「右键 .txz 没有解压项」。两处都从这一个常量取，就不会漂。
ARCHIVE_EXTENSIONS = (".zip", ".7z", ".rar", ".tar", ".gz", ".tgz", ".bz2",
                      ".tbz2", ".xz", ".txz", ".cab", ".iso", ".wim", ".img",
                      ".jar", ".apk", ".aar", ".epub", ".lzh", ".arj", ".z",
                      ".001")

# 双段扩展名：`a.tar.gz` 的主名是 `a`，不是 `a.tar`。菜单里「解压到 "a"」
# 用的就是这里的规则。
DOUBLE_EXTENSIONS = (".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst", ".tar.z")

# 单个压缩包时给解压，其余（普通文件、目录、多选、混选）给压缩。
MENU_MODEL = {
    # 第一项永远显示：任何东西都能交给爱压，压缩包就打开浏览。
    "title": "用爱压打开...",
    # 这些后缀被当成压缩包（决定「解压」还是「压缩」）。
    "archive_exts": list(ARCHIVE_EXTENSIONS),
    "double_exts": list(DOUBLE_EXTENSIONS),
    "items": [
        # 单个压缩包：解压到用户选的位置
        {"label": "解压到...", "argument": "-extract",
         "when": "singleArchive"},
        # 解压到同名子目录，目录名取压缩包主名
        {"label": "解压到 \"{stem}\"", "argument": "-extract-to-folder",
         "when": "singleArchive"},
        # 直接摊到当前目录
        {"label": "解压到当前目录", "argument": "-extract-here",
         "when": "singleArchive", "separator": "1"},
        # 其余情况：压缩
        {"label": "压缩到 \"{target}.zip\"", "argument": "-compress-zip",
         "when": "notSingleArchive"},
        {"label": "添加到压缩文件...", "argument": "-compress",
         "when": "notSingleArchive", "separator": "1"},
    ],
    # ── 老版本（AiZip 1.x）留下的登记：升级时一起清掉 ──
    #
    # 那一版是另一种实现（AiUI 的 AiZipExt.dll），CLSID 与挂载键都不同。
    # 不清的话右键里会同时出现两份菜单——文案还几乎一样，用户看到的是
    # 「同一项重复了两遍」。
    #
    # 值是它当年写进注册表的东西：
    #   legacy_clsids        CLSID 树下的 GUID（不带 `CLSID\` 前缀）
    #   legacy_handler_ids   shellex\ContextMenuHandlers 下的键名
    #   legacy_verb_ids      更早的静态动词 id（`*\shell\<id>`）
    "legacy_clsids": ["{7B1F2C3A-5D4E-4F60-9A8B-1C2D3E4F5A6B}"],
    "legacy_handler_ids": ["AIUI_AIZip", "AIZip"],
    "legacy_verb_ids": [
        "aizip.open", "aizip.extract", "aizip.extract.to",
        "aizip.extract.here", "aizip.compress", "aizip.compress.zip",
        "aizip.compress.dir", "aizip.compress.zip.dir",
    ],
}


def install(exe_path):
    """注册右键菜单与文件关联。返回失败原因列表（空表示全成功）。

    `exe_path` 保留是为了与调用方（安装器、主程序自愈）的签名一致；两者的
    语义在安装场景里是同一个，而组件按「当前进程的 exe」定位。
    """
    del exe_path  # 未使用：目标由 os.shellmenu / os.fileassoc 按当前进程决定

    errors = []

    # ── 右键菜单 ──
    #
    # 直接写。`register_component` 自己比对模型摘要（没变就只读一次注册表、
    # 什么都不写），所以这里不必先用 `component()` 挡一层——而那一层恰恰会
    # 漏掉「升级后文案变了、路径却没变」：它只比路径，会回答「就绪」，新菜单
    # 于是永远写不进去。
    problem = os.shellmenu.register_component(MENU_MODEL)
    if problem != "":
        errors.append("菜单: " + problem)

    # ── 文件关联 ──
    for ext in ARCHIVE_EXTENSIONS:
        # `owned` 的判据是「启动命令里是不是本 exe」，正好是这里要问的
        # 那句：换了目录之后 owned 为假，关联会被重写。
        if os.fileassoc.owned(ext):
            continue
        problem = os.fileassoc.register(ext, "")
        if problem != "":
            errors.append(ext + ": " + problem)
    return errors


def uninstall():
    """撤销右键菜单与文件关联。幂等，返回失败原因列表（空表示全成功）。

    ── 为什么返回错误而不是静默 ──
    卸载器读返回值决定要不要告诉用户「还有东西没清干净」。早先什么都不返回，
    于是永远报成功——用户看到「卸载完成」而后缀还指着已删的程序。
    """
    errors = []

    problem = os.shellmenu.unregister_component(MENU_MODEL)
    if problem != "":
        errors.append("菜单: " + problem)

    for ext in ARCHIVE_EXTENSIONS:
        problem = os.fileassoc.unregister(ext)
        if problem != "":
            errors.append(ext + ": " + problem)
    return errors
