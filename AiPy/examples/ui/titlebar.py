# `ui` 示例：自己拼的标题栏 + 三种图标来源。
#
# ── 这个例子要证明什么 ──
#
# 1. **「无标题栏」不等于「无边框」**。`win.system_frame = False` 只把系统
#    标题栏那一条还给客户区，`WS_CAPTION | WS_THICKFRAME` 一个字都没删。
#    所以投影、圆角、贴边吸附、八向缩放全都在——拖到屏幕边缘、拉右下角都能
#    验证。真无边框是另一个开关（`win.edgeless = True`），那是全屏/启动画面
#    才需要的东西。
#
# 2. **标题栏是你在 XML 里拼的，库不提供这种控件**。`assets/titlebar.xml`
#    里那条 bar 就是一个 `dragable="true"` 的横排容器 + 三个带 `role` 的
#    按钮。改配色、换顺序、把标题换成搜索框，全都只是改 XML——不需要任何
#    「标题栏 API」。
#
#    `role` 顺带把外观补齐了（图标来自系统图标字体），所以那三行**一个
#    字符都没写**。这是「不用自己画系统按钮」的地方，不是「不用自己拼布局」。
#
# 3. **图标三种来源共用一个属性**：系统字形（`minimize` / `settings`）、
#    SVG（`logo.svg`）、位图（`logo.png`，这个例子没有放，但写法一样）。
#
# 4. **属性驱动能改到任何一个视图**：下面把关闭按钮改成红底，证明它就是
#    一个普通按钮。
#
# ── 窗口一直开着 ──
#
# 不写 `after()` 自退出。用户关掉它之前它就该一直开着，所以测试用
# 「跑一会儿仍在运行」来判断（`stays_open=True`）。
#
# ── 为什么窗口与控件都当字段 ──
#
# 这段脚本的四件事是**依次落到同一个窗口上**的：建窗口 → 装内容 → 打证据
# → 进消息循环。把它们拆成方法之后，`self.win` / `self.root` 是那条「同一个
# 窗口」的线索；每个方法只负责一个阶段，读的人不必在 69 行里找「哪几行是
# 配置、哪一行才开始跑」。
#
# 证据必须打在 `show()` 之前：它阻塞在消息循环里，写在后面就永远看不到输出
# ——而测试要判断的正是「窗口开着那一刻的状态」。
import ui


class TitlebarDemo:
    def __init__(self, title):
        self.win = None
        self.root = None
        self.bar = None
        self.close = None
        self.title = title

    def build(self):
        self.win = ui.window(self.title)
        self.win.width = 720
        self.win.height = 520
        # 只隐藏标题栏，不动边框。这一句可以在 show() 之前或之后写，效果一样
        # ——窗口已建好时它会重算样式并重发 WM_NCCALCSIZE。
        self.win.system_frame = False
        # 窗口图标（任务栏 / Alt+Tab）。SVG 也能当窗口图标：后端先把它渲成
        # 位图。
        self.win.icon = ui.icon("logo.svg")

    def wire(self):
        self.root = ui.load("titlebar")
        # 按 id 找回控件。XML 里塞不进函数，所以「哪个控件配哪个回调」在
        # 这一侧写。
        self.bar = self.root.find("bar")
        self.close = self.root.find("close")

    def evidence(self):
        # 打印证据（必须在 show() 之前——show() 阻塞在消息循环里）。
        print("bar_dragable:" + str(self.bar.dragable))
        print("bar_kind:" + self.bar.kind)
        print("close_role:" + str(self.close.role))
        print("close_icon:" + self.close.icon.source)
        print("close_placement:" + self.close.icon_placement)
        # 关闭按钮**平时是透明的**：底色由 role 补成 kNoColor，只有鼠标移上去
        # 才会出现红底（#C42B1C）与白色图标。这条是「对齐系统」的判据——系统
        # 的关闭按钮也不会一直挂在红色上。
        #
        # 早先这里有两行 `close.background = "#E81123"`，为了演示「它就是个
        # 普通按钮」，代价是关闭按钮**永远红着**，与系统完全不一样。演示
        # 「属性驱动」不需要靠违反系统外观来做。
        print("close_bg:" + self.close.background)
        print("close_ink:" + self.close.ink)
        print("icon_source:" + ui.icon("logo.svg").source)
        print("glyph_source:" + ui.icon("close").source)
        print("icon_count:" + str(len(ui.icons())))
        print("system_frame:" + str(self.win.system_frame))

    def run(self):
        self.build()
        self.wire()
        self.evidence()
        self.win.set_content(self.root)
        print("show:" + str(self.win.show()))
        print("closed")


TitlebarDemo("自定义标题栏").run()
