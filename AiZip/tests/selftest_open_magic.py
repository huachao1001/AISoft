"""「用爱压打开」的识别链：按内容认格式，认不出来就提示。

── 为什么这条要单独验 ──
用户的要求是「不管文件关联没关联、后缀对不对，都先自己认一遍」。这条链上
有三处只在运行期才看得出来：

* 内核确实会按魔数认出改名的包（`aizip_open` 会遍历所有 handler）；
* 7-Zip 的**分析器**（PE / PNG / FAT）会把任意二进制「成功打开」成一个
  单条目虚拟包——若放行，双击一个 exe 会说「打开成功、里面只有它自己」；
* 认不出来时必须弹提示，而不是像先前那样「猜一个压缩动作」。

三者都不会让别的测试红，只会让「用爱压打开」在普通文件上给出错误的结果。
"""

import os.path

import src.main as main_module
import src.ui.shared as shared
from src.core.kernelapi import Kernel
from src.system.startup import perform_pending

# 夹具是被造出来的压缩包副本，改名就能验「不看后缀」。
RENAMED = ("pack_noext", "pack_wrong.txt", "pack.dat", "pack.png")


def check(label, got, want):
    if got == want:
        print("  ok  " + label + " = " + str(got))
    else:
        print("  FAIL " + label + " got " + str(got) + " want " + str(want))


def copy_bytes(src, dst):
    handle = open(src, "rb")
    data = handle.read()
    handle.close()
    handle = open(dst, "wb")
    handle.write(data)
    handle.close()


def build_fixtures(root):
    """造一个真 zip，再拷成几个「后缀说了谎」的名字。返回 (zip, {名字: 路径})。"""
    src = os.path.join(root, "src")
    if not os.path.isdir(src):
        os.makedirs(src)
    handle = open(os.path.join(src, "a.txt"), "w", "utf-8")
    handle.write("magic probe\n" * 20)
    handle.close()

    kernel = Kernel("")
    if not kernel.loaded:
        return ("", {})
    archive = os.path.join(root, "pack.zip")
    if os.path.exists(archive):
        os.remove(archive)
    session = kernel.compress_begin([src], archive, "")
    if session is None:
        kernel.close()
        return ("", {})
    session.set_format("zip")
    try:
        status, _error = session.run(None)
    finally:
        session.end()
    kernel.close()
    if status != "ok":
        return ("", {})

    copies = {}
    for name in RENAMED:
        path = os.path.join(root, name)
        if os.path.exists(path):
            os.remove(path)
        copy_bytes(archive, path)
        copies[name] = path
    return (archive, copies)


def dialog_visible(app):
    """有弹窗挂着吗。独立窗口与 overlay 两种都要算。"""
    if app.dialog_host.visible:
        return True
    return shared.DIALOG_WINDOW["win"] is not None


def run_once(app, path):
    """把 path 当成「不带开关的启动参数」，跑一次分流。返回 (打开了吗, 弹窗了吗)。"""
    app.close_archive()
    if dialog_visible(app):
        app.hide_dialog()
    app.pending_action = ""
    app.pending_paths = [path]
    app.pending_explicit = False
    perform_pending(app)
    opened = app.archive is not None
    shown = dialog_visible(app)
    if shown:
        app.hide_dialog()
    return (opened, shown)


def main():
    root = os.path.join(os.path.getcwd(), "fixture_magic")
    if not os.path.isdir(root):
        os.makedirs(root)

    archive, copies = build_fixtures(root)
    if archive == "":
        print("  FAIL 无法造出夹具压缩包")
        return

    plain = os.path.join(root, "plain.txt")
    handle = open(plain, "w", "utf-8")
    handle.write("this is definitely not an archive\n")
    handle.close()

    # 一条 PNG 魔数、后面是零：分析器会把它当单条目虚拟包
    fake_png = os.path.join(root, "fake.png")
    handle = open(fake_png, "wb")
    handle.write(b"\x89PNG\r\n\x1a\n" + b"\x00" * 128)
    handle.close()

    app = main_module.AiZipApp()
    app.win.create()
    app.set_browsing(True)

    print("── 后缀说了谎也要认出来 ──")
    opened, shown = run_once(app, archive)
    check(".zip opens", opened, True)
    check(".zip no dialog", shown, False)
    for name in RENAMED:
        opened, shown = run_once(app, copies[name])
        check(name + " opens by content", opened, True)
        check(name + " no dialog", shown, False)

    print("── 认不出来就提示 ──")
    opened, shown = run_once(app, plain)
    check("plain text not opened", opened, False)
    check("plain text shows dialog", shown, True)
    # 分析器那条：放行的话它会被当成「打开成功」。
    opened, shown = run_once(app, fake_png)
    check("analyzer not treated as archive", opened, False)
    check("analyzer shows dialog", shown, True)

    app.shutdown()
    print("done")


main()
