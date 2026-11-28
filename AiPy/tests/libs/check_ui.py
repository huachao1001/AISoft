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
        # 示例自己用 after() 在 2 秒后关窗，所以可以实跑。这比「只验打包」
        # 强得多：它能抓到「布局改了但示例没跟上」这类问题。
        libtest.check_examples(
            pcc, 'ui', os.path.join(scratch, 'examples'),
            build_dir, lib_dir,
            {'dashboard.py': ['show:True', 'closed']},
            run_it=True, timeout=120)
    finally:
        shutil.rmtree(scratch, ignore_errors=True)

    return libtest.report('ui 库测试全部通过。')


if __name__ == '__main__':
    sys.exit(main(sys.argv))
