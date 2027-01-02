"""聊天页模型与推理强度选择弹层。"""

import agentui

import src.common as common
import src.model_store as model_store
from src.ui_utils import paint_popup_surface



class ChatModelPicker:
    """聊天页模型与推理强度选择弹层。"""

    def __init__(self, app):
        self.app = app
        self.remote = []
        self.remote_id = ""
        self.remote_model = ""
        self.remote_label = ""
        self.provider_offset = 0
        self.model_offset = 0

    def providers(self):
        return self.app.model_store.get("providers", []) + self.remote

    def choice(self):
        if self.remote_id:
            return model_store.current_choice({"providers": self.remote, "current_provider": self.remote_id,
                                               "current_model": self.remote_model})
        return model_store.current_choice(self.app.model_store)

    def set_remote_providers(self, providers):
        if self.remote == providers:
            return
        self.remote = providers
        if self.app.model_selector_open:
            self.focus_selected()
        if self.remote_id and self.choice():
            self._sync_reasoning_levels()
        self.app.win.invalidate()

    def focus_selected(self):
        providers = self.providers()
        pid = self.remote_id or self.app.model_store.get("current_provider", "")
        pi = max(0, model_store.find_provider({"providers": providers}, pid))
        self.app.model_popup_provider = pi
        size = self.app.design_client_size()
        g = self._model_popup_geometry(size[0], size[1])
        rows = max(1, (g["top_h"] - 42) // g["row_h"])
        self.provider_offset = max(0, pi - rows + 1)
        self.model_offset = 0
        if pi < len(providers):
            mid = self.remote_model or self.app.model_store.get("current_model", "")
            self.model_offset = max(0, model_store.find_model(providers[pi], mid) - rows + 1)

    def scroll_models(self, ev):
        if not self.app.model_selector_open or len(ev) < 3:
            return
        size = self.app.design_client_size()
        g = self._model_popup_geometry(size[0], size[1])
        pos = self.app.design_pos([ev[1], ev[2]])
        if not common._in_rect(pos[0], pos[1], g["x"], g["y"], g["w"], g["top_h"]):
            return
        providers = self.providers()
        pi = self.app.model_popup_provider
        step = -1 if ev[0] > 0 else 1
        rows = max(1, (g["top_h"] - 42) // g["row_h"])
        if pos[0] < g["x"] + g["left_w"]:
            self.provider_offset = max(0, min(len(providers) - rows, self.provider_offset + step))
        elif pi < len(providers):
            models = providers[pi].get("models", [])
            self.model_offset = max(0, min(len(models) - rows, self.model_offset + step))
        self.app.win.invalidate()

    def _sync_reasoning_levels(self):
        choice = self.choice()
        model = None
        if choice is not None:
            model = choice["model"]
        values = model_store.reasoning_levels_for(model)
        if len(values) == 0:
            values = ["default", "low", "medium", "high"]
        previous = ""
        try:
            if (self.app.reasoning_index >= 0 and
                    self.app.reasoning_index < len(self.app.reasoning_values)):
                previous = self.app.reasoning_values[self.app.reasoning_index]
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
        self.app.reasoning_values = values
        self.app.reasoning_labels = labels
        self.app.reasoning_descriptions = descriptions
        if previous in values:
            self.app.reasoning_index = values.index(previous)
        elif "default" in values:
            self.app.reasoning_index = values.index("default")
        elif "medium" in values:
            self.app.reasoning_index = values.index("medium")
        else:
            self.app.reasoning_index = len(values) // 2
        self._sync_context_levels()

    def _sync_context_levels(self):
        # 最大上下文档位只跟随当前模型支持上限；切换模型时自动刷新。
        choice = self.choice()
        model = None
        if choice is not None:
            model = choice["model"]
        values = model_store.model_context_tiers(model)
        labels = []
        descriptions = []
        i = 0
        while i < len(values):
            labels.append(model_store.format_token_limit(values[i]))
            descriptions.append(
                model_store.context_tier_description(values[i], model))
            i = i + 1
        self.app.context_values = values
        self.app.context_labels = labels
        self.app.context_descriptions = descriptions
        effective = model_store.model_effective_context(model)
        if effective in values:
            self.app.context_index = values.index(effective)
        elif len(values) > 0:
            self.app.context_index = len(values) - 1
        else:
            self.app.context_index = 0

    def _model_chip_segments(self):
        label = self.app.model_state._model_label()
        if self.remote_id:
            label = self.remote_model + " · " + self.remote_label
            if not self.choice():
                label = "远程不可用 · " + label
        model_label = common._fit_text_px(label, 11, 280)
        if len(self.app.reasoning_labels) == 0:
            return [model_label, ""]
        index = self.app.reasoning_index
        if index < 0 or index >= len(self.app.reasoning_labels):
            index = 0
        return [model_label, self.app.reasoning_labels[index]]

    def _selector_texts(self):
        model_label, reason_label = self._model_chip_segments()
        if reason_label == "":
            return [model_label, self.app.access_labels[self.app.access_index]]
        return [model_label + " · " + reason_label,
                self.app.access_labels[self.app.access_index]]

    def _selector_text_width(self, text):
        try:
            dpi = self.app.win.dpi()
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
            return common._text_width(text, 11)

    def _selector_rects(self, height):
        y = common._input_top(height) + 115
        x = self.app.composer_box_x + 14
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
        reason_h = 72
        context_h = 72
        extra_h = reason_h + context_h
        ph = 270 + extra_h
        py = sel[1] - ph - 8
        if py < 86:
            py = 86
        ph = sel[1] - py - 8
        if ph < 150 + extra_h:
            ph = 150 + extra_h
        left_w = 160
        top_h = ph - extra_h
        list_y = py + 34
        row_h = 32
        reason_y = py + top_h
        context_y = reason_y + reason_h
        return {
            "x": px, "y": py, "w": pw, "h": ph,
            "left_w": left_w, "list_y": list_y, "row_h": row_h,
            "mx": px + left_w + 8,
            "mw": pw - left_w - 16,
            "top_h": top_h,
            "reason_h": reason_h,
            "reason_y": reason_y,
            "slider_x": px + 24,
            "slider_y": reason_y + 38,
            "slider_w": pw - 48,
            "slider_h": 24,
            "context_h": context_h,
            "context_y": context_y,
            "context_slider_y": context_y + 38,
        }

    def _close_model_selector(self):
        if not self.app.model_selector_open:
            return
        self.app.model_selector_open = False
        self.app.reasoning_hover = -1
        self.app.model_popup_hover_side = ""
        self.app.model_popup_hover_row = -1
        self.app.reason_slider_drag = False
        self.app.context_slider_drag = False
        self.app.model_popup_view.visible = False
        self.app.win.invalidate()

    def _reconnect_codex_connection(self):
        codex = None
        project_state = None
        try:
            codex = self.app.codex
            project_state = self.app.project_state
        except Exception:
            return
        if codex is None or project_state is None:
            return
        try:
            cwd = project_state._current_project_cwd()
        except Exception:
            return
        try:
            codex.start_connection(
                self.choice(), cwd)
        except Exception:
            pass

    def _active_run_unfinished(self):
        active = None
        try:
            active = self.app.active_run
        except Exception:
            active = None
        return active is not None and not active.get("finished", False)

    def _sync_codex_model_change(self):
        """把当前模型写入 Codex config.toml，并在空闲时立即重连 app-server。"""
        try:
            if not self.remote_id:
                model_store.write_codex_selection(self.app.model_store)
        except Exception:
            pass
        if self._active_run_unfinished():
            self.app.codex_reconnect_pending = True
            return
        self.app.codex_reconnect_pending = False
        self._reconnect_codex_connection()

    def _flush_pending_codex_reconnect(self):
        pending = False
        try:
            pending = self.app.codex_reconnect_pending
        except Exception:
            pending = False
        if not pending:
            return
        if self._active_run_unfinished():
            return
        self.app.codex_reconnect_pending = False
        self._reconnect_codex_connection()

    def paint_model_selector_popup(self, painter):
        if not self.app.model_selector_open:
            return
        p = common._ScaledPainter(painter)
        width = p.width()
        height = p.height()
        g = self._model_popup_geometry(width, height)
        paint_popup_surface(p, g)
        p.text("供应商", g["x"] + 14, g["y"] + 8, g["left_w"] - 20, 20, 11,
               common.TEXT_MUTED, "left")
        p.text("模型", g["mx"] + 2, g["y"] + 8, g["mw"] - 4, 20, 11,
               common.TEXT_MUTED, "left")
        if self.remote_id:
            p.text("切回本机", g["x"] + g["w"] - 88, g["y"] + 8, 76, 20, 11,
                   common.PRIMARY, "center")
        p.fill_rect(g["x"] + g["left_w"], g["y"] + 28, 1,
                    g["top_h"] - 36, "#EEF1F5")
        p.fill_rect(g["x"] + 12, g["reason_y"], g["w"] - 24, 1, "#EEF1F5")
        providers = self.providers()
        pi = self.app.model_popup_provider
        if pi < 0 or pi >= len(providers):
            pi = 0
            self.app.model_popup_provider = 0
        current_pid = self.remote_id or self.app.model_store.get("current_provider", "")
        current_mid = self.remote_model or self.app.model_store.get("current_model", "")
        p.push_clip(g["x"] + 8, g["list_y"], g["left_w"] - 12,
                    g["top_h"] - 40)
        max_rows = (g["top_h"] - 42) // g["row_h"]
        i = self.provider_offset
        while i < len(providers) and i < self.provider_offset + max_rows:
            row_y = g["list_y"] + (i - self.provider_offset) * g["row_h"]
            provider = providers[i]
            if i == pi:
                p.fill_round_rect(g["x"] + 8, row_y + 1, g["left_w"] - 16,
                                  g["row_h"] - 2, 6, "#EDF3FF")
            elif (self.app.model_popup_hover_side == "provider" and
                    self.app.model_popup_hover_row == i - self.provider_offset):
                p.fill_round_rect(g["x"] + 8, row_y + 1, g["left_w"] - 16,
                                  g["row_h"] - 2, 6, "#F3F6FA")
            name = str(provider.get("name", provider.get("id", "")))
            provider_current = provider.get("id", "") == current_pid
            name_color = common.PRIMARY if provider_current else common.TEXT_DARK
            if provider.get("peer"):
                label = provider["device"] + " · " + provider["peer"][:5]
                p.text(common._fit_text_px(name, 12, g["left_w"] - 42), g["x"] + 16, row_y,
                       g["left_w"] - 40, 17, 12, name_color, "left")
                p.text(common._fit_text_px("远程 · " + label, 10, g["left_w"] - 26),
                       g["x"] + 16, row_y + 16, g["left_w"] - 24, 15, 10, "#3670AB", "left")
            else:
                p.text(common._truncate_text(name, 18), g["x"] + 16, row_y,
                       g["left_w"] - 46, g["row_h"], 12, name_color, "left")
            if provider_current:
                p.ellipse(g["x"] + g["left_w"] - 22, row_y + 13, 6, 6,
                          common.PRIMARY)
            i = i + 1
        p.pop_clip()
        models = []
        if pi < len(providers):
            models = providers[pi].get("models", [])
        p.push_clip(g["mx"], g["list_y"], g["mw"], g["top_h"] - 40)
        if len(models) == 0:
            p.text("暂无模型，请在设置中获取模型列表", g["mx"], g["list_y"] + 24,
                   g["mw"], 24, 12, common.TEXT_MUTED, "center")
        i = self.model_offset
        while i < len(models) and i < self.model_offset + max_rows:
            row_y = g["list_y"] + (i - self.model_offset) * g["row_h"]
            model = models[i]
            is_current = (pi < len(providers) and
                          providers[pi].get("id", "") == current_pid and
                          model.get("id", "") == current_mid)
            if is_current:
                p.fill_round_rect(g["mx"], row_y + 1, g["mw"], g["row_h"] - 2,
                                  6, "#EDF3FF")
            elif (self.app.model_popup_hover_side == "model" and
                    self.app.model_popup_hover_row == i - self.model_offset):
                p.fill_round_rect(g["mx"], row_y + 1, g["mw"], g["row_h"] - 2,
                                  6, "#F3F6FA")
            name = str(model.get("name", model.get("id", "")))
            model_color = common.PRIMARY if is_current else common.TEXT_DARK
            p.text(common._truncate_text(name, 30), g["mx"] + 8, row_y,
                   g["mw"] - 36, g["row_h"], 12, model_color, "left")
            if is_current:
                p.ellipse(g["mx"] + g["mw"] - 18, row_y + 13, 6, 6,
                          common.PRIMARY)
            i = i + 1
        p.pop_clip()
        self._paint_reasoning_slider(p, g)
        p.fill_rect(g["x"] + 12, g["context_y"], g["w"] - 24, 1,
                    "#EEF1F5")
        self._paint_context_slider(p, g)

    def _paint_popup_slider(self, p, track_x, track_y, track_w, track_h,
                            count, index):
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
                              track_h // 2, common.PRIMARY)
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

    def _paint_reasoning_slider(self, p, g):
        p.text("推理难度", g["x"] + 14, g["reason_y"] + 8, g["w"] - 28, 20,
               11, common.TEXT_MUTED, "left")
        count = len(self.app.reasoning_labels)
        if count == 0:
            p.text("当前模型不支持调整推理难度", g["x"] + 16,
                   g["reason_y"] + 48, g["w"] - 32, 24, 11,
                   common.TEXT_MUTED, "center")
            return
        index = self.app.reasoning_index
        if index < 0 or index >= count:
            index = 0
        p.text(self.app.reasoning_labels[index], g["x"] + g["w"] - 74,
               g["reason_y"] + 8, 60, 20, 12, common.PRIMARY, "right")
        self._paint_popup_slider(p, g["slider_x"], g["slider_y"],
                                 g["slider_w"], g["slider_h"], count, index)

    def _paint_context_slider(self, p, g):
        p.text("最大上下文", g["x"] + 14, g["context_y"] + 8,
               g["w"] - 28, 20, 11, common.TEXT_MUTED, "left")
        count = len(self.app.context_labels)
        if count == 0:
            p.text("当前模型暂无上下文上限信息", g["x"] + 16,
                   g["context_y"] + 48, g["w"] - 32, 24, 11,
                   common.TEXT_MUTED, "center")
            return
        index = self.app.context_index
        if index < 0 or index >= count:
            index = 0
        p.text(self.app.context_labels[index], g["x"] + g["w"] - 120,
               g["context_y"] + 8, 106, 20, 12, common.PRIMARY, "right")
        self._paint_popup_slider(p, g["slider_x"], g["context_slider_y"],
                                 g["slider_w"], g["slider_h"], count, index)

    def _reason_slider_index_for_x(self, x, g):
        count = len(self.app.reasoning_labels)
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
        if y < g["slider_y"] - 12 or y > g["slider_y"] + g["slider_h"] + 10:
            return -1
        if x < g["slider_x"] - 4 or x > g["slider_x"] + g["slider_w"] + 4:
            return -1
        return self._reason_slider_index_for_x(x, g)

    def _context_slider_index_for_x(self, x, g):
        count = len(self.app.context_labels)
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

    def _context_slider_index_at(self, x, y, g):
        if y < g["context_slider_y"] - 12 or y > g["context_slider_y"] + g["slider_h"] + 10:
            return -1
        if x < g["slider_x"] - 4 or x > g["slider_x"] + g["slider_w"] + 4:
            return -1
        return self._context_slider_index_for_x(x, g)

    def _set_context_index(self, index, persist):
        if index < 0 or index >= len(self.app.context_values):
            return
        changed = index != self.app.context_index
        self.app.context_index = index
        if persist:
            choice = self.choice()
            if choice is not None:
                tokens = self.app.context_values[index]
                model = choice["model"]
                if self.remote_id:
                    model["user_context"] = tokens
                else:
                    model_store.set_model_context_limit(
                        self.app.model_store, choice["provider_id"],
                        choice["model_id"], tokens)
                self._sync_context_levels()
                self._sync_codex_model_change()
        if changed:
            self.app.win.invalidate()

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
        if not self.app.model_selector_open:
            return
        pos = self.app.design_pos(ev)
        size = self.app.design_client_size()
        g = self._model_popup_geometry(size[0], size[1])
        index = self._reason_slider_index_at(pos[0], pos[1], g)
        if index >= 0:
            self.app.reason_slider_drag = True
            if self.app.model_popup_hover_row != -1 or self.app.model_popup_hover_side != "":
                self.app.model_popup_hover_side = ""
                self.app.model_popup_hover_row = -1
            if index != self.app.reasoning_index:
                self.app.reasoning_index = index
            self.app.win.invalidate()
            return
        context_index = self._context_slider_index_at(pos[0], pos[1], g)
        if context_index >= 0:
            self.app.context_slider_drag = True
            if self.app.model_popup_hover_row != -1 or self.app.model_popup_hover_side != "":
                self.app.model_popup_hover_side = ""
                self.app.model_popup_hover_row = -1
            self._set_context_index(context_index, False)
            self.app.win.invalidate()

    def on_model_selector_popup_move(self, ev):
        if not self.app.model_selector_open:
            return
        pos = self.app.design_pos(ev)
        size = self.app.design_client_size()
        g = self._model_popup_geometry(size[0], size[1])
        if self.app.reason_slider_drag:
            index = self._reason_slider_index_for_x(pos[0], g)
            if index >= 0 and index != self.app.reasoning_index:
                self.app.reasoning_index = index
                self.app.win.invalidate()
            return
        if self.app.context_slider_drag:
            index = self._context_slider_index_for_x(pos[0], g)
            if index >= 0:
                self._set_context_index(index, False)
            return
        side, row = self._model_popup_hover_at(pos[0], pos[1], g)
        if (side != self.app.model_popup_hover_side or
                row != self.app.model_popup_hover_row):
            self.app.model_popup_hover_side = side
            self.app.model_popup_hover_row = row
            self.app.win.invalidate()

    def on_model_selector_popup_up(self, ev):
        if not self.app.model_selector_open:
            return
        if self.app.reason_slider_drag:
            self.app.reason_slider_drag = False
            self.app.win.invalidate()
            return
        if self.app.context_slider_drag:
            self.app.context_slider_drag = False
            self._set_context_index(self.app.context_index, True)
            self.app.win.invalidate()

    def on_model_selector_popup_leave(self, ev):
        if (self.app.model_popup_hover_side != "" or
                self.app.model_popup_hover_row != -1):
            self.app.model_popup_hover_side = ""
            self.app.model_popup_hover_row = -1
            self.app.win.invalidate()
        if self.app.reasoning_hover != -1:
            self.app.reasoning_hover = -1
            self.app.win.invalidate()

    def on_model_selector_popup_click(self, ev):
        if not self.app.model_selector_open:
            return
        pos = self.app.design_pos(ev)
        x = pos[0]
        y = pos[1]
        size = self.app.design_client_size()
        g = self._model_popup_geometry(size[0], size[1])
        if not common._in_rect(x, y, g["x"], g["y"], g["w"], g["h"]):
            self._close_model_selector()
            return
        if self.remote_id and x >= g["x"] + g["w"] - 92 and y < g["list_y"]:
            self.remote_id = ""
            self.remote_model = ""
            self._sync_reasoning_levels()
            self._sync_codex_model_change()
            self._close_model_selector()
            return
        slider_index = self._reason_slider_index_at(x, y, g)
        if slider_index >= 0:
            if slider_index != self.app.reasoning_index:
                self.app.reasoning_index = slider_index
                self.app.win.invalidate()
            return
        context_index = self._context_slider_index_at(x, y, g)
        if context_index >= 0:
            self._set_context_index(context_index, True)
            self.app.win.invalidate()
            return
        if y >= g["y"] + g["top_h"]:
            return
        providers = self.providers()
        if y < g["list_y"] or y >= g["y"] + g["top_h"]:
            return
        row = (y - g["list_y"]) // g["row_h"]
        if row < 0 or row >= (g["top_h"] - 42) // g["row_h"]:
            return
        if x < g["x"] + g["left_w"]:
            row = row + self.provider_offset
            if row < len(providers):
                self.app.model_popup_provider = row
                self.model_offset = 0
                self.app.win.invalidate()
            return
        if self.app.model_popup_provider < 0 or self.app.model_popup_provider >= len(providers):
            return
        provider = providers[self.app.model_popup_provider]
        models = provider.get("models", [])
        row = row + self.model_offset
        if row >= len(models):
            return
        model = models[row]
        if provider.get("peer"):
            self.remote_id = provider["id"]
            self.remote_model = model["id"]
            self.remote_label = provider["device"] + " · " + provider["name"]
            self._sync_reasoning_levels()
        else:
            self.remote_id = ""
            self.remote_model = ""
            model_store.set_current(self.app.model_store, provider.get("id", ""), model.get("id", ""))
            self.app.model_state._select_model_by_ids(provider.get("id", ""), model.get("id", ""))
        self._sync_codex_model_change()
        self._close_model_selector()
        self.app.win.invalidate()
