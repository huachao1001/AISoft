"""聊天页访问权限选择弹层。"""

import src.common as common
from src.ui_utils import paint_popup_surface



class ChatAccessPopup:
    """聊天页访问权限选择弹层。"""

    def __init__(self, app):
        self.app = app

    def _access_popup_geometry(self, width, height):
        anchor = self.app.chat_model_picker._selector_rects(height)[1]
        pw = 340
        if pw > width - 20:
            pw = width - 20
        row_h = 48
        ph = 40 + row_h * len(self.app.access_labels)
        px = min(max(10, anchor[0]), width - pw - 10)
        py = anchor[1] - ph - 8
        if py < 86:
            py = 86
        return {
            "x": px, "y": py, "w": pw, "h": ph,
            "rows_y": py + 34, "row_h": row_h,
        }

    def _access_popup_row(self, x, y, width, height):
        g = self._access_popup_geometry(width, height)
        if not common._in_rect(x, y, g["x"], g["y"], g["w"], g["h"]):
            return -1
        row = int((y - g["rows_y"]) // g["row_h"])
        if row < 0 or row >= len(self.app.access_labels):
            return -1
        return row

    def _close_access_popup(self):
        if not self.app.access_open:
            return
        self.app.access_open = False
        self.app.access_hover = -1
        self.app.access_popup_view.visible = False
        self.app.win.invalidate()

    def _open_access_popup(self):
        self.app.chat_model_picker._close_model_selector()
        self.app.access_open = True
        self.app.access_hover = -1
        self.app.hover = ""
        self.app.file_tips.hide_file_tip()
        size = self.app.design_client_size()
        self.app.access_popup_view.visible = True
        self.app.access_popup_view.x = 0
        self.app.access_popup_view.y = 0
        self.app.access_popup_view.width = common._px(size[0])
        self.app.access_popup_view.height = common._px(size[1])
        self.app.win.layout()
        self.app.win.invalidate()

    def paint_access_popup(self, painter):
        if not self.app.access_open:
            return
        p = common._ScaledPainter(painter)
        width = p.width()
        height = p.height()
        g = self._access_popup_geometry(width, height)
        paint_popup_surface(p, g)
        p.text("访问权限", g["x"] + 14, g["y"] + 8, g["w"] - 28, 20, 11,
               common.TEXT_MUTED, "left")
        i = 0
        count = len(self.app.access_labels)
        while i < count:
            row_y = g["rows_y"] + i * g["row_h"]
            selected = i == self.app.access_index
            hovered = i == self.app.access_hover
            fill = ""
            if selected:
                fill = "#EDF3FF"
            elif hovered:
                fill = "#F3F6FA"
            if fill != "":
                p.fill_round_rect(g["x"] + 6, row_y + 2, g["w"] - 12,
                                  g["row_h"] - 4, 8, fill)
            label_color = common.TEXT_DARK
            desc_color = common.TEXT_MUTED
            check_color = common.PRIMARY
            if i == count - 1:
                label_color = "#B5472D"
                desc_color = "#B5472D"
                check_color = "#C4622D"
            p.text(self.app.access_labels[i], g["x"] + 18, row_y + 4,
                   96, 20, 12, label_color, "left")
            if i < len(self.app.access_descriptions):
                desc = common._fit_text_px(
                    self.app.access_descriptions[i], 11, g["w"] - 58)
                p.text(desc, g["x"] + 18, row_y + 23, g["w"] - 58, 18, 11,
                       desc_color, "left")
            if selected:
                p.text("✓", g["x"] + g["w"] - 38, row_y + 11, 20, 24, 13,
                       check_color, "center")
            i = i + 1

    def on_access_popup_move(self, ev):
        if not self.app.access_open:
            return
        pos = self.app.design_pos(ev)
        size = self.app.design_client_size()
        row = self._access_popup_row(pos[0], pos[1], size[0], size[1])
        if row != self.app.access_hover:
            self.app.access_hover = row
            self.app.win.invalidate()

    def on_access_popup_leave(self, ev):
        if self.app.access_open and self.app.access_hover != -1:
            self.app.access_hover = -1
            self.app.win.invalidate()

    def on_access_popup_click(self, ev):
        if not self.app.access_open:
            return
        pos = self.app.design_pos(ev)
        x = pos[0]
        y = pos[1]
        size = self.app.design_client_size()
        g = self._access_popup_geometry(size[0], size[1])
        if not common._in_rect(x, y, g["x"], g["y"], g["w"], g["h"]):
            self._close_access_popup()
            return
        row = self._access_popup_row(x, y, size[0], size[1])
        if row < 0 or row >= len(self.app.access_labels):
            return
        self.app.access_index = row
        self._sync_access_permissions()
        self._close_access_popup()
        self.app.show_toast("访问权限：" + self.app.access_labels[self.app.access_index])
        self.app.win.invalidate()

    def _current_thread_id(self):
        if not self.app.new_session and self.app.current_session is not None:
            return str(self.app.current_session.get("id", ""))
        return ""

    def _sync_access_permissions(self):
        """切换权限后通过 thread/settings/update 同步到 Codex 当前线程。"""
        thread_id = self._current_thread_id()
        if thread_id == "" or self.app.codex is None:
            return
        active = self.app.active_run
        if active is not None and not active.get("finished", False):
            return
        options = {
            "approval": self.app.access_policies[self.app.access_index],
            "reviewer": self.app.access_reviewers[self.app.access_index],
            "permissions": self.app.access_permissions[self.app.access_index],
        }
        self.app.codex.update_thread_permissions(thread_id, options)
