"""图片、视频与 SVG 的内嵌预览混入类。"""

import os

import agentui
import fs
import ui

from src.common import _px, _ScaledPainter, _truncate_text


class _PreviewExtras:
    def _show_image_preview(self, path, geo, state, is_video):
        if (self.image_preview_path != path or
                self.image_preview_is_video != is_video):
            icon = None
            try:
                if is_video:
                    frame = agentui.video_frame(path)
                    if frame is not None:
                        icon = ui.picture(frame, 4096)
                else:
                    size = os.path.getsize(path)
                    if 0 < size <= 64 * 1024 * 1024:
                        raw = fs.read_range(path, 0, size)
                        if raw is not None:
                            icon = ui.picture(raw, 4096)
            except Exception:
                icon = None
            self.image_preview_icon = icon
            self.image_preview_path = path
            self.image_preview_is_video = is_video
        self.image_preview_view.x = _px(geo["x"])
        self.image_preview_view.y = _px(state["view_top"])
        self.image_preview_view.width = _px(geo["w"])
        self.image_preview_view.height = _px(state["view_h"])
        self.image_preview_view.visible = True

    def _hide_image_preview(self):
        try:
            if self.image_preview_view.visible:
                self.image_preview_view.visible = False
        except Exception:
            pass

    def paint_image_preview(self, painter):
        p = _ScaledPainter(painter)
        width = p.width()
        height = p.height()
        p.fill_rect(0, 0, width, height, "#FFFFFF")
        icon = self.image_preview_icon
        if icon is not None:
            iw = max(1, int(icon.width))
            ih = max(1, int(icon.height))
            avail_w = max(40, width - 96)
            avail_h = max(40, height - 96)
            scale = min(avail_w / iw, avail_h / ih, 1.0)
            dw = max(1, int(iw * scale + 0.5))
            dh = max(1, int(ih * scale + 0.5))
            left = (width - dw) // 2
            top = (height - dh) // 2
            p.draw_image(icon, left, top, dw, dh, 0)
            if self.image_preview_is_video:
                cx = width // 2
                cy = height // 2
                p.fill_round_rect(cx - 28, cy - 28, 56, 56, 28, "#CC202124")
                p.text("▶", cx - 28, cy - 28, 56, 56, 20, "#FFFFFF", "center")
        else:
            name = os.path.basename(self.image_preview_path)
            label = "视频预览" if self.image_preview_is_video else "图片预览"
            p.text(label, 24, height // 2 - 44, width - 48, 28, 16,
                   "#202124", "center")
            p.text(_truncate_text(name, 80), 24, height // 2 - 8,
                   width - 48, 24, 13, "#666B73", "center")
            p.text("无法读取该文件的预览内容", 24, height // 2 + 24,
                   width - 48, 22, 12, "#8A8F98", "center")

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
        iw = max(1, int(self.svg_preview_icon.width))
        ih = max(1, int(self.svg_preview_icon.height))
        avail_w = max(40, width - 160)
        avail_h = max(40, height - 160)
        scale = min(avail_w / iw, avail_h / ih, 360.0 / max(iw, ih))
        dw = max(1, int(iw * scale + 0.5))
        dh = max(1, int(ih * scale + 0.5))
        left = (width - dw) // 2
        top = (height - dh) // 2
        p.draw_image(self.svg_preview_icon, left, top, dw, dh, 0)
