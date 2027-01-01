"""Codev 的新增混入能力：模型选择条/弹层、设置页与运行状态动画。

单独的轻量类，避免单个脚本类的方法数超过 AiPy 编译器 64 个成员的上限。
"""

from src.common import *
import agentui
from src.common import _px, _ScaledPainter, _truncate_text, _fit_text_px, _text_width, _in_rect, _input_top
import src.model_store as model_store


class _AgentClientExtras:
    def _sync_reasoning_levels(self):
        choice = model_store.current_choice(self.model_store)
        model = None
        if choice is not None:
            model = choice["model"]
        values = model_store.reasoning_levels_for(model)
        if len(values) == 0:
            values = ["default", "low", "medium", "high"]
        previous = ""
        try:
            if (self.reasoning_index >= 0 and
                    self.reasoning_index < len(self.reasoning_values)):
                previous = self.reasoning_values[self.reasoning_index]
        except Exception:
            previous = ""
        labels = []
        descriptions = []
        i = 0
        while i < len(values):
            info = model_store.reasoning_level_info(values[i])
            labels.append(info[0])
            descriptions.append(info[1])
            i = i + 1
        self.reasoning_values = values
        self.reasoning_labels = labels
        self.reasoning_descriptions = descriptions
        if previous in values:
            self.reasoning_index = values.index(previous)
        elif "default" in values:
            self.reasoning_index = values.index("default")
        elif "medium" in values:
            self.reasoning_index = values.index("medium")
        else:
            self.reasoning_index = len(values) // 2

    def _model_chip_segments(self):
        model_label = _fit_text_px(self._model_label(), 11, 280)
        if len(self.reasoning_labels) == 0:
            return [model_label, ""]
        index = self.reasoning_index
        if index < 0 or index >= len(self.reasoning_labels):
            index = 0
        return [model_label, self.reasoning_labels[index]]

    def _selector_texts(self):
        model_label, reason_label = self._model_chip_segments()
        if reason_label == "":
            return [model_label, self.access_labels[self.access_index]]
        return [model_label + " · " + reason_label,
                self.access_labels[self.access_index]]

    def _selector_text_width(self, text):
        try:
            dpi = self.win.dpi()
            if dpi <= 0:
                dpi = 96
            pixel = int(11 * dpi / 96.0)
            if pixel < 1:
                pixel = 1
            width = agentui.measure_text(text, pixel, False, False, False)
            if dpi != 96:
                return width * 96.0 / dpi
            return width
        except Exception:
            return _text_width(text, 11)

    def _selector_rects(self, height):
        y = _input_top(height) + 115
        x = self.composer_box_x + 14
        texts = self._selector_texts()
        model_label, reason_label = self._model_chip_segments()
        if reason_label == "":
            w0 = int(self._selector_text_width(model_label) + 0.5) + 39
        else:
            w0 = int(self._selector_text_width(model_label) + 14 +
                     self._selector_text_width(reason_label) + 0.5) + 39
        w1 = int(self._selector_text_width(texts[1]) + 0.5) + 39
        if w0 < 52:
            w0 = 52
        if w1 < 52:
            w1 = 52
        return [[x, y, w0, 28],
                [x + w0 + 8, y, w1, 28]]

    def _model_selector_rect(self, height):
        return self._selector_rects(height)[0]

    def _model_popup_geometry(self, width, height):
        sel = self._model_selector_rect(height)
        pw = 480
        if pw > width - 20:
            pw = width - 20
        px = min(max(10, sel[0]), width - pw - 10)
        reason_h = 112
        ph = 270 + reason_h
        py = sel[1] - ph - 8
        if py < 86:
            py = 86
        ph = sel[1] - py - 8
        if ph < 150 + reason_h:
            ph = 150 + reason_h
        left_w = 160
        top_h = ph - reason_h
        list_y = py + 34
        row_h = 32
        reason_y = py + top_h
        return {
            "x": px, "y": py, "w": pw, "h": ph,
            "left_w": left_w, "list_y": list_y, "row_h": row_h,
            "mx": px + left_w + 8,
            "mw": pw - left_w - 16,
            "top_h": top_h,
            "reason_y": reason_y,
            "slider_x": px + 24,
            "slider_y": reason_y + 38,
            "slider_w": pw - 48,
            "slider_h": 24,
            "reason_info_y": reason_y + 74,
        }

    def _access_popup_geometry(self, width, height):
        anchor = self._selector_rects(height)[1]
        pw = 252
        if pw > width - 20:
            pw = width - 20
        row_h = 48
        ph = 40 + row_h * len(self.access_labels)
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
        if not _in_rect(x, y, g["x"], g["y"], g["w"], g["h"]):
            return -1
        row = int((y - g["rows_y"]) // g["row_h"])
        if row < 0 or row >= len(self.access_labels):
            return -1
        return row

    def _close_access_popup(self):
        if not self.access_open:
            return
        self.access_open = False
        self.access_hover = -1
        self.access_popup_view.visible = False
        self.win.invalidate()

    def _open_access_popup(self):
        self._close_model_selector()
        self.access_open = True
        self.access_hover = -1
        self.hover = ""
        self.hide_file_tip()
        size = self.design_client_size()
        self.access_popup_view.visible = True
        self.access_popup_view.x = 0
        self.access_popup_view.y = 0
        self.access_popup_view.width = _px(size[0])
        self.access_popup_view.height = _px(size[1])
        self.win.layout()
        self.win.invalidate()

    def paint_access_popup(self, painter):
        if not self.access_open:
            return
        p = _ScaledPainter(painter)
        width = p.width()
        height = p.height()
        g = self._access_popup_geometry(width, height)
        self._paint_popup_shadow(p, g, 12)
        p.fill_round_rect(g["x"], g["y"], g["w"], g["h"], 12, "#FFFFFF")
        p.stroke_round_rect(g["x"], g["y"], g["w"], g["h"], 12, 1, "#D8DEE8")
        p.text("访问权限", g["x"] + 14, g["y"] + 8, g["w"] - 28, 20, 11,
               TEXT_MUTED, "left")
        i = 0
        while i < len(self.access_labels):
            row_y = g["rows_y"] + i * g["row_h"]
            selected = i == self.access_index
            hovered = i == self.access_hover
            fill = ""
            if selected:
                fill = "#EDF3FF"
            elif hovered:
                fill = "#F3F6FA"
            if fill != "":
                p.fill_round_rect(g["x"] + 6, row_y + 2, g["w"] - 12,
                                  g["row_h"] - 4, 8, fill)
            p.text(self.access_labels[i], g["x"] + 18, row_y + 4,
                   80, 20, 12, TEXT_DARK, "left")
            if i < len(self.access_descriptions):
                p.text(self.access_descriptions[i], g["x"] + 18,
                       row_y + 23, g["w"] - 58, 18, 11, TEXT_MUTED, "left")
            if selected:
                p.text("✓", g["x"] + g["w"] - 38, row_y + 11, 20, 24, 13,
                       PRIMARY, "center")
            i = i + 1

    def on_access_popup_move(self, ev):
        if not self.access_open:
            return
        pos = self.design_pos(ev)
        size = self.design_client_size()
        row = self._access_popup_row(pos[0], pos[1], size[0], size[1])
        if row != self.access_hover:
            self.access_hover = row
            self.win.invalidate()

    def on_access_popup_leave(self, ev):
        if self.access_open and self.access_hover != -1:
            self.access_hover = -1
            self.win.invalidate()

    def on_access_popup_click(self, ev):
        if not self.access_open:
            return
        pos = self.design_pos(ev)
        x = pos[0]
        y = pos[1]
        size = self.design_client_size()
        g = self._access_popup_geometry(size[0], size[1])
        if not _in_rect(x, y, g["x"], g["y"], g["w"], g["h"]):
            self._close_access_popup()
            return
        row = self._access_popup_row(x, y, size[0], size[1])
        if row < 0 or row >= len(self.access_labels):
            return
        self.access_index = row
        self._close_access_popup()
        self.show_toast("访问权限：" + self.access_labels[self.access_index])
        self.win.invalidate()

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
        self.reasoning_hover = -1
        self.model_popup_hover_side = ""
        self.model_popup_hover_row = -1
        self.reason_slider_drag = False
        self.model_popup_view.visible = False
        self.win.invalidate()

    def _paint_popup_shadow(self, p, g, radius):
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

    def paint_model_selector_popup(self, painter):
        if not self.model_selector_open:
            return
        p = _ScaledPainter(painter)
        width = p.width()
        height = p.height()
        g = self._model_popup_geometry(width, height)
        self._paint_popup_shadow(p, g, 12)
        p.fill_round_rect(g["x"], g["y"], g["w"], g["h"], 12, "#FFFFFF")
        p.stroke_round_rect(g["x"], g["y"], g["w"], g["h"], 12, 1, "#D8DEE8")
        p.text("供应商", g["x"] + 14, g["y"] + 8, g["left_w"] - 20, 20, 11,
               TEXT_MUTED, "left")
        p.text("模型", g["mx"] + 2, g["y"] + 8, g["mw"] - 4, 20, 11,
               TEXT_MUTED, "left")
        p.fill_rect(g["x"] + g["left_w"], g["y"] + 28, 1,
                    g["top_h"] - 36, "#EEF1F5")
        p.fill_rect(g["x"] + 12, g["reason_y"], g["w"] - 24, 1, "#EEF1F5")
        providers = self.model_store.get("providers", [])
        pi = self.model_popup_provider
        if pi < 0 or pi >= len(providers):
            pi = 0
            self.model_popup_provider = 0
        current_pid = self.model_store.get("current_provider", "")
        current_mid = self.model_store.get("current_model", "")
        p.push_clip(g["x"] + 8, g["list_y"], g["left_w"] - 12,
                    g["top_h"] - 40)
        max_rows = (g["top_h"] - 42) // g["row_h"]
        i = 0
        while i < len(providers) and i < max_rows:
            row_y = g["list_y"] + i * g["row_h"]
            provider = providers[i]
            if i == pi:
                p.fill_round_rect(g["x"] + 8, row_y + 1, g["left_w"] - 16,
                                  g["row_h"] - 2, 6, "#EDF3FF")
            elif (self.model_popup_hover_side == "provider" and
                    self.model_popup_hover_row == i):
                p.fill_round_rect(g["x"] + 8, row_y + 1, g["left_w"] - 16,
                                  g["row_h"] - 2, 6, "#F3F6FA")
            name = str(provider.get("name", provider.get("id", "")))
            provider_current = provider.get("id", "") == current_pid
            name_color = PRIMARY if provider_current else TEXT_DARK
            p.text(_truncate_text(name, 18), g["x"] + 16, row_y,
                   g["left_w"] - 46, g["row_h"], 12, name_color, "left")
            if provider_current:
                p.ellipse(g["x"] + g["left_w"] - 22, row_y + 13, 6, 6,
                          PRIMARY)
            i = i + 1
        p.pop_clip()
        models = []
        if pi < len(providers):
            models = providers[pi].get("models", [])
        p.push_clip(g["mx"], g["list_y"], g["mw"], g["top_h"] - 40)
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
            elif (self.model_popup_hover_side == "model" and
                    self.model_popup_hover_row == i):
                p.fill_round_rect(g["mx"], row_y + 1, g["mw"], g["row_h"] - 2,
                                  6, "#F3F6FA")
            name = str(model.get("name", model.get("id", "")))
            model_color = PRIMARY if is_current else TEXT_DARK
            p.text(_truncate_text(name, 30), g["mx"] + 8, row_y,
                   g["mw"] - 36, g["row_h"], 12, model_color, "left")
            if is_current:
                p.ellipse(g["mx"] + g["mw"] - 18, row_y + 13, 6, 6,
                          PRIMARY)
            i = i + 1
        p.pop_clip()
        p.text("推理难度", g["x"] + 14, g["reason_y"] + 8, g["w"] - 28, 20, 11,
               TEXT_MUTED, "left")
        count = len(self.reasoning_labels)
        if count == 0:
            p.text("当前模型不支持调整推理难度", g["x"] + 16,
                   g["reason_y"] + 48, g["w"] - 32, 24, 11, TEXT_MUTED,
                   "center")
            return
        index = self.reasoning_index
        if index < 0 or index >= count:
            index = 0
        p.text(self.reasoning_labels[index], g["x"] + g["w"] - 74,
               g["reason_y"] + 8, 60, 20, 12, PRIMARY, "right")
        track_x = g["slider_x"]
        track_y = g["slider_y"]
        track_w = g["slider_w"]
        track_h = g["slider_h"]
        p.fill_round_rect(track_x, track_y, track_w, track_h,
                          track_h // 2, "#E8EBEF")
        if count == 1:
            thumb_x = track_x + track_w / 2.0
        else:
            span_x = track_w - 48
            thumb_x = track_x + 24 + span_x * index / (count - 1)
        fill_w = int(thumb_x - track_x + 0.5)
        if fill_w > 0:
            p.fill_round_rect(track_x, track_y, fill_w, track_h,
                              track_h // 2, PRIMARY)
        center_y = track_y + track_h // 2
        i = 0
        while i < count:
            if count == 1:
                dot_x = track_x + track_w / 2.0
            else:
                span_x = track_w - 48
                dot_x = track_x + 24 + span_x * i / (count - 1)
            dot_color = "#80FFFFFF" if i <= index else "#A9B0BC"
            p.ellipse(int(dot_x - 2 + 0.5), center_y - 2, 4, 4, dot_color)
            i = i + 1
        tx = int(thumb_x - 16 + 0.5)
        ty = center_y - 16
        p.ellipse(tx, ty + 1, 32, 32, "#12000000")
        p.ellipse(tx, ty, 32, 32, "#D9DEE7")
        p.ellipse(tx + 1, ty + 1, 30, 30, "#FFFFFF")
        if index < len(self.reasoning_descriptions):
            p.text(self.reasoning_descriptions[index], g["x"] + 16,
                   g["reason_info_y"], g["w"] - 32, 22, 11, TEXT_MUTED,
                   "center")

    def _reason_slider_index_for_x(self, x, g):
        count = len(self.reasoning_labels)
        if count == 0:
            return -1
        if count == 1:
            return 0
        start_x = g["slider_x"] + 24
        end_x = g["slider_x"] + g["slider_w"] - 24
        ratio = (x - start_x) / float(end_x - start_x)
        if ratio < 0.0:
            ratio = 0.0
        if ratio > 1.0:
            ratio = 1.0
        return int(ratio * (count - 1) + 0.5)

    def _reason_slider_index_at(self, x, y, g):
        if y < g["slider_y"] - 14 or y > g["slider_y"] + g["slider_h"] + 14:
            return -1
        if x < g["slider_x"] - 4 or x > g["slider_x"] + g["slider_w"] + 4:
            return -1
        return self._reason_slider_index_for_x(x, g)

    def _model_popup_hover_at(self, x, y, g):
        side = ""
        row = -1
        max_rows = (g["top_h"] - 42) // g["row_h"]
        if (y >= g["list_y"] and
                y < g["list_y"] + g["row_h"] * max_rows and
                x >= g["x"] + 6 and x < g["x"] + g["w"] - 6):
            candidate = int((y - g["list_y"]) // g["row_h"])
            if candidate >= 0 and candidate < max_rows:
                side = "provider" if x < g["x"] + g["left_w"] else "model"
                row = candidate
        return side, row

    def on_model_selector_popup_down(self, ev):
        if not self.model_selector_open:
            return
        pos = self.design_pos(ev)
        size = self.design_client_size()
        g = self._model_popup_geometry(size[0], size[1])
        index = self._reason_slider_index_at(pos[0], pos[1], g)
        if index < 0:
            return
        self.reason_slider_drag = True
        if self.model_popup_hover_row != -1 or self.model_popup_hover_side != "":
            self.model_popup_hover_side = ""
            self.model_popup_hover_row = -1
        if index != self.reasoning_index:
            self.reasoning_index = index
        self.win.invalidate()

    def on_model_selector_popup_move(self, ev):
        if not self.model_selector_open:
            return
        pos = self.design_pos(ev)
        size = self.design_client_size()
        g = self._model_popup_geometry(size[0], size[1])
        if self.reason_slider_drag:
            index = self._reason_slider_index_for_x(pos[0], g)
            if index >= 0 and index != self.reasoning_index:
                self.reasoning_index = index
                self.win.invalidate()
            return
        side, row = self._model_popup_hover_at(pos[0], pos[1], g)
        if (side != self.model_popup_hover_side or
                row != self.model_popup_hover_row):
            self.model_popup_hover_side = side
            self.model_popup_hover_row = row
            self.win.invalidate()

    def on_model_selector_popup_up(self, ev):
        if not self.model_selector_open or not self.reason_slider_drag:
            return
        self.reason_slider_drag = False
        self.win.invalidate()

    def on_model_selector_popup_leave(self, ev):
        if (self.model_popup_hover_side != "" or
                self.model_popup_hover_row != -1):
            self.model_popup_hover_side = ""
            self.model_popup_hover_row = -1
            self.win.invalidate()
        if self.reasoning_hover != -1:
            self.reasoning_hover = -1
            self.win.invalidate()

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
        slider_index = self._reason_slider_index_at(x, y, g)
        if slider_index >= 0:
            if slider_index != self.reasoning_index:
                self.reasoning_index = slider_index
                self.win.invalidate()
            return
        if y >= g["y"] + g["top_h"]:
            return
        providers = self.model_store.get("providers", [])
        if y < g["list_y"] or y >= g["y"] + g["top_h"]:
            return
        row = (y - g["list_y"]) // g["row_h"]
        if row < 0 or row >= (g["top_h"] - 42) // g["row_h"]:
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
        self.win.invalidate()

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
