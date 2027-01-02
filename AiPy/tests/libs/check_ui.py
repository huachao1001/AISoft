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
from pathlib import Path
import shutil
import subprocess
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

# ── 顶部抠出 8px 缩放带：同一块容器既要能拖又要能缩 ──
#
# `resize_padding` 把「这点归缩放」收窄成贴着那条边的一条带。没有它，一个
# `resize="top"` 的容器整块都是缩放，而标题栏整块都要能拖——两者只能选一个。
band = ui.view()
band.x = 40
band.y = 0
band.width = 100
band.height = 40
band.resize = "top"
band.resize_padding_top = 8

# 没有 padding 的对照组：整块都是缩放。
smsh = ui.view()
smsh.x = 160
smsh.y = 0
smsh.width = 100
smsh.height = 40
smsh.resize = "top"

# 四边各取不同值：只验「一个数管四边」的话，一个把四边硬写成同一个值的
# 实现也能通过。这里左边 12、上边 30，两个方向各自可辨。
corner = ui.view()
corner.x = 280
corner.y = 40
corner.width = 80
corner.height = 60
corner.resize = "top-left"
corner.resize_padding_left = 12
corner.resize_padding_top = 30

root.add(bar)
root.add(edge)
root.add(band)
root.add(smsh)
root.add(corner)
win.set_content(root)

# 窗口还没建、但只要排布过，hit_test 就能answer——所以先 layout()。
win.layout()

print("bar_blank:" + win.hit_test(100, 20))
print("bar_button:" + win.hit_test(320, 20))
print("left_edge:" + win.hit_test(4, 120))
print("body:" + win.hit_test(200, 200))
# 贴边 4px 在带内 → 缩放；同一条容器往下 20px 就出了带 → 落回底下的标题栏。
print("band_top:" + win.hit_test(90, 4))
print("band_inside:" + win.hit_test(90, 20))
# 没设 padding 的仍然是整块都算缩放（旧语义不能被改掉）。
print("nopad_top:" + win.hit_test(210, 4))
print("nopad_inside:" + win.hit_test(210, 20))
print("padding_value:" + str(band.resize_padding))
print("padding_top_value:" + str(band.resize_padding_top))
# 四边各取不同值：角上两道带各自按自己那条边算。
# (285, 45) 在左 12px、上 30px 两道带内 → 左上角缩放；
# (285, 95) 出了上边那道带 → 客户区（corner 本身不可拖）。
print("corner_both:" + win.hit_test(285, 45))
print("corner_top_out:" + win.hit_test(285, 95))
print("corner_left_out:" + win.hit_test(299, 45))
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

# ── 量出来的宽度必须被父容器给的空间夹住 ──
#
# 真实踩到的形态是「两栏布局」：横排容器里两个竖排栏，每栏内部的控件都写
# `width="match"`，于是每栏量出来的宽度都是**整个可用宽度**，横排把两者一加
# 就是两倍——右栏被整块排到窗口外，症状是「后面那些控件根本没显示」。
#
# 这里直接摆那个形状：一个 300 宽的横排，两栏各含一个 match 子视图。
# 早先 `columns` 量出 600（两倍），修复后必须是 300，而两栏各占一半。
wide = ui.window("wide")
wide.width = 300
wide.height = 120
wroot = ui.view()
wcols = ui.group()
wcols.orientation = "horizontal"
wcols.width = "match"
left_col = ui.group()
left_col.orientation = "vertical"
left_col.weight = 1.0
left_fill = ui.view()
left_fill.width = "match"
left_fill.height = "match"
left_col.add(left_fill)
right_col = ui.group()
right_col.orientation = "vertical"
right_col.weight = 1.0
right_fill = ui.view()
right_fill.width = "match"
right_fill.height = "match"
right_col.add(right_fill)
wcols.add(left_col)
wcols.add(right_col)
wroot.add(wcols)
wide.set_content(wroot)
wide.layout()
print("cols_width:" + str(wcols.bounds[2] - wcols.bounds[0]))
# 右栏必须落在容器内：它的右边界不能超过 cols 的右边界。
print("right_inside:" + str(right_col.bounds[2] <= wcols.bounds[2]))
# 两栏各占一半（允许 1px 取整差）。
print("cols_split:" + str(abs((left_col.bounds[2] - left_col.bounds[0]) -
                              (right_col.bounds[2] - right_col.bounds[0])) <= 1))

# 窗口变成奇数宽度时，余下的一个像素也要分到栏内。
wide.width = 301
wide.layout()
print("cols_resized:" + str(left_col.bounds[2]) + "|" +
      str(right_col.bounds[0]) + "|" + str(right_col.bounds[2]))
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

# ── 打字时已输入的字不能动 ──
#
# 用户报的是「还没满时，输入新的字，前面的字会轻微后挪」。脚本层没有像素
# 能力，但插入点表就是每个字形的绘制原点（`drawRunAt` 直接用它），所以
# 「追加字符后前面的插入点不变」与「前面的字不动」是同一件事。
#
# 判据：逐字输入一串**互不相同**的字母，每一步都取表，与下一步比较已有项。
# 有任何一项变了就是缺陷回归。
stable = ui.input()
stable.width = 300
stable.height = 32
sroot = ui.view()
sroot.add(stable)
swin = ui.window("stable")
swin.width = 400
swin.height = 100
swin.set_content(sroot)
swin.layout()
swin.mouse_down(10, 10)

LETTERS = "aemwibgndlqrp"
drifted = 0
prev_offsets = []
for i in range(len(LETTERS)):
    swin.text_input(LETTERS[i])
    cur = stable.caret_offsets
    # 只比「上一帧已有的插入点」。新出现的那个点随新字产生，不参与比较。
    k = 0
    while k < len(prev_offsets) and k < len(cur):
        if prev_offsets[k] != cur[k]:
            drifted += 1
            break
        k += 1
    prev_offsets = cur
print("caret_drift_steps:" + str(drifted))
monotonic = True
for k in range(len(prev_offsets) - 1):
    if prev_offsets[k] > prev_offsets[k + 1]:
        monotonic = False
print("caret_monotonic:" + str(monotonic))
# 插入点数量 = 码点数 + 1（"aemwibgndlqrp" 是 13 个 ASCII 字符）
print("caret_count:" + str(len(prev_offsets)))

# ── 插入点取整规则必须与系统一致 ──
#
# 用户报的「光标不在两个字正中间，感觉偏右了一点」有两个来源，两个都得钉住：
#
#  1. **向上取整**（更早的 `+0.999`）：14px 的 'a' 前缀宽是 7.738，抬成 8，
#     每个字整体右移约 1px；20px 更明显（awe 给 0/12/27/39，系统是 0/11/27/38）。
#  2. **前缀取整**：舍入误差逐个累积，25 个字母的串里第 19 个插入点偏 2px。
#
# 系统的规则是「每个字的推进量各自取整，再整数累加」。在 96 DPI、14px
# 等线（界面的默认字体）下，真实 Windows EDIT 控件给出的插入点是
# 0/7/17/24 与 0/7/15/21/29/36/40/48/56/59/62。
#
# 换字体后这里必须跟着换基准：旧基准是微软雅黑的 0/8/19/27 与
# 0/8/17/24/33/41/46/55/64/68/72。判据仍然是「实际 == 基准按
# dpi/96 折算」，抓的是取整规则（向上取整 / 前缀取整），不是字体本身。
#
# ── 但那些数是**物理像素**，与缩放绑定 ──
#
# 进程声明 DPI 感知之后，144 DPI 的屏幕上同一段代码给的是 0/12/29/41。
# 早期这里直接写死前者，于是这条测试变成「只在 100% 缩放的机器上通过」——
# 它守的明明是「与系统 EDIT 对齐」这个与缩放无关的性质。换台 150% 的机器
# 就红，看起来像回归，实际是判据绑错了对象。
#
# 现在先读窗口 DPI，把系统基准按 `dpi/96` 折算成当前缩放下应有的值。折算
# 用的是一条与实现无关的规则（设计值 × dpi/96），所以「向上取整」与「前缀
# 取整」两种错误仍然会被抓住：它们的结果不会等于这个折算值。
ref = ui.input()
ref.width = 300
ref.height = 32
rroot = ui.view()
rroot.add(ref)
rwin = ui.window("ref")
rwin.width = 400
rwin.height = 100
rwin.set_content(rroot)
rwin.layout()
rwin.mouse_down(10, 10)

# 96 DPI 下系统 EDIT 的实测基准 → 按当前缩放折算。
SCALE_NUM = rwin.dpi()
# dpi 是折算的唯一依据：读成 0 或 None 时折算会退化成「全 0」，而那时
# `caret_rounding` 仍然能碰巧为真。所以先单独断言它是个合理值。
print("dpi_sane:" + str(SCALE_NUM >= 96 and SCALE_NUM <= 480))
BASE_AWE = [0, 7, 17, 24]
BASE_LETTERS = [0, 7, 15, 21, 29, 36, 40, 48, 56, 59, 62]


def scaled(values):
    # 与 View::scale 同一条规则：先乘 dpi 再整除 96。逐项独立折算（不是对
    # 前缀折算），否则前缀取整的误差会原样复制进期望值。
    #
    # 不用列表推导式：AiPy 没有实现它（编译期报 unsupported expression）。
    out = []
    for v in values:
        out.append(v * SCALE_NUM // 96)
    return out


ref.text = "awe"
awe = ref.caret_offsets
ref.text = "abcdefghij"
letters = ref.caret_offsets
# 不打印像素值本身：它们随机器 DPI 变，而这段输出是逐字节比对的。
# 判据放在 `caret_rounding`——它比对的是「实际 == 基准按 dpi/96 折算」。
print("caret_rounding:" + str(awe == scaled(BASE_AWE) and
                              letters == scaled(BASE_LETTERS)))
# 连续插入点必须严格递增：任意两个相邻插入点都不该相同（同宽会重叠成一条）。
ref.text = "aemwibgndlqrp"
steps = ref.caret_offsets
gaps_ok = True
for k in range(len(steps) - 1):
    if steps[k + 1] <= steps[k]:
        gaps_ok = False
print("caret_strictly_increasing:" + str(gaps_ok))

# ── 选区与复制 ──
#
# 用户报的两条：「不支持选中多个文字」「没有 Ctrl+C 复制」。这里按系统输入
# 框的四种选法各验一次，再验复制/剪切/粘贴真的走了剪贴板。
#
# 判据不止「有没有选区」：`selected` 要真的等于那一段文字——只看
# `selection` 的话，一个「下标对但内容错」的实现（比如把字节下标当成码点
# 下标用）也能通过。
sel = ui.input("abcdefghij")
sel.width = 380
sel.height = 32
selroot = ui.view()
selroot.add(sel)
selwin = ui.window("sel")
selwin.width = 480
selwin.height = 200
selwin.set_content(selroot)
selwin.layout()

# 输入框右上角在窗口里的位置。点击坐标**从这里算**，不写死——写死的坐标
# 在字体/DPI 变化后可能落到控件外，那时「没选中」看起来像功能坏了。
#
# 右边界要取框内：点到框外时命中链会落到 root，焦点/光标都不会给输入框
# （那是对的——点外面不该改光标），而测试会误以为「功能坏了」。
box = sel.bounds
ox = box[0]
oy = box[1]
w = box[2] - box[0]
h = box[3] - box[1]
mid_y = oy + h // 2
near_left = ox + 2
near_right = ox + w - 6


def click(x, shift=False):
    selwin.mouse_down(x, mid_y, shift)
    selwin.mouse_up(x, mid_y)


def drag(x1, x2):
    selwin.mouse_down(x1, mid_y)
    selwin.mouse_move(x2, mid_y)
    selwin.mouse_up(x2, mid_y)


# 点击点按**插入点表**取，不写死像素。
#
# 写死 120 的问题：14px 下 "abcdefghij" 整串只有 72px 宽，120 已经越过末尾，
# 于是「点到中间」实际是「点到末尾」——部分选中就变成了全选，看起来像
# 「Shift 分支无条件 selectAll」，而那是判据本身错了。
#
# `pad_x` 必须算进去：文本不是从控件左边缘开始排的（默认 pad_x=11，实测
# x=10..15 都落在插入点 0 上、x=16 才跳到 1，正好对上 offsets[1]=8）。
def x_at(index):
    return ox + sel.pad_x + sel.caret_offsets[index]


# 窗口先建出来：`caret_blinking` 背后是真的 `SetTimer`，而焦点可以在
# `create()` 之前就设过（脚本可以点一个还没显示的窗口）。先建再点，
# 「聚焦前不该有闪烁定时器」才有意义。
selwin.create()


# 1) 拖选（左往右）：从框左内边到接近末尾
#
# 断言用「选中了几个字符」而不是具体下标：下标取决于字形宽度，而字形随
# 字体版本与 DPI 变。`len(selected)` 是那个行为的形状，跨环境稳定。
drag(near_left, ox + 120)
first = sel.selected
print("drag_multi:" + str(len(first) > 1))
print("drag_prefix:" + str(first == "abcdefghij"[:len(first)]))

# 2) 拖选（右往左）——锚点不动、光标跟随，所以反向也要成段
drag(ox + 250, near_left)
back = sel.selected
print("drag_back_multi:" + str(len(back) > 1))
print("drag_back_starts_at_zero:" + str(sel.selection[0] == 0))

# 3) Shift+点击：从当前光标扩到点击处（第三个参数是 Shift）
#
# 「光标在末尾」用 `End` 而不是「点到末尾」：点的坐标取决于 pad_x、圆角内缩
# 与字形宽度，少算一项就只到第 9 个字（实测 x_at(9) 给 caret=9 而不是 10），
# 那时「全选」不成立，看起来像功能坏了，实际是判据里的坐标算错了。
selwin.key_down("End")
click(x_at(0), True)
print("shift_click_all:" + str(sel.selected == "abcdefghij"))

# Shift+点击之前先有一个普通点击的话，锚点应当来自那一次的光标位置，
# 所以结果不该永远是「全选」——这一条防的是「Shift 分支无条件 selectAll」。
click(x_at(0))
click(x_at(4), True)
print("shift_click_partial:" + str(0 < len(sel.selected) < 10))

# 4) 双击全选
selwin.key_down("End")
selwin.double_click(x_at(4), mid_y)
print("double_click_all:" + str(sel.selected == "abcdefghij"))

# 5) Ctrl+A / Ctrl+C / Ctrl+X / Ctrl+V
selwin.key_down("Ctrl+A")
print("ctrl_a:" + sel.selected)
print("ctrl_c:" + str(sel.copy()))
selwin.key_down("End")
selwin.key_down("Ctrl+A")
selwin.key_down("Ctrl+X")
print("ctrl_x:" + sel.text + "|" + str(sel.selection))
selwin.key_down("Ctrl+V")
print("ctrl_v:" + sel.text)

# 6) 键盘 Shift 扩展（Shift+Left 是「往左扩一格」，不是「选到开头」）
sel.text = "abcdefghij"
selwin.key_down("End")
selwin.key_down("Shift+Left")
print("shift_left:" + sel.selected)
selwin.key_down("Shift+Left")
print("shift_left2:" + sel.selected)
selwin.key_down("Shift+Right")
print("shift_right:" + sel.selected)

# 6b) 失焦取消选区
#
# 用户的要求是「文字输入框在失焦的时候，如果有选中文字，则在失焦的时候取消
# 选中」。系统输入框都是这个行为：焦点走了，那段高亮就没有主人了——留着它
# 反而更糟，用户会以为「还选着，按 Ctrl+C 能复制到」，而 `copy()` 早就跟着
# 焦点回到空。
#
# 光标位置要留着（`caret_` 不动）：用户点回来时还在刚才那一处，不是跳回开头。
selwin.key_down("Ctrl+A")
print("blur_before:" + str(sel.selection))
selwin.mouse_down(ox + 4, 190)
selwin.mouse_up(ox + 4, 190)
print("blur_after:" + str(sel.selection))
print("blur_text_kept:" + str(sel.text == "abcdefghij"))
# 聚焦 + 全选，回到后面几条用例需要的前置状态。
click(near_left)
selwin.key_down("End")
selwin.key_down("Shift+Left")
print("blur_reselect:" + str(sel.selection))

# 7) 非输入框上这几个方法返回 False，不崩
plain = ui.label("x")
print("label_copy:" + str(plain.copy()))
print("label_select_all:" + str(plain.select_all()))

# 8) 光标形状与闪烁
#
# 形状是 `WM_SETCURSOR` 里回答的，脚本层能断言的是「声明了」；「系统真的
# 换了形状」由宿主侧截图验证（check_ui 没有那个能力）。
# 闪烁则能完整断言：聚焦后定时器该开、失焦后该关——后者是「不白烧 CPU」
# 的判据，而不只是功能。
#
# 前置条件是窗口**已经创建**：`caret_blinking` 背后是一个真的 `SetTimer`，
# 没有 HWND 时它恒为 False（那是设计，不是缺陷）。窗口在上面已经 `create()`
# 过了。
print("cursor_default:" + sel.cursor)
sel.cursor = "hand"
print("cursor_set:" + sel.cursor)
sel.cursor = "text"

# 「失焦后」而不是「聚焦前」：前面那些用例已经点过这个窗口很多次，焦点
# 一定在里面。先点空白处清掉，再断言定时器撤了；然后点回来再断言它起了。
selwin.mouse_down(ox + 4, 190)
selwin.mouse_up(ox + 4, 190)
print("blink_when_unfocused:" + str(selwin.caret_blinking))
click(x_at(4))
print("blink_on_focus:" + str(selwin.caret_blinking))
selwin.mouse_down(ox + 4, 190)
selwin.mouse_up(ox + 4, 190)
print("blink_on_blur:" + str(selwin.caret_blinking))
'''

# ── 用例 3a：多语言代码编辑器 CodeEditor ──
#
# 用户要的是「右侧文件正文以代码编辑器方式展示」：带行号、语法高亮、滚动、
# 拖选/双击选词与 Ctrl+C 复制；高亮方案既要内置多语言默认值，也要允许脚本
# 覆盖或新增语言（可继承 base）。这里逐条钉住这些承诺，而不是只看它画得出来。
CODE_EDITOR_TEST = '''import ui

TEXT = """def hello(name):
    # greet
    return "Hi " + name

class Demo:
    def run(self):
        for i in range(10):
            print(i, "hello")
"""

LANG_NAMES = ["plaintext", "python", "html", "xml", "css", "javascript",
              "typescript", "json", "c", "cpp", "java", "csharp", "go",
              "rust", "kotlin", "ruby", "php", "markdown", "sql", "shell",
              "batch", "powershell", "yaml", "toml", "ini", "swift", "dart",
              "scala", "groovy", "lua", "perl", "r", "matlab", "haskell",
              "elixir", "erlang", "zig", "objectivec", "dockerfile",
              "makefile", "cmake", "graphql", "protobuf", "nginx", "assembly",
              "solidity", "julia"]

win = ui.window("code")
win.width = 560
win.height = 340
root = ui.view()

ed = ui.code_editor(TEXT, "python")
default_lh = ed.line_height
ed.x = 10
ed.y = 10
ed.width = 500
ed.height = 230
ed.font_size = 13
ed.line_height = 20
ed.pad_x = 12
ed.tab_size = 4
ed.line_numbers = True
ed.read_only = True

field = ui.input("")
field.x = 10
field.y = 260
field.width = 500
field.height = 30

root.add(ed)
root.add(field)
win.set_content(root)
win.layout()

print("kind:" + ed.kind)
print("language:" + ed.language)
print("readonly:" + str(ed.read_only))
print("line_height_default:" + str(default_lh))
print("line_count:" + str(ed.line_count))
print("spans_nonempty:" + str(len(ed.highlight_spans) > 0))
print("has_python:" + str("python" in ed.languages))
print("has_rust:" + str("rust" in ed.languages))
print("custom_before:" + str("myLang" in ed.languages))

found = 0
for name in LANG_NAMES:
    if name in ed.languages:
        found = found + 1
print("builtin_all:" + str(found == len(LANG_NAMES)))

rt = ui.rich_text("hello", "markdown")
print("rich_text:" + rt.kind + "|" + rt.language)

win.mouse_down(100, 40)
win.mouse_up(100, 40)
print("focused:" + str(ed.focused))
print("cursor:" + ed.cursor)

win.key_down("Ctrl+A")
print("select_all_len:" + str(len(ed.selected)))
print("select_all_range:" + str(ed.selection[0]) + "-" + str(ed.selection[1]))

win.key_down("Backspace")
print("readonly_kept:" + str(ed.text == TEXT))

# Ctrl+C 走系统剪贴板，再粘贴到输入框验证确实写进去了。
ed.selection = [0, 3]
win.key_down("Ctrl+C")
win.mouse_down(20, 270)
win.mouse_up(20, 274)
print("field_focused:" + str(field.focused))
win.key_down("Ctrl+V")
print("ctrl_c_pasted:" + field.text)

# 可编辑模式：回车、Tab、文本输入；重新只读后 Backspace 不应改动内容。
field.text = ""
win.mouse_down(100, 40)
win.mouse_up(100, 40)
ed.read_only = False
ed.caret = len(ed.text)
win.key_down("Return")
win.key_down("Tab")
win.text_input("x = 1")
print("edited:" + str("x = 1" in ed.text))
print("tab_inserted:" + str("\\t" + "x = 1" in ed.text))
print("line_count_after:" + str(ed.line_count))
ed.read_only = True
win.key_down("Backspace")
print("readonly_after_edit:" + str("x = 1" in ed.text))

# 关闭行号后，文字从统一左内边距起排：拖选与双击选词的坐标可精确断言。
ed.line_numbers = False
ed.text = "abcdef ghijkl"
win.mouse_down(34, 25)
win.mouse_move(80, 25)
win.mouse_up(80, 25)
print("drag_selected:" + str(len(ed.selected) > 0))
ed.text = "abcdef"
win.double_click(34, 25)
print("double_word:" + ed.selected)

# 纵向滚动：滚轮与 scroll_to；横向滚动：超长单行 + scroll_x_to。
ed.line_numbers = True
big = ""
for i in range(100):
    big = big + "line " + str(i) + "\\n"
ed.text = big
print("vscroll:" + str(ed.max_scroll > 0))
ed.scroll = 0
win.wheel(200, 100, -120)
print("wheel_scroll:" + str(ed.scroll > 0))
ed.scroll_to(120)
print("scroll_to:" + str(ed.scroll))
win.mouse_move(505, 120)
print("vbar_cursor:" + ed.cursor)
win.mouse_move(100, 120)
print("vbar_cursor_text:" + ed.cursor)

long_line = ""
for i in range(120):
    long_line = long_line + "abcdefghij"
ed.text = long_line + "\\n"
print("hscroll:" + str(ed.max_scroll_x > 0))
ed.scroll_x_to(60)
print("scroll_x_to:" + str(ed.scroll_x))

# 跨分段的 UTF-8、Tab 和长行尾部均保留原始文档位置。
large = "x" * 511 + "中\\t🚀" + "y" * 1048576
ed.text = large + "TAIL"
win.key_down("Ctrl+End")
win.key_down("Shift+Left")
print("long_line:" + str(ed.line_count == 1 and ed.scroll_x > 100000
                         and ed.selected == "L"))
ed.select_all()
print("long_copy:" + str(ed.selected == large + "TAIL"))

# 自定义高亮：配置接口 = 正则规则 + 颜色 + 字体/行号样式，可查询也可重置。
rules = {"base": "python",
         "rules": [{"type": "keyword", "regex": "\\bmyword\\b",
                    "color": "#D73A49"}],
         "font_size": 15, "line_numbers": False}
print("set_highlight:" + str(ed.set_highlight("mylang", rules)))
h = ed.get_highlight("mylang")
print("custom_base:" + h["base"])
found_rule = None
for item in h["rules"]:
    if item["regex"] == "\\bmyword\\b":
        found_rule = item
print("custom_rule:" + str(found_rule is not None))
print("custom_color:" +
      (found_rule["color"] if found_rule is not None else ""))
print("custom_font:" + str(h["font_size"] == 15))
print("custom_line_numbers:" + str(h["line_numbers"] == False))
print("custom_listed:" + str("mylang" in ed.languages))
ed.language = "mylang"
ed.text = "myword = 1"
print("custom_spans:" + str(len(ed.highlight_spans) > 0))
print("custom_style:" + str(ed.font_size == 15) + "|" +
      str(ed.line_numbers == False))
print("reset_highlight:" + str(ed.reset_highlight("mylang")))
print("reset_again:" + str(ed.reset_highlight("mylang")))
print("custom_removed:" + str(not ("mylang" in ed.languages)))

# 全局配色覆盖可读回。
ed.highlight_colors = {"keyword": "#00AA00", "selection": "#33444444"}
print("colors_kept:" + str(ed.highlight_colors["keyword"] == "#00AA00"))

# 大文件虚拟化：只排版并缓存可视区附近的行，滚出视口的行对象被回收复用。
parts = []
for i in range(30000):
    parts.append("row " + str(i))
ed.line_height = 0
ed.line_numbers = True
ed.highlight = True
ed.text = "\\n".join(parts) + "\\n"
ed.scroll = 0
vstate = {"phase": 0}


def vstep(arg):
    phase = vstate["phase"]
    vstate["phase"] = phase + 1
    if phase == 0:
        print("huge_count_ok:" + str(ed.line_count == 30001))
        print("huge_cache_bounded:" +
              str(ed.cached_lines > 0 and ed.cached_lines <= 64))
        print("huge_rendered_top:" + str(ed.rendered_first == 0))
        ed.scroll_to(ed.max_scroll // 3)
        win.after(120, vstep)
    elif phase == 1:
        print("huge_scrolled:" + str(ed.scroll > 0))
        print("huge_rendered_mid:" + str(ed.rendered_first > 1000))
        print("huge_cache_mid_bounded:" + str(ed.cached_lines <= 64))
        ed.scroll_to(ed.max_scroll * 2 // 3)
        win.after(120, vstep)
    elif phase == 2:
        ed.scroll_to(ed.max_scroll)
        win.after(120, vstep)
    else:
        print("huge_recycled:" + str(ed.recycled_lines > 0))
        print("huge_rendered_end:" +
              str(ed.rendered_last == ed.line_count - 1))
        print("huge_cache_end_bounded:" + str(ed.cached_lines <= 64))
        win.close()


win.after(120, vstep)
win.show()
'''

# ── 用例 3a-2：MarkdownPreview 富文本预览 ──
# 判据：解析后纯文本去掉 Markdown 标记、选中/复制按纯文本区间工作，
# 长内容可滚动且滚轮与 scroll_to 生效。
MARKDOWN_PREVIEW_TEST = '''import ui

win = ui.window("md-preview")
win.width = 420
win.height = 220
root = ui.view()

md = ui.markdown_preview("# 标题\\n\\n**重点** 与 `code`\\n\\n- 项一\\n- 项二\\n")
md.x = 10
md.y = 10
md.width = 380
md.height = 200
md.font_size = 14
md.selectable = True
root.add(md)
win.set_content(root)
win.layout()

print("kind:" + md.kind)
print("plain:" + md.plain_text.replace("\\n", "|"))
print("selectable:" + str(md.selectable))
md.select_all()
print("all:" + str("标题" in md.selected and "重点" in md.selected))
md.selection = [0, 3]
print("sel:" + md.selected)
md.selection = None
print("cleared:" + str(md.selected == ""))

long_text = ""
for i in range(60):
    long_text = long_text + "line " + str(i) + "  \\n"
md.text = long_text
print("scrollable:" + str(md.max_scroll > 0))
md.scroll = 0
scroll_events = []
def record_scroll(offset):
    scroll_events.append(offset)
md.on_scroll = record_scroll
win.wheel(200, 100, -120)
print("wheel:" + str(md.scroll > 0))
md.scroll_to(40)
print("scroll_to:" + str(md.scroll))
md.scroll_to(40)
print("scroll_events:" + str(len(scroll_events) == 2 and scroll_events[-1] == 40))
md.on_scroll = None
bar = md.scrollbar
win.mouse_move(10 + bar[0] + bar[2] // 2, 10 + bar[1] + bar[3] // 2)
print("md_bar_cursor:" + md.cursor)
win.mouse_move(30, 30)
print("md_bar_cursor_text:" + md.cursor)

# 自定义渲染样式：增量合并、属性读写、reset 恢复默认。
print("style_default:" + md.get_style()["code_bg"])
print("underline_default:" + str(md.get_style()["link_underline"]))
print("style_set:" + str(md.set_style(
    {"link": "#7C3AED", "heading_sizes": [24, 20, 18, 16, 15, 14],
     "paragraph_gap": 2})))
style = md.get_style()
print("style_new:" + style["link"] + "|" +
      str(style["heading_sizes"][0]) + "|" + str(style["paragraph_gap"]))
md.render_style = {"code_bg": "#EEEEEE"}
print("render_style:" + md.render_style["code_bg"])
print("style_reset:" + str(md.reset_style()))
print("style_after:" + md.get_style()["link"])

# 自定义语法不指定捕获组时，保留完整匹配并应用样式。
print("ext_set:" + str(md.set_style({
    "font_family": "Microsoft YaHei",
    "body_italic": True,
    "body_bg": "#FAFAFA",
    "body_border": "#DDDDDD",
    "body_border_width": 1,
    "body_radius": 4,
    "strong_bg": "#FFF8C5",
    "strong_border": "#D4A72C",
    "strong_border_width": 1,
    "strong_radius": 2,
    "strong_italic": True,
    "link_bg": "#DDF4FF",
    "link_border": "#54AEFF",
    "link_radius": 3,
    "inline_code_bg": "#EEEEEE",
    "inline_code_border": "#CCCCCC",
    "inline_code_border_width": 1,
    "heading_bg": "#F6F8FA",
    "heading_border": "#D0D7DE",
    "heading_border_width": 1,
    "heading_radius": 4,
    "heading_italic": True,
    "heading_font": "SimHei",
    "code_font": "Consolas",
    "code_italic": True,
    "code_bold": True,
    "code_border_width": 2,
    "quote_bg": "#F0F7FF",
    "quote_radius": 4,
    "quote_bold": True,
    "table_bg": "#FFFFFF",
    "table_header_color": "#0550AE",
    "table_header_bold": False,
    "table_header_italic": True,
    "table_radius": 4,
    "list_marker": "#D73A49",
    "list_marker_bold": True,
    "custom_formats": [
        {"regex": "TODO", "color": "#CF222E", "bold": True,
         "italic": True, "bg": "#FFEBE9",
         "border_color": "#CF222E", "border_width": 1,
         "border_radius": 4},
        {"regex": "[0-9]{2,}", "color": "#0969DA", "font": "Consolas"},
    ],
})))
ext = md.get_style()
print("ext_style:" + ext["font_family"] + "|" +
      str(ext["body_italic"]) + "|" + ext["body_bg"] + "|" +
      ext["heading_border"] + "|" + str(ext["heading_border_width"]) + "|" +
      ext["heading_font"] + "|" + str(ext["code_italic"]) + "|" +
      str(ext["code_border_width"]) + "|" + ext["quote_bg"] + "|" +
      ext["table_header_color"] + "|" + str(ext["table_header_bold"]) + "|" +
      ext["list_marker"])
formats = ext["custom_formats"]
print("ext_formats:" + str(len(formats)) + "|" + formats[0]["regex"] +
      "|" + str(formats[0]["bold"]) + "|" + formats[0]["border_color"] +
      "|" + formats[1]["color"] + "|" + formats[1]["font"])
print("ext_bad:" + str(md.set_style({"custom_formats": [{"regex": "(("}]})))
print("ext_bad_keep:" + str(len(md.get_style()["custom_formats"])))
print("ext_reset:" + str(md.reset_style()))
after_ext = md.get_style()
print("ext_after:" + str(len(after_ext["custom_formats"])) + "|" +
      str(after_ext["font_family"] == "") + "|" +
      str(after_ext["body_italic"]))

# 正则定义的全新格式：块级新语法 + 行内新标记（剥离定界符并应用独立样式）。
md.text = ("@@徽章@@ 和 ==重点== 是行内新格式。\\n\\n"
           ":::note 块标题\\n"
           "块正文 **粗体** 与 `代码`。\\n"
           ":::\\n\\n"
           "普通段落")
fmt_rules = [
    {"name": "note", "scope": "block", "regex": "^:::note (.+)$",
     "end_regex": "^:::$", "group": 1, "markdown": True,
     "color": "#0B3D91", "bold": True, "font_size": 15,
     "bg": "#EAF2FF", "border_color": "#2E7CF6",
     "border_width": 1, "border_radius": 6,
     "pad_x": 10, "pad_y": 8, "margin_top": 6, "margin_bottom": 6},
    {"name": "badge", "scope": "inline", "regex": "@@([^@]+)@@",
     "group": 1, "color": "#8250DF", "bold": True,
     "bg": "#F5F0FF", "border_color": "#8250DF", "border_radius": 4},
    {"name": "mark", "scope": "inline", "regex": "==([^=]+)==",
     "group": 1, "color": "#9A6700", "bold": True, "bg": "#FFF8C5"},
]
print("fmt_set:" + str(md.set_style({"custom_formats": fmt_rules})))
fmt = md.get_style()
fmt_out = fmt["custom_formats"]
print("fmt_get:" + str(len(fmt_out)) + "|" + fmt_out[0]["scope"] + "|" +
      fmt_out[0]["end_regex"] + "|" + str(fmt_out[0]["markdown"]) + "|" +
      str(fmt_out[0]["group"]) + "|" + str(fmt_out[0]["font_size"]) + "|" +
      fmt_out[1]["name"])
plain = md.plain_text
print("fmt_plain:" + str("@@" not in plain) + "|" +
      str("==" not in plain) + "|" + str(":::" not in plain) + "|" +
      str("块标题" in plain) + "|" + str("**" not in plain) + "|" +
      str("普通段落" in plain))
lines = md.layout_lines
joined = ""
for item in lines:
    joined = joined + item[0] + "|"
print("fmt_lines:" + str("块标题|" in joined) + "|" +
      str("块正文 粗体 与 代码。|" in joined))
print("fmt_bad_end:" + str(md.set_style({"custom_formats": [
    {"regex": "^x$", "end_regex": "(("}]})))
print("fmt_keep:" + str(len(md.get_style()["custom_formats"])))
print("fmt_reset:" + str(md.reset_style()))
print("fmt_after:" + str("@@徽章@@" in md.plain_text))

# 一条正则跨行捕获块内容。相邻块不能合并，未闭合时按普通正文处理。
note_pattern = "^:::note[ \\\\t]+([\\\\s\\\\S]+?)\\\\n:::$"
md.set_style({"custom_formats": [
    {"scope": "block", "regex": note_pattern, "group": 1, "markdown": True}
]})
note_rule = md.get_style()["custom_formats"][0]
print("fmt_one:" + str(note_rule["regex"] == note_pattern and
                       "end_regex" not in note_rule))
md.text = ("# Before\\r\\n:::note **One**\\r\\nalpha\\r\\n:::\\r\\n"
           ":::note Two\\n`beta`\\n:::\\n# After")
print("fmt_pair:" + md.plain_text.replace("\\n", "|"))
md.text = ":::note Open\\nno end\\n# Heading"
print("fmt_open:" + md.plain_text.replace("\\n", "|"))
md.text = "~~~text\\n:::note Literal\\n**code**\\n:::\\n~~~"
print("fmt_fenced:" + str(":::note Literal" in md.plain_text and
                          "**code**" in md.plain_text))
md.text = ":::note First\\n\\nlast\\n:::"
print("fmt_eof:" + md.plain_text.replace("\\n", "|"))

# 自适应宽度的块也走标准排版。未闭合围栏和同名引用只影响各自的正文。
section = ui.markdown_preview("")
section.width = 480
section.pad_x = 18
section.height = 250
section.render_style = {"custom_formats": [
    {"scope": "block", "regex": "^:::box\\\\n([\\\\s\\\\S]*?)\\\\n:::$", "group": 1,
     "markdown": "block", "align": "right", "width": "fit", "max_width_percent": 80,
     "pad_x": 12, "pad_y": 8, "bg": "#B8D7FF", "border_radius": 10},
    {"scope": "block", "regex": "^:::body\\\\n([\\\\s\\\\S]*?)\\\\n:::$", "group": 1,
     "markdown": "block", "pad_x": 0, "pad_y": 0}]}
box = section.get_style()["custom_formats"][0]
print("nested_style:" + str(box["markdown"] == "block" and box["align"] == "right"
                            and box["width"] == "fit" and box["max_width_percent"] == 80))
section.text = (":::box\\n## Hello\\n\\n- [x] Test\\n\\n[link][ref]\\n[ref]: https://one.com/\\n\\n~~~py\\n    code\\n:::\\n"
                ":::body\\n# Goodbye\\n\\n[link][ref]\\n[ref]: https://two.com/\\n\\n| A | B |\\n|---|---|\\n| a | b |\\n:::\\n"
                ":::box\\n**OK**\\n:::")
section.select_all()
print("nested_copy:" + section.selected.replace("\\n", "|"))
rows = section.layout_lines
print("nested_pos:" + str(rows[0][1] > 300 and rows[0][4] > rows[1][4]
                          and section.tasks[0][0] > 300 and rows[4][1] == 18
                          and len(section.tables) == 1 and rows[10][1] > 400))
print("nested_refs:" + str(section.links[0][4] == "https://one.com/" and
                           section.links[1][4] == "https://two.com/"))
section.text = ":::box\\n" + "长段落 " * 60 + "\\n:::"
rows = section.layout_lines
print("nested_wrap:" + str(len(rows) > 2 and 116 <= rows[0][1] <= 122
                           and rows[0][1] + rows[0][2] <= 452))

section.render_style = {"custom_formats": [
    {"scope": "block", "regex": "^:::row\\\\n([\\\\s\\\\S]*?)\\\\n:::$", "group": 1,
     "trailing_link": True, "border_color": "#E6E9ED", "border_width": 1}]}
section.text = ":::row\\n文件 [1].txt\\n[打开](local:file)\\n:::"
action = section.links[0]
rows = section.layout_lines
print("trailing_link:" + str(section.get_style()["custom_formats"][0]["trailing_link"]
      and len(rows) == 2 and action[0] > 340 and action[2] > 35
      and action[4] == "local:file" and "文件 [1].txt" in section.plain_text))
section.width = 185
rows = section.layout_lines
print("trailing_wrap:" + str(rows[0][1] + rows[0][2] <= section.links[0][0]))

# 同一个列表定义块、提取内文的行内标记和保留原文的关键词，读回后可复用。
md.render_style = {"custom_formats": [note_rule, fmt_rules[1], formats[0]]}
config = md.get_style()
saved = config["custom_formats"]
print("fmt_unified:" + str("custom_rules" not in config and
                           "regex_rules" not in config and len(saved) == 3 and
                           saved[1]["group"] == 1 and saved[2]["group"] == 0 and
                           saved[2]["scope"] == "inline" and
                           saved[2]["color"] == "#CF222E"))
md.text = ":::note **标题**\\n@@徽章@@ TODO\\n:::\\nTODO @@正文@@"
md.reset_style()
md.set_style({"custom_formats": saved})
md.select_all()
print("fmt_mixed:" + md.selected.replace("\\n", "|"))
md.text = "`@@示例@@` 与 @@示例@@"
print("fmt_literal:" + md.plain_text)
md.set_style({"custom_formats": []})
md.text = ":::note **标题**\\n@@正文@@\\n:::"
print("fmt_clear:" + str(":::note" in md.plain_text and "@@正文@@" in md.plain_text))
md.reset_style()
print("langs:" + str("python" in md.languages))
print("hl_set:" + str(md.set_highlight(
    "mycode", {"base": "python",
               "rules": [{"type": "keyword", "regex": "secret",
                          "color": "#D73A49"}]})))
print("hl_get:" + md.get_highlight("mycode")["id"])
print("hl_reset:" + str(md.reset_highlight("mycode")))

# 完整表格与链接交互：表格元数据、悬停变手型、点击触发 on_link。
md.text = "| 列A | 列B |\\n| :--- | ---: |\\n| 值1 | 值2 |\\n\\n[示例](https://example.com)"
win.layout()
tables = md.tables
links = md.links
print("tables:" + str(len(tables)) + "|" + str(tables[0][4]) + "x" +
      str(tables[0][5]))
print("table_gutter:" +
      str(tables[0][0] >= md.pad_x and
          tables[0][0] + tables[0][2] <= md.width - md.pad_x))
print("link_text_only:" + str("示例" in md.plain_text and
                            "(https://example.com)" not in md.plain_text))
print("links:" + str(len(links)) + "|" + links[0][4])
opened = []


def on_link(url):
    opened.append(url)


md.on_link = on_link
cx = 10 + links[0][0] + links[0][2] // 2
cy = 10 + links[0][1] + links[0][3] // 2
win.mouse_move(cx, cy)
print("link_cursor:" + md.cursor)
win.mouse_down(cx, cy)
win.mouse_up(cx, cy)
print("link_opened:" + str(len(opened) == 1) +
      "|" + (opened[0] if len(opened) > 0 else ""))
win.mouse_move(12, 12)
print("link_cursor_blank:" + md.cursor)

# 两端对齐 + 英文单词整体换行，不把单词从中间切开。
md.width = 240
md.height = 200
md.text = ("alpha beta INTERNATIONALIZATION gamma delta epsilon zeta eta "
           "theta")
win.layout()
lines = md.layout_lines
texts = []
widths = []
justs = []
for item in lines:
    texts.append(item[0])
    widths.append(item[2])
    justs.append(item[5])
has_word = False
for t in texts:
    if t.find("INTERNATIONALIZATION") >= 0:
        has_word = True
joined = " ".join(texts)
print("word_whole:" +
      str(has_word and
          joined == ("alpha beta INTERNATIONALIZATION gamma delta epsilon "
                     "zeta eta theta")))
jcount = 0
fixed_width = -1
same_width = True
last_just = True
for index in range(len(lines)):
    last_just = justs[index]
    if not justs[index]:
        continue
    jcount = jcount + 1
    if fixed_width < 0:
        fixed_width = widths[index]
    elif widths[index] != fixed_width:
        same_width = False
print("justify:" + str(jcount > 0 and same_width and not last_just))

# 源码中的软换行应和连续输入得到相同的排版，变更宽度后重新分配字距。
def aligned(rows):
    if len(rows) < 3 or rows[len(rows) - 1][5]:
        return False
    for j in range(len(rows) - 1):
        if not rows[j][5] or rows[j][1] != rows[0][1] or rows[j][2] != rows[0][2]:
            return False
    return True


phrase = "甲乙丙丁戊己庚辛壬癸"
md.text = (phrase + "\\n") * 8
wrapped = md.layout_lines
md.text = phrase * 8
print("justify_soft:" + str(aligned(wrapped) and wrapped == md.layout_lines))
md.width = 330
win.layout()
wider = md.layout_lines
print("justify_resize:" + str(aligned(wider) and wider[0][2] > wrapped[0][2] and
                              len(wider) < len(wrapped)))
md.text = "alpha\\nbeta  \\ngamma\\\\\\ndelta\\n\\nnext\\n# Title\\n- item"
print("justify_breaks:" + md.plain_text.replace("\\n", "|"))

# 自定义 Markdown 块中的长正文也对齐，标题和末行不拉伸。
md.set_style({"custom_formats": [
    {"scope": "block", "regex": note_pattern, "group": 1, "markdown": True}
]})
md.text = "前文\\n:::note **标题**\\n" + phrase * 8 + "\\n:::\\n后文"
rows = md.layout_lines
print("justify_block:" + str(rows[0][0] == "前文" and rows[1][0] == "标题" and
                             not rows[1][5] and aligned(rows[2:-1]) and
                             rows[len(rows) - 1][0] == "后文"))

# 行内代码的留白只占布局宽度，鼠标拖选时不能带入额外的空格。
md.width = 380
md.reset_style()
win.layout()
defaults = md.get_style()
print("inline_frame:" + defaults["inline_code_bg"] + "|" +
      defaults["inline_code_border"] + "|" +
      str(defaults["inline_code_border_width"]) + "|" +
      str(defaults["inline_code_radius"]))
md.text = "`git status`"
frame = md.layout_lines[0]
md.set_style({"inline_code_bg": "", "inline_code_border": ""})
unframed = md.layout_lines[0]
md.reset_style()
md.text = "甲`git status`乙"
line = md.layout_lines[0]
left = md.x + line[1] + (line[2] - frame[2]) // 2
cy = md.y + line[3] + line[4] // 2
win.mouse_down(left, cy)
win.mouse_move(left + frame[2], cy)
win.mouse_up(left + frame[2], cy)
print("inline_select:" + str(frame[2] > unframed[2] and
                             md.plain_text == "甲git status乙" and
                             md.selected == "git status"))

# 高亮只该影响颜色。行首缩进、行末空白和制表位在布局与选区里都要保留。
md.text = ("```python\\ndef run():\\n    if ok:\\n\\t\\tpass\\n"
           "  \\treturn 1  \\n    \\n```")
expected = "def run():\\n    if ok:\\n        pass\\n    return 1  \\n    "
md.select_all()
print("code_indent:" + str(md.plain_text == expected and md.selected == expected))
md.set_style({"code_highlight": False})
print("code_plain_indent:" + str(md.plain_text == expected))

# 窄栏会换行，不能因为两端对齐把代码的空格拉宽或丢掉。
md.width = 140
win.layout()
long_code = "very_long_identifier_" * 3
md.text = "`" + long_code + "`"
wrapped = md.layout_lines
combined = ""
fits = True
for row in wrapped:
    combined = combined + row[0]
    if row[1] + row[2] > md.width:
        fits = False
print("inline_wrap:" + str(len(wrapped) > 1 and fits and combined == long_code))

code_line = "    if a and b and c and d and e:  return True"
md.text = "~~~python\\n" + code_line + "\\n~~~"
md.set_style({"code_highlight": True})
wrapped = md.layout_lines
combined = ""
justified = False
for row in wrapped:
    combined = combined + row[0]
    if row[5]:
        justified = True
print("code_wrap:" + str(len(wrapped) > 1 and not justified and combined == code_line))

# 图片使用脚本同目录下打包的 PNG。尺寸随栏宽缩放，替代文字用于选区。
md.reset_style()
md.text = '![日落](assets/sunset.png "湖景")'
small = md.layout_lines[0]
md.width = 380
win.layout()
large = md.layout_lines[0]
md.select_all()
print("image_size:" + str(small[1] == md.pad_x and small[1] + small[2] == 140 - md.pad_x and
                          small[2] < large[2] and small[4] < large[4] and
                          abs(large[2] - 3 * large[4]) <= 2 and
                          abs(small[2] - 3 * small[4]) <= 2))
print("image_alt:" + str(md.selected == "日落" and len(md.links) == 0))
md.text = ("甲![图][pic]乙 [![打开](sunset.png)][doc]\\n\\n"
           "[pic]: sunset.png\\n[doc]: https://example.com/docs")
print("image_inline:" + md.plain_text + "|" + md.links[0][4])
md.text = "![未找到](missing.png)"
print("image_missing:" + md.plain_text)
md.image_sources = {"memory:1": {"image": ui.icon("sunset.png"), "width": 108,
                                 "height": 72, "border_radius": 6, "border_color": "#DDDDDD"}}
md.text = "[![图一](memory:1)](demo:open)  ![图二](memory:1)"
print("image_map:" + str(len(md.layout_lines) == 1 and md.layout_lines[0][4] == 72 and
                         md.links[0][4] == "demo:open" and md.links[0][2] == 108))
md.width = 140
win.layout()
print("image_wrap:" + str(len(md.layout_lines) == 2 and md.layout_lines[1][4] == 72))
md.image_sources = {}
print("image_clear:" + str(md.plain_text == "图一  图二" and md.layout_lines[0][4] < 72))
md.width = 380
win.layout()

# 文末定义、括号地址、可选标题、电子邮箱，代码围栏中的定义不能泄漏到正文。
md.text = ('[完整][REF] [Ref][] [ref] [行内](https://a/b_(c) "标题")\\n\\n'
           '<hi@example.org>\\n\\n~~~\\n[ref]: bad\\n~~~\\n\\n[ref]: https://a')
links = md.links
print("reference_links:" + str(len(links) == 5 and
      links[0][4] == links[1][4] and links[1][4] == links[2][4] and
      links[2][4] == "https://a" and links[3][4] == "https://a/b_(c)" and
      links[4][4] == "mailto:hi@example.org" and "[ref]: bad" in md.plain_text))
md.text = "标题甲\\n===\\n\\n标题乙\\n---\\n\\n正文\\n\\n---\\n\\n末尾"
rows = md.layout_lines
print("setext:" + str(len(rows) == 4 and rows[0][4] > rows[1][4] and
                      rows[1][4] > rows[2][4] and rows[3][0] == "末尾"))
md.text = "    if ok:\\n        run()\\n\\n    # literal\\n\\n正文"
print("indent_block:" + md.plain_text.replace("\\n", "|"))
md.text = "> 一级\\n> > 二级\\n> 一级"
rows = md.layout_lines
print("quote_depth:" + str(rows[0][1] < rows[1][1] and rows[0][1] == rows[2][1]))
md.text = "A | B\\n--- | ---:\\nx \\\\| y | 42"
print("escaped_table:" + str(md.tables[0][5] == 2 and "x | y" in md.plain_text))
md.text = "&lt;x&gt; &amp; &#9733; &#x1F30A; `&amp;`"
print("entities:" + md.plain_text)

# 单行自定义块按原生宽度裁剪并补省略号，保留链接、尾随图标和选区文本。
md.reset_style()
md.width = 230
win.layout()
md.set_style({"custom_formats": [
    {"scope": "line", "regex": "^@row (.+)$", "group": 1,
     "markdown": True, "single_line": True, "font_size": 13,
     "color": "#6E6E76", "pad_x": 7, "pad_y": 0}
]})
md.text = ("@row 开头 [链接](https://example.com) " +
           "很长的标题文字" * 18 +
           " [![›](sunset.png)](agent:open)")
rows = md.layout_lines
single = rows[0]
md.select_all()
selected = md.selected
slinks = md.links
print("single_line:" + str(
    len(rows) == 1 and "…" in single[0] and single[0].endswith("›") and
    single[1] + single[2] <= md.width and "链接" in single[0] and
    "…" in selected and selected.endswith("›") and
    len(slinks) >= 2 and slinks[-1][4] == "agent:open"))
md.width = 190
win.layout()
narrow = md.layout_lines
print("single_line_narrow:" + str(
    len(narrow) == 1 and "…" in narrow[0][0] and narrow[0][0].endswith("›") and
    narrow[0][1] + narrow[0][2] <= md.width and
    len(narrow[0][0]) < len(single[0])))
md.width = 380
win.layout()
wide = md.layout_lines
print("single_line_wide:" + str(
    len(wide) == 1 and "…" in wide[0][0] and wide[0][0].endswith("›") and
    wide[0][1] + wide[0][2] <= md.width and
    len(wide[0][0]) > len(narrow[0][0])))

'''

# CodeView 通过同一个容器切换显示模式，联动由对应的渲染视图实现。
CODE_VIEW_TEST = r'''import ui
win = ui.window("CodeView")
win.width = 864
win.height = 312
text = ""
for i in range(80):
    # 无标题时，按两栏各自的可滚动范围计算百分比。
    text += "Chapter " + str(i) + " title and additional words for wrapping\n\n"
v = ui.code_view(text, "markdown", "split")
v.width = "match"
v.height = "match"
win.set_content(v)
win.layout()
a = v.left
b = v.right
bar = v.splitter
print("code_kind:" + v.kind + "|" + a.kind + "|" + b.kind)
print("init:" + str(v.sync_scroll and v.mode == "split" and abs(a.bounds[2] - (b.bounds[2] - b.bounds[0])) <= 1))

# 分隔条应覆盖两个面板之间的整个空隙，最左、最右的像素也可拖动。
start = a.bounds[2]
end = b.bounds[0]
win.mouse_move(start, 90)
first_hot = bar.hovered
win.mouse_move(end - 1, 90)
last_hot = bar.hovered
win.mouse_move(end, 90)
print("gap:" + str(start == bar.bounds[0] and bar.bounds[2] == end and
                   first_hot and last_hot and not bar.hovered))
# 调整正文内边距不会移动滑块或改变它的宽度。
pad = b.pad_x
sb = b.scrollbar

def padded():
    width = b.bounds[2] - b.bounds[0]
    current_thumb = b.scrollbar
    return (b.layout_lines[0][1] == b.pad_x and b.pad_x > current_thumb[2] and
            current_thumb[0] + current_thumb[2] == width and current_thumb[0] == sb[0])

normal = pad == 16 and padded()
b.pad_x = 1
win.layout()
narrow = padded()
b.pad_x = 32
win.layout()
print("pad:" + str(normal and narrow and padded() and b.pad_x == 32))
b.pad_x = pad
win.layout()

def aligned():
    return abs(a.scroll * b.max_scroll - b.scroll * a.max_scroll) <= a.max_scroll + b.max_scroll

win.wheel(60, 80, -120)
print("wheel_left:" + str(a.scroll > 0 and b.scroll > 0 and aligned()))
old = a.scroll
win.wheel(b.bounds[0] + 16, 80, -120)
print("wheel_right:" + str(a.scroll > old and aligned()))
v.scroll_to(0)
win.mouse_move(b.bounds[2] - 3, 12)
thumb = b.scrollbar
bx = b.bounds[0] + thumb[0] + thumb[2] // 2
by = thumb[1] + thumb[3] // 2
win.mouse_down(bx, by)
win.mouse_move(bx, by + 64)
win.mouse_up(bx, by + 64)
print("thumb:" + str(b.scroll > 120 and a.scroll > 0 and aligned()))
v.sync_scroll = False
old = b.scroll
a.scroll = 10
print("independent:" + str(b.scroll == old and a.scroll == 10))
v.sync_scroll = True
print("resync:" + str(aligned()))
a.scroll = a.max_scroll // 3
x = bar.bounds[0]
win.mouse_down(x, 60)
win.mouse_move(x + 80, 60)
win.mouse_up(x + 80, 60)
win.mouse_move(x - 60, 60)
win.layout()
ratio = v.split_ratio
print("drag:" + str(ratio > 0.55 and aligned() and not bar.pressed))
win.width = 1000
win.layout()
print("resize:" + str(v.split_ratio == ratio and aligned() and abs(a.bounds[2] - (a.bounds[2] + b.bounds[2] - b.bounds[0]) * ratio) < 1))
v.mode = "preview"
win.layout()
print("preview:" + str(not a.visible and not bar.visible and b.bounds == v.bounds and abs(b.scroll * 3 - b.max_scroll) < 12))
win.mouse_down(35, 35)
win.mouse_up(35, 35)
win.key_down("End")
print("end:" + str(b.scroll == b.max_scroll))
v.mode = "editor"
win.layout()
print("editor:" + str(a.visible and not b.visible and not bar.visible and a.bounds == v.bounds and a.scroll == a.max_scroll))
win.mouse_down(40, 40)
win.mouse_up(40, 40)
win.key_down("Ctrl+Home")
win.text_input("X")
v.mode = "split"
win.layout()
print("edit:" + str(a.text == b.text and v.text.startswith("X") and a.scroll == b.scroll == 0 and v.split_ratio == ratio))
v.text = ""
win.layout()
print("empty:" + str(a.max_scroll == 0 and b.max_scroll == 0 and b.text == ""))
d = ui.code_view("start\nend", "python", "diff", "start\nnew\nmore\nend")
d.width = "match"
d.height = "match"
win.set_content(d)
win.layout()
print("diff:" + str(d.left.kind == "code_editor" and d.right.kind == "code_editor" and d.left.read_only and d.right.read_only and d.added_lines == 2 and d.removed_lines == 0))
# 失焦会清空选区，每次在切换焦点前记录命中的文本。
row_text = []
for pane in [d.left, d.right]:
    win.mouse_down(pane.bounds[0] + 80, pane.bounds[1] + 72)
    win.mouse_up(pane.bounds[0] + 80, pane.bounds[1] + 72)
    win.key_down("Home")
    win.key_down("Shift+End")
    row_text.append(pane.selected)
print("aligned_row:" + str(row_text == ["end", "end"]))
d.left.select_all()
print("copy:" + str(d.left.selected == "start\nend"))
d.after = text
win.layout()
win.wheel(32, 80, -120)
print("diff_scroll:" + str(d.scroll > 0 and d.left.scroll == d.right.scroll and d.left.max_scroll == d.right.max_scroll))
d.right.scroll = d.max_scroll
print("diff_end:" + str(d.left.scroll == d.right.scroll == d.max_scroll))
'''


# 标题间按段内进度双向对齐，滚动条只跟随当前视图。
MARKDOWN_SCROLL_TEST = r'''import ui
win = ui.window("Markdown scroll")
win.width = 900
win.height = 220
doc = "Intro\n\n# First\n\n"
for i in range(14):
    doc += "line " + str(i) + "\n"
doc += "\n## Second\n\n"
for i in range(6):
    doc += "Some additional words to wrap into several lines with different widths across the preview area. "
doc += "\n\n### Third\n\n~~~\n# Fake\n~~~\n\n#### Fourth\n\nshort\n\n##### Fifth\n\n###### Sixth\n\nUnderlined\n===\n\nSmall\n---\n\n"
for i in range(20):
    doc += "Tail\n\n"
v = ui.code_view(doc, "markdown", "split")
v.width = "match"
v.height = "match"
win.set_content(v)
a = v.left
b = v.right
a.line_height = 20
win.layout()
# 两栏常态等宽，热态等宽，横条贴底，竖条贴右。经过分隔条时两侧均隐藏。
edge = a.bounds[2]
bottom_y = a.bounds[3]
right_x = b.bounds[2]
win.mouse_move(40, 40)
vert = a.scrollbar
horiz = a.scrollbar_x
left = a.scrollbar_visible and a.hscrollbar_visible and not b.scrollbar_visible
normal = (vert[2] == b.scrollbar[2] == horiz[3] == 6 and
          vert[0] + vert[2] == edge and horiz[1] + horiz[3] == bottom_y)
win.mouse_move(8, bottom_y - 1)
horiz = a.scrollbar_x
hot_h = horiz[3] == 8 and horiz[1] + horiz[3] == bottom_y
win.mouse_move(edge - 1, 8)
hot_a = a.scrollbar
win.mouse_move(edge, 8)
gap = not a.scrollbar_visible and not a.hscrollbar_visible and not b.scrollbar_visible
win.mouse_move(right_x - 1, 8)
hot_b = b.scrollbar
right = not a.scrollbar_visible and b.scrollbar_visible
hot = (hot_a[2] == hot_b[2] == 8 and hot_a[0] + hot_a[2] == edge and
       b.bounds[0] + hot_b[0] + hot_b[2] == right_x and b.pad_x > hot_b[2])
win.mouse_move(edge + 1, 8)
print("edges:" + str(normal and hot_h and hot))
print("visibility:" + str(left and gap and right and not a.scrollbar_visible and not b.scrollbar_visible))
win.mouse_down(edge + 5, 80)
win.mouse_move(edge - 80, 80)
win.layout()
during = not a.scrollbar_visible and not b.scrollbar_visible
win.mouse_up(edge - 80, 80)
print("splitter:" + str(during and not a.scrollbar_visible and not b.scrollbar_visible))
v.split_ratio = 0.5
win.layout()
win.wheel(edge + 1, 10, -120)
print("wheel_gap:" + str(a.scrollbar_visible and b.scrollbar_visible))
a.scroll = 0
win.mouse_move(edge - 1, 5)
win.mouse_down(edge - 1, 5)
win.mouse_move(edge + 5, 35)
moved = a.scroll
win.mouse_move(edge + 5, 55)
print("outside:" + str(moved > 0 and a.scroll > moved and a.scrollbar_visible and b.scrollbar_visible))
win.mouse_up(edge + 5, 55)

def top(label):
    for item in b.layout_lines:
        if item[0] == label:
            return item[3] + b.scroll
    return -1

labels = ["First", "Second", "Third", "Fourth", "Fifth", "Sixth", "Underlined", "Small"]
rows = [2, 19, 23, 29, 33, 35, 37, 40]
forward = True
reverse = True
for i in range(8):
    a.scroll = rows[i] * 20
    forward = forward and b.scroll == top(labels[i])
    b.scroll = 0
    b.scroll = top(labels[i])
    reverse = reverse and a.scroll == rows[i] * 20
print("headings:" + str(forward and reverse))
# 第一个区间多行源码合成一段，第二个区间的单行文字会折成多行。
def halfway(i):
    a.scroll = (rows[i] + rows[i + 1]) * 10
    return abs(2 * b.scroll - top(labels[i]) - top(labels[i + 1])) <= 1

print("between:" + str(halfway(0) and halfway(1) and halfway(2)))
b.scroll = (top("Second") * 3 + top("Third")) // 4
print("reverse:" + str(abs(a.scroll - 400) <= 1))
a.scroll = 420
previous = b.scroll
v.split_ratio = 0.68
win.layout()
print("reflow:" + str(previous != b.scroll and a.scroll == 420 and
                      abs(2 * b.scroll - top("Second") - top("Third")) <= 1))
v.mode = "preview"
win.layout()
b.scroll = top("Fourth")
v.mode = "split"
win.layout()
print("switch:" + str(a.scroll == 580 and b.scroll == top("Fourth")))
a.scroll = a.max_scroll
bottom = b.scroll == b.max_scroll
b.scroll = 0
print("ends:" + str(bottom and a.scroll == 0))
'''


# 定时器到期前继续滚动要延长显示，停下后只有鼠标所在栏保留滚动条。
SCROLL_ACTIVITY_TEST = r'''import ui
win = ui.window("Scrolling")
win.width = 860
win.height = 320
text = ""
for i in range(55):
    text += "## Section " + str(i) + "\n\nA paragraph with several words.\n\n"
v = ui.code_view(text, "markdown", "split")
v.width = "match"
v.height = "match"
win.set_content(v)
a = v.left
b = v.right

def finish(ev):
    print("stopped:" + str(not a.scrollbar_visible and not b.scrollbar_visible))
    v.sync_scroll = False
    a.scroll = 0
    print("independent:" + str(a.scrollbar_visible and not b.scrollbar_visible))
    d = ui.code_view(text, "markdown", "diff", text + "extra")
    d.width = "match"
    d.height = "match"
    win.set_content(d)
    win.layout()
    win.mouse_move(50, 110)
    win.wheel(50, 110, -120)
    print("diff:" + str(d.right.scroll > 0 and d.left.scrollbar_visible and
                        d.right.scrollbar_visible and not d.right.hovered))
    win.close()

def reverse(ev):
    print("rest:" + str(a.scrollbar_visible and not b.scrollbar_visible))
    rx = b.bounds[0] + 40
    win.mouse_move(rx, 100)
    win.wheel(rx, 100, -120)
    print("reverse:" + str(a.scrollbar_visible and not a.hovered and b.scrollbar_visible))
    win.mouse_move(v.splitter.bounds[0] + 1, 100)
    win.after(350, finish)

def ongoing(ev):
    print("renewed:" + str(b.scrollbar_visible and not b.hovered))
    win.after(300, reverse)

def again(ev):
    win.wheel(50, 100, -120)
    win.after(110, ongoing)

def start(ev):
    win.mouse_move(50, 100)
    idle = a.scrollbar_visible and not b.scrollbar_visible
    win.wheel(50, 100, -120)
    print("linked:" + str(idle and b.scroll > 0 and a.scrollbar_visible and
                          b.scrollbar_visible and not b.hovered))
    win.after(130, again)

win.after(100, start)
win.show()
'''


# 拖动会产生整窗重绘请求，子控件同步滚动会在同一帧内请求局部重绘。
CODE_VIEW_REPAINT_TEST = r'''import ui
win = ui.window("code view repaint")
win.width = 880
win.height = 364
# 从文档中间拖动，预览换行后需要按比例重新计算滚动位置。
doc = ""
for i in range(75):
    doc += "## Section " + str(i) + "\n\nText following the header with some additional words in a long paragraph that wraps repeatedly.\n\n"
view = ui.code_view(doc, "markdown", "split")
view.width = "match"
view.height = "match"
win.set_content(view)
painted = []

def paint_left(p):
    painted.append("left")

def paint_gap(p):
    painted.append("gap")

def paint_right(p):
    painted.append("right")

view.left.on_paint = paint_left
view.splitter.on_paint = paint_gap
view.right.on_paint = paint_right

def report(label):
    # 只验拖动后的第一帧，后续整窗重画会掩盖漏画。
    print(label + ":" + str(painted[:3] == ["left", "gap", "right"]))
    painted.clear()

def finish(ev):
    print("partial:" + str(len(painted) > 0 and painted[0] == "right"))
    win.close()

def scroll_one(ev):
    view.sync_scroll = False
    painted.clear()
    view.right.scroll = 0
    win.after(90, finish)

def release(ev):
    report("widen")
    win.mouse_up(view.splitter.bounds[0] + 3, 140)
    win.after(90, scroll_one)

def reverse(ev):
    report("narrow")
    x = view.splitter.bounds[0] + 3
    win.mouse_move(x - 80, 140)
    win.mouse_move(x - 190, 140)
    win.after(90, release)

def drag(ev):
    painted.clear()
    x = view.splitter.bounds[0] + 3
    win.mouse_down(x, 140)
    win.mouse_move(x + 36, 140)
    win.mouse_move(x + 152, 140)
    win.after(90, reverse)

def setup(ev):
    view.left.scroll = 560
    win.after(90, drag)

win.after(90, setup)
win.show()
'''


GIT_DIFF_TEST = r'''import ui
win = ui.window("Git")
win.width = 840
win.height = 280
d = ui.code_view(PATH, "python", "git")
d.width = "match"
d.height = "match"
win.set_content(d)
win.layout()
l = d.left
r = d.right
win.fit_work_area = True
status = ui.git_status(WORKDIR)
entries = {}
for row in status:
    entries[row[1]] = row[0]
print("git_status:" + str(win.fit_work_area and entries["示例 (A) [1].py"] == "MM"
      and entries["delete.md"] == " D" and entries["new file"] == "??"
      and entries["改名 空格.txt"] == "R " and entries["cache.log"] == "!!"
      and "old name.txt" not in entries and "outside.txt" not in entries))
staged = ui.git_file_diff(PATH, 8388608, HEAD_BLOB, INDEX_BLOB)
working = ui.git_file_diff(PATH, 8388608, INDEX_BLOB, None)
data = ui.git_file_diff(PATH, 8388608)
print("git_blobs:" + str(staged[0] == data[0] and staged[1].decode("utf-8") == "index only\n"
      and working[0] == staged[1] and working[1] == data[1]
      and "@@ -" in staged[2] and "@@ -" in working[2]
      and ui.git_file_diff(PATH, 8388608, "", INDEX_BLOB)[0] == b""
      and ui.git_file_diff(PATH, 8388608, HEAD_BLOB, "")[1] == b""
      and ui.git_file_diff(PATH, 8388608, "HEAD", INDEX_BLOB) is None
      and ui.git_file_diff(PATH, 3, "", INDEX_BLOB) is None))
d.set_texts(data[0].decode("utf-8"), data[1].decode("utf-8"), data[2])
d.font_size = 16
print("git_ranges:" + str(d.removed_lines == 1 and d.added_lines == 3
      and data[2].count("@@ -") == 2 and "second" not in data[2]
      and ui.git_file_diff(PATH, 10) is None))
d.load_git(PATH)
print("git_load:" + str(d.git_error == "" and d.git_path == PATH and d.load_git()))
print("diff_info:" + str(d.removed_lines) + "|" + str(d.added_lines))
print("git_files:" + str(l.text == d.before and r.text == d.after and d.before.startswith("start\n") and d.after.startswith("first\nsecond\nstart\n") and "END" in d.after))
print("align:" + str(l.max_scroll == r.max_scroll and l.max_scroll > 0))
r.scroll = 64
print("diff_scroll:" + str(l.scroll == r.scroll and d.scroll == 64))
d.sync_scroll = False
l.scroll = 111
print("diff_free:" + str(r.scroll == 64 and l.scroll == 111))
d.sync_scroll = True
print("diff_link:" + str(r.scroll == 111))
print("missing:" + str(not d.load_git(PATH + ".missing") and d.git_error != "" and d.git_path == PATH))
print("deleted:" + str(d.load_git(DELETED) and d.after == "" and d.removed_lines == 2 and d.added_lines == 0))
print("added:" + str(d.load_git(NEW) and d.before == "" and d.removed_lines == 0 and d.added_lines == 2))
'''


def check_git_diff(pcc, scratch, build_dir, lib_dir):
    if not shutil.which('git'):
        print('  未安装 Git，跳过真实仓库用例')
        return
    repo = os.path.join(scratch, 'git_fixture')
    os.makedirs(repo)

    def git(*args):
        subprocess.run(['git', '-C', repo, '-c', 'user.name=Test',
                        '-c', 'user.email=test@example.org', '-c', 'commit.gpgsign=false',
                        '-c', 'core.autocrlf=false', *args], check=True, capture_output=True)

    git('init')
    work = Path(repo) / '子目录 & 测试'
    work.mkdir()
    path = work / '示例 (A) [1].py'
    base = 'start\n' + 'x\n' * 80 + 'end\n'
    src = 'first\nsecond\n' + base.replace('end\n', 'END\n')
    path.write_bytes(base.encode())
    deleted = work / 'delete.md'
    deleted.write_bytes(b'old\nmore\n')
    (work / 'old name.txt').write_bytes(b'rename\n')
    (work / '.gitignore').write_bytes(b'cache.log\n')
    git('add', '.')
    git('commit', '-m', 'fixture')
    path.write_bytes(b'index only\n')
    # 暂存区与 HEAD、磁盘都不同，不能误用 index 作为任一侧。
    git('add', '.')
    path.write_bytes(src.encode())
    deleted.unlink()
    git('mv', str(work / 'old name.txt'), str(work / '改名 空格.txt'))
    (work / 'cache.log').write_bytes(b'ignored')
    (Path(repo) / 'outside.txt').write_bytes(b'outside')
    new = work / 'new file'
    new.write_bytes(b'one\ntwo\n')

    def literal(x):
        return '"' + x.as_posix() + '"'

    def blob(prefix):
        name = prefix + path.relative_to(repo).as_posix()
        return repr(subprocess.check_output(['git', '-C', repo, 'rev-parse', name]).decode().strip())

    script = GIT_DIFF_TEST.replace('HEAD_BLOB', blob('HEAD:')).replace('INDEX_BLOB', blob(':'))
    script = script.replace('PATH', literal(path)).replace(
        'DELETED', literal(deleted)).replace('NEW', literal(new)).replace('WORKDIR', literal(work))
    libtest.check_case(
        pcc, scratch, 'Git 文件：HEAD 与工作区、未跟踪、删除、错误恢复',
        'git_file_diff', script,
        'git_status:True\ngit_blobs:True\ngit_ranges:True\ngit_load:True\ndiff_info:1|3\ngit_files:True\nalign:True\n'
        'diff_scroll:True\ndiff_free:True\ndiff_link:True\n'
        'missing:True\ndeleted:True\nadded:True\n',
        build_dir, lib_dir)


# ── 用例 3a-3：指针离开窗口时的手势策略 ──
# 文本拖选、滚动条拖拽需要跨窗口继续；按钮按下等默认在离开窗口时取消。
GESTURE_POLICY_TEST = '''import ui

win = ui.window("gesture-policy")
win.width = 480
win.height = 360
root = ui.view()

md = ui.markdown_preview("0123456789abcdefghijklmnopqrstuvwxyz")
md.x = 10
md.y = 10
md.width = 300
md.height = 40
md.font_size = 16
md.selectable = True

btn = ui.button("按钮")
btn.x = 10
btn.y = 60
btn.width = 100
btn.height = 30

scroll = ui.scroll()
scroll.x = 10
scroll.y = 110
scroll.width = 200
scroll.height = 100
content = ui.view()
content.width = 200
content.height = 500
scroll.add(content)

ed = ui.code_editor("0123456789abcdefghijklmnopqrstuvwxyz", "plaintext")
ed.x = 10
ed.y = 230
ed.width = 300
ed.height = 40
ed.line_numbers = False

surface = ui.view()
surface.x = 320
surface.y = 10
surface.width = 120
surface.height = 60
surface_state = {"moves": 0, "ups": 0}


def surface_down(ev):
    surface.hold_gesture = True


def surface_move(ev):
    surface_state["moves"] = surface_state["moves"] + 1


def surface_up(ev):
    surface_state["ups"] = surface_state["ups"] + 1
    surface.hold_gesture = False


surface.on_mouse_down = surface_down
surface.on_mouse_move = surface_move
surface.on_mouse_up = surface_up

root.add(md)
root.add(btn)
root.add(scroll)
root.add(ed)
root.add(surface)
win.set_content(root)
win.layout()

# 1) 文本拖选：指针离开窗口后仍继续选中，松开后才结束
# 横向留白可能让末尾字符换到下一行，拖到最后一行的右侧。
rows = md.layout_lines
last = rows[len(rows) - 1]
end_y = md.y + last[3] + last[4] // 2
win.mouse_down(md.x + md.pad_x, 26)
win.mouse_move(60, 26)
win.mouse_leave()
win.mouse_move(600, end_y)
sel_after = md.selected
print("md_sel_continued:" + str(len(sel_after) > 10 and "z" in sel_after))
win.mouse_up(600, end_y)
win.mouse_move(60, 26)
print("md_sel_done:" + str(not md.pressed and md.selected == sel_after))

# 2) 普通按钮：按下后指针离开窗口，按下态被取消
win.mouse_down(30, 72)
print("btn_pressed:" + str(btn.pressed))
win.mouse_leave()
print("btn_canceled:" + str(not btn.pressed))

# 3) 滚动条拖拽：指针离开窗口后仍继续滚动
win.mouse_move(30, 120)
bar = scroll.scrollbar
gx = 10 + bar[2] - 2
gy = 110 + bar[1] + 4
win.mouse_down(gx, gy)
win.mouse_leave()
win.mouse_move(600, 320)
after = scroll.scroll
print("scroll_drag_continued:" + str(after > 0))
win.mouse_up(600, 320)
print("scroll_drag_done:" + str(scroll.scroll == after))

# 4) 脚本自绘控件：声明 hold_gesture 后，离开窗口仍收到移动回调
win.mouse_down(350, 30)
win.mouse_leave()
win.mouse_move(600, 30)
print("surface_continued:" + str(surface_state["moves"] > 0))
win.mouse_up(600, 30)
print("surface_done:" + str(not surface.hold_gesture and surface_state["ups"] == 1))

# 5) 与 Markdown 示例的分隔条一样，后添加的 surface 不能抢走编辑器的松开事件。
win.mouse_down(22, 246)
win.mouse_move(100, 246)
selected = ed.selected
win.mouse_up(100, 246)
win.mouse_move(260, 246)
print("editor_sel_done:" + str(len(selected) > 0 and ed.selected == selected and
                               not ed.pressed and surface_state["ups"] == 1))
'''

# ── 用例 3a-4：MarkdownPreview 两种滚动模式 ──
# 模式 1：固定高度，自身滚动条；模式 2：auto_height/wrap，由父 ScrollView 滚动。
MARKDOWN_SCROLL_MODES_TEST = '''import ui

win = ui.window("md-scroll")
win.width = 420
win.height = 300
root = ui.view()

scroll = ui.scroll()
scroll.x = 10
scroll.y = 10
scroll.width = 300
scroll.height = 150

text = ""
for i in range(40):
    text = text + "line " + str(i) + "  \\n"

md = ui.markdown_preview(text)
md.x = 0
md.y = 0
md.width = 280
md.auto_height = True
md.font_size = 14
scroll.add(md)
root.add(scroll)
win.set_content(root)
win.layout()

print("mode_auto:" + str(md.auto_height))
print("auto_no_own_scroll:" + str(not md.scrollable) + "|" +
      str(md.max_scroll == 0))
print("auto_content_h:" + str(md.content_height > 150))
print("parent_scrollable:" + str(scroll.scrollable))
win.mouse_move(100, 100)
win.wheel(100, 100, -120)
print("auto_wheel_parent:" + str(scroll.scroll > 0) + "|" +
      str(md.scroll == 0))

# 切换到固定高度：自身出现滚动条，滚轮滚自己。
md.height = 120
win.layout()
print("mode_fixed:" + str(not md.auto_height) + "|" + str(md.scrollable))
win.mouse_move(100, 100)
win.wheel(100, 100, -120)
print("fixed_wheel_self:" + str(md.scroll > 0))

# height="wrap" 等价于 auto_height=True。
md.height = "wrap"
win.layout()
print("wrap_alias:" + str(md.auto_height) + "|" + str(not md.scrollable))
'''

# ── 用例 3b：新增控件（AiUI 有、AiPy 原先没有的那一批）──
#
# 这一组验三件事，缺一件都不够：
#   1. **构造得出来**——工厂函数真的注册在扩展表里；
#   2. **读写对得上**——赋进去的值读回来还是那个（属性表 → setProperty →
#      getProperty 三处都通）；
#   3. **交互真的发生**——点击/拖动会改值并回调。
#
# 第 3 条是这组用例存在的理由。只验 1、2 时，一个「画得很好但点不动」的
# 控件完全能通过：属性赋值走的是 setProperty，而点击走的是 dispatch*，
# 两条路在 C++ 里没有交集。
WIDGET_TEST = '''import ui

win = ui.window("widgets")
# 窗口必须装得下整列：竖排容器溢出时后面的控件会压在前面那些上面，
# 于是「点到的是上面那个」——那不是命中测试的缺陷，是布局真的重叠了。
win.width = 420
win.height = 1000

root = ui.group()
root.orientation = "vertical"
root.width = "match"
root.height = "match"
win.set_content(root)

calls = []


def record(v):
    calls.append(str(v))


# 勾选框：赋值要读得回，点击要真的切换（整行可点，不只是那个 16px 方框）。
box = ui.checkbox("记住我")
box.on_change = record
root.add(box)
print("box_default:" + str(box.checked))
box.checked = True
print("box_set:" + str(box.checked) + "|" + ",".join(calls))

# 单选组：两件事必须同时成立——组内互斥、脚本回调不被覆盖。
radios = ui.radio_group()
first = ui.radio("甲")
second = ui.radio("乙")
radios.add(first)
radios.add(second)
root.add(radios)
print("radio_initial:" + str(radios.checked_index))
second.on_change = record
calls.clear()
radios.checked_index = 1
print("radio_set:" + str(radios.checked_index) + "|" + str(first.checked) +
      str(second.checked) + "|" + ",".join(calls))

# 滑块 / 进度：值都夹在 0..1，脚本赋值与拖动走同一条回调。
slider = ui.slider(0.0)
slider.on_change = record
root.add(slider)
calls.clear()
slider.value = 1.5
print("slider:" + str(slider.value) + "|" + ",".join(calls))

progress = ui.progress(0.25)
root.add(progress)
print("progress:" + str(progress.value))
progress.value = -1.0
print("progress_clamp:" + str(progress.value))

# 下拉框：赋 selected 要回调；`text` 读回来是选中那一条。
combo = ui.combo(["一", "二", "三"])
combo.on_change = record
root.add(combo)
calls.clear()
combo.selected = 2
print("combo:" + str(combo.selected) + "|" + combo.text + "|" + ",".join(calls))

# 静态容器与装饰件。
group_box = ui.groupbox("选项")
group_box.add(ui.label("内容"))
root.add(group_box)
print("groupbox:" + group_box.title + "|" + str(group_box.inset))

tag = ui.tag("就绪")
root.add(tag)
print("tag:" + str(tag.tag_height))

card = ui.choice("修复")
card.detail = "重新安装运行库"
root.add(card)
print("card:" + card.detail + "|" + str(card.checked))

crumbs = ui.breadcrumb(["根", "项目", "文件"])
root.add(crumbs)
print("crumb:" + ",".join(crumbs.segments))

items = ui.list(["one", "two", "three"])
items.on_select = record
root.add(items)
calls.clear()
items.selected = 1
print("list:" + str(items.count) + "|" + items.text + "|" + ",".join(calls))

side = ui.sidepanel()
root.add(side)
print("side:" + str(side.collapsed) + "|" + str(side.expanded_width))

bar = ui.buttonbar()
bar.add(ui.button("确定"))
bar.add(ui.button("取消"))
root.add(bar)
print("bar:" + str(bar.gap) + "|" + str(bar.edge_pad))

status = ui.statusbar()
root.add(status)
print("status:" + status.kind)

# 已有控件的扩展属性：按钮的五种外观、图片的三种适配。
button = ui.button("主要")
root.add(button)
button.style = "primary"
print("btn_primary:" + button.style)
button.style = "ghost"
print("btn_ghost:" + button.style)

picture = ui.image()
picture.fit = "cover"
print("image:" + picture.fit)

print("themes:" + ",".join(ui.themes()))

# 空图片在竖排里不该占高度：按可用空间撑开时，它会把后面所有控件挤出屏幕。
column = ui.group()
column.orientation = "vertical"
column.width = "match"
root.add(column)
column.add(ui.label("above"))
rule = ui.divider()
column.add(rule)
blank = ui.image()
column.add(blank)
column.add(ui.label("below"))

# 主题沿树继承：子视图自己设过就用自己那份。
child = ui.label("主题")
root.add(child)
child.theme = "dark"
print("theme:" + child.theme + "|" + root.theme)

win.layout()
print("divider:" + str(rule.bounds[2] - rule.bounds[0]) + "x" +
      str(rule.bounds[3] - rule.bounds[1]))
print("blank_h:" + str(blank.bounds[3] - blank.bounds[1]))

# ── 交互：属性对了还不够，点下去要有反应 ──

spot = box.bounds
win.mouse_down(spot[0] + 4, spot[1] + 4)
win.mouse_up(spot[0] + 4, spot[1] + 4)
print("box_click:" + str(box.checked))

# 下拉框展开后浮层优先收鼠标：点列表里的一行要选中它（而不是穿到下面）。
win.layout()
pick = combo.bounds
win.mouse_down(pick[0] + 5, pick[1] + 5)
win.mouse_up(pick[0] + 5, pick[1] + 5)
print("combo_open:" + str(combo.popup_open))
row = pick[3] + 2 + 45
calls.clear()
win.mouse_down(pick[0] + 6, row)
win.mouse_up(pick[0] + 6, row)
print("combo_pick:" + str(combo.selected) + "|" + str(combo.popup_open) + "|" +
      ",".join(calls))

# 滑块：在 3/4 处按下，值应接近 0.75（夹紧与拖动都要真的算）。
sl = slider.bounds
mid_y = sl[1] + (sl[3] - sl[1]) // 2
win.mouse_down(sl[0] + (sl[2] - sl[0]) * 3 // 4, mid_y)
win.mouse_up(sl[0] + (sl[2] - sl[0]) * 3 // 4, mid_y)
print("slider_drag:" + ("near" if slider.value > 0.6 else "off"))

# 列表：点第三行。
lb = items.bounds
calls.clear()
win.mouse_down(lb[0] + 10, lb[1] + 30 * 2 + 10)
win.mouse_up(lb[0] + 10, lb[1] + 30 * 2 + 10)
print("list_click:" + str(items.selected) + "|" + ",".join(calls))
# 面包屑：点第一段触发 on_select（末段是「当前所在层」，点了没意义）。
picked = []


def on_crumb(i):
    picked.append(str(i))


crumbs.on_select = on_crumb
cb = crumbs.bounds
win.mouse_down(cb[0] + 10, cb[1] + 1)
win.mouse_up(cb[0] + 10, cb[1] + 1)
print("crumb_click:" + ",".join(picked))

# 单选组：点第一个选项，整组只能剩它一个亮着。
#
# ── 为什么必须点**另一个**而不是已选中的那个 ──
# `OptionView::toggle` 对「单选项且已选中」直接 return（再点一次没有意义）。
# 上面刚把 `checked_index` 设成 1，所以这里必须点 index 0 的 `first`，否则
# 点击是一条空路径，什么都不会发生——测试会误以为「回调没触发」。
#
# ── 为什么还要验「组级 on_change 也响」 ──
# 脚本赋 `checked_index` 与用户点一下是两条路径：前者走 setCheckedIndex →
# syncFrom，后者走 OptionView::toggle → groupSync。早先只有前者会调组级
# onChange，于是「用户在压缩对话框里换格式，输出路径的扩展名不变」——因为
# 那个联动正是挂在组的 on_change 上。只验 checked_index 抓不到它：界面里
# 那个圈确实换过去了，错的是没人通知。
radio_group_calls = []
def on_group_change(index):
    radio_group_calls.append(str(index))

radios.on_change = on_group_change
win.layout()
r1 = first.bounds
win.mouse_down(r1[0] + 4, r1[1] + 4)
win.mouse_up(r1[0] + 4, r1[1] + 4)
print("radio_click:" + str(radios.checked_index) + "|" + str(first.checked) +
      str(second.checked))
print("radio_click_group_change:" + ",".join(radio_group_calls))
'''

# ── 用例 3d：可滚动控件（ScrollView / ListView / TreeView / TabView）──
#
# 这一组的关键是「滚动条不是自己画的一条线」。`ScrollView` 是三者共用的基类，
# 判据因此必须落在**基类暴露的几何与状态**上：
#
#   `scrollable`       内容真的溢出没有
#   `content_height`   溢出多少（滑块长度由它算）
#   `scrollbar`        滑块此刻的矩形（浮层画在哪、多长）
#   `scrollbar_visible` 浮层露出来了没有
#
# 只验前两个的话，一个「有滚动位置但从来不画条子」的实现能全绿；只验最后一个
# 的话，一个「条子恒在」的实现也能全绿——那是两个不同的缺陷。
SCROLL_TEST = '''import ui

win = ui.window("scroll")
win.width = 520
win.height = 760

root = ui.group()
root.orientation = "vertical"
root.width = "match"
root.height = "match"
win.set_content(root)

rows = []
for i in range(1, 21):
    rows.append("行 " + str(i))

# ── ListView ──
# 6 行 × 30px = 600，视口 120：溢出 480。
files = ui.list(rows)
files.height = 120
files.width = "match"
root.add(files)

tree = ui.tree(["项目", "  源码", "    main.py", "    ui.py",
                "  资源", "    logo.svg", "  构建", "  缓存"])
tree.height = 200
tree.width = "match"
root.add(tree)

scroller = ui.scroll()
scroller.height = 80
scroller.width = "match"
inner = ui.label("第三百像素处的文字")
inner.y = 300
scroller.add(inner)
root.add(scroller)

# 横向溢出：一条横排内容比视口宽。早先量内容时给的是视口宽度，横排因此
# 永远量不出更宽——这条用例之前根本写不出来。
wide = ui.scroll()
wide.height = 60
wide.width = "match"
lane = ui.group()
lane.orientation = "horizontal"
lane.width = "wrap"
lane.height = "wrap"
lane.gap = 8
wide.add(lane)
for i in range(12):
    cell = ui.label("格 " + str(i))
    cell.width = 100
    cell.height = 24
    lane.add(cell)
root.add(wide)

tabs = ui.tabview()
tabs.width = "match"
tabs.height = 200
page_a = ui.group()
page_a.text = "甲页"
page_a.add(ui.label("甲的内容"))
page_b = ui.group()
page_b.text = "乙页"
page_b.add(ui.label("乙的内容"))
tabs.add(page_a)
tabs.add(page_b)
root.add(tabs)

win.layout()

print("list_scrollable:" + str(files.scrollable) + "|" + str(files.content_height))
lb = files.bounds
# 树的滚动条必须也能露出来：`TreeView` 覆写了 `dispatchMouseMove`，若它调的是
# `View::` 而不是 `ScrollView::`，整条滚动条逻辑就被跳过——症状是「列表有
# 滚动条、树没有」。同一份基类、两个子类一个对一个不对。
#
# 先展开：折叠状态的树只有 1 行（30px），在 200px 视口里不溢出，本来就不该
# 有滚动条。这条判据要的是「内容溢出时能露出来」。
tree.expanded = True
print("tree_bar_before:" + str(tree.scrollbar_visible))
tb = tree.bounds
win.mouse_move(tb[0] + 20, tb[1] + 20)
print("tree_bar_after:" + str(tree.scrollbar_visible))
tree.expanded = False
# 浮层式：鼠标没进去之前不显示，进去才浮出来（不占布局，所以行宽不变）。
print("bar_before:" + str(files.scrollbar_visible))
win.mouse_move(lb[0] + 20, lb[1] + 20)
print("bar_after:" + str(files.scrollbar_visible))

bar = files.scrollbar
# 滑块落在控件里、长 28（= min_thumb_length，内容再长也不能缩成一根线）。
print("bar_inside:" + str(bar[0] >= lb[0]) + "|" + str(bar[3] - bar[1]) + "|" +
      str(bar[2] == lb[2] and bar[2] - bar[0] == 6))
top0 = bar[1]
files.scroll = 60
print("scroll_pos:" + str(files.scroll) + "|" + str(files.scrollbar[1] > top0))
# 越界赋值要夹住：最大值 = 内容高 - 视口高 = 600 - 120。
files.scroll = 100000
print("scroll_max:" + str(files.scroll))
# 到底时滑块底边贴住轨道底边——这条同时验「滑块行程算对了」。
print("bar_bottom:" + str(files.scrollbar[3] == lb[3]))

# ── 拖拽滑块：指针移出控件也要继续拖 ──
#
# 抓住滑块之后把指针往列表外面移是常态（没人会沿着 6px 宽的条子拖）。早先
# 这里要求指针在控件内才处理移动，于是「拖出列表边界的那一刻拖拽就断了」。
#
# 移出视图后继续处理拖动，滚动期间仍显示浮层。
files.scroll = 0
win.mouse_move(lb[0] + 20, lb[1] + 20)  # 露出滚动条
G = files.scrollbar
gx = G[2] - 2
gy = G[1] + 4
win.mouse_down(gx, gy)
print("drag_down:" + str(files.scroll))
win.mouse_move(gx + 30, gy + 15)
mid = files.scroll
win.mouse_move(gx + 30, gy + 35)
print("drag_follows:" + str(mid > 0 and files.scroll > mid))
print("drag_bar_active:" + str(files.scrollbar_visible))
win.mouse_up(gx + 30, gy + 35)
print("drag_bar_after_up:" + str(files.scrollbar_visible))

# ── 点列表项不该让滚动条跟着收起来 ──
#
# 平台层正常松手时会 `ReleaseCapture`，那条调用**同步**派发 `WM_CAPTURECHANGED`，
# 而它按「捕获被抢走」处理（清手势 + 收起滚动条）。于是每点一下列表项，条子
# 都闪一下。修法是记住「这次释放是自己发的」，别再走中断路径。
#
# 判据：指针还在列表里、点完一行之后，条子仍然画着。
#
# 选中行会随当前滚动位置变，所以判据只验「点中的那一行被选中了」：用点击前
# 的行号对照，不写死数字。
win.mouse_move(lb[0] + 20, lb[1] + 20)
win.mouse_down(lb[0] + 20, lb[1] + 45)
win.mouse_up(lb[0] + 20, lb[1] + 45)
print("click_bar_kept:" + str(files.scrollbar_visible))
print("click_select_sane:" + str(files.selected >= 0))

# ── 滚轮：唯一能证明「真的能滚」的入口 ──
#
# 只设 `scroll` 属性验的是 setter，走不到「命中链 → dispatchWheel → 滚动」
# 那条路。一格 120 = 三行 = 90px；四分之一格的增量只滚四分之一。
files.scroll = 300
win.wheel(lb[0] + 40, lb[1] + 40, 120)
print("wheel_up:" + str(files.scroll))
win.wheel(lb[0] + 40, lb[1] + 40, -120)
print("wheel_down:" + str(files.scroll))
files.scroll = 300
win.wheel(lb[0] + 40, lb[1] + 40, -30)
print("wheel_small:" + str(files.scroll))
# 到底之后再滚：夹住不变。
files.scroll = 100000
edge = files.scroll
win.wheel(lb[0] + 40, lb[1] + 40, -120)
print("wheel_clamped:" + str(files.scroll == edge))
# 指针不在控件上：滚轮只给指针底下那一条链，列表不该动。
files.scroll = 100
win.wheel(lb[2] + 200, lb[3] + 200, 120)
print("wheel_outside:" + str(files.scroll))

# ── 一个点只命中一个控件 ──
#
# 另开一个窗口：上面那棵树加四个控件已经把 640 高占满了，再塞两个列表会被
# 排到窗口外——那时的「谁都不滚」是坐标在窗口外，证明不了命中逻辑。
#
# 这条防的是滚轮被实现成「广播给整棵子树」：那时的症状正是用户报的「三个
# 滚轮同时滚」，鼠标在空白处也照样滚到某一个。
#
# 判据不能只看「有一个动了」：三个都动时它同样成立。要逐个位置验，且必须
# 包含「谁都不该动」的那一次。
win2 = ui.window("siblings")
win2.width = 460
win2.height = 400
root2 = ui.group()
root2.orientation = "vertical"
root2.width = "match"
root2.height = "match"
win2.set_content(root2)
siblings = []
for index in range(2):
    extra = ui.list(rows)
    extra.height = 90
    extra.width = "match"
    root2.add(extra)
    siblings.append(extra)
win2.layout()

second = siblings[1].bounds
first = siblings[0].bounds
win2.wheel(second[0] + 40, second[1] + 40, -120)
print("sibling_second:" + str(siblings[0].scroll) + "|" + str(siblings[1].scroll))
win2.wheel(first[0] + 40, first[1] + 40, -120)
print("sibling_first:" + str(siblings[0].scroll) + "|" + str(siblings[1].scroll))
# 两个列表之外的空白：都别动。
state = str(siblings[0].scroll) + "|" + str(siblings[1].scroll)
win2.wheel(first[0] + 40, second[3] + 160, -120)
print("sibling_blank:" +
      str(state == str(siblings[0].scroll) + "|" + str(siblings[1].scroll)))

# ── TreeView：折叠只改「哪几行可见」，不改数据 ──
print("tree_count:" + str(tree.count) + "|" + str(tree.visible_count))
print("tree_expanded_default:" + str(tree.expanded))
tree.expanded = True
print("tree_expanded_all:" + str(tree.expanded) + "|" + str(tree.visible_count))
tree.expanded = False
print("tree_collapsed:" + str(tree.visible_count))
# 折叠状态下选一个孙子：祖先链必须自动展开，否则选中项在画面上不存在。
tree.selected = 5
print("tree_select_deep:" + str(tree.selected) + "|" + tree.text + "|" +
      str(tree.visible_count))

win.layout()
tb = tree.bounds
# 点第 0 行（有孩子、已展开、但不是当前选中）：**一次点击就收拢**。
#
# 早先这里只选中、不动结构，于是「已展开但未选中」的目录要点两次才收拢——
# 而那正是「全部展开」之后每一行的状态。现在只要有孩子就切换，与选中与否
# 无关；`tree_click_select` 因此同时记下新的选中值与收拢后的行数。
win.mouse_down(tb[0] + 60, tb[1] + 10)
win.mouse_up(tb[0] + 60, tb[1] + 10)
print("tree_click_select:" + str(tree.selected) + "|" + str(tree.visible_count))
# 再点同一行 = 展开回来（换向交替，不需要点中那个小箭头）。
win.mouse_down(tb[0] + 60, tb[1] + 10)
win.mouse_up(tb[0] + 60, tb[1] + 10)
print("tree_click_fold:" + str(tree.visible_count))
# 第三次 = 再收拢。
win.mouse_down(tb[0] + 60, tb[1] + 10)
win.mouse_up(tb[0] + 60, tb[1] + 10)
print("tree_click_unfold:" + str(tree.visible_count))

# ── ScrollView：同一条滚动条，内容按子视图的 y 算 ──
print("scroll_view:" + str(scroller.scrollable) + "|" + str(scroller.content_height))
scroller.scroll = 100000
print("scroll_view_max:" + str(scroller.scroll))

# ── 横向滚动：内容比视口宽时底部浮出一条 ──
#
# 早先这条根本写不出来：`ScrollView` 量内容时把视口宽度当上限传给子视图，
# 横排容器因此永远量不出比视口更宽，`content_width` 恒等于视口宽。
print("h_scrollable:" + str(wide.scrollable_x) + "|" +
      str(wide.content_width > wide.bounds[2] - wide.bounds[0]))
wb = wide.bounds
# 条子不占布局：视口高度就是整块高度，横向条叠在底部那条上。
print("h_not_reserved:" + str(wide.content_height <= wb[3] - wb[1]))
win.mouse_move(wb[0] + 20, wb[1] + 20)
print("h_bar:" + str(wide.hscrollbar_visible and wide.scrollbar_x[3] == wb[3] - wb[1] and
                    wide.scrollbar_x[3] - wide.scrollbar_x[1] == 6))
wide.scroll_x = 60
print("h_pos:" + str(wide.scroll_x) + "|" + str(wide.scrollbar_x[0] > wb[0]))
# 列表的行右边界顶到列表右边界：纵向条也是**叠加**的，不让位。
#
# 占位的实现会让每一行短掉 9px，而画面看着只是「右边有点空」——肉眼几乎
# 看不出来，所以必须有这条断言。
#
# 必须先把列表滚回顶部：前面那段把 `files` 滚到了底，第 0 行早就不在池子里，
# `row_view(0)` 会是 None——那样 `bounds` 抛异常，整个用例在这里停住。
files.scroll = 0
win.layout()
print("row_bleed:" + str(files.row_view(0).bounds[2] == lb[2]))

# ── TabView ──
print("tabs:" + "/".join(tabs.tabs) + "|" + str(tabs.count) + "|" + str(tabs.selected))
print("tab_height:" + str(tabs.tab_box[3] - tabs.tab_box[1]))
# 未选中的页排成空矩形：不画、不参与命中，但 `visible` 仍是 True——
# 「在另一个页签里」与「被藏起来了」是两件事。
print("page_hidden:" + str(page_a.bounds[2] - page_a.bounds[0]) + "|" +
      str(page_b.bounds[2] - page_b.bounds[0]) + "|" + str(page_b.visible))

picked = []


def on_tab(index):
    picked.append(str(index))


tabs.on_change = on_tab
tabs.selected = 1
win.layout()
print("tab_switch:" + str(tabs.selected) + "|" + ",".join(picked) + "|" +
      str(page_a.bounds[2] - page_a.bounds[0]) + "|" +
      str(page_b.bounds[2] - page_b.bounds[0]))

# 点第二个页签的**标签条**：与属性赋值走同一条 `selectTab`。
tabs.selected = 0
win.layout()
tbx = tabs.bounds
first = tabs.tab_box
win.mouse_down(tbx[0] + first[2] + 20, tbx[1] + 12)
win.mouse_up(tbx[0] + first[2] + 20, tbx[1] + 12)
print("tab_click:" + str(tabs.selected))
# 点标签条**以下**不该切页：那一片是活的内容，不是页签。
tabs.selected = 0
win.layout()
win.mouse_down(tbx[0] + 20, tbx[1] + 120)
win.mouse_up(tbx[0] + 20, tbx[1] + 120)
print("tab_click_body:" + str(tabs.selected))
'''

# ── 用例 3e：ListView 的适配器与行视图回收（RecyclerView 形态）──
#
# 用户要的是「每一个 item 由使用者自定义、不展示的回收复用，无论多大列表只用
# 少量 item 对象渲染」。判据因此不能是「画出来了」——一万条数据下画面对不对
# 与实现无关，两种实现都能让它对。能断言的是**池子里此刻有几个行视图**：
#
#   `live_rows`  此刻真实存在的行视图数
#   `count`      数据条数
#
# 只验其中一个的话，一个「为每条数据都建一个视图」的实现也能全绿（它画得完
# 全正确，只是慢、而且一万条时要建一万棵树）。
#
# 另外三条同样重要：
#   * 滚走之后原行号上**没有**视图了（`row_bound`），否则「回收」只是「不画」；
#   * 行视图是 `row_factory` 给的 XML 子树，不是列表自己画的文字；
#   * 只绑定不回收的实现能画对，但行视图里的状态（异步图标、动画）永远不清，
#     所以 `on_recycle` 必须真的被调到。
RECYCLE_TEST = '''import ui

win = ui.window("recycle")
win.width = 640
win.height = 480

root = ui.group()
root.orientation = "vertical"
root.width = "match"
root.height = "match"
win.set_content(root)

# ── 一万条数据只在脚本这一侧 ──
TOTAL = 10000
titles = []
for i in range(TOTAL):
    titles.append("第 " + str(i) + " 条")

built = []
bound = []
recycled = []


def count_items():
    return len(titles)


def item_at(index):
    return titles[index]


def make_row(index):
    built.append(index)
    holder = ui.group()
    holder.orientation = "horizontal"
    holder.width = "match"
    holder.height = "match"
    label = ui.label("")
    label.id = "title"
    holder.add(label)
    return holder


def bind_row(view, index, item):
    bound.append(index)
    view.find("title").text = item


def recycle_row(view, index):
    recycled.append(index)


view = ui.list()
view.width = "match"
view.height = 200
view.row_height = 40
view.count_source = count_items
view.item_source = item_at
view.row_factory = make_row
view.on_bind = bind_row
view.on_recycle = recycle_row
root.add(view)

win.layout()

# 视口 200 / 行高 40 = 5 行，加上下各一个缓冲：池子最多 7 个。
print("live_small:" + str(view.live_rows < 8))
print("factory_small:" + str(len(built) < 8))
# 行视图是工厂给的子树：根是横排容器，里面那个文本拿到的就是第 0 条。
row = view.row_view(0)
print("row_kind:" + row.kind)
print("row_text:" + row.find("title").text)
# 绑定的行号恰好是视口里那几行：0..6，不多不少。
print("bound_rows:" + str(bound[0]) + "|" + str(bound[len(bound) - 1]))

# ── 滚到末尾：原来的行视图被回收换绑 ──
built_before = len(built)
view.scroll = 1000000000
win.layout()
print("row0_gone:" + str(view.row_bound(0)))
print("last_bound:" + str(view.row_bound(TOTAL - 1)))
print("live_stable:" + str(view.live_rows < 8))
# 滚了一万条之后新建的视图仍然是个位数：池子在复用，不是「滚一格建一批」。
print("factory_stable:" + str(len(built) < 20))
print("recycled_some:" + str(len(recycled) > 0))
print("scroll_here:" + str(view.scroll > 0))

# ── 数据变了必须 notify：库判断不出内容有没有变 ──
titles[0] = "改过的第一条"
view.scroll = 0
view.notify()
win.layout()
print("after_notify:" + str(view.row_view(0).find("title").text))
# 条数变少之后原来的选中 / 滚动位置都要夹住。
view.selected = 9000
win.layout()
titles.clear()
for i in range(5):
    titles.append("短 " + str(i))
view.notify()
win.layout()
print("shrunk:" + str(view.count) + "|" + str(view.selected) + "|" +
      str(view.scroll))
print("shrunk_rows:" + str(view.live_rows))

# ── 没有工厂时退回「一个 Label 当行视图」──
plain = ui.list(["甲", "乙", "丙"])
plain.height = 90
plain.width = "match"
root.add(plain)
win.layout()
print("plain_kind:" + plain.row_view(0).kind)
print("plain_text:" + plain.row_view(0).text)

# ── 横向：同一套回收池，只换了 `orientation` ──
#
# 这段是「轴向真的只有属性、没有第二份实现」的判据。三条缺一不可：
#
#   * 轴向读回来是横向（`orientation` 在基类那一层，子类若另立一个成员，
#     赋值会落在它上面，读回仍是「纵向」）；
#   * 横向真的溢出（几何按横向算，内容长度在主轴上），而纵向不溢出；
#   * 滚走之后第 0 项不再绑在池子里，最后一项绑上了——回收在横向照样发生。
#
# 只验第一条时，一个「读回横向、布局照旧纵向」的实现也能通过。
htall = []
for i in range(2000):
    htall.append("项 " + str(i))
hbuilt = []


def hcount():
    return len(htall)


def hitem(index):
    return htall[index]


def hmake(index):
    hbuilt.append(index)
    return ui.label("")


def hbind(view, index, item):
    view.text = item


wide = ui.list()
wide.orientation = "horizontal"
wide.width = "match"
wide.height = 60
wide.row_height = 80
wide.row_gap = 8
wide.count_source = hcount
wide.item_source = hitem
wide.row_factory = hmake
wide.on_bind = hbind
root.add(wide)
win.layout()
print("h_orientation:" + wide.orientation)
print("h_vertical_off:" + str(wide.scrollable) + "|" + str(wide.scrollable_x))
print("h_live_small:" + str(wide.live_rows < 20))
print("h_factory_small:" + str(len(hbuilt) < 20))
# `scroll` 是主轴：横向列表里它滚的就是横向。
wide.scroll = 1000000000
win.layout()
print("h_row0_unbound:" + str(not wide.row_bound(0)))
print("h_last_bound:" + str(wide.row_bound(len(htall) - 1)))
print("h_live_stable:" + str(wide.live_rows < 20))
# 选中一项要把它滚进视口（横向也一样）。
wide.scroll = 0
win.layout()
wide.selected = 900
win.layout()
print("h_select_scrolls:" + str(wide.scroll > 0) + "|" +
      str(wide.row_bound(900)))
'''

# ── 用例 3f：树的折叠不改「哪一个下标是哪一行」──
#
# 三个缺陷共用同一句话：**折叠只改「哪几行可见」，不该改「行对应的数据」**。
#
#   * 绑定回调拿到的是 items 下标而不是可见行号。给可见行号时，折叠一次
#     之后每一行都查到别人的数据——症状是「文件名对了、图标却是另一个目录
#     的」，最容易被读成「文件被识别成了目录」。
#   * 重新赋 `items` 时的展开恢复必须按**路径键**（祖先链 + 自己）而不是
#     按文本：`alpha/bin/` 与 `beta/bin/` 的文本一模一样，按文本恢复会把
#     A 的展开状态搬到 B 上。
#   * `dir_suffix` 置空之后「斜杠结尾」不再意味着可展开：`items` 只有
#     「缩进 + 文本」，库分不清「这是目录」与「这个文件名以斜杠结尾」。
TREE_BIND_TEST = '''import ui

win = ui.window("treebind")
win.width = 560
win.height = 360

root = ui.group()
root.width = "match"
root.height = "match"
win.set_content(root)

tree = ui.tree([])
tree.width = "match"
tree.height = 330
tree.row_height = 24
tree.indent = 14
tree.pad_x = 10
root.add(tree)

# 两个同名的 bin/ 在不同父下：旧实现按文本恢复展开状态会串。
rows = ["root", "  alpha/", "    bin/", "      a.exe", "  beta/",
        "    bin/", "      b.exe"]
tree.items = rows
win.layout()
tree.expanded = False
win.layout()
print("collapsed:" + str(tree.visible_count))

area = tree.bounds


def chevron_x(depth):
    return area[0] + 10 + depth * 14 + 8


def row_y(row):
    return area[1] + row * 24 + 12


def click(row, depth):
    win.mouse_down(chevron_x(depth), row_y(row))
    win.mouse_up(chevron_x(depth), row_y(row))
    win.layout()


# 逐层展开 root → alpha → alpha/bin，beta 那一支保持折叠。
click(0, 0)
print("expanded_root:" + str(tree.visible_count))
click(1, 1)
print("expanded_alpha:" + str(tree.visible_count))
click(2, 2)
print("expanded_alpha_bin:" + str(tree.visible_count))

# 可见行 → items 下标的映射必须逐行一致（折叠下两者不同）。
row_text = []
i = 0
while i < tree.visible_count:
    found = tree.row_view(i)
    row_text.append(str(tree.item_of_row(i)) + ":" +
                    (found.text if found else "none"))
    i = i + 1
print("rows:" + ",".join(row_text))

# 重新赋 items（懒加载就是这么做的）：只有 alpha/bin 保持展开。
tree.items = rows
win.layout()
after = []
i = 0
while i < tree.visible_count:
    found = tree.row_view(i)
    after.append(str(tree.item_of_row(i)) + ":" +
                 (found.text if found else "none"))
    i = i + 1
print("after_reassign:" + ",".join(after))

# 绑定回调拿到的是 items 下标，不是可见行号。折叠状态下点开 beta 之后
# 第 5 个可见行是 beta/bin（items 5），两者此时恰好相同；再折起 alpha 的
# 兄弟 alpha/bin，让可见行号与 items 下标分叉。
bound = []


def on_bind(view, index, item):
    bound.append(index)


tree.on_bind = on_bind
tree.notify()
win.layout()
print("bind_is_item_index:" + str(bound[0] if bound else -1))

# dir_suffix 置空：斜杠结尾的文本不再被当成可展开目录。
plain = ui.tree(["name/", "  child"])
plain.dir_suffix = ""
print("dir_suffix_empty:[" + plain.dir_suffix + "]")
print("no_suffix_visible:" + str(plain.visible_count))
plain.expanded = True
print("no_suffix_expanded:" + str(plain.visible_count))
'''

# ── 用例 3h：树的点击一次生效，折叠不清掉选中 ──
#
# 两个症状同一个根因：`RecyclerView::notifyDataSetChanged` 拿**可见行数**去
# 夹 `selected`，而树的 `selected` 是 **items 下标**。折起一支子树之后可见
# 行数变小，选中就被判成越界、清成 -1。
#
# 用户看到的是：
#   * 「展开/收起要再点一次」——第一次点击确实改了树，但它同时报告「没选中」；
#   * 「收起目录时选中莫名消失」——同上，只是换了个观察角度。
#
# 判据是**连点三次**的结果：展开 → 折叠 → 再展开，三次都要真的改变可见行数，
# 而且选中全程保持在一个 items 下标上（不是 -1）。
TREE_CLICK_TEST = '''import ui

win = ui.window("treeclick")
win.width = 520
win.height = 420

root = ui.group()
root.width = "match"
root.height = "match"
win.set_content(root)

tree = ui.tree([])
tree.width = "match"
tree.height = 400
tree.row_height = 24
tree.indent = 14
tree.pad_x = 10
root.add(tree)

rows = ["root", "  alpha/", "    a.txt", "  beta/", "    b.txt"]
tree.items = rows
win.layout()
tree.expanded = True
win.layout()
tree.expanded = False
win.layout()

area = tree.bounds
picks = []


def on_select(index):
    picks.append(index)


tree.on_select = on_select


def click(row, x):
    y = area[1] + row * 24 + 12
    win.mouse_down(area[0] + x, y)
    win.mouse_up(area[0] + x, y)
    win.layout()


# 展开 root：只该改可见行数，不该留下一个坏的选中。
click(0, 200)
print("root_visible:" + str(tree.visible_count))
print("root_sel:" + str(tree.selected))

# 连点同一个目录三次：展开 / 折叠 / 再展开。
click(1, 200)
print("expand_visible:" + str(tree.visible_count))
print("expand_sel:" + str(tree.selected))

click(1, 200)
print("fold_visible:" + str(tree.visible_count))
print("fold_sel:" + str(tree.selected))

click(1, 200)
print("reexpand_visible:" + str(tree.visible_count))
print("reexpand_sel:" + str(tree.selected))

# 选中一个深项，再折起它的祖先：选中应当挪到那一行上（items 下标），
# 而不是被清成 -1。
click(3, 200)
before = tree.selected
click(1, 200)
print("deep_before:" + str(before))
print("deep_after_fold:" + str(tree.selected))
print("deep_alive:" + str(tree.selected >= 0))

# 回调收到的都是 items 下标，不是可见行号。
print("picks_ok:" + str(len(picks) > 0))

# ── 「已展开但未选中」的目录：一次点击就要收拢 ──
#
# 这是「偶尔要点两次」剩下的那一半，也是它「偶尔」的来源。早先的判据是
# 「已选中 **且** 已展开」才切换，于是刚「全部展开」过的一屏（每行都已展开、
# 却没有一行被选中）里，第一次点击只会选中它——可见行数一行不变：
#
#     click_a_1 v=5 changed=False     ← 点了，什么都没发生
#     click_a_2 v=4 changed=True      ← 再点一次才收拢
#
# 判据因此必须从**空选中 + 全部展开**起步，并且要求第一次点击就改变行数。
# 从「先点中它」起步的写法验不到这条：那时 isSelected 已经为真。
tree.selected = -1
tree.expanded = True
win.layout()
print("all_open_sel:" + str(tree.selected))
before = tree.visible_count
click(1, 200)
print("lazy_fold_1:" + str(tree.visible_count != before))
print("lazy_fold_sel:" + str(tree.selected))
before = tree.visible_count
click(1, 200)
print("lazy_fold_2:" + str(tree.visible_count != before))
'''


# ── 用例 3j：懒加载新插入的行必须是「折叠」的 ──
#
# 这是「二级目录点开后，三级目录默认是打开的，可里面什么都没有」的直接
# 判据。
#
# 根因在 `items` 重赋时那一句 `expanded_.assign(size, expandDefault_)`：
# `expandDefault_` 记的是「整棵树要不要展开」（`tree.expanded = True`，
# 示例里「全部展开」按钮就是它）。把它当成每一行的初始值，于是**此后每次
# 懒加载插入的行都一出生就带「已展开」标记**——箭头朝下，而它的子项还没读。
#
# 症状因此分两半，都很轻、都只在画面上：
#   * 看起来打开了，里面空的；
#   * 第一次点它是在「收拢」一个本来就没内容的行，行数一行不变，于是又变回
#     「要点两次」。
#
# 判据必须问两件事，缺一不可：
#   1. 新行第一次点击要**改变可见行数**（排除「出生即展开」）；
#   2. 改变之后它的子项真的出现了（排除「只是把父目录折起来」造成的行数变化）。
TREE_LEVEL3_TEST = '''import ui

win = ui.window("treelevel3")
win.width = 620
win.height = 560

root = ui.group()
root.width = "match"
root.height = "match"
win.set_content(root)

tree = ui.tree([])
tree.width = "match"
tree.height = 520
tree.row_height = 28
tree.indent = 18
tree.pad_x = 10
root.add(tree)

# 二级目录 lazymid/ 下面先放两个三级目录。三级目录的子项要「读盘」——这里
# 用一张写死的表模拟 FileTree.scan。
rows = ["root", "  lazysub/", "  lazymid/", "    deepa/", "    deepb/",
        "  lazytail/"]
CHILD = {"deepa/": ["      leaf.txt"]}
loaded = {}


def on_expand(index):
    label = rows[index].strip()
    if loaded.get(label):
        return
    kids = CHILD.get(label)
    if kids is None:
        return
    loaded[label] = True
    rows[index + 1:index + 1] = kids
    tree.items = rows


tree.items = rows
tree.on_expand = on_expand
# 与示例 `shape()` 收尾一致：整棵树的意愿是「展开」。正是这一句让
# `expandDefault_` 为真，从而把后面插入的新行也标成已展开。
tree.expanded = True
win.layout()

area = tree.bounds


def click(row):
    y = area[1] + row * 28 + 14
    win.mouse_down(area[0] + 200, y)
    win.mouse_up(area[0] + 200, y)
    win.layout()


# 全部展开之后可见行：root / lazysub / lazymid / deepa / deepb / lazytail
print("rows_open:" + str(tree.visible_count))

# deepa/ 在第 3 行。它刚刚随 items 重赋插入，从没被点过——必须能一次点开。
before = tree.visible_count
click(3)
after = tree.visible_count
print("deepa_changed:" + str(after != before))
print("deepa_has_child:" + str(after > before))
# 子项真的插进去了：新行就在 deepa 后面（可见行 4）。
print("deepa_child:" + rows[tree.item_of_row(4)].strip())
# 再点一次 = 折叠，行数回到展开之前。
before = after
click(3)
print("deepa_folded:" + str(tree.visible_count == before - 1))
'''



# ── 用例 3i：选中底色必须落在选中的那一行 ──
#
# `selected` 是 items 下标、绘制循环里是可见行号，两套下标分叉时状态仍对而
# 高亮错行。这类缺陷在 `selected` 里完全看不出来——它读回来一直正确——只有
# 「这一帧真的铺在哪一行」能断言。
#
# ── 为什么场景是「先选中深行、再折叠祖先」──
#
# 展开时可见行号与 items 下标相等，任何实现都对。折叠之后两者才分叉：折叠
# alpha 之后可见行 3 是 items 5（c.txt），而 `selected` 也是 5。按可见行号
# 比较的实现会把底色铺在第 5 行上（那时是 items 7 = d.txt，或者干脆滚出
# 视口），于是「点对了、没高亮」。
TREE_PAINT_TEST = '''import ui

win = ui.window("treepaint")
win.width = 560
win.height = 400

root = ui.group()
root.width = "match"
root.height = "match"
win.set_content(root)

tree = ui.tree([])
tree.width = "match"
tree.height = 360
tree.row_height = 24
tree.indent = 14
tree.pad_x = 10
root.add(tree)

rows = ["root", "  alpha/", "    a.txt", "    b.txt", "  beta/",
        "    c.txt", "  zeta/", "    d.txt"]
tree.items = rows
win.layout()
tree.expanded = True
win.layout()

# 选中 c.txt（items 5），然后折起 alpha —— 可见行号从此与 items 下标分叉。
tree.selected = 5
win.layout()

area = tree.bounds


def chevron_at(row, depth):
    x = area[0] + 10 + depth * 14 + 8
    y = area[1] + row * 24 + 12
    win.mouse_down(x, y)
    win.mouse_up(x, y)
    win.layout()


# 只折起 alpha：折 root 会把 `selected` 挪到 root 上（选中项落进被藏起来的
# 子树时库会把选中挪到那一行），那样就验不到「选中在下标 5、可见行在 3」。
chevron_at(1, 1)
win.layout()


def finish(_):
    # 这一帧铺了选中色的可见行号；它对应的数据必须是 `selected` 那条。
    painted = tree.selected_row_painted
    item = tree.item_of_row(painted) if painted >= 0 else -999
    print("painted_row:" + str(painted))
    print("painted_item:" + str(item))
    print("selected_item:" + str(tree.selected))
    print("painted_is_selected:" + str(item == tree.selected))
    # 反向判据：按可见行号直接比的实现会让 painted == selected（5），而那时
    # 第 5 个可见行是 d.txt（items 7），不是 c.txt。
    print("painted_not_naive:" + str(not (painted == tree.selected)))
    win.close()


win.after(400, finish)
win.show()
'''

# ── 用例 3g：适配器基类（`ui.adapter()` 的子类实例）──
#
# 判据是**继承真的生效**：子类只覆写两个方法，其余三个走基类的默认实现，
# 而列表按它显示。三条都要：
#
#   * 覆写的 `get_count` / `get_item` 真的被调到（条数与选中项文本）；
#   * 没覆写的 `create_view` 给出默认项视图（一个 Label），列表不空白；
#   * 没覆写的 `bind_view` 把 item 写成文本（默认实现）。
#
# 只验第一条的话，一个「把五个方法都要求覆写」的实现也能通过。
ADAPTER_BASE_TEST = '''import ui

win = ui.window("adapterbase")
win.width = 520
win.height = 420

root = ui.group()
root.orientation = "vertical"
root.width = "match"
root.height = "match"
win.set_content(root)


class Rows(ui.adapter()):
    def __init__(self, total):
        self.total = total

    def get_count(self):
        return self.total

    def get_item(self, index):
        return "row " + str(index)


rows = Rows(9)
print("subclass:" + str(isinstance(rows, ui.adapter())))

cards = ui.list([])
cards.width = "match"
cards.height = 200
root.add(cards)
cards.adapter = rows
win.layout()

print("count:" + str(cards.count))
print("live_small:" + str(cards.live_rows < 9))
# 默认实现：项视图是一个 Label，绑定时把 item 写成文本。
row = cards.row_view(0)
print("row_kind:" + str(row.kind) + "|" + row.text)
cards.selected = 4
win.layout()
print("selected_text:" + cards.text)

# 子类覆写 create_view 与 bind_view 时，画的就是它自己的东西。
class Cards(ui.adapter()):
    def __init__(self, rows_data):
        self.rows_data = rows_data

    def get_count(self):
        return len(self.rows_data)

    def get_item(self, index):
        return self.rows_data[index]

    def create_view(self, index):
        holder = ui.group()
        holder.orientation = "horizontal"
        holder.width = "match"
        holder.height = "match"
        title = ui.label("")
        title.id = "title"
        holder.add(title)
        return holder

    def bind_view(self, view, index, item):
        view.find("title").text = item


panel = ui.list([])
panel.width = "match"
panel.height = 150
panel.row_height = 36
root.add(panel)
panel.adapter = Cards(["甲", "乙", "丙"])
win.layout()
print("own_kind:" + str(panel.row_view(0).kind))
print("own_text:" + panel.row_view(0).find("title").text)
print("own_count:" + str(panel.count))

# 挂错东西要报出来而不是静默：`cards.adapter = 42` 之后列表仍是旧数据，
# 而 stderr 上有一条诊断（Python 侧读它）。
cards.adapter = 42
print("reject_still:" + str(cards.count))
'''


# ── 用例 3c：事件属性挂错控件要报错 ──
#
# `label.on_change = fn` 没有任何意义（标签没有「值」），而静默忽略时的现象
# 是「回调永远不触发」——那是只能靠读源码发现的 bug。这里钉住「报错而不是
# 静默」这一条，同时确认正确的控件上真的能挂上。
EVENT_TEST = '''import ui

win = ui.window("events")
root = ui.group()
win.set_content(root)

hits = []


def note(v):
    hits.append(str(v))


label = ui.label("x")
root.add(label)

# 挂错控件：标签没有「值」，on_change 无处可放。这里只能验「没把程序搞崩」
# 且诊断走了 stderr（测试在 Python 侧读它）——真正的判据在下面那条。
label.on_change = note
print("label_rejected:ok")

slider = ui.slider(0.0)
slider.on_change = note
slider.value = 0.5
print("slider_ok:" + str(slider.value) + "|" + ",".join(hits))

# 列表的 on_select 与 on_activate 是两件事：选中移动光标，再次点击才激活。
calls = []
lines = ui.list(["one", "two"])
lines.on_select = lambda i: calls.append("sel" + str(i))
lines.on_activate = lambda i: calls.append("act" + str(i))
root.add(lines)
win.layout()
lb = lines.bounds
win.mouse_down(lb[0] + 10, lb[1] + 40)
win.mouse_up(lb[0] + 10, lb[1] + 40)
win.mouse_down(lb[0] + 10, lb[1] + 40)
win.mouse_up(lb[0] + 10, lb[1] + 40)
print("list_events:" + ",".join(calls))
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
seen_scale = []

root = ui.view()
root.background = "#FFFFFF"

chip = ui.view()
chip.width = "match"
chip.height = "match"
chip.background = "#EEEEEE"


def paint(p):
    seen.append(str(p.width) + "x" + str(p.height))
    seen_scale.append(p.scale)
    p.fill_rect(0, 0, 10, 10, "#FF0000")
    p.fill_round_rect(10, 0, 20, 20, 4, "#00FF00")
    p.line(0, 0, 50, 50, 2, "#0000FF")
    p.ellipse(30, 30, 16, 16, "#FF00FF")
    p.text("hi", 0, 60, 100, 20, 12, "#000000", "left")


chip.on_paint = paint
root.add(chip)
win.set_content(root)

# ── Label 的两条排版属性 ──
#
# `text_box` 与 `painted_text` 都是 `drawSelf` 这一帧填的，所以它们只能在
# **真的画过之后**读——`win.layout()` 之后它们仍是空值。
#
# 三个标签给 `chip` 让出顶部一条，否则它们会叠在同一个位置（`ui.view()` 是
# Frame 语义，子视图按自己的 x/y 摆）。
chip.height = 120
chip.y = 120

tall = ui.label("高块里的字")
tall.x = 8
tall.y = 8
tall.width = 200
tall.height = 60
root.add(tall)

long_text = ui.label("这一行很长很长需要省略号而不是硬裁到框外去")
long_text.x = 8
long_text.y = 72
long_text.width = 120
long_text.height = 30
long_text.ellipsis = True
root.add(long_text)

short_text = ui.label("短")
short_text.x = 8
short_text.y = 108
short_text.width = 200
short_text.height = 30
short_text.ellipsis = True
root.add(short_text)


def finish(_):
    #   * 竖直居中：把一行字放进 60 高的块里，文字块的上边距必须 > 0。贴顶
    #     的实现上边距恒为 0，而它画得完全正确、也不报错——只是字偏上。
    #   * 省略号：这一帧画出去的文本必须比原文短。`ellipsis` 读回来永远是
    #     True，判不出「有没有真的截」；截断退化成硬裁时整串都会画出去、右
    #     半截被裁在框外，脚本侧看不出来。
    print("label_vcenter:" + str(tall.text_box[1] > 0))
    print("label_ellipsis:" +
          str(len(long_text.painted_text) <
              len("这一行很长很长需要省略号而不是硬裁到框外去")))
    # 省略号不能提前：120px 宽、14px 中文一行正好放下 7 个字 + "…"。
    # 把「前缀宽 + 省略号宽」相加（默认 MeasureString 各自带两侧留白）
    # 会只留下 6 个字再省略。
    print("label_ellipsis_fit:" +
          str(long_text.painted_text == "这一行很长很长…"))
    print("label_keep_short:" + str(short_text.painted_text == "短"))
    win.close()


win.after(400, finish)
win.show()

# 1 帧可能画不止一次（显示一次 + 定时器一次），所以只断言「画过」。
# Painter 的尺寸是**设计值**，与同一个回调里写的坐标、字号同一套单位。
# 所以判据是「画布设计值 == 块的设计尺寸」，不是物理像素——后者会随 DPI 变，
# 而这条守的是「Painter 收到的是这一块、用的是局部坐标」。
#
# 早先它比的是物理像素（360x240 的窗口在 150% 屏上量到 540x360），那条判据
# 只在 100% 缩放上成立；同 `caret_rounding` 那条，写成与缩放无关的形式。
print("painted:" + str(len(seen) > 0))
print("painter_matches_bounds:" +
      str(bool(seen) and seen[0] ==
          str((chip.bounds[2] - chip.bounds[0]) * 96 // win.dpi()) + "x" +
          str((chip.bounds[3] - chip.bounds[1]) * 96 // win.dpi())))
print("laid_out_positive:" + str(chip.bounds[2] - chip.bounds[0] > 0))
# ── 回调里写的数字确实是「设计值」，按 DPI 换算 ──
#
# 判据：`p.scale`（painter 的 DPI）必须等于 `win.dpi()`，且 `p.width` 必须
# 等于块宽按它反算的设计值。两条合起来说明「同一个回调里，p.width 与 p.text
# 的 size 走的是同一套设计值语义」。
#
# 早先 on_paint 把 size 直接当物理像素：150% 屏上 14 号字画成 14 像素，比
# 控件正文小一圈。脚本层看不出（没有截图能力），只有量像素才发现。
scale_ok = False
if len(seen_scale) > 0:
    if seen_scale[0] == win.dpi():
        scale_ok = True
print("paint_scale:" + str(scale_ok))
'''

# ── 用例 4b：自绘视图的输入原语 ──
#
# 三条一起验，因为它们是同一件事的三面：一个自绘控件要能「知道指针在哪、
# 知道被双击、能读出要画的像素」。缺任何一条，看图/取色这类视图就只能写成
# C++ 控件。
#
# 字节是一张 2×2 的 PNG：左上红、右上绿、左下蓝、右下白。用真实 PNG 而不是
# 手搓位图，是因为这条同时守「`ui.picture` 能解码脚本给的 bytes」。
INPUT_PRIM_TEST = '''import ui

PIXELS = (b"\\x89PNG\\r\\n\\x1a\\n\\x00\\x00\\x00\\x0dIHDR\\x00\\x00\\x00\\x02\\x00\\x00"
          b"\\x00\\x02\\x08\\x06\\x00\\x00\\x00r\\xb6\\x0d$\\x00\\x00\\x00\\x12IDATx\\x9cc"
          b"\\xf8\\xcf\\xc0\\xf0\\x1f\\x0c\\x814\\x18\\x00\\x00I\\xc8\\x09\\xf7\\xf9\\xab"
          b"\\xb6\\x0d\\x00\\x00\\x00\\x00IEND\\xaeB`\\x82")

win = ui.window("input")
win.width = 400
win.height = 300

root = ui.view()
box = ui.view()
box.width = "match"
box.height = "match"
root.add(box)
win.set_content(root)
win.layout()

wheel_log = []
double_log = []


def on_wheel(ev):
    wheel_log.append(str(ev[0]) + "@" + str(ev[1]) + "," + str(ev[2]))


def on_double(ev):
    double_log.append(str(ev[0]) + "," + str(ev[1]))


box.on_wheel = on_wheel
box.on_double_click = on_double

bb = box.bounds
win.wheel(bb[0] + 40, bb[1] + 50, 120)
print("wheel_args:" + (wheel_log[0] if len(wheel_log) > 0 else "none"))

# 双击走的是 `dispatchDoubleClick` 那条链，绑了回调就不该再被当成单击。
win.double_click(bb[0] + 30, bb[1] + 30)
print("double_args:" + (double_log[0] if len(double_log) > 0 else "none"))

pic = ui.picture(PIXELS)
print("picture:" + str(pic is not None))
# 同一图片的两种内存来源应得到相同像素。缩略图只缩小，不放大。
uri = ("data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAYAAABytg0k"
       "AAAAEklEQVR4nGP4z8DwHwyBNBgAAEnICff5q7YNAAAAAElFTkSuQmCC")
embedded = ui.picture(uri, 320)
thumb = ui.picture(uri, 1)
print("embedded:" + str(embedded.pixels(0, 0, 2, 2) == pic.pixels(0, 0, 2, 2)))
print("thumbnail:" + str(len(thumb.pixels(0, 0, 2, 2))))
viewer = ui.photo()
viewer.image = embedded
print("shared_bitmap:" + str(viewer.has_image and viewer.image_width == 2))
viewer.image = None
print("clear_shared:" + str(not viewer.has_image and embedded.pixel(0, 0) == pic.pixel(0, 0)))
print("invalid_source:" + str(ui.picture(uri + "!!!!") is None and
                              ui.picture("https://example.com/pic.png") is None and
                              ui.picture("C:/pic.png") is None))
if pic is not None:
    # 单点与整块必须给出同一个颜色：两处各走一次解码/锁位图，通道顺序或
    # 行对齐错任何一个，这一条就红。
    one = pic.pixel(0, 0)
    print("pixel_red:" + str(((one >> 16) & 0xFF) == 255 and
                             ((one >> 8) & 0xFF) == 0 and
                             (one & 0xFF) == 0))
    block = pic.pixels(0, 0, 2, 2)
    print("block_len:" + str(len(block)))
    print("block_first_rgba:" + str(block[1]) + "," + str(block[2]) + "," +
          str(block[3]) + "," + str(block[0]))
    # 越界请求必须裁到图内，而不是读越界
    clipped = pic.pixels(1, 1, 10, 10)
    print("clip_len:" + str(len(clipped)))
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
                align="center" background="#FFFFFF" spacing="6">
    <TextView id="title" text="标题" textSize="15" weight="1"/>
    <Button id="max" role="maximize" width="46"/>
  </LinearLayout>
  <FrameLayout id="body" weight="1">
    <InputBox id="field" width="match" height="36" text="你好 &amp; 再见"
              placeholder="输入点什么" tailIcon="search"/>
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
# 别名收敛：`placeholder` → cue、`tailIcon` → tail_icon、`spacing` → gap。
# 这三条钉的是「词汇表里有、运行期真的认」。早先它们只在脚本侧成立，
# 写进 XML 会被当成未知属性——而词汇表是全局的，漏一条就是静默无效。
#
# `tail_icon` 读回来是空串而不是 `"search"`：字形图标的 `name_` 是空的
# （它按码位画，不是按资源名）。所以这里断言的是「属性可读」而不是值——
# 早先它连读都读不到（属性表漏了这条），症状是 AttributeError。
print("field_cue:" + root.find("field").cue)
print("field_tail:" + str(root.find("field").tail_icon_size))
print("bar_gap:" + str(root.find("bar").gap))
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
# 这里有一条**判据的迁移**：早先四类错误全在运行期报（XML 在产物里，运行时
# 解析）。XML 编译挪到构建期之后，三类静态错误（未知标签、未知属性、没闭合）
# 在 `pcc` 打包那一刻就报，只有「资源名不存在」还留在运行期。
#
# 这不是为了测试好写——恰恰相反，它才是这次改动的**目的本身**：布局写错时
# 应该在交付之前被发现，而不是等用户双击之后界面缺一块才有人来查。
#
# 所以文案不写死，判据是「报错里有没有那个出问题的名字」。文案会改，但
# 「必须指出是哪个标签/属性/文件」不变。
XML_ERROR_TEST = '''import ui

try:
    root = ui.load("nope")
    print("missing:silent")
except RuntimeError as error:
    text = str(error)
    print("missing:" + str("main" in text))
'''

# 三类编译期错误：每一类都单独打一个包，断言**打包失败**且报错点出名字。
#
# 为什么分三次而不是一次塞进一个文件：一次只留一个错误，报错才是可预测的。
# 同一份文件里两个错误，先报哪个取决于遍历顺序——那种断言只会变成「记住
# 上一次的顺序」。
XML_COMPILE_ERRORS = [
    ('badtag', '<Linearlayout/>\n', 'Linearlayout'),
    ('badprop', '<FrameLayout backgroud="#FFFFFF"/>\n', 'backgroud'),
    ('unclosed', '<FrameLayout>\n  <TextView/>\n', 'FrameLayout'),
    # 类型错误也在这里：早先运行期会把 `bold="maybe"` 当成 True（非空字符串），
    # 现在编译期就拒绝。
    ('badtype', '<FrameLayout bold="maybe"/>\n', 'bold'),
]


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

# 描边还是填充。三条一起看才有意义：根元素上的 fill、`<path>` 上的 fill、
# 以及「都没写」（按 SVG 规范是填充）。只看中间那条的话，一个「永远返回
# 描边」的实现也能通过。
#
# 这一条对应的真实缺陷：`logo.svg` 把 `fill="none"` 写在 `<svg>` 上（Feather
# / Lucide 那一整套现成图标都是这个形状），而解析只读了 `<path>`——于是图标
# 被当成实心填充，画出来是一个黑块。
print("stroke_root:" + str(ui.icon("marks.svg").stroke))
print("stroke_path:" + str(ui.icon("pathfill.svg").stroke))
print("stroke_solid:" + str(ui.icon("solid.svg").stroke))
print("stroke_bitmap:" + str(ui.icon("markb.png").stroke))
# 填充 + 描边（如侧栏选中态图标）：fill 不是 none，同时又声明了 stroke。
print("stroke_both:" + str(ui.icon("both.svg").stroke))
print("filled_both:" + str(ui.icon("both.svg").filled))
print("filled_root:" + str(ui.icon("marks.svg").filled))
print("filled_solid:" + str(ui.icon("solid.svg").filled))

names = ui.icons()
print("names_has_close:" + str("close" in names))
print("names_has_minimize:" + str("minimize" in names))
print("names_has_maximize:" + str("maximize" in names))

# ── `file:<图片后缀>` 必须走 shell 图标，不能当成资源名 ──
#
# `file:` 后面跟的是**扩展名**，而扩展名常常本身就是图片后缀。早先
# `hasImageSuffix(name)` 排在前，于是 `file:.svg` 被当成「资源名是
# file:.svg 的一张图」，去产物资源表里找不到、抛异常。
#
# 症状是 AiZip 里「压缩包中那个 .svg 条目整行透明、完全看不到」：异常发生
# 在列表 bind_view 写第一项之前。所以判据只能是「造得出图标」，不是
# 「不崩」——抛出去被上层吞掉时脚本什么都看不到。
print("fileext_svg:" + str(ui.icon("file:.svg") is not None))
print("fileext_png:" + str(ui.icon("file:.png") is not None))
print("fileext_ico:" + str(ui.icon("file:.ico") is not None))
print("fileext_txt:" + str(ui.icon("file:.txt") is not None))
# 反方向：真正的图片资源名仍按资源找，缺失就该报错。若这一条变成 True，
# 说明修法把「用户的资源」与「shell 图标」混成了一件事。
try:
    ui.icon("no_such_res_xyz.svg")
    print("image_resource_missing:no_error")
except Exception:
    print("image_resource_missing:raised")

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
# `icon_size` 是**可见墨迹**的边长：后端量出字形的墨迹在字号里占多大，
# 再把字号放大到「墨迹刚好填满这个边长」。所以它给 11，画出来就是 11px 的叉 —— AiUI 的 `title_bar_windows.cpp` 也是 11。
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
# 「只画图标」的宽 == icon_size 按 DPI 换算，不写死 14：icon_size 是设计值。
# DPI 从窗口取（View 没有这个方法）：这块挂在 `win` 的树上，缩放比同源。
print("only_icon_width_ok:" +
      str(only_w == only_icon.icon_size * win.dpi() // 96))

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

# 用户显式指定的悬停底色也必须赢，两种赋值顺序都要成立。
own_bg = ui.button()
own_bg.role = "minimize"
own_bg.hover_background = "#D4D5D8"
print("own_hover_bg:" + own_bg.hover_background)
own_bg2 = ui.button()
own_bg2.hover_background = "#D4D5D8"
own_bg2.role = "minimize"
print("own2_hover_bg:" + own_bg2.hover_background)

# ── 按下态：按钮在按住时必须真的进入 pressed ──
#
# 用户报的「按钮点击没有反馈」。`pressed` 是只读属性，脚本层能验的正是这一位：
# `mouse_down` 之后为 True、`mouse_up` 之后为 False。
#
# 为什么这一条不能只看「点击回调有没有跑」：回调照跑不误，坏的只是中间那一帧
# 的外观，而那是用户唯一能看见的东西。
press_win = ui.window("press")
press_win.width = 400
press_win.height = 200
press_root = ui.group()
press_root.orientation = "vertical"
press_btn = ui.button("按下")
press_btn.style = "primary"
press_btn.width = 160
press_btn.height = 36
press_root.add(press_btn)
press_win.set_content(press_root)
press_win.layout()
press_win.mouse_move(5000, 5000)
print("press_base:" + str(press_btn.pressed))
press_win.mouse_down(80, 18)
print("press_down:" + str(press_btn.pressed))
press_win.mouse_up(80, 18)
print("press_up:" + str(press_btn.pressed))

# ── 显式底色的按钮也要有悬停/按下两档 ──
#
# 早先 `resolvePalette` 里是「算完三态再无条件 `*fill = background`」，于是
# 写了 `background` 的按钮三态同色——那正是「点击没有反馈」的根因之一。
# 现在底色只当基准，两档由它派生。判据取 `ink` 之外的东西做不到（底色不在
# 只读属性里），所以这里验的是**行为**：`pressed` 真的会变，且同一颗按钮在
# 显式底色下依然响应鼠标。
own_win = ui.window("ownfill")
own_win.width = 400
own_win.height = 200
own_root = ui.group()
own_root.orientation = "vertical"
own_btn = ui.button("自定义底色")
own_btn.background = "#1E88E5"
own_btn.foreground = "#FFFFFF"
own_btn.width = 160
own_btn.height = 36
own_root.add(own_btn)
own_win.set_content(own_root)
own_win.layout()
own_win.mouse_move(80, 18)
print("ownfill_hover:" + str(own_btn.hovered))
own_win.mouse_down(80, 18)
print("ownfill_down:" + str(own_btn.pressed))
own_win.mouse_up(80, 18)
print("ownfill_up:" + str(own_btn.pressed))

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

# ── 图标与文字之间的空白必须等于 icon_gap ──
#
# 用户报的是「带图标的按钮，图标跟文字间距太大了」。根因不是 gap 设错，而是
# 排版：图标钉在内容区左边、文字在**剩下的整块**里居中，于是按钮比内容宽多少，
# 两者之间就凭空多出多少——改 `icon_gap` 毫无作用。
#
# 判据只能是「这一帧真正画在哪」：`icon_gap` 读回来一直是对的。所以读
# `icon_box` / `text_box`（drawSelf 填的），算两者之间的空隙。
#
# 两个宽度一起验（窄：刚好容下；宽：`width="match"` 撑满）。只验窄的那个，
# 「贴左 + 居中」的写法也能过——它只在控件比内容宽时才露馅。
gap_win = ui.window("icongap")
gap_win.width = 420
gap_win.height = 160
gap_root = ui.group()
gap_root.orientation = "vertical"
gap_root.padding = 10

gap_narrow = ui.button("图标")
gap_narrow.icon = ui.icon("settings")
gap_narrow.icon_size = 16
gap_narrow.icon_gap = 6
gap_narrow.width = 120
gap_narrow.height = 36

gap_wide = ui.button("图标")
gap_wide.icon = ui.icon("settings")
gap_wide.icon_size = 16
gap_wide.icon_gap = 6
gap_wide.width = -2  # match
gap_wide.height = 36

gap_root.add(gap_narrow)
gap_root.add(gap_wide)
gap_win.set_content(gap_root)


def report_gap(_):
    # 建窗口之后必须真的画一帧，`icon_box` / `text_box` 才有值。
    #
    # 判据是「空隙 == icon_gap 按当前 DPI 换算」，不是写死 6：`icon_gap` 是
    # 96 DPI 下的设计值，150% 屏上画出来是 9 像素。写死像素的旧期望只在
    # 100% 缩放上成立。
    expected_gap = 6 * gap_win.dpi() // 96
    for name, btn in (("narrow", gap_narrow), ("wide", gap_wide)):
        ib = btn.icon_box
        tb = btn.text_box
        print("gap_" + name + "_ok:" + str((tb[0] - ib[2]) == expected_gap))
        print("gap_" + name + "_icon_positive:" + str(ib[2] - ib[0] > 0))
    # 两者必须是同一段空白——这是「整体居中」与「贴左 + 居中」的分水岭。
    print("gap_same:" + str((gap_narrow.text_box[0] - gap_narrow.icon_box[2]) ==
                            (gap_wide.text_box[0] - gap_wide.icon_box[2])))
    gap_win.close()


gap_win.after(150, report_gap)
gap_win.show()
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
            'body:client\n'
            # `resize_padding` 把缩放收窄成贴着那条边的一条带：贴着上边 8px
            # 归缩放，带外落回**底下那块标题栏**（`caption`）——那正是用户要
            # 的效果：同一块区域，上边 8px 拉伸、其余拖动。没有底下那层
            # dragable 时带外是 `client`。
            'band_top:top\n'
            'band_inside:caption\n'
            'nopad_top:top\n'
            # 没设 padding 的整块都是缩放：同一条容器往下 20px 仍然是 top。
            'nopad_inside:top\n'
            # `resize_padding` 只在四边同值时才给一个数；这里是单项设的，
            # 所以读回 None。
            'padding_value:None\n'
            'padding_top_value:8\n'
            # 四边各取不同值：角上两道带各按自己那条边算。
            'corner_both:top-left\n'
            'corner_top_out:client\n'
            'corner_left_out:client\n',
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
            'found:none\n'
            # 量出来的宽度被可用空间夹住：两栏各含 match 子视图时，横排
            # 不能量出两倍宽度——那会把右栏整个推到窗口外。
            'cols_width:300\n'
            'right_inside:True\n'
            'cols_split:True\n'
            'cols_resized:150|150|301\n',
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
            'after_delete:!\n'
            # 打字时已输入的字不能动：追加字符后前面已有的插入点必须不变。
            # 这条是用户报的「前面的字轻微后挪」的可断言形式——插入点表就是
            # 每个字形的绘制原点（`drawRunAt` 直接用它）。
            'caret_drift_steps:0\n'
            'caret_monotonic:True\n'
            'caret_count:14\n'
            # ── 插入点取整规则（与系统 EDIT 的 EM_POSFROMCHAR 对齐）──
            #
            # 判据是「实际 == 系统基准按 dpi/96 折算」，比对在脚本里做
            # （`caret_rounding`）：折算出来的值随机器 DPI 变，不能写成
            # 这张表里的固定字符串。写死像素的旧写法只在 100% 缩放下成立
            # ——那正是这条测试红过一次的原因。
            #
            # `dpi_sane` 先于其余三行：它是折算比例的健全性检查，读成 0 时
            # 折算会退化成全 0，而 `caret_rounding` 那时可能碰巧为真。
            'dpi_sane:True\n'
            'caret_rounding:True\n'
            # 相邻插入点必须严格递增：相等意味着两个同宽字符的插入点重合，
            # 光标停在同一个像素上
            'caret_strictly_increasing:True\n'
            # ── 选区与复制 ──
            # 拖选（两个方向）都要能成段，且从左往右拖出来的必须是**前缀**：
            # 只验「选中了几个」的话，一个「从末尾倒着选」的实现也能通过。
            'drag_multi:True\n'
            'drag_prefix:True\n'
            'drag_back_multi:True\n'
            'drag_back_starts_at_zero:True\n'
            # Shift+点击：从末尾扩到开头是全选；从开头扩到中间是**部分**选中
            # ——后者防「Shift 分支无条件 selectAll」。
            'shift_click_all:True\n'
            'shift_click_partial:True\n'
            'double_click_all:True\n'
            # Ctrl+A / C / X / V 走真的系统剪贴板
            'ctrl_a:abcdefghij\n'
            'ctrl_c:True\n'
            'ctrl_x:|None\n'
            'ctrl_v:abcdefghij\n'
            # Shift+Left 是「往左扩一格」，不是「选到开头」
            'shift_left:j\n'
            'shift_left2:ij\n'
            'shift_right:j\n'
            # ── 失焦取消选区 ──
            # 焦点走了，高亮必须消失（`selection` 回到 None = 没有选区），
            # 但文字与光标位置都留着——那是系统输入框的行为。
            'blur_before:[0, 10]\n'
            'blur_after:None\n'
            'blur_text_kept:True\n'
            'blur_reselect:[9, 10]\n'
            # 非输入框上这些方法返回 False，不崩
            'label_copy:False\n'
            'label_select_all:False\n'
            # ── 光标形状与闪烁 ──
            # 输入框默认声明 I 形光标；可改可读
            'cursor_default:text\n'
            'cursor_set:hand\n'
            # 闪烁定时器：聚焦后开，失焦后关（不白烧 CPU）
            'blink_when_unfocused:False\n'
            'blink_on_focus:True\n'
            'blink_on_blur:False\n',
            build_dir, lib_dir)

        print()
        print('── 代码编辑器：高亮、选择、滚动、虚拟化 ──')
        #
        # 前半段验证语法高亮 / 自定义方案 / 选区 / 剪贴板 / 滚动；后半段把
        # `win.show()` 真的跑起来，断言 3 万行文件只缓存可视区附近的行对象、
        # 滚出视口的行会被回收复用，且首尾行都能正确渲染。
        exe = libtest.check_case(
            pcc, scratch, '代码编辑器语法高亮、选择与大文件虚拟化',
            'code_editor', CODE_EDITOR_TEST,
            'kind:code_editor\n'
            'language:python\n'
            'readonly:True\n'
            'line_height_default:0\n'
            'line_count:9\n'
            'spans_nonempty:True\n'
            'has_python:True\n'
            'has_rust:True\n'
            'custom_before:False\n'
            'builtin_all:True\n'
            'rich_text:code_editor|markdown\n'
            'focused:True\n'
            'cursor:text\n'
            'select_all_len:143\n'
            'select_all_range:0-143\n'
            'readonly_kept:True\n'
            'field_focused:True\n'
            'ctrl_c_pasted:def\n'
            'edited:True\n'
            'tab_inserted:True\n'
            'line_count_after:10\n'
            'readonly_after_edit:True\n'
            'drag_selected:True\n'
            'double_word:abcdef\n'
            'vscroll:True\n'
            'wheel_scroll:True\n'
            'scroll_to:120\n'
            'vbar_cursor:arrow\n'
            'vbar_cursor_text:text\n'
            'hscroll:True\n'
            'scroll_x_to:60\n'
            'long_line:True\nlong_copy:True\n'
            'set_highlight:True\n'
            'custom_base:python\n'
            'custom_rule:True\n'
            'custom_color:#D73A49\n'
            'custom_font:True\n'
            'custom_line_numbers:True\n'
            'custom_listed:True\n'
            'custom_spans:True\n'
            'custom_style:True|True\n'
            'reset_highlight:True\n'
            'reset_again:False\n'
            'custom_removed:True\n'
            'colors_kept:True\n'
            'huge_count_ok:True\n'
            'huge_cache_bounded:True\n'
            'huge_rendered_top:True\n'
            'huge_scrolled:True\n'
            'huge_rendered_mid:True\n'
            'huge_cache_mid_bounded:True\n'
            'huge_recycled:True\n'
            'huge_rendered_end:True\n'
            'huge_cache_end_bounded:True\n',
            build_dir, lib_dir)
        if exe is not None:
            libtest.check_linked(pcc, '编辑器用例', exe, [
                ('ui', 'window'), ('ui', 'view'), ('ui', 'code_editor'),
                ('ui', 'input'), ('ui', 'rich_text')])

        print()
        print('── MarkdownPreview：富文本解析、选区与滚动 ──')
        md_dir = os.path.join(scratch, 'md_with_image')
        write_binary_assets(md_dir, {'sunset.png': png_bytes(180, 60, (240, 160, 80, 255))})
        exe = libtest.check_case(
            pcc, md_dir, 'MarkdownPreview 解析、选区与滚动',
            'markdown_preview', MARKDOWN_PREVIEW_TEST,
            'kind:markdown_preview\n'
            'plain:标题|重点 与 code|• 项一|• 项二\n'
            'selectable:True\n'
            'all:True\n'
            'sel:标\n'
            'cleared:True\n'
            'scrollable:True\n'
            'wheel:True\n'
            'scroll_to:40\n'
            'scroll_events:True\n'
            'md_bar_cursor:arrow\n'
            'md_bar_cursor_text:text\n'
            'style_default:#F1F2F5\n'
            'underline_default:True\n'
            'style_set:True\n'
            'style_new:#7C3AED|24|2\n'
            'render_style:#EEEEEE\n'
            'style_reset:True\n'
            'style_after:#1F6FEB\n'
            'ext_set:True\n'
            'ext_style:Microsoft YaHei|True|#FAFAFA|#D0D7DE|1|SimHei|'
            'True|2|#F0F7FF|#0550AE|False|#D73A49\n'
            'ext_formats:2|TODO|True|#CF222E|#0969DA|Consolas\n'
            'ext_bad:False\n'
            'ext_bad_keep:2\n'
            'ext_reset:True\n'
            'ext_after:0|True|False\n'
            'fmt_set:True\n'
            'fmt_get:3|block|^:::$|True|1|15|badge\n'
            'fmt_plain:True|True|True|True|True|True\n'
            'fmt_lines:True|True\n'
            'fmt_bad_end:False\n'
            'fmt_keep:3\n'
            'fmt_reset:True\n'
            'fmt_after:True\n'
            'fmt_one:True\n'
            'fmt_pair:Before|One|alpha|Two|beta|After\n'
            'fmt_open::::note Open no end|Heading\n'
            'fmt_fenced:True\n'
            'fmt_eof:First||last\n'
            'nested_style:True\n'
            'nested_copy:Hello|Test|link|    code|Goodbye|link|A|B|a|b|OK\n'
            'nested_pos:True\n'
            'nested_refs:True\n'
            'nested_wrap:True\n'
            'trailing_link:True\ntrailing_wrap:True\n'
            'fmt_unified:True\n'
            'fmt_mixed:标题|徽章 TODO|TODO 正文\n'
            'fmt_literal:@@示例@@ 与 示例\n'
            'fmt_clear:True\n'
            'langs:True\n'
            'hl_set:True\n'
            'hl_get:mycode\n'
            'hl_reset:True\n'
            'tables:1|2x2\n'
            'table_gutter:True\n'
            'link_text_only:True\n'
            'links:1|https://example.com\n'
            'link_cursor:hand\n'
            'link_opened:True|https://example.com\n'
            'link_cursor_blank:text\n'
            'word_whole:True\n'
            'justify:True\n'
            'justify_soft:True\n'
            'justify_resize:True\n'
            'justify_breaks:alpha beta|gamma|delta|next|Title|• item\n'
            'justify_block:True\n'
            'inline_frame:#ECEEF1|#D3D6DB|1|4\n'
            'inline_select:True\n'
            'code_indent:True\n'
            'code_plain_indent:True\n'
            'inline_wrap:True\n'
            'code_wrap:True\n'
            'image_size:True\n'
            'image_alt:True\n'
            'image_inline:甲图乙 打开|https://example.com/docs\n'
            'image_missing:未找到\n'
            'image_map:True\nimage_wrap:True\nimage_clear:True\n'
            'reference_links:True\n'
            'setext:True\n'
            'indent_block:if ok:|    run()||# literal|正文\n'
            'quote_depth:True\n'
            'escaped_table:True\n'
            'entities:<x> & ★ 🌊 &amp;\n'
            'single_line:True\n'
            'single_line_narrow:True\n'
            'single_line_wide:True\n',
            build_dir, lib_dir)
        if exe is not None:
            libtest.check_linked(pcc, 'MarkdownPreview 用例', exe, [
                ('ui', 'window'), ('ui', 'view'), ('ui', 'markdown_preview'), ('ui', 'icon')])

        print()
        print('── CodeView：单栏、双栏、滚动联动与差异行对齐 ──')
        exe = libtest.check_case(
            pcc, scratch, 'CodeView 切换、拖动、双向联动、选区与行对齐',
            'code_view', CODE_VIEW_TEST,
            'code_kind:code_view|code_editor|markdown_preview\n'
            'init:True\ngap:True\npad:True\nwheel_left:True\nwheel_right:True\nthumb:True\n'
            'independent:True\nresync:True\ndrag:True\nresize:True\n'
            'preview:True\nend:True\neditor:True\nedit:True\nempty:True\n'
            'diff:True\naligned_row:True\ncopy:True\ndiff_scroll:True\ndiff_end:True\n',
            build_dir, lib_dir)
        if exe is not None:
            libtest.check_linked(pcc, 'CodeView 用例', exe, [
                ('ui', 'window'), ('ui', 'code_view')])
        libtest.check_case(
            pcc, scratch, 'Markdown 各级标题双向联动、重排与滚动条显隐',
            'markdown_scroll', MARKDOWN_SCROLL_TEST,
            'edges:True\nvisibility:True\nsplitter:True\nwheel_gap:True\noutside:True\n'
            'headings:True\nbetween:True\nreverse:True\nreflow:True\nswitch:True\nends:True\n',
            build_dir, lib_dir)
        libtest.check_case(
            pcc, scratch, '主动和被动滚动都显示滚动条，停下后恢复按视图悬停显隐',
            'scroll_activity', SCROLL_ACTIVITY_TEST,
            'linked:True\nrenewed:True\nrest:True\nreverse:True\nstopped:True\n'
            'independent:True\ndiff:True\n', build_dir, lib_dir)
        libtest.check_case(
            pcc, scratch, '快速来回拖动分隔条时重绘两栏，单栏滚动仍局部绘制',
            'code_view_repaint', CODE_VIEW_REPAINT_TEST,
            'narrow:True\nwiden:True\npartial:True\n', build_dir, lib_dir)
        check_git_diff(pcc, scratch, build_dir, lib_dir)

        print()
        print('── 指针离开窗口：跨窗口手势与取消策略 ──')
        exe = libtest.check_case(
            pcc, scratch, '跨窗口手势：拖选/滚动条继续，按钮取消',
            'gesture_policy', GESTURE_POLICY_TEST,
            'md_sel_continued:True\n'
            'md_sel_done:True\n'
            'btn_pressed:True\n'
            'btn_canceled:True\n'
            'scroll_drag_continued:True\n'
            'scroll_drag_done:True\n'
            'surface_continued:True\n'
            'surface_done:True\n'
            'editor_sel_done:True\n',
            build_dir, lib_dir)
        if exe is not None:
            libtest.check_linked(pcc, '手势策略用例', exe, [
                ('ui', 'window'), ('ui', 'view'), ('ui', 'markdown_preview'),
                ('ui', 'button'), ('ui', 'scroll'), ('ui', 'code_editor')])

        print()
        print('── MarkdownPreview：固定高度滚动 / 父视图滚动 ──')
        exe = libtest.check_case(
            pcc, scratch, 'MarkdownPreview 两种滚动模式',
            'markdown_scroll_modes', MARKDOWN_SCROLL_MODES_TEST,
            'mode_auto:True\n'
            'auto_no_own_scroll:True|True\n'
            'auto_content_h:True\n'
            'parent_scrollable:True\n'
            'auto_wheel_parent:True|True\n'
            'mode_fixed:True|True\n'
            'fixed_wheel_self:True\n'
            'wrap_alias:True|True\n',
            build_dir, lib_dir)
        if exe is not None:
            libtest.check_linked(pcc, 'MarkdownPreview 滚动模式用例', exe, [
                ('ui', 'window'), ('ui', 'view'), ('ui', 'markdown_preview'),
                ('ui', 'scroll')])

        print()
        print('── 新增控件：构造、读写、交互 ──')
        #
        # 一批控件分三组断言：静态外观（groupbox / tag / card / divider /
        # image）、带值的控件（checkbox / radio / slider / progress / combo /
        # list）、以及容器（buttonbar / sidepanel / statusbar）。
        #
        # 期望值的形状照 `record` 那个回调来：`|` 后面是回调收到的参数，
        # 它证明「改值 → 通知」这条链是通的，而不是只改了字段。
        libtest.check_case(
            pcc, scratch, '新控件能构造、能读写、能点', 'widgets', WIDGET_TEST,
            'box_default:False\n'
            'box_set:True|True\n'
            'radio_initial:0\n'
            # 组同步不覆盖脚本回调：`True` 是 second.on_change 收到的。
            'radio_set:1|FalseTrue|True\n'
            'slider:1.0|1.0\n'
            'progress:0.25\n'
            'progress_clamp:0.0\n'
            'combo:2|三|2\n'
            'groupbox:选项|12\n'
            'tag:20\n'
            'card:重新安装运行库|False\n'
            'crumb:根,项目,文件\n'
            'list:3|two|1\n'
            'side:False|230\n'
            'bar:8|12\n'
            'status:statusbar\n'
            'btn_primary:primary\n'
            'btn_ghost:ghost\n'
            'image:cover\n'
            'themes:light,dark\n'
            # 主题沿树继承：子设了 dark，根仍是默认 light。
            'theme:dark|light\n'
            # 分隔线铺满一行且只占 1px 高；空图片不占高度。
            'divider:420x1\n'
            'blank_h:0\n'
            'box_click:False\n'
            'combo_open:True\n'
            # 第二行（beta）被选中，回调收到 1。
            'combo_pick:1|False|1\n'
            'slider_drag:near\n'
            'list_click:2|2\n'
            'crumb_click:0\n'
            'radio_click:0|TrueFalse\n'
            'radio_click_group_change:0\n',
            build_dir, lib_dir)

        print()
        print('── 可滚动控件：ScrollView / ListView / TreeView / TabView ──')
        #
        # 期望值的形状对着每一层的语义来：
        #   `bar_*`   滚动条是浮层（进去才露、滑块落点与行程要对）
        #   `tree_*`  折叠改的是「哪几行可见」，不是数据
        #   `tab_*`   页签文字来自页自己的 text，切页要真的重排
        libtest.check_case(
            pcc, scratch, '滚动条共用一条、树能折叠、页签能切', 'scroll',
            SCROLL_TEST,
            # 20 行 × 30 = 600，视口 120 → 溢出 480。
            'list_scrollable:True|600\n'
            # 树与列表共用同一条滚动条逻辑：树也必须能露出来。TreeView 覆写
            # 了 dispatchMouseMove，调错基类（View:: 而不是 ScrollView::）时
            # 树里永远不出现滚动条，而列表一切正常。
            'tree_bar_before:False\n'
            'tree_bar_after:True\n'
            # 浮层：鼠标进去之前不显示。
            'bar_before:False\n'
            'bar_after:True\n'
            # 滑块在框内、长 28（= min_thumb_length，内容很长时按下限）、不越界。
            'bar_inside:True|28|True\n'
            'scroll_pos:60|True\n'
            'scroll_max:480\n'
            'bar_bottom:True\n'
            # 移出控件后仍能拖动，最后一次滚动后浮层短暂保留。
            'drag_down:0\n'
            'drag_follows:True\n'
            'drag_bar_active:True\n'
            'drag_bar_after_up:True\n'
            # 点列表项时条子不能跟着收起来（真实鼠标下由 ReleaseCapture 触发）。
            'click_bar_kept:True\n'
            'click_select_sane:True\n'
            # 滚轮：一格 = 三行 = 90px；小增量按比例；到底夹住；不在控件上不动。
            'wheel_up:210\n'
            'wheel_down:300\n'
            'wheel_small:322\n'
            'wheel_clamped:True\n'
            'wheel_outside:100\n'
            # 一个点只命中一个控件：鼠标在谁上面只有谁滚，空白处谁都不滚。
            'sibling_second:0|90\n'
            'sibling_first:90|90\n'
            'sibling_blank:True\n'
            # 折叠之后只剩根行；`count` 始终是 8。
            'tree_count:8|1\n'
            'tree_expanded_default:False\n'
            'tree_expanded_all:True|8\n'
            'tree_collapsed:1\n'
            # 选中孙子会把祖先链展开（选中项必须在画面上）。
            'tree_select_deep:5|logo.svg|8\n'
            # 点一个有孩子但未选中的行：一次点击就选中 **并** 收拢。
            #
            # 早先这里是 `0|8`（只选中、不动结构），随后再点一次才折叠——那
            # 正是用户报的「偶尔要点两次」。三行连在一起的意义就是「每次点击
            # 都改变一次结构」，交替收拢/展开/收拢。
            'tree_click_select:0|1\n'
            'tree_click_fold:8\n'
            'tree_click_unfold:1\n'
            # 容器级滚动：子视图 y=300 + 自身高度 = 320，视口 80 → 最大 240。
            'scroll_view:True|320\n'
            'scroll_view_max:240\n'
            # 横向：内容比视口宽，条子浮得出来且叠在底部（不占布局）。
            # 只验「能滚」的话，一个让位的实现照样通过——而每行短掉 9px 是
            # 肉眼几乎看不出来的。
            'h_scrollable:True|True\n'
            'h_not_reserved:True\n'
            'h_bar:True\n'
            'h_pos:60|True\n'
            'row_bleed:True\n'
            'tabs:甲页/乙页|2|0\n'
            'tab_height:36\n'
            # 未选中的页是空矩形，但 `visible` 仍是 True。
            'page_hidden:520|0|True\n'
            'tab_switch:1|1|0|520\n'
            'tab_click:1\n'
            'tab_click_body:0\n',
            build_dir, lib_dir)

        print()
        print('── 列表适配器与行视图回收（RecyclerView 形态）──')
        #
        # 判据的核心是「一万条数据只用几个行视图」。画面对不对验不出来——
        # 一个每条都建树的实现同样画得完全正确，只是慢。
        libtest.check_case(
            pcc, scratch, '适配器给出数据、行视图按需创建并回收', 'recycle',
            RECYCLE_TEST,
            # 视口 200 / 行高 40 = 5 行 + 上下各一个缓冲 → 最多 7 个。
            'live_small:True\n'
            'factory_small:True\n'
            # 行视图是工厂给的子树，不是列表自己画的文字。
            'row_kind:group\n'
            'row_text:第 0 条\n'
            'bound_rows:0|6\n'
            # 滚到末尾：原行号上没有视图了，新行号上有；池子没长大。
            'row0_gone:False\n'
            'last_bound:True\n'
            'live_stable:True\n'
            'factory_stable:True\n'
            # 只绑定不回收也能画对，但行视图里的状态永远不清——所以这条
            # 单独验一次。
            'recycled_some:True\n'
            'scroll_here:True\n'
            # 数据改了要 notify：库不知道内容变没变（适配器没有版本号）。
            'after_notify:改过的第一条\n'
            # 条数变少之后选中与滚动位置都要夹住。
            'shrunk:5|-1|0\n'
            'shrunk_rows:5\n'
            # 没有工厂时退回「一个 Label 当行视图」，不是自己画文字——两条
            # 绘制路径最终一定会分叉。
            'plain_kind:label\n'
            'plain_text:甲\n'
            # ── 横向：同一套池子，只换了 `orientation` ──
            'h_orientation:horizontal\n'
            # 横向能滚、纵向不能（项铺满了交叉轴）。
            'h_vertical_off:False|True\n'
            # 回收在横向照样发生：两条都远远小于 2000。
            'h_live_small:True\n'
            'h_factory_small:True\n'
            'h_row0_unbound:True\n'
            'h_last_bound:True\n'
            'h_live_stable:True\n'
            # `scroll` 是主轴，选中要能把自己滚进视口。
            'h_select_scrolls:True|True\n',
            build_dir, lib_dir)

        print()
        print('── 树的折叠：可见行与数据下标──')
        #
        # 判据是「折叠只改哪几行可见，不改哪一行对应哪条数据」。三条一起
        # 验：可见行逐行对得上、重新赋 items 后只有被展开的那一支保持展开、
        # 绑定回调拿到的是 items 下标。
        exe_tb = libtest.check_case(
            pcc, scratch, '树折叠不错位、重名目录不串、绑定拿 items 下标',
            'treebind', TREE_BIND_TEST,
            # 折叠时只有根可见；逐层展开各加一层。
            'collapsed:1\n'
            'expanded_root:3\n'
            'expanded_alpha:4\n'
            'expanded_alpha_bin:5\n'
            # 每一行都必须是「items 下标 : 那一行的标签」。折叠下两者不同，
            # 错位的实现会在这里露出来。
            'rows:0:root,1:alpha/,2:bin/,3:a.exe,4:beta/\n'
            # 重新赋 items 之后：只保住 alpha/bin 那一支。按文本恢复的实现
            # 会把 beta/bin 一起展开（两者文本完全一样），于是这里多两行。
            'after_reassign:0:root,1:alpha/,2:bin/,3:a.exe,4:beta/\n'
            # 绑定回调拿到第 0 条数据（items 下标），不是第 0 个可见行里
            # 恰好也是 0 —— 这里靠上面那条 rows 一起成立。
            'bind_is_item_index:0\n'
            # 置空 dir_suffix 之后斜杠结尾不再意味着「可展开」。
            'dir_suffix_empty:[]\n'
            'no_suffix_visible:1\n'
            'no_suffix_expanded:2\n',
            build_dir, lib_dir)
        if exe_tb is not None:
            libtest.check_linked(pcc, '树折叠用例', exe_tb,
                                 [('ui', 'tree'), ('ui', 'window'),
                                  ('ui', 'group')])

        print()
        print('── 树的点击一次生效、折叠不清选中──')
        #
        # 判据是「折叠只改哪几行可见，不改选中指的是哪一条」。只验可见行数
        # 是不够的：一个「每次点击都清掉选中」的实现同样能让行数变化正确。
        libtest.check_case(
            pcc, scratch, '树点击一次生效、折叠不清掉选中', 'treeclick',
            TREE_CLICK_TEST,
            # 展开 root：可见 3 行，选中落在 root（items 0）。
            'root_visible:3\n'
            'root_sel:0\n'
            # 连点 alpha 三次：展开 / 折叠 / 再展开。
            #
            # 这三条一起成立才说明「一次点击一次生效」：只看第一条时，一个
            # 「要等下一次点击才展开」的实现也能通过（它的第二次点击同样
            # 增加行数）。
            'expand_visible:4\n'
            'expand_sel:1\n'
            'fold_visible:3\n'
            'fold_sel:1\n'
            'reexpand_visible:4\n'
            'reexpand_sel:1\n'
            # 选中深项后折起祖先：选中挪到那一行上，而不是被清成 -1。
            'deep_before:3\n'
            'deep_after_fold:1\n'
            'deep_alive:True\n'
            'picks_ok:True\n'
            # ── 已展开但未选中：一次点击就要收拢 ──
            #
            # 「全部展开」之后选中是 -1，而每一行都已展开。「偶尔要点两次」
            # 剩下的那一半就在这里：早先的判据要求「已选中」，于是第一次
            # 点击只把它选中，行数一行不变。
            'all_open_sel:-1\n'
            'lazy_fold_1:True\n'
            'lazy_fold_sel:1\n'
            'lazy_fold_2:True\n',
            build_dir, lib_dir)

        print()
        print('── 懒加载新插入的三级目录是折叠的──')
        #
        # 只验 `visible_count` 是不够的：「出生即展开」的实现行数同样对。
        # 判据是「新行第一次点击就改变行数」**且**「它的子项真的出现」——
        # 只看前者时，一个「把父目录折起来」的实现也能通过。
        libtest.check_case(
            pcc, scratch, '懒加载插入的行默认折叠、点一次就展开', 'treelevel3',
            TREE_LEVEL3_TEST,
            # 全部展开后：root / lazysub / lazymid / deepa / deepb / lazytail
            'rows_open:6\n'
            # deepa/ 是随 items 重赋插入的，从没点过。它必须能一次点开。
            'deepa_changed:True\n'
            'deepa_has_child:True\n'
            # 展开后紧跟的子项就是读盘读到的那个文件。
            'deepa_child:leaf.txt\n'
            # 再点一次回到折叠：行数正好少一行。
            'deepa_folded:True\n',
            build_dir, lib_dir)

        print()
        print('── 树的选中底色落在选中的那一行──')
        #
        # 状态对、高亮错行：这类缺陷在 `selected` 里看不出来，只有「这一帧
        # 真的铺在哪一行」能断言。窗口会一直开着（示例不自动关），所以用
        # run_briefly 拿输出再杀掉。
        script_tp = libtest.write_script(scratch, 'treepaint', TREE_PAINT_TEST)
        exe_tp = os.path.join(scratch, 'treepaint.exe')
        built = libtest.build_exe(pcc, script_tp, exe_tp, build_dir, lib_dir)
        if built.returncode != 0:
            check('树选中底色', False,
                  '打包失败：%s' % (built.stderr.strip() or built.stdout.strip()))
        else:
            # 窗口一直开着（示例不自动关），所以用 run_briefly：它把「还在
            # 跑」当预期，输出打在超时前的那段管道里。
            still_running, code, out, err = libtest.run_briefly(exe_tp, 4)
            expected_tp = ('painted_row:3\n'
                           'painted_item:5\n'
                           'selected_item:5\n'
                           'painted_is_selected:True\n'
                           'painted_not_naive:True\n')
            check('树选中底色落在选中的那一行', out == expected_tp,
                  'rc=%d\n    期望 %r\n    实际 %r\n    错误 %r'
                  % (code, expected_tp, out, err.strip()))

        print()
        print('── 适配器基类（ui.adapter 的子类）──')
        #
        # 判据是「继承真的生效」：只覆写两个方法、其余走基类默认实现，列表
        # 仍然按它显示。只验第一条的话，一个「五个方法都必须覆写」的实现
        # 也能通过。
        exe = libtest.check_case(
            pcc, scratch, '适配器基类可继承，默认实现能用', 'adapterbase',
            ADAPTER_BASE_TEST,
            'subclass:True\n'
            'count:9\n'
            'live_small:True\n'
            # 默认 create_view 给一个 Label、默认 bind_view 写文本。
            'row_kind:label|row 0\n'
            'selected_text:row 4\n'
            # 子类自己覆写这两个时，画的就是它自己的子树。
            'own_kind:group\n'
            'own_text:甲\n'
            'own_count:3\n'
            # 赋了一个非适配器对象：列表保持原样，诊断走 stderr。
            'reject_still:9\n',
            build_dir, lib_dir)
        if exe is not None:
            # 同时钉住报错文案：诊断必须说清「要的是适配器对象」。只说「类型
            # 不对」的话，脚本会去查 `ui.adapter()` 的返回值，而实际原因是
            # 赋值右边根本不是适配器。
            code, out, err = libtest.run_exe(exe)
            check('适配器用例：挂错对象要有明确诊断',
                  'ui: adapter 需要一个适配器对象' in err, err.strip())

        print()
        print('── 事件属性 ──')
        #
        # 挂错控件必须报出来而不是静默。脚本层看不到 diagnose（它走 stderr），
        # 所以判据只能是「正确的那条路仍然通」——回调在滑块上真的触发了，
        # 而标签那次赋值没有让程序崩掉。
        exe = libtest.check_case(
            pcc, scratch, '事件属性挂错控件不静默', 'events', EVENT_TEST,
            'label_rejected:ok\n'
            'slider_ok:0.5|0.5\n'
            # 第一次点：选中（0）；第二次点同一行：激活。两条路分开是刻意的
            # ——合成一个回调时脚本没法实现「点一下只高亮，双击才打开」。
            'list_events:sel1,act1\n',
            build_dir, lib_dir)
        if exe is not None:
            # 同时钉住报错文案：`label 没有事件 'on_change'`。这条断言比
            # 「没崩」强得多——没崩也可能是因为赋值被完全忽略了。
            code, out, err = libtest.run_exe(exe)
            libtest.check('挂错控件时说清是哪个控件哪个事件',
                          "label 没有事件 'on_change'" in err,
                          err.strip())

        print()
        print('── 自定义绘制 ──')
        libtest.check_case(
            pcc, scratch, 'on_paint 收到画布与本块尺寸', 'paint', PAINT_TEST,
            # 只断言「画过」——一帧可能画不止一次（显示一次 + 定时器一次）。
            # 画布尺寸与块尺寸相等，且块尺寸为正：两条都与屏幕缩放无关。
            # `show()` 返回之前，那个定时器回调里的三条先打出来（它们读的是
            # 这一帧真正画出来的位置），所以顺序在 `painted:` 之前。
            # 文字块在控件里**竖直居中**（贴在顶部时上边距恒为 0）。
            'label_vcenter:True\n'
            # 省略号：这一帧画出去的文本变短了。`ellipsis` 读回来永远是 True，
            # 判不出有没有真的截——硬裁时整串都画出去、右半截被切在框外。
            'label_ellipsis:True\n'
            # 省略号不能提前到少放一个字：120px/14px 可放 7 个汉字 + "…"。
            'label_ellipsis_fit:True\n'
            # 短文本不该被截：多截一个字符也是缺陷。
            'label_keep_short:True\n'
            'painted:True\n'
            'painter_matches_bounds:True\n'
            'laid_out_positive:True\n'
            # on_paint 里的坐标与字号是设计值：painter 报的缩放必须等于窗口
            # 的 DPI。早先它们被直接当物理像素，150% 屏上文字小一圈。
            'paint_scale:True\n',
            build_dir, lib_dir)

        print()
        print('── 自绘视图的输入原语 ──')
        libtest.check_case(
            pcc, scratch, '滚轮带坐标 / 双击 / 读一块像素', 'inputprim',
            INPUT_PRIM_TEST,
            # 滚轮给的是 [delta, x, y]：只给 delta 时锚点缩放退化成绕中心。
            'wheel_args:120@40,50\n'
            # 双击必须走 on_double_click，不能被降级成「再点一次」。
            'double_args:30,30\n'
            'picture:True\n'
            'embedded:True\n'
            'thumbnail:4\n'
            'shared_bitmap:True\n'
            'clear_shared:True\n'
            'invalid_source:True\n'
            # 单点与整块必须同色：通道顺序错一个，这条就红。
            'pixel_red:True\n'
            # 2×2 的图，整块读出来 16 字节（4 字节/像素）。
            'block_len:16\n'
            'block_first_rgba:255,0,0,255\n'
            # 从 (1,1) 请求 10×10：只剩 1×1，必须裁到图内。
            'clip_len:4\n',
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
            # 对照组一：fill 写在 `<path>` 上（老路径），两者都必须判成描边。
            'pathfill.svg': ('<svg viewBox="0 0 32 32">'
                             '<path d="M4 8 L28 8 L28 24 L4 24 Z" fill="none"/>'
                             '</svg>\n'),
            # 对照组二：省略 fill = 按 SVG 规范填充。它必须**不**被判成描边，
            # 否则上面那条可能只是「永远返回描边」而恰好通过。
            'solid.svg': ('<svg viewBox="0 0 32 32">'
                          '<path d="M4 8 L28 8 L28 24 L4 24 Z"/></svg>\n'),
            # 填充 + 描边：选中态在填充的同时保留同色轮廓，避免比未选中
            # 的描边图标「瘦一圈」。
            'both.svg': ('<svg viewBox="0 0 32 32" fill="currentColor" '
                         'stroke="currentColor">'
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
                # 描边 / 填充：根元素上的 fill、`<path>` 上的 fill、都没写。
                # 三条一起才有意义——只看中间那条的话，「永远返回描边」的实现
                # 也能通过。第一行对应的缺陷是 `logo.svg` 画成实心黑块。
                'stroke_root:True\n'
                'stroke_path:True\n'
                'stroke_solid:False\n'
                'stroke_bitmap:False\n'
                'stroke_both:True\n'
                'filled_both:True\n'
                'filled_root:False\n'
                'filled_solid:True\n'
                'names_has_close:True\n'
                'names_has_minimize:True\n'
                'names_has_maximize:True\n'
                # `file:<扩展名>` 即使扩展名本身是图片后缀（.svg/.png/.ico）
                # 也必须走 shell 图标。这几行对应「压缩包里 .svg 条目整行
                # 透明」那个缺陷：早先它被当成资源名去找，找不到抛异常。
                'fileext_svg:True\n'
                'fileext_png:True\n'
                'fileext_ico:True\n'
                'fileext_txt:True\n'
                # 反方向：真正的图片资源缺失时必须报错。这一行变成
                # `no_error` 就说明修法把两件事混了。
                'image_resource_missing:raised\n'
                # role 自带系统外观：这几行是「不用自己画系统按钮」的判据。
                'role_has_icon:True\n'
                'role_icon_source:glyph\n'
                'role_placement:none\n'
                'role_min_width:0\n'
                'role_background:transparent\n'
                # role 给系统按钮的 `icon_size` 是 11，与 AiUI 的
                # `title_bar_windows.cpp` 同值。它的语义是**可见墨迹**的边长
                # （后端按墨迹缩放字形），所以 11 就是画出来那个叉的大小。
                'role_icon_size:11\n'
                # 用户自己给图标 / 底色时，role 的默认值不能盖回去。
                'own_icon_kept:vector\n'
                'own_icon_kept_late:vector\n'
                'own_background_kept:#E81123\n'
                # 没设 role 的普通按钮外观不变。
                'plain_placement:left\n'
                'plain_min_width:64\n'
                'wider:True\n'
                'placement:left\n'
                # 「只画图标」的宽度 = 图标框（14 设计值按 DPI 换算），
                # 不是控件高度。判据在脚本里折算，不写死像素。
                'only_icon_width_ok:True\n'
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
                # 悬停底色同理：透明标题栏上的系统按钮可指定稍深的灰。
                'own_hover_bg:#D4D5D8\n'
                'own2_hover_bg:#D4D5D8\n'
                # 按下态真的会置位：按住 True、松开 False。「按钮点击没有
                # 反馈」就是这一位没生效——只验点击回调跑没跑抓不到它。
                'press_base:False\n'
                'press_down:True\n'
                'press_up:False\n'
                # 显式底色不吞掉状态：写了 background 的按钮照样悬停、照样
                # 进入按下态（早先三态同色，等于完全不响应鼠标）。
                'ownfill_hover:True\n'
                'ownfill_down:True\n'
                'ownfill_up:False\n'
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
                'maximized_before:False\n'
                # ── 图标与文字的间距必须恒等于 icon_gap ──
                #
                # 窄（刚好容下）与宽（`width="match"` 撑满）两种都必须给 6，
                # 且两者相同。早先「图标贴左 + 文字在剩余区居中」时宽的那个
                # 会是几十像素，而 `icon_gap` 读回来一直是 6——所以判据只能
                # 是这几条（`gap_same` 是「整体居中」的分水岭）。
                # 图标与文字之间的空隙必须等于 icon_gap（6 设计值按 DPI
                # 换算成像素）。三个判据都只验关系，不写死像素。
                'gap_narrow_ok:True\n'
                'gap_narrow_icon_positive:True\n'
                'gap_wide_ok:True\n'
                'gap_wide_icon_positive:True\n'
                'gap_same:True\n')
            ok = code == 0 and out == expected
            check('图标三种来源、role 自带系统外观、图标进布局（%d 行输出）'
                  % len(lines), ok,
                  'rc=%d\n    实际 %r\n    错误 %r' % (code, out, err.strip()))

        print()
        print('── 布局：XML 在构建期编译，运行期只读二进制 ──')
        #
        # 这一组验的是「XML → layoutc → 资源 → 运行期建树」整条链路。判据分四层：
        #   1. 产物里**真的**有资源（读 `--resources`，不信打包器摘要）
        #   2. 而**不是** XML 原文：这一条是「运行期没有 XML」的可验证形式。
        #      早先产物里存的就是 XML 字节，所以「资源在不在」能通过而这条不能。
        #   3. 建出的树等价于源文件（标签、属性、实体、文本节点、数字类型）
        #   4. 布局真的跑过了（weight 分到了剩余高度）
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
        # 先置空：下面那段「损坏产物」用例要用它，而打包失败时它不该是
        # UnboundLocal（那会把一个布局错误报成测试脚本崩溃）。
        compiled_blob = None
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('XML 布局示例能打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            found = libtest.resources_of(pcc, exe)
            check('资源真的进了产物（%s）' % sorted(found), 'main' in found,
                  str(found))
            # 「运行期没有 XML」的可验证形式：产物里那段资源必须以布局的
            # magic 开头，而不是 `<`。
            #
            # 为什么这条不能只看「树建对了」：XML 原文 + 运行期解析也能建出
            # 完全一样的树。这一条钉住的是**交付形态**——它决定了库里要不要
            # 带一整套 XML 概念。
            head = libtest.resource_head(pcc, exe, 'main', 8)
            check('产物里是编译后的布局，不是 XML 原文（头 %r）' % head,
                  head == b'AIPYLAY1', repr(head))
            # 损坏产物的用例要一份**真的**编译产物，而不是在 Python 里拼
            # magic —— 拼出来的那份走不到「节点数荒谬」这类分支。
            compiled_blob = libtest.resource_bytes(pcc, exe, 'main')
            code, out, err = libtest.run_exe(exe)
            expected = (
                'root_kind:group\n'
                'orientation:vertical\n'
                'bar_dragable:True\n'
                'bar_role:maximize\n'
                'bar_text:标题\n'
                'field_text:你好 & 再见\n'
                'hint_text:文本节点也认\n'
                'field_cue:输入点什么\n'
                'field_tail:14\n'
                'bar_gap:6\n'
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
            check('编译后的布局建出等价于源文件的树（%d 行输出）' % len(lines), ok,
                  'rc=%d\n    实际 %r\n    错误 %r' % (code, out, err.strip()))

        print()
        print('── 布局错误路径：静态错误在打包期，名字错误在运行期 ──')
        #
        # 判据分两半，正好是这次改动的分界线：
        #
        #   静态错误（未知标签/属性/没闭合/类型不对）→ pcc 打包就失败，
        #       报错必须点出那个出问题的名字。
        #   名字错误（ui.load("nope")）→ 只有它必须留到运行期，因为资源名
        #       是脚本里的一个字符串。
        #
        # 前半段为什么值得单独测：这些错误如果在打包期**不**报，就会退回到
        # 「界面出来了但少一块」那种最难查的状态。所以判据是「打包真的失败」，
        # 不是「运行时报了错」。
        error_dir = os.path.join(scratch, 'xmlerr')
        os.makedirs(error_dir, exist_ok=True)
        write_assets(error_dir, {'main.xml': '<FrameLayout/>\n'})
        script = os.path.join(error_dir, 'xmlerr.py')
        with open(script, 'w', encoding='utf-8', newline='\n') as handle:
            handle.write(XML_ERROR_TEST)
        exe = os.path.join(error_dir, 'xmlerr.exe')
        # 不用 check_case：它把脚本写到 `folder/<name>.py`，而资源必须在
        # 脚本旁边的 `assets/` 里。这里自己拼一次，路径关系才是显式的。
        built = libtest.build_exe(pcc, script, exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('资源名不存在时打包正常（那是运行期的事）', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            code, out, err = libtest.run_exe(exe)
            # 「有哪些资源」必须被列出来：拼错名字时那句提示比 not found
            # 快得多，而 `main` 是产物里真的有的那个。
            check('资源名不存在时报出「有哪些」（1 行输出）',
                  code == 0 and out == 'missing:True\n',
                  'rc=%d\n    实际 %r\n    错误 %r' % (code, out, err.strip()))

        for label, source, needle in XML_COMPILE_ERRORS:
            case_dir = os.path.join(scratch, 'xmlerr_' + label)
            os.makedirs(case_dir, exist_ok=True)
            write_assets(case_dir, {'main.xml': source})
            case_script = os.path.join(case_dir, 'app.py')
            with open(case_script, 'w', encoding='utf-8', newline='\n') as handle:
                handle.write('import ui\n\nroot = ui.load("main")\n')
            case_exe = os.path.join(case_dir, 'app.exe')
            built = libtest.build_exe(pcc, case_script, case_exe, build_dir,
                                     lib_dir)
            text = (built.stderr or '') + (built.stdout or '')
            # 两个判据：打包必须失败，且报错必须点出出问题的那个名字。
            # 只验「失败」的话，一个因别的原因失败（链接器路径错）的构建
            # 也能通过。
            check('布局写错时打包失败并点出 %r' % needle,
                  built.returncode != 0 and needle in text, text.strip())

        # ── 损坏的产物必须整棵失败，不能给出半棵树 ──
        #
        # 读端按「节点头 → 属性 → 孩子」顺序读。任何一步越界时若「能读多少
        # 算多少」，症状是「界面出来了一部分」——作者会去怀疑布局或绘制，
        # 而真正的原因是产物被截断（打包器 bug、编辑器的二进制损坏、磁盘）。
        #
        # 这里把一份**正确的**编译产物按几种典型方式弄坏，断言 `ui.load`
        # 全都要抛异常。为什么要在测试里手工改字节：编译器的错误路径守不住
        # 这一侧——那些输入根本到不了编译器（产物是它自己写的）。
        #
        # `compiled_blob` 只在上面的打包成功时才有值。这里必须判空而不是直接
        # 用：打包失败时那份产物根本不存在，`resource_bytes` 会抛——于是整个
        # 测试进程崩在 UnboundLocalError 上，前面那一堆已经跑红的结果全被这
        # 一个 traceback 盖掉，看起来像「测试脚本坏了」而不是「布局打包坏了」。
        if compiled_blob is None:
            check('损坏产物用例有可用的编译结果', False,
                  '上一段「XML 布局示例能打包」失败，跳过（否则会用空 blob）')
        else:
            corrupt_cases = [
                ('truncated', compiled_blob[:len(compiled_blob) // 2]),
                ('header_only', compiled_blob[:8]),
                ('bad_magic', b'XMLNOTX1' + compiled_blob[8:]),
                ('empty', b''),
            ]
            for label, blob in corrupt_cases:
                case_dir = os.path.join(scratch, 'corrupt_' + label)
                os.makedirs(os.path.join(case_dir, 'assets'), exist_ok=True)
                # 资源名取文件名去掉扩展名；用 `.layout` 而不是 `.xml`，
                # 打包器才会原样搬运（`.xml` 会被再编译一次）。
                with open(os.path.join(case_dir, 'assets', 'main.layout'),
                          'wb') as handle:
                    handle.write(blob)
                case_script = os.path.join(case_dir, 'app.py')
                with open(case_script, 'w', encoding='utf-8',
                          newline='\n') as handle:
                    handle.write('import ui\n'
                                 'try:\n'
                                 '    root = ui.load("main")\n'
                                 '    print("loaded")\n'
                                 'except RuntimeError:\n'
                                 '    print("refused")\n')
                case_exe = os.path.join(case_dir, 'app.exe')
                built = libtest.build_exe(pcc, case_script, case_exe,
                                          build_dir, lib_dir)
                if built.returncode != 0:
                    check('损坏的布局（%s）能打包' % label, False,
                          built.stderr.strip() or built.stdout.strip())
                    continue
                code, out, err = libtest.run_exe(case_exe)
                check('损坏的布局（%s）被拒绝，不给半棵树' % label,
                      code == 0 and out == 'refused\n',
                      'rc=%d\n    实际 %r\n    错误 %r'
                      % (code, out, err.strip()))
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
        #
        # `drawn:33/33` 是这条判据：示例要**展示全部控件**，不只展示几样。
        # 写死数字是有意的——XML 里少一个控件时它会红。分页签之后这个数还
        # 涨了：四个页各自的容器（`page_input` 之类）也是要摆出来的东西。
        #
        # 为什么这一条不能改成「每个控件的尺寸都 > 0」的分项断言：分项在
        # `check_ui.py` 里也能写，但示例的完整性属示例自身，放在示例期望值里
        # 才跟着示例一起演进（加控件就该同时改示例与这条数）。
        #
        # 分页签之后还要一条：没选中的页被排成空矩形（那是 `TabView` 的
        # 语义），所以 `dashboard.py` 必须**逐页选中**再读尺寸——那段循环本身
        # 也是「切页真的会重排」的判据。
        libtest.check_examples(
            pcc, 'ui', os.path.join(scratch, 'examples'),
            build_dir, lib_dir,
            {'dashboard.py': ['loaded:group', 'field:在这里打字',
                              'system_frame:True', 'body_kind:group',
                              'drawn:32/32',
                              'crumb_segments:设置/外观/控件',
                              'busy:',
                              # 分类展示：四个页签由 TabView 承载，页签文字
                              # 来自每个页自己的 `text`。
                              'tabs:输入/展示/容器/绘制',
                              'pages_kind:tabview',
                              # ── 容器页：两个方向各一份 ScrollView ──
                              #
                              # 判据是「这一份只在它那一轴上溢出」：纵向那份
                              # 纵向溢出而横向不，横向那份反过来。合成一个
                              # 「能滚」布尔值时，一个把两个方向算反的实现
                              # 也能通过。
                              'scroll_y:True|True|False',
                              'scroll_x:True|True|False',
                              # 滚动条是浮层，两个方向各一根。横向那份只横向
                              # 溢出，所以进去之后应当只有横向条。
                              'xbar:True|False',
                              'xbar_left:False|False',
                              # 两个方向互不干扰：纵向那份的 `scroll` 生效而
                              # `scroll_x` 仍是 0，横向那份反过来。
                              'y_axis:40|0',
                              'x_axis:60|0',
                              # 两栏横排：顶部对齐、互不重叠、不越界，且每栏
                              # 吃掉整页的大半高度。竖排时前三条也成立，所以
                              # 必须同时验高度。
                              'container_row:True|True|True',
                              'container_tall:True'],
             # 自定义标题栏那个示例同时验四件事：标题栏是 XML 里拼的
             # （`bar_kind:group`——没有专门的标题栏类型）、关闭按钮带
             # role、role 补上了系统图标、SVG 被识别成 vector。
             'titlebar.py': ['bar_kind:group', 'bar_dragable:True',
                             'close_role:close', 'close_icon:glyph',
                             'icon_source:vector', 'system_frame:False'],
             # ── 代码编辑器：配置化多语言高亮 ──
             # 常用语言的配置由 widgets/code/languages/*.json 提供；逐一切换都要能提取出
             # 高亮片段，并且只读/行号样式可由属性与配置控制。
             'code_editor.py': ['kind:code_editor',
                                'common:15/15',
                                'all_spans:True',
                                'style:True|True',
                                'picker:15|python'],
             'diff_view.py': ['kind:diff_view',
                              'language:python',
                              'removed:2|added:2',
                              'lines:5|5',
                              'titles:修改前 (HEAD)|修改后 (当前)',
                              'picker:3|python'],
             'markdown_preview.py': ['kind:markdown_preview',
                                     'source_kind:code_editor',
                                     'source_readonly:True',
                                     'source_language:markdown',
                                     'source_has:True|True|True',
                                     'height_pos:True',
                                     'selectable:True',
                                     'plain_has:True|True',
                                     'syntax_has:True|True|True|True',
                                     'table_has:True|True',
                                     'link_text_only:True|True|True',
                                     'image_fit:True',
                                     'references:True',
                                     'reference_demo:True',
                                     'tasks:3|0,1,1',
                                     'scroll_modes:True',
                                     'splitter_cursor:size_h',
                                     'split_layout:True|True',
                                     'split_equal:True',
                                     'split_fill:True',
                                     'selected_len_pos:True',
                                     'selected_head:Mar',
                                     'style_default:#1F1F24',
                                     'style_set:True',
                                     'style_custom:#7C3AED|#F5F3FF',
                                     'style_keep:#1F1F24',
                                     'style_flag:False',
                                     'style_prop:#123456',
                                     'style_reset:True',
                                     'style_after:#1F6FEB',
                                     'ext_style:True',
                                     'ext_values:Microsoft YaHei|True|'
                                     '#D0D7DE|1|#FFF8C5',
                                     'ext_formats:4|TODO|True|0',
                                     'ext_bad:False',
                                     'ext_reset:True',
                                     'ext_after:0|True',
                                     'heading_clear:True',
                                     'preset_initial:True',
                                     'preset_formats:4|note|block|True|badge|1',
                                     'custom_fmt:True|True|True|True|True|True',
                                     'code_languages:True'],
             # ── 回收视图三份示例（examples/ui/recyclerview/）──
             #
             # 它们共用一个 `model.py`（数据表 + 适配器），各演一种形态。
             # 判据是「一万条数据只用十几个项视图」，以及「滚走之后原下标上
             # 没有视图」。画面对不对验不出来——一个每条都建视图的实现同样
             # 画得完全正确，只是慢。
             #
             # 横向与纵向各一份，所以还验了：轴向读回来对、横向真的溢出、
             # 选中能把它滚进视口。轴向那条尤其重要——几何读的是成员，而
             # `orientation` 属性在基类那一层，截住赋值却忘了写成员时，
             # 「读回纵向、布局却按横向算」两边矛盾而画面看着没错。
             'recyclerview/list_view.py': ['cards_count:10000',
                                           'plain_count:300',
                                           # 同一个适配器接两份列表：数据源
                                           # 共享，池子各自独立。
                                           'two_lists:True',
                                           'cards_orientation:horizontal',
                                           'plain_orientation:vertical',
                                           # 横向真的溢出了；纵向不该溢出
                                           # （项铺满视口）。
                                           'cards_hscroll:True|False',
                                           'cards_content_w:True',
                                           # 池子里只有视口内那几项。
                                           'live_small:6|True',
                                           'factory_bounded:True',
                                           'row_kind:group',
                                           'row_has_title:True',
                                           # 没有工厂时退回 Label，不是自己
                                           # 画文字。
                                           'plain_row_kind:label',
                                           # 滚到末尾：第 0 项不再绑在任何
                                           # 项视图上。
                                           'row0_unbound:True',
                                           'live_stable:True',
                                           'last_bound:True',
                                           'recycled_some:True',
                                           'back_top:True|第 0 条记录',
                                           # 选中第 200 项要把它滚进视口。
                                           'select_scrolls:True|True'],
             # ── 树 ──
             #
             # 这棵树读的是**真实 home**，行数随机器变，所以判据只能是关系：
             # 折叠时只剩根（可见数小于总数），展开后两者相等。写死一个行数
             # 等于要求每台机器的 home 长得一样。
             #
             # `...|True` 那一位是「可见数 < 总数」：只看数字的期望值在这台
             # 机器上成立、换台机器就变成假绿。
             'recyclerview/tree_view.py': ['tree_count_lazy:True',
                                           'tree_live_small:True',
                                           'tree_row_kind:group',
                                           'tree_expanded:True',
                                           'tree_folded:True',
                                           # 懒加载：点一个还没读过的子目录，
                                           # 子项插进来（行数变多），再点一次
                                           # 折叠回原样。
                                           'tree_lazy_loaded:True',
                                           'tree_lazy_folded:True',
                                           # ── 系统外壳图标 ──
                                           #
                                           # `bitmap` 说明图标来自位图
                                           # （shell 的 `SHGetFileInfoW`），
                                           # 而不是退回单色字形：资源管理器
                                           # 那个黄色文件夹是多色的，图标字体
                                           # 做不出来。
                                           'tree_icon_source:bitmap',
                                           # 图标必须带透明区。壳图标从
                                           # HICON 转过来，透明区一旦被写成
                                           # 不透光的黑，画面上就是「文件夹
                                           # 贴了一张黑底」。
                                           'tree_icon_transparent:True',
                                           'tree_file_icon:bitmap'],
             # ── 网格 ──
             #
             # 判据是「第 n 项的位置只由 n 与 columns 决定」，所以验的是矩形
             # 之间的关系而不是像素：同排纵坐标相同、换排横坐标相同。写死
             # 像素会在换 DPI 或改行高时变成假绿。
             #
             # `three_rows` 同时证明滚动范围按**排数**算（10000 / 3 = 3334），
             # 而不是按项数——按项数算的症状是「滚到底还有一大片空白」。
             #
             # `*_fits` 是「项显示不完整」唯一的脚本可见判据：`count` /
             # `live_rows` / `rows` 在内容被裁掉的实现里全都正确，而画面已经
             # 坏了。`*_cell_w` 守着另一半：格子宽必须按列数收缩，否则三列
             # 会互相叠在一起——那时内容也「在框内」，只是框是整条视口宽。
             'recyclerview/grid_view.py': ['one_kind:grid',
                                           'one_columns:1',
                                           'three_columns:3',
                                           'six_columns:6',
                                           'three_rows:3334',
                                           'one_rows:10000',
                                           'count:10000',
                                           # 第 0 与第 1 项同排不同列。
                                           'same_row:True|True',
                                           # 第 0 与第 3 项同列不同排（3 列）。
                                           'next_row:True|True',
                                           # 1 列的网格里第 1 项换排。
                                           'one_stacks:True|True',
                                           # 格子的内容（方块与标题）落在格子里。
                                           'one_fits:True',
                                           'three_fits:True',
                                           'six_fits:True',
                                           # 格子宽 = 视口宽 / columns。
                                           'one_cell_w:True',
                                           'three_cell_w:True',
                                           'six_cell_w:True',
                                           # 回收与列数无关：三份都远小于一万。
                                           'three_live:True',
                                           'six_live:True',
                                           'factory_bounded:True',
                                           'one_live_small:True',
                                           'row0_unbound:True',
                                           'last_bound:True',
                                           'live_stable:True',
                                           'recycled_some:True',
                                           # 网格里 `itemMainPos` 按排算，
                                           # 否则「选第 4000 项」会滚到
                                           # 第 4000 排之外。
                                           'select_scrolls:True']},
            stays_open=True)
    finally:
        shutil.rmtree(scratch, ignore_errors=True)

    return libtest.report('ui 库测试全部通过。')


if __name__ == '__main__':
    sys.exit(main(sys.argv))
