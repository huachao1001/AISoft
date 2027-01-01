"""模型服务页新增/编辑/删除弹窗与输入框同步。"""

import src.common as common
import src.model_store as model_store
from src.model_geometry import _model_modal_geometry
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
            for y in (mg["input1_y"], mg["input2_y"]):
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

    def _model_modal_button_at(self, x, y, width, height):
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

    def _sync_model_inputs(self, width, height):
        for control in self.app.model_inputs:
            control.visible = False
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
            if action == "edit":
                model = self.app.model_state._model_at_selection()
                if model is None:
                    self._close_model_modal()
                    self.app.show_toast("请先选择模型")
                    return
                self.app.model_edit_model_id = str(model.get("id", ""))
                self.app.model_model_id_input.text = str(model.get("id", ""))
                self.app.model_model_name_input.text = str(model.get("name", ""))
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
        self.app.model_key_input.password = True
        self.app.model_key_input.text = ""
        for control in self.app.model_inputs:
            control.visible = False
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
            self.app.model_refresh_state = ""
            self.app.model_refresh_message = ""
            self.app.show_toast("模型服务已保存，可点击刷新模型")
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
            provider_id = provider.get("id", "")
            if (self.app.model_modal_action == "edit" and
                    self.app.model_edit_model_id != ""):
                if (model_id != self.app.model_edit_model_id and
                        model_store.find_model(provider, model_id) >= 0):
                    self.app.model_modal_error = "Model ID 已存在"
                    self.app.win.invalidate()
                    return
                if not model_store.update_model(
                        self.app.model_store, provider_id,
                        self.app.model_edit_model_id, model_id, model_name):
                    self.app.model_modal_error = "模型不存在或更新失败"
                    self.app.win.invalidate()
                    return
            else:
                model_store.upsert_model(self.app.model_store, provider_id,
                                         model_id, model_name, 200000, 32000)
            self._close_model_modal()
            self.app.model_state._select_model_by_ids(provider_id, model_id)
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
                self.app.show_toast("Provider 已删除")
        elif kind == "confirm_model":
            provider = self.app.model_state._provider_at_selection()
            model = self.app.model_state._model_at_selection()
            if provider is not None and model is not None:
                model_store.delete_model(self.app.model_store, provider.get("id", ""),
                                         model.get("id", ""))
                self.app.model_state._ensure_model_selection()
                self.app.chat_model_picker._sync_reasoning_levels()
                self.app.show_toast("模型已删除")
        self._close_model_modal()

    def on_model_input_submit(self, text):
        if self.app.model_modal == "provider" or self.app.model_modal == "model":
            self._save_model_modal()
