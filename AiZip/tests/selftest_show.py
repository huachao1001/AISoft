"""真实窗口冒烟：按入口方式启动，开一个包，然后自己关窗。

── 为什么要单独一份 ──
`selftest_main.py` 不调 show()（一调就阻塞在消息循环里）。但「窗口真的能
建起来、布局真的能排、列表真的绑上适配器」只有走一遍 show() 才算验证过。
所以这里用 after() 定时关窗，让进程自己结束。
"""

import os.path
import sys

import ui

import src.core.util as util
from src.core.kernelapi import Kernel

import src.main as main_module


def write_text(path, text):
    handle = open(path, "w", "utf-8")
    handle.write(text)
    handle.close()


def build_fixture(root):
    src = os.path.join(root, "src")
    deep = src + "\\docs\\nested"
    if not os.path.isdir(deep):
        os.makedirs(deep)
    write_text(src + "\\readme.txt", "hello\n")
    write_text(src + "\\docs\\guide.md", "guide\n")
    write_text(deep + "\\deep.txt", "deep\n")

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


APP = None


def close_window(*args):
    """定时器到点关窗。

    ── 为什么不能写 `app.win.after(800, app.win.close)` ──
    `close` 是窗口的**只写属性**（脚本调 `win.close()` 是「关窗」这个动作，
    而读它没有意义）。只写属性不能当值取出，所以拿不到那个方法去当回调。
    库里也没有别的办法把「关窗」变成一个可调用值，所以用一个模块级函数转调。

    `*args` 是必需的：`after` 的回调会被塞一个参数（定时器 id），签名写成
    零参数时运行期报 "takes 0 positional arguments but 1 was given"，
    而窗口仍然关不掉。
    """
    if APP is not None:
        APP.win.close()


def main():
    global APP
    root = os.path.join(os.path.getcwd(), "fixture_show")
    if not os.path.isdir(root):
        os.makedirs(root)
    archive = build_fixture(root)

    app = main_module.AiZipApp()
    APP = app
    app.open_path(archive)

    print("browse visible: " + str(app.browse_pane.visible))
    print("rows: " + str(len(app.rows)))
    print("title: " + app.title.text)
    print("crumb: " + str(app.current_dir))
    print("status: " + app.status_text.text)

    # 排一次版，然后读回真实矩形——这是「窗口真的建起来了」的唯一证据。
    app.win.layout()
    header_height = app.header.height
    list_height = app.list.height
    print("header height: " + str(header_height))
    print("list height: " + str(list_height))
    print("show_ok")

    # 800ms 后自己关窗：不留一个需要人点的窗口给自动化。
    app.win.after(800, close_window)
    app.win.show()
    print("closed_clean")


main()
