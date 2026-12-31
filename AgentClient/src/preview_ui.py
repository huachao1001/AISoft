"""图片与 SVG 预览的轻量混入类。"""

import agentui

from src.common import _px, _ScaledPainter


class _PreviewExtras:
    def _show_svg_preview(self, path, geo, state):
        if self.svg_preview_path != path or self.svg_preview_icon is None:
            icon = None
            try:
                icon = agentui.load_svg(path)
            except Exception:
                icon = None
            if icon is None:
                self.svg_preview_view.visible = False
                self.show_toast("SVG 无法预览（可能包含不支持的样式或元素）")
                return
            self.svg_preview_icon = icon
            self.svg_preview_path = path
        self.svg_preview_view.x = _px(geo["x"])
        self.svg_preview_view.y = _px(state["view_top"])
        self.svg_preview_view.width = _px(geo["w"])
        self.svg_preview_view.height = _px(state["view_h"])
        self.svg_preview_view.visible = True

    def _hide_svg_preview(self):
        try:
            if self.svg_preview_view.visible:
                self.svg_preview_view.visible = False
        except Exception:
            pass

    def paint_svg_preview(self, painter):
        if self.svg_preview_icon is None:
            return
        p = _ScaledPainter(painter)
        width = p.width()
        height = p.height()
        p.fill_rect(0, 0, width, height, "#FFFFFF")
        side = min(width - 160, height - 160, 360)
        if side < 80:
            side = 80
        left = (width - side) // 2
        top = (height - side) // 2
        p.draw_image(self.svg_preview_icon, left, top, side, side, 0)
