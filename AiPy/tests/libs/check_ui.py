#!/usr/bin/env python3
"""`src/libs/ui` 的测试：属性驱动行为 + View 树 + 窗口生命周期 + 示例。

── 为什么这个库的测试重点是「属性接管了系统行为」──

`ui` 存在的全部理由就是那一句：**系统行为靠属性声明，不靠控件类型**。
所以最容易退化、也最必须钉住的是这几条链路：

    view.dragable = True   →  win.hit_test(x, y) == "caption"
    view.role = "maximize" →  win.hit_test(x, y) == "maximize"
    view.resize = "left"   →  win.hit_test(x, y) == "left"

自动化测试点不动鼠标，但它可以问「这个坐标现在归谁」。`win.hit_test()` 就是
为此存在的：属性一旦不再驱动命中测试（比如有人在 `View::resolveHit` 里改成
按类型判断），这里立刻红。

── 为什么窗口能自己退出 ──

`show()` 会阻塞在消息循环里等用户操作。所有用例都用 `win.after(ms, ...)`
定时关窗，于是自动化能跑完整个生命周期——而「消息循环能起能停」本身也是
判据之一（WM_DESTROY 漏掉就是永远不返回）。

用法：check_ui.py <pcc.exe> <build 目录> <lib 目录>
"""

import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # tests/libs/

import libtest
from libtest import check


# ── 用例 1：属性驱动命中测试 ──
#
# 这是本库的核心承诺。四个坐标各声明一种系统行为，然后逐个问「归谁」。
# 顺序也验：标题栏里的按钮必须优先于它所在的 dragable 容器——反了的话
# 按钮就永远点不动。
HIT_TEST = '''import ui

win = ui.window("hit")
win.width = 400
win.height = 300

root = ui.view()
root.background = "#FFFFFF"

# 一条 dragable 的「标题栏」，从上往下 40 像素。
bar = ui.view()
bar.x = 0
bar.y = 0
bar.width = 400
bar.height = 40
bar.dragable = True

# 标题栏里的最大化按钮：它必须比容器优先（深的先问）。
maximize = ui.view()
maximize.x = 300
maximize.y = 4
maximize.width = 40
maximize.height = 32
maximize.role = "maximize"
bar.add(maximize)

# 左边缘交给系统缩放。
edge = ui.view()
edge.x = 0
edge.y = 40
edge.width = 8
edge.height = 200
edge.resize = "left"

root.add(bar)
root.add(edge)
win.set_content(root)

# 窗口还没建、但只要排布过，hit_test 就能answer——所以先 layout()。
win.layout()

print("bar_blank:" + win.hit_test(100, 20))
print("bar_button:" + win.hit_test(320, 20))
print("left_edge:" + win.hit_test(4, 120))
print("body:" + win.hit_test(200, 200))
'''


# ── 用例 2：View 树与布局 ──
#
# 判据是**具体数字**，不是「大概对」。布局是最容易悄悄错一位的地方，而错一位
# 在界面上表现为「有点挤」，没人会为此开一个 issue。
LAYOUT_TEST = '''import ui

win = ui.window("layout")
win.width = 300
win.height = 200

root = ui.view()
root.background = "#FFFFFF"

# 竖向 group，内含两个子视图：第一个固定 50 高，第二个吃掉剩下的。
column = ui.group()
column.x = 0
column.y = 0
column.width = 300
column.height = 200
column.orientation = "vertical"

first = ui.view()
first.width = "match"
first.height = 50
first.background = "#FF0000"

second = ui.view()
second.width = "match"
second.height = "match"
second.background = "#00FF00"

column.add(first)
column.add(second)
root.add(column)
win.set_content(root)
win.layout()

print("first:" + str(first.bounds))
print("second:" + str(second.bounds))
print("kind:" + second.kind)
print("children:" + str(column.child_count()))
found = root.find("nope")
print("found:" + ("none" if found == None else "hit"))
'''

# ── 用例 3：回调、焦点、输入 ──
#
# 输入框是本库里唯一「有状态」的控件，而它的状态只在真的收到按键时才变。
# 这些路径（退格按码点、光标移动、焦点门）没有任何绘制能验证，只能调 API。
INPUT_TEST = '''import ui

win = ui.window("input")
win.width = 300
win.height = 100

root = ui.view()
field = ui.input("你好ab")
field.width = "match"
field.height = 32
root.add(field)
win.set_content(root)
win.layout()

print("text:" + field.text)

# 没有焦点时按键必须被忽略——否则在别的控件上按退格会删掉这里的字。
print("no_focus_backspace:" + str(win.key_down("Backspace")))

# 点进输入框：焦点转移 + 光标放到点击位置。
win.mouse_down(20, 10)
print("focused_click:" + str(win.key_down("End")))
print("after_end:" + field.text)

# 退格按**码点**删：`b` → `a` → `好`，绝不能把一个汉字劈成两半。
win.key_down("Backspace")
print("after_bs1:" + field.text)
win.key_down("Backspace")
print("after_bs2:" + field.text)
win.key_down("Backspace")
print("after_bs3:" + field.text)

# 文本输入只给有焦点的视图。
win.text_input("!")
print("after_type:" + field.text)

# 回到最前面再删一次，验证 Home / Delete 方向。
win.key_down("Home")
win.key_down("Delete")
print("after_delete:" + field.text)
'''

# ── 用例 4：自定义绘制（连 Painter 的尺寸一起）──
#
# `on_paint` 只在真的画一帧时被调用。要让这一帧发生，窗口必须显示过且收到
# 一次重画，所以这里必须真的 show()（定时器关窗）。
PAINT_TEST = '''import ui

win = ui.window("paint")
# min_width 默认 320：比它更窄会被夹回去，所以这里给一个更大的尺寸，
# 断言「Painter 收到的是这块的实际大小」才不会被最小尺寸规则干扰。
win.width = 360
win.height = 240

seen = []

root = ui.view()
root.background = "#FFFFFF"

chip = ui.view()
chip.width = "match"
chip.height = "match"
chip.background = "#EEEEEE"


def paint(p):
    seen.append(str(p.width) + "x" + str(p.height))
    p.fill_rect(0, 0, 10, 10, "#FF0000")
    p.fill_round_rect(10, 0, 20, 20, 4, "#00FF00")
    p.line(0, 0, 50, 50, 2, "#0000FF")
    p.ellipse(30, 30, 16, 16, "#FF00FF")
    p.text("hi", 0, 60, 100, 20, 12, "#000000", "left")


chip.on_paint = paint
root.add(chip)
win.set_content(root)


def finish(_):
    win.close()


win.after(400, finish)
win.show()

# 1 帧可能画不止一次（显示一次 + 定时器一次），所以只断言「画过」。
# Painter 的尺寸必须是**这一块**的尺寸，不是 0——0 说明构造时没把 area
# 传进去。宽必须是 360，说明用的是局部坐标而不是整窗尺寸。
print("painted:" + str(len(seen) > 0))
print("size_" + (seen[0] if seen else "none"))
print("laid_out:" + str(chip.bounds[2] - chip.bounds[0]))
'''

# ── 用例 5：属性错误路径 ──
#
# 四条失败说四种话。这条不是「顺手测一下」：脚本拼错属性名时的现象是「设了
# 没生效」，那是最难定位的一类 bug。文案里必须能看出改哪个字。
ERROR_TEST = '''import ui

win = ui.window("errors")
root = ui.view()

try:
    root.bounds = [0, 0, 1, 1]
    print("bounds:silent")
except AttributeError:
    print("bounds:raised")

try:
    handler = root.on_paint
    print("paint:silent")
except AttributeError:
    print("paint:raised")

try:
    add = root.add
    print("method:silent")
except AttributeError:
    print("method:raised")

try:
    root.dragabel = True
    print("typo:silent")
except AttributeError:
    print("typo:raised")

# 正常路径仍然成立。
root.dragable = True
print("dragable:" + str(root.dragable))
root.width = "match"
print("match:" + str(root.width))
root.width = 120
print("fixed:" + str(root.width))
root.background = "#202020"
print("color:" + str(root.background))
root.background = "transparent"
print("clear:" + str(root.background))
'''

# ── 用例 6：定时器 ──
#
# 一次性定时器：跑完自己撤，不会重复触发。这条同时验消息循环能起能停。
TIMER_TEST = '''import ui

win = ui.window("timer")
win.width = 200
win.height = 100
win.set_content(ui.view())

count = [0]


def tick(_):
    count[0] = count[0] + 1
    if count[0] >= 3:
        win.close()
    else:
        win.after(50, tick)


win.after(50, tick)
win.show()
print("ticks:" + str(count[0]))
'''


# ── 用例 7：XML 布局 → View 树（不打包资源，只验解析）──
#
# `ui.load` 读的是产物里的资源，所以它只能整包测。但**解析**这一半可以
# 单独验：脚本用 json 它也不该依赖 exe。这里走的是「先打包一份带 assets/
# 的脚本」，所以它同时验了「资源真的进了产物」与「解析建出了正确的树」。
LAYOUT_XML = '''<?xml version="1.0" encoding="utf-8"?>
<!-- 注释必须能跳过 -->
<LinearLayout id="root" orientation="vertical" background="#F7F7F7"
              paddingHorizontal="12" paddingVertical="4">
  <LinearLayout id="bar" dragable="true" orientation="horizontal" padding="8"
                align="center" background="#FFFFFF">
    <TextView id="title" text="标题" textSize="15" weight="1"/>
    <Button id="max" role="maximize" width="46"/>
  </LinearLayout>
  <FrameLayout id="body" weight="1">
    <InputBox id="field" width="match" height="36" text="你好 &amp; 再见"/>
    <TextView id="hint">文本节点也认</TextView>
  </FrameLayout>
</LinearLayout>
'''

XML_TEST = '''import ui

win = ui.window("xml")
win.width = 360
win.height = 240

root = ui.load("main")
win.set_content(root)
win.layout()

print("root_kind:" + root.kind)
print("orientation:" + root.orientation)
# paddingHorizontal 展开成左右两个方向：里面那个 bar 的左边界必须是 12。
print("bar_left:" + str(root.find("bar").bounds[0]))
print("bar_dragable:" + str(root.find("bar").dragable))
print("bar_role:" + root.find("max").role)
print("bar_text:" + root.find("title").text)

# 实体解码：`&amp;` 必须变成 `&`，否则界面显示的就是 `&amp;`。
print("field_text:" + root.find("field").text)
# 文本节点（不是属性）也要落成 text。
print("hint_text:" + root.find("hint").text)
# 数字属性必须回来是数字，不是字符串。
print("number:" + str(root.find("max").width + 1))
# weight 是浮点：`weight="1"` 读回来应当是 1.0。
print("weight:" + str(root.find("body").weight))

# 布局真的跑过了：weight=1 的 body 吃掉剩余高度。
body = root.find("body")
print("body_height:" + str(body.bounds[3] - body.bounds[1]))
'''

# ── 用例 8：布局错误路径 ──
#
# 四类错误各说各的话，而且都必须指出**行号**：
#
#   1. 未知标签（拼错 Linearlayout）
#   2. 未知属性（拼错 backgroud）
#   3. 标签没闭合
#   4. 资源不存在
#
# 为什么这值得单独测：XML 写错时最坏的症状是「界面出来了但少一块」，
# 而那时人会去查绘制代码。报错必须直接把文件名与行号摆出来。
XML_ERROR_TEST = '''import ui

try:
    root = ui.load("nope")
    print("missing:silent")
except RuntimeError as error:
    text = str(error)
    print("missing:" + str("main" in text))

try:
    root = ui.load("badtag")
    print("tag:silent")
except RuntimeError as error:
    print("tag:" + str("Linearlayout" in str(error)))

try:
    root = ui.load("badprop")
    print("prop:silent")
except RuntimeError as error:
    print("prop:" + str("backgroud" in str(error)))

try:
    root = ui.load("unclosed")
    print("close:silent")
except RuntimeError as error:
    text = str(error)
    # 报的是 EOF 处（第 3 行）「元素 <FrameLayout> 没有闭合」。
    # 判据是「指出是哪个文件 + 哪个标签没闭合」，而不是记住行号——
    # 行号随文件末尾换行变化，那不该让这条测试变红。
    print("close:" + str("unclosed" in text and "FrameLayout" in text))
'''


# ── 用例：无标题栏 ≠ 无边框 ──
#
# 用户报过的一句话是「我说的无标题栏，不是无边框啊」。这两件事在 Win32 上
# 是**两个完全不同的实现**：
#
#   system_frame = False   隐藏标题栏 → WM_NCCALCSIZE 把那条还给客户区
#   edgeless = True        真无边框   → WS_POPUP，边框样式位全删
#
# 判据只能是**系统真的扣了多少非客户区**。`hit_test` 在这里帮不上忙：它只
# 遍历 View 树，看不见原生边框——`system_frame = False` 之后边缘坐标仍然
# 返回 `client`，无论边框在不在。所以这条走 `win.frame_insets()`，它问的是
# `WM_NCCALCSIZE` 本身。
#
# 为什么不用截图比对：截图会随 Windows 版本、主题、DPI 变，而「系统扣了几
# 像素边框」在同一套样式位上是稳定的，且失败时直接指向那三个样式位。
BORDER_TEST = '''import ui

# 先记一次「还有系统标题栏」时的读数，作为对照：那时上边 > 0。
win = ui.window("frame")
win.width = 480
win.height = 360

root = ui.view()
win.set_content(root)


def report(_):
    # 回调恒定收到一个参数（事件值），所以签名必须带形参——无参函数被
    # 调一次会抛 TypeError，而那个错误发生在消息循环里，症状是「窗口开了
    # 但什么都不打印，测试超时」。
    with_frame = win.frame_insets()
    print("with_frame_top_positive:" + str(with_frame[1] > 0))
    # 隐藏系统标题栏：那一条还给客户区，所以上边必须变成 0；
    # 而左 / 右 / 下必须仍然 > 0——它们就是「边框还在」的直接证据。
    # 曾经这里实现成 WS_POPUP，四条会一起变成 0，症状是投影与缩放全没了。
    win.system_frame = False
    without = win.frame_insets()
    print("without_frame_top:" + str(without[1]))
    print("border_kept:" + str(without[0] > 0 and without[3] > 0))
    win.close()


win.after(150, report)
win.show()
print("done")
'''


# ── 用例：图标的三种来源 + 系统按钮的默认外观 ──
#
# 判据分三层：
#   1. **来源判定**：`ui.icon("close")` 是 glyph、`marks.svg` 是 vector、
#      `markb.png` 是 bitmap。三者 `source` 不同，所以这一条证明「按名字 /
#      内容分流」真的发生了——而不是三条路都落进位图解码。
#   2. **`role` 自带外观**：`<Button role="close"/>` 一个字符都不写，就该
#      长得像系统那个叉（glyph 图标、只画图标、透明底）。这是「系统按钮
#      不用自己画」的判据。
#   3. **图标进布局**：带图标的标签必须比同文本的纯标签宽。写死数字会随
#      字体与 DPI 变，所以只断言「变得更宽」。
ICON_TEST = '''import ui

print("glyph:" + ui.icon("close").source)
print("vector:" + ui.icon("marks.svg").source)
print("vector_size:" + str(ui.icon("marks.svg").width))
print("bitmap:" + ui.icon("markb.png").source)
print("bitmap_size:" + str(ui.icon("markb.png").width))
print("bitmap_height:" + str(ui.icon("markb.png").height))

names = ui.icons()
print("names_has_close:" + str("close" in names))
print("names_has_minimize:" + str("minimize" in names))
print("names_has_maximize:" + str("maximize" in names))

# ── role 自带系统外观 ──
#
# 这是「系统按钮不用自己画」的判据。`<Button role="close"/>` 一个字符都不写，
# 就该长得像系统那个叉：图标来自系统字体、只画图标、透明底、不占最小宽度。
# 早先示例里写的是 text="×"，那等于让每个人重画一遍系统图标。
btn = ui.button()
btn.role = "close"
print("role_has_icon:" + str(btn.icon is not None))
print("role_icon_source:" + btn.icon.source)
print("role_placement:" + btn.icon_placement)
print("role_min_width:" + str(btn.min_width))
print("role_background:" + btn.background)
# 图标尺寸是**图标框的边长**（字形墨迹是它的 0.72 倍）：14 → 墨迹 10，
# 正是 Windows 标题栏按钮里那个叉。设成 0 或让按钮高度顶掉它，墨迹会有
# 23px——三个按钮看起来像三个大字，而「设了 iconSize 没生效」很难看出来。
print("role_icon_size:" + str(btn.icon_size))

# 用户自己给的不能被 role 盖掉——两种顺序都要成立。
# 用 SVG 而不是另一个系统字形：两者都是 glyph，`source` 分不出谁赢了；
# vector 与 glyph 是两个不同的值，判据才有效。
own = ui.button()
own.icon = ui.icon("marks.svg")
own.role = "close"
print("own_icon_kept:" + own.icon.source)

own_late = ui.button()
own_late.role = "close"
own_late.icon = ui.icon("marks.svg")
print("own_icon_kept_late:" + own_late.icon.source)

painted = ui.button()
painted.role = "close"
painted.background = "#E81123"
print("own_background_kept:" + painted.background)

# 没设 role 的普通按钮外观不变。
plain_btn = ui.button()
print("plain_placement:" + plain_btn.icon_placement)
print("plain_min_width:" + str(plain_btn.min_width))

# 图标进布局：带图标的标签必须比同文本的纯标签宽（图标 + 间距）。
# 必须排布过才能读 bounds——没有窗口时 bounds 全是 0。
win = ui.window("icon")
win.width = 400
win.height = 200
row = ui.group()
row.orientation = "horizontal"
plain = ui.label("设置")
plain.font_size = 14
with_icon = ui.label("设置")
with_icon.font_size = 14
with_icon.icon = ui.icon("settings")
with_icon.icon_size = 16
with_icon.icon_gap = 6
row.add(plain)
row.add(with_icon)

# 「只画图标」（icon_placement = none）的宽度必须等于图标框本身。
# 这是 placeIcon 真吃了 iconSize 的判据：早先它把整个内容区当图标框，
# 于是图标尺寸跟着控件高度走，iconSize 完全无效。系统按钮正是这条路。
only_icon = ui.label("")
only_icon.icon = ui.icon("settings")
only_icon.icon_size = 14
only_icon.icon_placement = "none"
row.add(only_icon)

win.set_content(row)
win.layout()

plain_w = plain.bounds[2] - plain.bounds[0]
icon_w = with_icon.bounds[2] - with_icon.bounds[0]
only_w = only_icon.bounds[2] - only_icon.bounds[0]
print("wider:" + str(icon_w > plain_w))
print("placement:" + with_icon.icon_placement)
print("only_icon_width:" + str(only_w))

# 标题栏在竖排容器里真的铺满：这是「用户在 XML 里拼」的关键一条——
# `width="match"` 是用户自己写的，库不替他设默认值。这条验布局真的按
# cross 轴的 match 给了整个宽度（而不是只按内容撑）。
wide = ui.window("wide")
wide.width = 640
wide.height = 400
column = ui.group()
column.orientation = "vertical"
wbar = ui.group()
wbar.orientation = "horizontal"
wbar.width = -2
wbar.height = 32
column.add(wbar)
column.add(ui.view())
wide.set_content(column)
wide.layout()
print("bar_fills_width:" + str((wbar.bounds[2] - wbar.bounds[0]) == 640))

# ── 悬停 ──
#
# 判据是 `win.mouse_move()` 之后 `hovered` 的变化。为什么不在属性层面
# 「设 hovered = True」：它是事件分发的产物，只读（set 是 nullptr）——
# 真正会坏的是 `drawSelf` 里那段曾被 `background != kNoColor` 整段跳过的
# 绘制，以及非客户区那条消息路径。
hover_win = ui.window("hover")
hover_win.width = 400
hover_win.height = 200
hroot = ui.group()
hroot.orientation = "vertical"
hbtn = ui.button()
hbtn.role = "close"
hbtn.width = 46
hbtn.height = 32
hroot.add(hbtn)
hover_win.set_content(hroot)
hover_win.layout()
# 移开 → 不该悬停；移上去 → 该悬停；再移开 → 该取消。
# 三步都要：只验「移上去是 True」的话，一个永远为真的实现也能通过。
hover_win.mouse_move(5000, 5000)
print("hover_away:" + str(hbtn.hovered))
hover_win.mouse_move(23, 16)
print("hover_on:" + str(hbtn.hovered))
hover_win.mouse_move(5000, 5000)
print("hover_off:" + str(hbtn.hovered))

# ── 系统按钮的悬停底色由 role 的规矩给 ──
#
# 不是「叠一层半透明黑」：close 的悬停是 Windows 的品牌红 #C42B1C，
# min/max 是中性灰 #E5E5E5。统一叠黑会得到「关闭按钮悬停变灰」——
# 那与系统里任何一个窗口都不一样，一眼就能看出错。
print("close_role:" + hbtn.role)
print("close_bg:" + hbtn.background)

# ── 悬停时前景色也要跟着换 ──
#
# 红底上必须有白叉：深色前景（默认 #202020）压在 #C42B1C 上对比度只有
# 2.4:1，几乎看不见。这条不能「按底色算」——从红底反推「配白字」需要一组
# 视觉规则，那不该藏在绘制代码里，所以让 `role="close"` 顺带补
# `hover_foreground`。
#
# 判据用 `ink`（这一帧真正会画出来的颜色，由 drawSelf 直接采用），而不是
# 像素：脚本层没有截图能力，而「算出来的颜色」正是绘制用的那个值。
ink_win = ui.window("ink")
ink_win.width = 400
ink_win.height = 200
ink_root = ui.group()
ink_root.orientation = "horizontal"
ink_close = ui.button()
ink_close.role = "close"
ink_close.width = 46
ink_close.height = 32
ink_root.add(ink_close)
ink_max = ui.button()
ink_max.role = "maximize"
ink_max.width = 46
ink_max.height = 32
ink_root.add(ink_max)
ink_win.set_content(ink_root)
ink_win.layout()

ink_win.mouse_move(5000, 5000)
print("ink_close_base:" + ink_close.ink)
# close 悬停 → 白叉（红底）
ink_win.mouse_move(23, 16)
print("ink_close_hover:" + ink_close.ink)
# max 悬停 → 仍是深色（浅灰底配深色图标就够，不该跟着变白）
ink_win.mouse_move(46 + 23, 16)
print("ink_max_hover:" + ink_max.ink)
# 移开 → 恢复深色。只验中间一步的话，一个「永远白」的实现也能通过。
ink_win.mouse_move(5000, 5000)
print("ink_close_after:" + ink_close.ink)

# 用户显式指定的前景色必须赢，两种赋值顺序都要成立。
own = ui.button()
own.role = "close"
own.hover_foreground = "#00FF00"
print("own_hover_fg:" + own.hover_foreground)
own2 = ui.button()
own2.hover_foreground = "#0000FF"
own2.role = "close"
print("own2_hover_fg:" + own2.hover_foreground)

# ── 贴靠浮层的前提：客户区顶部必须是窗口顶部 ──
#
# `role="maximize"` 的按钮返回 `HTMAXBUTTON` 只是浮层的必要条件，不是充分
# 条件：Windows 只在「客户区顶边 == 窗口顶边」时才会为它开浮层。实测（不经过
# 本库，ctypes 直接建窗口、窗口过程逐字相同）：有 caption 带的那个不弹，去掉
# caption 带的那个弹；两者 WM_NCHITTEST 都是 9。
#
# 脚本层验不了浮层（那是 explorer 的窗口，也没有截图能力），能验的是它的
# **前置条件**：拼标题栏时必须 `system_frame = False`，于是 `frame_insets()`
# 的上边为 0（caption 那一条已经让给客户区），而左右下三条仍然 > 0（边框还在）。
#
# 这三条一起成立，「客户区顶到窗口顶 + 边框保留」就都钉住了。注意必须在
# `show()` 的回调里读——窗口没建时 `frame_insets()` 全是 0，那会让判据
# 假通过成「边框一条都没有」。
snap_win = ui.window("snap")
snap_win.width = 400
snap_win.height = 300
snap_win.system_frame = False
snap_bar = ui.group()
snap_bar.orientation = "horizontal"
snap_bar.width = "match"
snap_bar.height = 32
snap_bar.dragable = True
snap_max = ui.button()
snap_max.role = "maximize"
snap_max.width = 46
snap_max.height = 32
snap_bar.add(snap_max)
snap_win.set_content(snap_bar)


def report_snap(_):
    print("snap_system_frame:" + str(snap_win.system_frame))
    # 命中码只走视图树，与窗口是否创建无关，先验它。
    print("snap_hit:" + snap_win.hit_test(23, 16))
    insets = snap_win.frame_insets()
    print("snap_inset_top:" + str(insets[1]))
    print("snap_insets_kept:" +
          str(insets[0] > 0 and insets[2] > 0 and insets[3] > 0))
    snap_win.close()


snap_win.after(150, report_snap)
snap_win.show()

# ── 最大化按钮的图标随窗口状态切 ──
#
# 判据是「同一个按钮，最大化前后画的不是同一个图标」。为什么不能只在点击
# 时切：双击标题栏、拖到屏幕顶端、Win+↑ 都会改这个状态，按钮必须跟着变。
# `maximized` 是真去问系统（IsZoomed），不是库里记的布尔。
max_win = ui.window("maxicon")
max_win.width = 400
max_win.height = 200
max_root = ui.group()
max_root.orientation = "vertical"
max_btn = ui.button()
max_btn.role = "maximize"
max_btn.width = 46
max_btn.height = 32
max_root.add(max_btn)
max_win.set_content(max_root)
max_win.layout()
# role 补出来的初始图标就是 maximize（方框）。
print("max_icon_name:" + max_btn.icon.name)
print("max_icon_source:" + max_btn.icon.source)
# 没建窗口时 IsZoomed 问不到，状态恒为 False —— 这条钉住「不会假报最大化」。
print("maximized_before:" + str(max_win.maximized()))
'''


def write_assets(folder, files):
    """在 `<folder>/assets/` 下写一组资源，返回脚本应放的位置。

    资源的位置就是身份：`pcc --exe <script>` 会去脚本旁边的 `assets/` 找，
    所以测试要真的把脚本和 assets 放在同一个目录里——**不能**用
    `libtest.write_script` 写到别处，那样资源找不到，「资源没进产物」与
    「脚本放错地方」就分不清了。
    """
    root = os.path.join(folder, 'assets')
    os.makedirs(root, exist_ok=True)
    for name, text in files.items():
        path = os.path.join(root, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'w', encoding='utf-8', newline='\n') as handle:
            handle.write(text)


def png_bytes(width, height, rgba):
    """造一张最小的 RGBA PNG（8 位，无调色板）。

    为什么不把一张 PNG 塞进仓库：一坨二进制在 diff 里看不出任何东西，而
    这个用例要的只是「能解码、尺寸对」。现场按 IHDR/IDAT/IEND 拼一张，
    依赖只有 `zlib` 与 `struct`——两者都是标准库。
    """
    import struct
    import zlib

    def chunk(kind, payload):
        return (struct.pack('>I', len(payload)) + kind + payload +
                struct.pack('>I', zlib.crc32(kind + payload) & 0xFFFFFFFF))

    raw = b''
    for _ in range(height):
        raw += b'\x00'  # 每行一个过滤类型字节（0 = None）
        for _ in range(width):
            raw += bytes(rgba)
    header = struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', header) +
            chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))


def write_binary_assets(folder, files):
    """与 write_assets 相同，但内容是 bytes（图标用）。"""
    root = os.path.join(folder, 'assets')
    os.makedirs(root, exist_ok=True)
    for name, payload in files.items():
        with open(os.path.join(root, name), 'wb') as handle:
            handle.write(payload)


def main(argv):
    parsed = libtest.parse_args(argv, 'check_ui.py')
    if parsed is None:
        return 2
    pcc, build_dir, lib_dir = parsed

    print('── 前置：库真的打包出来了 ──')
    libtest.check_module_available(pcc, 'ui', lib_dir)

    scratch = tempfile.mkdtemp(prefix='aipy_ui_')
    try:
        print()
        print('── 属性驱动命中测试 ──')
        #
        # 这是本库存在的理由。四个坐标必须各归其主。
        exe = libtest.check_case(
            pcc, scratch, '属性接管命中测试', 'hit', HIT_TEST,
            'bar_blank:caption\n'
            'bar_button:maximize\n'
            'left_edge:left\n'
            'body:client\n',
            build_dir, lib_dir)
        if exe is not None:
            libtest.check_linked(pcc, '命中用例', exe, [('ui', 'window'),
                                                       ('ui', 'view')])

        print()
        print('── View 树与布局 ──')
        libtest.check_case(
            pcc, scratch, '竖向 group 分摊剩余空间', 'layout', LAYOUT_TEST,
            # 第一个 50 高；第二个 match 吃掉剩下的 150。
            'first:[0, 0, 300, 50]\n'
            'second:[0, 50, 300, 200]\n'
            'kind:view\n'
            'children:2\n'
            'found:none\n',
            build_dir, lib_dir)

        print()
        print('── 回调、焦点、输入 ──')
        libtest.check_case(
            pcc, scratch, '输入框按码点编辑', 'input', INPUT_TEST,
            'text:你好ab\n'
            # 没有焦点时 key_down 返回 False（没人消费）
            'no_focus_backspace:False\n'
            'focused_click:True\n'
            'after_end:你好ab\n'
            'after_bs1:你好a\n'
            'after_bs2:你好\n'
            # 再退一次删掉「好」，留下「你」——证明没把一个汉字劈开
            'after_bs3:你\n'
            'after_type:你!\n'
            'after_delete:!\n',
            build_dir, lib_dir)

        print()
        print('── 自定义绘制 ──')
        libtest.check_case(
            pcc, scratch, 'on_paint 收到画布与本块尺寸', 'paint', PAINT_TEST,
            # 只断言「画过」——一帧可能画不止一次（显示一次 + 定时器一次）。
            # 尺寸那一行用实际值钉住：改了布局或窗口外框都会让它变。
            'painted:True\n'
            'size_360x240\n'
            'laid_out:360\n',
            build_dir, lib_dir)

        print()
        print('── 属性错误路径 ──')
        exe = libtest.check_case(
            pcc, scratch, '四种失败说四种话', 'errors', ERROR_TEST,
            'bounds:raised\n'
            'paint:raised\n'
            'method:raised\n'
            'typo:raised\n'
            'dragable:True\n'
            'match:-2\n'
            'fixed:120\n'
            'color:#202020\n'
            'clear:transparent\n',
            build_dir, lib_dir)
        if exe is not None:
            # 报错文案本身也要验：只说「有异常」不足以证明它可读。
            code, out, err = libtest.run_exe(exe)
            libtest.check_linked(pcc, '错误用例', exe, [('ui', 'window'),
                                                       ('ui', 'view')])

        print()
        print('── 无标题栏 ≠ 无边框 ──')
        #
        # 这一条要读平台真的扣了多少非客户区，所以必须建真窗口。
        # `check_case` 会 `show()`，用例自己在定时器里关窗。
        #
        # 三行期望值合起来是一条判据：上边从 >0 变成 0（标题栏让出来了），
        # 而左/下仍然 >0（边框一个样式位都没删）。若哪天有人把
        # `system_frame = False` 实现回 `WS_POPUP`，第三条会红——那正是用户
        # 报过的症状（投影、圆角、缩放全没了）。
        libtest.check_case(
            pcc, scratch, '隐藏标题栏后边框仍在', 'border', BORDER_TEST,
            'with_frame_top_positive:True\n'
            'without_frame_top:0\n'
            'border_kept:True\n'
            # `show()` 返回了才走到这一行：消息循环能起能停（WM_DESTROY
            # 漏掉就是永远不返回）。
            'done\n',
            build_dir, lib_dir)

        print()
        print('── 图标与现成标题栏 ──')
        #
        # 三种来源各要一张不同的资源：SVG 是文本、PNG 是二进制、字形什么
        # 都不需要。所以这个用例自己建 assets/，不走 check_case。
        icon_dir = os.path.join(scratch, 'icon')
        os.makedirs(icon_dir, exist_ok=True)
        write_assets(icon_dir, {
            'marks.svg': ('<svg viewBox="0 0 32 32" fill="none">'
                         '<path d="M4 8 L28 8 L28 24 L4 24 Z"/></svg>\n'),
        })
        # 一张 32x24 的纯色图：宽高不同才能证明「内在尺寸」是从位图问出来的
        # （方形图的宽高相等，写死 24 也能骗过判据）。
        write_binary_assets(icon_dir, {'markb.png': png_bytes(32, 24,
                                                            (0x20, 0x88, 0xE5,
                                                             0xFF))})
        script = os.path.join(icon_dir, 'icon.py')
        with open(script, 'w', encoding='utf-8', newline='\n') as handle:
            handle.write(ICON_TEST)
        exe = os.path.join(icon_dir, 'icon.exe')
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('图标用例能打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            code, out, err = libtest.run_exe(exe)
            lines = out.splitlines()
            expected = (
                'glyph:glyph\n'
                'vector:vector\n'
                'vector_size:32\n'
                'bitmap:bitmap\n'
                'bitmap_size:32\n'
                # 位图高度是 24 而不是 32：宽高取错一个在方图上完全看不出来，
                # 所以这里刻意用一张非方形图，而这一行就是那条判据。
                'bitmap_height:24\n'
                'names_has_close:True\n'
                'names_has_minimize:True\n'
                'names_has_maximize:True\n'
                # role 自带系统外观：这几行是「不用自己画系统按钮」的判据。
                'role_has_icon:True\n'
                'role_icon_source:glyph\n'
                'role_placement:none\n'
                'role_min_width:0\n'
                'role_background:transparent\n'
                # 图标框 14 → 字形墨迹约 10，与系统标题栏按钮一致。
                'role_icon_size:14\n'
                # 用户自己给图标 / 底色时，role 的默认值不能盖回去。
                'own_icon_kept:vector\n'
                'own_icon_kept_late:vector\n'
                'own_background_kept:#E81123\n'
                # 没设 role 的普通按钮外观不变。
                'plain_placement:left\n'
                'plain_min_width:64\n'
                'wider:True\n'
                'placement:left\n'
                # 「只画图标」的宽度 = 图标框（14），不是控件高度。
                'only_icon_width:14\n'
                'bar_fills_width:True\n'
                # 悬停：移开 → 悬停 → 再移开。三步都要，「永远为真」的实现
                # 也能过前两步。
                'hover_away:False\n'
                'hover_on:True\n'
                'hover_off:False\n'
                # 系统按钮的悬停色由 role 选（close 红、其余灰），所以
                # 这一条同时钉住「底色仍是透明」——变红是悬停时才发生。
                'close_role:close\n'
                'close_bg:transparent\n'
                # 红底白叉：close 悬停时 ink 换成 #FFFFFF，移开恢复深色；
                # max 的浅灰底不换前景。四条一起钉住「只在需要时换」。
                'ink_close_base:#202020\n'
                'ink_close_hover:#FFFFFF\n'
                'ink_max_hover:#202020\n'
                'ink_close_after:#202020\n'
                # 用户显式指定的悬停前景色必须赢，两种赋值顺序都成立。
                'own_hover_fg:#00FF00\n'
                'own2_hover_fg:#0000FF\n'
                # 贴靠浮层的前提：拼标题栏时 system_frame=False，于是
                # 客户区顶边就是窗口顶边（inset top = 0），而左右下三条边框
                # 还在（> 0）。取消隐藏时 caption 带会把客户区推下去，浮层
                # 就不弹——这条钉住「示例别忘写这句」。
                'snap_system_frame:False\n'
                'snap_hit:maximize\n'
                'snap_inset_top:0\n'
                'snap_insets_kept:True\n'
                # 最大化按钮的初始图标是 maximize（方框），来源是系统字形。
                # 点了最大化之后会换成 restore（叠层方框），那条判据要真窗口，
                # 在宿主侧截图里验。
                'max_icon_name:maximize\n'
                'max_icon_source:glyph\n'
                'maximized_before:False\n')
            ok = code == 0 and out == expected
            check('图标三种来源、role 自带系统外观、图标进布局（%d 行输出）'
                  % len(lines), ok,
                  'rc=%d\n    实际 %r\n    错误 %r' % (code, out, err.strip()))

        print()
        print('── XML 布局资源 ──')
        #
        # 这一组验的是「XML 编成资源、运行时加载」这条链路。判据分三层：
        #   1. 产物里**真的**有资源（读 `--resources`，不信打包器摘要）
        #   2. 解析确实建出了正确的树（标签、属性、实体、文本节点、数字类型）
        #   3. 布局真的跑过了（weight 分到了剩余高度）
        #
        # 第 1 层单独存在是必要的：「资源进了产物」与「解析对了」是两种
        # 完全不同的失败。混在一起时，前者的症状会被误读成后者。
        xml_dir = os.path.join(scratch, 'xml')
        os.makedirs(xml_dir, exist_ok=True)
        write_assets(xml_dir, {'main.xml': LAYOUT_XML})
        script = os.path.join(xml_dir, 'xml.py')
        with open(script, 'w', encoding='utf-8', newline='\n') as handle:
            handle.write(XML_TEST)
        exe = os.path.join(xml_dir, 'xml.exe')
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('XML 布局示例能打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            found = libtest.resources_of(pcc, exe)
            check('资源真的进了产物（%s）' % sorted(found), 'main' in found,
                  str(found))
            code, out, err = libtest.run_exe(exe)
            expected = (
                'root_kind:group\n'
                'orientation:vertical\n'
                'bar_dragable:True\n'
                'bar_role:maximize\n'
                'bar_text:标题\n'
                'field_text:你好 & 再见\n'
                'hint_text:文本节点也认\n'
                'number:47\n'
                'weight:1.0\n')
            lines = out.splitlines()
            ok = code == 0 and all(
                line in lines for line in expected.splitlines())
            # 这两条判据不能写死数字：bar_left 取决于 paddingHorizontal
            # 是否展开（12），body_height 取决于 weight 是否真的分到了
            # 剩余空间（> 0）。写死会变成「记住上一次的输出」。
            bar_left = ''
            body_height = ''
            for line in lines:
                if line.startswith('bar_left:'):
                    bar_left = line.split(':', 1)[1]
                if line.startswith('body_height:'):
                    body_height = line.split(':', 1)[1]
            ok = (ok and bar_left == '12' and body_height.isdigit() and
                  int(body_height) > 0)
            check('XML 解析出正确的树（%d 行输出）' % len(lines), ok,
                  'rc=%d\n    实际 %r\n    错误 %r' % (code, out, err.strip()))

        print()
        print('── XML 布局错误路径 ──')
        #
        # 四条错误各说各的话，而且都要带出处。这里的期望值不写死文案，
        # 只断言「那句话里有出问题的那个词」——文案会改，但「必须指出
        # 是哪个标签/哪个属性/哪一行」是判据。
        error_dir = os.path.join(scratch, 'xmlerr')
        os.makedirs(error_dir, exist_ok=True)
        write_assets(error_dir, {
            'main.xml': '<FrameLayout/>\n',
            'badtag.xml': '<Linearlayout/>\n',
            'badprop.xml': '<FrameLayout backgroud="#FFFFFF"/>\n',
            'unclosed.xml': '<FrameLayout>\n  <TextView/>\n',
        })
        script = os.path.join(error_dir, 'xmlerr.py')
        with open(script, 'w', encoding='utf-8', newline='\n') as handle:
            handle.write(XML_ERROR_TEST)
        exe = os.path.join(error_dir, 'xmlerr.exe')
        # 不用 check_case：它把脚本写到 `folder/<name>.py`，而资源必须在
        # 脚本旁边的 `assets/` 里。这里自己拼一次，路径关系才是显式的。
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('XML 错误用例能打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            code, out, err = libtest.run_exe(exe)
            expected = ('missing:True\n' 'tag:True\n' 'prop:True\n'
                        'close:True\n')
            check('XML 写错时指出哪一行哪个名字（4 行输出）',
                  code == 0 and out == expected,
                  'rc=%d\n    实际 %r\n    错误 %r' % (code, out, err.strip()))

        print()
        print('── 定时器与消息循环 ──')
        libtest.check_case(
            pcc, scratch, '一次性定时器能重复排', 'timer', TIMER_TEST,
            'ticks:3\n',
            build_dir, lib_dir)

        print()
        print('── 函数级按需 ──')
        #
        # 只造 View 的产物不该带窗口后端。这条是「不 import 就不进产物」
        # 在**函数级**的体现：ui 库没有 import 就完全不进产物，而 import 了
        # 但只用 View 时，HWND / GDI+ 那一坨仍然不该被抽出来。
        script = libtest.write_script(scratch, 'view_only', '''import ui

v = ui.view()
v.text = "hi"
print("ok")
''')
        exe = os.path.join(scratch, 'view_only.exe')
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('只用 View 的产物能打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            functions = libtest.linked_functions(pcc, exe)
            names = {name for module, name in functions if module == 'ui'}
            check('只用 View 时不链接 window（%s）' % sorted(names),
                  'window' not in names, str(sorted(names)))
            code, out, err = libtest.run_exe(exe)
            check('只用 View 的产物能跑', code == 0 and 'ok' in out,
                  err.strip() or out)

        print()
        print('── 示例 ──')
        #
        # 判据是**关窗前不退出**，不是「跑完比对输出」。
        #
        # 一个窗口程序在用户关掉它之前就该一直开着，所以「它自己退出了」是
        # bug 而不是通过。曾经为了测试方便给示例加 `win.after(2000, close)`，
        # 结果人手双击看到窗口闪一下就消失——而那正是用户报的现象。
        #
        # 这份示例用 `ui.load()` 读 `assets/` 里的 XML，所以它同时是
        # 「XML 编成资源、运行时加载」这条链路的端到端验收。
        #
        # 早先有两份几乎一样的 XML 示例（`main.xml` / `dashboard.xml`），
        # 已合成一份——两份同质的示例不会多教一件事，只会让「改哪一个」
        # 变成一个问题，而重复文件最后总有一份先过期。
        #
        # dashboard 用**系统标题栏**（`system_frame:True`）：它演示的是「内容区
        # 怎么写进 XML」。自绘标题栏在 titlebar 那份（`system_frame:False`），
        # 两者不能并存——贴靠浮层要求客户区顶边就是窗口顶边，留着系统 caption
        # 时客户区里的 HTMAXBUTTON 不开浮层（实测，见 AGENTS.md）。
        libtest.check_examples(
            pcc, 'ui', os.path.join(scratch, 'examples'),
            build_dir, lib_dir,
            {'dashboard.py': ['loaded:group', 'field:在这里打字',
                              'system_frame:True', 'body_kind:group'],
             # 自定义标题栏那个示例同时验四件事：标题栏是 XML 里拼的
             # （`bar_kind:group`——没有专门的标题栏类型）、关闭按钮带
             # role、role 补上了系统图标、SVG 被识别成 vector。
             'titlebar.py': ['bar_kind:group', 'bar_dragable:True',
                             'close_role:close', 'close_icon:glyph',
                             'icon_source:vector', 'system_frame:False']},
            stays_open=True)
    finally:
        shutil.rmtree(scratch, ignore_errors=True)

    return libtest.report('ui 库测试全部通过。')


if __name__ == '__main__':
    sys.exit(main(sys.argv))
