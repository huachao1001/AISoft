"""图片、视频与 SVG 内嵌预览视图。"""

import os

import agentui
import fs
import ui

from src.common import _ScaledPainter, _px, _truncate_text
from src.ui_utils import fit_preview_rect



class FileMediaPreview:
    """图片、视频与 SVG 内嵌预览视图。"""

    def __init__(self, app):
        self.app = app

    def _place_media_preview(self, view, geo, state):
        view.x = _px(geo["x"])
        view.y = _px(state["view_top"])
        view.width = _px(geo["w"])
        view.height = _px(state["view_h"])
        view.visible = True

    def _hide_media_preview(self, view):
        try:
            if view.visible:
                view.visible = False
        except Exception:
            pass

    def _show_image_preview(self, path, geo, state, is_video):
        if (self.app.image_preview_path != path or
                self.app.image_preview_is_video != is_video):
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
            self.app.image_preview_icon = icon
            self.app.image_preview_path = path
            self.app.image_preview_is_video = is_video
        self._place_media_preview(self.app.image_preview_view, geo, state)

    def _hide_image_preview(self):
        try:
            self._hide_media_preview(self.app.image_preview_view)
        except Exception:
            pass

    def paint_image_preview(self, painter):
        p = _ScaledPainter(painter)
        width = p.width()
        height = p.height()
        p.fill_rect(0, 0, width, height, "#FFFFFF")
        icon = self.app.image_preview_icon
        if icon is not None:
            iw = max(1, int(icon.width))
            ih = max(1, int(icon.height))
            rect = fit_preview_rect(width, height, iw, ih, 48, 48, 1.0)
            left = rect[0]
            top = rect[1]
            dw = rect[2]
            dh = rect[3]
            p.draw_image(icon, left, top, dw, dh, 0)
            if self.app.image_preview_is_video:
                cx = width // 2
                cy = height // 2
                p.fill_round_rect(cx - 28, cy - 28, 56, 56, 28, "#CC202124")
                p.text("▶", cx - 28, cy - 28, 56, 56, 20, "#FFFFFF", "center")
        else:
            name = os.path.basename(self.app.image_preview_path)
            label = "视频预览" if self.app.image_preview_is_video else "图片预览"
            p.text(label, 24, height // 2 - 44, width - 48, 28, 16,
                   "#202124", "center")
            p.text(_truncate_text(name, 80), 24, height // 2 - 8,
                   width - 48, 24, 13, "#666B73", "center")
            p.text("无法读取该文件的预览内容", 24, height // 2 + 24,
                   width - 48, 22, 12, "#8A8F98", "center")

    def _show_svg_preview(self, path, geo, state):
        if self.app.svg_preview_path != path or self.app.svg_preview_icon is None:
            icon = None
            try:
                icon = agentui.load_svg(path)
            except Exception:
                icon = None
            if icon is None:
                self.app.svg_preview_view.visible = False
                self.app.show_toast("SVG 无法预览（可能包含不支持的样式或元素）")
                return
            self.app.svg_preview_icon = icon
            self.app.svg_preview_path = path
        self._place_media_preview(self.app.svg_preview_view, geo, state)

    def _hide_svg_preview(self):
        try:
            self._hide_media_preview(self.app.svg_preview_view)
        except Exception:
            pass

    def paint_svg_preview(self, painter):
        if self.app.svg_preview_icon is None:
            return
        p = _ScaledPainter(painter)
        width = p.width()
        height = p.height()
        p.fill_rect(0, 0, width, height, "#FFFFFF")
        iw = max(1, int(self.app.svg_preview_icon.width))
        ih = max(1, int(self.app.svg_preview_icon.height))
        rect = fit_preview_rect(width, height, iw, ih, 80, 80,
                                360.0 / max(iw, ih))
        left = rect[0]
        top = rect[1]
        dw = rect[2]
        dh = rect[3]
        p.draw_image(self.app.svg_preview_icon, left, top, dw, dh, 0)
