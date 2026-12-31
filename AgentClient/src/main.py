"""Codev 主窗口：微信风格界面的装配、自绘与交互。

默认客户区为 1360×920，启动时适配屏幕工作区。左侧导航和会话列表
保持原宽度，右侧聊天、文件预览与输入区随窗口伸展。

窗口保留系统边框（四边缩放由系统处理），客户区使用 DWM Acrylic 做内容透明：
顶部、左侧栏以及右/下边缘不铺底色，露出亚克力模糊；内容面板保持不透明。
右上角标题栏按钮使用 AiPy 原生 Button role，图标由系统图标字体提供。
左侧导航与功能图标使用 SVG 矢量图，主题主色为蓝色；会话列表使用 ListView，
文件目录使用 AiPy 原生 TreeView：顶部显示当前项目并提供项目列表，目录节点不显示
文件夹图标，点击目录只折叠/展开；点击文件在右侧直接用铺满预览区的代码编辑器
展示正文，标题右侧可切换版本、差异和 Markdown 预览，不支持的格式提供
“以文本形式打开 / 以十六进制形式打开”；聊天区与文件预览均支持滚轮滚动、
文本选择、Ctrl+C 复制与编辑光标。
"""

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
from src.file_helpers import _history_worker, _preview_text, _git_status_worker, _read_change_worker, _read_file_worker, _read_file_tree_worker, _file_ext, _is_text_name, _looks_like_text, _editor_language, _file_tree_icon, _file_preview_geometry, _hex_dump_model, _has_long_line, _file_views, _file_display, _file_view_buttons, _file_view_at, _file_preview_state, _sanitize_editor_text, _file_notice_buttons
from src.theme import *
from src.theme import _highlight_config_path, _project_settings_path, _project_paths, _load_project_settings, _theme_data_dir, _theme_config_path, _themes_dir, _normalize_theme_colors, _clone_languages, _merge_theme, _read_json_file, _find_theme, _builtin_theme_copy, _build_theme, _load_theme_config, _regex_escape, _as_text_list, _theme_language_config
from src.model_geometry import *
from src.model_geometry import _model_page_geometry, _model_modal_geometry
from src.chat_render import *
from src.chat_render import _has_activity, _activity_icon, _activity_header, _trace_literal, _group_type, _entry, _command_entry, _literal_block, _tool_name, _tool_entry, _thumbnail, _group_parts, _all_same_tool, _activity_parts, _entry_icons, _decode_file_url, _chat_file_path, _chat_picture, _chat_images, _user_attachments, _output_file_path, _assistant_parts, _chat_parts
from src.app_base import AgentClientBase
from src.app_app import AgentClientApp

def main():
    app = AgentClientApp()
    app.run()
    # 窗口关闭后，先等文件读取、Git 查询及历史分页退出，再释放脚本程序。
    threading.waitAll()
