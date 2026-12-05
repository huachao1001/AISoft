"""AiZip 主窗口。

── 这一层做什么 ──
「在包里浏览」。包内条目读出来之后折叠成一棵树，界面按「当前目录」列出
直接子项；双击目录进去、点面包屑回退。

── 为什么状态都放在 self 里 ──
ui 的回调是脚本函数，每次调用都是同一个对象上的方法。没有全局可变状态
可依赖（脚本可能被打包成 exe 反复运行），所以「当前打开的包」「当前在
包里哪一层」只能是这个对象的字段。
"""

import os.path
import ui

import src.util as util
from src.kernelapi import Kernel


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

# 独立窗口弹窗的窗口对象（None = 当前没有）。
#
# ── 为什么放在模块级而不是实例成员 ──
# VM 的 `kMakeClass` 给类成员留了 64 个槽的硬编码数组，`AiZipApp` 已经用满
# ——再加一个字段，运行期就报「类成员过多」而不是编译期报错。这两个都是
# 「全局策略」而非「这个实例的状态」，放模块级正合适。
DIALOG_WINDOW = {"win": None, "app": None, "on_close": None}

# 弹窗用独立小窗（True）还是内容区 overlay（False）。
#
# 默认独立窗口：用户要的是「弹窗就是另一个窗口」——它能拖到别的屏幕、能
# 单独最小化、不会再盖住本页。overlay 那条路保留着，因为它在「窗口很多、
# 不想再多一个任务栏项」时有价值，而且它不受 owner/消息循环这些平台差异
# 影响。为什么是模块级常量：见上面的注释。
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
#
# 为什么是模块级字典：`AiZipApp` 的类体成员数已经贴到 VM 的 64 槽上限，
# 再加字段会报「类成员过多」（见 DIALOG_WINDOW 的注释）。
RUN_STATE = {"auto_close": False, "oneshot": False, "app": None}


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


# 主窗口轮询收件箱的间隔（毫秒）。
#
# 用户在资源管理器里点右键、选菜单之后，最期待的是「马上就动」。定 200ms
# 是因为它既是人能感知的「立刻」，又不会让空闲进程每秒醒来 20 次去读一个
# 绝大多数时候为空的目录。
FORWARD_POLL_MS = 200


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


def dialog_open(app):
    """有弹窗挂着时为真：主界面上的动作要忽略。

    ── 为什么需要这条守卫 ──
    弹窗宿主挪进内容区之后，标题栏与工具栏**不再被遮罩盖住**。而在进度框
    期间，`ProgressDialog.update` 会调 `win.process_messages()` 泵消息——
    用户在工具栏上点一下，那个 `on_click` 会当场派发进来。于是一次压缩
    还没跑完，又起了一次压缩（或者刷新会关掉正在读的包）。

    遮罩保证「点不到内容区」，这条保证「点得到的那几块也不做事」。两者
    合起来才是完整的模态。

    ── 为什么是模块级函数而不是方法 ──
    `AiZipApp` 的类体成员数顶到 VM 的 64 槽上限了（见上面的常量注释），
    再加一个方法就报「类成员过多」。这个判断只读一个字段，放外面没有代价。

    ── 两种显示方式都要算 ──
    独立窗口模式下 `dialog_host.visible` 永远是假，只查它等于这道守卫在那种
    模式下整条失效。所以两处都问。
    """
    if app.dialog_host.visible:
        return True
    return DIALOG_WINDOW["win"] is not None


class EntryAdapter(ui.adapter()):
    """把当前目录的子项表绑到列表上。

    ── 为什么 get_item 返回 dict 而不是字符串 ──
    ui.list 的 items 只能是字符串，而这里一行要显示五个字段。所以要给
    get_item 一个 dict、再让 bind_view 自己拆——这是 ui 支持多列的唯一
    通道（见 ui 文档的适配器协议）。
    """

    def __init__(self, owner):
        self.owner = owner

    def get_count(self):
        return len(self.owner.rows)

    def get_item(self, index):
        return self.owner.rows[index]

    def create_view(self, index):
        return ui.load("layouts/row")

    def bind_view(self, view, index, item):
        name = view.find("name")
        kind = view.find("type")
        size = view.find("size")
        mtime = view.find("mtime")

        # ── 先把这一行的五项全部算好，再一次性写进视图 ──
        #
        # 早先是「算一项写一项」，而图标那一行会抛：没有扩展名的文件拼出来
        # 是 `file:`，`ui.icon` 认不出它、当场报错。异常把 `bind_view` 从
        # 中间掐断之后，后面三项**保留着这个视图上一次绑的那一行**——
        # 画面上的症状正是用户报的「文件与文件夹串台、图标也错」：名称是
        # 新的，类型/大小/时间是上一行的。
        #
        # 所以顺序必须是「先全部算完，再全部写入」。任何一项算不出来都只
        # 影响它自己，不会让整行停在半路。
        display = item["display"]
        icon = icon_for(item)
        kind_text = type_name_for(item["path"], item["is_dir"])
        if item["is_dir"]:
            # 目录没有大小可言，留空比写「0 B」干净——0 会被读成「空目录」。
            size_text = ""
        else:
            size_text = util.format_size(item["size"])
        mtime_text = util.format_time(item["mtime"])

        name.text = display
        # 图标与名称在同一个格子里：目录走 shell 的黄色文件夹，文件按
        # 扩展名问 shell 要关联图标（与资源管理器里那张一致）。
        name.icon = icon
        kind.text = kind_text
        size.text = size_text
        mtime.text = mtime_text

    def recycle_view(self, view, index):
        # 复用的视图会带着上一行的状态（文字、图标）。bind_view 每次都会
        # 重设全部四项，所以这里不必逐项清空；留空是刻意的——一个假装
        # 清状态的实现只会掩盖「bind_view 漏了一项」。
        pass


def icon_for(item):
    """一行该显示的图标。

    ── 为什么不能直接 `ui.icon("file:" + 扩展名)` ──
    没有扩展名时那是 `file:`，而 `ui` 按「`file:` 后面必须还有东西」判定，
    于是走到「不认识的名字」分支**抛异常**。异常发生在 `bind_view` 中途，
    后面几项保持上一行的值——用户看到「图标与类型串台」的根源就在这里。

    `document` 是内置的「泛化文件」图标，正好是这种情况该显示的：资源管理器
    里无后缀文件用的也是泛化图标。
    """
    if item["is_dir"]:
        return ui.icon("folder")
    ext = extension_of(item["path"])
    if ext == "":
        return ui.icon("document")
    return ui.icon("file:" + ext)


def type_name_for(path, is_dir):
    """「类型」列的文字：与原版 `TypeNameFor` 同一套规则。

    ── 为什么不是直接显示扩展名 ──
    资源管理器那一列写的是「文本文档」「压缩文件」这种**可读的类型**，
    而主列表要看起来像资源管理器。扩展名在「名称」列里已经有了，再列
    一遍只是重复。
    """
    if is_dir:
        return "文件夹"
    ext = extension_of(path)
    if ext == "":
        return "文件"
    lowered = lower(ext)
    if lowered == ".zip" or lowered == ".7z" or lowered == ".rar":
        return "压缩文件"
    # 原版把扩展名转大写再去掉点：`.txt` → `TXT 文件`。
    return upper(ext[1:]) + " 文件"


def base_name_of(inner_path):
    """包内路径的最后一段：`a/b/c` → `c`。

    ── 为什么不用 util.archive_name ──
    那个是给「磁盘上的包路径」用的（会处理扩展名），而这里的输入是包内
    相对路径——它没有扩展名的概念，`docs.v2` 就该显示成 `docs.v2`。
    """
    cut = -1
    for i in range(len(inner_path)):
        if inner_path[i] == "/":
            cut = i
    if cut < 0:
        return inner_path
    return inner_path[cut + 1:]


def row_index_of(rows, name):
    """在列表数据里按相对名找行下标；找不到返回 -1。

    ── 为什么单独一个模块级函数 ──
    `AiZipApp` 已经有 60 个方法，而 VM 的类成员上限是 64。这只是一次
    线性查找，没有状态可言，放进类里是在消耗那四个名额。
    """
    i = 0
    while i < len(rows):
        if rows[i]["display"] == name:
            return i
        i = i + 1
    return -1


def indent_text(depth):
    """树的缩进文本：每层两个空格。

    ── 为什么是空格而不是模板里的占位 View ──
    `TreeView` 的层级**由文本自己表达**（它数行首空格算深度，见
    `depthOf`）。箭头、缩进位移都由它按这个深度画，所以数据侧只需把层级
    编进字符串——这也是它对「每行一个模板」的唯一要求。
    """
    out = ""
    i = 0
    while i < depth:
        out = out + "  "
        i = i + 1
    return out


def directory_exists_in(entries, directory):
    """包内某个目录现在还在吗（按界面的相对路径问）。

    ── 为什么不能只筛 `is_dir` 条目 ──
    真实压缩包通常不写目录条目：`a/b/mid.txt` 只是一条文件记录。只按
    `is_dir` 找的话，刷新时会把一个「明明还有文件在里面」的目录判成
    不存在，然后把用户踢回根目录。

    ── 为什么是模块级函数 ──
    纯逻辑、只读参数。放在 `AiZipApp` 里会占一个方法名额，而编译器的
    类成员上限是 64——那个上限一碰就报「类成员过多（编译器 bug）」，
    加一个功能就要挤掉另一个。
    """
    prefix = directory + "/"
    for entry in entries:
        path = entry["path"]
        if entry["is_dir"] and path == directory:
            return True
        # 任意一条更深的路径都说明这个目录还在。
        if path.startswith(prefix):
            return True
    return False


def tree_children(entries, directory):
    """某一层里的直接子项（目录与文件都在），按「目录在前、名字排」排好。

    ── 为什么从条目路径反推 ──
    真实压缩包通常不写目录条目：`a/b/c.txt` 只是一条文件记录，`a/` 与
    `a/b/` 一个条目都没有。只筛 `is_dir` 的话树里除了根什么都没有。

    `util.children_of` 已经做了同样的反推，这里把结果整理成树需要的形状：
    每项带完整包内路径，供 `tree_paths` 查回。
    """
    out = []
    for child in util.children_of(entries, directory):
        item = dict(child)
        if directory == "":
            item["path"] = child["path"]
        else:
            item["path"] = directory + "/" + child["path"]
        out.append(item)
    return out


def lower(text):
    """小写。本语言没有 str.lower，手写一遍。"""
    out = ""
    for i in range(len(text)):
        ch = text[i]
        if ch >= "A" and ch <= "Z":
            out = out + chr(ord(ch) + 32)
        else:
            out = out + ch
    return out


def upper(text):
    """大写。"""
    out = ""
    for i in range(len(text)):
        ch = text[i]
        if ch >= "a" and ch <= "z":
            out = out + chr(ord(ch) - 32)
        else:
            out = out + ch
    return out


def extension_of(name):
    """取扩展名（含点）。没有扩展名时返回空串。

    ── 为什么手写循环找点 ──
    本语言的字符串没有 `find`（会报「字符串没有方法 find」）。用 `split`
    也行，但多段扩展名会被切碎，手写一遍更直白。
    """
    dot = -1
    for i in range(len(name)):
        if name[i] == ".":
            dot = i
    if dot < 0:
        return ""
    return name[dot:]


def collect_tree(entries, directory, depth, items, paths, is_dir, sizes):
    """把 `directory` 的直接子项（连同其子树）按深度优先追加进四个同序列表。

    ── 深度优先而不是先铺一层 ──
    树的行是「父行紧跟其全部后代」的扁平序列，`TreeView` 靠缩进认父子。
    广度优先会把不同分支交错在一起，缩进一乱整棵树就散了。

    ── 为什么是模块级函数 ──
    四个平行列表就是树的全部状态。用模块级函数收它，`AiZipApp` 少占一个
    方法名额（类成员上限 64，见 `directory_exists_in` 的说明）。
    """
    children = tree_children(entries, directory)
    i = 0
    while i < len(children):
        child = children[i]
        items.append(indent_text(depth) + base_name_of(child["path"]))
        paths.append(child["path"])
        is_dir.append(child["is_dir"])
        sizes.append(child["size"])
        if child["is_dir"]:
            collect_tree(entries, child["path"], depth + 1, items, paths, is_dir, sizes)
        i = i + 1


class AiZipApp:
    def __init__(self):
        self.kernel = Kernel("")
        self.archive = None
        self.archive_path = None
        self.all_entries = []
        self.current_dir = ""
        self.rows = []
        # 当前目录的全部子项（未过滤）。`rows` 是它按搜索词过滤后的结果。
        self.dir_children = []
        self.search_text = ""
        self.search_box = None
        # ── 选中同步的防回声标志 ──
        # 树和列表的 `selected` 只要变化就会同步触发 `on_select` 回调，
        # 由脚本赋值时也一样。于是「点树里的文件 → 切目录 → 选中列表那一行
        # → 再把树选中放回文件行」会绕回起点，无限递归（症状是当场退出，
        # 没有任何错误消息——栈溢出不走 VM 的错误通道）。
        # 程序内同步时把它置真，两个回调见到就只做界面更新、不再互相驱动。
        self.selection_echo = False
        # 打开包内文件时要不要真的启动外部程序。自动化测试会关掉它。
        self.open_with_enabled = True
        self.win = ui.window("AiZip")
        self.win.width = 1180
        self.win.height = 760
        self.win.min_width = 860
        self.win.min_height = 520
        # 自绘标题栏必须关掉系统标题栏，否则顶部并排出现两条。
        self.win.system_frame = False
        # 任务栏图标用多尺寸 ico（系统按显示器 DPI 挑合适的那个）。
        # 找不到时退回内置符号，不让「图标文件丢了」变成启动失败。
        app_icon = ui.icon("aizip.ico")
        if app_icon is not None:
            self.win.icon = app_icon
        else:
            self.win.icon = ui.icon("folder")

        self.root = ui.load("layouts/main")
        self.win.set_content(self.root)

        self.header = self.root.find("header")
        self.list = self.root.find("list")
        self.tree = self.root.find("tree")
        self.toolbar = self.root.find("toolBar")
        self.status_text = self.root.find("statusText")
        self.browse_pane = self.root.find("browsePane")
        self.home_pane = self.root.find("homePane")
        self.title = self.root.find("title")
        self.dialog_host = self.root.find("dialogHost")
        self.title_bar = self.root.find("titleBar")

        # 四个对话框按需创建（第一次用到才建），否则每次启动都要多解析
        # 四份布局、多建四棵视图树——而那四棵树在多数会话里一次都用不上。
        self.compress_dialog = None
        self.extract_dialog = None
        self.input_dialog = None
        self.progress_dialog = None
        self.message_dialog = None
        self.active_dialog = None
        self.pending_extract_dir = ""
        # 启动时带来的动作与路径（命令行/右键菜单）。空表示「没有预先指令」，
        # 正常开首页。
        self.pending_action = ""
        self.pending_paths = []
        # 启动动作是「显式写了开关」还是「按后缀推断出来的」。见 main()。
        self.pending_explicit = False
        # 包内编辑的镜像（解到临时目录、改动记账、导出时重打包）。
        self.mirror = None
        # 包内原始条目与剥掉的公共顶层前缀（见 open_path 的说明）。
        self.raw_entries = []
        self.top_prefix = ""
        # 树的 items 与「下标 → 包内目录」的对照表。
        #
        # `TreeView` 的 items 只是「缩进 + 文本」的字符串行，库不知道哪一行
        # 对应哪个包内路径。所以维护一份同序的 tree_paths：树的 `selected` /
        # `on_expand` 给的是 items 下标，用它查真实路径。
        self.tree_items = []
        self.tree_paths = []
        self.tree_is_dir = []
        self.tree_sizes = []

        self.adapter = EntryAdapter(self)
        self.list.adapter = self.adapter

        self.wire()
        # 启动即首页：工具栏与面包屑要收起来（原版 `refreshStage` 同一条）。
        self.set_browsing(False)

        # 首帧就要定一次工具栏排法：默认 1180 够宽，但脚本可以被改小
        # 初始尺寸（或高 DPI 下客户区更窄），那时等用户拖动才修正会闪一下。
        self.on_resize(None)

    # ── 对话框宿主 ──

    def ensure_dialogs(self):
        if self.compress_dialog is None:
            import src.dialogs as dialogs
            self.compress_dialog = dialogs.CompressDialog(self)
            self.extract_dialog = dialogs.ExtractDialog(self)
            self.input_dialog = dialogs.InputDialog(self)
            self.progress_dialog = dialogs.ProgressDialog(self)
            self.message_dialog = dialogs.MessageDialog(self)

    def show_dialog(self, dialog_root, progress):
        """把一份对话框显示出来。

        ── 默认走独立窗口 ──
        `DIALOG_AS_WINDOW["on"]` 为真时开一个独立小窗（`ui.window` +
        `present()`）；为假时挂进内容区的 `dialogHost`。

        ── 为什么默认是独立窗口 ──
        用户明确要求「弹窗是新窗口，不要在界面里再弹一个内部界面」。独立
        窗口还顺带解决了几件事：能拖到另一块屏幕、能单独最小化、不再需要
        遮罩去挡主界面。

        ── overlay 为什么还留着 ──
        它不受 owner / 消息循环这些平台行为影响，是「最坏情况下也能用」的
        那条路——独立窗口建窗失败时 `show_dialog_window` 会自动退回来。

        ── 为什么每次都要清空再挂 ──
        四份布局各自是一棵树，同一时刻只该有一份在 `dialogHost` 里。留着旧
        的那份会让它继续参与命中测试——即使不可见也要遍历一遍，而更糟的是
        `find(id)` 可能摸到上一个对话框的控件。独立窗口那条路每次新建窗口，
        所以那棵树是新的；但 overlay 那条必须显式清。

        ── `progress` 是干什么的 ──
        只有进度框要关掉系统标题栏（它短命、自带 role="close"）。这个参数
        必须由调用方显式传：本语言没有默认参数，而且「哪一份布局是进度框」
        不该靠树里的 id 去猜。
        """
        if DIALOG_AS_WINDOW["on"]:
            self.show_dialog_window(dialog_root, progress)
            return
        self.dialog_host.clear()
        self.dialog_host.add(dialog_root)
        self.dialog_host.visible = True
        self.active_dialog = dialog_root
        self.win.layout()
        self.win.invalidate()

    def show_dialog_window(self, dialog_root, progress):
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
        win.owner = self.win
        # 点 × 等于取消。不接这条的话窗口是关掉了，但 `DIALOG_WINDOW` 还留着
        # 它，`dialog_open()` 一直为真——主界面从此点不动。见 dialog_window_closing。
        DIALOG_WINDOW["win"] = win
        DIALOG_WINDOW["app"] = self
        DIALOG_WINDOW["on_close"] = None
        win.close = dialog_window_closing
        self.active_dialog = dialog_root
        if not win.present():
            # 建窗失败就退回 overlay：宁可显示得不对，也不能让用户点了没反应。
            DIALOG_WINDOW["win"] = None
            DIALOG_WINDOW["app"] = None
            DIALOG_AS_WINDOW["on"] = False
            if mask is not None:
                mask.visible = True
            self.dialog_host.clear()
            self.dialog_host.add(dialog_root)
            self.dialog_host.visible = True
            self.win.layout()
            self.win.invalidate()
            return
        # 弹窗是独立窗口，系统不会替我们挡住主窗口——关掉主窗口的输入才算模态。
        # 关弹窗时在 hide_dialog 里启用回来。
        self.win.enabled = False

    def hide_dialog(self):
        dialog_win = DIALOG_WINDOW["win"]
        if dialog_win is not None:
            # 先清表再关窗：`close()` 会同步派发 WM_DESTROY，而关闭回调里如果
            # 再看一眼这张表，它必须已经是「没有弹窗」的样子。
            DIALOG_WINDOW["win"] = None
            DIALOG_WINDOW["app"] = None
            DIALOG_WINDOW["on_close"] = None
            dialog_win.close()
        self.win.enabled = True
        self.dialog_host.clear()
        self.dialog_host.visible = False
        self.active_dialog = None
        self.win.layout()
        self.win.invalidate()
        # ── 一次性动作：弹窗真关完了就退出 ──
        #
        # 见 close_oneshot_when_idle。排到下一轮再判断，是因为「确定」通常
        # 紧接着又开一个弹窗（参数框→进度框），当场关主窗会把后者的消息
        # 循环宿主一起带走。
        if RUN_STATE["oneshot"] and RUN_STATE["app"] is not None:
            self.win.after(0, close_oneshot_when_idle)

    # ── 事件接线 ──

    def wire(self):
        self.list.on_activate = self.on_activate
        self.list.on_select = self.on_select
        self.tree.on_select = self.on_tree_select
        # 树的图标模板：箭头与缩进由 TreeView 自己画，模板只管「图标 + 名字」。
        self.tree.row_factory = self.make_tree_row
        self.tree.on_bind = self.bind_tree_row
        # 目录名不带尾斜杠，所以「有子节点」只能靠「下一行更深」判断。整棵树
        # 一次铺满之后那条判据成立，不必再用后缀标记。
        self.tree.dir_suffix = ""

        # ── 工具栏按原版的 7 个动作接线 ──
        #
        # 原版 `attachToolBar` 的顺序与这里一致。`btnOpen` 不在工具栏里
        # （原版只在首页有「打开压缩包...」），所以它只剩首页那一个入口。
        self.root.find("btnHomeOpen").on_click = self.on_open
        self.root.find("btnRefresh").on_click = self.on_refresh
        self.root.find("btnExtractSel").on_click = self.on_extract_selected
        self.root.find("btnExtractAll").on_click = self.on_extract
        self.root.find("btnAdd").on_click = self.on_add
        self.root.find("btnAddFolder").on_click = self.on_add_folder
        self.root.find("btnDelete").on_click = self.on_delete
        self.root.find("btnExport").on_click = self.on_export

        # 搜索框：边输入边过滤当前目录的列表。
        #
        # 事件名是 `on_input`（每次内容变化后一次，参数是新文本），不是
        # `on_change`——后者是滑块/选择类控件的属性变更。
        self.search_box = self.root.find("searchBox")
        self.search_box.on_input = self.on_search
        # 过滤词。空串表示不过滤；导航到别的目录时清空（见 navigate）。
        self.search_text = ""

        # 窗口事件名不带 on_ 前缀。
        self.win.close = self.on_close
        self.win.key = self.on_key
        self.win.drop = self.on_drop
        self.win.resize = self.on_resize
        # 工具栏的 7 个按钮：随窗口宽度在「图标 + 文字」与「只图标」间切换。
        # 见 on_resize。
        self.toolbar_buttons = []
        for one in ("btnRefresh", "btnExtractSel", "btnExtractAll", "btnAdd",
                    "btnAddFolder", "btnDelete", "btnExport"):
            self.toolbar_buttons.append(self.root.find(one))
        self.toolbar_compact = False

    def on_resize(self, event):
        """窗口尺寸变了：工具栏按可用宽度在「图标 + 文字」与「只图标」之间切。

        ── 为什么必须在脚本里做 ──
        `ui` 的 `LinearLayout` 里 `match` 在主轴上是「吃剩余空间」，没有
        「放不下就收缩」这回事；按钮又是固定内边距按内容撑开的。7 个带文字的
        按钮加搜索框实测要 1091px 起步，而窗口最小宽度是 860——窄窗口下搜索框
        会被推到客户区外，用户看不到它、也点不到最右两个按钮。原版
        `AiUI::ButtonBar` 的做法就是放不下时撤掉文字只留图标，这里照同一条
        规则：撤文字之后 764px 就够。

        ── 为什么启动时也调它 ──
        `AiZipApp.__init__` 末尾拿 `None` 当事件调一次：窗口还没建、`resize`
        不会自己来，而初始尺寸可能已经被脚本改小（或高 DPI 下客户区更窄）。
        """
        # 客户区尺寸在窗口建好之前是 0（`client_size` 读的是真实窗口），
        # 那时退回根布局的宽度——`win.layout()` 已经按初始尺寸排过，两者一致。
        width = self.win.client_size()[0]
        if width <= 0:
            box = self.root.bounds
            width = box[2] - box[0]
        if width <= 0:
            return
        # 判据是**设计值**：阈值按 96 DPI 量出来，而 `bounds` / `client_size`
        # 都是物理像素。不换算的话 150% 屏上 1180 会读成 1770，永远判成
        # 「够宽」——于是高 DPI 下又溢出了。
        dpi = self.win.dpi()
        if dpi <= 0:
            dpi = 96
        design_width = width * 96 // dpi
        compact = design_width < TOOLBAR_NORMAL_MIN_WIDTH
        if compact == self.toolbar_compact:
            return
        self.toolbar_compact = compact
        for button in self.toolbar_buttons:
            button.icon_placement = "none" if compact else "left"
            button.padding_left = 8 if compact else 12
            button.padding_right = 8 if compact else 12
        self.win.layout()
        self.win.invalidate()

    def on_close(self, event):
        # 设了 close 回调之后窗口不会自己关——必须显式调 close()。
        self.shutdown()
        self.win.close()

    def on_key(self, event):
        key = event[0] if event is not None and len(event) > 0 else ""
        if key == "Backspace":
            self.on_up(None)
            return True
        return False

    def on_drop(self, event):
        """文件拖进窗口。

        ── 三条规则照抄原版 ──
        1. 拖进**单个压缩包** → 打开它（用户的意图是切换目标）
        2. 正在浏览某个包、拖进**非压缩包** → 加进这个包
        3. 其余情况（一堆文件、或首页） → 压它们

        ── 规则 2 为什么排除压缩包 ──
        把一个包塞进另一个包是合法操作，但用户拖一个 .7z 进来几乎总是想
        「看里面的东西」。两者按同一个动作处理会让最常见的意图失败。
        """
        import src.launch as launch
        paths = []
        for item in event:
            paths.append(item)
        if len(paths) == 0:
            return

        # 规则 2 的前提：已经在看某个包。
        browsing = self.archive is not None
        single_archive = len(paths) == 1 and launch.is_archive(paths[0])

        if browsing and not single_archive:
            self.add_to_archive(paths)
            return
        if single_archive:
            self.open_path(paths[0])
            return

        sources = self.usable_sources(paths)
        if len(sources) == 0:
            self.set_status("拖进来的东西都找不到了")
            return
        self.begin_compress(sources)

    # ── 包内编辑 ──

    def add_to_archive(self, paths):
        """拖进来的东西加进当前打开的包（只记账，导出时才重打包）。

        ── 为什么先不重打包 ──
        用户可能连续拖三批、删两个、改个名，最后才点导出。每拖一次就重压
        一遍的话，一个 1GB 的包改个名字要等三次压缩。记账让这些操作都是
        瞬时的，代价集中在导出那一刻。
        """
        mirror = self.ensure_mirror()
        if mirror is None:
            self.set_status("无法准备编辑环境")
            return
        # 界面给的 current_dir 是剥离后的相对路径；镜像按真实路径做。
        inner_dir = self.current_dir
        if inner_dir != "":
            inner_dir = self.top_prefix + inner_dir
        added = mirror.add_files(paths, inner_dir)
        if added == 0:
            self.set_status("没有可添加的文件")
            return
        # 显示用的条目表从镜像里重新剥一遍，与 raw 保持同步。
        self.sync_from_mirror()
        self.navigate(self.current_dir)
        self.set_status("已添加 " + str(added) + " 项（点「导出」才写入压缩包）")

    def ensure_mirror(self):
        """确保当前包有编辑镜像。返回 None 表示无法编辑。"""
        import src.mirror as mirror_module
        if self.archive is None:
            return None
        if self.mirror is not None:
            return self.mirror
        mirror = mirror_module.Mirror()
        # 用**原始**条目（带公共顶层目录）：镜像目录里的落盘路径与重打包
        # 时喂给内核的路径都必须是包内真实路径。
        mirror.prepare(self.archive_path, self.raw_entries)
        self.mirror = mirror
        return mirror

    def on_add(self, event):
        """工具栏「添加」。

        ── 一个按钮，两种意图（照抄原版）──
        原版 `btnAdd` 的点击处理写得很明确：

            if (g_app.archiveMode) { addFilesToArchive(); return; }
            ShowCompressDialog(g_app.mainWnd, selectedPaths());

        也就是「在包里 → 加进去」「不在包里 → 新建压缩包」。这两件事在
        用户看来是同一个动作（「把东西放进来」），分两个按钮反而要记
        「现在在哪一页」。

        ── 路径从哪来 ──
        两条来源：拖放进来的（`pending_paths`）与点按钮现选的。前者优先
        ——用户刚拖过东西，再弹一个框问「选什么」是多余的。没有待处理
        路径时才弹系统文件对话框。
        """
        if dialog_open(self):
            return
        sources = self.usable_sources(self.pending_paths)
        if len(sources) == 0:
            picked = self.pick_files()
            if picked is None:
                return
            sources = self.usable_sources(picked)
        if len(sources) == 0:
            self.set_status("没有可用的文件")
            return
        if self.archive is not None:
            self.add_to_archive(sources)
            return
        self.begin_compress(sources)

    def pick_files(self):
        """弹「选文件」对话框（可多选）。取消返回 None。

        ── 为什么与「选目录」分开 ──
        「添加」收任意文件；「添加文件夹」只收目录。把它们合成一个对话框
        是不可能的——系统没有「文件和目录一起选」的模式（这是 Win32 的
        限制，不是本库的取舍）。
        """
        import os.filedialog as filedialog
        return filedialog.open("选择要添加的文件", FILE_FILTERS, "", True)

    def pick_folder(self):
        """弹「选目录」对话框。取消返回 None。"""
        import os.filedialog as filedialog
        return filedialog.folder("选择文件夹", "")

    def on_refresh(self, event):
        """重新读一遍当前包。

        ── 为什么需要它 ──
        包可能在别处被改过（另一个工具写了同名文件、网络盘上别人更新了）。
        `刷新` 是让用户「现在再看一次」的唯一入口——没有它，用户只能关掉
        再打开，而那样会丢掉当前所在的目录。

        ── 为什么先存当前目录 ──
        `open_path` 会 `close_archive` 并把 `current_dir` 清空。刷新应当
        留在原地，所以读完再把目录恢复回去。目录已不存在（被删了）时退回
        根目录——留在一条不存在的路径上会让列表永远空着，而用户看不出原因。
        """
        if dialog_open(self):
            return
        if self.archive is None or self.archive_path is None:
            self.set_status("没有打开压缩包")
            return
        directory = self.current_dir
        path = self.archive_path
        if not self.open_path(path):
            return
        if directory != "" and directory_exists_in(self.all_entries, directory):
            self.navigate(directory)
        self.set_status("已刷新")

    def on_extract_selected(self, event):
        """只解压选中的那一项。

        ── 与「全部解压」的差别只在范围 ──
        目标目录的选择、密码提示、进度框完全相同，所以复用 `start_extract`
        那一条路径，只是把要解的路径传进去。

        ── 目录也算「一项」 ──
        选中一个目录再提取，语义是「把它和它下面的东西一起解出来」，与原版
        一致。所以这里不需要区分文件与目录。
        """
        if self.archive is None:
            self.set_status("请先打开一个压缩包")
            return
        if dialog_open(self):
            return
        index = self.list.selected
        if index < 0 or index >= len(self.rows):
            self.set_status("请先选中要提取的条目")
            return
        self.ensure_dialogs()
        default_dir = os.path.dirname(self.archive_path)
        self.extract_dialog.open(default_dir, self.start_extract_selected)

    def start_extract_selected(self, target_dir):
        """把选中项解到 target_dir。"""
        index = self.list.selected
        if index < 0 or index >= len(self.rows):
            self.set_status("选中项已失效，请重新选择")
            return
        row = self.rows[index]
        if not os.path.isdir(target_dir):
            os.makedirs(target_dir)

        # ── 要解的是**包内真实索引**，不是界面行号 ──
        #
        # 界面显示的是「剥掉公共顶层目录之后」的条目，而行号对应的是那份
        # 剥过的表。内核要的是原始条目表里的下标，所以按路径回去查一次。
        #
        # 路径不带结尾斜杠（`entries()` 统一把 `\` 换成 `/`，但不去尾部
        # 分隔符），所以目录与文件用同一个比较式。
        inner = self.top_prefix + row["path"]
        real_index = -1
        i = 0
        while i < len(self.raw_entries):
            if self.raw_entries[i]["path"] == inner:
                real_index = i
                break
            i = i + 1
        if real_index < 0:
            self.set_status("找不到这一项在包里的位置")
            return

        # ── 选中目录时把它下面的也带上 ──
        #
        # 只传目录自己那一条会让内核解出一个空目录——用户选目录的意图是
        # 「把它和里面的东西一起拿出来」。前缀比较必须带 `/`，否则
        # `docs` 会连 `docs2` 一起匹配。
        indices = []
        prefix = inner + "/"
        j = 0
        while j < len(self.raw_entries):
            entry = self.raw_entries[j]
            if j == real_index:
                indices.append(j)
            elif row["is_dir"] and entry["path"].startswith(prefix):
                indices.append(j)
            j = j + 1

        progress = self.progress_dialog
        progress.open("正在提取", self.on_extract_cancel)
        status, error = self.archive.extract(target_dir, indices, "",
                                            self.on_extract_progress)
        progress.close()
        if status == "ok":
            self.set_status("已提取 " + row["display"] + " 到 " + target_dir)
        elif status == "canceled":
            self.set_status("已取消")
        elif status == "wrong_password":
            self.pending_extract_dir = target_dir
            self.ask_extract_password(target_dir)
        else:
            self.set_status("提取失败：" + error)

    def on_add_folder(self, event):
        """把一批目录加进当前包。

        ── 与「添加」的差别 ──
        「添加」收任意文件与目录，「添加文件夹」只收目录。分开是因为原版
        把它们做成两个按钮：一次加一整个目录与加几个文件是两种意图，而
        「添加文件夹」在文件系统模式下是不可用的（那时还没有包）。

        ── 路径来源与「添加」同一套 ──
        先看有没有拖进来的目录，没有才弹系统对话框。
        """
        if self.archive is None:
            self.set_status("请先打开一个压缩包")
            return
        if dialog_open(self):
            return
        folders = []
        for item in self.pending_paths:
            if os.path.isdir(item):
                folders.append(item)
        if len(folders) == 0:
            picked = self.pick_folder()
            if picked is None:
                return
            folders.append(picked)
        self.add_to_archive(folders)

    def on_tree_select(self, index):
        """左侧树里点了一项：目录进这一层，文件切到它所在的目录并选中它。

        ── 文件为什么也要切换 ──
        树里同时展示目录与文件，点中一个文件时用户的意思是「我要看这个
        文件」——右侧列表却还停在上一次的目录里，什么都没选中。那种状态
        下「删除选中」「提取选中」都是灰的，用户得自己在右边再找一遍。
        所以切到父目录并选中它，一次点击就到位。

        ── 为什么先 navigate 再选 ──
        `navigate` 会调用 `sync_tree_selection` 把树的选中移到**当前目录**
        那一行，直接把 `tree.selected` 设成文件行会被那一步覆盖。所以先让
        navigate 走完，再按下标把选中放回文件那一行。
        """
        if index < 0 or index >= len(self.tree_paths):
            return
        # 程序自己同步选中时不要再走一遍导航（见 `selection_echo`）。
        if self.selection_echo:
            return
        path = self.tree_paths[index]
        if path == "":
            self.navigate("")
            return
        if self.tree_is_dir[index]:
            self.navigate(path)
            return

        # ── 文件：切到父目录，再选中这一项 ──
        parent = util.parent_node(path)
        name = base_name_of(path)
        # 从这里开始两次选中赋值都是程序驱动的，关掉回声防止互相触发。
        self.selection_echo = True
        self.navigate(parent)
        target = row_index_of(self.rows, name)
        if target < 0:
            # 父目录里没有同名项（例如搜索词挡住了它）：只报状态，不选中。
            self.selection_echo = False
            self.set_status(path + "  " + util.format_size(self.tree_sizes[index]))
            return
        self.list.selected = target
        self.tree.selected = index
        self.list.notify()
        self.selection_echo = False
        self.on_select(target)

    def make_tree_row(self, index):
        return ui.load("layouts/tree_row")

    def bind_tree_row(self, view, index, item):
        """树的图标与文字。箭头与缩进由 TreeView 自己画。

        ── 先算图标再写属性 ──
        与列表的 `bind_view` 同一个坑：`ui.icon("file:")`（没有扩展名）会抛，
        而异常发生在 `label.text` 之后、`icon.icon` 之前，那一行的图标就会
        停在**上一次复用的那个**——树里看到的是「文件带着别的目录的图标」。
        """
        label = view.find("treeName")
        icon = view.find("treeIcon")
        # 根是「包名（根目录）」，与原版一样用应用图标；目录用 folder，
        # 文件按扩展名问 shell 要关联图标。
        row_icon = ui.icon("folder")
        if index >= 0 and index < len(self.tree_paths):
            if self.tree_paths[index] == "":
                row_icon = ui.icon("aizip.ico")
            elif self.tree_is_dir[index]:
                row_icon = ui.icon("folder")
            else:
                ext = extension_of(self.tree_paths[index])
                if ext == "":
                    row_icon = ui.icon("document")
                else:
                    row_icon = ui.icon("file:" + ext)
        label.text = item
        icon.icon = row_icon

    def refresh_tree(self):
        """重建树：一次性铺满全部目录与文件。

        ── 为什么不用懒加载 ──
        `TreeView` 判断「有子节点」有两条路：下一行更深（子行已在数据里），
        或目录标记后缀（还没加载）。目录名不带尾斜杠时只剩第一条，而懒加载
        的子行还没插入，于是每个目录都被判成「没有孩子」——箭头不画、点不
        开。包内条目数量有限（不像真实文件系统可能上万个），一次铺满既简单
        又准确。
        """
        self.tree_items = []
        self.tree_paths = []
        self.tree_is_dir = []
        self.tree_sizes = []
        if self.archive is None:
            self.tree.items = []
            return

        # 根节点：包名（根目录），与原版一致。
        self.tree_items.append(self.package_title() + "（根目录）")
        self.tree_paths.append("")
        self.tree_is_dir.append(True)
        self.tree_sizes.append(0)

        collect_tree(self.all_entries, "", 1,
                     self.tree_items, self.tree_paths,
                     self.tree_is_dir, self.tree_sizes)

        self.tree.items = self.tree_items
        # ── 根默认展开 ──
        # `TreeView` 的 `items` 到达后每一行都是折叠的，于是刚打开包时树里
        # 只有一行「包名（根目录）」，第一层要手动点箭头才出来——而原版
        # 一打开就是展开的。`expanded = True` 只展开**子项已在数据里**的行
        # （见 expandAll），整棵树已铺满，所以这对每一层都成立。
        self.tree.expanded = True

    def sync_tree_selection(self):
        """把树的选中同步到当前目录（整棵树已铺满，只需查下标）。"""
        self.select_tree_path(self.current_dir)

    def on_delete(self, event):
        """删掉选中的条目（只记账）。"""
        if dialog_open(self):
            return
        index = self.list.selected
        if index < 0 or index >= len(self.rows):
            self.set_status("请先选中要删除的条目")
            return
        row = self.rows[index]
        mirror = self.ensure_mirror()
        if mirror is None:
            self.set_status("无法准备编辑环境")
            return
        # 界面的 row["path"] 是剥离后的；加回公共顶层前缀才是包内真实路径。
        removed = mirror.delete([self.top_prefix + row["path"]])
        if removed == 0:
            self.set_status("没有删掉任何东西")
            return
        self.sync_from_mirror()
        self.navigate(self.current_dir)
        self.set_status("已删除 " + str(removed) + " 项（点「导出」才写入压缩包）")

    def sync_from_mirror(self):
        """把镜像的条目表同步回界面那两份表。

        ── 为什么三份表要一起更新 ──
        `raw_entries` 给编辑用、`all_entries` 给显示用。只更新一份的症状是
        「删掉的行还在列表里」或者「导出时那份又被删了一次」。
        """
        if self.mirror is None:
            return
        self.raw_entries = self.mirror.entries
        _, entries = util.strip_top_dir(self.raw_entries)
        self.all_entries = entries
        # 增删目录会改变树的形状，所以要跟着重建。
        self.refresh_tree()

    def on_export(self, event):
        """把改动写进一个新包，不动原文件。

        ── 为什么不覆盖原包 ──
        覆盖是破坏性的：写到一半崩溃就两头都没了。所以导出到一个新文件，
        用户确认无误之后自己决定要不要替换原包。

        ── 为什么先问保存位置再准备镜像 ──
        准备镜像要把整个包解一遍（大包要几秒）。用户按取消时那几秒就白费
        了，而且弹框期间他还看不见任何进度。所以顺序是「先确定写哪」再
        「准备内容」。
        """
        if self.mirror is None or not self.mirror.dirty:
            self.set_status("没有需要导出的改动")
            return
        if dialog_open(self):
            return
        if not self.mirror.ensure_directory():
            self.set_status("无法创建镜像目录")
            return

        target = self.export_target()
        if target is None:
            # 用户在保存框里按了取消：不动原包，也不弹任何进度框。
            self.set_status("已取消导出")
            return

        self.ensure_dialogs()
        progress = self.progress_dialog
        # 先把「原包里还有的条目」解到镜像目录，导出时按它重打包。
        progress.open("正在准备编辑环境", None)
        status, error = self.archive.extract(self.mirror.directory, None, "",
                                            self.on_extract_progress)
        progress.close()
        if status != "ok":
            self.set_status("准备编辑环境失败：" + error)
            return

        sources = self.mirror.source_paths()
        if len(sources) == 0:
            self.set_status("没有可导出的内容")
            return

        session = self.kernel.compress_begin(sources, target, "")
        if session is None:
            self.set_status("无法开始导出：" + self.kernel.error())
            return
        session.set_level(5)
        session.set_format(export_format(self.archive_path))
        progress.open("正在导出", session.cancel)
        self.pump_compress(session, target)

    def export_target(self):
        """导出到哪：问用户一次，默认建议原包旁边的 `-export` 文件。

        ── 为什么要弹框而不是静默挑一个名字 ──
        导出是一个**交付动作**：用户拿走这个文件是要用它的（发给别人、
        上传、替换原包）。名字与位置由他决定，程序猜出来的 `-export`
        只适合当默认值。

        ── 取消表示不导出 ──
        返回 None 时 `on_export` 直接结束，一个字节都不写。
        """
        import os.filedialog as filedialog
        import src.launch as launch
        normalized = self.archive_path.replace("\\", "/")
        parent = launch.parent_dir(normalized)
        stem = launch.file_stem(normalized)
        ext = launch.extension(normalized)
        # 第二个参数是「文件名框里先填什么」，不是完整路径——写成完整路径时
        # 系统会把整串塞进文件名框，用户得先删掉目录部分。
        suggested = stem + "-export" + ext
        filters = ("压缩包", "*" + ext, "所有文件", "*.*")
        return filedialog.save("导出压缩包", filters, parent, suggested)

    # ── 导航 ──

    def on_activate(self, index):
        if index < 0 or index >= len(self.rows):
            return
        item = self.rows[index]
        if not item["is_dir"]:
            # ── 包内文件：解到预览目录，交给系统默认程序 ──
            #
            # 包内条目没有磁盘路径，`ShellExecute` 拿不到一个能打开的东西，
            # 所以必须先把这一条落到磁盘上。这与原版 `AppMakeEditable` 是
            # 同一条思路，只是落到预览目录而不是编辑镜像——「看一眼」不该
            # 把包标记成已修改。
            self.open_archive_file(item)
            return
        # ── 行的 path 是**当前目录内的相对名** ──
        #
        # `children_of` 返回的是「这一层的直接子项」，`path` 是相对当前目录的
        # 那一段（在 `a` 里看 `b`，它就是 `"b"`）。直接交给 `navigate` 会把
        # 当前目录切成 `"b"`，于是：
        #   · 面包屑只剩 `pkg.zip > b`（第 1 层 a 丢了）；
        #   · 再双击 `c` 又变成 `"c"`，永远进不到 `a/b/c`。
        # 用户看到的正是「面包屑永远 2 级」——而面包屑本身没问题，错的是
        # 交给它的那条路径。
        self.navigate(util.archive_join_dir(self.current_dir, item["path"]))

    def open_archive_file(self, item):
        """把包内一个文件解到预览目录并用默认程序打开。"""
        import src.mirror as mirror_module

        # 包内真实路径（界面显示的是剥掉公共顶层之后的）。
        inner = self.top_prefix + item["path"]
        real_index = -1
        i = 0
        while i < len(self.raw_entries):
            if self.raw_entries[i]["path"] == inner:
                real_index = i
                break
            i = i + 1
        if real_index < 0:
            self.set_status("找不到这一项在包里的位置")
            return

        preview = mirror_module.preview_dir_for(self.archive_path)
        if preview == "":
            self.set_status("无法准备预览目录")
            return
        if not os.path.isdir(preview):
            os.makedirs(preview)

        # ── 大文件要看得见在动 ──
        #
        # 解压本身是同步的：几 KB 的文件一瞬间就完了，弹个进度框只会闪一下
        # （比不弹更让人怀疑）。而几百 MB 的文件要等十几秒，那时没有任何
        # 反馈，用户会以为程序卡死、然后去点第二次。
        #
        # 阈值取 1MB：它同时是「明显要等」与「弹框会闪」之间那个分界。
        if item["size"] > LARGE_FILE_BYTES:
            self.ensure_dialogs()
            progress = self.progress_dialog
            progress.open("正在打开 " + item["display"], None)
            self.win.layout()
            status, error = self.archive.extract(preview, [real_index], "",
                                                self.on_extract_progress)
            progress.close()
        else:
            self.set_status("正在打开 " + item["display"] + "…")
            status, error = self.archive.extract(preview, [real_index], "", None)
        if status != "ok":
            if status == "wrong_password":
                self.pending_extract_dir = preview
                self.ask_extract_password(preview)
            else:
                self.set_status("打开失败：" + error)
            return

        # 解出来的落盘路径 = 预览目录 + 包内相对路径。分隔符统一成 `\`：
        # `ShellExecuteW` 认 `/`，但拼错了不容易一眼看出来，所以按平台走。
        disk = os.path.join(preview, inner.replace("/", "\\"))
        if not os.path.isfile(disk):
            self.set_status("解压后找不到文件：" + disk)
            return
        # ── 用系统默认程序打开 ──
        #
        # 包内条目没有磁盘路径，`ShellExecute` 拿不到能打开的东西，所以上面
        # 先把它落到预览目录。这一步是整个动作里唯一与外部世界交互的地方。
        #
        # `open_with_enabled` 是给测试留的开关：自动化里不该真的弹出记事本
        # 或「打开方式」对话框，而解压与拼路径仍要走真实代码——那才是这条
        # 逻辑会出错的地方。
        if not self.open_with_enabled:
            self.set_status("已解压 " + item["display"])
            return
        import os.filedialog as filedialog
        if filedialog.open_with(disk):
            self.set_status("已打开 " + item["display"])
        else:
            self.set_status("没有程序能打开 " + item["display"])

    def on_select(self, index):
        if index < 0 or index >= len(self.rows):
            self.refresh_buttons()
            return
        item = self.rows[index]
        if not item["is_dir"]:
            self.set_status(item["display"] + "  " + util.format_size(item["size"]))
        # 反向同步：右侧选中的是哪一项，左侧树就高亮哪一行。
        #
        # ── 为什么按完整路径找 ──
        # 列表里存的是相对名（`guide.md`），树里存的是完整包内路径
        # （`docs/guide.md`）。同名文件在不同目录各有一份时，只比名字会
        # 高亮到别人的那一行。
        #
        # 关掉回声：给 `tree.selected` 赋值同样会触发树的 `on_select`，
        # 那条路会再 navigate 一次、把刚选好的行清掉。
        echo = self.selection_echo
        self.selection_echo = True
        self.select_tree_path(util.archive_join_dir(self.current_dir, item["display"]))
        self.selection_echo = echo
        self.refresh_buttons()

    def select_tree_path(self, path):
        """把树的选中放到某个完整包内路径上；找不到就清掉选中。

        ── 为什么要清掉 ──
        在根目录点空白处取消选中之后，若树还亮着上一行，两个控件对「选中
        了谁」给出两个答案，用户不知道该信哪个。
        """
        if self.tree is None:
            return
        i = 0
        while i < len(self.tree_paths):
            if self.tree_paths[i] == path:
                self.tree.selected = i
                return
            i = i + 1
        self.tree.selected = -1

    def refresh_buttons(self):
        """按当前状态决定哪些按钮可点。

        ── 为什么要有这一层 ──
        原版 `refreshToolBar` 逐项算：根目录下没选中东西时「删除选中」和
        「导出压缩包」是灰的。一个看起来能按却没反应的按钮比一个明显不可用
        的按钮更让人困惑——用户会以为程序卡了。

        ── 判据与原版逐条对应 ──
          browsing       = 已经打开了包（不在首页）
          hasSelection   = 列表里选中了一项
          hasPending     = 镜像目录里有未导出的改动
        `提取选中` 还需要选中的是能解的东西：目录可以（整棵树解出来），
        文件也可以，所以只要有选中就成立。
        """
        browsing = self.archive is not None
        has_selection = self.list.selected >= 0
        pending = self.mirror is not None and self.mirror.dirty

        self.root.find("btnRefresh").enabled = browsing
        self.root.find("btnExtractSel").enabled = browsing and has_selection
        self.root.find("btnExtractAll").enabled = browsing
        # 「添加」在包里是往里加东西，首页时不可用（没有目标包）。
        self.root.find("btnAdd").enabled = browsing
        self.root.find("btnAddFolder").enabled = browsing
        self.root.find("btnDelete").enabled = browsing and has_selection
        # 导出始终可见，但只有真的攒下改动才可点。
        self.root.find("btnExport").enabled = browsing and pending

    def on_up(self, event):
        if self.archive is None:
            return
        if dialog_open(self):
            return
        self.navigate(util.parent_node(self.current_dir))

    def navigate(self, directory):
        self.current_dir = directory
        # 换目录时清空过滤：搜索是「在眼前这一层里找」，留着上一个目录的
        # 关键词会让新目录一进去就少一半东西，而用户看不出为什么。
        self.search_text = ""
        if self.search_box is not None:
            self.search_box.text = ""
        self.dir_children = []
        children = util.children_of(self.all_entries, directory)
        for child in children:
            row = dict(child)
            row["display"] = child["path"]
            self.dir_children.append(row)
        self.apply_filter()
        self.list.selected = -1
        self.list.notify()
        # 换目录本来就要把树选中挪到这一层，所以这一段一律静音：树若真的
        # 收到回调只会再 navigate 一次，那是纯回声。
        echo = self.selection_echo
        self.selection_echo = True
        self.sync_tree_selection()
        self.selection_echo = echo
        self.refresh_buttons()
        self.win.layout()

    def apply_filter(self):
        """按 `search_text` 过滤当前目录的子项，结果放进 `self.rows`。"""
        needle = lower(self.search_text)
        self.rows = []
        for row in self.dir_children:
            if needle == "" or lower(row["display"]).find(needle) >= 0:
                self.rows.append(row)
        self.set_status(util.format_count(len(self.rows)))

    def on_search(self, event):
        """搜索框内容变化：重新过滤当前层。"""
        # `on_input` 会把新文本作为参数传进来；探针里直接调它时没有参数。
        if event is None:
            self.search_text = self.search_box.text
        else:
            self.search_text = event[0]
        self.apply_filter()
        self.list.selected = -1
        self.list.notify()
        self.win.layout()

    def package_title(self):
        if self.archive_path is None:
            return "爱压"
        return util.archive_name(self.archive_path.replace("\\", "/"))

    # ── 打开 ──

    def on_open(self, event):
        """首页「打开压缩包...」：弹系统文件选择框。

        ── 为什么不再靠命令行参数 ──
        那条路是「拖到 exe 上」与「打开方式」的入口，它由 `perform_pending`
        处理。而按钮本身是用户明确说「我要现在选一个」——那时没有任何路径
        可给，只能用系统对话框问一次。
        """
        if dialog_open(self):
            return
        import os.filedialog as filedialog
        path = filedialog.open("打开压缩包", ARCHIVE_FILTERS, "", False)
        if path is None:
            # 取消不是错误，状态栏也不需要说一句「你取消了」——
            # 用户自己按的取消，他最清楚。
            return
        self.open_path(path)

    def open_path(self, path):
        """打开一个压缩包。成功返回 True。

        ── 内核按内容识别，不看扩展名 ──
        `aizip_open` 会把所有 handler 都试一遍，所以改过名的 zip（甚至没有
        扩展名）也能打开。这比「只看后缀」正确：后缀是用户随手可以改的，
        文件开头那几个字节才是它到底是什么。

        ── 为什么还要求「有格式名」 ──
        7-Zip 里有一批 handler 是**分析器**而非归档格式（PE、PNG、FAT 这类）。
        它们会把任意一个可执行文件或图片「成功打开」成一个单条目虚拟包，于是
        「双击一个 exe，爱压说打开成功、里面只有一个 exe」——用户要的是判断
        「这是不是压缩包」，而分析器对这个问题的回答永远是「是」。

        判据是 `format_name()`：真实归档格式都有名字（ZIP / 7Z / TAR…），
        分析器没有（见 z7api.cpp 的 `FormatNameFromClsid`）。这不完美——它
        依赖那张名字表，漏一个新格式会让它被当成「打不开」——但比放行一切
        分析器安全得多，而且漏掉的表现是明确提示，不是错误地打开一个假包。
        """
        self.close_archive()
        archive = self.kernel.open(path, "")
        if archive is None:
            self.set_status("打开失败：" + self.kernel.error())
            return False
        if archive.format_name() == "":
            # 命中的是分析器，不是一个真的归档。当成「不是压缩文件」处理。
            archive.close()
            self.set_status("这不是压缩文件")
            return False

        self.archive = archive
        self.archive_path = path
        # 两份条目表：
        #   raw_entries  —— 包内原始路径（`editfiles/a.txt`），编辑与导出用它
        #   all_entries  —— 剥掉公共顶层目录之后（`a.txt`），界面列目录用它
        #
        # ── 为什么必须分开 ──
        # 显示时剥掉公共顶层是「用户不该看到多余的一层」，但编辑与导出必须
        # 按**真实路径**做：镜像目录里的落盘路径、重打包喂给内核的路径，都是
        # 包内原始路径。用剥离后的路径去解压会得到一个只存在于想象中的目录。
        raw = archive.entries()
        self.raw_entries = raw
        top_dir, entries = util.strip_top_dir(raw)
        # 剥离掉的公共顶层目录名。编辑时要把界面的相对路径加回它——
        # 镜像与导出按真实路径做，而界面显示的是剥过的。
        self.top_prefix = "" if top_dir == "" else top_dir + "/"
        self.all_entries = entries

        self.set_browsing(True)
        self.update_title()
        self.refresh_tree()
        self.navigate("")
        self.set_status(archive.format_name() + " · " + util.format_count(archive.count()))
        self.win.layout()
        return True

    def set_browsing(self, browsing):
        """在「首页」与「浏览包」之间切换。

        ── 工具栏和面包屑在首页要隐藏 ──
        原版 `refreshStage()` 里明确写了这一点：没有打开包时那些按钮全是
        灰的（提取、删除、导出都无对象），面包屑也没有路径可显示。留着它们
        只会让首页多一排看得见、点不动的灰块。状态栏留下——它显示「就绪」
        这类现状说明。

        ── 标题栏高度要跟着工具栏走 ──
        浏览态里标题栏是「标题行 36 + 工具栏 52」= 88px，那样整条都是拖动区
        与按钮区。首页没有工具栏，88px 就会在标题下面多出一块纯白空白——
        看起来像「标题栏做高了」。所以两种状态各给一个高度。
        """
        self.home_pane.visible = browsing == False
        self.browse_pane.visible = browsing
        self.toolbar.visible = browsing
        if self.title_bar is not None:
            self.title_bar.height = TITLE_BAR_HEIGHT_BROWSING if browsing \
                else TITLE_BAR_HEIGHT_HOME
            self.win.layout()
        # 首页与浏览态的按钮可用性完全不同（没有包时几乎全灰）。放在这里
        # 而不是每个调用点各写一遍：`set_browsing` 是两种状态的唯一汇合点。
        self.refresh_buttons()

    def update_title(self):
        """窗口标题：原版是 `<包名> - 爱压`，首页是 `爱压`。

        ── 为什么包名在前 ──
        任务栏上挤着十几个窗口时，用户扫的是每一段的开头。包名是这一段里
        唯一有区别的信息，程序名对每个窗口都一样——放前面才看得见。
        """
        if self.title is None:
            return
        if self.archive_path is None:
            self.title.text = "爱压"
            return
        self.title.text = self.package_title() + " - 爱压"

    def close_archive(self):
        if self.archive is not None:
            self.archive.close()
            self.archive = None
        self.archive_path = None
        self.all_entries = []
        self.raw_entries = []
        self.top_prefix = ""
        self.mirror = None
        self.rows = []
        self.current_dir = ""
        self.tree_items = []
        self.tree_paths = []
        self.tree_is_dir = []
        self.tree_sizes = []
        self.set_browsing(False)
        self.update_title()

    # ── 压缩 / 解压 ──

    def on_compress(self, event):
        """工具栏「压缩」：选源 → 参数框 → 进度框 → 完成。

        ── 源从哪来 ──
        优先用启动时带来的路径（拖到图标上、资源管理器右键「用 AiZip 压缩」
        都是这条）。命令行没有时退回「当前打开的包所在目录」——那是用户
        此刻正在看的东西，比一句「请拖文件进来」更有用。
        """
        sources = self.usable_sources(self.pending_paths)
        if len(sources) == 0:
            self.set_status("请把要压缩的文件或目录拖到程序图标上，再点「压缩」")
            return
        self.begin_compress(sources)

    def usable_sources(self, candidates):
        """过滤出不存在的路径。右键菜单传来的路径可能已经被用户删了。"""
        sources = []
        for item in candidates:
            if os.path.isdir(item) or os.path.isfile(item):
                sources.append(item)
        return sources

    def begin_compress(self, sources):
        self.ensure_dialogs()
        base_dir = os.path.dirname(sources[0])
        self.compress_dialog.open(sources, base_dir, self.start_compress)

    def start_compress(self, spec):
        target = spec["target"]
        session = self.kernel.compress_begin(spec["sources"], target, spec["password"])
        if session is None:
            self.set_status("无法开始压缩：" + self.kernel.error())
            return
        session.set_level(spec["level"])
        if spec["volume"] > 0:
            session.set_volume(spec["volume"])
        session.set_format(spec["format"])

        progress = self.progress_dialog
        progress.open("正在压缩", session.cancel)
        self.pump_compress(session, target)

    def pump_compress(self, session, target):
        """把压缩推进到结束，中途每轮刷新一次进度框。

        ── 为什么用 step 轮转而不是让内核回调 ──
        内核的 step 是同步的「做一小段再返回」。这个循环因此既是驱动也是
        刷新点：每一轮读一次 done/total，把它写进对话框，再让窗口重画。
        回调式接口在单线程 ui 里反而要多一层跨线程投递。

        ── 为什么失败要弹框而不是只写状态栏 ──
        「压缩到 xxx.zip」是一键动作，做完不留主界面。状态栏在那个情况下
        根本没有人看见——用户看到的只有「点了没反应」。所以失败必须是一个
        需要关掉的框。

        ── 取消不是失败 ──
        用户按了右上角 × / 「取消」，意图就是「别压了」。那时弹一个
        「压缩失败」既是错的消息，也让他以为出了故障。取消要说的只有
        「已取消压缩」，并明确告诉他未完成的产物已经清掉——否则他看到
        目标目录里没有文件，会怀疑是「取消没生效」还是「程序坏了」。

        一键压缩做完不留主界面，所以这条提示必须是需要关掉的框；只在状态栏
        写一句的话那个场景里根本没人看见。未完成的产物由内核在取消时删掉
        （见 `CompressSession::Run` 末尾那一段），即使取消发生在编码器刚好
        干完的那一刻也一样。
        """
        progress = self.progress_dialog
        status, error = session.run(self.on_compress_progress)
        session.end()
        progress.close()
        if status == "ok":
            self.set_status("已压缩到 " + target)
            self.open_path(target)
        elif status == "canceled":
            self.set_status("已取消压缩")
            self.ensure_dialogs()
            self.message_dialog.open("已取消压缩\n未完成的文件已自动删除。")
        else:
            self.set_status("压缩失败：" + error)
            self.ensure_dialogs()
            self.message_dialog.open("压缩失败：\n" + error)

    def on_compress_progress(self, done, total, current):
        self.progress_dialog.update(done, total, current)

    def on_extract_progress(self, done, total, current):
        self.progress_dialog.update(done, total, current)

    def on_extract(self, event):
        if self.archive is None:
            self.set_status("请先打开一个压缩包")
            return
        if dialog_open(self):
            return
        self.ensure_dialogs()
        default_dir = os.path.dirname(self.archive_path)
        self.extract_dialog.open(default_dir, self.start_extract)

    def start_extract(self, target_dir):
        if not os.path.isdir(target_dir):
            os.makedirs(target_dir)
        progress = self.progress_dialog
        progress.open("正在解压", self.on_extract_cancel)
        status, error = self.archive.extract(target_dir, None, "",
                                            self.on_extract_progress)
        progress.close()
        if status == "ok":
            self.set_status("已解压到 " + target_dir)
        elif status == "canceled":
            self.set_status("已取消")
        elif status == "wrong_password":
            self.pending_extract_dir = target_dir
            self.ask_extract_password(target_dir)
        else:
            self.set_status("解压失败：" + error)

    def on_extract_cancel(self):
        # 已经在 extract 里等结果，取消只能标记——真正的取消由会话自己查。
        self.set_status("正在取消…")

    # ── 右键菜单的一键动作 ──

    def quick_zip(self, sources):
        """`-compress-zip`：直接压成 zip，不弹参数框。

        ── 为什么一键默认 ZIP 而不是 7z ──
        「压缩到 xxx.zip」这个菜单项本来就是给「发给人」用的，而 ZIP 是
        各地都打得开的格式。要 7z 就走「添加到压缩文件...」，那里可以选。
        """
        import src.launch as launch
        base_dir = launch.parent_dir(sources[0].replace("\\", "/"))
        if base_dir == "":
            base_dir = "."
        name = launch.compress_target_name(sources)
        target = os.path.join(base_dir, name + ".zip")
        target = unique_path(target)

        session = self.kernel.compress_begin(sources, target, "")
        if session is None:
            reason = self.kernel.error()
            self.set_status("无法开始压缩：" + reason)
            # 一键动作没有主界面可以看状态栏，只能弹框。
            self.ensure_dialogs()
            self.message_dialog.open("无法开始压缩：\n" + reason)
            return
        session.set_level(5)
        session.set_format("zip")
        self.ensure_dialogs()
        self.progress_dialog.open("正在压缩", session.cancel)
        self.pump_compress(session, target)

    def extract_here(self, archive_path):
        """`-extract-here`：解到包所在目录，不建子目录。"""
        import src.launch as launch
        target = launch.parent_dir(archive_path.replace("\\", "/"))
        if target == "":
            target = "."
        self.extract_into(archive_path, target)

    def extract_to_folder(self, archive_path):
        """`-extract-to-folder`：解到包旁边的同名子目录。"""
        import src.launch as launch
        parent = launch.parent_dir(archive_path.replace("\\", "/"))
        if parent == "":
            parent = "."
        folder = launch.extract_folder_name(archive_path)
        target = os.path.join(parent, folder)
        self.extract_into(archive_path, target)

    def extract_into(self, archive_path, target_dir):
        """打开包并解到 target_dir，带进度框。

        ── 为什么不复用 start_extract ──
        那个是从「已经打开的包」出发的（`self.archive` 一定在）。右键一键
        动作是先有路径、再开包，两者的前置状态不同。
        """
        if not self.open_path(archive_path):
            # `open_path` 已经把具体原因写进状态栏了（「打开失败：…」或
            # 「这不是压缩文件」）。一键动作没有主界面可看，所以把那一句
            # 原样放进框里，而不是只给一句笼统的「无法打开」。
            reason = self.status_text.text
            self.ensure_dialogs()
            self.message_dialog.open(reason + "\n" + archive_path)
            return
        if not os.path.isdir(target_dir):
            os.makedirs(target_dir)
        self.ensure_dialogs()
        progress = self.progress_dialog
        progress.open("正在解压", self.on_extract_cancel)
        status, error = self.archive.extract(target_dir, None, "",
                                            self.on_extract_progress)
        progress.close()
        if status == "ok":
            self.set_status("已解压到 " + target_dir)
        elif status == "canceled":
            self.set_status("已取消")
        elif status == "wrong_password":
            self.pending_extract_dir = target_dir
            self.ask_extract_password(target_dir)
        else:
            self.set_status("解压失败：" + error)
            # 一键解压同样没有主界面；失败必须能被看见。
            self.ensure_dialogs()
            self.message_dialog.open("解压失败：\n" + error)

    def ask_extract_password(self, target_dir):
        self.ensure_dialogs()
        self.pending_extract_dir = target_dir
        self.input_dialog.open("这个包需要密码", "", True,
                               self.on_extract_password_given)

    def on_extract_password_given(self, password):
        target_dir = self.pending_extract_dir
        if password == "":
            self.set_status("已取消（没有输入密码）")
            return
        progress = self.progress_dialog
        progress.open("正在解压", self.on_extract_cancel)
        status, error = self.archive.extract(target_dir, None, password,
                                            self.on_extract_progress)
        progress.close()
        if status == "ok":
            self.set_status("已解压到 " + target_dir)
        elif status == "wrong_password":
            self.set_status("密码错误，请重试")
        else:
            self.set_status("解压失败：" + error)

    # ── 其它 ──

    def set_status(self, text):
        self.status_text.text = text

    def shutdown(self):
        self.close_archive()
        self.kernel.close()

    def run(self):
        """显示主窗口并进入消息循环（浏览包、首页都是这条）。"""
        if not self.kernel.loaded:
            self.set_status("内核加载失败：" + self.kernel.last_error())
        # 外壳集成放到首帧之后，而不是 show() 之前。
        #
        # ── 为什么不能挡在 show() 前面 ──
        # 改前是每次启动全量重写 30 个注册表项，实测 ~950ms（每项都是
        # 「打开 + 写 + 关」再加一次 `SHChangeNotify`），而 UI 树 40ms 就
        # 绪。挡在 `show()` 前面时，用户看到的是「双击后桌面空白一秒多，
        # 窗口才出现」。
        #
        # 两道防线：`shellsetup.install` 改成先查后写（没变就不写），这里
        # 再把剩下的工作挪到首帧之后。实测冷启动到窗口出现 812ms → 321ms，
        # 且核对期间窗口能正常响应。
        self.win.after(0, self.install_shell_integration)
        # 主窗口活着的时候也要能接住别人转发来的右键请求。没有这一步，
        # 「爱压在跑」期间的右键全都写进了收件箱然后被遗忘——用户看到的是
        # 点了没反应（见 drain_forwarded 的注释）。
        self.win.after(FORWARD_POLL_MS, self.poll_inbox)
        self.win.show()

    def poll_inbox(self, event):
        """看有没有别的进程转发来的右键请求，有就执行，然后排下一轮。

        ── 为什么每轮都要重新 after ──
        `Window::after` 是一次性的，到点调完就没了。只在这里读一次的话，
        主窗口开着的第一个 200ms 之后再点右键又变成没反应。
        """
        drain_forwarded(self)
        self.win.after(FORWARD_POLL_MS, self.poll_inbox)

    def install_shell_integration(self, event):
        """每次启动注册一次右键菜单与文件关联。

        ── 为什么每次启动都注册，而不是只在安装时 ──
        用户可能把 exe 挪了位置（绿色版就是这样），注册表里那条命令行还指向
        旧路径。每次启动核对一遍，变了才重写，换来「挪完还能用」。

        ── 为什么失败只记状态栏 ──
        用户点的是「打开压缩文件」，不该因为写不了注册表（权限、别的程序
        占用）被拦下。真正的原因留在状态栏里，比弹一个框更好。
        """
        import sys
        import src.shellsetup as shellsetup
        exe = sys.executable()
        if exe == "":
            return
        errors = shellsetup.install(exe)
        if len(errors) > 0:
            self.set_status("右键菜单注册未完全成功：" + errors[0])


def export_format(archive_path):
    """导出成什么格式：跟原包一致。

    ── 为什么不是恒为 7z ──
    用户打开一个 zip、改了里面的东西，导出成 7z 会让「改完怎么打不开了」
    变成新问题（别的程序不认 7z）。保持原格式是唯一不需要解释的选择。
    """
    import src.launch as launch
    ext = launch.extension(archive_path)
    if ext == ".zip":
        return "zip"
    if ext == ".tar":
        return "tar"
    if ext == ".gz" or ext == ".tgz":
        return "tar.gz"
    # 其余（含 .7z 与不认识的）都按 7z——它是本程序的原生格式。
    return "7z"


def unique_path(path):
    """同名时让路成 `名字 (2).zip`，不覆盖已有的包。

    ── 为什么不用时间戳 ──
    `a (2).zip` 用户一眼看得出「这是第二个」，而 `a_20261202_153000.zip`
    在资源管理器里是一串看不出顺序的长名字。原版就是这么做的。
    """
    if not os.path.exists(path):
        return path
    import src.launch as launch
    stem = launch.file_stem(path)
    ext = launch.extension(path)
    parent = launch.parent_dir(path.replace("\\", "/"))
    counter = 2
    while counter < 1000:
        name = stem + " (" + str(counter) + ")" + ext
        candidate = os.path.join(parent, name)
        if not os.path.exists(candidate):
            return candidate
        counter = counter + 1
    return path


def perform_pending(app):
    """按启动动作执行一次，返回「之后要不要把主界面显示出来」。

    ── 为什么要返回这个 ──
    不是每个启动动作都该看见主界面。用户右键「解压到当前目录」要的是「解完」，
    不是「顺便打开一个文件浏览器」；右键一个 txt 选「用爱压打开」要的是
    「告诉我这不是压缩包」，更不该因此开一个窗口。早先所有路径都以
    `win.show()` 收尾，于是这些动作全都顺带弹出了主界面。

    判据是「这个动作做完之后，用户还有没有一个界面要操作」：

      | 动作 | 之后要不要主界面 |
      |---|---|
      | 打开一个包（双击/拖放/右键用爱压打开） | 要——他要浏览 |
      | 打不开（不是压缩文件） | 不要——只要那个提示 |
      | `-compress`（弹参数框） | 不要——框本身完成这次压缩 |
      | `-extract`（弹目录框） | 不要——框本身完成这次解压 |
      | `-compress-zip` / `-extract-here` / `-extract-to-folder` | 不要——一键完成 |
      判据里没有「出错」这一栏：出错一律只弹提示，不要主界面。

    ── 为什么两个「弹框」动作也不要主界面 ──
    用户右键点「添加到压缩文件...」，意图是「让我选参数」，不是「打开爱压」。
    主窗口这时只会成为一个挡在参数框旁边、与本次操作无关的窗口，用户还得
    先关掉它。弹框自己是独立窗口、有自己的消息循环宿主（见 main 末尾的
    `show_hidden`），完全不需要主界面陪着。

    想看包里的内容，用户会在右键里点「用爱压打开...」——那是唯一该给主界面
    的入口。

    ── 为什么五个动作要分开处理 ──
    它们对「要不要弹框」的判断完全不同：
      - `-compress-zip` 是「一键」，直接压、不弹参数框
      - `-compress` 要弹参数框（用户可能想改格式/密码）
      - `-extract-here` / `-extract-to-folder` 也是「一键」，直接解
      - `-extract` 要弹目标目录框

    把它们合成一个「先开对话框再说」会让一键动作变成两步。
    """
    import src.launch as launch
    action = app.pending_action
    paths = app.pending_paths
    explicit = app.pending_explicit

    # ── 什么都没给：正常开首页 ──
    #
    # 双击图标、开始菜单启动都走这条。它要的是主界面，而不是「没有任何动作
    # 所以关掉」——后者会让程序双击后毫无反应地退出。
    if action == "" and len(paths) == 0:
        return True

    # ── 没有显式开关：先当「打开这个包看看」 ──
    #
    # 双击 a.zip、「打开方式」选 AiZip、把包拖到 exe 图标上、右键「用爱压
    # 打开...」——这些都只传路径，不带开关。它们的意思是「给我看里面的
    # 东西」，不是「现在解压」。
    #
    # ── 不看后缀，按内容判断 ──
    # 用户要的是「不管文件关联没关联、后缀对不对，都先自己认一遍」。内核本来
    # 就会把所有 handler 试一遍（`aizip_open` 的候选表），所以这里直接交给它：
    # 一个改过名的 zip、一个没有扩展名的 7z 都能正常打开。
    #
    # 认不出来就明确告诉用户「这不是压缩文件」，而不是猜一个动作。先前的写法
    # 是「后缀不像压缩包就去压缩它」，那会让用户点「用爱压打开」一个 txt 时
    # 凭空弹出压缩对话框——动作与他的意图完全不符。
    if not explicit:
        if app.open_path(paths[0]):
            return True
        app.ensure_dialogs()
        app.message_dialog.open("这不是压缩文件：\n" + paths[0])
        return False

    if action == "":
        return False
    if action == launch.ACTION_COMPRESS:
        sources = app.usable_sources(paths)
        if len(sources) == 0:
            app.ensure_dialogs()
            app.message_dialog.open("找不到要压缩的文件")
            return False
        # ── 只弹参数框，不露主窗口 ──
        #
        # 右键「添加到压缩文件...」的意图是「让我选参数」，不是「打开爱压」。
        # 返回 True 会让主界面跟着出现：用户在资源管理器里点一下，屏幕上却
        # 冒出一个和这次操作无关的浏览器窗口，还得先关掉它。
        #
        # 参数框自己就是一个完整窗口，能独立跑消息循环（见 main 末尾的
        # `dialog_open` 分支），所以这里返回 False 就够了。
        app.begin_compress(sources)
        return False

    if action == launch.ACTION_QUICK_ZIP:
        sources = app.usable_sources(paths)
        if len(sources) == 0:
            app.ensure_dialogs()
            app.message_dialog.open("找不到要压缩的文件")
            return False
        app.quick_zip(sources)
        return False

    if len(paths) == 0:
        app.ensure_dialogs()
        app.message_dialog.open("没有指定压缩包")
        return False

    if action == launch.ACTION_EXTRACT_HERE:
        app.extract_here(paths[0])
        return False
    if action == launch.ACTION_EXTRACT_TO_FOLDER:
        app.extract_to_folder(paths[0])
        return False
    # `-extract`：只弹目标目录框，不露主窗口。
    #
    # 用户的意图是「把它解到我要的地方」，选目录这件事由那个框自己完成。
    # 早先这里返回 True，于是「解压到...」会先弹出一个主界面（还停在一个
    # 空白的「拖放压缩包到这里」首页上），用户得先关掉它才看得见目录框。
    #
    # 解完之后是否要看内容，是用户下一步的事——他可以从菜单再点
    # 「用爱压打开...」，那条路（`not explicit` 分支）才该给主窗口。
    if app.open_path(paths[0]):
        app.on_extract(None)
    return False


def drain_forwarded(app):
    """主窗口活着时收下别的进程转发来的右键请求。

    ── 为什么必须有这一步 ──
    右键菜单每次都启动一个新进程。第二个进程抢不到单实例锁，就把「动作 +
    路径」写进收件箱然后退出。这个收件箱**只在启动阶段被读过一次**，所以
    主窗口开着的时候用户再点右键，请求就永远躺在那里——表现正是用户报的
    「点了爱压压缩没反应」。

    所以主窗口在消息循环里周期性读它：有新请求就按启动时同一套分流执行。

    ── 为什么不能让第二个进程直接干活 ──
    它没有窗口，而一键动作要进度框才看得出在做事；更要紧的是「单实例」
    的意义就是同一时刻只有一个进程在写注册表、改文件。

    ── 为什么模块级函数 ──
    `AiZipApp` 的类体成员数顶到 VM 的 64 槽上限了（见 `dialog_open` 的
    说明）。这里只读几个字段、转调已有方法，放外面没有代价。
    """
    import src.instance as instance
    import src.launch as launch

    batch = instance.drain()
    if len(batch) == 0:
        return
    action, paths, explicit = instance.merge(batch)
    if len(paths) == 0:
        return
    # 收件箱里可能攒了好几条（用户连点几下）。合并后按启动那条路走一遍。
    app.pending_action = action
    app.pending_paths = paths
    app.pending_explicit = explicit
    # 主窗口本来就在显示，这里只用它的分流结果执行动作，不再动可见性。
    perform_pending(app)


def main():
    """入口：单实例 → 收集 → 按动作分发 → 开窗。

    ── 顺序为什么不能变 ──
    先判单实例，后建窗口。反过来的症状是「右键选中十个文件，屏幕闪十个
    窗口再关掉九个」——每个后继进程都建了一遍视图树。
    """
    import sys
    import src.instance as instance
    import src.launch as launch

    args = sys.argv()
    action, paths, explicit = launch.parse_args(args)

    # ── 卸载是唯一个不开窗口的动作 ──
    #
    # 必须在单实例与建窗口之前分流：卸载要在资源管理器加载着我们的
    # shell 菜单项、甚至已有一个 AiZip 窗口开着的时候也能跑，抢锁或建
    # 窗口都会让它失败或闪一下。它也不该被转发给已运行的那个进程——
    # 那会把「正在浏览的窗口」关掉，用户根本没说要关。
    if action == launch.ACTION_UNINSTALL:
        import src.shellsetup as shellsetup
        errors = shellsetup.uninstall()
        if len(errors) > 0:
            # 走标准错误流：卸载器读得到，用户也能在命令行里看见。
            # 本语言没有 `sys.exit`，用 `return` 结束进程即可——退出码
            # 不重要，安装器看的是注册表真的清干净了没有。
            print("uninstall: " + errors[0])
        return

    # ── 静默安装的注册动作 ──
    #
    # 与卸载对称：只写注册表，不建窗口、不抢单实例锁。安装器在无人值守的
    # 机器上用它，所以必须能在没有桌面交互的情况下跑完就退出。
    if action == launch.ACTION_INSTALL_INTEGRATION:
        import src.shellsetup as shellsetup
        import sys
        errors = shellsetup.install(sys.executable())
        if len(errors) > 0:
            print("install-integration: " + errors[0])
        return

    if not instance.claim():
        # 已经有人在跑：把请求交过去，本进程直接退出。
        instance.forward(action, paths, explicit)
        return

    # 我是收集者：等一小会儿把同批进程收齐，合并路径。
    import time
    start = time.monotonic()
    collected = []
    while True:
        time.sleep(0.15)
        batch = instance.drain()
        for request in batch:
            collected.append(request)
        if len(batch) == 0:
            break
        if time.monotonic() - start > 2.0:
            break
    if len(collected) > 0:
        merged_action, merged_paths, merged_explicit = instance.merge(collected)
        if len(paths) == 0:
            action = merged_action
            paths = merged_paths
            explicit = merged_explicit
        else:
            for item in merged_paths:
                paths.append(item)

    # 收集结束立刻释放：对话框开着时再右键，新进程能独立开一个操作。
    instance.release()

    app = AiZipApp()
    app.pending_action = action
    app.pending_paths = paths
    # ── 「显式写了开关」与「按后缀推断出来」必须分开 ──
    #
    # 双击 a.zip 时 shell 只传路径，推断出的 `-extract` 意思是「打开看看」；
    # 而真的写着 `-extract` 是「现在问我解到哪」。两者的界面后果完全不同，
    # 混成一条的 symptom 是「双击压缩包反而弹出解压对话框」。
    app.pending_explicit = explicit

    # ── 先建窗口，但不显示 ──
    #
    # `perform_pending` 里要跑动作（可能弹进度框），而进度框要能刷新就得有
    # 消息循环——循环必须挂在某个窗口上。这里建好但不显示，做完动作再决定
    # 要不要它出现。
    #
    # 早先是「先 show() 再做事」，于是每个动作都必定先露出主界面。右键解压
    # 一个文件，用户看到主窗口闪一下、再弹出解压结果——他点的是解压，不是
    # 打开浏览器。
    app.win.create_hidden()
    wants_main = perform_pending(app)

    if wants_main:
        # 用户接下来要操作主界面（浏览包 / 填参数框）。
        app.win.reveal()
        app.run()
        return

    # ── 一次性动作：只留着弹窗，主界面不出现 ──
    #
    # 走到这里的三种情况：动作已经完成（一键压缩/解压）、只是弹了个提示
    # （不是压缩文件）、或者什么都不用做。
    #
    # 若此刻有弹窗挂着（提示框），必须让它继续可响应——`show_hidden` 跑同
    # 一条消息循环，只是主窗口不显示。
    #
    # ── 循环怎么退出 ──
    # 这里不能指望「弹窗关掉之后循环自然结束」：弹窗不是锚点，隐藏的主窗
    # 才是，它不销毁循环就不退。所以把「一次性动作 + 谁在跑」记进 RUN_STATE，
    # 由 `hide_dialog` 在最后一个弹窗关掉之后排一轮 `close_oneshot_when_idle`
    # 去关主窗（见那里的注释）。
    RUN_STATE["oneshot"] = True
    RUN_STATE["app"] = app
    if dialog_open(app):
        app.win.show_hidden()
    else:
        RUN_STATE["app"] = None
        app.win.close()
