"""文件关联：注册与撤销。

── 右键菜单呢？ ──
菜单是**动态**的（`解压到 "a"` 要读实际文件名），只能由资源管理器进程内的
COM 组件画出来。那一份在 `config/shell_menu_com.cpp` + `config/shell_menu_model.cpp`
里，由 `AiZipConfig.dll` 承载并注册——见 `config/AiZipConfig.cpp` 的
`registerMenuHandler`。

本文件只管「后缀 → 本程序」这一半：它是纯注册表写入，用 `os.fileassoc`
就够了，不必让安装器为它多起一个进程。

── 为什么这两件事分在两处 ──
菜单要跟着「弹菜单那一刻的选中项」变，必须是进程内组件；文件关联是静态的
注册表项，与选中项无关。放在一处会让一方为另一方付出代价（组件里写关联
等于把注册表逻辑塞进资源管理器进程）。
"""

import os.fileassoc


# 关联的扩展名：这些会被双击打开成 AiZip。
#
# ── 与原版 `kArchiveExts` 同一张表 ──
# 改一处必须同步另一处。少了某个后缀的症状是「双击 .txz 打开了别的程序」，
# 而用户不会想到是安装包漏了一行。
ASSOCIATIONS = (".zip", ".7z", ".rar", ".tar", ".gz", ".tgz", ".bz2",
                ".tbz2", ".xz", ".txz", ".cab", ".iso", ".wim", ".img",
                ".jar", ".apk", ".aar", ".epub", ".lzh", ".arj", ".z", ".001")


def install(exe_path):
    """注册文件关联。返回失败原因列表（空表示全成功）。

    参数 `exe_path` 保留是为了与调用方（安装器 ABI、主程序自愈）的签名一致；
    关联实际用的是「当前进程的 exe」，而两者的语义在安装场景里是同一个。
    """
    del exe_path  # 未使用：关联目标由 os.fileassoc 按当前进程决定

    errors = []
    for ext in ASSOCIATIONS:
        # `owned` 的判据是「启动命令里是不是本 exe」，正好是这里要问的那
        # 句：换了目录之后 owned 为假，关联会被重写。
        if os.fileassoc.owned(ext):
            continue
        problem = os.fileassoc.register(ext, "")
        if problem != "":
            errors.append(ext + ": " + problem)
    return errors


def uninstall():
    """撤销文件关联。幂等，返回失败原因列表（空表示全成功）。

    ── 为什么返回错误而不是静默 ──
    卸载器读返回值决定要不要告诉用户「还有东西没清干净」。早先什么都不返回，
    于是 `AiSetupConfigRemove` 永远报成功——用户看到「卸载完成」而后缀还指着
    已删的程序，那是最难解释的一种失败。
    """
    errors = []
    for ext in ASSOCIATIONS:
        problem = os.fileassoc.unregister(ext)
        if problem != "":
            errors.append(ext + ": " + problem)
    return errors
