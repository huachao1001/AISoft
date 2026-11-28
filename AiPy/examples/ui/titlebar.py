# `ui` 示例：自定义标题栏 + 三种图标来源。
#
# ── 这个例子要证明什么 ──
#
# 1. **「无标题栏」不等于「无边框」**。`win.system_frame = False` 只把系统
#    标题栏那一条还给客户区，`WS_CAPTION | WS_THICKFRAME` 一个字都没删。
#    所以投影、圆角、贴边吸附、八向缩放全都在——拖到屏幕边缘、拉右下角都能
#    验证。真无边框是另一个开关（`win.edgeless = True`），那是全屏/启动画面
#    才需要的东西。
#
# 2. **`ui.title_bar()` 只是省掉八行样板**。它造出来就是一个普通 GroupView：
#    照样 `find("__tb_close")` 拿按钮、`add()` 塞东西。这里在构造后改了关闭
#    按钮的底色，证明它不是黑盒。
#
# 3. **图标三种来源共用一个属性**：系统字形（`close` / `settings` / `search`）、
#    SVG（`logo.svg`）、位图（`logo.png`，这个例子没有放，但写法一样）。
#
# ── 窗口一直开着 ──
#
# 不写 `after()` 自退出。用户关掉它之前它就该一直开着，所以测试用
# 「跑一会儿仍在运行」来判断（`stays_open=True`）。
import ui

win = ui.window("自定义标题栏")
win.width = 720
win.height = 520
# 只隐藏标题栏，不动边框。这一句可以在 show() 之前或之后写，效果一样——
# 窗口已建好时它会重算样式并重发 WM_NCCALCSIZE。
win.system_frame = False

# 窗口图标（任务栏 / Alt+Tab）。SVG 也能当窗口图标：后端先把它渲成位图。
win.icon = ui.icon("logo.svg")

root = ui.load("titlebar")

# XML 里那个 <TitleBar> 已经是一份现成的标题栏（标题、三个系统按钮、可拖动）。
bar = root.find("bar")

# 证明它不是黑盒：找回关闭按钮改外观。
close = bar.find("__tb_close")
close.foreground = "#FFFFFF"
close.background = "#E81123"

# 标题栏左侧的应用图标也走同一个 Icon。
bar.title_icon = ui.icon("logo.svg")

# 打印证据（必须在 show() 之前——show() 阻塞在消息循环里）。
print("bar_kind:" + bar.kind)
print("bar_title:" + bar.title)
print("bar_dragable:" + str(bar.dragable))
print("close_role:" + str(close.role))
print("icon_source:" + ui.icon("logo.svg").source)
print("glyph_source:" + ui.icon("close").source)
print("icon_count:" + str(len(ui.icons())))
print("system_frame:" + str(win.system_frame))

win.set_content(root)
print("show:" + str(win.show()))
print("closed")
