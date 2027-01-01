"""设置页分类导航绘制与模型服务嵌入。"""

from src.common import PRIMARY, TEXT_DARK
from src.ui_utils import paint_card



class SettingsPage:
    """设置页分类导航绘制与模型服务嵌入。"""

    def __init__(self, app):
        self.app = app

    def _paint_settings_icon(self, p, name, cx, cy, color):
        if name == "model":
            p.stroke_round_rect(cx - 8, cy - 8, 16, 16, 4, 1.5, color)
            p.fill_round_rect(cx - 3, cy - 3, 6, 6, 1.5, color)
            for offset in (-3, 3):
                p.fill_round_rect(cx + offset - 1, cy - 12, 2, 4, 1, color)
                p.fill_round_rect(cx + offset - 1, cy + 8, 2, 4, 1, color)
                p.fill_round_rect(cx - 12, cy + offset - 1, 4, 2, 1, color)
                p.fill_round_rect(cx + 8, cy + offset - 1, 4, 2, 1, color)
        elif name == "general":
            for dx, dy in ((-7.5, -7.5), (0.5, -7.5), (-7.5, 0.5), (0.5, 0.5)):
                p.fill_round_rect(cx + dx, cy + dy, 7, 7, 2.2, color)
        else:
            p.ellipse(cx - 9, cy - 9, 18, 18, color)
            p.fill_round_rect(cx - 1.2, cy - 5, 2.4, 2.4, 1.2, "#FFFFFF")
            p.fill_round_rect(cx - 1.2, cy - 1.2, 2.4, 6.4, 1.2, "#FFFFFF")

    def _paint_settings_category(self, p, x, y, w, h, item):
        title = item[0]
        desc = item[1]
        icon = item[2]
        active = item[3]
        if active:
            p.fill_round_rect(x, y + 2, w, h, 14, "#0D000000")
            paint_card(p, x, y, w, h, 13, "#FFFFFF", "#DEE7F4")
            tile_fill = "#E8F1FF"
            icon_color = PRIMARY
            title_color = "#173B66"
            desc_color = "#70829B"
        else:
            paint_card(p, x, y, w, h, 13, "#F2F2F4", "#DDDEE2")
            tile_fill = "#E5E6EA"
            icon_color = "#69707C"
            title_color = "#3E434C"
            desc_color = "#8C9099"
        p.fill_round_rect(x + 24, y + 11, 32, 32, 9, tile_fill)
        self._paint_settings_icon(p, icon, x + 40, y + 27, icon_color)
        p.text(title, x + 68, y + 8, w - 80, 20, 13,
               title_color, "left")
        p.text(desc, x + 68, y + 28, w - 80, 16, 10,
               desc_color, "left")

    def paint_settings_page(self, p, width, height):
        p.text("设置", 76, 46, 190, 24, 15, TEXT_DARK, "left")
        p.fill_rect(76, 84, 204, 1, "#D8D9DD")
        items = [
            ("模型服务", "配置供应商与模型", "model", True),
            ("通用", "外观与使用偏好", "general", False),
            ("关于", "版本与应用信息", "about", False),
        ]
        y = 100
        for item in items:
            self._paint_settings_category(p, 72, y, 228, 56, item)
            y = y + 66
        self.app.model_paint.paint_model_page(p, width, height)
