"""shell 集成注册的往返验证：装 → 读回状态 → 卸 → 确认干净。

── 为什么必须自己卸掉 ──
这份脚本会真的写 HKCU\\Software\\Classes。跑完不卸会让用户的右键菜单里
多出几项，而那不是测试该留下的东西。所以最后一定 uninstall。

── 为什么只断言 `component()` 与 `fileassoc.owned()` ──
真正画出菜单的是资源管理器进程里的 shellmenu.dll，在自动化里点不动。
但「组件登记齐了没有」由 `component()` 回答（DLL 在、InprocServer32 与
AppPath 指向当前进程、挂载键指向本 CLSID），而「关联归不归我们」由
`fileassoc.owned()` 回答——这两条正好覆盖了「安装真的把注册表写对了」的
全部可观察结果。

菜单模型逐项读回（`Title` / `itemN` 那些值）留给 AiPy 自己的
`aipy_lib_os_shellmenu`：那边有 `reg query` 与真实 COM 探针，而本语言没有
`subprocess`，为此在这边引一套注册表读取只会重复一遍。
"""

import os.fileassoc
import os.shellmenu
import sys

import src.system.shellsetup as shellsetup


def check(label, got, want):
    if got == want:
        print("  ok  " + label + " = " + str(got))
    else:
        print("  FAIL " + label + " got " + str(got) + " want " + str(want))


def main():
    print("── 装之前是干净的 ──")
    check("component not ready", os.shellmenu.component(), False)

    print("── 安装 ──")
    errors = shellsetup.install(sys.executable())
    if len(errors) > 0:
        print("     errors:")
        for item in errors:
            print("       " + item)
    check("no install errors", len(errors), 0)
    check("component ready", os.shellmenu.component(), True)

    print("── 再装一次是幂等的 ──")
    # 主程序每次启动都会走这条路。第二遍必须同样成功，而且不能因为
    # 「模型已经写过」而报错——`register_component` 比完摘要就返回。
    errors = shellsetup.install(sys.executable())
    check("second install no errors", len(errors), 0)
    check("still ready", os.shellmenu.component(), True)

    print("── 文件关联 ──")
    check("7z owned", os.fileassoc.owned(".7z"), True)
    # ── 关联表要与菜单模型同一张 ──
    # 判据是「每一个都归我们」，而不是只看 .7z：漏掉某个后缀的症状是
    # 「双击 .txz 打开了别的程序」，而用户不会想到是安装包少了一行。
    missing = []
    for ext in shellsetup.ARCHIVE_EXTENSIONS:
        if not os.fileassoc.owned(ext):
            missing.append(ext)
    print("     unowned:", missing)
    check("all extensions owned", len(missing), 0)
    check("extension count", len(shellsetup.ARCHIVE_EXTENSIONS), 22)

    print("── 菜单模型与关联表同一张后缀表 ──")
    # 两处各持一份时「关联了 .txz 但右键没有解压项」是最典型的漂移。
    # 模型里用的就是 ARCHIVE_EXTENSIONS，所以这里断言的是「它没被抄成第二份」。
    check("model uses archive table",
          shellsetup.MENU_MODEL["archive_exts"] == list(
              shellsetup.ARCHIVE_EXTENSIONS), True)

    print("── 卸载 ──")
    errors = shellsetup.uninstall()
    check("uninstall no errors", len(errors), 0)
    check("component gone", os.shellmenu.component(), False)
    check("7z released", os.fileassoc.query(".7z"), "")

    print("── 卸载用的命令行开关 ──")
    # `--uninstall` 是安装器 `[uninstall]` 调到的入口，它必须被 parse_args
    # 认出来，而且不能被当成文件路径。
    import src.core.launch as launch
    action, paths, explicit = launch.parse_args(["AiZip.exe", "--uninstall"])
    check("--uninstall parsed", action, launch.ACTION_UNINSTALL)
    check("--uninstall explicit", explicit, True)
    check("--uninstall no paths", len(paths), 0)
    # 反向：带路径的普通调用不能被误判成卸载。
    action2, paths2, _e2 = launch.parse_args(["AiZip.exe", "a.zip"])
    check("plain open is not uninstall", action2, launch.ACTION_EXTRACT)
    check("plain open keeps path", paths2[0], "a.zip")
    # `--install-integration` 是安装器 `[commands]` 调到的入口，同理。
    action3, paths3, explicit3 = launch.parse_args(
        ["AiZip.exe", "--install-integration"])
    check("--install-integration parsed", action3,
          launch.ACTION_INSTALL_INTEGRATION)
    check("--install-integration explicit", explicit3, True)
    check("--install-integration no paths", len(paths3), 0)

    print("done")


main()
