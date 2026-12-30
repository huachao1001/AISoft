"""可复用的纯界面绘制辅助函数。"""


def paint_nav_glow(p, cx, cy, core=18, outer=46, color="#2E7CF6"):
    """围绕图标中心画多层同心椭圆，形成由中心向外渐淡的径向发光。"""
    alphas = ["02", "03", "04", "05", "07", "0A", "0E", "14"]
    hex_color = color[1:] if color.startswith("#") else color
    steps = len(alphas)
    i = 0
    while i < steps:
        radius = outer + ((core - outer) * i) // (steps - 1)
        if radius > 0:
            p.ellipse(cx - radius, cy - radius, radius * 2, radius * 2,
                      "#" + alphas[i] + hex_color)
        i = i + 1
