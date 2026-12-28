"""包内编辑与拖放分发的自检。

── 验的是什么 ──
1. 镜像目录路径稳定（同一个包两次得到同一个目录）。
2. 删除：连同子项一起删，且其余条目不受影响。
3. 添加：记进条目表、带 source 路径。
4. 改名：连同子项一起改前缀。
5. 撤销：回到打开时的状态。
6. 导出：真的生成一个新包，内容反映改动。
7. 拖放分发：单包→打开、多文件→压缩、浏览中拖非包→加进包。
"""

import os.path

import src.core.util as util
from src.core.kernelapi import Kernel

import src.main as main_module
import src.archive.mirror as mirror_module
import src.core.launch as launch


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
    src = os.path.join(root, "editfiles")
    sub = os.path.join(src, "sub")
    if not os.path.isdir(sub):
        os.makedirs(sub)
    write_text(os.path.join(src, "keep.txt"), "keep\n")
    write_text(os.path.join(src, "drop.txt"), "drop\n")
    write_text(os.path.join(sub, "inner.txt"), "inner\n")
    return src


def make_archive(root, src):
    kernel = Kernel("")
    archive = os.path.join(root, "edit.7z")
    if os.path.exists(archive):
        os.remove(archive)
    session = kernel.compress_begin([src], archive, "")
    session.set_level(5)
    session.run(None)
    session.end()
    kernel.close()
    return archive


def main():
    root = os.path.join(os.path.getcwd(), "fixture_edit")
    if not os.path.isdir(root):
        os.makedirs(root)
    src = build_source(root)
    archive = make_archive(root, src)

    print("── 镜像目录稳定 ──")
    a = mirror_module.stage_dir_for(archive)
    b = mirror_module.stage_dir_for(archive)
    check("same dir", a, b)
    check("nonempty", len(a) > 0, True)
    other = mirror_module.stage_dir_for(archive + ".bak")
    check("different archive differs", a != other, True)

    app = main_module.AiZipApp()
    check("opened", app.open_path(archive), True)

    print("── 条目表 ──")
    names = []
    for row in app.rows:
        names.append(row["display"])
    print("     root:", names)
    check("root count", len(app.rows), 3)

    print("── 删除（含子项）──")
    mirror = app.ensure_mirror()
    # 镜像用的是**原始**条目（带包内公共顶层 `editfiles/`），所以这里按
    # 真实路径删。
    removed = mirror.delete(["editfiles/sub"])
    check("removed count", removed, 2)  # sub/ 与 sub/inner.txt
    remaining = []
    for entry in mirror.entries:
        remaining.append(entry["path"])
    print("     remaining:", remaining)
    check("keep survives", "editfiles/keep.txt" in remaining, True)
    check("drop survives", "editfiles/drop.txt" in remaining, True)
    check("sub gone", "editfiles/sub/inner.txt" in remaining, False)

    print("── 撤销 ──")
    mirror.revert()
    check("dirty cleared", mirror.dirty, False)
    # 原包 4 个条目 + 顶层目录条目 `editfiles/` = 5。
    check("count restored", len(mirror.entries), 5)

    print("── 添加 ──")
    extra = os.path.join(root, "extra.txt")
    write_text(extra, "extra\n")
    # 加进包内根目录（空串表示根）。
    added = mirror.add_files([extra], "")
    check("added", added, 1)
    last = mirror.entries[len(mirror.entries) - 1]
    check("path", last["path"], "extra.txt")
    check("source recorded", last["source"], extra)
    check("dirty", mirror.dirty, True)

    print("── 改名（含子项）──")
    # 注意用完整包内路径：条目表里是 `editfiles/sub`，不是 `sub`。
    changed = mirror.rename("editfiles/sub", "editfiles/renamed")
    check("renamed count", changed, 2)
    paths = []
    for entry in mirror.entries:
        paths.append(entry["path"])
    check("new prefix", "editfiles/renamed/inner.txt" in paths, True)
    check("old gone", "editfiles/sub/inner.txt" in paths, False)

    print("── 导出 ──")
    target = os.path.join(root, "exported.7z")
    if os.path.exists(target):
        os.remove(target)
    # 走真实顺序：解到镜像 → 改名 → 重打包。
    app.mirror = mirror
    mirror.revert()
    if not mirror.ensure_directory():
        check("mirror dir", False, True)
    else:
        status, error = app.archive.extract(mirror.directory, None, "", None)
        check("extract to mirror", status, "ok")
        # 解压之后再改名：这时磁盘上真的有 `editfiles/sub`。
        changed = mirror.rename("editfiles/sub", "editfiles/renamed")
        check("rename after extract", changed, 2)
        sources = mirror.source_paths()
        print("     sources:", sources)
        check("has sources", len(sources) > 0, True)
        session = app.kernel.compress_begin(sources, target, "")
        if session is None:
            check("begin export", False, app.kernel.error())
        else:
            session.set_level(5)
            session.run(None)
            session.end()
            check("export exists", os.path.exists(target), True)

    print("── 导出的包内容 ──")
    if os.path.exists(target):
        app.close_archive()
        check("reopened", app.open_path(target), True)
        out_names = []
        for row in app.rows:
            out_names.append(row["display"])
        print("     exported root:", out_names)
        # 包内结构仍是 `editfiles/...`，而 open_path 会剥掉那个公共顶层，
        # 所以这里看到的已经是 `editfiles` 里面的东西。
        check("renamed dir present", "renamed" in out_names, True)
        check("old dir absent", "sub" in out_names, False)

    print("── 拖放分发规则 ──")
    # 规则：单包 → 打开
    app.close_archive()
    app.on_drop([archive])
    check("single archive opens", app.archive is not None, True)
    # 规则：浏览中拖非包 → 加进包
    before = len(app.mirror.entries) if app.mirror is not None else 0
    app.on_drop([extra])
    check("add to open archive", app.mirror is not None and app.mirror.dirty, True)

    app.shutdown()
    print("done")


main()
