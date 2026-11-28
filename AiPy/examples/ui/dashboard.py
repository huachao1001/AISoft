# `ui` 的完整示例：界面在 `assets/dashboard.xml`，行为在脚本里。
#
# ── 这个文件要证明的三件事 ──
#
# 1. **布局来自资源**：`ui.load("dashboard")` 从产物里取出 XML 解析成 View
#    树。改布局不需要碰 C++——XML 在打包期编成资源，运行时才解析。
# 2. **XML 只管结构与外观**：回调在这一侧按 id 找回控件再赋值（`on_click`）。
#    XML 里塞不进函数，硬加「事件名 → 函数名」的映射等于发明一门只有半截
#    能力的语言。
# 3. **重量级外观可以交给脚本**：`chip` 那块由 `on_paint` 自己画，XML 只给
#    尺寸与位置。
#
# ── 标题栏用系统的 ──
#
# 这份示例**不**自拼标题栏，所以窗口顶部就是 Windows 自己的 caption：最大化
# 按钮悬停弹贴靠浮层、双击标题栏最大化、右键弹系统菜单，全部由系统提供。
#
# 想看自绘标题栏：同目录的 `titlebar.py` + `assets/titlebar.xml`。那份配
# `win.system_frame = False`，把 caption 那一条让出来自己画。
#
# 两者不能并存，原因是贴靠浮层：它要求**客户区顶边就是窗口顶边**。留着系统
# caption 时，自绘按钮所在的客户区在它下面，Windows 不会为客户区里的
# `HTMAXBUTTON` 开浮层。实测过 `DwmExtendFrameIntoClientArea`、伪造
# `WM_GETTITLEBARINFOEX`、把按钮挪到客户区不同高度，全部无效；只有让 caption
# 带消失才行（详见 AGENTS.md）。
#
# ── 为什么只有这一份 XML 示例 ──
#
# 早先这里有两份几乎一样的（`main.xml` 与 `dashboard.xml`），内容九成重复。
# 两份同质的示例不会多教一件事，只会让「改哪一个」变成一个问题——而活在
# 仓库里的重复文件，最后总有一份先过期。所以合成一份：保留这份更完整的，
# 把 `main.xml` 独有的演示（文本节点长文案、Android 标签与 camelCase 属性
# 都是别名、带底色的按钮）并了进来，见 `assets/dashboard.xml` 的注释。
#
# ── 这个窗口会一直开着 ──
#
# 它不自己关。`show()` 阻塞在消息循环里，直到用户点 × 或 Alt+F4——这才是
# 「一个窗口」该有的行为。曾经为了能让自动化测试跑完，这里写过
# `win.after(2000, ...)` 自己关窗，结果是手工双击时窗口闪一下就没了。
# 测试改用「跑一会儿仍在运行」来判断，见 `tests/libs/libtest.py` 的
# `run_briefly`。
import ui

win = ui.window("属性驱动的窗口")
win.width = 720
win.height = 480

root = ui.load("dashboard")

# 按 id 找回控件（深度优先，找不到返回 None）。
# XML 里塞不进函数，所以「哪个控件配哪个回调」只能在这一侧写。
field = root.find("field")
status = root.find("status")
heading = root.find("heading")
action = root.find("action")
chip = root.find("chip")


def on_click(ev):
    status.text = "点击位置 " + str(ev[0]) + ", " + str(ev[1])
    heading.text = "你输入的是：" + field.text


action.on_click = on_click
# ── 自定义绘制：不写 C++ 也能有新外观 ──
#
# `p.width` / `p.height` 是「正在画的这块有多大」，坐标原点在本视图左上角。
# 不要用 `v.bounds` 再相减：那要靠一个全局变量记住「当前画的是谁」，而它在
# 回调之外就过期了。
def paint_chip(p):
    p.fill_round_rect(0, 0, p.width, p.height, 8, "#E3F2FD")
    p.ellipse(12, 12, 16, 16, "#1E88E5")
    p.text("这段是 on_paint 画的", 40, 0, p.width - 48, p.height, 14, "#1E88E5")


chip.on_paint = paint_chip

win.set_content(root)

# 打印证据：布局真的从资源里加载出来了。
#
# 必须在 show() **之前**打——show() 阻塞在消息循环里，窗口开着时它不返回，
# 而测试正是要在那个时刻读到这些行。
print("loaded:" + root.kind)
print("field:" + field.text)
# 这份示例用系统标题栏：`system_frame` 保持默认的 True。
print("system_frame:" + str(win.system_frame))
# 内容区铺满了客户区宽度——weight / padding 真的生效了。
# 必须先 `layout()` 一次，否则 bounds 全是 0（没有排布过）。
win.layout()
body = root.find("body")
print("body_width:" + str(body.bounds[2] - body.bounds[0]))
print("body_kind:" + body.kind)

# 最后一句进消息循环。返回时用户已经把窗口关掉了。
print("show:" + str(win.show()))
print("closed")
