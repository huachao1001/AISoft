"""通用界面绘制与弹出层工具函数。"""

from src.common import PRIMARY, PRIMARY_HOVER


def paint_card(p, x, y, w, h, radius, fill, stroke, stroke_width=1):
    p.fill_round_rect(x, y, w, h, radius, fill)
    if stroke_width > 0 and stroke != "":
        p.stroke_round_rect(x, y, w, h, radius, stroke_width, stroke)


def paint_pill(p, x, y, w, h, text, fill, color, font_size=10):
    p.fill_round_rect(x, y, w, h, h // 2, fill)
    p.text(text, x, y, w, h, font_size, color, "center")


def paint_action_button(p, button, hovered, primary, danger):
    ink = "#3A3F49"
    fill = "#FFFFFF"
    border = "#D6DCE6"
    if primary:
        fill = PRIMARY_HOVER if hovered else PRIMARY
        ink = "#FFFFFF"
        border = ""
    elif danger:
        fill = "#F9D9D6" if hovered else "#FDECEA"
        ink = "#B42318"
        border = "#F0C7C2"
    elif hovered:
        fill = "#F0F6FF"
        border = "#B9CFF3"
    radius = 7
    p.fill_round_rect(button["x"], button["y"], button["w"],
                      button["h"], radius, fill)
    if border != "":
        p.stroke_round_rect(button["x"], button["y"], button["w"],
                            button["h"], radius, 1, border)
    font_size = 11
    if button["h"] >= 30:
        font_size = 12
    p.text(button["text"], button["x"], button["y"], button["w"],
           button["h"], font_size, ink, "center")


def paint_popup_shadow(p, g, radius):
    # 卡片阴影：宽扩散与贴合阴影分层叠加，模拟柔和模糊。
    i = 24
    while i > 0:
        p.fill_round_rect(g["x"] - i, g["y"] - i + 6,
                          g["w"] + i * 2, g["h"] + i * 2,
                          radius + i, "#01000000")
        i = i - 1
    i = 8
    while i > 0:
        p.fill_round_rect(g["x"] - i, g["y"] - i + 2,
                          g["w"] + i * 2, g["h"] + i * 2,
                          radius + i, "#01000000")
        i = i - 1


def paint_popup_surface(p, g, radius=12):
    paint_popup_shadow(p, g, radius)
    p.fill_round_rect(g["x"], g["y"], g["w"], g["h"], radius, "#FFFFFF")
    p.stroke_round_rect(g["x"], g["y"], g["w"], g["h"], radius, 1,
                        "#D8DEE8")


def paint_empty_card(p, x, y, w, h, title, hint):
    p.fill_round_rect(x, y, w, h, 12, "#FFFFFF")
    p.stroke_round_rect(x, y, w, h, 12, 1, "#E6E9EF")
    cx = x + w // 2
    p.ellipse(cx - 17, y + 12, 34, 34, "#EEF3FB")
    p.fill_round_rect(cx - 7, y + 22, 14, 14, 4, "#C3D5EE")
    p.text(title, x, y + 48, w, 20, 13, "#3A3F49", "center")
    p.text(hint, x, y + 68, w, 18, 11, "#9298A3", "center")


def paint_input_box(p, x, y, w, h):
    p.fill_round_rect(x, y, w, h, 8, "#FFFFFF")
    p.stroke_round_rect(x, y, w, h, 8, 1, "#D6DCE6")


def fit_preview_rect(width, height, image_w, image_h,
                     margin_x, margin_y, max_scale=1.0):
    avail_w = max(40, width - margin_x * 2)
    avail_h = max(40, height - margin_y * 2)
    scale = min(avail_w / image_w, avail_h / image_h, max_scale)
    dw = max(1, int(image_w * scale + 0.5))
    dh = max(1, int(image_h * scale + 0.5))
    return [(width - dw) // 2, (height - dh) // 2, dw, dh]


def scrolled_row_index(offset_y, scroll, row_h, count):
    index = int((offset_y + scroll) // row_h)
    if index < 0 or index >= count:
        return -1
    return index


def paint_nav_glow(p, icon, cx, cy, size=96):
    """绘制预合成的径向柔光 PNG，覆盖在图标底部形成连续发光。"""
    if icon is None:
        return
    half = size // 2
    p.draw_image(icon, cx - half, cy - half, size, size, 0)


def clamp_popup_origin(x, y, width, height, popup_w, popup_h):
    px = max(4, min(x, width - 4 - popup_w))
    py = max(36, min(y, height - 4 - popup_h))
    return [px, py]
