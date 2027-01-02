"""模型服务页新增/编辑/删除弹窗与输入框同步。"""

import ui

import src.common as common
import src.model_store as model_store
from src.pages.model.model_geometry import MODEL_PICK_ROW_H
from src.pages.model.model_geometry import _model_modal_geometry, _model_pick_geometry
from src.ui_utils import paint_input_box, paint_popup_surface



class ModelModal:
    """模型服务页新增/编辑/删除弹窗与输入框同步。"""

    def __init__(self, app):
        self.app = app

    def _paint_key_eye(self, p, mg, visible, hovered):
        x = mg["key_eye_x"]
        y = mg["key_eye_y"]
        w = mg["key_eye_w"]
        h = mg["key_eye_h"]
        if hovered:
            p.fill_round_rect(x, y, w, h, 7, "#EEF4FF")
        cx = x + w // 2
        cy = y + h // 2
        color = "#8A94A6"
        if visible or hovered:
            color = common.PRIMARY
        p.ellipse(cx - 9, cy - 6, 18, 12, color)
        p.ellipse(cx - 7, cy - 4, 14, 8, "#FFFFFF")
        p.ellipse(cx - 3, cy - 3, 6, 6, color)
        p.ellipse(cx - 1.2, cy - 3.2, 1.6, 1.6, "#FFFFFF")
        if not visible:
            i = 0
            while i < 12:
                t = i / 11.0
                sx = cx - 8 + t * 16
                sy = cy + 7 - t * 14
                p.ellipse(sx - 2.4, sy - 2.4, 4.8, 4.8, "#FFFFFF")
                i = i + 1
            i = 0
            while i < 12:
                t = i / 11.0
                sx = cx - 8 + t * 16
                sy = cy + 7 - t * 14
                p.ellipse(sx - 1.2, sy - 1.2, 2.4, 2.4, color)
                i = i + 1

    def _toggle_model_key_visibility(self):
        self.app.model_key_input.password = not bool(
            self.app.model_key_input.password)

    def _paint_model_modal(self, p, width, height):
        kind = self.app.model_modal
        if kind == "pick_models":
            self._paint_model_pick(p, width, height)
            return
        mg = _model_modal_geometry(width, height, kind, self.app._model_area_x())
        p.fill_rect(mg["area_x"], mg["area_top"], mg["area_w"],
                    mg["area_h"], "#4D0F172A")
        surface = {
            "x": mg["card_x"], "y": mg["card_y"],
            "w": mg["card_w"], "h": mg["card_h"],
        }
        paint_popup_surface(p, surface, 16)
        if kind == "provider":
            title = "新增模型服务"
            if self.app.model_modal_action == "edit":
                title = "编辑模型服务"
        elif kind == "model":
            title = "新增模型"
            if self.app.model_modal_action == "edit":
                title = "编辑模型"
        elif kind == "confirm_provider":
            title = "删除 Provider"
        else:
            title = "删除模型"
        if mg["confirm"]:
            p.fill_round_rect(mg["card_x"] + 24, mg["card_y"] + 18, 28, 28,
                              14, "#FDECEA")
            p.fill_round_rect(mg["card_x"] + 36.5, mg["card_y"] + 24, 3, 9,
                              1.5, "#D64545")
            p.fill_round_rect(mg["card_x"] + 36.5, mg["card_y"] + 35, 3, 3,
                              1.5, "#D64545")
            p.text(title, mg["card_x"] + 62, mg["card_y"] + 18,
                   mg["card_w"] - 86, 26, 16, common.TEXT_DARK, "left")
        else:
            p.text(title, mg["card_x"] + 24, mg["card_y"] + 17,
                   mg["card_w"] - 48, 26, 16, common.TEXT_DARK, "left")
        p.fill_rect(mg["card_x"] + 24, mg["card_y"] + 51,
                    mg["card_w"] - 48, 1, "#EEF0F4")

        if kind == "provider":
            p.text("API 路径", mg["input_x"], mg["input1_y"] - 20,
                   mg["input_w"], 16, 11, "#6B7280", "left")
            p.text("API Key", mg["input_x"], mg["input2_y"] - 20,
                   mg["input_w"], 16, 11, "#6B7280", "left")
            for y in (mg["input1_y"], mg["input2_y"]):
                paint_input_box(p, mg["input_x"], y, mg["input_w"],
                                mg["input_h"])
            self._paint_key_eye(p, mg,
                                not self.app.model_key_input.password,
                                self.app.hover == "mbtn_modal_key_eye")
        elif kind == "model":
            p.text("Model ID", mg["input_x"], mg["input1_y"] - 20,
                   mg["input_w"], 16, 11, "#6B7280", "left")
            p.text("显示名称（可选）", mg["input_x"], mg["input2_y"] - 20,
                   mg["input_w"], 16, 11, "#6B7280", "left")
            p.text("最大上下文（可选，不超过模型支持上限）",
                   mg["input_x"], mg["input3_y"] - 20,
                   mg["input_w"], 16, 11, "#6B7280", "left")
            for y in (mg["input1_y"], mg["input2_y"], mg["input3_y"]):
                paint_input_box(p, mg["input_x"], y, mg["input_w"],
                                mg["input_h"])
        else:
            target = ""
            if kind == "confirm_provider":
                providers = self.app.model_store.get("providers", [])
                if (self.app.model_selected_provider >= 0 and
                        self.app.model_selected_provider < len(providers)):
                    target = str(providers[self.app.model_selected_provider].get(
                        "name", ""))
                message = ("确认删除模型服务 “" + common._truncate_text(target, 24)
                           + "” 及其下所有模型？")
            else:
                providers = self.app.model_store.get("providers", [])
                if (self.app.model_selected_provider >= 0 and
                        self.app.model_selected_provider < len(providers)):
                    models = providers[self.app.model_selected_provider].get(
                        "models", [])
                    if (self.app.model_selected_model >= 0 and
                            self.app.model_selected_model < len(models)):
                        target = str(models[self.app.model_selected_model].get(
                            "id", ""))
                message = "确认删除模型 “" + common._truncate_text(target, 26) + "”？"
            p.text(message, mg["card_x"] + 24, mg["card_y"] + 62,
                   mg["card_w"] - 48, 44, 13, "#4B5563", "left")

        if self.app.model_modal_error != "":
            p.text(common._truncate_text(self.app.model_modal_error, 52),
                   mg["input_x"] if not mg["confirm"] else mg["card_x"] + 24,
                   mg["button_y"] - 24,
                   mg["input_w"] if not mg["confirm"] else mg["card_w"] - 48,
                   18, 11, "#B42318", "left")

        cancel_button = {
            "key": "modal_cancel", "text": "取消",
            "x": mg["cancel_x"], "y": mg["button_y"],
            "w": mg["button_w"], "h": mg["button_h"],
        }
        confirm_button = {
            "key": "modal_confirm",
            "text": "确认删除" if mg["confirm"] else "保存",
            "x": mg["confirm_x"], "y": mg["button_y"],
            "w": mg["button_w"], "h": mg["button_h"],
        }
        self.app.model_paint._paint_model_button(p, cancel_button, "mbtn_modal_cancel",
                                 False, False)
        self.app.model_paint._paint_model_button(
            p, confirm_button, "mbtn_modal_confirm", not mg["confirm"],
            mg["confirm"])

    def _paint_model_pick(self, p, width, height):
        g = _model_pick_geometry(width, height, self.app._model_area_x())
        p.fill_rect(g["area_x"], g["area_top"], g["area_w"],
                    g["area_h"], "#4D0F172A")
        surface = {
            "x": g["card_x"], "y": g["card_y"],
            "w": g["card_w"], "h": g["card_h"],
        }
        paint_popup_surface(p, surface, 16)
        models = self.app.model_pick_models
        checked = self.app.model_pick_checked
        selected_count = 0
        for flag in checked:
            if flag:
                selected_count = selected_count + 1
        provider_label = ""
        pid = self.app.model_pick_provider_id
        pi = model_store.find_provider(self.app.model_store, pid)
        if pi >= 0:
            providers = self.app.model_store.get("providers", [])
            provider_label = str(providers[pi].get(
                "name", providers[pi].get("id", "")))
        p.text("选择模型", g["card_x"] + 24, g["card_y"] + 17,
               g["card_w"] - 160, 26, 16, common.TEXT_DARK, "left")
        count_label = "已选 " + str(selected_count) + " / " + str(len(models))
        p.text(common._fit_text_px(count_label, 11, 120),
               g["card_x"] + g["card_w"] - 24 - 120, g["card_y"] + 20,
               120, 20, 11, "#6B7280", "right")
        subtitle = provider_label + " · 共 " + str(len(models)) + " 个模型"
        p.text(common._fit_text_px(subtitle, 11, g["card_w"] - 48),
               g["card_x"] + 24, g["card_y"] + 45, g["card_w"] - 48, 18,
               11, "#8C93A0", "left")
        p.fill_rect(g["card_x"] + 24, g["card_y"] + 68,
                    g["card_w"] - 48, 1, "#EEF0F4")
        all_checked = (len(models) > 0 and
                       selected_count == len(models))
        all_button = {
            "key": "pick_all",
            "text": "取消全选" if all_checked else "全选",
            "x": g["controls_x"], "y": g["controls_y"],
            "w": g["controls_w"], "h": g["controls_h"],
        }
        self.app.model_paint._paint_model_button(
            p, all_button, "mbtn_pick_all", False, False)
        p.text("点击模型可勾选或取消勾选",
               g["controls_x"] + g["controls_w"] + 12, g["controls_y"] + 4,
               g["card_w"] - 140, 18, 11, "#9298A3", "left")

        if len(models) == 0:
            p.text("暂无可选模型", g["list_x"], g["list_y"] + 24,
                   g["list_w"], 20, 12, "#9298A3", "center")

        p.fill_rect(g["card_x"] + 24, g["footer_y"],
                    g["card_w"] - 48, 1, "#EEF0F4")
        info_w = g["cancel_x"] - g["card_x"] - 36
        if self.app.model_modal_error != "":
            p.text(common._truncate_text(self.app.model_modal_error, 40),
                   g["card_x"] + 24, g["button_y"] + 8, info_w, 18,
                   11, "#B42318", "left")
        else:
            p.text("已选 " + str(selected_count) + " 个模型",
                   g["card_x"] + 24, g["button_y"] + 8, info_w, 18,
                   11, "#8C93A0", "left")
        cancel_button = {
            "key": "modal_cancel", "text": "取消",
            "x": g["cancel_x"], "y": g["button_y"],
            "w": g["button_w"], "h": g["button_h"],
        }
        confirm_button = {
            "key": "modal_confirm", "text": "确认使用",
            "x": g["confirm_x"], "y": g["button_y"],
            "w": g["button_w"], "h": g["button_h"],
        }
        self.app.model_paint._paint_model_button(
            p, cancel_button, "mbtn_modal_cancel", False, False)
        self.app.model_paint._paint_model_button(
            p, confirm_button, "mbtn_modal_confirm", True, False)

    def _model_pick_target_at(self, x, y, width, height):
        g = _model_pick_geometry(width, height, self.app._model_area_x())
        if common._in_rect(x, y, g["cancel_x"], g["button_y"],
                           g["button_w"], g["button_h"]):
            return "modal_cancel"
        if common._in_rect(x, y, g["confirm_x"], g["button_y"],
                           g["button_w"], g["button_h"]):
            return "modal_confirm"
        if common._in_rect(x, y, g["controls_x"], g["controls_y"],
                           g["controls_w"], g["controls_h"]):
            return "pick_all"
        return ""

    def make_model_pick_row(self, index):
        return ui.load("layouts/model_pick_row")

    def model_pick_count(self):
        return len(self.app.model_pick_models)

    def model_pick_item(self, index):
        models = self.app.model_pick_models
        if index < 0 or index >= len(models):
            return ""
        return str(models[index].get("id", ""))

    def bind_model_pick_row(self, view, index, item):
        models = self.app.model_pick_models
        checked = self.app.model_pick_checked
        if index < 0 or index >= len(models):
            return
        model = models[index]
        is_checked = index < len(checked) and bool(checked[index])
        check = view.find("pickCheck")
        if check is not None:
            if is_checked:
                check.text = "✓"
                check.background = common.PRIMARY
                check.border_color = common.PRIMARY
            else:
                check.text = ""
                check.background = "#FFFFFF"
                check.border_color = "#C5CCD8"
        name = str(model.get("name", model.get("id", "")))
        subtitle = model_store.model_pick_subtitle(model)
        text_w = 440
        width = int(self.app.model_pick_list.width)
        if width > 120:
            text_w = width - common._px(56)
        if text_w < 80:
            text_w = 80
        title = view.find("pickName")
        if title is not None:
            title.text = name
            title.width = text_w
            if subtitle == "":
                title.y = 9
                title.height = 20
            else:
                title.y = 3
                title.height = 17
        sub = view.find("pickId")
        if sub is not None:
            if subtitle == "":
                sub.visible = False
                sub.text = ""
            else:
                sub.visible = True
                sub.text = subtitle
                sub.width = text_w

    def on_model_pick_select(self, index):
        if self.app.model_modal != "pick_models":
            return
        if index is None or index < 0:
            return
        self._toggle_model_pick_index(index)

    def _open_model_pick(self, provider_id, fetched_models):
        index = model_store.find_provider(self.app.model_store, provider_id)
        if index < 0:
            return False
        providers = self.app.model_store.get("providers", [])
        provider = providers[index]
        candidates = model_store.model_pick_candidates(
            provider.get("models", []), fetched_models)
        models = candidates[0]
        checked = candidates[1]
        if len(models) == 0:
            return False
        self.app.model_modal = "pick_models"
        self.app.model_modal_action = "pick"
        self.app.model_modal_error = ""
        self.app.model_edit_provider_id = ""
        self.app.model_edit_model_id = ""
        self.app.model_pick_provider_id = provider_id
        self.app.model_pick_models = models
        self.app.model_pick_checked = checked
        self.app.model_key_input.password = True
        for control in self.app.model_inputs:
            control.visible = False
        size = self.app.design_client_size()
        self._sync_model_inputs(size[0], size[1])
        list_view = self.app.model_pick_list
        list_view.selected = -1
        list_view.scroll = 0
        list_view.notify()
        self.app.win.layout()
        self.app.win.invalidate()
        return True

    def _toggle_model_pick_index(self, index):
        checked = self.app.model_pick_checked
        if index < 0 or index >= len(checked):
            return
        checked[index] = not bool(checked[index])
        self.app.model_modal_error = ""
        if checked[index]:
            self.app.model_refresh._schedule_pick_catalog_refresh()
        list_view = self.app.model_pick_list
        list_view.selected = -1
        list_view.notify()
        self.app.win.invalidate()

    def _toggle_model_pick_all(self):
        checked = self.app.model_pick_checked
        all_checked = len(checked) > 0
        for flag in checked:
            if not flag:
                all_checked = False
                break
        target = not all_checked
        i = 0
        while i < len(checked):
            checked[i] = target
            i = i + 1
        self.app.model_modal_error = ""
        if target:
            self.app.model_refresh._schedule_pick_catalog_refresh()
        list_view = self.app.model_pick_list
        list_view.selected = -1
        list_view.notify()
        self.app.win.invalidate()

    def _confirm_model_pick(self):
        models = self.app.model_pick_models
        checked = self.app.model_pick_checked
        selected = []
        i = 0
        while i < len(models):
            if i < len(checked) and checked[i]:
                selected.append(models[i])
            i = i + 1
        if len(selected) == 0:
            self.app.model_modal_error = "请至少选择一个模型"
            self.app.win.invalidate()
            return
        pid = self.app.model_pick_provider_id
        if model_store.find_provider(self.app.model_store, pid) < 0:
            self.app.model_modal_error = "模型服务已不存在"
            self.app.win.invalidate()
            return
        selected_ids = []
        index = self.app.model_catalog_index
        use_catalog = (self.app.model_catalog_loaded and
                       isinstance(index, dict) and len(index) > 0)
        i = 0
        while i < len(selected):
            if use_catalog:
                selected[i] = model_store.enrich_model_with_catalog(
                    selected[i], index)
            selected_ids.append(str(selected[i].get("id", "")))
            i = i + 1
        count = model_store.replace_models(
            self.app.model_store, pid, selected)
        self._close_model_modal()
        self.app.model_state._ensure_model_selection()
        self.app.chat_model_picker._sync_reasoning_levels()
        self.app.model_state._select_provider_index(
            model_store.find_provider(self.app.model_store, pid))
        self.app.chat_model_picker._sync_codex_model_change()
        self.app.model_refresh_state = "ok"
        self.app.model_refresh_message = "已选择 " + str(count) + " 个模型"
        self.app.show_toast(self.app.model_refresh_message)
        # 只针对刚勾选保存的模型后台刷新推理/上下文能力，不阻塞确认操作。
        self.app.model_refresh._schedule_saved_catalog_refresh(
            pid, selected_ids)
        self.app.win.invalidate()

    def _model_modal_button_at(self, x, y, width, height):
        if self.app.model_modal == "pick_models":
            return self._model_pick_target_at(x, y, width, height)
        mg = _model_modal_geometry(width, height, self.app.model_modal, self.app._model_area_x())
        if common._in_rect(x, y, mg["cancel_x"], mg["button_y"], mg["button_w"],
                    mg["button_h"]):
            return "modal_cancel"
        if common._in_rect(x, y, mg["confirm_x"], mg["button_y"], mg["button_w"],
                    mg["button_h"]):
            return "modal_confirm"
        if (self.app.model_modal == "provider" and
                common._in_rect(x, y, mg["key_eye_x"], mg["key_eye_y"],
                         mg["key_eye_w"], mg["key_eye_h"])):
            return "modal_key_eye"
        return ""

    def _sync_model_pick_list(self, width, height):
        list_view = self.app.model_pick_list
        list_view.row_height = common._px(MODEL_PICK_ROW_H)
        list_view.row_gap = 0
        list_view.pad_x = 0
        if (self.app.nav_mode != "model" or
                self.app.model_modal != "pick_models"):
            list_view.visible = False
            return
        g = _model_pick_geometry(width, height, self.app._model_area_x())
        list_view.x = common._px(g["list_x"])
        list_view.y = common._px(g["list_y"])
        list_view.width = common._px(g["list_w"])
        list_view.height = common._px(g["list_h"])
        list_view.visible = True

    def _sync_model_inputs(self, width, height):
        for control in self.app.model_inputs:
            control.visible = False
        self._sync_model_pick_list(width, height)
        if self.app.nav_mode != "model":
            return
        if self.app.model_modal != "provider" and self.app.model_modal != "model":
            return
        mg = _model_modal_geometry(width, height, self.app.model_modal, self.app._model_area_x())
        positions = []
        if self.app.model_modal == "provider":
            positions = [
                (self.app.model_base_input, mg["input1_y"], 0),
                (self.app.model_key_input, mg["input2_y"], 32),
            ]
        else:
            positions = [
                (self.app.model_model_id_input, mg["input1_y"], 0),
                (self.app.model_model_name_input, mg["input2_y"], 0),
                (self.app.model_context_input, mg["input3_y"], 0),
            ]
        for control, y, reserve in positions:
            control.x = common._px(mg["input_x"] + 10)
            control.y = common._px(y)
            control.width = common._px(mg["input_w"] - 20 - reserve)
            control.height = common._px(mg["input_h"])
            control.visible = True
            control.font_size = common._px(13)
            control.pad_x = 0

    def _open_model_modal(self, kind, action):
        self.app.model_modal = kind
        self.app.model_modal_action = action
        self.app.model_modal_error = ""
        self.app.model_edit_provider_id = ""
        self.app.model_edit_model_id = ""
        for control in self.app.model_inputs:
            control.text = ""
        self.app.model_key_input.password = True
        if kind == "provider":
            self.app.model_base_input.cue = "https://api.deepseek.com/v1"
            self.app.model_key_input.cue = "sk-..."
            if action == "edit":
                provider = self.app.model_state._provider_at_selection()
                if provider is None:
                    self._close_model_modal()
                    self.app.show_toast("请先选择模型服务")
                    return
                self.app.model_edit_provider_id = provider.get("id", "")
                self.app.model_base_input.text = str(
                    provider.get("base_url", ""))
                self.app.model_key_input.text = str(
                    provider.get("api_key", ""))
                self.app.model_key_input.cue = "sk-..."
        elif kind == "model":
            self.app.model_model_id_input.cue = "例如：gpt-5-codex"
            self.app.model_model_name_input.cue = "可选，默认同 Model ID"
            self.app.model_context_input.cue = "例如：200K、1M；不超过模型支持上限"
            if action == "edit":
                model = self.app.model_state._model_at_selection()
                if model is None:
                    self._close_model_modal()
                    self.app.show_toast("请先选择模型")
                    return
                self.app.model_edit_model_id = str(model.get("id", ""))
                self.app.model_model_id_input.text = str(model.get("id", ""))
                self.app.model_model_name_input.text = str(model.get("name", ""))
                user_context = model_store._as_int(
                    model.get("user_context", None), 0)
                if user_context > 0:
                    self.app.model_context_input.text = str(user_context)
                else:
                    self.app.model_context_input.text = ""
        size = self.app.design_client_size()
        self._sync_model_inputs(size[0], size[1])
        self.app.win.layout()
        self.app.win.invalidate()

    def _close_model_modal(self):
        self.app.model_modal = ""
        self.app.model_modal_action = ""
        self.app.model_modal_error = ""
        self.app.model_edit_provider_id = ""
        self.app.model_edit_model_id = ""
        self.app.model_pick_provider_id = ""
        self.app.model_pick_models = []
        self.app.model_pick_checked = []
        self.app.model_key_input.password = True
        self.app.model_key_input.text = ""
        for control in self.app.model_inputs:
            control.visible = False
        list_view = self.app.model_pick_list
        list_view.selected = -1
        list_view.scroll = 0
        list_view.visible = False
        list_view.notify()
        self.app.win.invalidate()

    def _save_model_modal(self):
        kind = self.app.model_modal
        if kind == "provider":
            base = str(self.app.model_base_input.text).strip()
            key = str(self.app.model_key_input.text).strip()
            if base == "":
                self.app.model_modal_error = "请输入 API 路径"
                self.app.win.invalidate()
                return
            if (not base.startswith("http://") and
                    not base.startswith("https://")):
                self.app.model_modal_error = "API 路径需以 http:// 或 https:// 开头"
                self.app.win.invalidate()
                return
            pid = self.app.model_edit_provider_id
            name = ""
            if pid != "":
                old = self.app.model_state._provider_at_selection()
                if old is not None:
                    name = str(old.get("name", old.get("id", "")))
            if name == "":
                host = base
                if "://" in host:
                    host = host.split("://", 1)[1]
                if "/" in host:
                    host = host.split("/", 1)[0]
                name = host if host != "" else "自定义模型服务"
            if pid == "":
                pid = model_store.make_unique_provider_id(
                    self.app.model_store, name)
            model_store.upsert_provider(self.app.model_store, pid, name, base,
                                        key)
            self._close_model_modal()
            self.app.model_state._select_provider_index(
                model_store.find_provider(self.app.model_store, pid))
            self.app.chat_model_picker._sync_codex_model_change()
            self.app.model_refresh_state = ""
            self.app.model_refresh_message = ""
            self.app.show_toast("模型服务已保存，可点击获取模型列表")
            return
        if kind == "model":
            provider = self.app.model_state._provider_at_selection()
            if provider is None:
                self.app.model_modal_error = "请先选择 Provider"
                self.app.win.invalidate()
                return
            model_id = str(self.app.model_model_id_input.text).strip()
            model_name = str(self.app.model_model_name_input.text).strip()
            if model_id == "":
                self.app.model_modal_error = "请输入 Model ID"
                self.app.win.invalidate()
                return
            context_text = str(self.app.model_context_input.text).strip()
            user_context = model_store.parse_token_limit(context_text)
            if user_context < 0:
                self.app.model_modal_error = "最大上下文格式无效，例如 200K、1M 或 200000"
                self.app.win.invalidate()
                return
            provider_id = provider.get("id", "")
            current_model = None
            if (self.app.model_modal_action == "edit" and
                    self.app.model_edit_model_id != ""):
                found = model_store.find_model(provider,
                                               self.app.model_edit_model_id)
                if found >= 0:
                    current_model = provider["models"][found]
            supported = model_store.model_supported_context(current_model)
            if user_context > supported:
                self.app.model_modal_error = (
                    "最大上下文不能超过模型支持上限 "
                    + model_store.format_token_limit(supported))
                self.app.win.invalidate()
                return
            if (self.app.model_modal_action == "edit" and
                    self.app.model_edit_model_id != ""):
                if (model_id != self.app.model_edit_model_id and
                        model_store.find_model(provider, model_id) >= 0):
                    self.app.model_modal_error = "Model ID 已存在"
                    self.app.win.invalidate()
                    return
                if not model_store.update_model(
                        self.app.model_store, provider_id,
                        self.app.model_edit_model_id, model_id, model_name,
                        user_context):
                    self.app.model_modal_error = "模型不存在或更新失败"
                    self.app.win.invalidate()
                    return
            else:
                model_store.upsert_model(self.app.model_store, provider_id,
                                         model_id, model_name, 200000, 32000,
                                         user_context)
            self._close_model_modal()
            self.app.model_state._select_model_by_ids(provider_id, model_id)
            self.app.chat_model_picker._sync_codex_model_change()
            self.app.show_toast("模型已保存")

    def _delete_model_entity(self):
        kind = self.app.model_modal
        if kind == "confirm_provider":
            provider = self.app.model_state._provider_at_selection()
            if provider is not None:
                pid = provider.get("id", "")
                model_store.delete_provider(self.app.model_store, pid)
                self.app.model_state._ensure_model_selection()
                self.app.chat_model_picker._sync_reasoning_levels()
                self.app.chat_model_picker._sync_codex_model_change()
                self.app.show_toast("Provider 已删除")
        elif kind == "confirm_model":
            provider = self.app.model_state._provider_at_selection()
            model = self.app.model_state._model_at_selection()
            if provider is not None and model is not None:
                model_store.delete_model(self.app.model_store, provider.get("id", ""),
                                         model.get("id", ""))
                self.app.model_state._ensure_model_selection()
                self.app.chat_model_picker._sync_reasoning_levels()
                self.app.chat_model_picker._sync_codex_model_change()
                self.app.show_toast("模型已删除")
        self._close_model_modal()

    def on_model_input_submit(self, text):
        if self.app.model_modal == "provider" or self.app.model_modal == "model":
            self._save_model_modal()
