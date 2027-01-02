"""Codev 页面路由与窗口级交互胶水。"""

import src.common as common
from src.app_base import AgentClientBase


class AgentClientApp(AgentClientBase):
    def _hover_target(self, x, y, width, height):
        right = width - 4
        input_top = common._input_top(height)
        if self.splitter_drag or self._splitter_hit(x, y, width, height):
            return "splitter"
        nav = common._nav_hit(x, y)
        if nav != "":
            return nav
        if self.nav_mode == "model":
            return self.model_interaction.model_page_hover_target(x, y, width, height)
        if self.nav_mode in ["files", "git"]:
            return self.file_page.file_page_hover_target(x, y, width, height)
        if self.nav_mode != "chat":
            return ""
        return self.chat_page.chat_page_hover_target(x, y, width, height)

    def on_surface_move(self, ev):
        pos = self.design_pos(ev)
        size = self.design_client_size()
        if self.splitter_drag:
            self._set_sidebar_width(pos[0] - 60, size[0])
            self.hover = "splitter"
            return
        target = self._hover_target(pos[0], pos[1], size[0], size[1])
        self.file_tips.update_file_tip(target, pos[0], pos[1], size[0])
        if target != self.hover:
            self.hover = target
            self.win.invalidate()

    def on_surface_leave(self, ev):
        self.file_tips.hide_file_tip()
        if self.splitter_drag:
            return
        if self.hover != "":
            self.hover = ""
            self.win.invalidate()

    def on_any_wheel(self, ev):
        if self.nav_mode != "model" or len(ev) < 3:
            return
        delta = ev[0]
        pos = self.design_pos([ev[1], ev[2]])
        size = self.design_client_size()
        self.model_interaction.handle_model_wheel(delta, pos[0], pos[1], size[0], size[1])

    def on_nav_chat(self, ev):
        self._activate_nav("chat")

    def on_nav_file(self, ev):
        self._activate_nav("files")

    def on_nav_git(self, ev):
        self._activate_nav("git")

    def on_nav_devices(self, ev):
        self._activate_nav("devices")

    def _activate_nav(self, mode):
        if mode not in ["chat", "files", "model", "git", "devices"]:
            return
        tab = mode
        remote = self.agent.workspace.remote
        if remote.peer and mode in ["chat", "files", "git"]:
            mode = "remote"
        if self.model_modal != "":
            self.model_dialog._close_model_modal()
        self.model_menu_actions.close_model_provider_menu(None)
        self.file_tips.hide_file_tip()
        if self.nav_mode != mode:
            if self.nav_mode == "git" or mode == "git":
                self.current_file = None
                self.editor_key = ""
                self.file_tree.selected = -1
            self.nav_mode = mode
            self.chat_model_picker._close_model_selector()
            self.chat_access._close_access_popup()
            if self.search_text != "":
                self.search_input.text = ""
                self.search_text = ""
                self.query = ""
            self.chat_sessions._refresh_filtered()
            self.hover = ""
        chat_active = self.nav_mode == "chat"
        file_active = self.nav_mode == "files"
        model_active = self.nav_mode == "model"
        self.chat_list.visible = chat_active
        self.file_tree.visible = file_active
        git_active = self.nav_mode == "git"
        self.nav_git.foreground = common.NAV_ACTIVE if tab == "git" else common.NAV_INACTIVE
        self.nav_git.hover_foreground = (common.NAV_ACTIVE if tab == "git"
                                         else common.NAV_INACTIVE_HOVER)
        self.scm.show(git_active, self.project["path"])
        if file_active:
            self.file_tree_panel._refresh_tree_status()
        self.project_menu.visible = False
        devices_active = mode == "devices"
        self.nav_remote.foreground = common.NAV_ACTIVE if devices_active else common.NAV_INACTIVE
        self.nav_remote.icon = self.icons["nav_remote_fill.svg" if devices_active else "nav_remote.svg"]
        self.nav_remote_prompt.visible = devices_active
        self.project_info.visible = file_active
        self.project_switch.visible = file_active
        self.project_add.visible = file_active
        self.search_input.visible = chat_active
        self.composer_input.visible = chat_active
        self.chat_composer.attachments.local_layout(self.design_client_size()[1])
        self.icon_search.visible = chat_active
        self.icon_plus.visible = chat_active
        self.icon_chat_menu.visible = chat_active
        self.tool_mic.visible = chat_active
        self.chat_preview.selection = None
        chat_active = tab == "chat"
        file_active = tab == "files"
        git_active = tab == "git"
        chat_icon = "nav_chat_fill.svg" if chat_active else "nav_chat.svg"
        file_icon = "nav_file_fill.svg" if file_active else "icon_folder.svg"
        git_icon = "nav_git_fill.svg" if git_active else "nav_git.svg"
        self.nav_chat.icon = self.icons[chat_icon]
        self.nav_file.icon = self.icons[file_icon]
        self.nav_git.icon = self.icons[git_icon]
        settings_icon = ("nav_settings_fill.svg" if model_active
                         else "nav_settings.svg")
        self.nav_settings.icon = self.icons[settings_icon]
        self.nav_settings.foreground = common.NAV_ACTIVE if model_active else common.NAV_INACTIVE
        self.nav_settings.hover_foreground = (common.NAV_ACTIVE if model_active
                                              else common.NAV_INACTIVE_HOVER)
        self.nav_chat.foreground = common.NAV_ACTIVE if chat_active else common.NAV_INACTIVE
        self.nav_chat.hover_foreground = (common.NAV_ACTIVE if chat_active
                                          else common.NAV_INACTIVE_HOVER)
        self.nav_file.foreground = common.NAV_ACTIVE if file_active else common.NAV_INACTIVE
        self.nav_file.hover_foreground = (common.NAV_ACTIVE if file_active
                                          else common.NAV_INACTIVE_HOVER)
        size = self.design_client_size()
        self.chat_history._sync_chat_preview(size[0], size[1], False)
        self.file_editor._sync_code_editor(size[0], size[1])
        self.model_dialog._sync_model_inputs(size[0], size[1])
        self.remote_pane.visible = mode == "remote"
        self.devices_pane.visible = mode == "devices"
        if mode == "devices":
            self.agent.workspace.devices.show()
        if mode == "remote":
            remote.show(tab)
        self.win.layout()
        self.win.invalidate()

    def on_nav_settings(self, ev):
        self._activate_nav("model")

    def on_surface_click(self, ev):
        self.file_tips.hide_file_tip()
        pos = self.design_pos(ev)
        x = pos[0]
        y = pos[1]
        size = self.design_client_size()
        width = size[0]
        height = size[1]
        nav = common._nav_hit(x, y)
        if nav != "":
            if nav == "nav_file":
                self._activate_nav("files")
            elif nav == "nav_chat":
                self._activate_nav("chat")
            elif nav == "nav_git":
                self._activate_nav("git")
            elif nav == "nav_remote":
                self._activate_nav("devices")
            return
        if self.nav_mode == "chat":
            self.chat_page.handle_chat_surface_click(x, y, width, height)
        elif self.nav_mode == "model":
            self.model_interaction.handle_model_surface_click(x, y, width, height)
        elif self.nav_mode in ["files", "git"]:
            self.file_page.handle_file_surface_click(x, y, width, height)

    def on_close(self, ev):
        if self.closing:
            return
        if self.scm.busy():
            self.show_toast("请等待当前 Git 操作完成")
            return
        if self.agent.background():
            return
        self.chat_composer.attachments.cleanup()
        self.agent.workspace.remote.attachments.cleanup()
        self.agent.stop()
        self.closing = True
        self.project_drop.cancel_project_drop(None)
        run = self.active_run
        if run is not None:
            try:
                if not run.get("finished", False):
                    self.codex.stop_run(run, True)
                self.codex.cleanup_run(run)
            except Exception:
                pass
            self.active_run = None
        test_run = self.model_test_run
        if test_run is not None:
            try:
                if not test_run.get("finished", False):
                    self.codex.stop_run(test_run, True)
                self.codex.cleanup_run(test_run)
            except Exception:
                pass
            self.model_test_run = None
        refresh_proc = self.model_refresh_proc
        if refresh_proc is not None:
            try:
                refresh_proc.terminate()
            except Exception:
                pass
            self.model_refresh_proc = None
        catalog_proc = self.model_catalog_proc
        if catalog_proc is not None:
            try:
                catalog_proc.terminate()
            except Exception:
                pass
            self.model_catalog_proc = None
        try:
            self.codex.shutdown()
        except Exception:
            pass
        try:
            self.codex.cleanup_stale()
        except Exception:
            pass
        self.win.close()

    def on_resize(self, ev):
        self.sync_chrome()
        self.win.invalidate()
