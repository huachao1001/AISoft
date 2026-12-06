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


def card_of(root):
    """对话框卡片：三份表单框都有 id="card"；进度框的卡片就是进度条本身。"""
    card = root.find("card")
    if card is None:
        card = root.find("bar")
    return card


def check_dialog_geometry(app, root, name, card_w, card_h, control_ids):
    """卡片必须居中、遮罩只铺满宿主、控件落在卡片内、底部按钮贴底。

    ── 为什么要逐条验，而不是只看「有没有显示」 ──
    根写成竖直 LinearLayout 时遮罩会吃掉剩余高度，卡片被挤到窗口下半部、
    甚至越过下边界。那时每个控件都「存在、可见、宽高正常」，只有坐标是错的
    ——脚本读 `visible` 与尺寸全都通过，所以判据只能是几何。

    ── 为什么遮罩对齐的是宿主、不是整窗 ──
    `dialogHost` 在内容区里，遮罩就该正好是那块的矩形。标题栏与工具栏不归它
    管——早先那张盖住整窗的遮罩把用户唯一还能操作的几块也压暗了。所以判据
    写成「等于宿主 bounds」，写死 `[0, 0, w, h]` 会把这条新语义当成回归。
    """
    host = app.dialog_host
    win = host.bounds
    win_w = win[2] - win[0]
    win_h = win[3] - win[1]
    card = card_of(root)
    box = card.bounds
    print("  card " + str(box))
    check(name + " mask covers content", root.find("mask").bounds, win)
    check(name + " card width", box[2] - box[0], card_w)
    check(name + " card height", box[3] - box[1], card_h)
    check(name + " card centered x", box[0], win[0] + (win_w - card_w) // 2)
    check(name + " card centered y", box[1], win[1] + (win_h - card_h) // 2)

    for one in control_ids:
        v = root.find(one)
        if v is None:
            print("  FAIL " + name + " missing " + one)
            continue
        b = v.bounds
        inside = (b[0] >= box[0] and b[1] >= box[1] and
                  b[2] <= box[2] and b[3] <= box[3])
        check(name + " " + one + " inside card", inside, True)
        if b[2] - b[0] <= 0 or b[3] - b[1] <= 0:
            print("  FAIL " + name + " zero-size " + one + " " + str(b))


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

    # ── 这一段验的是 overlay 那条路 ──
    # 默认已经改成独立窗口，而这里要断言的恰恰是「遮罩只盖内容区、卡片在
    # 内容区居中」——那些只有 overlay 才成立。独立窗口那条路由
    # check_modal_window_mode 单独验。
    main_module.DIALOG_AS_WINDOW["on"] = False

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
    check_dialog_geometry(app, dialog.root, "compress", 690, 270,
                          ["path", "btnBrowse", "formatGroup", "level",
                           "volume", "password", "btnOk", "btnCancel"])

    # 切成 ZIP，扩展名必须跟着换。
    #
    # ── 必须「真的点一下」，不能直接调 on_format_changed ──
    # 早先这里写的是 `dialog.on_format_changed(0)`——它绕过 RadioGroup，
    # 直接调了那个函数，于是「用户点击单选钮时组的 on_change 根本不触发」
    # 这个缺陷一直测不到。用户报的正是这个：换了格式，输出路径还是 .7z。
    #
    # 判据因此落在**点击之后**的 path 上，而不是「我调了那个函数之后」。
    # overlay 模式下必须先把主窗口建出来：单选钮的 bounds 只有在 layout
    # 之后才有值。
    app.win.create_hidden()
    app.win.layout()
    zip_btn = dialog.root.find("fmtZip")
    box = zip_btn.bounds
    app.win.mouse_down(box[0] + 4, box[1] + 4)
    app.win.mouse_up(box[0] + 4, box[1] + 4)
    print("     checked after click:", dialog.format_group.checked_index)
    print("     path after zip:", dialog.path.text)
    check("click changes checked_index",
          dialog.format_group.checked_index, 0)
    check("ext follows format (real click)",
          dialog.path.text.endswith(".zip"), True)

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
    check_dialog_geometry(app, app.extract_dialog.root, "extract", 560, 164,
                          ["target", "btnBrowse", "btnOk", "btnCancel"])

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
    check_dialog_geometry(app, app.input_dialog.root, "input", 380, 168,
                          ["label", "edit", "btnOk", "btnCancel"])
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
    check_dialog_geometry(app, app.progress_dialog.root, "progress", 560, 176,
                          ["bar", "file", "detail", "btnCancel"])
    # ── 文字垂直居中、关闭按钮贴顶 ──
    # 文字块是「弹簧 + 两行 + 弹簧」，所以它的中心该与进度条中心重合；
    # 关闭按钮在右上角，不参与居中。用「中心差」做判据，而不是写死 y 值：
    # DPI 与行高变化时绝对值会动，而这条关系不变。
    bar = app.progress_dialog.bar.bounds
    file_box = app.progress_dialog.file.bounds
    detail_box = app.progress_dialog.detail.bounds
    cancel_box = app.root.find("dialogHost").find("btnCancel").bounds
    text_mid = (file_box[1] + detail_box[3]) // 2
    check("progress text vertically centered", text_mid,
          (bar[1] + bar[3]) // 2)
    check("progress cancel pinned to top", cancel_box[1], bar[1])
    # ── 文字区不能钻到关闭按钮下面 ──
    #
    # 这条抓的正是「长文件名 / 长提示被 × 压住」。卡片宽 560、关闭按钮宽 46
    # 贴右边，所以文字区的右边界必须止于按钮左边界之前。只查「控件在卡片内」
    # 是发现不了的：被压住的文字仍然在卡片里。
    check("progress text clear of close button", file_box[2] <= cancel_box[0], True)
    app.progress_dialog.close()
    check("progress closed", app.dialog_host.visible, False)

    check_compress_cancel(app, root, src)

    check_modal_window_mode(app)

    app.shutdown()
    print("done")


def check_compress_cancel(app, root, src):
    """压缩途中点取消：必须是「已取消压缩」，且不留下半截产物。

    ── 为什么这条不能只验状态栏文字 ──
    「压缩中点 × 显示压缩失败」这个缺陷的根因不在界面文案，而在返回值宽度：
    内核 `aizip_compress_step` 返回 `int`，取消是 `-2`；`os.dll.call` 若按
    64 位接收就成了 `4294967294`，`pump` 于是判成 `error`。内核改成静态链接
    之后 `4294967294` 不会再出现（`archive7z` 的 `step()` 直接给字符串），
    但「取消不是失败」这条语义仍然只有一处能做错。所以判据同时落在三处：

    * 状态（取消不是失败）——`status_text` 必须是「已取消压缩」；
    * 产物（取消要清干净）——目标文件必须不存在；
    * 没有错误框（不能让用户以为出故障）——`dialog_open` 为假。

    只验第一条时，一个「把非零状态也当取消」的补丁能通过，而内核那边
    仍然可能把半截文件留在磁盘上。

    ── 为什么要造一个够大的源 ──
    取消要发生在压缩**还在跑**的时候。几 KB 的文件在一轮 step 内就压完了，
    那时按取消只会落进「已完成后才取消」那条路，验不到「中途取消」。这里
    用伪随机内容（压不动）凑到十几 MB，配合最大级别让压缩明显要等一会儿。
    """
    print("── 压缩取消 ──")
    big_dir = os.path.join(root, "cancel_src")
    if not os.path.isdir(big_dir):
        os.makedirs(big_dir)
    big = os.path.join(big_dir, "big.bin")
    if not os.path.exists(big) or os.path.getsize(big) < 8 * 1024 * 1024:
        write_blob(big, 12)

    target = os.path.join(root, "cancel.7z")
    if os.path.exists(target):
        os.remove(target)

    main_module.DIALOG_AS_WINDOW["on"] = True
    original = main_module.DIALOG_WINDOW["win"]
    spec = {}
    spec["target"] = target
    spec["sources"] = [big]
    spec["format"] = "7z"
    spec["level"] = 9
    spec["volume"] = 0
    spec["password"] = ""
    CANCEL_PROBE["app"] = app
    CANCEL_PROBE["armed"] = True
    CANCEL_PROBE["clicked"] = False
    try:
        # 压缩在 `start_compress` 里同步跑完，所以「用户点 ×」只能由定时器
        # 在进度刷新时真的点一下——那正是用户的操作，也才走得到
        # onClick → on_cancel_clicked → session.cancel 那条链。
        app.win.after(120, arm_cancel_click)
        app.start_compress(spec)
        status_text = app.status_text.text
        print("     status:", status_text)
        check("cancel status text", status_text, "已取消压缩")
        check("cancel removed unfinished file", os.path.exists(target), False)
        # 取消提示框里不能出现「失败」两个字——那是用户报错的原句。
        opened = main_module.DIALOG_WINDOW["win"]
        if opened is not None:
            text = app.message_dialog.message.text
            print("     message:", text)
            check("cancel message has no failure word",
                  text.find("失败") < 0, True)
            app.message_dialog.on_ok(None)
        check("cancel dialog closed", main_module.dialog_open(app), False)
    finally:
        CANCEL_PROBE["armed"] = False
        CANCEL_PROBE["app"] = None
        main_module.DIALOG_WINDOW["win"] = original
        main_module.DIALOG_WINDOW["app"] = None
        main_module.DIALOG_WINDOW["on_close"] = None
        app.hide_dialog()


CANCEL_PROBE = {"app": None, "armed": False, "clicked": False}


def arm_cancel_click(event):
    """等进度框真的出现后，点一下右上角那个 ×。

    ── 为什么要轮询而不是睡一会儿再点 ──
    进度框是 `start_compress` 里才建的。提前点会点到主窗口上，什么也不会
    发生；固定睡一个时长又在快机器上可能太晚（那时压缩已经结束）。
    """
    app = CANCEL_PROBE["app"]
    if app is None or not CANCEL_PROBE["armed"]:
        return
    win = main_module.DIALOG_WINDOW["win"]
    if win is None or CANCEL_PROBE["clicked"]:
        app.win.after(60, arm_cancel_click)
        return
    CANCEL_PROBE["clicked"] = True
    box = app.progress_dialog.root.find("btnCancel").bounds
    cx = (box[0] + box[2]) // 2
    cy = (box[1] + box[3]) // 2
    win.mouse_down(cx, cy)
    win.mouse_up(cx, cy)


def write_blob(path, megabytes):
    """写一段压不动的二进制内容（伪随机字节）。

    ── 为什么不用重复文本 ──
    重复文本的压缩比接近无穷，十几 MB 会在一瞬间压完，取消根本来不及。
    伪随机字节的压缩比接近 1，压缩耗时随大小线性增长。

    ── 为什么按字节拼字符串而不是 `bytearray` ──
    AiPy 没有 `bytearray`（它不是内建，也没有库提供）。而 `open(...,"wb")`
    接受字符串、按 UTF-8 写出——这里只用 ASCII 范围（0x20..0x7E）的字符，
    每个字符恰好一个字节，写出来就是一段高熵内容。
    """
    handle = open(path, "wb")
    seed = 2463534242
    base = ""
    i = 0
    while i < 1024:
        seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF
        base = base + CHARS[(seed >> 8) % 94]
        i = i + 1
    # 逐次翻倍到 64 KB：直接对 64 KB 逐字节拼接是 O(n²)，十几 MB 会慢到
    # 让「造夹具」本身成为测试的主要耗时。
    chunk = base
    while len(chunk) < 65536:
        chunk = chunk + chunk
    # `megabytes` 是 MB，不是「写几个 chunk」：写 12 次 64KB 只有 768KB，
    # 最大级别下一瞬就压完，取消点上去时压缩早就结束了——测试会偶发通过，
    # 而那正是「验不到中途取消」的假绿。
    written = 0
    goal = megabytes * 1024 * 1024
    while written < goal:
        handle.write(chunk)
        written = written + len(chunk)
    handle.close()


def build_high_entropy_alphabet():
    """可打印 ASCII 的一个字符表，给 `write_blob` 当字节源。"""
    chars = ""
    code = 32
    while code < 127:
        chars = chars + chr(code)
        code = code + 1
    return chars


CHARS = build_high_entropy_alphabet()


def check_modal_window_mode(app):
    """独立窗口模式：弹窗是真的第二个窗口、模态、点确定/× 之后状态干净。

    ── 为什么要专门验这一节 ──

    这条路有好几处只在运行期才露出来的缺陷，而且症状几乎都是「程序看起来
    还在跑，但点什么都不响应」或者偶发崩溃：
    * 遮罩是给 overlay 用的，独立窗口里必须藏起来，否则整块刷黑；
    * 模态要真的禁用主窗口——独立窗口不会像 overlay 那样被遮罩挡住点击；
    * 点 × 必须清掉弹窗状态，否则 `dialog_open()` 永远为真；
    * 点「确定」是在窗口自己的点击回调里销毁窗口的，状态**不能当场释放**。

    前三条都不会让测试红，只会让人以为卡死；最后一条是随机的访问违例。
    """
    print("── 独立窗口模式 ──")
    main_module.DIALOG_AS_WINDOW["on"] = True
    original = main_module.DIALOG_WINDOW["win"]
    try:
        app.input_dialog.open("独立窗口", "", False, None)
        win = main_module.DIALOG_WINDOW["win"]
        check("dialog window created", win is not None, True)
        check("mask hidden in window mode",
              app.input_dialog.root.find("mask").visible, False)
        check("main window disabled while modal", app.win.enabled, False)
        check("dialog_open sees window mode", main_module.dialog_open(app), True)

        # 模拟用户点标题栏的 ×
        main_module.dialog_window_closing(None)
        check("window cleared after close", main_module.DIALOG_WINDOW["win"], None)
        check("main window enabled again", app.win.enabled, True)
        check("dialog_open false after close", main_module.dialog_open(app), False)

        # ── 点「确定」：在派发内部销毁窗口 ──
        # 崩溃取决于内存有没有被复用，单次通过说明不了什么，所以来回十轮。
        survived = True
        for i in range(10):
            got = {}
            app.input_dialog.open("确定", "v" + str(i), False, make_recorder(got))
            win = main_module.DIALOG_WINDOW["win"]
            if win is None:
                survived = False
                break
            box = app.input_dialog.root.find("btnOk").bounds
            cx = (box[0] + box[2]) // 2
            cy = (box[1] + box[3]) // 2
            win.mouse_down(cx, cy)
            win.mouse_up(cx, cy)
            app.win.process_messages()
            if got.get("value") != "v" + str(i):
                survived = False
                break
            if main_module.DIALOG_WINDOW["win"] is not None:
                survived = False
                break
        check("ten confirm cycles survived", survived, True)
        # 崩溃会让进程直接消失，所以「跑到这里」本身已经说明没崩。这条
        # 判据补的是「销毁弹窗没有连带破坏主窗口的状态」：它的模态开关
        # 必须回正、属性仍然读得出来。
        check("main enabled after cycles", app.win.enabled, True)
        check("main dpi readable after cycles", app.win.dpi() > 0, True)
    finally:
        # 复位：后面的用例（以及同一进程里的下一次运行）仍按默认的 overlay 走。
        main_module.DIALOG_AS_WINDOW["on"] = False
        main_module.DIALOG_WINDOW["win"] = original
        main_module.DIALOG_WINDOW["app"] = None
        main_module.DIALOG_WINDOW["on_close"] = None
        app.hide_dialog()
        # 遮罩在独立窗口那条路上被藏过，下一次 overlay 用例还要用它。
        mask = app.input_dialog.root.find("mask")
        if mask is not None:
            mask.visible = True


RECORD = {}


def make_recorder(got):
    """回调需要是脚本函数值，而这里又要把结果带回外层——用模块级字典中转。"""
    RECORD["got"] = got
    return record_value


def record_value(text):
    RECORD["got"]["value"] = text


main()
