"""模型服务页选择状态、模型标签与列表行命中。"""

import src.model_store as model_store
from src.pages.model.model_geometry import MODEL_MODEL_ROW_H
from src.pages.model.model_geometry import MODEL_PROVIDER_ROW_H, _model_page_geometry
from src.ui_utils import scrolled_row_index



class ModelState:
    """模型服务页选择状态、模型标签与列表行命中。"""

    def __init__(self, app):
        self.app = app

    def _provider_at_selection(self):
        providers = self.app.model_store.get("providers", [])
        index = self.app.model_selected_provider
        if index >= 0 and index < len(providers):
            return providers[index]
        return None

    def _model_at_selection(self):
        provider = self._provider_at_selection()
        if provider is None:
            return None
        models = provider.get("models", [])
        index = self.app.model_selected_model
        if index >= 0 and index < len(models):
            return models[index]
        return None

    def _ensure_model_selection(self):
        providers = self.app.model_store.get("providers", [])
        if len(providers) == 0:
            self.app.model_selected_provider = -1
            self.app.model_selected_model = -1
            return
        pi = self.app.model_selected_provider
        if pi < 0 or pi >= len(providers):
            pi = 0
        models = providers[pi].get("models", [])
        mi = self.app.model_selected_model
        if len(models) == 0:
            mi = -1
        elif mi < 0 or mi >= len(models):
            mi = 0
        self.app.model_selected_provider = pi
        self.app.model_selected_model = mi

    def _select_provider_index(self, index):
        providers = self.app.model_store.get("providers", [])
        if index < 0 or index >= len(providers):
            self.app.model_selected_provider = -1
            self.app.model_selected_model = -1
            return
        self.app.model_selected_provider = index
        models = providers[index].get("models", [])
        self.app.model_selected_model = 0 if len(models) > 0 else -1
        self.app.model_model_scroll = 0

    def _select_model_by_ids(self, provider_id, model_id):
        pi = model_store.find_provider(self.app.model_store, provider_id)
        if pi < 0:
            self._ensure_model_selection()
            return
        providers = self.app.model_store.get("providers", [])
        provider = providers[pi]
        mi = model_store.find_model(provider, model_id)
        self.app.model_selected_provider = pi
        if mi < 0 and len(provider.get("models", [])) > 0:
            mi = 0
        self.app.model_selected_model = mi
        self.app.model_model_scroll = 0
        self.app.chat_model_picker._sync_reasoning_levels()

    def _model_label(self):
        choice = model_store.current_choice(self.app.model_store)
        if choice is None:
            return "Codex 默认模型"
        model = choice["model"]
        return str(model.get("name", model.get("id", "")))

    def _sync_model_selection(self):
        selection = model_store.first_selection(self.app.model_store)
        self.app.model_selected_provider = selection[0]
        self.app.model_selected_model = selection[1]

    def _provider_row_at(self, x, y, width, height):
        g = _model_page_geometry(width, height, self.app._model_area_x())
        if y < g["list_y"] or y >= g["list_y"] + g["list_h"]:
            return -1
        if x < g["p_x"] or x >= g["p_x"] + g["col_w"]:
            return -1
        providers = self.app.model_store.get("providers", [])
        return scrolled_row_index(y - g["list_y"], self.app.model_provider_scroll,
                                  MODEL_PROVIDER_ROW_H, len(providers))

    def _model_row_at(self, x, y, width, height):
        g = _model_page_geometry(width, height, self.app._model_area_x())
        if y < g["list_y"] or y >= g["list_y"] + g["list_h"]:
            return -1
        if x < g["m_x"] or x >= g["m_x"] + g["col_w"]:
            return -1
        provider = self._provider_at_selection()
        count = 0
        if provider is not None:
            count = len(provider.get("models", []))
        return scrolled_row_index(y - g["list_y"], self.app.model_model_scroll,
                                  MODEL_MODEL_ROW_H, count)
