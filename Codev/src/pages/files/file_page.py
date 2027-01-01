"""文件页功能组合、视图按钮与页面级命中/点击分发。"""

import src.file_helpers as file_helpers
from src.common import PRIMARY, _in_rect
from src.theme import _save_view_modes



class FilePage:
    """文件页功能组合、视图按钮与页面级命中/点击分发。"""

    def __init__(self, app):
        self.app = app

    def _paint_file_views(self, p, width):
        node = self.app.current_file
        buttons = file_helpers._file_view_buttons(node, width)
        if not buttons:
            return width - 20
        selected = file_helpers._file_display(node)
        for mode, x in buttons:
            hovered = self.app.hover == "file_view_" + mode
            if mode == selected:
                p.fill_round_rect(x, 41, 30, 30, 6, "#DCEBFF")
                p.fill_round_rect(x + 7, 68, 16, 2, 1, PRIMARY)
            elif hovered:
                p.fill_round_rect(x, 41, 30, 30, 6, "#EDF0F5")
            icon_key = "view_" + mode + ".svg"
            if icon_key not in self.app.icons:
                icon_key = "view_photo.svg"
            p.draw_image(self.app.icons[icon_key], x + 5, 46, 20, 20, 0)
            if mode == "diff":
                p.fill_rect(x + 11, 52, 8, 2, "#F28B82")
                p.fill_rect(x + 11, 59, 8, 2, "#81C995")
        return buttons[0][1] - 10

    def file_page_hover_target(self, x, y, width, height):
        node = self.app.current_file
        mode = file_helpers._file_view_at(node, x, y, width)
        if mode:
            return "file_view_" + mode
        if (node is not None and not node["dir"]
                and not node["supported"]):
            geo = file_helpers._file_preview_geometry(width, height, self.app._sidebar_value())
            content_y = geo["body_y"]
            for b in file_helpers._file_notice_buttons(geo, content_y):
                if _in_rect(x, y, b["x"], b["y"], b["w"], b["h"]):
                    return "file_btn_" + b["key"]
        return ""

    def handle_file_surface_click(self, x, y, width, height):
        node = self.app.current_file
        mode = file_helpers._file_view_at(node, x, y, width)
        if mode:
            self.app.file_editor._select_file_view(mode, width, height)
            return
        if (node is not None and not node["dir"]
                and not node["supported"]):
            geo = file_helpers._file_preview_geometry(width, height, self.app._sidebar_value())
            content_y = geo["body_y"]
            btns = file_helpers._file_notice_buttons(geo, content_y)
            for b in btns:
                if _in_rect(x, y, b["x"], b["y"], b["w"], b["h"]):
                    if self.app.file_mode != b["key"]:
                        key = file_helpers._file_view_key(node.get("name", ""))
                        if key != "":
                            self.app.file_view_modes[key] = b["key"]
                            _save_view_modes(self.app.file_view_modes)
                        self.app.file_mode = b["key"]
                        self.app.file_io._start_async_file_read(node)
                        self.app.file_scroll = 0
                        self.app.file_editor._sync_code_editor(width, height)
                        self.app.win.layout()
                        self.app.win.invalidate()
                    return
