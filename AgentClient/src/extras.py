"""AgentClient 的新增混入能力：模型选择条/弹层、设置页与运行状态动画。

单独的轻量类，避免单个脚本类的方法数超过 AiPy 编译器 64 个成员的上限。
"""

from src.common import *
from src.common import _px, _ScaledPainter, _truncate_text, _text_width, _in_rect, _input_top
import src.model_store as model_store


class _AgentClientExtras:
    def _model_selector_rect(self, height):
        label = self._model_label()
        w = int(_text_width(label, 12)) + 56
        if w < 160:
            w = 160
        if w > 440:
            w = 440
        return [self.composer_box_x, _input_top(height) + 156, w, 22]

    def _model_popup_geometry(self, width, height):
        sel = self._model_selector_rect(height)
        pw = 460
        if pw > width - 20:
            pw = width - 20
        px = min(max(10, sel[0]), width - pw - 10)
        ph = 300
        py = sel[1] - ph - 8
        if py < 86:
            py = 86
        ph = sel[1] - py - 8
        if ph < 120:
            ph = 120
        left_w = 160
        list_y = py + 34
        row_h = 32
        return {
            "x": px, "y": py, "w": pw, "h": ph,
            "left_w": left_w, "list_y": list_y, "row_h": row_h,
            "mx": px + left_w + 8,
            "mw": pw - left_w - 16,
        }

    def _start_status_timer(self):
        try:
            if self.status_timer_on:
                return
        except Exception:
            pass
        self.status_timer_on = True
        try:
            self.win.after(120, self._status_tick)
        except Exception:
            pass

    def _status_tick(self, ev):
        run = self.active_run
        if run is None or run.get("finished", False):
            self.status_timer_on = False
            return
        self.status_frame = self.status_frame + 1
        if self.status_frame > 3:
            self.status_frame = 0
        self.running_session_id = str(run.get("thread_id", "")) or str(
            run.get("session_id", ""))
        self.chat_list.notify()
        size = self.design_client_size()
        self._sync_chat_preview(size[0], size[1], False)
        self.win.invalidate()
        self.status_timer_on = True
        self.win.after(120, self._status_tick)

    def _close_model_selector(self):
        if not self.model_selector_open:
            return
        self.model_selector_open = False
        self.model_popup_view.visible = False
        self.win.invalidate()

    def paint_model_selector_popup(self, painter):
        if not self.model_selector_open:
            return
        p = _ScaledPainter(painter)
        width = p.width()
        height = p.height()
        g = self._model_popup_geometry(width, height)
        p.fill_round_rect(g["x"] - 1, g["y"] + 4, g["w"] + 2, g["h"], 12,
                          "#18000000")
        p.fill_round_rect(g["x"], g["y"], g["w"], g["h"], 12, "#FFFFFF")
        p.stroke_round_rect(g["x"], g["y"], g["w"], g["h"], 12, 1, "#D8DEE8")
        p.text("供应商", g["x"] + 14, g["y"] + 8, g["left_w"] - 20, 20, 11,
               TEXT_MUTED, "left")
        p.text("模型", g["mx"] + 2, g["y"] + 8, g["mw"] - 4, 20, 11,
               TEXT_MUTED, "left")
        p.fill_rect(g["x"] + g["left_w"], g["y"] + 28, 1,
                    g["h"] - 36, "#EEF1F5")
        providers = self.model_store.get("providers", [])
        pi = self.model_popup_provider
        if pi < 0 or pi >= len(providers):
            pi = 0
            self.model_popup_provider = 0
        current_pid = self.model_store.get("current_provider", "")
        current_mid = self.model_store.get("current_model", "")
        p.push_clip(g["x"] + 8, g["list_y"], g["left_w"] - 12,
                    g["h"] - 40)
        max_rows = (g["h"] - 42) // g["row_h"]
        i = 0
        while i < len(providers) and i < max_rows:
            row_y = g["list_y"] + i * g["row_h"]
            provider = providers[i]
            if i == pi:
                p.fill_round_rect(g["x"] + 8, row_y + 1, g["left_w"] - 16,
                                  g["row_h"] - 2, 6, "#EDF3FF")
            name = str(provider.get("name", provider.get("id", "")))
            p.text(_truncate_text(name, 18), g["x"] + 16, row_y,
                   g["left_w"] - 34, g["row_h"], 12, TEXT_DARK, "left")
            if provider.get("id", "") == current_pid:
                p.text("当前", g["x"] + g["left_w"] - 44, row_y,
                       34, g["row_h"], 10, PRIMARY, "right")
            i = i + 1
        p.pop_clip()
        models = []
        if pi < len(providers):
            models = providers[pi].get("models", [])
        p.push_clip(g["mx"], g["list_y"], g["mw"], g["h"] - 40)
        if len(models) == 0:
            p.text("暂无模型，请在设置中刷新或新增", g["mx"], g["list_y"] + 24,
                   g["mw"], 24, 12, TEXT_MUTED, "center")
        i = 0
        while i < len(models) and i < max_rows:
            row_y = g["list_y"] + i * g["row_h"]
            model = models[i]
            is_current = (pi < len(providers) and
                          providers[pi].get("id", "") == current_pid and
                          model.get("id", "") == current_mid)
            if is_current:
                p.fill_round_rect(g["mx"], row_y + 1, g["mw"], g["row_h"] - 2,
                                  6, "#EDF3FF")
            name = str(model.get("name", model.get("id", "")))
            p.text(_truncate_text(name, 30), g["mx"] + 8, row_y,
                   g["mw"] - 48, g["row_h"], 12, TEXT_DARK, "left")
            if is_current:
                p.text("当前", g["mx"] + g["mw"] - 40, row_y, 34, g["row_h"],
                       10, PRIMARY, "right")
            i = i + 1
        p.pop_clip()

    def on_model_selector_popup_click(self, ev):
        if not self.model_selector_open:
            return
        pos = self.design_pos(ev)
        x = pos[0]
        y = pos[1]
        size = self.design_client_size()
        g = self._model_popup_geometry(size[0], size[1])
        if not _in_rect(x, y, g["x"], g["y"], g["w"], g["h"]):
            self._close_model_selector()
            return
        providers = self.model_store.get("providers", [])
        if y < g["list_y"]:
            return
        row = (y - g["list_y"]) // g["row_h"]
        if row < 0 or row >= (g["h"] - 42) // g["row_h"]:
            return
        if x < g["x"] + g["left_w"]:
            if row < len(providers):
                self.model_popup_provider = row
                self.win.invalidate()
            return
        if self.model_popup_provider < 0 or self.model_popup_provider >= len(providers):
            return
        provider = providers[self.model_popup_provider]
        models = provider.get("models", [])
        if row >= len(models):
            return
        model = models[row]
        model_store.set_current(self.model_store, provider.get("id", ""),
                                model.get("id", ""))
        self._select_model_by_ids(provider.get("id", ""), model.get("id", ""))
        self._close_model_selector()
        self.win.invalidate()
        self.show_toast("已切换模型：" + self._model_label())

    def paint_settings_page(self, p, width, height):
        p.text("设置", 76, 46, 190, 24, 15, TEXT_DARK, "left")
        items = [("模型服务", True), ("通用", False), ("关于", False)]
        y = 104
        for label, active in items:
            if active:
                p.fill_round_rect(72, y, 228, 38, 8, "#DCE9FF")
                p.fill_round_rect(74, y + 9, 3, 20, 2, PRIMARY)
            color = PRIMARY_DARK if active else TEXT_BODY
            p.text(label, 88, y, 200, 38, 13, color, "left")
            y = y + 46
        self.paint_model_page(p, width, height)
