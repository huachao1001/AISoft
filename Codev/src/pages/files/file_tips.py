"""文件视图按钮提示与悬浮延迟显示。"""

import time

from src.common import _ScaledPainter, _px, _text_width
from src.file_helpers import FILE_VIEW_LABELS



class FileTips:
    """文件视图按钮提示与悬浮延迟显示。"""

    def __init__(self, app):
        self.app = app

    def paint_file_tip(self, painter):
        p = _ScaledPainter(painter)
        w = p.width()
        p.fill_round_rect(2, 5, w - 4, 29, 9, "#160C1424")
        p.fill_round_rect(3, 3, w - 6, 29, 8, "#240C1424")
        p.fill_round_rect(4, 1, w - 8, 29, 7, "#FA242934")
        p.text(self.app.tip_text, 8, 1, w - 16, 29, 12, "#F7F9FF", "center")

    def hide_file_tip(self):
        self.app.tip_text = ""
        if self.app.file_tip.visible:
            self.app.file_tip.visible = False
            self.app.win.invalidate()

    def update_file_tip(self, target, x, y, width):
        if not target or not target.startswith("file_view_"):
            self.hide_file_tip()
            return
        mode = target[10:]
        text = FILE_VIEW_LABELS[mode]
        if self.app.current_file.get("cached", False) and mode == "source":
            text = "暂存区源码"
        if "change" in self.app.current_file and mode == "head":
            text = self.app.current_file["left_label"].split(" · ")[0]
        if text != self.app.tip_text:
            self.hide_file_tip()
            self.app.tip_text = text
            self.app.tip_due = time.time() + 0.32
        w = min(240, int(_text_width(text, 12)) + 36)
        self.app.file_tip.width = _px(w)
        self.app.file_tip.x = _px(min(width - 10 - w, x - w // 2))
        self.app.file_tip.y = _px(max(74, y + 18))
        if not self.app.tip_pending and not self.app.file_tip.visible:
            self.app.tip_pending = True
            self.app.win.after(320, self.show_file_tip)

    def show_file_tip(self, ev):
        self.app.tip_pending = False
        if not self.app.tip_text or self.app.closing:
            return
        delay = int((self.app.tip_due - time.time()) * 1000)
        if delay > 8:
            self.app.tip_pending = True
            self.app.win.after(delay, self.show_file_tip)
            return
        self.app.file_tip.visible = True
        self.app.win.layout()
        self.app.win.invalidate()
