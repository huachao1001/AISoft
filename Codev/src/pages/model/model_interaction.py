"""模型服务页悬停、点击与滚轮交互。"""

from src.common import _clamp, _in_rect
from src.pages.model.model_geometry import MODEL_MODEL_ROW_H, MODEL_PROVIDER_ROW_H
from src.pages.model.model_geometry import _model_page_geometry



class ModelInteraction:
    """模型服务页悬停、点击与滚轮交互。"""

    def __init__(self, app):
        self.app = app

    def _model_page_button_at(self, x, y, width, height):
        g = _model_page_geometry(width, height, self.app._model_area_x())
        for button in g["provider_buttons"]:
            if _in_rect(x, y, button["x"], button["y"], button["w"],
                        button["h"]):
                return button["key"]
        for button in g["model_buttons"]:
            if _in_rect(x, y, button["x"], button["y"], button["w"],
                        button["h"]):
                return button["key"]
        return ""

    def model_page_hover_target(self, x, y, width, height):
        if self.app.model_modal != "":
            modal_key = self.app.model_dialog._model_modal_button_at(x, y, width, height)
            if modal_key != "":
                return "mbtn_" + modal_key
            return ""
        # 设置分类卡片始终位于左侧，优先于模型页内部控件命中。
        page = self.app.settings_page
        category = page.category_at(x, y)
        if category != "":
            return "settings_cat_" + category
        if page._category_key() != "model":
            return page.settings_hover_target(x, y, width, height)
        page_key = self._model_page_button_at(x, y, width, height)
        if page_key != "":
            return "mbtn_" + page_key
        index = self.app.model_state._provider_row_at(x, y, width, height)
        if index >= 0:
            return "mprov_" + str(index)
        index = self.app.model_state._model_row_at(x, y, width, height)
        if index >= 0:
            return "mmodel_" + str(index)
        return ""

    def handle_model_surface_click(self, x, y, width, height):
        if self.app.model_modal != "":
            key = self.app.model_dialog._model_modal_button_at(x, y, width, height)
            if key == "modal_cancel":
                if self.app.model_modal == "pick_models":
                    self.app.model_refresh_state = ""
                    self.app.model_refresh_message = ""
                self.app.model_dialog._close_model_modal()
                self.app.model_dialog._sync_model_inputs(width, height)
                self.app.win.layout()
            elif key == "modal_confirm":
                if self.app.model_modal == "pick_models":
                    self.app.model_dialog._confirm_model_pick()
                elif (self.app.model_modal == "confirm_provider" or
                        self.app.model_modal == "confirm_model"):
                    self.app.model_dialog._delete_model_entity()
                else:
                    self.app.model_dialog._save_model_modal()
                self.app.model_dialog._sync_model_inputs(width, height)
                self.app.win.layout()
            elif key == "modal_key_eye":
                self.app.model_dialog._toggle_model_key_visibility()
                self.app.win.layout()
            elif key == "pick_all":
                self.app.model_dialog._toggle_model_pick_all()
            self.app.win.invalidate()
            return
        page = self.app.settings_page
        category = page.category_at(x, y)
        if category != "":
            page.set_category(category)
            self.app.win.invalidate()
            return
        if page._category_key() != "model":
            if page.handle_settings_click(x, y, width, height):
                self.app.win.invalidate()
            return
        key = self._model_page_button_at(x, y, width, height)
        if key != "":
            self.app.model_actions._on_model_page_button(key)
            self.app.model_dialog._sync_model_inputs(width, height)
            self.app.win.layout()
            self.app.win.invalidate()
            return
        g = _model_page_geometry(width, height, self.app._model_area_x())
        if y < g["list_y"] or y >= g["list_y"] + g["list_h"]:
            return
        if x >= g["p_x"] and x < g["p_x"] + g["col_w"]:
            index = self.app.model_state._provider_row_at(x, y, width, height)
            if index >= 0:
                self.app.model_state._select_provider_index(index)
                self.app.win.invalidate()
            return
        if x >= g["m_x"] and x < g["m_x"] + g["col_w"]:
            index = self.app.model_state._model_row_at(x, y, width, height)
            if index >= 0:
                self.app.model_selected_model = index
                self.app.win.invalidate()
            return

    def handle_model_wheel(self, delta, x, y, width, height):
        if delta == 0:
            return
        if self.app.model_modal != "":
            return
        if self.app.settings_page._category_key() != "model":
            if self.app.settings_page.handle_settings_wheel(delta, x, y, width, height):
                self.app.win.invalidate()
            return
        if x < self.app._model_area_x() or x >= width - 4 or y < 80 or y >= height - 4:
            return
        g = _model_page_geometry(width, height, self.app._model_area_x())
        changed = False
        if x >= g["p_x"] and x < g["p_x"] + g["col_w"]:
            step = abs(delta) * MODEL_PROVIDER_ROW_H // 120
            if step < 1:
                step = 1
            if delta > 0:
                step = -step
            before = self.app.model_provider_scroll
            providers = self.app.model_store.get("providers", [])
            max_scroll = len(providers) * MODEL_PROVIDER_ROW_H - g["list_h"]
            if max_scroll < 0:
                max_scroll = 0
            self.app.model_provider_scroll = _clamp(before + step, 0, max_scroll)
            changed = self.app.model_provider_scroll != before
        elif x >= g["m_x"] and x < g["m_x"] + g["col_w"]:
            step = abs(delta) * MODEL_MODEL_ROW_H // 120
            if step < 1:
                step = 1
            if delta > 0:
                step = -step
            provider = self.app.model_state._provider_at_selection()
            count = 0
            if provider is not None:
                count = len(provider.get("models", []))
            max_scroll = count * MODEL_MODEL_ROW_H - g["list_h"]
            if max_scroll < 0:
                max_scroll = 0
            before = self.app.model_model_scroll
            self.app.model_model_scroll = _clamp(before + step, 0, max_scroll)
            changed = self.app.model_model_scroll != before
        if changed:
            self.app.win.invalidate()
