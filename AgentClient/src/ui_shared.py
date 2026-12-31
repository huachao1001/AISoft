"""可复用的纯界面绘制辅助函数。"""


def paint_nav_glow(p, icon, cx, cy, size=96):
    """绘制预合成的径向柔光 PNG，覆盖在图标底部形成连续发光。"""
    if icon is None:
        return
    half = size // 2
    p.draw_image(icon, cx - half, cy - half, size, size, 0)
