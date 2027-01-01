"""模型服务页供应商右键菜单与菜单动作。"""




class ModelMenu:
    """模型服务页供应商右键菜单与菜单动作。"""

    def __init__(self, app):
        self.app = app

    def on_surface_right_click(self, ev):
        if self.app.nav_mode != "model" or self.app.model_modal != "":
            return
        pos = self.app.design_pos(ev)
        x = pos[0]
        y = pos[1]
        size = self.app.design_client_size()
        index = self.app.model_state._provider_row_at(x, y, size[0], size[1])
        if index < 0:
            return
        self.app.model_state._select_provider_index(index)
        self.app.model_provider_menu_target = index
        self.app.popups.show_anchored(self.app.model_provider_menu,
                                  "modelProviderPopup", x, y,
                                  size[0], size[1], 160, 98)

    def close_model_provider_menu(self, ev):
        if self.app.model_provider_menu.visible:
            self.app.model_provider_menu_target = -1
            self.app.popups.hide(self.app.model_provider_menu)

    def _run_model_provider_menu_action(self, key):
        index = self.app.model_provider_menu_target
        providers = self.app.model_store.get("providers", [])
        self.close_model_provider_menu(None)
        if index < 0 or index >= len(providers):
            return
        self.app.model_state._select_provider_index(index)
        self.app.model_actions._on_model_page_button(key)
        size = self.app.design_client_size()
        self.app.model_dialog._sync_model_inputs(size[0], size[1])
        self.app.win.layout()
        self.app.win.invalidate()

    def on_model_provider_menu_refresh(self, ev):
        self._run_model_provider_menu_action("provider_refresh")

    def on_model_provider_menu_edit(self, ev):
        self._run_model_provider_menu_action("provider_edit")

    def on_model_provider_menu_delete(self, ev):
        self._run_model_provider_menu_action("provider_delete")
