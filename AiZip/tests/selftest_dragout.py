"""拖出自动解压的自检。

── 验的是什么 ──
1. 拖出包内文件：先落到预览目录，返回真实路径且内容正确。
2. 拖出目录：连同其下全部成员一起落地。
3. 在子目录里拖：包内路径要拼上当前目录，不能只看行名。
4. 真实鼠标事件：按下后移动超过阈值才触发 `on_drag_start`，并先选中该行。
5. 新增条目：直接返回源路径（镜像里只记了 source，没有复制）。
6. 拖出去又拖回来：`.stage` 里的临时路径不被当成新文件加进包。
"""

import os
import os.path

import src.main as main_module
from src.core.kernelapi import Kernel
import src.archive.mirror as mirror_module


def write_text(path, text):
    handle = open(path, "w", "utf-8")
    handle.write(text)
    handle.close()


def read_text(path):
    handle = open(path, "r", "utf-8")
    text = handle.read()
    handle.close()
    return text


def check(label, got, want):
    if got == want:
        print("  ok  " + label + " = " + str(got))
    else:
        print("  FAIL " + label + " got " + str(got) + " want " + str(want))


def build_source(root):
    src = os.path.join(root, "src")
    nested = os.path.join(src, "docs", "nested")
    if not os.path.isdir(nested):
        os.makedirs(nested)
    write_text(os.path.join(src, "top.txt"), "top\n")
    write_text(os.path.join(src, "docs", "guide.md"), "guide\n")
    write_text(os.path.join(nested, "deep.txt"), "deep\n")
    return src


def make_archive(root, src):
    kernel = Kernel("")
    archive = os.path.join(root, "drag.7z")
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


def row_of(app, name):
    i = 0
    while i < len(app.rows):
        if app.rows[i]["display"] == name:
            return i
        i = i + 1
    return -1


def main():
    root = os.path.join(os.path.getcwd(), "dragout_data")
    if not os.path.isdir(root):
        os.makedirs(root)
    src = build_source(root)
    archive = make_archive(root, src)

    app = main_module.AiZipApp()
    app.drag_enabled = False
    check("opened", app.open_path(archive), True)
    app.win.layout()

    print("── 拖出文件 ──")
    row = row_of(app, "top.txt")
    paths = app.prepare_drag_paths(row)
    check("one path", len(paths), 1)
    if len(paths) > 0:
        check("file exists", os.path.isfile(paths[0]), True)
        check("content", read_text(paths[0]), "top\n")
        preview = mirror_module.preview_dir_for(archive)
        check("under preview", mirror_module.is_stage_path(paths[0]), True)
        check("in preview dir", paths[0].startswith(preview), True)

    print("── 拖出目录（连子项） ──")
    row = row_of(app, "docs")
    paths = app.prepare_drag_paths(row)
    check("one dir path", len(paths), 1)
    if len(paths) > 0:
        check("is dir", os.path.isdir(paths[0]), True)
        check("guide landed",
              os.path.isfile(os.path.join(paths[0], "guide.md")), True)
        check("deep landed",
              os.path.isfile(os.path.join(paths[0], "nested", "deep.txt")), True)
        check("deep content",
              read_text(os.path.join(paths[0], "nested", "deep.txt")), "deep\n")

    print("── 子目录里拖出 ──")
    app.navigate("docs")
    row = row_of(app, "guide.md")
    paths = app.prepare_drag_paths(row)
    check("guide one path", len(paths), 1)
    if len(paths) > 0:
        check("guide exists", os.path.isfile(paths[0]), True)
        check("guide content", read_text(paths[0]), "guide\n")
        check("guide path has docs", paths[0].find("docs") >= 0, True)

    print("── 拖出去又拖回来不加进包 ──")
    app.navigate("")
    before = len(app.raw_entries)
    app.on_drop(paths)
    check("drop back ignored", len(app.raw_entries), before)
    check("no mirror created", app.mirror, None)
    app.add_to_archive(paths)
    check("add back rejected", app.mirror, None)

    print("── 删除条目后仍按原始下标解出正确文件 ──")
    app.navigate("")
    app.list.selected = row_of(app, "docs")
    app.on_delete(None)
    row = row_of(app, "top.txt")
    check("top still present", row >= 0, True)
    paths = app.prepare_drag_paths(row)
    check("top one path after delete", len(paths), 1)
    if len(paths) > 0:
        check("top content after delete", read_text(paths[0]), "top\n")

    print("── 真实鼠标事件：移动超阈值才触发 ──")
    app.win.layout()
    row = row_of(app, "top.txt")
    app.list.selected = -1
    app.last_drag_paths = []
    area = app.list.bounds
    row_height = app.list.row_height
    x = area[0] + 40
    y = area[1] + row * row_height + row_height // 2
    app.win.mouse_down(x, y)
    check("down does not drag yet", len(app.last_drag_paths), 0)
    app.win.mouse_move(x + 1, y)
    check("tiny move does not drag", len(app.last_drag_paths), 0)
    app.win.mouse_move(x + 40, y)
    check("drag callback fired", len(app.last_drag_paths), 1)
    check("drag selects row", app.list.selected, row)
    if len(app.last_drag_paths) > 0:
        check("drag path exists", os.path.isfile(app.last_drag_paths[0]), True)
        check("drag path content", read_text(app.last_drag_paths[0]), "top\n")
    app.win.mouse_up(x + 40, y)

    print("── 回调本身返回路径列表 ──")
    app.drag_enabled = True
    returned = app.on_row_drag_start(row)
    app.drag_enabled = False
    check("callback returns paths", len(returned), 1)

    print("── 新增条目直接拖源路径 ──")
    extra = os.path.join(root, "extra.txt")
    write_text(extra, "extra\n")
    app.navigate("")
    app.add_to_archive([extra])
    row = row_of(app, "extra.txt")
    check("extra row present", row >= 0, True)
    paths = app.prepare_drag_paths(row)
    check("extra one path", len(paths), 1)
    if len(paths) > 0:
        check("extra is source path", paths[0], extra)
        check("extra content", read_text(paths[0]), "extra\n")

    print("── 临时路径判定 ──")
    check("preview is stage", mirror_module.is_stage_path(
        mirror_module.preview_dir_for(archive)), True)
    check("mirror is stage", mirror_module.is_stage_path(
        mirror_module.stage_dir_for(archive)), True)
    check("real file not stage", mirror_module.is_stage_path(extra), False)

    app.shutdown()
    print("done")


main()
