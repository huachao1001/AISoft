"""跨模块共享的常量与状态。

── 为什么需要这个模块 ──
主窗口按职责拆成几个 mixin（`dialoghost` / `events` / `browse` /
`archiveops` / `compress` / `runtime`）。它们都要读「这一轮是不是一次性
动作」「当前挂着的弹窗是谁」这类**进程级**状态，也都要用同一批界面常量。

如果放在 `main.py` 里，就会形成环：`main` 导入 `browse`，`browse` 又要
回头导入 `main` 取常量。所以这些东西下沉到这一层，依赖方向变成单向：
下层不认识任何 mixin。

── 为什么状态是模块级字典而不是类字段 ──
VM 给类成员留了 64 个槽（`kMakeClass` 的硬编码数组）。这些状态是「全局
策略」而不是「这个实例的状态」，放模块级既避开上限，也符合语义。
"""

import ui


# 列宽必须与 assets/layouts/main.xml 的表头、row.xml 的行逐项相等。
# 两处各写一遍是 ui 的限制（list 没有列定义），改一处就要改两处。
#
# 名称列吃剩余宽度（weight=1），所以这里只列三个固定列。
COLUMN_WIDTHS = (110, 100, 160)

# 文件对话框的过滤器表：成对的「名称、模式」。
#
# 必须带 `所有文件` 那一档：用户可能有一个后缀不在列表里的包，那时没有
# 「所有文件」就永远选不到它。原版的支持范围就是这几档。
ARCHIVE_FILTERS = ("压缩包", "*.zip;*.7z;*.rar;*.tar;*.gz;*.bz2;*.xz",
                   "所有文件", "*.*")

# 「添加文件」用同一档列表——它要选的也是这些东西。
FILE_FILTERS = ("所有文件", "*.*")

# 标题栏的两种高度。
#
# ── 为什么要两个值 ──
# 浏览态把工具栏包进标题栏（那样整条 88px 都能拖窗口，见 main.xml 的说明）。
# 首页没有工具栏，沿用 88px 就会在标题下面多出一块纯白空白。两个状态各给
# 一个高度，改动只在这一处与 set_browsing。
#
# 数值必须与 main.xml 里的 36 / 88 一致：XML 是首帧（未执行任何脚本时的
# 样子），脚本在切换时覆盖它。两处对不上时症状是「启动瞬间闪一下」。
TITLE_BAR_HEIGHT_HOME = 36
# 浏览态：标题栏 36 + 工具栏 52 = 88。
#
# ── 为什么要把两段加起来 ──
# 这个常量是**整块顶部容器**的高度，里面纵向排着标题与工具栏。只写其中
# 一段的话，另一段会把内容区挤出去（或反过来留下一块空白），而症状是
# 「列表比预期矮一截」——很难想到是这里的加法。
TITLE_BAR_HEIGHT_BROWSING = 88

# 工具栏「图标 + 文字」排得下的最小窗口宽度（实测：7 个按钮 + 240 搜索框
# 需要 1091）。窄于它就转成「只图标」，否则搜索框会被推出客户区。
#
# ── 为什么阈值要比窗口最小宽度大 ──
# 最小宽度是 860，而正常态要 1091——那段区间里必然有一种排法放不下。若把
# 最小宽度提到 1091，用户在小屏上就再也缩不窄；所以选「窄了换排法」，
# 与原版 `AiUI::ButtonBar` 同一条规则（实测只图标 764 就够）。
TOOLBAR_NORMAL_MIN_WIDTH = 1091

# 打开包内文件时，超过这个大小才弹进度框。
#
# ── 为什么是 1MB ──
# 它是「解压要等」与「弹框会闪一下」之间那个分界。几 KB 的文件在图上
# 一闪而过，比不弹更让人怀疑程序出了什么事；而几百 MB 的文件要等十几秒，
# 那时没有反馈，用户会以为卡死。
LARGE_FILE_BYTES = 1024 * 1024

# 主窗口轮询收件箱的间隔（毫秒）。
#
# 用户在资源管理器里点右键、选菜单之后，最期待的是「马上就动」。定 200ms
# 是因为它既是人能感知的「立刻」，又不会让空闲进程每秒醒来 20 次去读一个
# 绝大多数时候为空的目录。
FORWARD_POLL_MS = 200

# 独立窗口弹窗的窗口对象（None = 当前没有）。
DIALOG_WINDOW = {"win": None, "app": None, "on_close": None}

# 弹窗用独立小窗（True）还是内容区 overlay（False）。
#
# 默认独立窗口：用户要的是「弹窗就是另一个窗口」——它能拖到别的屏幕、能
# 单独最小化、不会再盖住本页。overlay 那条路保留着，因为它在「窗口很多、
# 不想再多一个任务栏项」时有价值，而且它不受 owner/消息循环这些平台差异
# 影响。
DIALOG_AS_WINDOW = {"on": True}

# 启动方式：这一轮是「右键菜单的一键动作」还是「打开一个包来浏览」。
#
# ── 为什么要分开 ──
# 右键「解压到当前目录」「压缩到 xxx.zip」这些动作，用户要看的只是一个进度框。
# 做完他期望窗口消失，而不是顺带看见主界面弹出来。早先所有动作都走
# `win.show()`，于是「右键解压」会先闪一下主窗口、再打开刚解出来的包——
# 用户点的是「解压」，却得到了一个文件浏览器。
#
# `auto_close` 为真时：动作结束后主窗口直接关掉，整个进程退出；期间弹窗
# 照常显示（它是独立窗口，不依赖主窗口可见）。
RUN_STATE = {"auto_close": False, "oneshot": False, "app": None}


def dialog_open(app):
    """有弹窗挂着时为真：主界面上的动作要忽略。

    ── 为什么需要这条守卫 ──
    弹窗宿主挪进内容区之后，标题栏与工具栏**不再被遮罩盖住**。而在进度框
    期间，`ProgressDialog.update` 会调 `win.process_messages()` 泵消息——
    用户在工具栏上点一下，那个 `on_click` 会当场派发进来。于是一次压缩
    还没跑完，又起了一次压缩（或者刷新会关掉正在读的包）。

    遮罩保证「点不到内容区」，这条保证「点得到的那几块也不做事」。两者
    合起来才是完整的模态。

    ── 两种显示方式都要算 ──
    独立窗口模式下 `dialog_host.visible` 永远是假，只查它等于这道守卫在那种
    模式下整条失效。所以两处都问。
    """
    if app.dialog_host.visible:
        return True
    return DIALOG_WINDOW["win"] is not None


def dialog_window_closing(event):
    """独立窗口弹窗被点了 ×：当作用户取消，然后收起弹窗。

    ── 为什么必须接这条 ──
    `Window::dispatchClose` 有回调时只调回调、**不关窗口**，所以这里得自己
    收尾。而漏掉这一步的症状很隐蔽：窗口关掉了，`DIALOG_WINDOW` 里还留着
    它，`dialog_open()` 于是一直为真——整个主界面点不动，只能重启程序。

    ── 为什么先收起再回调 ──
    回调（比如进度框那份）会接着读自己的状态。留在「弹窗还挂着」这一刻
    去跑它，等于让取消逻辑和收尾逻辑交错。先收干净，回调看到的就是一个
    确定的界面状态。
    """
    app = DIALOG_WINDOW["app"]
    callback = DIALOG_WINDOW["on_close"]
    if app is not None:
        app.hide_dialog()
    if callback is not None:
        callback()


def close_oneshot_when_idle(event):
    """一次性动作：最后一个弹窗关掉之后，把隐藏的主窗也关掉，让循环退出。

    ── 为什么必须有一条这样的路径 ──
    一键动作（`-compress` / `-extract` / 一键压缩解压）不显示主界面，但消息
    循环必须挂在某个窗口上，于是主窗口是**建了但隐藏**的（`show_hidden`）。
    循环的锚点是主窗口，它不销毁就永远不退出。

    早先只靠「弹窗关掉之后没有别的窗口可等」这句话——那句话不成立：弹窗是
    另一个窗口，它销毁时只是自己关掉（不是锚点），隐藏的主窗还活着。症状
    是用户关掉提示框之后窗口全没了、进程却留在后台；在任务管理器里才看得见。

    ── 为什么延后到下一轮再判断，而不是在 `hide_dialog` 里当场关 ──
    对话框的「确定」往往**同步**接着一个后续弹窗（参数框确定 → 进度框）。
    当场关主窗会把后续弹窗的消息循环宿主一起关掉，进度框从此不刷新、也
    点不了取消。所以这里只排一个短定时器，等这一轮同步代码跑完再看：
    那时若又挂上了新弹窗，就什么都不做；真的空了，才关主窗退出。

    ── 为什么还要求主窗不可见 ──
    同一条 `hide_dialog` 也被主界面路径用（浏览包时压缩）。那种情况主窗是
    显示着的，用户还要继续用它——关掉它等于「点了个确定，程序就退了」。
    """
    app = RUN_STATE["app"]
    if app is None or not RUN_STATE["oneshot"]:
        return
    if app.win.is_visible:
        return
    if dialog_open(app):
        return
    RUN_STATE["app"] = None
    app.win.close()


def show_dialog_window(app, dialog_root, progress):
    """把弹窗做成独立小窗：建窗、显示，但不进自己的消息循环。

    ── 为什么不能给它跑 `show()` ──
    一个线程只有一条消息队列。弹窗自己跑循环，主窗口就冻住了——压缩时
    用户看不到进度、也点不到取消。所以它用 `present()`（建窗 + 显示），
    消息交给主窗口那条循环派发。

    ── 尺寸从哪来 ──
    弹窗布局的根是 `match/match` 的遮罩 + 一张固定尺寸的卡片。独立窗口时
    遮罩没有意义（窗本来就是那一块），所以窗口尺寸取**卡片的固定尺寸**：
    它写在四份布局里，脚本不重复一遍数字。

    ── 遮罩要藏起来 ──
    窗口就开成卡片那么大，遮罩铺满整块会连同卡片边缘一起刷黑。它存在的
    理由只是「压暗底下的主界面」，而这里底下没有主界面。
    """
    box = dialog_root.find("card")
    if box is None:
        box = dialog_root.find("bar")
    width = 560
    height = 176
    if box is not None:
        width = box.width
        height = box.height
        # 设计值是 int；-1/-2（wrap/match）不能当窗口尺寸用，退回默认。
        if width is None or width < 0:
            width = 560
        if height is None or height < 0:
            height = 176
    mask = dialog_root.find("mask")
    if mask is not None:
        mask.visible = False
    win = ui.window("AiZip")
    win.width = width
    win.height = height
    win.min_width = width
    win.min_height = height
    win.resizable = False
    win.maximizable = False
    # ── 屏幕居中 ──
    #
    # 早先这里什么都不设，位置由系统按 `CW_USEDEFAULT` 决定——那是「第几个
    # 窗口就右移下移一点」的层叠规则。主窗口先建、弹窗随后建出来，大窗口
    # 看不出那段偏移，560×176 的参数框一眼就偏。用户报的是「弹窗没居中」。
    win.center_on_screen = True
    # ── 进度框关掉系统标题栏 ──
    #
    # 它是一个「做完就自己消失」的短命窗口，系统标题栏（带 − □ ×）既占
    # 一条高度，又和右上角那个 role="close" 重复。关掉之后布局根节点的
    # `dragable` 让整块都能拖。
    #
    # 只对进度框这么做：四个参数框仍然要系统标题栏（用户可能想最小化、
    # 想右键系统菜单），它们的设计尺寸也是按「带标题栏」量的。
    if progress:
        win.system_frame = False
    win.set_content(dialog_root)
    app_icon = ui.icon("aizip.ico")
    if app_icon is not None:
        win.icon = app_icon
    # 挂到主窗口下面：点主窗口时弹窗不会沉到后面（否则用户会以为程序卡住）。
    win.owner = app.win
    # 点 × 等于取消。不接这条的话窗口是关掉了，但 `DIALOG_WINDOW` 还留着
    # 它，`dialog_open()` 一直为真——主界面从此点不动。
    DIALOG_WINDOW["win"] = win
    DIALOG_WINDOW["app"] = app
    DIALOG_WINDOW["on_close"] = None
    win.close = dialog_window_closing
    app.active_dialog = dialog_root
    if not win.present():
        # 建窗失败就退回 overlay：宁可显示得不对，也不能让用户点了没反应。
        DIALOG_WINDOW["win"] = None
        DIALOG_WINDOW["app"] = None
        DIALOG_AS_WINDOW["on"] = False
        if mask is not None:
            mask.visible = True
        app.dialog_host.clear()
        app.dialog_host.add(dialog_root)
        app.dialog_host.visible = True
        app.win.layout()
        app.win.invalidate()
        return
    # 弹窗是独立窗口，系统不会替我们挡住主窗口——关掉主窗口的输入才算模态。
    # 关弹窗时在 hide_dialog 里启用回来。
    app.win.enabled = False
