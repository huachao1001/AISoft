"""对话框：压缩、解压、进度、单行输入（含密码）。

── 为什么全都塞进主窗口的 overlay，而不是各开一个窗口 ──
ui 是单窗口模型：一个进程一个 Window、一个消息循环。开第二个窗口要回答一整套
新问题——独立的生命周期、独立的 DPI 处理、父窗口怎么禁用、两个窗口谁先画。
而这里四个对话框的形状都很简单（一块遮罩 + 一张卡片 + 几个控件）。

所以它们共用主窗口内容区里那个 `dialogHost`：一次只挂一份，收起时
`visible = False`——隐藏的视图既不画也不参与命中测试，模态因此天然成立。

── 为什么遮罩只盖内容区、而且要半透明 ──
`dialogHost` 在内容区里，标题栏与状态栏不受影响（用户仍看得见窗口标题、
也点得到最小化/关闭）。遮罩用 `#66000000`（40% 黑）而不是不透明色：既压暗
底下的内容表明「现在不能操作它」，又能看见底下是什么，不至于整块变成空白。
弹窗根布局**不要再铺底色**——根上那层 `#F5F6F8` 会连同遮罩一起刷成不透明，
效果就是「整个内容区被换掉」，而用户要的是「内容还在、只是被压暗」。

── 为什么是「类 + 回调」而不是「函数返回结果」 ──
本语言没有闭包，也不能阻塞等待用户输入（`show()` 之后控制流进了消息循环）。
所以对话框的形态只能是：打开时传入「完成时调谁」，用户点确定就回调它。
调用方在回调里接着做事，那一步就是原来「函数返回之后」的位置。
"""

import os.path

import ui

import src.core.util as util
from src.core.kernelapi import Kernel


# 压缩格式：显示名 → 内核认的名字。
#
# 内核按扩展名/名字选 handler，这里给的是它认识的写法。顺序与界面上的
# 单选顺序一致（ZIP 在最前，因为它是「发给别人」时最稳的选择）。
FORMATS = (
    ("ZIP", "zip"),
    ("7Z", "7z"),
    ("TAR", "tar"),
    ("GZ", "gz"),
    ("TAR.GZ", "tar.gz"),
)

LEVELS = ("仅存储", "最快", "较快", "标准", "较高", "最大")

# 菜单索引 → 内核级别值。7-Zip 是 0..9，界面上给六档就够——中间那些
# 一档的差别用户看不出来，摆十个选项只是让人多按一次方向键。
LEVEL_VALUES = (0, 1, 3, 5, 7, 9)


def split_extension(name):
    """把 `a.tar.gz` 拆成 ("a", ".tar.gz")：多段已知扩展名要整体认。

    ── 为什么不能只取最后一个点之后 ──
    `x.tar.gz` 只取 `.gz` 会得到 `x.tar`，而用户选的是「压缩成 tar.gz」，
    默认文件名少了那一段就变成了另一个格式的名字。
    """
    lowered = name.lower()
    for suffix in (".tar.gz", ".tar.bz2", ".tar.xz"):
        if lowered.endswith(suffix):
            return (name[:len(name) - len(suffix)], suffix)
    dot = name.find(".")
    # `find` 只能从 0 开始找：`a.txt` 得到 1 是对的，但 `.hidden` 会得到 0
    # （那不是一个扩展名）。所以首字符是点时往后挪一格重找。
    if dot == 0:
        rest = name[1:]
        shifted = rest.find(".")
        if shifted < 0:
            return (name, "")
        dot = shifted + 1
    if dot < 0:
        return (name, "")
    return (name[:dot], name[dot:])


class CompressDialog:
    """压缩参数对话框。

    ── 默认值怎么来 ──
    输出路径 = 「第一个源的名字 + 当前选的格式扩展名」，放在源所在目录。
    改格式时**跟着改扩展名**——用户选了 TAR.GZ 却还叫 `a.7z`，打开之后就
    会按 7z 去解析，而文件内容是 tar.gz。
    """

    def __init__(self, app):
        self.app = app
        self.root = ui.load("layouts/dlg_compress")
        self.path = self.root.find("path")
        self.level = self.root.find("level")
        self.volume = self.root.find("volume")
        self.password = self.root.find("password")
        self.format_group = self.root.find("formatGroup")
        self.sources = []
        self.on_done = None
        self.base_dir = ""

        self.level.items = list(LEVELS)
        self.level.selected = 3

        self.format_group.checked_index = 1
        self.format_group.on_change = self.on_format_changed

        self.root.find("btnBrowse").on_click = self.on_browse
        self.root.find("btnOk").on_click = self.on_ok
        self.root.find("btnCancel").on_click = self.on_cancel

    # ── 打开 ──

    def open(self, sources, base_dir, on_done):
        self.sources = list(sources)
        self.base_dir = base_dir
        self.on_done = on_done

        first = util.archive_name(sources[0].replace("\\", "/"))
        stem, _ = split_extension(first)
        self.path.text = os.path.join(base_dir, stem + "." + self.extension())
        self.volume.text = ""
        self.password.text = ""
        self.app.show_dialog(self.root, False)

    def format_value(self):
        index = self.format_group.checked_index
        if index < 0 or index >= len(FORMATS):
            index = 1
        return FORMATS[index][1]

    def extension(self):
        """当前格式对应的文件扩展名（不含点）。"""
        name = self.format_value()
        # `tar.gz` 这类双段扩展要整体当扩展名。
        return name

    def on_format_changed(self, index):
        """换格式时把输出路径的扩展名换掉，保留目录与主名。"""
        current = self.path.text
        if current == "":
            return
        slash = current.replace("\\", "/").split("/")
        directory_parts = []
        for i in range(len(slash) - 1):
            directory_parts.append(slash[i])
        filename = slash[len(slash) - 1]
        stem, _ = split_extension(filename)
        new_name = stem + "." + self.extension()
        rebuilt = new_name
        for i in range(len(directory_parts) - 1, -1, -1):
            rebuilt = os.path.join(directory_parts[i], rebuilt)
        self.path.text = rebuilt

    # ── 按钮 ──

    def on_browse(self, event):
        # ui 没有原生文件对话框。这里退回到「在输出路径末尾补扩展名」这种
        # 不做任何事的实现，而不是假装弹了一个框——假装的症状是用户点了
        # 「浏览」什么都没发生，却以为是自己点错了地方。
        self.app.set_status("当前版本请直接编辑输出路径")

    def on_ok(self, event):
        target = self.path.text
        if target == "":
            self.app.set_status("输出路径不能为空")
            return
        volume_gb = parse_gb(self.volume.text)
        level_index = self.level.selected
        if level_index < 0 or level_index >= len(LEVEL_VALUES):
            level_index = 3
        result = {}
        result["target"] = target
        result["sources"] = self.sources
        result["format"] = self.format_value()
        result["level"] = LEVEL_VALUES[level_index]
        result["volume"] = volume_gb * 1024 * 1024 * 1024
        result["password"] = self.password.text
        self.on_cancel(None)
        callback = self.on_done
        self.on_done = None
        if callback is not None:
            callback(result)

    def on_cancel(self, event):
        self.app.hide_dialog()


def parse_gb(text):
    """`"2"` → 2，`""` → 0，`"1.5"` → 1（分卷按整 GB 取）。

    ── 为什么手写解析 ──
    本语言的 `int()` 遇到 `"1.5"` 会失败，而用户很自然会写小数。这里只取
    整数部分：分卷大小是「大致切多大」，1.5GB 与 1GB 的差别只在最后一片
    多一点，不值得为它引入浮点误差。
    """
    cleaned = ""
    for ch in text.strip():
        if ch >= "0" and ch <= "9":
            cleaned = cleaned + ch
        elif ch == ".":
            break
        else:
            return 0
    if cleaned == "":
        return 0
    return int(cleaned)


class ExtractDialog:
    """解压目标路径对话框。"""

    def __init__(self, app):
        self.app = app
        self.root = ui.load("layouts/dlg_extract")
        self.target = self.root.find("target")
        self.on_done = None

        self.root.find("btnBrowse").on_click = self.on_browse
        self.root.find("btnOk").on_click = self.on_ok
        self.root.find("btnCancel").on_click = self.on_cancel

    def open(self, default_dir, on_done):
        self.target.text = default_dir
        self.on_done = on_done
        self.app.show_dialog(self.root, False)

    def on_browse(self, event):
        self.app.set_status("当前版本请直接编辑目标路径")

    def on_ok(self, event):
        target = self.target.text
        if target == "":
            self.app.set_status("目标路径不能为空")
            return
        callback = self.on_done
        self.on_done = None
        self.app.hide_dialog()
        if callback is not None:
            callback(target)

    def on_cancel(self, event):
        self.on_done = None
        self.app.hide_dialog()


class InputDialog:
    """单行输入 / 密码框。

    ── 为什么密码也走这一个 ──
    两者的形状完全一样（一句说明 + 一个输入框 + 两个按钮），差别只有输入框
    要不要显示圆点。开两个类就等于把同一段布局装配写两遍。
    """

    def __init__(self, app):
        self.app = app
        self.root = ui.load("layouts/dlg_input")
        self.label = self.root.find("label")
        self.edit = self.root.find("edit")
        self.on_done = None

        self.root.find("btnOk").on_click = self.on_ok
        self.root.find("btnCancel").on_click = self.on_cancel

    def open(self, title, initial, is_password, on_done):
        self.label.text = title
        self.edit.text = initial
        self.edit.password = is_password
        self.on_done = on_done
        self.app.show_dialog(self.root, False)

    def on_ok(self, event):
        text = self.edit.text
        callback = self.on_done
        self.on_done = None
        self.app.hide_dialog()
        if callback is not None:
            callback(text)

    def on_cancel(self, event):
        self.on_done = None
        self.app.hide_dialog()


class MessageDialog:
    """纯告知：一句话 + 一个确定按钮。

    ── 为什么不用系统 `MessageBox` ──
    系统消息框的字体、按钮、配色都跟本程序其余界面不一样，而且它由系统模态
    驱动（会卡住本进程的消息循环）。弹窗已经是独立窗口了，多这一个类型只是
    一份布局，换来外观一致。

    ── 为什么没有回调 ──
    它只告知，没有「用户选了什么」要带回来。调用方弹完就结束。
    """

    def __init__(self, app):
        self.app = app
        self.root = ui.load("layouts/dlg_message")
        self.message = self.root.find("message")
        self.root.find("btnOk").on_click = self.on_ok

    def open(self, text):
        self.message.text = text
        self.app.show_dialog(self.root, False)

    def on_ok(self, event):
        self.app.hide_dialog()


class ProgressDialog:
    """进度框：一条进度条 + 两行文字 + 取消。

    ── 为什么它不自己推进度 ──
    内核的 step 是同步阻塞的（压/解在自己的后台线程里跑，step 只问一句
    「完了吗」）。真正的泵在调用方那里，这里只负责把数字变成像素。
    """

    def __init__(self, app):
        self.app = app
        self.root = ui.load("layouts/dlg_progress")
        self.bar = self.root.find("bar")
        self.file = self.root.find("file")
        self.detail = self.root.find("detail")
        self.on_cancel = None

        self.root.find("btnCancel").on_click = self.on_cancel_clicked

    def open(self, action, on_cancel):
        """action 是「正在做什么」的动词（"正在压缩" / "正在解压"）。"""
        self.action = action
        self.on_cancel = on_cancel
        self.file.text = ""
        self.detail.text = ""
        self.bar.value = 0
        self.app.show_dialog(self.root, True)

    def update(self, done, total, name):
        """刷新一帧。

        ── 为什么 value 是 0..1 的小数 ──
        `ProgressBar.value` 的语义就是「完成比例」（内部按 `value * 宽度`
        算像素，越界会夹住）。给 0..100 的整数会被当成「已经 100 倍」而
        立刻满格——读回来永远是 1.0。

        ── 为什么 total 为 0 时不显示百分比 ──
        内核在拿到第一个字节之前不知道总大小，那时 total 是 0。写成
        `0 / 0 = 0%` 会让用户以为卡住了——而它其实正在扫目录。
        """
        if total > 0:
            ratio = done / total
            if ratio < 0:
                ratio = 0.0
            if ratio > 1:
                ratio = 1.0
            self.bar.value = ratio
            percent = done * 100 // total
            if percent > 100:
                percent = 100
            self.detail.text = self.action + " " + str(percent) + "%  " + \
                util.format_size(done) + " / " + util.format_size(total)
        else:
            self.bar.value = 0
            self.detail.text = self.action + " " + util.format_size(done)
        if name is not None and name != "":
            self.file.text = name
        # ── 让界面真的动起来 ──
        #
        # 解压/压缩是同步跑的：这个回调每轮只改了几行文本，但消息循环根本
        # 轮不到派发 `WM_PAINT`，所以进度条一格都不会动、取消按钮也点不动
        # ——用户看到的是「窗口卡住」。`process_messages` 把这一轮的消息
        # 消化掉并补画一帧，阻塞任务才有可见的进展。
        self.app.win.process_messages()

    def on_cancel_clicked(self, event):
        callback = self.on_cancel
        if callback is not None:
            callback()

    def close(self):
        self.on_cancel = None
        self.app.hide_dialog()
