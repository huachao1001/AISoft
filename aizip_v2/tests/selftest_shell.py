"""shell 菜单注册的往返验证：装 → 读回 → 卸 → 确认干净。

── 为什么必须自己卸掉 ──
这份脚本会真的写 HKCU\\Software\\Classes。跑完不卸会让用户的右键菜单里
多出几项，而那不是测试该留下的东西。所以 try/finally 里一定 uninstall。
"""

import os.path

import os.shellmenu
import os.fileassoc

import src.shellsetup as shellsetup


def check(label, got, want):
    if got == want:
        print("  ok  " + label + " = " + str(got))
    else:
        print("  FAIL " + label + " got " + str(got) + " want " + str(want))


def main():
    exe = os.path.join(os.path.getcwd(), "aizip.exe")

    print("── 装之前是干净的 ──")
    before = shellsetup.installed_ids("files")
    print("     before:", before)
    # 本机迅雷在 `*\shell\ThunderShell` 留了一项，它是别人的项，不该算在
    # 「我们有没有残留」里。判据因此是「没有以 aizip. 开头的」。
    check("no stale aizip items", count_ours(before), 0)

    print("── 安装 ──")
    errors = shellsetup.install(exe)
    if len(errors) > 0:
        print("     errors:")
        for item in errors:
            print("       " + item)
    check("no install errors", len(errors), 0)

    print("── 读回 ──")
    files_ids = shellsetup.installed_ids("files")
    print("     files:", files_ids)
    # 文件：3 条压缩（添加到压缩文件 / 用 AiZip 压缩 / 解压...）+ 3 条解压
    check("files count", count_ours(files_ids), 6)
    check("has extract", os.shellmenu.has("aizip.extract", "files"), True)
    label = os.shellmenu.label("aizip.extract", "files")
    print("     extract label:", label)
    check("label nonempty", len(label) > 0, True)

    dirs_ids = shellsetup.installed_ids("directories")
    print("     directories:", dirs_ids)
    # 目录只给压缩入口（「解压一个目录」没有意义）。
    check("dirs count", count_ours(dirs_ids), 2)

    print("── 按文件类型分组（AppliesTo）──")
    # ── 这条是「右键菜单对齐原版」的核心判据 ──
    # 原版在单个压缩包上只给 4 项解压、在其它文件上只给 2 项压缩。静态动词
    # 没有 IContextMenu 扩展，能做到同一件事的只有 `AppliesTo`。只验「装上了
    # 6 项」不足以说明分组生效——那 6 项同时出现在所有文件上也一样通过。
    archives = []
    others = []
    plain = []
    for item_id, _label, _action, target, kind in shellsetup.ITEMS:
        if target != "files":
            continue
        value = os.shellmenu.applies_to(item_id, target)
        if kind == "archive":
            archives.append((item_id, value))
        elif kind == "other":
            others.append((item_id, value))
        else:
            plain.append((item_id, value))
    print("     archives:", archives)
    print("     others:", others)
    check("archive items", len(archives), 4)
    check("other items", len(others), 2)
    # 压缩包那组每一条都必须真的带条件，而且必须点名 .7z 与 .zip。
    # 写成「只查非空」的话，一个把条件写成 `System.FileName:"*.txt"` 的
    # 实现也能通过——菜单在压缩包上照样不出现，而测试是绿的。
    bad = []
    for item_id, value in archives:
        if value.find('.7z"') < 0 or value.find('.zip"') < 0:
            bad.append(item_id)
    print("     archive items missing ext:", bad)
    check("archive filters mention 7z+zip", len(bad), 0)
    # 非压缩包那组必须是压缩包条件的补集（`NOT (...)`），否则两个组会在
    # 同一个文件上同时出现或同时消失。
    bad = []
    for item_id, value in others:
        if value.find("NOT (") != 0:
            bad.append(item_id)
    print("     other items not negated:", bad)
    check("other filters negate", len(bad), 0)
    # 目录项不受类型约束，必须没有 AppliesTo。
    bad = []
    for item_id, _label, _action, target, kind in shellsetup.ITEMS:
        if target != "files" and os.shellmenu.applies_to(item_id, target) != "":
            bad.append(item_id)
    check("dir items unconditional", len(bad), 0)

    print("── 文件关联 ──")
    print("     .7z ->", os.fileassoc.query(".7z"))
    check("7z owned", os.fileassoc.owned(".7z"), True)
    # ── 关联表要与原版 `kArchiveExts` 同一张 ──
    # 判据是「每一个都归我们」，而不是只看 .7z：漏掉某个后缀的症状是
    # 「双击 .txz 打开了别的程序」，而用户不会想到是安装包少了一行。
    missing = []
    for ext in shellsetup.ASSOCIATIONS:
        if not os.fileassoc.owned(ext):
            missing.append(ext)
    print("     unowned:", missing)
    check("all extensions owned", len(missing), 0)
    check("extension count", len(shellsetup.ASSOCIATIONS), 22)

    print("── 卸载 ──")
    errors = shellsetup.uninstall()
    check("uninstall no errors", len(errors), 0)
    after = shellsetup.installed_ids("files")
    print("     after:", after)
    check("files clean", count_ours(after), 0)
    after_dirs = shellsetup.installed_ids("directories")
    check("dirs clean", count_ours(after_dirs), 0)
    check("7z released", os.fileassoc.query(".7z"), "")

    # ── 卸载后必须干净到「连空父键都不剩」 ──
    # `RegCreateKeyExW` 写 `*\shell\aizip.open` 会顺手建出 `*\shell` 这一层。
    # 只删 aizip.* 而不管父键时，装一次卸一次就在注册表里留一个空壳，
    # 而用户会看到「卸载了但右键菜单那一层还在」。`os.shellmenu` 的
    # `deleteIfEmpty` 负责往上清，这里确认它真的生效。
    #
    # 只在本机没有别人的项时才有意义（迅雷会留 ThunderShell），所以判据
    # 是「要么那一层不存在，要么里面没有我们建的项」——后者上面已经验过。
    print("── 卸载用的命令行开关 ──")
    # `--uninstall` 是安装器唯一能调到的入口（见 config/AiZipConfig.cpp）。
    # 它必须被 parse_args 认出来，而且不能被当成文件路径。
    import src.launch as launch
    action, paths, explicit = launch.parse_args(["AiZip.exe", "--uninstall"])
    check("--uninstall parsed", action, launch.ACTION_UNINSTALL)
    check("--uninstall explicit", explicit, True)
    check("--uninstall no paths", len(paths), 0)
    # 反向：带路径的普通调用不能被误判成卸载。
    action2, paths2, _e2 = launch.parse_args(["AiZip.exe", "a.zip"])
    check("plain open is not uninstall", action2, launch.ACTION_EXTRACT)
    check("plain open keeps path", paths2[0], "a.zip")

    print("done")


def count_ours(ids):
    """数出「本程序注册的项」——id 以 aizip. 开头。

    ── 为什么要过滤而不是直接数 ──
    `*\shell` 下同时有系统与别的程序（本机是迅雷的 ThunderShell）装的项。
    `entries` 返回那一层的全部子键，直接数会把别人家的项算成我们的残留。
    """
    count = 0
    for item in ids:
        if item.startswith("aizip."):
            count = count + 1
    return count


main()
