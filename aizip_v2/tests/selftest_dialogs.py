"""对话框自检：压缩 → 进度 → 打开结果 → 解压 → 校验内容。

── 为什么这份要真的压一遍 ──
对话框的价值全在「参数真的传到了内核」。只读控件值证明不了这件事：把
格式从 7z 改成 zip 之后产物仍是 7z，脚本层看起来完全正常。所以这里压完
再读回 format_name()。
"""

import os.path

import ui

import src.util as util
from src.kernelapi import Kernel

import src.main as main_module
import src.dialogs as dialogs


def write_text(path, text):
    handle = open(path, "w", "utf-8")
    handle.write(text)
    handle.close()


def check(label, got, want):
    if got == want:
        print("  ok  " + label + " = " + str(got))
    else:
        print("  FAIL " + label + " got " + str(got) + " want " + str(want))


def build_source(root):
    src = os.path.join(root, "myfiles")
    deep = os.path.join(src, "sub")
    if not os.path.isdir(deep):
        os.makedirs(deep)
    write_text(os.path.join(src, "a.txt"), "alpha\n")
    write_text(os.path.join(deep, "b.txt"), "beta\n")
    return src


def main():
    root = os.path.join(os.path.getcwd(), "fixture_dlg")
    if not os.path.isdir(root):
        os.makedirs(root)
    src = build_source(root)

    print("── parse_gb ──")
    check("empty", dialogs.parse_gb(""), 0)
    check("whole", dialogs.parse_gb("2"), 2)
    check("decimal", dialogs.parse_gb("1.5"), 1)
    check("junk", dialogs.parse_gb("abc"), 0)

    print("── split_extension ──")
    parts = dialogs.split_extension("a.tar.gz")
    check("tar.gz stem", parts[0], "a")
    check("tar.gz suffix", parts[1], ".tar.gz")
    parts = dialogs.split_extension("b.7z")
    check("7z stem", parts[0], "b")
    parts = dialogs.split_extension("noext")
    check("no suffix", parts[1], "")

    app = main_module.AiZipApp()

    print("── 压缩对话框 ──")
    app.ensure_dialogs()
    dialog = app.compress_dialog
    dialog.open([src], root, app.start_compress)
    check("dialog shown", app.dialog_host.visible, True)
    check("sources", len(dialog.sources), 1)
    # 默认选中的是 7Z（索引 1），输出路径该以 .7z 结尾。
    print("     path:", dialog.path.text)
    suffix_ok = dialog.path.text.endswith(".7z")
    check("default ext", suffix_ok, True)

    # 切成 ZIP，扩展名必须跟着换。
    dialog.format_group.checked_index = 0
    dialog.on_format_changed(0)
    print("     path after zip:", dialog.path.text)
    check("ext follows format", dialog.path.text.endswith(".zip"), True)

    # 指定一个确定的目标路径，级别用「最大」（索引 5）。
    target = os.path.join(root, "out.zip")
    if os.path.exists(target):
        os.remove(target)
    dialog.path.text = target
    dialog.level.selected = 5
    dialog.volume.text = ""
    dialog.password.text = ""

    print("── 确定 → 真的压 ──")
    dialog.on_ok(None)
    check("dialog closed", app.dialog_host.visible, False)
    check("archive exists", os.path.exists(target), True)
    check("compressed size > 0", os.path.getsize(target) > 0, True)
    check("opened result", app.archive is not None, True)
    check("format is ZIP", app.archive.format_name(), "ZIP")
    names = []
    for row in app.rows:
        names.append(row["display"])
    print("     rows:", names)
    check("row count", len(app.rows), 2)

    print("── 解压对话框 ──")
    out_dir = os.path.join(root, "unpacked")
    if os.path.isdir(out_dir):
        # 递归删目录在 AiPy 里没有现成能力，这里换一个全新的名字。
        out_dir = os.path.join(root, "unpacked2")
    app.extract_dialog.open(out_dir, app.start_extract)
    check("extract dialog shown", app.dialog_host.visible, True)
    check("target prefilled", app.extract_dialog.target.text, out_dir)

    print("── 确定 → 真的解 ──")
    app.extract_dialog.on_ok(None)
    check("extract dialog closed", app.dialog_host.visible, False)
    check("dir exists", os.path.isdir(out_dir), True)
    # 解压保留包内原结构（顶层目录 `myfiles/` 不剥掉）。剥掉它只发生在
    # 显示那一侧（strip_top_dir），因为用户浏览时不该看到多余的一层。
    unpacked = os.path.join(out_dir, "myfiles", "a.txt")
    check("file extracted", os.path.exists(unpacked), True)
    if os.path.exists(unpacked):
        handle = open(unpacked, "r", "utf-8")
        content = handle.read()
        handle.close()
        check("content", content.strip(), "alpha")

    print("── 密码框 ──")
    got = {}
    app.input_dialog.open("测试密码", "初始值", True, make_recorder(got))
    check("input dialog shown", app.dialog_host.visible, True)
    check("label", app.input_dialog.label.text, "测试密码")
    check("password mode", app.input_dialog.edit.password, True)
    app.input_dialog.edit.text = "secret"
    app.input_dialog.on_ok(None)
    check("dialog closed", app.dialog_host.visible, False)
    check("callback received", got["value"], "secret")

    print("── 进度框 ──")
    app.progress_dialog.open("正在测试", None)
    check("progress shown", app.dialog_host.visible, True)
    app.progress_dialog.update(50, 200, "half.txt")
    check("bar value", app.progress_dialog.bar.value, 0.25)
    print("     detail:", app.progress_dialog.detail.text)
    app.progress_dialog.close()
    check("progress closed", app.dialog_host.visible, False)

    app.shutdown()
    print("done")


RECORD = {}


def make_recorder(got):
    """回调需要是脚本函数值，而这里又要把结果带回外层——用模块级字典中转。"""
    RECORD["got"] = got
    return record_value


def record_value(text):
    RECORD["got"]["value"] = text


main()
