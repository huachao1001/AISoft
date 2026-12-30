"""图片与 SVG 预览的轻量混入类。"""

import os

import agentui
import ui

from src.common import _px, _ScaledPainter, _truncate_text


class _PreviewExtras:
    def _open_svg_preview(self, path):
        icon = None
        try:
            icon = agentui.load_svg(path)
        except Exception:
            icon = None
        if icon is None:
            self.show_toast("SVG 无法预览（可能包含不支持的样式或元素）")
            return
        self.svg_preview_icon = icon
        self.svg_preview_path = path
        self.svg_preview_view.visible = True
        size = self.design_client_size()
        self.svg_preview_view.x = 0
        self.svg_preview_view.y = 0
        self.svg_preview_view.width = _px(size[0])
        self.svg_preview_view.height = _px(size[1])
        self.win.layout()
        self.win.invalidate()

    def _close_svg_preview(self, ev):
        if not self.svg_preview_view.visible:
            return
        self.svg_preview_view.visible = False
        self.svg_preview_icon = None
        self.win.invalidate()

    def paint_svg_preview(self, painter):
        if self.svg_preview_icon is None:
            return
        p = _ScaledPainter(painter)
        width = p.width()
        height = p.height()
        p.fill_rect(0, 0, width, height, "#FFFFFF")
        name = os.path.basename(self.svg_preview_path)
        p.text(_truncate_text(name, 60), 24, 14, width - 48, 28, 14,
               "#202124", "left")
        p.fill_rect(24, 48, width - 48, 1, "#ECEFF3")
        side = min(width - 160, height - 180)
        if side < 120:
            side = 120
        card = side + 48
        left = (width - card) // 2
        top = 76 + (height - 132 - card) // 2
        if top < 64:
            top = 64
        p.fill_round_rect(left, top, card, card, 14, "#F7F8FA")
        p.stroke_round_rect(left, top, card, card, 14, 1, "#E4E7ED")
        p.draw_image(self.svg_preview_icon, left + 24, top + 24, side, side, 0)
        p.text("点击任意位置或按 Esc 关闭", 24, height - 36, width - 48, 24,
               12, "#8A8F98", "center")
