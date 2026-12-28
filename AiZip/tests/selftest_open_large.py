"""打开包内文件：小文件不弹进度框、大文件弹。

── 为什么这条值得单独验 ──
「超过 1MB 才弹进度框」的判据是 `item["size"] > LARGE_FILE_BYTES`。写错
方向（漏了条件、或拿目录的 0 去比）时，症状是「大文件打开像卡死」或
「小文件闪一下进度框」——两种都不报错，只是难用。

不真的解压大文件：造一个刚好越过阈值的文件不占多少时间（1MB 全 `x`，
压缩后极小），而且解压路径要走真实代码——那正是会出错的地方。
"""

import os.path

import src.main as main_module
from src.core.kernelapi import Kernel
from src.ui.shared import LARGE_FILE_BYTES


def write_bytes(path, count):
    """写 count 字节的 `x`。

    ── 为什么循环追加而不是 `"x" * count` ──
    这份测试只关心**大小**，不关心内容；用循环是本语言里确定可行的写法，
    不必为一条判据去赌字符串重复运算要不要支持。全是同一个字符的文件压缩
    后极小，造夹具几乎不花时间。
    """
    handle = open(path, "w")
    # 一次写一行（1024 个 x + 换行），写够 count 字节就停。
    chunk = ""
    i = 0
    while i < 1024:
        chunk = chunk + "x"
        i = i + 1
    written = 0
    while written < count:
        handle.write(chunk + "\n")
        written = written + 1025
    handle.close()


def build_fixture(root):
    src = os.path.join(root, "src")
    if not os.path.isdir(src):
        os.makedirs(src)
    write_bytes(os.path.join(src, "small.txt"), 1024)
    # 刚好越过 1MB。
    write_bytes(os.path.join(src, "big.txt"), LARGE_FILE_BYTES + 1024)

    kernel = Kernel("")
    archive = os.path.join(root, "sizes.7z")
    if os.path.exists(archive):
        os.remove(archive)
    session = kernel.compress_begin([src], archive, "")
    session.set_level(1)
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


class ProgressSpy:
    """记录「进度框被打开了几次」的桩。

    只实现 `open` / `close` / `update` 三个方法——`open_archive_file` 只
    调这三个。少实现一个就会在运行时炸，而那正好说明产品多用了别的方法。
    """

    def __init__(self):
        self.opened = 0

    def open(self, action, on_cancel):
        self.opened = self.opened + 1

    def close(self):
        pass

    def update(self, done, total, name):
        pass


class PumpSpy:
    """记录 `win.process_messages` 被调了几次。

    ── 为什么这条要验 ──
    解压是同步跑的，`process_messages` 是进度条唯一能动的通道。漏掉它时
    进度框会显示成一张卡死的图片——功能「存在」但完全没用，而且不报错。
    """

    def __init__(self):
        self.calls = 0

    def process_messages(self):
        self.calls = self.calls + 1


def index_of(rows, name):
    i = 0
    while i < len(rows):
        if rows[i]["display"] == name:
            return i
        i = i + 1
    return -1


def main():
    root = os.path.join(os.path.getcwd(), "sizes_data")
    if not os.path.isdir(root):
        os.makedirs(root)
    archive = build_fixture(root)

    app = main_module.AiZipApp()
    app.open_path(archive)
    app.navigate("")

    # 不真的启动外部程序：自动化里弹一个记事本或「打开方式」对话框既不
    # 该发生、也没法断言。解压与拼路径仍走产品代码。
    app.open_with_enabled = False
    spy = ProgressSpy()
    app.progress_dialog = spy

    # `ensure_dialogs` 只在没有对话框时创建真的四个框；这里已经有 `spy`，
    # 所以换成一个空函数，免得真的去加载 XML。
    def no_dialogs():
        return None

    app.ensure_dialogs = no_dialogs

    names = []
    for row in app.rows:
        names.append(row["display"])
    print("     rows:", names)

    print("── 小文件（< 1MB）──")
    spy.opened = 0
    app.open_archive_file(app.rows[index_of(app.rows, "small.txt")])
    check("small no progress", spy.opened, 0)
    check("small status", app.status_text.text, "已解压 small.txt")

    print("── 大文件（> 1MB）──")
    spy.opened = 0
    app.open_archive_file(app.rows[index_of(app.rows, "big.txt")])
    check("big shows progress", spy.opened, 1)
    check("big status", app.status_text.text, "已解压 big.txt")

    print("── 进度框每帧都要让界面喘口气 ──")
    # ── 为什么要直接测真的 ProgressDialog ──
    # 解压是同步跑的，`process_messages` 是进度条唯一能动的通道。漏掉它时
    # 进度框是一张卡死的图片：功能「存在」但不报错、完全没用。这条断言
    # 必须落在**产品那个 `update`** 上——换成桩自己调一下就只是验桩。
    import src.ui.dialogs as dialogs
    real_progress = dialogs.ProgressDialog(app)
    real_progress.action = "正在打开"
    pump = PumpSpy()
    original_win = app.win
    app.win = pump
    real_progress.update(100, 200, "big.txt")
    app.win = original_win
    check("progress pumped messages", pump.calls, 1)
    check("progress bar moved", real_progress.bar.value, 0.5)

    app.shutdown()
    print("done")


main()
