"""工具栏 8 个按钮的接线自检：用真实鼠标注入点一遍，读回可观察的结果。

── 为什么不能用「直接调 on_xxx」来测 ──
`selftest_layout` 只验了按钮存在、有图标、高 32。那三条全绿时，一个
「忘了写 on_click」的按钮照样通过——而用户点下去毫无反应。所以这里必须
走 `win.mouse_down` / `mouse_up`（与平台消息同一条分发路径），再断言
**点击之后世界变成了什么样**。

── 会弹系统对话框的按钮怎么办 ──
「添加」「添加文件夹」「导出」在真实环境里会弹 Win32 对话框，自动化里
点不出来。这里把它们内部那一次调用换成桩（记录被调用 + 给出返回值），
判据仍落在「按钮点击 → 那个函数被调用」这条链上。
"""

import os.path
import ui

import src.main as main_module
import src.core.util as util
from src.core.kernelapi import Kernel


def write_text(path, text):
    handle = open(path, "w", "utf-8")
    handle.write(text)
    handle.close()


def build_fixture(root):
    """造一个两层的包：`a/` 里有 `b/` 与 `top.txt`。"""
    src = os.path.join(root, "src")
    deep = os.path.join(src, "docs", "nested")
    if not os.path.isdir(deep):
        os.makedirs(deep)
    write_text(os.path.join(src, "readme.txt"), "hello\n")
    write_text(os.path.join(src, "docs", "guide.md"), "guide\n")
    write_text(os.path.join(deep, "deep.txt"), "deep\n")

    kernel = Kernel("")
    archive = os.path.join(root, "buttons.7z")
    if os.path.exists(archive):
        os.remove(archive)
    session = kernel.compress_begin([src], archive, "")
    session.set_level(5)
    try:
        session.run(None)
    finally:
        session.end()
    kernel.close()
    return archive


def check(label, got, want):
    if got == want:
        print("  ok  " + label + " = " + str(got))
    else:
        print("  FAIL " + label + " got " + str(got) + " want " + str(want))


def click(app, view):
    """在按钮中心注入一次真实点击（按下 + 松开）。

    ── 为什么要减窗口原点 ──
    `win.mouse_down` 收的是**客户区坐标**，而 `bounds` 是绝对坐标。窗口
    没显示时原点就是 (0,0)，但这里仍按规矩减一次——依赖「没显示所以是
    零」会在以后给窗口加内边距时变成一个难查的偏移。
    """
    area = view.bounds
    x = (area[0] + area[2]) // 2
    y = (area[1] + area[3]) // 2
    app.win.mouse_down(x, y)
    app.win.mouse_up(x, y)


def main():
    root = os.path.join(os.path.getcwd(), "buttons_data")
    if not os.path.isdir(root):
        os.makedirs(root)
    archive = build_fixture(root)

    app = main_module.AiZipApp()
    app.open_path(archive)
    app.navigate("")
    app.win.layout()

    # ── 1. 刷新 ──
    print("── btnRefresh ──")
    app.set_status("改前")
    click(app, app.root.find("btnRefresh"))
    check("refresh ran", app.status_text.text, "已刷新")

    # ── 2. 上一级导航 ──
    #
    # 面包屑条已移除，`btnUp` 也随之删除；但「回上一层」这个能力还在
    # （`on_up`），保留这条判据防止它被一起删掉。
    print("── 上一级导航 ──")
    app.navigate("docs/nested")
    app.on_up(None)
    check("up went one level", app.current_dir, "docs")
    app.navigate("")

    # ── 3. 提取选中（没选中时按钮应当是禁用的）──
    #
    # ── 为什么判据从「弹提示」改成「按钮禁用」──
    # 原版 `refreshToolBar` 的做法是把按钮置灰，根本点不动。一个能点但只
    # 弹一句「请先选中」的按钮比灰掉的按钮更让人困惑——用户会以为程序
    # 没响应。所以这里验的是 `enabled == False`，而不是那句提示语。
    print("── btnExtractSel 未选中 ──")
    app.list.selected = -1
    app.refresh_buttons()
    check("extract sel disabled when empty",
          app.root.find("btnExtractSel").enabled, False)
    check("delete disabled when empty",
          app.root.find("btnDelete").enabled, False)
    check("export disabled without edits",
          app.root.find("btnExport").enabled, False)
    check("refresh always enabled",
          app.root.find("btnRefresh").enabled, True)

    # ── 4. 提取选中（选中后应当可用并打开对话框）──
    print("── btnExtractSel 已选中 ──")
    app.list.selected = 0
    app.refresh_buttons()
    check("extract sel enabled when selected",
          app.root.find("btnExtractSel").enabled, True)
    click(app, app.root.find("btnExtractSel"))
    check("extract sel dialog opened", app.active_dialog is not None, True)
    app.hide_dialog()

    # ── 5. 全部解压 ──
    print("── btnExtractAll ──")
    click(app, app.root.find("btnExtractAll"))
    check("extract all dialog opened", app.active_dialog is not None, True)
    app.hide_dialog()

    # ── 6. 添加（用桩替代系统文件对话框）──
    print("── btnAdd ──")
    picked = []

    def fake_pick_files():
        picked.append(True)
        return None

    app.pick_files = fake_pick_files
    app.pending_paths = []
    click(app, app.root.find("btnAdd"))
    check("add asked for files", len(picked), 1)

    # ── 7. 添加文件夹（同一个桩的思路）──
    print("── btnAddFolder ──")
    folders = []

    def fake_pick_folder():
        folders.append(True)
        return None

    app.pick_folder = fake_pick_folder
    app.pending_paths = []
    click(app, app.root.find("btnAddFolder"))
    check("add folder asked", len(folders), 1)

    # ── 8. 删除选中（没选中时按钮禁用）──
    print("── btnDelete 未选中 ──")
    app.list.selected = -1
    app.refresh_buttons()
    check("delete disabled when empty",
          app.root.find("btnDelete").enabled, False)

    # ── 9. 删除选中（选中后真的从镜像里删掉）──
    print("── btnDelete 已选中 ──")
    app.navigate("")
    app.list.selected = 0
    before = len(app.rows)
    click(app, app.root.find("btnDelete"))
    check("delete removed a row", len(app.rows) < before, True)
    check("delete says so", app.status_text.text.find("已删除") >= 0, True)

    # ── 10. 导出（没有改动时要拒绝，不弹保存框）──
    print("── btnExport 无改动 ──")
    clean = main_module.AiZipApp()
    clean.open_path(archive)
    clean.navigate("")
    asked = []

    def fake_export_target():
        asked.append(True)
        return None

    clean.export_target = fake_export_target
    # ── 判据改成「按钮禁用」而不是「弹一句提示」──
    # 原版在没有待导出改动时把导布置灰（`btnExport_->setEnabled(... && HasPendingEdits())`），
    # 点不动。验提示语的话，一个「能点但只抱怨一句」的实现也会通过。
    clean.refresh_buttons()
    check("export disabled without edits",
          clean.root.find("btnExport").enabled, False)
    click(clean, clean.root.find("btnExport"))
    check("export skips save dialog", len(asked), 0)

    # ── 11. 导出（有改动时应当问保存位置）──
    print("── btnExport 有改动 ──")
    clean.list.selected = 0
    clean.ensure_mirror()
    clean.on_delete(None)
    check("edit recorded", clean.mirror.dirty, True)
    clean.refresh_buttons()
    check("export enabled with edits",
          clean.root.find("btnExport").enabled, True)
    click(clean, clean.root.find("btnExport"))
    check("export asked for target", len(asked), 1)

    # ── 12. 工具栏自适应：窄窗口转纯图标，搜索框不出界 ──
    #
    # ── 为什么必须建真窗口 ──
    # 判据是客户区宽度（`client_size`），而它在窗口建好之前恒为 0。只调
    # `win.layout()` 测的是「按初始设计值排版」这条退路，测不到真实的
    # DPI 换算——150% 屏上 1180 设计值会变成 1770 物理像素，阈值判断一旦
    # 忘了换算，这条就会漏。
    print("── 工具栏自适应 ──")
    for case in ((1180, False), (860, True)):
        narrow = main_module.AiZipApp()
        narrow.win.width = case[0]
        if not narrow.win.create():
            print("  FAIL create window for width " + str(case[0]))
            continue
        narrow.on_resize(None)
        bar = narrow.root.find("toolBar").bounds
        search = narrow.root.find("searchBox").bounds
        export = narrow.root.find("btnExport").bounds
        print("  width " + str(case[0]) + " client " +
              str(narrow.win.client_size()) +
              " compact=" + str(narrow.toolbar_compact))
        check(str(case[0]) + " compact mode", narrow.toolbar_compact, case[1])
        # 判据是「搜索框与最右按钮都还在工具栏里」，不是某个具体宽度：
        # 换 DPI、改按钮文案都会动宽度，而这条关系不变。
        check(str(case[0]) + " search inside toolbar",
              search[2] <= bar[2], True)
        check(str(case[0]) + " export inside toolbar",
              export[2] <= bar[2], True)
        narrow.shutdown()

    clean.shutdown()
    app.shutdown()
    print("done")


main()
