"""运行时：启动、关闭、收件箱轮询、系统集成。

── 为什么单独一个模块 ──
这几件事决定「进程什么时候活着、什么时候退出」，与界面内容无关。它们是
一次性动作那条路（右键菜单起的进程）能正确退出的全部依据。
"""

import ui
import os.path

import src.ui.shared as shared
from src.system.startup import drain_forwarded, export_format, perform_pending, unique_path

class RuntimeMixin:
    """见模块说明。方法由 `AiZipApp` 多继承组合。"""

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
        self.win.after(shared.FORWARD_POLL_MS, self.poll_inbox)
        self.win.show()

    def poll_inbox(self, event):
        """看有没有别的进程转发来的右键请求，有就执行，然后排下一轮。

        ── 为什么每轮都要重新 after ──
        `Window::after` 是一次性的，到点调完就没了。只在这里读一次的话，
        主窗口开着的第一个 200ms 之后再点右键又变成没反应。
        """
        drain_forwarded(self)
        self.win.after(shared.FORWARD_POLL_MS, self.poll_inbox)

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
        import src.system.shellsetup as shellsetup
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
    import src.core.launch as launch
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
    import src.core.launch as launch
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
    import src.core.launch as launch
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
        # `shared.dialog_open` 分支），所以这里返回 False 就够了。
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
    import src.system.instance as instance
    import src.core.launch as launch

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
