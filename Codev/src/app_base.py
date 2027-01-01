"""Codev 基础窗口和共享布局行为。"""

import os
import os.path
import os.filedialog
import threading
import time

import agentui
import fs
import ui
import src.codex_data as codex_data
import src.model_store as model_store
import src.source_control as source_control

from src.common import *
from src.common import _px, _ScaledPainter, _truncate_text, _clamp, _char_width, _text_width, _in_rect, _input_top, _input_width, _send_x, _nav_items, _nav_hit, _tool_items, _tool_hit, _elapsed_text, _AgentClientGeometry
from src.file_helpers import *
from src.file_helpers import _history_worker, _preview_text, _git_status_worker, _read_change_worker, _read_file_worker, _file_ext, _is_text_name, _looks_like_text, _editor_language, _file_tree_icon, _file_preview_geometry, _hex_dump_model, _has_long_line, _file_views, _file_display, _file_view_buttons, _file_view_at, _file_preview_state, _sanitize_editor_text, _file_notice_buttons, _file_view_key
from src.theme import *
from src.theme import _highlight_config_path, _project_settings_path, _project_paths, _load_project_settings, _theme_data_dir, _theme_config_path, _themes_dir, _normalize_theme_colors, _clone_languages, _merge_theme, _read_json_file, _find_theme, _builtin_theme_copy, _build_theme, _load_theme_config, _regex_escape, _as_text_list, _theme_language_config, _load_view_modes, _save_view_modes
from src.model_geometry import *
from src.model_geometry import _model_page_geometry, _model_modal_geometry
from src.chat_render import *
from src.chat_render import _has_activity, _activity_icon, _activity_header, _trace_literal, _group_type, _entry, _command_entry, _literal_block, _tool_name, _tool_entry, _thumbnail, _group_parts, _all_same_tool, _activity_parts, _entry_icons, _decode_file_url, _chat_file_path, _chat_picture, _chat_images, _user_attachments, _output_file_path, _assistant_parts, _chat_parts
from src.audio_waveform import _waveform_worker
from src.extras import _AgentClientExtras
from src.preview_ui import _PreviewExtras
from src.tree_actions import _TreeActionExtras
from src.ui_shared import paint_nav_glow


class AgentClientBase(_AgentClientGeometry, _AgentClientExtras, _PreviewExtras, _TreeActionExtras):
    def __init__(self):
        self.win = ui.window("Codev")
        self.win.width = _px(WINDOW_W)
        self.win.height = _px(WINDOW_H)
        self.win.min_width = _px(720)
        self.win.min_height = _px(500)
        self.win.center_on_screen = True
        self.win.fit_work_area = True
        self.win.background = CHROME_BG
        self.win.system_frame = False
        self.win.transparent = True

        app_icon = ui.icon("images/codev.ico")
        if app_icon is None:
            app_icon = ui.icon("images/app_icon.png")
        if app_icon is not None:
            self.win.icon = app_icon
        self.app_icon = app_icon

        self.icons = {}
        for name in ICON_FILES:
            self.icons[name] = ui.icon("images/" + name)

        self.root = ui.load("layouts/main")
        self.win.set_content(self.root)

        self.surface = self.root.find("surface")
        self.chat_list = self.root.find("chatList")
        self.file_tree = agentui.file_tree()
        self.file_tree.background = "transparent"
        self.file_tree.border_width = 0
        self.file_tree.min_height = 0
        self.file_tree.row_height = _px(22)
        self.file_tree.row_gap = 0
        self.file_tree.pad_x = _px(8)
        self.file_tree.indent = _px(8)
        self.file_tree.font_size = _px(13)
        self.file_tree.chevron_size = _px(16)
        self.file_tree.vector_chevrons = True
        self.file_tree.dir_suffix = "/"
        self.file_tree.toggle_on_press = True
        self.file_tree.visible = False
        self.root.add(self.file_tree)
        self.project_info = self.root.find("projectInfo")
        self.project_name = self.root.find("projectName")
        self.project_switch = self.root.find("projectSwitch")
        self.project_add = self.root.find("projectAdd")
        self.project_dialog = None
        self.dropped_projects = []
        self.search_input = self.root.find("searchInput")
        self.composer_input = self.root.find("composerInput")
        self.title_bar = self.root.find("titleBar")
        self.title_logo = self.root.find("titleLogo")
        self.title_min = self.root.find("titleMin")
        self.title_max = self.root.find("titleMax")
        self.title_close = self.root.find("titleClose")
        self.sidebar_drag = self.root.find("sidebarDrag")
        self.nav_chat = self.root.find("navChat")
        self.nav_file = self.root.find("navFile")
        self.nav_git = self.root.find("navGit")
        self.nav_settings = self.root.find("navSettings")
        self.icon_search = self.root.find("iconSearch")
        self.icon_plus = self.root.find("iconPlus")
        self.icon_chat_menu = self.root.find("iconChatMenu")
        self.tool_mic = self.root.find("toolMic")
        self.chat_preview = agentui.chat_preview()
        self.chat_preview.x = _px(317)
        self.chat_preview.y = _px(80)
        self.chat_preview.background = "#FFFFFF"
        self.chat_preview.border_width = 0
        self.chat_preview.font_size = _px(14)
        self.chat_preview.line_height = _px(23)
        self.chat_image_paths = {}
        self.chat_thumbnails = {}
        self.entry_icons = _entry_icons()
        self.chat_preview.image_sources = self.entry_icons
        self.chat_preview.pad_y = _px(18)
        self.chat_preview.selectable = True
        self.chat_preview.selection_color = SELECTION_BG
        self.chat_preview.on_link = self.on_chat_link
        self.chat_preview.on_scroll = self.on_chat_scroll
        self.history_generation = 0
        self.history_before = 0
        self.history_busy = False
        self.activity_links = {}
        self.chat_document = []
        self.root.add(self.chat_preview)
        self.code_editor = self.root.find("codeEditor")
        self.code_editor.visible = False
        self.code_editor.background = "transparent"
        self.code_editor.border_width = 0
        # git 修改对比：有未提交改动时自动替换右侧预览。
        self.diff_view = ui.diff_view("", "", "plaintext")
        self.diff_view.unified = True
        self.diff_view.visible = False
        self.diff_view.background = "transparent"
        self.diff_view.border_width = 0
        self.root.add(self.diff_view)
        self.md_view = ui.code_view("", "markdown", "preview")
        self.md_view.visible = False
        self.md_view.read_only = True
        self.md_view.background = "#FFFFFF"
        self.md_view.border_width = 0
        self.md_view.max_width = _px(860)
        self.md_view.on_link = self.on_file_link
        self.root.add(self.md_view)
        # 项目文件中的音频使用 AiPy 的通用播放器，和聊天图片一样不在
        # Codev 内部复制一套媒体控件。
        self.audio_player = ui.audio_player("")
        self.audio_player.visible = False
        self.audio_player.background = "transparent"
        self.audio_player.border_width = 0
        if self.icons.get("audio_play.svg", None) is not None:
            self.audio_player.play_icon = self.icons["audio_play.svg"]
        if self.icons.get("audio_pause.svg", None) is not None:
            self.audio_player.pause_icon = self.icons["audio_pause.svg"]
        self.audio_player.on_change = self.on_audio_change
        self.root.add(self.audio_player)
        self.scm = source_control.SourceControl(self, GIT_TREE_COLORS)
        # SVG 预览嵌在编辑区内；提示层要压在它上面，避免黑色标题被图片遮挡。
        self.svg_preview_view = ui.view()
        self.svg_preview_view.visible = False
        self.svg_preview_view.enabled = False
        self.svg_preview_view.background = "transparent"
        self.svg_preview_view.border_width = 0
        self.svg_preview_view.on_paint = self.paint_svg_preview
        self.root.add(self.svg_preview_view)
        self.svg_preview_icon = None
        self.svg_preview_path = ""
        self.image_preview_view = ui.view()
        self.image_preview_view.visible = False
        self.image_preview_view.enabled = False
        self.image_preview_view.background = "transparent"
        self.image_preview_view.border_width = 0
        self.image_preview_view.on_paint = self.paint_image_preview
        self.root.add(self.image_preview_view)
        self.image_preview_icon = None
        self.image_preview_path = ""
        self.image_preview_is_video = False
        # 最上层仅负责提示绘制，不拦截编辑器和分栏的鼠标事件。
        self.file_tip = ui.view()
        self.file_tip.visible = False
        self.file_tip.enabled = False
        self.file_tip.background = "transparent"
        self.file_tip.on_paint = self.paint_file_tip
        self.file_tip.height = _px(36)
        self.tip_text = ""
        self.tip_due = 0.0
        self.tip_pending = False
        self.root.add(self.file_tip)
        # 模型切换浮层：需要盖在聊天预览之上，所以做成独立的最上层透明视图。
        self.model_popup_view = ui.view()
        self.model_popup_view.visible = False
        self.model_popup_view.background = "transparent"
        self.model_popup_view.border_width = 0
        self.model_popup_view.blocks_mouse = True
        self.model_popup_view.on_paint = self.paint_model_selector_popup
        self.model_popup_view.on_click = self.on_model_selector_popup_click
        self.model_popup_view.on_mouse_down = self.on_model_selector_popup_down
        self.model_popup_view.on_mouse_up = self.on_model_selector_popup_up
        self.model_popup_view.on_mouse_move = self.on_model_selector_popup_move
        self.model_popup_view.on_mouse_leave = self.on_model_selector_popup_leave
        self.root.add(self.model_popup_view)
        self.access_popup_view = ui.view()
        self.access_popup_view.visible = False
        self.access_popup_view.background = "transparent"
        self.access_popup_view.border_width = 0
        self.access_popup_view.blocks_mouse = True
        self.access_popup_view.on_paint = self.paint_access_popup
        self.access_popup_view.on_click = self.on_access_popup_click
        self.access_popup_view.on_mouse_move = self.on_access_popup_move
        self.access_popup_view.on_mouse_leave = self.on_access_popup_leave
        self.root.add(self.access_popup_view)
        self.project_menu = ui.load("layouts/project_menu")
        self.project_menu.on_click = self.close_project_menu
        self.project_popup = self.project_menu.find("projectPopup")
        self.project_list = self.project_menu.find("projectList")
        self.project_list.row_factory = self.make_project_row
        self.project_list.on_bind = self.bind_project_row
        self.project_list.on_select = self.on_project_select
        self.project_list.on_activate = self.on_project_select
        self.root.add(self.project_menu)
        self.tree_menu = ui.load("layouts/tree_context_menu")
        self.tree_menu.on_click = self.close_tree_menu
        self.tree_menu_target = -1
        self.tree_menu.find("ctxOpen").on_click = self.on_tree_menu_open
        self.tree_menu.find("ctxReveal").on_click = self.on_tree_menu_reveal
        self.tree_menu.find("ctxRename").on_click = self.on_tree_menu_rename
        self.tree_menu.find("ctxDelete").on_click = self.on_tree_menu_delete
        self.root.add(self.tree_menu)
        self.tree_dialog = None
        self.tree_dialog_action = ""
        self.tree_dialog_target = ""
        self.tree_dialog_input = None
        self.picture_panel = agentui.picture_panel(self.chat_preview)
        self.picture_panel.y = _px(32)
        self.root.add(self.picture_panel)

        self.model_name_input = self.root.find("modelNameInput")
        self.model_base_input = self.root.find("modelBaseInput")
        self.model_key_input = self.root.find("modelKeyInput")
        self.model_model_id_input = self.root.find("modelModelIdInput")
        self.model_model_name_input = self.root.find("modelModelNameInput")
        self.model_inputs = [self.model_name_input, self.model_base_input,
                             self.model_key_input, self.model_model_id_input,
                             self.model_model_name_input]
        for control in self.model_inputs:
            control.visible = False

        self.home = os.path.expanduser("~")
        self.codex_home = codex_data.default_codex_home()
        self.temp_root = codex_data.default_temp_dir()
        self.codex = codex_data.CodexClient(self.codex_home, self.temp_root)
        self.codex.set_listener(self._on_codex_run_event)
        self.codex.cleanup_stale()
        try:
            model_store.migrate_legacy_config()
        except Exception:
            pass
        self.model_store = model_store.load_store()

        try:
            self.all_sessions = self.codex.scan_sessions()
        except Exception:
            self.all_sessions = []
        self.added_paths, last_project = _load_project_settings()
        self.projects = self._collect_projects()
        if not self.projects:
            self.projects = self._fallback_projects("")
        self.project_index = max(0, self._find_project_index(last_project))
        self.project = self.projects[self.project_index]
        self.file_model = codex_data.FileTreeModel(self.project.get("path", ""))
        # 启动即建立常驻 Codex 连接，后续聊天复用同一进程。
        try:
            self.codex.start_connection(
                model_store.current_choice(self.model_store),
                self.project.get("path", ""))
        except Exception:
            pass

        self.project_drafts = {}
        self.sessions = codex_data.project_sessions(self.all_sessions, self.project["path"])
        self.current = 0 if len(self.sessions) > 0 else -1
        self.new_session = len(self.sessions) == 0
        self.current_session = None
        if self.current >= 0:
            self.current_session = self.sessions[self.current]
        self.messages = []
        self.pending_text = ""
        self.live_items = []
        self.run_status_text = ""
        self.run_status_detail = ""
        if self.current_session is not None:
            self._load_current_messages()

        self.nav_mode = "chat"
        self.search_text = ""
        self.query = ""
        self.filtered = list(range(len(self.sessions)))
        self.composer_text = ""
        self.composer_active = False
        self.hover = ""
        self.toast = ""
        self.toast_until = 0.0
        self.current_file = None
        self.file_mode = "auto"
        self.sidebar_width = 256
        self.splitter_drag = False
        self.splitter_hover = False
        self.splitter_drag_x = 0
        self.splitter_drag_width = self.sidebar_width
        self.composer_box_x = 324
        self.composer_box_width = 0
        self.file_scroll = 0
        self.file_view_modes = _load_view_modes()
        self.editor_key = ""
        self.editor_background = "#FFFFFF"
        self.editor_theme = {}
        self.tree_generation = 0
        self.tree_busy = False
        self.tree_timer = False
        self.file_generation = 0
        self.file_read_inflight = 0
        self.file_read_polling = False
        self.active_run = None
        self.closing = False

        self.model_selected_provider = -1
        self.model_selected_model = -1
        self.model_provider_scroll = 0
        self.model_model_scroll = 0
        self.model_modal = ""
        self.model_modal_action = ""
        self.model_modal_error = ""
        self.model_edit_provider_id = ""
        self.model_edit_model_id = ""
        self.model_test_run = None
        self.model_test_state = ""
        self.model_test_message = ""
        self.model_test_started = 0.0
        self.model_refresh_state = ""
        self.model_refresh_message = ""
        self.model_refresh_proc = None
        self.model_refresh_urls = []
        self.model_refresh_index = 0
        self.model_refresh_output = ""
        self.model_refresh_error = ""
        self.model_refresh_provider_id = ""
        self.model_refresh_key = ""
        self.model_selector_open = False
        self.reason_slider_drag = False
        self.model_popup_provider = 0
        self.model_popup_hover_side = ""
        self.model_popup_hover_row = -1
        self.reasoning_hover = -1
        self.reasoning_labels = ["默认", "低", "中", "高"]
        self.reasoning_descriptions = ["使用模型默认推理强度",
                                       "快速响应，适合简单任务",
                                       "平衡速度与质量，适合日常任务",
                                       "深入思考，适合复杂任务"]
        self.reasoning_values = ["default", "low", "medium", "high"]
        self.reasoning_index = 0
        self.access_labels = ["只读", "工作区", "完全访问"]
        self.access_descriptions = ["仅查看文件，不修改项目内容",
                                    "可读写当前项目工作区文件",
                                    "可读写任意文件并执行命令"]
        self.access_policies = ["never", "on-request", "never"]
        self.access_sandboxes = ["read-only", "workspace-write", "danger-full-access"]
        self.access_index = 1
        self.access_open = False
        self.access_hover = -1
        self.unread_sessions = {}
        self.running_session_id = ""
        self.status_frame = 0
        self.status_timer_on = False
        self._sync_model_selection()
        self._sync_reasoning_levels()

        self.chat_list.row_factory = self.make_list_row
        self.chat_list.count_source = self.list_count
        self.chat_list.item_source = self.list_item
        self.chat_list.on_bind = self.bind_list_row
        self.chat_list.on_select = self.on_list_select
        self.chat_list.selected = -1

        self.file_tree.on_select = self.on_file_tree_select
        self.file_tree.on_expand = self.on_file_tree_expand
        self.file_tree.on_right_click = self.on_tree_right_click
        self.file_tree.dir_suffix = "/"
        # 点击目录行即选中并折叠/展开；点击箭头只折叠/展开，符合资源管理器习惯。
        self.file_tree.toggle_on_press = True
        self._sync_file_tree()
        self.file_tree.expanded = False
        self.file_tree.visible = False
        self.project_name.text = self.project["name"]

        self.surface.on_paint = self.paint_surface
        self.surface.on_click = self.on_surface_click
        self.surface.on_mouse_down = self.on_surface_mouse_down
        self.surface.on_mouse_up = self.on_surface_mouse_up
        self.surface.on_mouse_move = self.on_surface_move
        self.surface.on_mouse_leave = self.on_surface_leave
        self.surface.on_wheel = self.on_any_wheel
        self.surface.hold_gesture = True
        self.root.on_wheel = self.on_any_wheel
        self.search_input.on_input = self.on_search_input
        self.composer_input.on_input = self.on_composer_input
        self.composer_input.on_submit = self.on_composer_submit
        self.composer_input.multiline = True
        self.composer_input.cue = "输入消息，Enter 发送"
        self.nav_chat.on_click = self.on_nav_chat
        self.nav_file.on_click = self.on_nav_file
        self.nav_git.on_click = self.on_nav_git
        self.nav_settings.on_click = self.on_nav_settings
        self.project_switch.on_click = self.on_project_switch
        self.project_add.on_click = self.on_project_add
        for control in self.model_inputs:
            control.on_submit = self.on_model_input_submit
        self.win.close = self.on_close
        self.win.resize = self.on_resize
        self.win.key = self.on_window_key
        self.win.drop = self.on_project_drop

        self._load_highlight_config()
        self._scale_controls()
        size = self.design_client_size()
        self._sync_model_inputs(size[0], size[1])

    def _set_sidebar_width(self, width, height):
        minimum = 180
        maximum = min(420, max(minimum, width - 420))
        next_width = _clamp(int(width), minimum, maximum)
        if next_width == self.sidebar_width:
            return False
        self.sidebar_width = next_width
        self._scale_controls()
        self.sync_chrome()
        self.win.invalidate()
        return True

    def on_surface_mouse_down(self, ev):
        pos = self.design_pos(ev)
        size = self.design_client_size()
        if self._splitter_hit(pos[0], pos[1], size[0], size[1]):
            self.splitter_drag = True
            self.splitter_drag_x = pos[0]
            self.splitter_drag_width = self.sidebar_width
            self.hover = "splitter"
            self.win.invalidate()

    def on_surface_mouse_up(self, ev):
        if not self.splitter_drag:
            return
        self.splitter_drag = False
        pos = self.design_pos(ev)
        size = self.design_client_size()
        self.splitter_hover = self._splitter_hit(pos[0], pos[1], size[0], size[1])
        self.hover = "splitter" if self.splitter_hover else ""
        self.win.invalidate()

    def _load_current_messages(self):
        self._reset_history()
        self.messages = []
        if self.current_session is None:
            return
        path = self.current_session.get("path", "")
        if path != "":
            try:
                self.messages, self.history_before = codex_data.load_session_page(path)
            except Exception:
                self.messages = []
        latest = ""
        for i in range(len(self.messages) - 1, -1, -1):
            item = self.messages[i]
            if item.get("role", "") == "user":
                latest = codex_data.collapse_text(item.get("text", ""), 120)
                break
        if latest != "":
            self.current_session["preview"] = latest
            title = self.current_session.get("title", "")
            if title == "" or title == "Codex 会话":
                self.current_session["title"] = codex_data.collapse_text(latest, 38)

    def _sync_model_selection(self):
        selection = model_store.first_selection(self.model_store)
        self.model_selected_provider = selection[0]
        self.model_selected_model = selection[1]

    def _model_label(self):
        choice = model_store.current_choice(self.model_store)
        if choice is None:
            return "Codex 默认模型"
        model = choice["model"]
        return str(model.get("name", model.get("id", "")))

    def _current_project_cwd(self):
        path = self.project.get("path", "")
        if isinstance(path, str) and path != "" and os.path.isdir(path):
            return path
        if self.current_session is not None:
            cwd = self.current_session.get("cwd", "")
            if isinstance(cwd, str) and cwd != "" and os.path.isdir(cwd):
                return cwd
        if isinstance(self.home, str) and os.path.isdir(self.home):
            return self.home
        return os.path.abspath("")

    def _find_session_index(self, session_id):
        if not isinstance(session_id, str) or session_id == "":
            return -1
        for i in range(len(self.sessions)):
            if self.sessions[i].get("id", "") == session_id:
                return i
        return -1

    def _find_project_index(self, path):
        key = codex_data.project_key(path)
        for i in range(len(self.projects)):
            if codex_data.project_key(self.projects[i]["path"]) == key:
                return i
        return -1

    def _collect_projects(self):
        sources = list(self.all_sessions)
        for path in self.added_paths:
            sources.append({"cwd": path})
        return self.codex.build_projects(sources)

    def _fallback_projects(self, preferred_path):
        fallback = preferred_path
        if (not isinstance(fallback, str) or fallback == "" or
                not os.path.isdir(fallback)):
            fallback = os.path.abspath("")
        name = os.path.basename(fallback)
        if name == "":
            name = fallback
        return [{"name": name, "path": fallback, "updated_at": ""}]

    def _refresh_sessions(self, select_id, preferred_cwd, fallback_new):
        target_path = self.project["path"]
        if not os.path.isdir(target_path):
            target_path = preferred_cwd
        if not select_id and self.current_session is not None:
            select_id = self.current_session["id"]
        try:
            sessions = self.codex.scan_sessions()
            if isinstance(sessions, list):
                self.all_sessions = sessions
            self.projects = self._collect_projects()
        except Exception:
            pass
        if not self.projects:
            self.projects = self._fallback_projects(target_path)
        index = self._find_project_index(target_path)
        if index < 0 and target_path and os.path.isdir(target_path):
            index = len(self.projects)
            self.projects.extend(self._fallback_projects(target_path))
        self._apply_project(max(0, index))
        return self._load_project_sessions(select_id, fallback_new)

    def _load_project_sessions(self, select_id, keep_new):
        self.sessions = codex_data.project_sessions(self.all_sessions, self.project["path"])
        index = self._find_session_index(select_id)
        if index < 0 and not keep_new and self.sessions:
            index = 0
        self.current = index
        self.current_session = self.sessions[index] if index >= 0 else None
        self.new_session = index < 0
        self._load_current_messages()
        self._refresh_filtered()
        return index

    def _new_codex_session(self):
        if (self.active_run is not None and
                not self.active_run.get("finished", False)):
            self.show_toast("Codex 正在运行，请先停止或等待完成")
            return
        self.new_session = True
        self.current = -1
        self.current_session = None
        self._reset_history()
        self.messages = []
        self.pending_text = ""
        self.live_items = []
        self.run_status_text = ""
        self.run_status_detail = ""
        self.hover = ""
        self._clear_composer()
        self.chat_list.selected = -1
        self.chat_list.notify()
        size = self.design_client_size()
        self._sync_chat_preview(size[0], size[1], True)
        self.win.invalidate()
        self.show_toast("已新建会话")

    def _update_session_from_text(self, text):
        if self.current_session is None:
            return
        preview = codex_data.collapse_text(text, 120)
        self.current_session["preview"] = preview
        title = self.current_session.get("title", "")
        if title == "" or title == "Codex 会话":
            self.current_session["title"] = codex_data.collapse_text(text, 38)

    def _scale_controls(self):
        self.chat_list.x = _px(60)
        self.chat_list.y = _px(80)
        self.chat_list.width = _px(self._sidebar_value())
        self.chat_list.row_height = _px(56)
        self.chat_list.pad_x = _px(0)

        self.file_tree.x = _px(60)
        self.file_tree.y = _px(80)
        self.file_tree.width = _px(self._sidebar_value())
        self.file_tree.row_height = _px(22)
        self.file_tree.row_gap = 0
        self.file_tree.pad_x = _px(8)
        self.file_tree.indent = _px(8)
        self.file_tree.font_size = _px(13)
        self.file_tree.chevron_size = _px(16)
        self.file_tree.vector_chevrons = True

        self.project_switch.x = _px(182)
        self.project_switch.y = _px(40)
        self.project_switch.width = _px(88)
        self.project_switch.height = _px(32)
        self.project_switch.font_size = _px(12)
        self.project_switch.icon_size = _px(10)
        self.project_add.x = _px(276)
        self.project_add.y = _px(40)
        self.project_add.width = _px(32)
        self.project_add.height = _px(32)
        self.project_add.icon_size = _px(20)

        self.search_input.x = _px(100)
        self.search_input.y = _px(43)
        self.search_input.width = _px(162)
        self.search_input.height = _px(26)
        self.search_input.font_size = _px(12)

        self.composer_input.x = _px(self._content_x())
        self.composer_input.height = _px(113)
        self.composer_input.font_size = _px(14)

        self.sidebar_drag.x = 0
        self.sidebar_drag.y = _px(32)
        self.sidebar_drag.width = _px(60)

        nav = (
            (self.nav_file, 6, 40, 48, 48, 30),
            (self.nav_chat, 6, 96, 48, 48, 30),
            (self.nav_git, 6, 152, 48, 48, 28),
        )
        for control, x, y, w, h, icon_size in nav:
            control.x = _px(x)
            control.y = _px(y)
            control.width = _px(w)
            control.height = _px(h)
            control.icon_size = _px(icon_size)

        self.nav_settings.x = _px(6)
        self.nav_settings.y = _px(WINDOW_H - 56)
        self.nav_settings.width = _px(48)
        self.nav_settings.height = _px(48)
        self.nav_settings.icon_size = _px(20)

        self.icon_search.x = _px(82)
        self.icon_search.y = _px(47)
        self.icon_search.width = _px(18)
        self.icon_search.height = _px(18)

        self.icon_plus.x = _px(280)
        self.icon_plus.y = _px(46)
        self.icon_plus.width = _px(22)
        self.icon_plus.height = _px(22)

        self.tool_mic.x = _px(WINDOW_W - 242)
        self.tool_mic.width = _px(16)
        self.tool_mic.height = _px(20)

        self.title_bar.height = _px(32)
        if self.title_logo is not None:
            self.title_logo.x = _px(14)
            self.title_logo.y = _px(6)
            self.title_logo.width = _px(20)
            self.title_logo.height = _px(20)
        for control, w in ((self.title_min, 44), (self.title_max, 44),
                           (self.title_close, 46)):
            control.y = 0
            control.width = _px(w)
            control.height = _px(32)

        for control in self.model_inputs:
            control.font_size = _px(13)

        size = self.design_client_size()
        self._sync_code_editor(size[0], size[1])
        self._sync_model_inputs(size[0], size[1])

    def _load_highlight_config(self):
        theme = _load_theme_config()
        self.editor_theme = theme
        self.editor_background = "#FFFFFF"
        colors = {}
        theme_colors = theme.get("colors", None)
        if isinstance(theme_colors, dict):
            for key in theme_colors:
                value = theme_colors[key]
                if key == "editor_background":
                    self.editor_background = value
                else:
                    colors[key] = value
        if not isinstance(colors.get("gutter", None), str):
            colors["gutter"] = self.editor_background
        self.code_editor.highlight_colors = colors
        self.chat_preview.highlight_colors = colors
        languages = theme.get("languages", None)
        if isinstance(languages, dict):
            for name in languages:
                rules = languages[name]
                if isinstance(rules, dict):
                    rules = _theme_language_config(rules)
                    self.code_editor.set_highlight(name, rules)

    def _sync_code_editor(self, width, height):
        node = self.current_file
        geo = _file_preview_geometry(width, height, self._sidebar_value())
        try:
            audio_player = self.audio_player
        except Exception:
            audio_player = None
        state = None
        view = ""
        if self.nav_mode in ["files", "git"] and node is not None and not node["dir"]:
            state = _file_preview_state(node, self.file_mode, geo)
            view = state["view"]
            svg_photo = (_file_display(node) == "photo" and
                         _file_ext(node.get("name", "")).lower() == "svg" and
                         not node.get("deleted", False))
            media_view = view in ["audio", "image", "video"]
            ready = svg_photo or media_view or (
                view != "prompt" and node.get(view) is not None)
        else:
            ready = False
        if not ready:
            self._hide_svg_preview()
            self._hide_image_preview()
            self.code_editor.visible = False
            self.diff_view.visible = False
            self.md_view.visible = False
            if audio_player is not None:
                audio_player.visible = False
            return

        # 图片 / 视频 / 音频统一在右侧编辑区预览，不再使用全屏弹窗。
        if view in ["audio", "image", "video"]:
            self._hide_svg_preview()
            self.code_editor.visible = False
            self.diff_view.visible = False
            self.md_view.visible = False
            if view == "audio":
                self._hide_image_preview()
                if audio_player is not None:
                    audio_player.visible = self.nav_mode in ["files", "git"]
                    audio_player.x = _px(geo["x"] + 36)
                    audio_player.y = _px(state["view_top"] + 30)
                    audio_player.width = _px(max(320, geo["w"] - 72))
                    audio_player.height = _px(220)
                    audio_player.title = str(node.get("name", "音频文件"))
                    is_pcm = _file_ext(node.get("name", "")).lower() == "pcm"
                    pcm_channels = int(node.get("pcm_channels", 1))
                    pcm_rate = int(node.get("pcm_sample_rate", 16000))
                    wave_key = (str(pcm_channels) + ":" + str(pcm_rate)
                                if is_pcm else "")
                    audio_player.pcm_mode = is_pcm
                    if is_pcm:
                        audio_player.pcm_channels = pcm_channels
                        audio_player.pcm_sample_rate = pcm_rate
                        audio_player.channels = pcm_channels
                        audio_player.sample_rate = pcm_rate
                    play_path = node.get("play_path", "") if is_pcm else node.get("path", "")
                    audio_player.source = play_path
                    wave_data = node.get("wave_data", None)
                    if wave_data is not None:
                        audio_player.wave_failed = False
                        audio_player.peaks = wave_data[0]
                        audio_player.duration = int(wave_data[1])
                        audio_player.channels = int(wave_data[2])
                        audio_player.sample_rate = int(wave_data[3])
                    elif node.get("wave_failed", False):
                        audio_player.wave_failed = True
                    elif (node.get("wave_generation", -1) != node.get("generation", 0)
                          or node.get("wave_key", "") != wave_key):
                        node["wave_generation"] = node.get("generation", 0)
                        node["wave_key"] = wave_key
                        task = threading.start("_waveform_worker",
                                               node.get("path", ""),
                                               node.get("generation", 0),
                                               pcm_channels if is_pcm else 0,
                                               pcm_rate if is_pcm else 0,
                                               wave_key, is_pcm)
                        if task:
                            self._watch_file_task()
            else:
                if audio_player is not None:
                    try:
                        audio_player.stop()
                    except Exception:
                        pass
                    audio_player.visible = False
                self._show_image_preview(node["path"], geo, state,
                                         view == "video")
            return

        self._hide_image_preview()
        # 正文区域直接铺满右侧内容区，编辑器自身保持透明，不绘制卡片边框。
        self.code_editor.x = _px(geo["x"])
        self.code_editor.y = _px(state["view_top"])
        self.code_editor.width = _px(geo["w"])
        self.code_editor.height = _px(state["view_h"])
        self.code_editor.font_size = _px(14)
        self.code_editor.line_height = 0
        self.code_editor.tab_size = 4
        self.code_editor.pad_x = _px(12)
        self.code_editor.read_only = True

        display = _file_display(node)
        if (display == "photo" and
                _file_ext(node.get("name", "")).lower() == "svg" and
                not node.get("deleted", False)):
            self.diff_view.visible = False
            self.md_view.visible = False
            self.code_editor.visible = False
            if audio_player is not None:
                audio_player.visible = False
            self._hide_image_preview()
            self._show_svg_preview(node["path"], geo, state)
            return
        self._hide_svg_preview()
        self.diff_view.visible = display == "diff"
        self.md_view.visible = display in ["preview", "split"]
        self.code_editor.visible = not self.diff_view.visible and not self.md_view.visible
        if audio_player is not None:
            audio_player.visible = False
        if self.diff_view.visible or self.md_view.visible:
            pane = self.diff_view if self.diff_view.visible else self.md_view
            pane.x = self.code_editor.x
            pane.y = self.code_editor.y
            pane.width = self.code_editor.width
            pane.height = self.code_editor.height
            if self.md_view.visible and pane.mode != display:
                pane.mode = display
            # 单个文件内复用已完成的 Markdown 排版与 Git 差异计算。
            bound = "diff_bound" if self.diff_view.visible else "md_bound"
            if node.get(bound, False):
                return
            pane.font_size = _px(14)
            pane.highlight_colors = self.code_editor.highlight_colors
            if self.diff_view.visible:
                pane.before_title = node.get("left_label", "修改前 (HEAD)")
                pane.after_title = node.get("right_label", "已删除" if node["deleted"] else "修改后 (当前)")
                pane.language = _editor_language(node["name"])
                pane.set_texts(node["git_before"], node["text"], node["ranges"])
            else:
                pane.text = node["git_before"] if node["deleted"] else node["text"]
            node[bound] = True
            return

        if display == "head":
            view = "git_before"
        key = str(node["generation"]) + "|" + view
        if key == self.editor_key:
            return
        self.editor_key = key
        if view == "hex":
            self.code_editor.language = "plaintext"
            self.code_editor.line_numbers = False
            self.code_editor.highlight = False
        else:
            self.code_editor.language = _editor_language(node["name"])
            self.code_editor.line_numbers = True
            self.code_editor.highlight = state["supported"]
        self.code_editor.text = node[view]
        self.code_editor.scroll = 0
        self.code_editor.scroll_x = 0

    def on_file_link(self, url):
        if self.current_file is not None:
            self._open_chat_target(url, os.path.dirname(self.current_file["path"]))

    def _select_file_view(self, mode, width, height):
        node = self.current_file
        if mode not in _file_views(node):
            return
        key = _file_view_key(node.get("name", ""))
        try:
            changed = key != "" and self.file_view_modes.get(key, "") != mode
            if changed:
                self.file_view_modes[key] = mode
                _save_view_modes(self.file_view_modes)
        except Exception:
            pass
        if mode == "photo":
            node["display"] = "photo"
            self._sync_code_editor(width, height)
            self.win.layout()
            self.win.invalidate()
            return
        if mode == "audio":
            node["display"] = "audio"
            self.file_mode = "audio"
            self._sync_code_editor(width, height)
            self.win.layout()
            self.win.invalidate()
            return
        if mode in ["preview", "split"] and not node.get("md_bound", False):
            body = node["git_before"] if node["deleted"] else node["text"]
            if len(body.encode("utf-8")) > MAX_MARKDOWN_PREVIEW or _has_long_line(body):
                self.show_toast("文档过大或单行过长，请使用源码视图")
                return
        node["display"] = mode
        self._sync_code_editor(width, height)
        self.win.layout()
        self.win.invalidate()

    def sync_chrome(self):
        design_w, design_h = self.design_client_px()
        size = self.design_client_size()
        width = size[0]
        height = size[1]

        self.chat_list.x = _px(60)
        self.chat_list.y = _px(80)
        self.chat_list.width = _px(self._sidebar_value())
        list_h = height - 84
        if list_h < 80:
            list_h = 80
        self.chat_list.height = _px(list_h)
        self.file_tree.x = _px(60)
        self.file_tree.y = _px(80)
        self.file_tree.width = _px(self._sidebar_value())
        self.file_tree.height = _px(list_h)
        self.scm.layout(height)
        self.hide_file_tip()

        self.sidebar_drag.height = _px(height - 32)
        # 设置始终固定在左侧栏左下角，不随标题栏按钮一起移动。
        self.nav_settings.x = _px(6)
        self.nav_settings.y = _px(max(40, design_h - 56))
        self.nav_settings.width = _px(48)
        self.nav_settings.height = _px(48)

        self.title_min.x = design_w - _px(134)
        self.title_max.x = design_w - _px(90)
        self.title_close.x = design_w - _px(46)

        self.icon_chat_menu.x = _px(width - 62)
        self.icon_chat_menu.y = _px(46)

        content_x = self._content_x()
        input_area = width - 4 - content_x
        box_width = min(CHAT_CONTENT_MAX_WIDTH, max(200, input_area - 14))
        self.composer_box_width = box_width
        self.composer_box_x = content_x + (input_area - box_width) // 2
        self.composer_input.x = _px(self.composer_box_x)
        self.composer_input.y = _px(_input_top(height))
        self.composer_input.width = _px(max(120, box_width))
        self.composer_input.height = _px(113)

        tool_y = _input_top(height) + 120
        # 麦克风紧贴发送按钮左侧，输入框内不再显示文件夹与喇叭图标。
        self.tool_mic.x = _px(self.composer_box_x + self.composer_box_width - 86)
        self.tool_mic.y = _px(tool_y)
        self.model_popup_view.x = 0
        self.model_popup_view.y = 0
        self.model_popup_view.width = _px(width)
        self.model_popup_view.height = _px(height)
        self.access_popup_view.x = 0
        self.access_popup_view.y = 0
        self.access_popup_view.width = _px(width)
        self.access_popup_view.height = _px(height)

        self._sync_chat_preview(width, height, False)
        self.picture_panel.width = _px(width)
        self.picture_panel.height = _px(height - 32)
        self._sync_code_editor(width, height)
        self.audio_player.invalidate()
        self._sync_model_inputs(width, height)
        self.win.layout()
        self.code_editor.invalidate()
        self.diff_view.invalidate()

    def run(self):
        # 窗口创建前按 96 DPI 测量，实际缩放下的末尾位置要等客户区就绪后再取。
        self.win.create_hidden()
        self.sync_chrome()
        self.chat_preview.scroll = self.chat_preview.max_scroll
        self.win.reveal()
        self.win.show()

    def stamp(self, p, name, x, y):
        sizes = STAMP_SIZES[name]
        p.draw_image(self.icons[name], x, y, sizes[0], sizes[1], 0)

    def list_count(self):
        return len(self.filtered)

    def list_item(self, index):
        if index < 0 or index >= len(self.filtered):
            return -1
        return self.filtered[index]

    def make_list_row(self, index):
        return ui.load("layouts/chat_row")

    def bind_list_row(self, view, index, item):
        data_idx = item
        if data_idx is None or data_idx < 0 or data_idx >= len(self.sessions):
            return
        row = self.sessions[data_idx]
        selected = (data_idx == self.current and not self.new_session)
        if selected:
            view.background = SELECTED_BG
            title_color = SELECTED_TITLE
            sub_color = SELECTED_SUB
        else:
            view.background = "transparent"
            title_color = TEXT_DARK
            sub_color = TEXT_MUTED

        title = view.find("rowTitle")
        if title is not None:
            title.text = row.get("title", "Codex 会话")
            title.foreground = title_color
        preview = view.find("rowPreview")
        if preview is not None:
            preview.visible = True
            preview.text = row.get("preview", "")
            preview.foreground = sub_color
        spin = view.find("rowSpin")
        dot = view.find("rowDot")
        sid = str(row.get("id", ""))
        running_here = (self.active_run is not None and
                        not self.active_run.get("finished", False) and
                        sid != "" and sid == self.running_session_id)
        unread = (not running_here and
                  self.unread_sessions.get(sid, False))
        if spin is not None:
            spin.visible = running_here
            if running_here:
                frames = ["◐", "◓", "◑", "◒"]
                frame = 0
                try:
                    frame = self.status_frame
                except Exception:
                    frame = 0
                if frame < 0 or frame > 3:
                    frame = 0
                spin.text = frames[frame]
        if dot is not None:
            dot.visible = unread

    def on_list_select(self, index):
        if index < 0 or index >= len(self.filtered):
            return
        if (self.active_run is not None and
                not self.active_run.get("finished", False)):
            self.chat_list.selected = -1
            self.chat_list.notify()
            self.show_toast("Codex 正在运行，请先停止或等待完成")
            return
        data_idx = self.filtered[index]
        self.chat_list.selected = -1
        self.current = data_idx
        self.current_session = self.sessions[data_idx]
        sid = str(self.current_session.get("id", ""))
        if sid != "" and self.unread_sessions.get(sid, False):
            self.unread_sessions[sid] = False
        self.new_session = False
        self.pending_text = ""
        self.live_items = []
        self.run_status_text = ""
        self.run_status_detail = ""
        self.hover = ""
        self._clear_composer()
        self._load_current_messages()
        size = self.design_client_size()
        self._sync_chat_preview(size[0], size[1], True)
        self.chat_list.notify()
        self.win.invalidate()

    def _file_tree_statuses(self):
        result = []
        for row in self.file_model.rows:
            result.append(self.file_model.git_kind(row["path"]))
        return result

    def _sync_file_tree(self):
        self.file_tree.items = self.file_model.items
        agentui.set_tree_statuses(self.file_tree, self._file_tree_statuses())

    def _refresh_tree_status(self):
        if self.closing or self.nav_mode != "files" or self.tree_busy or not self.file_model.root:
            return
        task = threading.start("_git_status_worker", self.file_model.root,
                               self.tree_generation)
        if task:
            self.tree_busy = True
            self._watch_file_task()

    def _on_tree_timer(self, ev):
        self.tree_timer = False
        self._refresh_tree_status()

    def _apply_tree_status(self, result):
        if result[1] != self.tree_generation:
            return
        self.tree_busy = False
        if self.closing or self.nav_mode != "files":
            return
        snapshot = result[2]
        if snapshot is None:
            snapshot = [{}, {}, {}]
        if self.file_model.apply_git(snapshot, include_missing=False):
            self._sync_file_tree()
            # TreeView 的 items 更新不会保证回收池中的可见行立即重新绑定。
            # Git 状态变更后主动通知，确保文件和目录颜色马上刷新。
            self.file_tree.notify()
            self.win.layout()
            self.win.invalidate()
        if result[2] is not None and not self.tree_timer:
            self.tree_timer = True
            self.win.after(5000, self._on_tree_timer)

    def _load_file_node(self, node):
        path = node.get("path", "")
        self.file_generation = self.file_generation + 1
        try:
            size = os.path.getsize(path)
        except Exception:
            size = 0
        kind = self.file_model.git_kind(path)
        label = node.get("label", "")
        display_pref = ""
        try:
            display_pref = self.file_view_modes.get(_file_view_key(label), "")
        except Exception:
            display_pref = ""
        media = ("audio" if _file_ext(label) in AUDIO_EXTS
                 else ("video" if _file_ext(label) in VIDEO_EXTS
                       else ("image" if _file_ext(label) in IMAGE_EXTS
                             else "")))
        deleted = kind == "D" and not os.path.isfile(path)
        supported = _is_text_name(label)
        if not supported and media == "" and not deleted:
            if size <= 0:
                supported = True
            else:
                sample = None
                try:
                    sample = fs.read_range(path, 0, min(size, 4096))
                except Exception:
                    sample = None
                if sample is not None and _looks_like_text(sample):
                    supported = True
        return {
            "name": label,
            "path": path,
            "dir": False,
            "size": size,
            "generation": self.file_generation,
            "git_kind": kind,
            "deleted": deleted,
            "supported": supported,
            "display_pref": display_pref,
            "media": media,
        }

    def on_file_tree_select(self, index):
        # 选中状态由 TreeView 自己维护，通知回收行重新绑定后才能立即更新
        # 自定义的深色选中底色和文字颜色。
        self.file_tree.notify()
        node = self.file_model.row(index)
        if node is None:
            return
        if node["dir"]:
            # 目录点击只折叠/展开，不切换右侧编辑器当前内容。
            self.hover = ""
            self.win.invalidate()
            return
        self.open_file(self._load_file_node(node))

    def open_file(self, node):
        self.hide_file_tip()
        self.file_scroll = 0
        old_audio_temp = ""
        if self.current_file is not None:
            old_audio_temp = str(self.current_file.get("play_path", ""))
        self.current_file = node
        if self.current_file.get("media") == "audio":
            self.file_mode = "audio"
        elif self.current_file["supported"]:
            self.file_mode = "text"
            self._start_async_file_read(self.current_file)
        else:
            key = _file_view_key(self.current_file.get("name", ""))
            pref = ""
            try:
                pref = self.file_view_modes.get(key, "")
            except Exception:
                pref = ""
            if pref in ["text", "hex"]:
                self.file_mode = pref
                self._start_async_file_read(self.current_file)
            else:
                self.file_mode = "auto"
        self.editor_key = ""
        self.hover = ""
        size = self.design_client_size()
        self._sync_code_editor(size[0], size[1])
        self.win.layout()
        self.win.invalidate()
        new_audio_temp = str(self.current_file.get("play_path", ""))
        if old_audio_temp and old_audio_temp != new_audio_temp:
            try:
                os.remove(old_audio_temp)
            except Exception:
                pass

    def on_audio_change(self, ev):
        node = self.current_file
        if node is None or node.get("media") != "audio":
            return
        if _file_ext(node.get("name", "")).lower() != "pcm":
            return
        channels = int(self.audio_player.pcm_channels)
        rate = int(self.audio_player.pcm_sample_rate)
        if (int(node.get("pcm_channels", 1)) == channels and
                int(node.get("pcm_sample_rate", 16000)) == rate):
            return
        old_path = str(node.get("play_path", ""))
        node["pcm_channels"] = channels
        node["pcm_sample_rate"] = rate
        node["wave_data"] = None
        node["wave_failed"] = False
        node["play_path"] = ""
        node["wave_generation"] = -1
        node["wave_key"] = ""
        size = self.design_client_size()
        self._sync_code_editor(size[0], size[1])
        self.win.layout()
        self.win.invalidate()
        if old_path:
            try:
                os.remove(old_path)
            except Exception:
                pass

    def on_git_write(self):
        if self.nav_mode == "files":
            self._refresh_tree_status()

    def open_change(self, repo, change, cached):
        if self.nav_mode != "git":
            return
        if change is None:
            self.current_file = None
            self.editor_key = ""
            self.hide_file_tip()
            size = self.design_client_size()
            self._sync_code_editor(size[0], size[1])
            self.win.layout()
            self.win.invalidate()
            return
        path = os.path.join(repo, change["path"])
        node = self._load_file_node({"label": os.path.basename(path), "path": path})
        # 版本管理只读取指定的 Git 版本。无扩展名的文本同样可比较，
        # 二进制和超限文件留在提示页，避免退回磁盘路径而展示错误的版本。
        if node.get("media", "") == "":
            node["supported"] = True
        node["change"] = change
        node["cached"] = cached
        node["deleted"] = change["kind"] == "D"
        node["left_label"] = "暂存区"
        if cached:
            node["left_label"] = "HEAD"
        elif change["kind"] == "!":
            node["left_label"] = "当前分支"
        if not change["base"]:
            node["left_label"] = "新增文件"
        node["right_label"] = "已暂存" if cached else "工作区"
        if node["deleted"]:
            node["right_label"] += " · 已删除"
        if change["original"]:
            node["left_label"] += " · " + change["original"]
        self.open_file(node)

    def _start_async_file_read(self, node):
        mode = self.file_mode
        if mode == "auto" or mode in node or node.get(mode + "_loading", False):
            return
        git_kind = node.get("git_kind", "")
        changed = git_kind in ["M", "A", "D", "R", "U", "!"]
        # 小文件且没有 Git 变更时直接读取，避免线程池在原生窗口刚切换时出现首个结果延迟。
        # 有变更的文件需要查询 Git 差异，放到后台任务避免阻塞界面。
        if "change" not in node and not changed and node.get("size", 0) <= 256 * 1024:
            self._apply_file_read_result(
                _read_file_tree_worker(node["path"], node["generation"], mode,
                                       node["supported"], node["size"]))
            return
        node[mode + "_loading"] = True
        if "change" in node:
            change = node["change"]
            task = threading.start("_read_change_worker", node["path"],
                                   node["generation"], change["base"], change["target"],
                                   node["size"])
        elif changed:
            task = threading.start("_read_file_worker", node["path"],
                                   node["generation"], mode, node["supported"],
                                   node["size"], git_kind)
        else:
            task = threading.start(
                "_read_file_tree_worker", node["path"], node["generation"],
                mode, node["supported"], node["size"])
        if not task:
            node[mode + "_loading"] = False
            return
        self._watch_file_task()

    def _watch_file_task(self):
        self.file_read_inflight = self.file_read_inflight + 1
        if not self.file_read_polling:
            self.file_read_polling = True
            self.win.after(30, self._poll_file_read)

    def _poll_file_read(self, ev):
        while True:
            result = threading.poll()
            if result is None:
                break
            if self.file_read_inflight > 0:
                self.file_read_inflight = self.file_read_inflight - 1
            self._apply_file_read_result(result)
        if self.file_read_inflight > 0:
            self.win.after(60, self._poll_file_read)
        else:
            self.file_read_polling = False

    def _apply_file_read_result(self, result):
        if not isinstance(result, list):
            return
        if len(result) == 3 and result[0] == "tree":
            self._apply_tree_status(result)
            return
        if len(result) == 5 and result[0] == "history":
            self._apply_history_page(result)
            return
        if len(result) == 6 and result[0] == "audio_wave":
            node = self.current_file
            if (node is not None and
                    str(node.get("path", "")) == str(result[2]) and
                    str(node.get("wave_key", "")) == str(result[5])):
                old_path = str(node.get("play_path", ""))
                new_path = str(result[4]) if result[4] is not None else ""
                node["wave_data"] = result[3]
                node["wave_failed"] = result[3] is None
                node["play_path"] = new_path
                size = self.design_client_size()
                self._sync_code_editor(size[0], size[1])
                self.win.layout()
                self.win.invalidate()
                if old_path and old_path != new_path:
                    try:
                        os.remove(old_path)
                    except Exception:
                        pass
            return
        node = self.current_file
        if (len(result) != 6 or result[0] != "file" or node is None or
                node["generation"] != result[1]):
            return
        mode = result[2]
        node[mode + "_loading"] = False
        if result[3] is not None:
            node[mode] = result[3]
            node["git_before"] = result[4]
            node["ranges"] = result[5]
        if self.file_mode != mode or self.nav_mode not in ["files", "git"]:
            return
        size = self.design_client_size()
        self._sync_code_editor(size[0], size[1])
        self.win.layout()
        self.win.invalidate()

    def on_file_tree_expand(self, index):
        added = self.file_model.expand(index)
        if added > 0:
            self._sync_file_tree()
            self.win.layout()
            self.win.invalidate()

    def _refresh_filtered(self):
        items = []
        q = self.query
        for i in range(len(self.sessions)):
            row = self.sessions[i]
            name = str(row.get("title", "")).lower()
            preview = str(row.get("preview", "")).lower()
            if q == "" or q in name or q in preview:
                items.append(i)
        self.filtered = items
        self.chat_list.selected = -1
        self.chat_list.scroll = 0
        self.chat_list.notify()

    def _open_picture(self, source):
        # 点击才解码大图，关闭时释放。滚动中的聊天文档继续只持有小图。
        try:
            picture = _chat_picture(source, 8192)
        except Exception:
            picture = None
        if picture is None:
            self.show_toast("图片已失效或无法预览")
            return
        self.picture_panel.image = picture

    def on_window_key(self, ev):
        if self.access_open and ev[0] == "Escape":
            self._close_access_popup()
        elif self.model_selector_open and ev[0] == "Escape":
            self._close_model_selector()
        elif self.picture_panel.visible and ev[0] == "Escape":
            self.picture_panel.image = None
        elif self.project_menu.visible and ev[0] == "Escape":
            self.close_project_menu(ev)
        elif self.tree_menu.visible and ev[0] == "Escape":
            self.close_tree_menu(ev)
        elif (ev[0] == "Ctrl+V" and self.nav_mode == "chat" and
              self.composer_input.focused):
            folder = os.path.join(self.temp_root, "pasted")
            if not os.path.isdir(folder):
                os.makedirs(folder)
            path = os.path.join(folder,
                                "pasted-" + str(int(time.time() * 1000)) + ".bmp")
            saved = agentui.save_clipboard_image(path)
            if saved is not None and str(saved) != "":
                self._append_composer_paths([str(saved)], "已粘贴图片")

    def _open_chat_target(self, url, folder=""):
        if not url or "\x00" in url or "\r" in url or "\n" in url:
            self.show_toast("链接格式无效")
            return
        lower = url.lower()
        if (lower.startswith("https://") or lower.startswith("http://") or
                lower.startswith("mailto:")):
            target = url
        else:
            if not folder and self.current_session is not None:
                folder = self.current_session.get("cwd", "")
            target = _chat_file_path(url, folder or self._current_project_cwd())
        if not target or not os.filedialog.open_with(target):
            self.show_toast("无法打开链接或文件")

    def on_chat_link(self, event):
        kind, target = event
        if kind == "image":
            self._open_picture(target)
            return
        if kind == "link" or kind == "file":
            self._open_chat_target(target)
            return
        # ChatPreview 已更新展开状态，历史消息刷新后保留阅读位置。
        if kind != "toggle":
            return
        scroll = self.chat_preview.scroll
        size = self.design_client_size()
        self._sync_chat_preview(size[0], size[1], False)
        if self.active_run is None or target is not self.active_run["activity"]:
            self.chat_preview.scroll = min(scroll, self.chat_preview.max_scroll)
        self.win.invalidate()

    def _reset_history(self):
        self.history_generation = self.history_generation + 1
        self.history_before = 0
        self.history_busy = False

    def on_chat_scroll(self, offset):
        if (offset > _px(240) or self.history_before <= 0 or self.history_busy or
                self.nav_mode != "chat" or self.closing or self.current_session is None):
            return
        self.history_busy = True
        path = self.current_session.get("path", "")
        task = threading.start("_history_worker", path,
                               self.history_before, self.history_generation)
        if not task:
            self.history_busy = False
            self.show_toast("无法读取更早的消息")
            return
        # 文件预览和会话加载共用一个线程池，结果统一从同一个队列取走。
        self.file_read_inflight = self.file_read_inflight + 1
        if not self.file_read_polling:
            self.file_read_polling = True
            self.win.after(45, self._poll_file_read)

    def _apply_history_page(self, result):
        if result[1] != self.history_generation or result[2] != self.history_before:
            return
        if self.closing or self.nav_mode != "chat" or result[3] < 0:
            self.history_busy = False
            if result[3] < 0 and not self.closing:
                self.show_toast("读取历史消息失败")
            return
        self.history_before = result[3]
        if result[4]:
            view = self.chat_preview
            # 以当前可见内容距文档末尾的距离为锚点，加载期间继续滚动也不会跳。
            distance = view.max_scroll - view.scroll
            selected = view.selected
            if selected:
                selection = view.selection
                old_size = len(view.plain_text.encode("utf-8"))
            self.messages = result[4] + self.messages
            size = self.design_client_size()
            self._sync_chat_preview(size[0], size[1], False)
            view.scroll = max(0, view.max_scroll - distance)
            if selected:
                shift = len(view.plain_text.encode("utf-8")) - old_size
                view.selection = [selection[0] + shift, selection[1] + shift]
                if view.selected != selected:
                    view.selection = None
            self.win.invalidate()
        self.history_busy = False
        self.on_chat_scroll(self.chat_preview.scroll)

    def _sync_chat_preview(self, width, height, reset):
        view = self.chat_preview
        view.visible = self.nav_mode == "chat"
        if not view.visible:
            return

        content_x = self._content_x()
        w = _px(max(1, width - 4 - content_x))
        h = _px(max(1, _input_top(height) - 80))
        padding = max(_px(18), (w - _px(CHAT_CONTENT_MAX_WIDTH) + 1) // 2)
        self.activity_links = {}
        images = {}
        dpi = 96
        try:
            value = self.win.dpi()
            if value > 0:
                dpi = value
        except Exception:
            dpi = 96
        # 按原生布局的实际物理宽度换算回设计值，避免 DPI 取整造成偏差。
        content_width = ((int(w * dpi / 96) - 2 * int(padding * dpi / 96)) *
                         96.0 / dpi)
        status_text = self.run_status_text
        if (self.active_run is not None and
                not self.active_run.get("finished", False)):
            frames = ["◐", "◓", "◑", "◒"]
            if status_text == "":
                status_text = "正在思考…"
            frame = 0
            try:
                frame = self.status_frame
            except Exception:
                frame = 0
            if frame < 0 or frame > 3:
                frame = 0
            status_text = frames[frame] + "  " + status_text
        document = _chat_parts(self.messages, self.pending_text,
                               self.live_items, status_text,
                               self.run_status_detail, self.active_run,
                               self.activity_links, images, content_width, dpi)
        # 原生预览在替换文档时会重置选区和滚动位置。向上翻阅时保留阅读位置。
        scroll = view.scroll
        follow = reset or not self.chat_document or scroll >= view.max_scroll - 1
        changed = document != self.chat_document
        selected = view.selected if changed and not reset else ""
        if selected != "":
            selection = view.selection
        if reset:
            view.selection = None
        resized = (view.width != w or view.height != h or
                   view.x != _px(content_x))
        if resized:
            # 只收窄正文，预览仍占满聊天区，滚动条保持贴边。
            view.pad_x = padding
            view.x = _px(content_x)
            view.width = w
            view.height = h
        sources = None
        if images != self.chat_image_paths:
            sources, self.chat_thumbnails = _chat_images(images, self.entry_icons, self.chat_thumbnails)
            self.chat_image_paths = images
        agentui.present(view, document if changed else None, self.activity_links, images, sources)
        if changed:
            self.chat_document = document
        if resized:
            self.win.layout()
        if changed or resized or reset:
            view.scroll = view.max_scroll if follow else min(scroll, view.max_scroll)
        if selected != "":
            view.selection = selection
            if view.selected != selected:
                view.selection = None
        # 最近一轮有时只有几行，尚未产生滚动范围时也要补齐首屏。
        if self.history_before and view.scroll <= _px(240):
            self.on_chat_scroll(view.scroll)

    def paint_surface(self, painter):
        p = _ScaledPainter(painter)
        width = p.width()
        height = p.height()
        if width < 140 or height < 220:
            return
        project_name = str(self.project.get("name", ""))
        project_path = str(self.project.get("path", ""))
        title_text = project_name + " — " + project_path
        title_right = width - 134 - 14
        title_w = max(0, title_right - 46)
        if title_w > 0:
            p.text(_fit_text_px(title_text, 13, title_w), 46, 0, title_w, 32,
                   13, "#34363A", "left")
        self.paint_shell(p, width, height)
        self.paint_nav(p, width, height)
        self.paint_header(p, width, height)
        self.paint_list(p, width, height)
        if self.nav_mode == "chat":
            if not self.chat_document:
                content_x = self._content_x()
                p.text("暂无消息，在下方输入内容开始新的 Codex 会话",
                       content_x, 150, width - content_x - 4, 24, 13,
                       TEXT_MUTED, "center")
            self.paint_input(p, width, height)
        elif self.nav_mode in ["files", "git"]:
            self.paint_file_preview(p, width, height)
        else:
            self.paint_settings_page(p, width, height)
        self.paint_toast(p, width, height)

    def paint_shell(self, p, width, height):
        # 顶部、左侧栏和右/下 4px 边缘不铺底色：由 DWM Acrylic 呈现透明模糊。
        right = width - 4
        bottom = height - 4
        panel_w = right - 60
        panel_h = bottom - 32
        if panel_w < 20 or panel_h < 20:
            return

        p.fill_round_rect(60, 32, panel_w, panel_h, 8, PANEL_BG)

        list_w = self._sidebar_value()
        p.fill_round_rect(60, 32, list_w, panel_h, 8, LIST_BG)
        p.fill_rect(68, 32, list_w - 8, panel_h, LIST_BG)

        p.fill_rect(self._splitter_x(), 32, 1, panel_h, DIVIDER)
        if self.hover == "splitter" or self.splitter_drag:
            p.fill_rect(self._splitter_x() - 1, 32, 3, panel_h,
                        "#2E7CF6")

    def paint_nav(self, p, width, height):
        items = _nav_items()
        active = {
            "nav_file": "files",
            "nav_chat": "chat",
            "nav_git": "git",
        }
        for item in items:
            key = item[0]
            if active.get(key) == self.nav_mode:
                paint_nav_glow(p, self.icons.get("nav_glow.png", None),
                               item[1] + item[3] // 2,
                               item[2] + item[4] // 2, 76)
            if self.hover == key and active.get(key) != self.nav_mode:
                p.fill_round_rect(item[1] + 2, item[2] + 2, item[3] - 4,
                                  item[4] - 4, 10, HOVER_BG)
        if self.nav_mode == "model":
            sy = max(40, height - 56)
            paint_nav_glow(p, self.icons.get("nav_glow.png", None),
                           30, sy + 24, 68)

    def _paint_file_views(self, p, width):
        node = self.current_file
        buttons = _file_view_buttons(node, width)
        if not buttons:
            return width - 20
        selected = _file_display(node)
        for mode, x in buttons:
            hovered = self.hover == "file_view_" + mode
            if mode == selected:
                p.fill_round_rect(x, 41, 30, 30, 6, "#DCEBFF")
                p.fill_round_rect(x + 7, 68, 16, 2, 1, PRIMARY)
            elif hovered:
                p.fill_round_rect(x, 41, 30, 30, 6, "#EDF0F5")
            icon_key = "view_" + mode + ".svg"
            if icon_key not in self.icons:
                icon_key = "view_photo.svg"
            p.draw_image(self.icons[icon_key], x + 5, 46, 20, 20, 0)
            if mode == "diff":
                p.fill_rect(x + 11, 52, 8, 2, "#F28B82")
                p.fill_rect(x + 11, 59, 8, 2, "#81C995")
        return buttons[0][1] - 10

    def paint_file_tip(self, painter):
        p = _ScaledPainter(painter)
        w = p.width()
        p.fill_round_rect(2, 5, w - 4, 29, 9, "#160C1424")
        p.fill_round_rect(3, 3, w - 6, 29, 8, "#240C1424")
        p.fill_round_rect(4, 1, w - 8, 29, 7, "#FA242934")
        p.text(self.tip_text, 8, 1, w - 16, 29, 12, "#F7F9FF", "center")

    def hide_file_tip(self):
        self.tip_text = ""
        if self.file_tip.visible:
            self.file_tip.visible = False
            self.win.invalidate()

    def update_file_tip(self, target, x, y, width):
        if not target or not target.startswith("file_view_"):
            self.hide_file_tip()
            return
        mode = target[10:]
        text = FILE_VIEW_LABELS[mode]
        if self.current_file.get("cached", False) and mode == "source":
            text = "暂存区源码"
        if "change" in self.current_file and mode == "head":
            text = self.current_file["left_label"].split(" · ")[0]
        if text != self.tip_text:
            self.hide_file_tip()
            self.tip_text = text
            self.tip_due = time.time() + 0.32
        w = min(240, int(_text_width(text, 12)) + 36)
        self.file_tip.width = _px(w)
        self.file_tip.x = _px(min(width - 10 - w, x - w // 2))
        self.file_tip.y = _px(max(74, y + 18))
        if not self.tip_pending and not self.file_tip.visible:
            self.tip_pending = True
            self.win.after(320, self.show_file_tip)

    def show_file_tip(self, ev):
        self.tip_pending = False
        if not self.tip_text or self.closing:
            return
        delay = int((self.tip_due - time.time()) * 1000)
        if delay > 8:
            self.tip_pending = True
            self.win.after(delay, self.show_file_tip)
            return
        self.file_tip.visible = True
        self.win.layout()
        self.win.invalidate()

    def paint_header(self, p, width, height):
        right = width - 4
        chat_active = self.nav_mode == "chat"
        content_x = self._model_area_x() if self.nav_mode == "model" else self._content_x()
        header_left = content_x + 13
        if chat_active:
            p.fill_round_rect(73, 43, 194, 26, 5, "#F7F7F8")
            p.stroke_round_rect(73, 43, 194, 26, 5, 1, "#DFDFE2")
            if self.hover == "plus":
                p.fill_round_rect(276, 43, 29, 29, 14, HOVER_BG)

        if chat_active:
            if self.new_session or self.current_session is None:
                title = "新会话"
            else:
                title = str(self.current_session.get("title", "Codex 会话"))
            title_w = right - 330 - 300
            if title_w < 120:
                title_w = 120
        elif self.nav_mode == "model":
            title = "设置"
            title_w = right - 330 - 300
            if title_w < 120:
                title_w = 120
        elif self.current_file is not None:
            title = str(self.current_file.get("name", ""))
            if "change" in self.current_file:
                title = self.current_file["change"]["path"]
                title += " · 已暂存" if self.current_file["cached"] else " · 工作区"
            if self.current_file.get("deleted", False):
                title += " · 已删除"
            if ("change" not in self.current_file and self.current_file["supported"] and
                    self.current_file["size"] > MAX_TEXT_PREVIEW):
                title = title + " · 仅预览前 8 MB"
            title_w = max(50, self._paint_file_views(p, width) - 330)
        else:
            title = self.project["name"] + (" · 源代码管理" if self.nav_mode == "git" else " · 文件")
            title_w = right - 330 - 80
            if title_w < 160:
                title_w = 160
        p.text(title, header_left, 44, title_w, 24, 14, TEXT_BODY, "left")

        if self.nav_mode not in ["files", "git", "model", "chat"] and right > 640:
            label = self._model_label()
            label_w = 232
            p.text(label, right - 80 - label_w, 48, label_w, 18, 11,
                   TEXT_MUTED, "right")

        if chat_active and self.hover == "chat_menu":
            p.fill_round_rect(right - 72, 40, 52, 32, 6, HOVER_BG)
        if right > content_x:
            p.fill_rect(content_x, 79, right - content_x, 1, "#F0F0F0")

    def paint_list(self, p, width, height):
        if self.nav_mode == "chat" and len(self.filtered) == 0:
            tip = "没有找到相关聊天" if self.query else "当前项目暂无会话"
            p.text(tip, 60, 150, 256, 24, 13,
                   TEXT_MUTED, "center")
