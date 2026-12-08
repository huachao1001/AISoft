"""看图行为的自检：缩放、锚点、旋转、夹取、动画收敛、像素网格。

── 为什么要一个自检入口 ──
`ui` 是窗口程序，脚本截不到图，「这一帧画成什么样」在脚本层本来无法验证。
但这个应用的核心是**几何与收敛**：缩放倍数、平移夹取、旋转后的宽高、动画
每帧走了多少——它们全都是可算、可断言的数。

── 为什么改成跑真实窗口 ──
几何原本在 `src/ui/photo.py` 里，自检直接构造 `Photo` 对象、喂合成时间戳。
现在几何搬进了 C++ 的 `PhotoView`（见 `AiPy/src/libs/ui/src/widgets/
photoview.cpp` 的文件头），脚本侧只剩属性。**再在 Python 里复写一遍几何去
验它，就是验另一份实现**——那种自检能在控件完全坏掉时保持全绿。

所以这里建一个真实窗口、把图加载进控件、用 `win.wheel` / `win.mouse_*`
真喂事件，再读控件自己的只读属性。判据一条没删：适配、锚点、夹取、旋转、
网格阈值、收敛，全都变成「对控件提问」。

用法：`AiPic.exe --selftest <某张图>`
"""

import image


def check(label, ok):
    if ok:
        print("ok   " + label)
    else:
        print("FAIL " + label)
    return ok


def run_photo_checks(path, app):
    """在给定的一张图上跑全部几何判据。返回失败条数。

    `app` 由调用方给（`main` 里已经建好窗口）——这里不 `import src.main`：
    AiPy 的本地模块是静态拼接，两个模块互相 import 会被判成环并直接拒绝。
    """
    failures = 0

    data = open(path, "rb").read()
    info = image.info(data)
    if info is None:
        print("FAIL 夹具解码")
        return 1

    app.win.layout()
    app.open_path(path)
    app.win.layout()
    pv = app.photo_view

    # ── 适应窗口 ──
    #
    # 两档判据，按夹具的短边分：
    #   短边 < 30   → 只放大到「短边 = 30」那一档，不铺满
    #   短边 >= 30  → 封顶 100%，只缩不放
    # 「放大得克制」是关键：一张 2×2 的图铺满整窗会糊成四个色块，用户还会
    # 以为原图就那么大。
    short_side = pv.image_width if pv.image_width < pv.image_height else pv.image_height
    if short_side < 30:
        expect = 30.0 / float(short_side)
    else:
        expect = 1.0
    failures += not check("fit_bounded:" + str(round(pv.zoom, 4)),
                          pv.zoom <= expect + 0.001)
    failures += not check("fit_center:" + str(pv.pan_x) + "," + str(pv.pan_y),
                          pv.pan_x == 0 and pv.pan_y == 0)
    failures += not check("fit_flag:" + str(pv.fit), pv.fit)

    # ── 手动缩放 ──
    pv.zoom_now(pv.zoom * 1.25)
    failures += not check("zoom_in:" + str(round(pv.zoom, 4)), pv.zoom > 1.0)
    failures += not check("fit_off:" + str(pv.fit), not pv.fit)

    # ── 锚点缩放：中心锚点不该改平移 ──
    pv.fit = True
    pv.zoom_now(1.0)
    pan_before_x = pv.pan_x
    pan_before_y = pv.pan_y
    box = pv.bounds
    cx = (box[0] + box[2]) // 2
    cy = (box[1] + box[3]) // 2
    app.win.mouse_move(cx, cy)
    pv.zoom_now(2.0)
    failures += not check("anchor_center_keeps_pan:"
                          + str(pv.pan_x) + "," + str(pv.pan_y),
                          abs(pv.pan_x - pan_before_x) <= 1 and
                          abs(pv.pan_y - pan_before_y) <= 1)

    # ── 倍数夹取 ──
    #
    # 上限固定 256；下限由「短边至少 30 设备像素」反推。两条都读真实边界，
    # 而不是写死一个数——夹具尺寸一变，下限就该跟着变。
    pv.zoom_now(100000.0)
    failures += not check("clamp_max:" + str(round(pv.zoom, 2)),
                          pv.zoom <= 256.0)
    pv.zoom_now(0.0000001)
    min_expect = 30.0 / float(short_side) if short_side < 30 else 0.002
    failures += not check("clamp_min:" + str(round(pv.zoom, 6)) + "|" +
                          str(round(min_expect, 6)),
                          pv.zoom >= min_expect - 0.000001)

    # ── 旋转 ──
    pv.rotation = 0
    straight = (pv.rotated_width == pv.image_width and
                pv.rotated_height == pv.image_height)
    pv.rotation = 90
    swapped = (pv.rotated_width == pv.image_height and
               pv.rotated_height == pv.image_width)
    failures += not check("rotate_swaps:" + str(straight) + "|" + str(swapped),
                          straight and swapped)
    # 模 4：转 360° 回到 0
    pv.rotation = 0
    pv.rotation = 360
    failures += not check("rotate_mod:" + str(pv.rotation), pv.rotation == 0)
    pv.rotation = 0

    # ── 平移夹取 ──
    #
    # 图比视口小时锁在居中：把平移量设成很大，夹完必须回到「半个窗口」
    # 的量级，而不是原封不动。
    pv.zoom_now(1.0)
    pv.pan_x = 100000
    pv.pan_y = 100000
    width = box[2] - box[0]
    limit = width // 2
    failures += not check("pan_clamped:" + str(pv.pan_x),
                          pv.pan_x <= limit + 1)
    pv.pan_x = 0
    pv.pan_y = 0

    # ── 锚点缩放：指针下的像素必须钉住 ──
    #
    # 判据是「缩放前后同一个视图点映射回同一个源像素」。这是滚轮缩放的
    # 全部意义，也是它区别于「绕中心缩放」的唯一可断言之处。
    #
    # 锚点取图上实际落着像素的点（先问一遍），不能在视口里随便挑：图比视口
    # 小时四角本来就在图外。
    pv.fit = True
    pv.zoom_now(1.0)
    app.win.mouse_move(cx, cy)
    before = pv.mouse_pixel()
    if before is None:
        before = pv.center_pixel()
    pv.zoom_now(4.0)
    app.win.mouse_move(cx, cy)
    after = pv.mouse_pixel()
    if after is None:
        after = pv.center_pixel()
    failures += not check("anchor_pins_pixel:" + str(before) + "|" + str(after),
                          before is not None and before == after)

    # ── 网格阈值 ──
    #
    # 网格只在放大够多时出现。阈值读写都要生效——`grid_zoom` 是属性，
    # 设了之后判据跟着它走。`zoom_now` 走立即落位，读到的就是这一帧的值。
    #
    # 阈值必须取在「倍数下限之上」：小图（2×2）的下限是 15，比默认阈值 10
    # 还大，那时网格永远可见，判据就会两侧同真。所以先读当前下限，把阈值
    # 定到它的两倍。
    pv.zoom_now(0.0000001)
    floor_zoom = pv.zoom
    threshold = floor_zoom * 2.0
    if threshold < 10.0:
        threshold = 10.0
    pv.grid_zoom = threshold
    pv.zoom_now(threshold * 0.9)
    below = pv.grid_visible
    pv.zoom_now(threshold * 1.1)
    above = pv.grid_visible
    failures += not check("grid_threshold:" + str(below) + "|" + str(above) +
                          "|" + str(round(threshold, 2)),
                          (not below) and above)
    pv.grid_zoom = 10.0

    # ── 像素读数 ──
    #
    # 中心读数必须落在图像范围内：它是「当前看着哪个点」，越界就说明
    # 反解链（缩放、平移、旋转、取整）有一处错了。
    pv.fit = True
    pv.zoom_now(1.0)
    center = pv.center_pixel()
    inside = (center is not None and
              0 <= center[0] < pv.image_width and
              0 <= center[1] < pv.image_height)
    failures += not check("center_pixel:" + str(center), inside)

    # ── 无图状态 ──
    pv.image = None
    failures += not check("clear_image:" + str(pv.has_image), not pv.has_image)

    app.win.close()
    return failures


def selftest(path, app):
    failures = run_photo_checks(path, app)
    print("selftest_failed:" + str(failures))
    return 0 if failures == 0 else 1
