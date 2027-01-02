"""Codev 基础窗口和共享布局行为。"""

import os
import os.filedialog
import os.path
import time

import agentui
import ui

import src.codex_data as codex_data
import src.common as common
import src.model_store as model_store
import src.source_control as source_control
from src.agent.desktop import DesktopAgent
from src.chat_render import _entry_icons
from src.file_helpers import GIT_TREE_COLORS
from src.pages.chat.access_popup import ChatAccessPopup
from src.pages.chat.chat_page import ChatPage
from src.pages.chat.composer import ChatComposer
from src.pages.chat.history import ChatHistory
from src.pages.chat.model_picker import ChatModelPicker
from src.pages.chat.run_status import ChatRunStatus
from src.pages.chat.sessions import ChatSessions
from src.pages.files.file_editor import FileEditor
from src.pages.files.file_io import FileIO
from src.pages.files.file_media import FileMediaPreview
from src.pages.files.file_page import FilePage
from src.pages.files.file_preview import FilePreview
from src.pages.files.file_tips import FileTips
from src.pages.files.file_tree import FileTreePanel
from src.pages.files.tree_actions import TreeActions
from src.pages.git.git_page import GitPage
from src.pages.model.model_actions import ModelActions
from src.pages.model.model_interaction import ModelInteraction
from src.pages.model.model_menu import ModelMenu
from src.pages.model.model_modal import ModelModal
from src.pages.model.model_paint import ModelPaint
from src.pages.model.model_refresh import ModelRefresh
from src.pages.model.model_state import ModelState
from src.pages.model.model_test import ModelTest
from src.pages.model.settings_page import SettingsPage
from src.pages.project.project_drop import ProjectDrop
from src.pages.project.project_menu import ProjectMenu
from src.pages.project.project_state import ProjectState
from src.theme import _load_project_settings, _load_view_modes
from src.ui_controls import DialogPresenter, PopupController, chat_view
from src.ui_utils import paint_nav_glow

ACCESS_LABELS = ["请求批准", "帮我批准", "完全访问权限"]
ACCESS_DESCRIPTIONS = ["编辑外部文件和使用互联网时始终询问",
                       "仅对检测到的风险操作请求批准",
                       "可不受限制地访问互联网和你电脑上的任何文件"]
ACCESS_POLICIES = ["on-request", "on-request", "never"]
ACCESS_REVIEWERS = ["user", "auto_review", "user"]
ACCESS_PERMISSIONS = [":workspace", ":workspace", ":danger-full-access"]
ACCESS_DEFAULT_INDEX = 1


class AgentClientBase(common._AgentClientGeometry):
    def __init__(self):
        self.win = ui.window("Codev")
        self.win.width = common._px(common.WINDOW_W)
        self.win.height = common._px(common.WINDOW_H)
        self.win.min_width = common._px(720)
        self.win.min_height = common._px(500)
        self.win.center_on_screen = True
        self.win.fit_work_area = True
        self.win.background = common.CHROME_BG
        self.win.system_frame = False
        self.win.transparent = True

        self.dialogs = DialogPresenter(self)
        self.popups = PopupController(self)
        self.chat_access = ChatAccessPopup(self)
        self.chat_page = ChatPage(self)
        self.chat_composer = ChatComposer(self)
        self.chat_history = ChatHistory(self)
        self.chat_model_picker = ChatModelPicker(self)
        self.chat_run = ChatRunStatus(self)
        self.chat_sessions = ChatSessions(self)
        self.file_editor = FileEditor(self)
        self.file_io = FileIO(self)
        self.file_media = FileMediaPreview(self)
        self.file_page = FilePage(self)
        self.file_preview = FilePreview(self)
        self.file_tips = FileTips(self)
        self.file_tree_panel = FileTreePanel(self)
        self.tree_actions = TreeActions(self)
        self.git_page = GitPage(self)
        self.model_actions = ModelActions(self)
        self.model_interaction = ModelInteraction(self)
        self.model_menu_actions = ModelMenu(self)
        self.model_dialog = ModelModal(self)
        self.model_paint = ModelPaint(self)
        self.model_refresh = ModelRefresh(self)
        self.model_state = ModelState(self)
        self.model_test = ModelTest(self)
        self.settings_page = SettingsPage(self)
        self.project_drop = ProjectDrop(self)
        self.project_menu_page = ProjectMenu(self)
        self.project_state = ProjectState(self)

        app_icon = ui.icon("images/codev.ico")
        if app_icon is None:
            app_icon = ui.icon("images/app_icon.png")
        if app_icon is not None:
            self.win.icon = app_icon
        self.app_icon = app_icon

        self.icons = {}
        for name in common.ICON_FILES:
            self.icons[name] = ui.icon("images/" + name)

        self.root = ui.load("layouts/main")
        self.win.set_content(self.root)

        self.surface = self.root.find("surface")
        self.chat_list = self.root.find("chatList")
        self.model_pick_list = self.root.find("modelPickList")
        self.file_tree = agentui.file_tree()
        self.file_tree.background = "transparent"
        self.file_tree.border_width = 0
        self.file_tree.min_height = 0
        self.file_tree.row_height = common._px(22)
        self.file_tree.row_gap = 0
        self.file_tree.pad_x = common._px(8)
        self.file_tree.indent = common._px(8)
        self.file_tree.font_size = common._px(13)
        self.file_tree.chevron_size = common._px(16)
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
        self.nav_remote = self.root.find("navRemote")
        self.nav_remote_prompt = self.root.find("navRemotePrompt")
        self.icon_search = self.root.find("iconSearch")
        self.icon_plus = self.root.find("iconPlus")
        self.icon_chat_menu = self.root.find("iconChatMenu")
        self.tool_mic = self.root.find("toolMic")
        self.chat_preview = chat_view()
        self.chat_preview.x = common._px(317)
        self.chat_preview.y = common._px(80)
        self.chat_preview.background = "#FFFFFF"
        self.chat_preview.border_width = 0
        self.chat_preview.font_size = common._px(14)
        self.chat_preview.line_height = common._px(23)
        self.chat_image_paths = {}
        self.chat_thumbnails = {}
        self.entry_icons = _entry_icons()
        self.chat_preview.image_sources = self.entry_icons
        self.chat_preview.pad_y = common._px(18)
        self.chat_preview.selectable = True
        self.chat_preview.selection_color = common.SELECTION_BG
        self.chat_preview.on_link = self.chat_history.on_chat_link
        self.chat_preview.on_scroll = self.chat_history.on_chat_scroll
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
        self.md_view.max_width = common._px(860)
        self.md_view.on_link = self.file_editor.on_file_link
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
        self.audio_player.on_change = self.file_io.on_audio_change
        self.root.add(self.audio_player)
        self.scm = source_control.SourceControl(self, GIT_TREE_COLORS)
        # SVG 预览嵌在编辑区内；提示层要压在它上面，避免黑色标题被图片遮挡。
        self.svg_preview_view = ui.view()
        self.svg_preview_view.visible = False
        self.svg_preview_view.enabled = False
        self.svg_preview_view.background = "transparent"
        self.svg_preview_view.border_width = 0
        self.svg_preview_view.on_paint = self.file_media.paint_svg_preview
        self.root.add(self.svg_preview_view)
        self.svg_preview_icon = None
        self.svg_preview_path = ""
        self.image_preview_view = ui.view()
        self.image_preview_view.visible = False
        self.image_preview_view.enabled = False
        self.image_preview_view.background = "transparent"
        self.image_preview_view.border_width = 0
        self.image_preview_view.on_paint = self.file_media.paint_image_preview
        self.root.add(self.image_preview_view)
        self.image_preview_icon = None
        self.image_preview_path = ""
        self.image_preview_is_video = False
        # 最上层仅负责提示绘制，不拦截编辑器和分栏的鼠标事件。
        self.file_tip = ui.view()
        self.file_tip.visible = False
        self.file_tip.enabled = False
        self.file_tip.background = "transparent"
        self.file_tip.on_paint = self.file_tips.paint_file_tip
        self.file_tip.height = common._px(36)
        self.tip_text = ""
        self.tip_due = 0.0
        self.tip_pending = False
        self.root.add(self.file_tip)
        # 模型切换浮层：需要盖在聊天预览之上，所以做成独立的最上层透明视图。
        self.chat_composer.attachments.mount(self.root)
        self.model_popup_view = ui.view()
        self.model_popup_view.visible = False
        self.model_popup_view.background = "transparent"
        self.model_popup_view.border_width = 0
        self.model_popup_view.blocks_mouse = True
        self.model_popup_view.on_paint = self.chat_model_picker.paint_model_selector_popup
        self.model_popup_view.on_click = self.chat_model_picker.on_model_selector_popup_click
        self.model_popup_view.on_mouse_down = self.chat_model_picker.on_model_selector_popup_down
        self.model_popup_view.on_mouse_up = self.chat_model_picker.on_model_selector_popup_up
        self.model_popup_view.on_mouse_move = self.chat_model_picker.on_model_selector_popup_move
        self.model_popup_view.on_mouse_leave = self.chat_model_picker.on_model_selector_popup_leave
        self.model_popup_view.on_wheel = self.chat_model_picker.scroll_models
        self.root.add(self.model_popup_view)
        self.access_popup_view = ui.view()
        self.access_popup_view.visible = False
        self.access_popup_view.background = "transparent"
        self.access_popup_view.border_width = 0
        self.access_popup_view.blocks_mouse = True
        self.access_popup_view.on_paint = self.chat_access.paint_access_popup
        self.access_popup_view.on_click = self.chat_access.on_access_popup_click
        self.access_popup_view.on_mouse_move = self.chat_access.on_access_popup_move
        self.access_popup_view.on_mouse_leave = self.chat_access.on_access_popup_leave
        self.root.add(self.access_popup_view)
        self.remote_pane = ui.load("layouts/remote_chat")
        self.root.add(self.remote_pane)
        self.devices_pane = ui.load("layouts/remote_devices")
        self.root.add(self.devices_pane)
        self.project_menu = ui.load("layouts/project_menu")
        self.project_search = self.project_menu.find("projectSearch")
        self.project_search.on_input = self.project_menu_page.on_search
        self.project_menu.on_click = self.project_menu_page.close_project_menu
        self.project_popup = self.project_menu.find("projectPopup")
        self.project_list = self.project_menu.find("projectList")
        self.project_list.row_factory = self.project_menu_page.make_project_row
        self.project_list.on_bind = self.project_menu_page.bind_project_row
        self.project_list.on_select = self.project_menu_page.on_project_select
        self.project_list.on_activate = self.project_menu_page.on_project_select
        self.root.add(self.project_menu)
        self.tree_menu = ui.load("layouts/tree_context_menu")
        self.tree_menu.on_click = self.tree_actions.close_tree_menu
        self.tree_menu_target = -1
        self.tree_menu.find("ctxOpen").on_click = self.tree_actions.on_tree_menu_open
        self.tree_menu.find("ctxReveal").on_click = self.tree_actions.on_tree_menu_reveal
        self.tree_menu.find("ctxRename").on_click = self.tree_actions.on_tree_menu_rename
        self.tree_menu.find("ctxDelete").on_click = self.tree_actions.on_tree_menu_delete
        self.root.add(self.tree_menu)
        self.tree_dialog = None
        self.tree_dialog_action = ""
        self.tree_dialog_target = ""
        self.tree_dialog_input = None
        self.picture_panel = agentui.picture_panel(self.chat_preview)
        self.picture_panel.y = common._px(32)
        self.root.add(self.picture_panel)
        self.model_provider_menu = ui.load("layouts/model_provider_menu")
        self.model_provider_menu.on_click = self.model_menu_actions.close_model_provider_menu
        self.model_provider_menu_target = -1
        self.model_provider_menu.find("ctxProviderRefresh").on_click = self.model_menu_actions.on_model_provider_menu_refresh
        self.model_provider_menu.find("ctxProviderEdit").on_click = self.model_menu_actions.on_model_provider_menu_edit
        self.model_provider_menu.find("ctxProviderDelete").on_click = self.model_menu_actions.on_model_provider_menu_delete
        self.root.add(self.model_provider_menu)

        self.model_name_input = self.root.find("modelNameInput")
        self.model_base_input = self.root.find("modelBaseInput")
        self.model_key_input = self.root.find("modelKeyInput")
        self.model_model_id_input = self.root.find("modelModelIdInput")
        self.model_model_name_input = self.root.find("modelModelNameInput")
        self.model_context_input = self.root.find("modelContextInput")
        self.model_inputs = [self.model_name_input, self.model_base_input,
                             self.model_key_input, self.model_model_id_input,
                             self.model_model_name_input,
                             self.model_context_input]
        for control in self.model_inputs:
            control.visible = False

        self.home = os.path.expanduser("~")
        self.codex_home = codex_data.default_codex_home()
        self.temp_root = codex_data.default_temp_dir()
        self.codex = codex_data.CodexClient(self.codex_home, self.temp_root)
        self.agent = DesktopAgent(self)
        self.codex.set_listener(self.agent.on_run)
        self.codex.approval_listener = self.agent.request_approval
        self.codex.cleanup_stale()
        try:
            model_store.migrate_legacy_config()
        except Exception:
            pass
        self.model_store = model_store.load_store()
        try:
            model_store.sync_codex_selection(self.model_store)
        except Exception:
            pass

        try:
            self.all_sessions = self.codex.scan_sessions()
        except Exception:
            self.all_sessions = []
        self.added_paths, last_project = _load_project_settings()
        self.projects = self.project_state._collect_projects()
        if not self.projects:
            self.projects = self.project_state._fallback_projects("")
        self.project_index = max(0, self.project_state._find_project_index(last_project))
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
        self.chat_error_text = ""
        if self.current_session is not None:
            self.chat_sessions._load_current_messages()

        self.nav_mode = "chat"
        # 设置页默认显示模型服务，并记录通用页主题列表的滚动位置。
        self.settings_category = "model"
        self.settings_theme_scroll = 0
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
        self.codex_reconnect_pending = False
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
        self.model_catalog_proc = None
        self.model_catalog_index = {}
        self.model_catalog_loaded = False
        self.model_catalog_attempted = False
        self.model_catalog_saved_targets = {}
        self.model_pick_provider_id = ""
        self.model_pick_models = []
        self.model_pick_checked = []
        self.model_selector_open = False
        self.reason_slider_drag = False
        self.context_slider_drag = False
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
        self.context_values = []
        self.context_labels = []
        self.context_descriptions = []
        self.context_index = 0
        # 对齐 ChatGPT 桌面应用的权限模式：请求批准 / 帮我批准 / 完全访问权限。
        self.access_labels = list(ACCESS_LABELS)
        self.access_descriptions = list(ACCESS_DESCRIPTIONS)
        self.access_policies = list(ACCESS_POLICIES)
        self.access_reviewers = list(ACCESS_REVIEWERS)
        self.access_permissions = list(ACCESS_PERMISSIONS)
        self.access_index = ACCESS_DEFAULT_INDEX
        self.access_open = False
        self.access_hover = -1
        self.unread_sessions = {}
        self.running_session_id = ""
        self.status_frame = 0
        self.status_timer_on = False
        self.model_state._sync_model_selection()
        self.chat_model_picker._sync_reasoning_levels()

        self.chat_list.row_factory = self.chat_sessions.make_list_row
        self.chat_list.count_source = self.chat_sessions.list_count
        self.chat_list.item_source = self.chat_sessions.list_item
        self.chat_list.on_bind = self.chat_sessions.bind_list_row
        self.chat_list.on_select = self.chat_sessions.on_list_select
        self.chat_list.selected = -1

        self.model_pick_list.row_factory = self.model_dialog.make_model_pick_row
        self.model_pick_list.count_source = self.model_dialog.model_pick_count
        self.model_pick_list.item_source = self.model_dialog.model_pick_item
        self.model_pick_list.on_bind = self.model_dialog.bind_model_pick_row
        self.model_pick_list.on_select = self.model_dialog.on_model_pick_select
        self.model_pick_list.on_activate = self.model_dialog.on_model_pick_select
        self.model_pick_list.selected = -1
        self.model_pick_list.visible = False

        self.file_tree.on_select = self.file_tree_panel.on_file_tree_select
        self.file_tree.on_expand = self.file_tree_panel.on_file_tree_expand
        self.file_tree.on_right_click = self.tree_actions.on_tree_right_click
        self.file_tree.dir_suffix = "/"
        # 点击目录行即选中并折叠/展开；点击箭头只折叠/展开，符合资源管理器习惯。
        self.file_tree.toggle_on_press = True
        self.file_tree_panel._sync_file_tree()
        self.file_tree.expanded = False
        self.file_tree.visible = False
        self.project_name.text = self.project["name"]

        self.surface.on_paint = self.paint_surface
        self.surface.on_click = self.on_surface_click
        self.surface.on_right_click = self.model_menu_actions.on_surface_right_click
        self.surface.on_mouse_down = self.on_surface_mouse_down
        self.surface.on_mouse_up = self.on_surface_mouse_up
        self.surface.on_mouse_move = self.on_surface_move
        self.surface.on_mouse_leave = self.on_surface_leave
        self.surface.on_wheel = self.on_any_wheel
        self.surface.hold_gesture = True
        self.root.on_wheel = self.on_any_wheel
        self.search_input.on_input = self.chat_sessions.on_search_input
        self.composer_input.on_input = self.chat_composer.on_composer_input
        self.composer_input.on_submit = self.chat_composer.on_composer_submit
        self.composer_input.multiline = True
        self.composer_input.cue = "输入消息，粘贴图片或拖入文件、文件夹"
        self.nav_chat.on_click = self.on_nav_chat
        self.nav_file.on_click = self.on_nav_file
        self.nav_git.on_click = self.on_nav_git
        self.nav_settings.on_click = self.on_nav_settings
        self.project_switch.on_click = self.project_menu_page.on_project_switch
        self.project_add.on_click = self.project_menu_page.on_project_add
        self.nav_remote.on_click = self.on_nav_devices
        self.nav_remote_prompt.on_click = self.on_nav_devices
        for control in self.model_inputs:
            control.on_submit = self.model_dialog.on_model_input_submit
        self.win.close = self.on_close
        self.win.resize = self.on_resize
        self.win.key = self.on_window_key
        self.win.drop = self.project_drop.on_project_drop

        self.file_editor._load_highlight_config()
        self._scale_controls()
        size = self.design_client_size()
        self.model_dialog._sync_model_inputs(size[0], size[1])

    def _set_sidebar_width(self, width, height):
        minimum = 180
        maximum = min(420, max(minimum, width - 420))
        next_width = common._clamp(int(width), minimum, maximum)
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

    def _scale_controls(self):
        self.chat_list.x = common._px(60)
        self.chat_list.y = common._px(80)
        self.chat_list.width = common._px(self._sidebar_value())
        self.chat_list.row_height = common._px(56)
        self.chat_list.pad_x = common._px(0)

        self.file_tree.x = common._px(60)
        self.file_tree.y = common._px(80)
        self.file_tree.width = common._px(self._sidebar_value())
        self.file_tree.row_height = common._px(22)
        self.file_tree.row_gap = 0
        self.file_tree.pad_x = common._px(8)
        self.file_tree.indent = common._px(8)
        self.file_tree.font_size = common._px(13)
        self.file_tree.chevron_size = common._px(16)
        self.file_tree.vector_chevrons = True

        self.project_switch.x = common._px(182)
        self.project_switch.y = common._px(40)
        self.project_switch.width = common._px(88)
        self.project_switch.height = common._px(32)
        self.project_switch.font_size = common._px(12)
        self.project_switch.icon_size = common._px(10)
        self.project_add.x = common._px(276)
        self.project_add.y = common._px(40)
        self.project_add.width = common._px(32)
        self.project_add.height = common._px(32)
        self.project_add.icon_size = common._px(20)

        self.search_input.x = common._px(100)
        self.search_input.y = common._px(43)
        self.search_input.width = common._px(162)
        self.search_input.height = common._px(26)
        self.search_input.font_size = common._px(12)

        self.composer_input.x = common._px(self._content_x())
        self.composer_input.height = common._px(113)
        self.composer_input.font_size = common._px(14)

        self.sidebar_drag.x = 0
        self.sidebar_drag.y = common._px(32)
        self.sidebar_drag.width = common._px(60)

        nav = (
            (self.nav_file, 6, 40, 48, 48, 30),
            (self.nav_chat, 6, 96, 48, 48, 30),
            (self.nav_git, 6, 152, 48, 48, 28),
            (self.nav_remote, 6, 208, 48, 48, 28),
        )
        for control, x, y, w, h, icon_size in nav:
            control.x = common._px(x)
            control.y = common._px(y)
            control.width = common._px(w)
            control.height = common._px(h)
            control.icon_size = common._px(icon_size)

        # AiPy SVG 图标由前景色统一着色，选中时单独叠加白色终端符号。
        self.nav_remote_prompt.x = common._px(16)
        self.nav_remote_prompt.y = common._px(218)
        self.nav_remote_prompt.width = common._px(28)
        self.nav_remote_prompt.height = common._px(28)

        self.nav_settings.x = common._px(6)
        self.nav_settings.y = common._px(common.WINDOW_H - 56)
        self.nav_settings.width = common._px(48)
        self.nav_settings.height = common._px(48)
        self.nav_settings.icon_size = common._px(28)

        self.icon_search.x = common._px(82)
        self.icon_search.y = common._px(47)
        self.icon_search.width = common._px(18)
        self.icon_search.height = common._px(18)

        self.icon_plus.x = common._px(280)
        self.icon_plus.y = common._px(46)
        self.icon_plus.width = common._px(22)
        self.icon_plus.height = common._px(22)

        self.tool_mic.x = common._px(common.WINDOW_W - 242)
        self.tool_mic.width = common._px(16)
        self.tool_mic.height = common._px(20)

        self.title_bar.height = common._px(32)
        if self.title_logo is not None:
            self.title_logo.x = common._px(14)
            self.title_logo.y = common._px(6)
            self.title_logo.width = common._px(20)
            self.title_logo.height = common._px(20)
        for control, w in ((self.title_min, 44), (self.title_max, 44),
                           (self.title_close, 46)):
            control.y = 0
            control.width = common._px(w)
            control.height = common._px(32)

        for control in self.model_inputs:
            control.font_size = common._px(13)

        size = self.design_client_size()
        self.file_editor._sync_code_editor(size[0], size[1])
        self.model_dialog._sync_model_inputs(size[0], size[1])

    def sync_chrome(self):
        design_w, design_h = self.design_client_px()
        size = self.design_client_size()
        width = size[0]
        height = size[1]

        self.chat_list.x = common._px(60)
        self.chat_list.y = common._px(80)
        self.chat_list.width = common._px(self._sidebar_value())
        list_h = height - 84
        if list_h < 80:
            list_h = 80
        self.chat_list.height = common._px(list_h)
        self.file_tree.x = common._px(60)
        self.file_tree.y = common._px(80)
        self.file_tree.width = common._px(self._sidebar_value())
        self.file_tree.height = common._px(list_h)
        self.scm.layout(height)
        self.file_tips.hide_file_tip()

        self.sidebar_drag.height = common._px(height - 32)
        # 设置始终固定在左侧栏左下角，不随标题栏按钮一起移动。
        self.nav_settings.x = common._px(6)
        self.nav_settings.y = common._px(max(40, design_h - 56))
        self.nav_settings.width = common._px(48)
        self.nav_settings.height = common._px(48)

        self.title_min.x = design_w - common._px(134)
        self.title_max.x = design_w - common._px(90)
        self.title_close.x = design_w - common._px(46)

        self.icon_chat_menu.x = common._px(width - 62)
        self.icon_chat_menu.y = common._px(46)

        content_x = self._content_x()
        input_area = width - 4 - content_x
        box_width = min(common.CHAT_CONTENT_MAX_WIDTH, max(200, input_area - 14))
        self.composer_box_width = box_width
        self.composer_box_x = content_x + (input_area - box_width) // 2
        self.composer_input.x = common._px(self.composer_box_x)
        self.chat_composer.attachments.local_layout(height)
        self.composer_input.width = common._px(max(120, box_width))

        tool_y = common._input_top(height) + 120
        # 麦克风紧贴发送按钮左侧，输入框内不再显示文件夹与喇叭图标。
        self.tool_mic.x = common._px(self.composer_box_x + self.composer_box_width - 86)
        self.tool_mic.y = common._px(tool_y)
        self.model_popup_view.x = 0
        self.model_popup_view.y = 0
        self.model_popup_view.width = common._px(width)
        self.model_popup_view.height = common._px(height)
        self.access_popup_view.x = 0
        self.access_popup_view.y = 0
        self.access_popup_view.width = common._px(width)
        self.access_popup_view.height = common._px(height)

        self.chat_history._sync_chat_preview(width, height, False)
        self.picture_panel.width = common._px(width)
        self.picture_panel.height = common._px(height - 32)
        self.file_editor._sync_code_editor(width, height)
        self.audio_player.invalidate()
        self.model_dialog._sync_model_inputs(width, height)
        self.agent.workspace.remote.layout()
        self.agent.workspace.devices.layout()
        self.project_menu_page.refresh()
        self.win.layout()
        self.code_editor.invalidate()
        self.diff_view.invalidate()

    def run(self):
        # 窗口创建前按 96 DPI 测量，实际缩放下的末尾位置要等客户区就绪后再取。
        self.win.create_hidden()
        agentui.bind_attachment_paste(self.win, self.composer_input, self.remote_pane.find("prompt"))
        self.sync_chrome()
        self.chat_preview.scroll = self.chat_preview.max_scroll
        self.win.reveal()
        self.agent.autostart()
        self.win.show()

    def stamp(self, p, name, x, y):
        sizes = common.STAMP_SIZES[name]
        p.draw_image(self.icons[name], x, y, sizes[0], sizes[1], 0)

    def on_window_key(self, ev):
        if self.model_provider_menu.visible and ev[0] == "Escape":
            self.model_menu_actions.close_model_provider_menu(ev)
        elif self.model_modal != "" and ev[0] == "Escape":
            self.model_dialog._close_model_modal()
            size = self.design_client_size()
            self.model_dialog._sync_model_inputs(size[0], size[1])
            self.win.layout()
            self.win.invalidate()
        elif self.access_open and ev[0] == "Escape":
            self.chat_access._close_access_popup()
        elif self.model_selector_open and ev[0] == "Escape":
            self.chat_model_picker._close_model_selector()
        elif self.picture_panel.visible and ev[0] == "Escape":
            self.picture_panel.image = None
        elif self.project_menu.visible and ev[0] == "Escape":
            self.project_menu_page.close_project_menu(ev)
        elif self.tree_menu.visible and ev[0] == "Escape":
            self.tree_actions.close_tree_menu(ev)
        elif ev[0] == "PasteAttachment":
            if self.nav_mode == "chat" and self.composer_input.focused:
                self.chat_composer.attachments.paste()
            elif self.nav_mode == "remote" and self.remote_pane.find("prompt").focused:
                self.agent.workspace.remote.attachments.paste()

    def paint_surface(self, painter):
        p = common._ScaledPainter(painter)
        width = p.width()
        height = p.height()
        if width < 140 or height < 220:
            return
        title_text = self.agent.workspace.title()
        title_right = width - 134 - 14
        title_w = max(0, title_right - 46)
        if title_w > 0:
            p.text(common._fit_text_px(title_text, 13, title_w), 46, 0, title_w, 32,
                   13, "#34363A", "left")
        self.paint_shell(p, width, height)
        self.paint_nav(p, width, height)
        if self.nav_mode in ["remote", "devices"]:
            self.paint_toast(p, width, height)
            return
        self.paint_header(p, width, height)
        self.chat_sessions.paint_list(p, width, height)
        if self.nav_mode == "chat":
            if not self.chat_document:
                content_x = self._content_x()
                p.text("暂无消息，在下方输入内容开始新的 Codex 会话",
                       content_x, 150, width - content_x - 4, 24, 13,
                       common.TEXT_MUTED, "center")
            self.chat_composer.paint_input(p, width, height)
        elif self.nav_mode in ["files", "git"]:
            self.file_preview.paint_file_preview(p, width, height)
        else:
            self.settings_page.paint_settings_page(p, width, height)
        self.paint_toast(p, width, height)

    def paint_shell(self, p, width, height):
        # 顶部、左侧栏和右/下 4px 边缘不铺底色：由 DWM Acrylic 呈现透明模糊。
        right = width - 4
        bottom = height - 4
        panel_w = right - 60
        panel_h = bottom - 32
        if panel_w < 20 or panel_h < 20:
            return

        p.fill_round_rect(60, 32, panel_w, panel_h, 8, common.PANEL_BG)

        list_w = self._sidebar_value()
        p.fill_round_rect(60, 32, list_w, panel_h, 8, common.LIST_BG)
        p.fill_rect(68, 32, list_w - 8, panel_h, common.LIST_BG)

        p.fill_rect(self._splitter_x(), 32, 1, panel_h, common.DIVIDER)
        if self.hover == "splitter" or self.splitter_drag:
            p.fill_rect(self._splitter_x() - 1, 32, 3, panel_h,
                        "#2E7CF6")

    def paint_nav(self, p, width, height):
        items = common._nav_items()
        active = {
            "nav_file": "files",
            "nav_chat": "chat",
            "nav_git": "git",
            "nav_remote": "devices",
        }
        for item in items:
            key = item[0]
            tab = self.agent.workspace.remote.tab if self.nav_mode == "remote" else self.nav_mode
            if active.get(key) == tab:
                paint_nav_glow(p, self.icons.get("nav_glow.png", None),
                               item[1] + item[3] // 2,
                               item[2] + item[4] // 2, 76)
        if self.nav_mode == "model":
            sy = max(40, height - 56)
            paint_nav_glow(p, self.icons.get("nav_glow.png", None),
                           30, sy + 24, 68)

    def paint_header(self, p, width, height):
        right = width - 4
        chat_active = self.nav_mode == "chat"
        content_x = self._model_area_x() if self.nav_mode == "model" else self._content_x()
        header_left = content_x + 13
        if chat_active:
            p.fill_round_rect(73, 43, 194, 26, 5, "#F7F7F8")
            p.stroke_round_rect(73, 43, 194, 26, 5, 1, "#DFDFE2")
            if self.hover == "plus":
                p.fill_round_rect(276, 43, 29, 29, 14, common.HOVER_BG)

        if chat_active:
            if self.new_session or self.current_session is None:
                title = "新会话"
            else:
                title = str(self.current_session.get("title", "Codex 会话"))
            title_w = right - 330 - 300
            if title_w < 120:
                title_w = 120
        elif self.nav_mode == "model":
            title = self.settings_page.header_title()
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
                    self.current_file["size"] > common.MAX_TEXT_PREVIEW):
                title = title + " · 仅预览前 8 MB"
            title_w = max(50, self.file_page._paint_file_views(p, width) - 330)
        else:
            title = self.project["name"] + (" · 源代码管理" if self.nav_mode == "git" else " · 文件")
            title_w = right - 330 - 80
            if title_w < 160:
                title_w = 160
        p.text(title, header_left, 44, title_w, 24, 14, common.TEXT_BODY, "left")

        if self.nav_mode not in ["files", "git", "model", "chat"] and right > 640:
            label = self.model_state._model_label()
            label_w = 232
            p.text(label, right - 80 - label_w, 48, label_w, 18, 11,
                   common.TEXT_MUTED, "right")

        if chat_active and self.hover == "chat_menu":
            p.fill_round_rect(right - 72, 40, 52, 32, 6, common.HOVER_BG)
        if right > content_x:
            p.fill_rect(content_x, 79, right - content_x, 1, "#F0F0F0")

    def paint_toast(self, p, width, height):
        if self.toast == "":
            return
        content_x = self._model_area_x() if self.nav_mode == "model" else self._content_x()
        tw = min(max(76, int(common._text_width(self.toast, 12) + 28.5)),
                 width - content_x - 40)
        tx = content_x + (width - 4 - content_x - tw) // 2
        # 预览区是独立控件，会遮住底层画布。把提示放在预览区域上方。
        ty = 42 if self.nav_mode in ["chat", "files", "git"] else height - 52
        if ty < 12:
            ty = 12
        p.fill_round_rect(tx, ty, tw, 28, 6, "#E6161616")
        p.text(self.toast, tx, ty, tw, 28, 12, "#FFFFFF", "center")

    def show_toast(self, text):
        self.toast = text
        self.toast_until = time.time() + 1.8
        self.win.after(1850, self.clear_toast)
        self.win.invalidate()

    def clear_toast(self, ev):
        if self.toast == "":
            return
        remain = int((self.toast_until - time.time()) * 1000.0 + 0.5)
        if remain > 10:
            self.win.after(remain, self.clear_toast)
            return
        self.toast = ""
        self.win.invalidate()
