"""模型服务页按钮动作分发。"""

import src.model_store as model_store



class ModelActions:
    """模型服务页按钮动作分发。"""

    def __init__(self, app):
        self.app = app

    def _on_model_page_button(self, key):
        if key == "provider_refresh":
            self.app.model_refresh._start_model_refresh()
            return
        if key == "import":
            result = model_store.import_opencode(self.app.model_store)
            message = model_store.sanitize_text(
                result.get("message", "导入完成"), self.app.model_store)
            self.app.model_state._ensure_model_selection()
            self.app.chat_model_picker._sync_reasoning_levels()
            self.app.win.invalidate()
            self.app.show_toast(message)
            return
        if key == "provider_add":
            self.app.model_dialog._open_model_modal("provider", "add")
            return
        if key == "provider_edit":
            if self.app.model_state._provider_at_selection() is None:
                self.app.show_toast("请先选择 Provider")
                return
            self.app.model_dialog._open_model_modal("provider", "edit")
            return
        if key == "provider_delete":
            if self.app.model_state._provider_at_selection() is None:
                self.app.show_toast("请先选择 Provider")
                return
            self.app.model_modal = "confirm_provider"
            self.app.model_modal_action = "delete"
            self.app.model_modal_error = ""
            size = self.app.design_client_size()
            self.app.model_dialog._sync_model_inputs(size[0], size[1])
            self.app.win.invalidate()
            return
        if key == "model_add":
            if self.app.model_state._provider_at_selection() is None:
                self.app.show_toast("请先选择或新增 Provider")
                return
            self.app.model_dialog._open_model_modal("model", "add")
            return
        if key == "model_edit":
            if self.app.model_state._model_at_selection() is None:
                self.app.show_toast("请先选择模型")
                return
            self.app.model_dialog._open_model_modal("model", "edit")
            return
        if key == "model_delete":
            if self.app.model_state._model_at_selection() is None:
                self.app.show_toast("请先选择模型")
                return
            self.app.model_modal = "confirm_model"
            self.app.model_modal_action = "delete"
            self.app.model_modal_error = ""
            size = self.app.design_client_size()
            self.app.model_dialog._sync_model_inputs(size[0], size[1])
            self.app.win.invalidate()
            return
        if key == "model_current":
            provider = self.app.model_state._provider_at_selection()
            model = self.app.model_state._model_at_selection()
            if provider is None or model is None:
                self.app.show_toast("请先选择 Provider 和模型")
                return
            model_store.set_current(self.app.model_store, provider.get("id", ""),
                                    model.get("id", ""))
            self.app.chat_model_picker._sync_reasoning_levels()
            self.app.win.invalidate()
            return
        if key == "model_test":
            self.app.model_test._start_model_test()
