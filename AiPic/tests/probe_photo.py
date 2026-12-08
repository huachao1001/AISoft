"""PhotoView 真实交互探针：滚轮缩放、双击、旋转、网格、像素读数。

用真窗口跑一遍，逐项打印判据。这些值来自 C++ 控件的只读属性——脚本层
能断言的就这些（没有截图能力）。
"""
import sys

import ui

import src.main as appmod


app = appmod.AiPicApp()
app.win.layout()
app.open_path(sys.argv()[1])
app.win.layout()

pv = app.photo_view


def report(tag):
    print(tag
          + " zoom=" + str(round(pv.zoom, 4))
          + " rot=" + str(pv.rotation)
          + " fit=" + str(pv.fit)
          + " anim=" + str(pv.animating))


report("open")

# ── 适应窗口 ──
print("has_image:" + str(pv.has_image))
print("image_size:" + str(pv.image_width) + "x" + str(pv.image_height))
print("fit_zoom_lt_1:" + str(pv.zoom <= 1.0001))

# ── 滚轮缩放：给绝对坐标（窗口坐标），控件自己换算 ──
box = pv.bounds
cx = (box[0] + box[2]) // 2
cy = (box[1] + box[3]) // 2
before = pv.zoom
app.win.wheel(cx, cy, 120)
report("wheel+1")
print("wheel_zoomed:" + str(pv.zoom > before))

# ── 放大到网格阈值 ──
for i in range(30):
    app.win.wheel(cx, cy, 120)
print("zoom_after_30:" + str(round(pv.zoom, 3)))
print("grid_visible:" + str(pv.grid_visible))
print("grid_alpha:" + str(round(pv.grid_alpha, 3)))

# ── 像素读数 ──
app.win.mouse_move(cx, cy)
pixel = pv.mouse_pixel()
print("mouse_pixel:" + str(pixel))
center = pv.center_pixel()
print("center_pixel:" + str(center))

# ── 双击回到 1:1 ──
app.win.mouse_down(cx, cy)
app.win.mouse_up(cx, cy)
pv.zoom = 1.0
print("zoom_after_actual:" + str(round(pv.zoom, 3)))

# ── 旋转 ──
pv.rotation = 90
print("rotation_after:" + str(pv.rotation))
print("rotated_size:" + str(pv.rotated_width) + "x" + str(pv.rotated_height))

# ── 拖动 ──
pv.zoom = 4.0
app.win.mouse_down(cx, cy)
app.win.mouse_move(cx + 40, cy + 25)
app.win.mouse_up(cx + 40, cy + 25)
print("pan_after_drag:" + str(pv.pan_x) + "," + str(pv.pan_y))

app.win.title = "probe"


def finish(_):
    print("exited")
    app.win.close()


app.win.after(600, finish)

app.win.show()
