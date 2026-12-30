"""主窗口的无界面自检：真实包 → 折叠顶层目录 → 逐层导航。

不调 show()：窗口一显示就阻塞在消息循环里，自动化里会挂死。这里只建视图树、
走一遍导航，然后读回列表与面包屑的实际内容。
"""

import os.path
import ui

import src.core.util as util
from src.core.kernelapi import Kernel

import src.main as main_module


def write_text(path, text):
    handle = open(path, "w", "utf-8")
    handle.write(text)
    handle.close()


def build_fixture(root):
    """造一个「所有内容都在 src/ 下」的包，验顶层目录折叠。"""
    if not os.path.isdir(root):
        os.makedirs(root)
    src = os.path.join(root, "src")
    deep = os.path.join(src, "docs", "nested")
    # makedirs 是递归的，但必须从最外层往里建：一次建到最深一层，
    # 中间目录由它自己补。
    if not os.path.isdir(deep):
        os.makedirs(deep)
    write_text(os.path.join(src, "readme.txt"), "hello\n")
    write_text(os.path.join(src, "docs", "guide.md"), "guide\n")
    write_text(os.path.join(deep, "deep.txt"), "deep\n")
    # ── 一个用普通文本扩展名的文件 ──
    # 「双击文件」会解压并交给默认程序。这里用 `.txt`——它是最常见的可读
    # 文件，`open_with` 在测试机上一定能成功（记事本），而测试里会把「真的
    # 启动程序」这一步关掉（`open_with_enabled = False`），所以不会弹窗口。
    #
    # 早先这里用的是 `.aizipprobe` 这种杜撰的扩展名，靠「系统不认识它」
    # 让 `open_with` 自然失败来避免弹窗。那是拿一个假类型规避测试环境问题，
    # 而真实用户根本不会遇到——夹具应该长得像真实用户的东西。
    write_text(os.path.join(src, "notes.txt"), "notes\n")
    # ── 一个没有扩展名的文件 ──
    # 真实包里很常见（README、LICENSE、Makefile）。而「按扩展名要图标」这条
    # 路会拼出 `file:`，ui 认不出就抛异常——`bind_view` 被从中间掐断，后面
    # 的类型/大小/时间停在上一行（用户报的「串台」）。
    #
    # 夹具必须真的包含它：只造有扩展名的文件时，那条路一次都走不到。
    write_text(os.path.join(src, "README"), "no extension here\n")

    kernel = Kernel("")
    archive = os.path.join(root, "fixture.7z")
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


def tree_index_of(app, path):
    """树里某个完整包内路径是第几行；找不到返回 -1。"""
    i = 0
    while i < len(app.tree_paths):
        if app.tree_paths[i] == path:
            return i
        i = i + 1
    return -1


def row_index_of_rows(app, name):
    """右侧列表里按显示名找行下标；找不到返回 -1。"""
    i = 0
    while i < len(app.rows):
        if app.rows[i]["display"] == name:
            return i
        i = i + 1
    return -1


def main():
    root = os.path.join(os.path.getcwd(), "fixture_data")
    if not os.path.isdir(root):
        os.makedirs(root)
    archive = build_fixture(root)
    print("fixture:", os.path.getsize(archive), "bytes")

    app = main_module.AiZipApp()
    print("── 初始状态 ──")
    check("home visible", app.home_pane.visible, True)
    check("browse visible", app.browse_pane.visible, False)

    print("── 打开 ──")
    opened = app.open_path(archive)
    check("opened", opened, True)
    check("browse visible", app.browse_pane.visible, True)
    check("home visible", app.home_pane.visible, False)
    check("format", app.archive.format_name(), "7Z")

    # 包里全部内容在 src/ 下，所以进去应该直接看到 README、docs 与两个 txt。
    print("── 根层（顶层目录已折叠）──")
    names = []
    for row in app.rows:
        names.append(row["display"])
    print("     rows:", names)
    check("root count", len(app.rows), 4)
    check("dir first", app.rows[0]["is_dir"], True)
    check("dir name", app.rows[0]["display"], "docs")
    # 目录在前，其余按**小写**名字排（排序键是 `path.lower()`）：
    # `notes.txt` < `readme`（README）< `readme.txt`（更短的前缀更小）。
    check("notes file", app.rows[1]["display"], "notes.txt")
    check("no-ext file", app.rows[2]["display"], "README")
    check("no-ext is file", app.rows[2]["is_dir"], False)
    check("file name", app.rows[3]["display"], "readme.txt")
    # 期望 7 而不是 6：`fs.open(..., "w")` 是文本模式，Windows 上 `\n` 会被
    # 写成 CRLF，所以"hello\n"落盘是 7 字节。内核报的是盘上的真实大小。
    check("file size formatted", app.rows[3]["size"], 7)

    # ── 列表画出来的必须与数据逐行一致 ──
    #
    # 用户报的是「文件与文件夹串台、图标也错」。根因是 `bind_view` 先算一项
    # 写一项，而「没有扩展名的文件」会让图标那一行抛异常（`file:` 不是合法
    # 名字），于是后面三项（类型/大小/时间）**停在上一行绑过的值**——名称是
    # 新的，其余是别人的。
    #
    # 判据必须是「画面上的那一行」而不是数据里的那一行：数据一直是对的。
    # `row_view(i)` 拿到的是这一帧真的绑在第 i 行上的视图。
    print("── 列表实际绑定的内容 ──")
    app.win.layout()
    drawn_types = []
    i = 0
    while i < len(app.rows):
        view = app.list.row_view(i)
        if view is None:
            drawn_types.append("<无视图>")
        else:
            drawn_types.append(view.find("type").text)
        i = i + 1
    print("     types:", drawn_types)
    check("每一行都有视图", drawn_types.count("<无视图>"), 0)
    # 四行分别为：目录 / notes.txt / README（无扩展名）/ readme.txt —— 每行的
    # 类型都必须与数据一致。串台时那条没扩展名的行会是上一行的值或空串。
    check("row0 painted", drawn_types[0], "文件夹")
    check("row1 painted", drawn_types[1], "TXT 文件")
    check("row2 painted", drawn_types[2], "文件")
    check("row3 painted", drawn_types[3], "TXT 文件")
    # 大小栏：目录留空、文件是格式化过的体积。串台时这里会是上一行的数字。
    view2 = app.list.row_view(2)
    check("row2 painted size", view2.find("size").text, "19 B")

    print("── 进入 docs ──")
    app.navigate("docs")
    names = []
    for row in app.rows:
        names.append(row["display"])
    print("     rows:", names)
    check("docs count", len(app.rows), 2)
    check("docs dir", app.rows[0]["display"], "nested")
    check("docs file", app.rows[1]["display"], "guide.md")
    check("docs dir path", app.current_dir, "docs")

    print("── 进入 nested ──")
    app.navigate("docs/nested")
    check("nested count", len(app.rows), 1)
    check("nested file", app.rows[0]["display"], "deep.txt")
    check("nested dir path", app.current_dir, "docs/nested")

    print("── 上级 ──")
    app.on_up(None)
    check("back to docs", app.current_dir, "docs")
    app.on_up(None)
    check("back to root", app.current_dir, "")
    app.on_up(None)
    check("stays at root", app.current_dir, "")

    # ── 树里点文件：右侧要切到它的父目录并选中它 ──
    #
    # ── 为什么这条必须验「右侧也选中」而不只是「切了目录」 ──
    # 只切目录的话，右侧一个都没选中，「删除选中」「提取选中」都是灰的，
    # 用户点了树里的文件却没法对它做任何事——那正是这条要挡的形态。
    print("── 树里点文件（同步右侧选中）──")
    app.navigate("")
    index = tree_index_of(app, "docs/nested/deep.txt")
    check("tree has deep.txt", index >= 0, True)
    app.on_tree_select(index)
    check("tree file changes dir", app.current_dir, "docs/nested")
    # 列表里只有一项，选中它就应该是 0。
    check("tree file selects row", app.list.selected, 0)
    check("tree file row name", app.rows[app.list.selected]["display"], "deep.txt")
    # 树本身仍停在文件那一行，不该被 navigate 拉到目录行上。
    check("tree keeps file row", app.tree.selected, index)

    # ── 反向：右侧选中时树要跟着亮 ──
    # 这条与上一条是同一条规则的两半。只验前者时，一个「树 → 右侧」单向
    # 实现的照样通过，而用户在右侧点文件时树还停在别处。
    print("── 右侧选中（同步树高亮）──")
    app.navigate("docs")
    guide = row_index_of_rows(app, "guide.md")
    check("docs has guide", guide >= 0, True)
    app.on_select(guide)
    check("list select lights tree",
          app.tree.selected, tree_index_of(app, "docs/guide.md"))

    # ── 这里必须走 on_activate，不能直接 navigate ──
    # 上面每一段都写 `app.navigate("docs/nested")`，也就是喂完整路径。
    # 而真实双击交给 navigate 的是**当前目录内的相对名**（`children_of` 的
    # path 就那么短）。两条路径不一致时，测试全绿、界面却只能进一层——
    # 用户报的「面包屑永远 2 级」正是这个。
    print("── 双击逐层深入（相对名要拼到当前目录）──")
    app.navigate("")
    app.on_activate(0)
    check("dbl into docs", app.current_dir, "docs")
    app.on_activate(0)
    check("dbl into nested", app.current_dir, "docs/nested")

    # ── 双击文件：解到预览目录，再交给默认程序 ──
    #
    # 这条要验的是「解压落盘 + 路径拼得对」——文件双击的失败模式几乎全在这
    # 两处：解错了条目（拿到别人的内容）、或拼错了路径（`ShellExecute`
    # 找不到）。夹具用普通的 `notes.txt`：真实用户双击的就是这种文件。
    #
    # 测试里把「真的启动程序」那一步关掉（`open_with_enabled = False`），
    # 所以不会弹出记事本——那与扩展名无关，不该靠一个杜撰的类型来规避。
    print("── 双击文件（解压 + 打开）──")
    app.navigate("")
    app.open_with_enabled = False
    app.on_activate(1)

    check("file activate stays at root", app.current_dir, "")
    # 解压按**包内原始路径**落盘（含剥掉的那个公共顶层目录），所以磁盘
    # 路径要带 `top_prefix`——少拼这一段的症状正是「解压后找不到文件」。
    import src.archive.mirror as mirror_module
    preview = mirror_module.preview_dir_for(app.archive_path)
    disk = os.path.join(preview,
                        (app.top_prefix + "notes.txt").replace("/", "\\"))
    check("preview extracted", os.path.isfile(disk), True)
    if os.path.isfile(disk):
        handle = open(disk, "r")
        body = handle.read()
        handle.close()
        check("preview content", body.find("notes") >= 0, True)
    # 预览不该把包标记成「已修改」——否则点一次导出会莫名多出一个包。
    check("preview not dirty", app.mirror is None or not app.mirror.dirty, True)

    # ── 子目录里的文件：路径必须拼上 current_dir ──
    #
    # 行里的 path 只是当前目录内的相对名。漏拼 current_dir 时根目录能打开、
    # 一进子目录就提示「找不到这一项在包里的位置」。
    print("── 子目录里双击文件（真实事件）──")
    app.navigate("docs")
    app.win.layout()
    guide_row = row_index_of_rows(app, "guide.md")
    check("guide row exists", guide_row >= 0, True)
    area = app.list.bounds
    rh = app.list.row_height
    gx = area[0] + 40
    gy = area[1] + guide_row * rh + rh // 2
    app.win.mouse_down(gx, gy)
    app.win.mouse_up(gx, gy)
    app.win.double_click(gx, gy)
    check("guide stays in docs", app.current_dir, "docs")
    guide_disk = os.path.join(
        preview, (app.top_prefix + "docs/guide.md").replace("/", "\\"))
    check("guide extracted", os.path.isfile(guide_disk), True)
    if os.path.isfile(guide_disk):
        handle = open(guide_disk, "r")
        guide_body = handle.read()
        handle.close()
        check("guide content", guide_body.find("guide") >= 0, True)

    print("── 关闭 ──")
    app.close_archive()
    check("archive closed", app.archive, None)
    check("home back", app.home_pane.visible, True)
    app.shutdown()
    print("done")


main()
