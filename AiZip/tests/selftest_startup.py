"""启动分流：哪些动作结束后该看见主界面，哪些不该。

── 为什么这条要单独验 ──
「右键解压到当前目录，结果弹出个文件浏览器」是一个体验缺陷，但它不会让
任何功能测试红：解压是对的、窗口也是对的，错的只是「多开了一个窗口」。
判据只能是 `win.is_visible` —— 那个窗口此刻到底显示没有。

两条相邻的判据必须同时成立，否则一个「什么都不显示」的实现也能通过：

  * 打开一个包 → 主界面**要**出现（用户要浏览）；
  * 一键动作 / 提示 → 主界面**不能**出现。
"""

import os.path

import src.main as main_module
from src.core.kernelapi import Kernel
from src.system.startup import perform_pending
from src.ui.shared import dialog_open


def check(label, got, want):
    if got == want:
        print("  ok  " + label + " = " + str(got))
    else:
        print("  FAIL " + label + " got " + str(got) + " want " + str(want))


def build_zip(kernel, source, target):
    session = kernel.compress_begin([source], target, "")
    if session is None:
        return False
    session.set_format("zip")
    try:
        status, _error = session.run(None)
    finally:
        session.end()
    return status == "ok"


def run_case(action, paths, explicit):
    """模拟一次启动。返回 (要不要主界面, 期间主窗口可见过吗, 有弹窗吗)。"""
    app = main_module.AiZipApp()
    app.pending_action = action
    app.pending_paths = paths
    app.pending_explicit = explicit

    # 与 main() 同一条路：先建隐藏窗口，再跑动作。
    app.win.create_hidden()
    wants_main = perform_pending(app)
    visible = app.win.is_visible
    dialog = dialog_open(app)

    # 收尾，别把窗口留在那儿
    if dialog:
        app.hide_dialog()
    app.win.close()
    app.shutdown()
    return (wants_main, visible, dialog)


def main():
    root = os.path.join(os.path.getcwd(), "fixture_startup")
    if not os.path.isdir(root):
        os.makedirs(root)
    src = os.path.join(root, "src")
    if not os.path.isdir(src):
        os.makedirs(src)
    handle = open(os.path.join(src, "a.txt"), "w", "utf-8")
    handle.write("payload\n" * 50)
    handle.close()
    plain = os.path.join(root, "note.txt")
    handle = open(plain, "w", "utf-8")
    handle.write("not an archive\n")
    handle.close()

    kernel = Kernel("")
    if not kernel.loaded:
        print("  FAIL 内核加载失败：" + kernel.last_error())
        return
    archive = os.path.join(root, "startup.zip")
    if os.path.exists(archive):
        os.remove(archive)
    if not build_zip(kernel, src, archive):
        print("  FAIL 造不出夹具压缩包")
        return
    kernel.close()

    import src.core.launch as launch

    print("── 打开一个包：要主界面 ──")
    wants, visible, dialog = run_case("", [archive], False)
    check("open archive wants main", wants, True)
    check("open archive dialog none", dialog, False)
    # 此刻还没 reveal——reveal 是 main() 拿到 True 之后才做的。要断言的正是
    # 「perform_pending 自己不会把窗口亮出来」。
    check("open archive not revealed yet", visible, False)

    print("── 无参数：正常开首页，要主界面 ──")
    # 这条踩过：把「没有动作」一律当成「做完就关」，于是双击图标启动的
    # 程序毫无反应地退出。判据必须与「提示框」那条并存——两者都是
    # `perform_pending` 返回 False 的邻居。
    wants, visible, dialog = run_case("", [], False)
    check("no args wants main", wants, True)
    check("no args no dialog", dialog, False)

    print("── 不是压缩文件：只提示，不要主界面 ──")
    wants, visible, dialog = run_case("", [plain], False)
    check("not-archive wants main", wants, False)
    check("not-archive shows dialog", dialog, True)
    check("not-archive main hidden", visible, False)

    print("── 一键动作：完成即可，不要主界面 ──")
    wants, visible, dialog = run_case(launch.ACTION_EXTRACT_HERE, [archive], True)
    check("extract-here wants main", wants, False)
    check("extract-here main hidden", visible, False)

    wants, visible, dialog = run_case(launch.ACTION_EXTRACT_TO_FOLDER, [archive], True)
    check("extract-to-folder wants main", wants, False)
    check("extract-to-folder main hidden", visible, False)

    wants, visible, dialog = run_case(launch.ACTION_QUICK_ZIP, [src], True)
    check("quick-zip wants main", wants, False)
    check("quick-zip main hidden", visible, False)

    print("── 要参数框的动作：只弹框，不露主界面 ──")
    # 用户点「添加到压缩文件...」要的是「让我选参数」，不是「打开爱压」。
    # 早先这里断言 True（主界面跟着出现），结果是屏幕上多出一个与本次操作
    # 无关的浏览器窗口，用户还得先关掉它。
    #
    # 仍要弹框：`dialog` 为真，主流程末尾会走 `show_hidden()` 给它跑消息循环。
    wants, visible, dialog = run_case(launch.ACTION_COMPRESS, [src], True)
    check("compress wants main", wants, False)
    check("compress main hidden", visible, False)
    check("compress shows dialog", dialog, True)

    print("── 要目录框的动作：同样只弹框 ──")
    wants, visible, dialog = run_case(launch.ACTION_EXTRACT, [archive], True)
    check("extract wants main", wants, False)
    check("extract main hidden", visible, False)
    check("extract shows dialog", dialog, True)

    print("done")


main()
