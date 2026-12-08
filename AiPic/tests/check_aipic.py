"""AiPic 的验收：打包、自检、真实窗口、翻页。

── 判据分三层 ──

1. **几何层**（`--selftest`）：缩放夹取、锚点缩放、旋转宽高互换、采样切换。
   这些是纯计算，不需要窗口，也不依赖屏幕 DPI，是「看图」这个应用真正的
   行为规格。
2. **产物层**（`--linked-info`）：链进来的扩展函数必须**恰好**是脚本真的
   用到的那些——`ui.picture` 与 `image.info` 都在，`ui.save_image` 之类
   不存在的东西一个都不该有。
3. **进程层**：窗口程序在用户关掉它之前必须一直开着。「它自己退出了」是
   bug 而不是验收通过。

用法：python check_aipic.py <pcc.exe> <AiPy build 目录>
"""

import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
AIPY_TESTS = os.path.normpath(os.path.join(HERE, '..', '..', 'AiPy', 'tests',
                                          'libs'))
sys.path.insert(0, AIPY_TESTS)

import libtest

PROJECT = os.path.normpath(os.path.join(HERE, '..'))
ENTRY = os.path.join(PROJECT, 'aipic.py')

# ── 交互探针：在真实窗口里走一遍滚轮 / 双击 / 网格 ──
#
# 为什么要单独一个探针而不是直接读 `AiPic.exe` 的输出：那些交互要靠脚本
# 主动调 `win.wheel(...)` / `win.double_click(...)` 才能触发，而应用本身不
# 替用户点。探针复用同一份 `src/`，把窗口建起来、绑同一套回调、再手动喂
# 事件，断言「状态真的按交互变了」。
ANIM_PROBE = '''import os.path
import sys
import time

import ui
import image

import src.main as appmod


app = appmod.AiPicApp()
app.win.layout()
path = sys.argv()[1]
app.open_path(path)
app.win.layout()

pv = app.photo_view

# ── 滚轮：带坐标，且锚点真的钉住 ──
#
# 锚点放在看图区中心：那里一定落着像素（图是「适应窗口」放的），而四角
# 可能已经在图外。判据是缩放前后同一个视图点映射回同一个源像素。
#
# 全部交互都放进定时器回调：滚轮走「跟随动画」，`show()` 之前消息循环还没
# 跑，帧不会推进。坐标也要在 `show()` 之后重新读 bounds——150% 屏上窗口按
# 物理像素重排，show 之前的中心会落在图外。
STATE = {}


def center():
    b = pv.bounds
    return (b[0] + b[2]) // 2, (b[1] + b[3]) // 2


def step_wheel(_):
    # 必须**现在**取中心点：`bounds` 在 `show()` 之前是设计值，之后才是物理
    # 像素（150% 屏上差 1.5 倍）。早先算法在一次启动时算好并缓存，那是靠
    # 「两次恰好相等」侥幸通过的——窗口尺寸一变就落空。
    cx, cy = center()
    STATE["win_cx"] = cx
    STATE["win_cy"] = cy
    local = pv.mouse_pixel()
    STATE["zoom_before"] = pv.zoom
    app.win.mouse_move(cx, cy)
    STATE["before"] = pv.mouse_pixel()
    if pv.mouse_pixel() is None:
        STATE["before"] = pv.center_pixel()
    app.win.wheel(cx, cy, 120)
    print("wheel_has_xy:" + str(pv.animating))
    app.win.after(700, step_wheel_done)


def step_wheel_done(_):
    print("wheel_zoomed:" + str(pv.zoom > STATE["zoom_before"]))
    cx = STATE["win_cx"]
    cy = STATE["win_cy"]
    app.win.mouse_move(cx, cy)
    after = pv.mouse_pixel()
    if after is None:
        after = pv.center_pixel()
    print("anchor_pinned:" + str(STATE["before"] is not None and
                                 STATE["before"] == after))
    # 双击：适应窗口 <-> 1:1。先缩到一半，否则大图适应后本来就是 100%，
    # 双击走的是「回适应窗口」，判据会空转。
    pv.fit = True
    app.win.after(500, step_fit_for_double)


def step_fit_for_double(_):
    STATE["fit_zoom"] = pv.zoom
    pv.zoom = pv.zoom * 0.5
    app.win.after(500, step_double_actual)


def step_double_actual(_):
    cx = STATE["win_cx"]
    cy = STATE["win_cy"]
    app.win.double_click(cx, cy)
    app.win.after(600, step_double_check)


def step_double_check(_):
    print("double_actual:" + str(abs(pv.zoom - 1.0) < 0.05))
    # 再双击一次回适应窗口
    cx = STATE["win_cx"]
    cy = STATE["win_cy"]
    app.win.double_click(cx, cy)
    app.win.after(700, step_double_fit)


def step_double_fit(_):
    print("double_fit:" + str(abs(pv.zoom - STATE["fit_zoom"]) < 0.05))
    # 网格：放大到阈值以上，必须能读出像素
    pv.grid_zoom = 10.0
    pv.zoom = 16.0
    app.win.after(600, step_grid)


def step_grid(_):
    print("grid_visible:" + str(pv.grid_visible))
    print("grid_alpha:" + str(round(pv.grid_alpha, 3)))
    cx = STATE["win_cx"]
    cy = STATE["win_cy"]
    app.win.mouse_move(cx, cy)
    readout = app.pixel_readout()
    print("pixel_readout:" + str(len(readout) > 0 and "," in readout))
    app.win.after(200, step_real_wheel)


# ── 真实帧循环：动画必须靠 win.after 自己推进 ──
#
# 上面的判据都是「发事件、等墙钟、读状态」，中间不手动 tick。它们证明几何
# 与动画都对，以及「窗口真的会驱动帧」——实测踩过：回调少一个形参，第一帧
# 就抛异常，被 `ui` 吞进 stderr，画面纹丝不动而自检全绿。
def step_real_wheel(_):
    STATE["real_before"] = pv.zoom
    pv.fit = False
    pv.zoom = 1.0
    app.win.after(500, step_real_wheel_kick)


def step_real_wheel_kick(_):
    cx = STATE["win_cx"]
    cy = STATE["win_cy"]
    app.win.wheel(cx, cy, 120)
    print("real_anim_started:" + str(pv.animating))
    app.win.after(900, step_real_wheel_check)


def step_real_wheel_check(_):
    print("real_zoom_grew:" + str(pv.zoom > 1.0))
    print("real_anim_done:" + str(not pv.animating))
    pv.rotation = 90
    app.win.after(600, step_real_rotate)


def step_real_rotate(_):
    print("real_rotate_worked:" + str(pv.rotation == 90))
    pv.zoom = 16.0
    app.win.invalidate()
    app.win.after(400, step_final)


def step_final(_):
    print("real_grid_alpha:" + str(pv.grid_alpha > 0.5))
    app.win.close()


app.win.after(300, step_wheel)
app.win.show()
print("exited")
'''


def make_png(width, height, color_of):
    """最小 RGBA PNG。`color_of(x, y)` 给 (r,g,b,a)。"""
    raw = b''
    for y in range(height):
        raw += b'\x00'
        for x in range(width):
            r, g, b, a = color_of(x, y)
            raw += bytes((r, g, b, a))

    def chunk(tag, payload):
        return (struct.pack('>I', len(payload)) + tag + payload +
                struct.pack('>I', zlib.crc32(tag + payload) & 0xFFFFFFFF))

    ihdr = struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', ihdr) +
            chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))


def write_fixtures(folder):
    """造一组同目录图片，专门用来验翻页顺序。

    名字故意取 `2.png` / `10.png` / `1.png`：字典序把它们排成 1, 10, 2，
    而资源管理器排的是 1, 2, 10。翻页顺序必须跟后者。
    """
    names = ['10.png', '2.png', '1.png']
    for i in range(len(names)):
        w = (i + 1) * 4
        h = (i + 1) * 3
        data = make_png(w, h, lambda x, y: (x * 8 % 256, y * 8 % 256, 64, 255))
        with open(os.path.join(folder, names[i]), 'wb') as handle:
            handle.write(data)
    # 一个不该进列表的文件：后缀不认。
    with open(os.path.join(folder, 'notes.txt'), 'w', encoding='utf-8') as h:
        h.write('not an image\n')
    return names


def main(argv):
    if len(argv) < 3:
        print('用法: check_aipic.py <pcc.exe> <AiPy build 目录>',
              file=sys.stderr)
        return 2
    pcc = os.path.abspath(argv[1])
    build_dir = os.path.abspath(argv[2])
    lib_dir = build_dir

    scratch = tempfile.mkdtemp(prefix='AiPic_')
    work = os.path.join(scratch, 'app')
    os.makedirs(work, exist_ok=True)
    try:
        print('── 打包 ──')
        exe = os.path.join(scratch, 'AiPic.exe')
        built = libtest.build_exe(pcc, ENTRY, exe, build_dir, lib_dir)
        if built.returncode != 0:
            libtest.check('aipic.py 打包', False,
                          built.stderr.strip() or built.stdout.strip())
            return libtest.report('AiPic 验收未通过。')
        libtest.check('aipic.py 打包', True)

        # ── 产物层：链了什么 ──
        #
        # 「恰好」而不是「包含」：`ui.picture` 缺失时应用照样能启动（只是
        # 打不开图），而「产物里有 image.info」在整库链接时也成立。
        linked = set(libtest.linked_functions(pcc, exe))
        required = [('ui', 'picture'), ('image', 'info'), ('ui', 'window'),
                    ('ui', 'load'), ('fs', 'open')]
        missing = [entry for entry in required if entry not in linked]
        libtest.check('产物链进 ui.picture / image.info / fs.open', not missing,
                      '缺 %r（实际 %r）' % (missing, sorted(linked)))

        # `image.rotate` / `image.save` 没有被应用调用（旋转走绘制层、
        # 另存未实现），所以不该出现在产物里——那正是函数级按需的证据。
        extra = [('image', 'rotate'), ('image', 'save')]
        leaked = [entry for entry in extra if entry in linked]
        libtest.check('未用到的 image 函数没有链进来', not leaked,
                      '多出 %r' % (leaked,))

        print()
        print('── 几何自检（小图 / 大图）──')
        fixtures = os.path.join(scratch, 'fixtures')
        os.makedirs(fixtures, exist_ok=True)
        small = os.path.join(fixtures, 'small.png')
        with open(small, 'wb') as handle:
            handle.write(make_png(2, 2, lambda x, y: (x * 255, y * 255, 0, 255)))
        large = os.path.join(fixtures, 'large.png')
        with open(large, 'wb') as handle:
            handle.write(make_png(320, 240,
                                  lambda x, y: (x % 256, y % 256, 90, 255)))

        for name, path in (('小图', small), ('大图', large)):
            code, out, err = libtest.run_exe(exe, ['--selftest', path])
            ok = code == 0 and 'selftest_failed:0' in out
            libtest.check('自检：' + name, ok,
                          'rc=%d 输出=%r 错误=%r' % (code, out, err.strip()))

        print()
        print('── 窗口：关窗前不退出 ──')
        still_open, code, out, err = libtest.run_briefly(exe, 2.5)
        libtest.check('打开首页后不自己退出', still_open,
                      'rc=%r 输出=%r 错误=%r' % (code, out, err.strip()))
        # 证据必须在 show() 之前打出来（窗口开着那一刻才有意义）。
        libtest.check('首页显示空状态', 'home_visible:True' in out,
                      out)

        print()
        print('── 窗口：命令行带图打开 ──')
        still_open, code, out, err = libtest.run_briefly(exe, 2.5,
                                                        args=[large])
        libtest.check('带图启动后不自己退出', still_open,
                      'rc=%r 输出=%r 错误=%r' % (code, out, err.strip()))
        libtest.check('状态栏报出尺寸', '320×240' in out, out)
        libtest.check('有图时收起首页', 'home_visible:False' in out, out)
        # 界面结构对齐原版：侧栏与工具栏都要在
        libtest.check('有图时显示侧栏', 'panel_visible:True' in out, out)
        libtest.check('工具栏一直可见', 'tool_visible:True' in out, out)

        print()
        print('── 动画：滚轮锚点、双击、网格 ──')
        #
        # 这一段在真实窗口里跑一遍交互，断言的是「状态真的按交互变了」。
        # 自检（--selftest）验的是纯几何，这里验的是回调真的接上了：
        # 缺 `on_wheel` 的坐标时锚点缩放会退化成绕中心缩放；缺
        # `on_double_click` 时双击落在「再点一次」那条通用路径上。
        anim_probe = os.path.join(work, 'anim_probe.py')
        _copy_sources(work)
        with open(anim_probe, 'w', encoding='utf-8', newline='\n') as handle:
            handle.write(ANIM_PROBE)
        anim_exe = os.path.join(scratch, 'anim_probe.exe')
        built = libtest.build_exe(pcc, anim_probe, anim_exe, build_dir, lib_dir)
        if built.returncode != 0:
            libtest.check('交互探针打包', False,
                          built.stderr.strip() or built.stdout.strip())
        else:
            still_open, code, out, err = libtest.run_briefly(
                anim_exe, 8.0, args=[large])
            # 探针最后会自己 `close()`（它跑完就退出），所以「不自己退出」
            # 这条只证明「跑到 8 秒还没崩」，不要求它一直开着。
            libtest.check('交互探针跑完', 'exited' in out or still_open,
                          'rc=%r 输出=%r 错误=%r' % (code, out, err.strip()))
            libtest.check('滚轮带指针坐标',
                          'wheel_has_xy:True' in out, out)
            libtest.check('滚轮放大生效', 'wheel_zoomed:True' in out, out)
            libtest.check('滚轮锚点钉住像素',
                          'anchor_pinned:True' in out, out)
            libtest.check('双击切到 1:1', 'double_actual:True' in out, out)
            libtest.check('双击再回适应窗口', 'double_fit:True' in out, out)
            libtest.check('放大到网格阈值', 'grid_visible:True' in out, out)
            # 网格里那三行 RGB 数字来自控件自己解码的像素（`native::imagePixels`），
            # 不再是脚本侧 `ui.picture.pixels`。所以判据换成「网格淡入真的推进了」
            # 与状态栏坐标来自同一套反解。
            libtest.check('网格淡入推进',
                          'grid_alpha:0' not in out, out)
            libtest.check('状态栏报像素坐标',
                          'pixel_readout:True' in out, out)
            # ── 真实帧循环（不手动 tick）──
            #
            # 这几条是「动画真的会跑」的唯一证据。手动 tick 全绿而这里红，
            # 就说明帧回调本身没接上（少形参、没 schedule、异常被吞）。
            libtest.check('真实帧循环：滚轮起动画',
                          'real_anim_started:True' in out, out)
            libtest.check('真实帧循环：缩放真的推进',
                          'real_zoom_grew:True' in out, out)
            libtest.check('真实帧循环：缩放收敛',
                          'real_anim_done:True' in out, out)
            libtest.check('真实帧循环：旋转真的推进',
                          'real_rotate_worked:True' in out, out)
            libtest.check('真实帧循环：网格重绘不报错',
                          'real_grid_alpha:True' in out, out)
            libtest.check('交互探针跑完退出', 'exited' in out, out)

        print()
        print('── 翻页：同目录按名字自然排序 ──')
        #
        # 用真实的三张图跑一次打开流程：翻页靠 `siblings.siblings()` 建列表，
        # 而它排序对不对决定了「按右键跳到哪一张」。
        nav_files = write_fixtures(fixtures)
        # 探针要能 import src.*，所以复制一份工程源码到 work。
        _copy_sources(work)
        probe_in_work = os.path.join(work, 'nav_probe.py')
        with open(probe_in_work, 'w', encoding='utf-8', newline='\n') as handle:
            handle.write(
                'import os.path\n'
                'import sys\n'
                'import src.core.siblings as siblings\n'
                'paths, index = siblings.siblings(sys.argv()[1])\n'
                'names = []\n'
                'for p in paths:\n'
                '    names.append(os.path.basename(p))\n'
                'print("names:" + "/".join(names))\n'
                'print("index:" + str(index))\n')

        probe_exe = os.path.join(scratch, 'nav_probe.exe')
        built = libtest.build_exe(pcc, probe_in_work, probe_exe, build_dir,
                                  lib_dir)
        if built.returncode != 0:
            libtest.check('翻页探针打包', False,
                          built.stderr.strip() or built.stdout.strip())
        else:
            target = os.path.join(fixtures, '2.png')
            code, out, err = libtest.run_exe(probe_exe, [target])
            # 1.png / 2.png / 10.png：字典序会得到 1/10/2，自然序是 1/2/10。
            libtest.check('按数字段排序', 'names:1.png/2.png/10.png' in out,
                          'rc=%d 输出=%r 错误=%r' % (code, out, err.strip()))
            libtest.check('当前项下标正确', 'index:1' in out, out)
            # 非图片文件不进列表——列表里出现 notes.txt 的话翻页会停在一张
            # 打不开的图上。
            libtest.check('非图片不进列表', 'notes.txt' not in out, out)
    finally:
        shutil.rmtree(scratch, ignore_errors=True)

    return libtest.report('AiPic 验收全部通过。')


def _copy_sources(destination):
    """把 src/ 与 assets/ 复制进 work，让探针能 `import src.*` 并 `ui.load`。"""
    for name in ('src', 'assets'):
        source = os.path.join(PROJECT, name)
        target = os.path.join(destination, name)
        if os.path.isdir(target):
            shutil.rmtree(target)
        shutil.copytree(source, target)


if __name__ == '__main__':
    sys.exit(main(sys.argv))
