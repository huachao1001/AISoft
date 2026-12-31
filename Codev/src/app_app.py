"""Codev 具体页面和交互行为。"""

import os
import os.path
import os.filedialog
import json
import process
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
from src.file_helpers import _history_worker, _preview_text, _git_status_worker, _read_change_worker, _read_file_worker, _file_ext, _is_text_name, _editor_language, _file_tree_icon, _file_preview_geometry, _hex_dump_model, _has_long_line, _file_views, _file_display, _file_view_buttons, _file_view_at, _file_preview_state, _sanitize_editor_text, _file_notice_buttons, _file_view_key
from src.theme import *
from src.theme import _highlight_config_path, _project_settings_path, _project_paths, _load_project_settings, _theme_data_dir, _theme_config_path, _themes_dir, _normalize_theme_colors, _clone_languages, _merge_theme, _read_json_file, _find_theme, _builtin_theme_copy, _build_theme, _load_theme_config, _regex_escape, _as_text_list, _theme_language_config, _load_view_modes, _save_view_modes
from src.model_geometry import *
from src.model_geometry import _model_page_geometry, _model_modal_geometry
from src.chat_render import *
from src.chat_render import _has_activity, _activity_icon, _activity_header, _trace_literal, _group_type, _entry, _command_entry, _literal_block, _tool_name, _tool_entry, _thumbnail, _group_parts, _all_same_tool, _activity_parts, _entry_icons, _decode_file_url, _chat_file_path, _chat_picture, _chat_images, _user_attachments, _output_file_path, _assistant_parts, _chat_parts

from src.app_base import AgentClientBase

def _curl_executable():
    for directory in os.getenv("PATH", "").split(";"):
        directory = directory.replace('"', "")
        if len(directory) > 2 and directory[1] == ":":
            path = os.path.join(directory, "curl.exe")
            if os.path.isfile(path):
                return path
    fallback = "C:\\Windows\\System32\\curl.exe"
    if os.path.isfile(fallback):
        return fallback
    return ""


class AgentClientApp(AgentClientBase):
    def paint_file_preview(self, p, width, height):
        right = width - 4
        geo = _file_preview_geometry(width, height, self._sidebar_value())
        x = geo["x"]
        w = geo["w"]
        body_y = geo["body_y"]
        body_h = geo["body_h"]
        node = self.current_file
        if node is None or node["dir"]:
            tip = "从左侧选择一个文件查看内容"
            if self.nav_mode == "git":
                tip = "选择左侧的更改以查看差异"
                if not self.scm.repo:
                    tip = "正在读取仓库…" if self.scm.job else "请选择 Git 仓库中的项目"
                elif not self.scm.rows:
                    tip = "没有待暂存的更改"
            p.text(tip, 317,
                   body_y + body_h // 2 - 12,
                   right - 317, 24, 13, TEXT_MUTED, "center")
            return

        state = _file_preview_state(node, self.file_mode, geo)
        view = state["view"]
        # 编辑区直接铺满右侧内容区，无卡片/描边，底色来自当前主题；
        # 不支持格式的提示页固定浅色底，保证深色主题下提示文字可读。
        edit_bg = self.editor_background
        if view == "prompt":
            edit_bg = "#FFFFFF"
        p.fill_rect(x, body_y, w, body_h - 8, edit_bg)
        corner = [5, 3, 2, 2, 1, 1, 1, 0]
        for i in range(8):
            p.fill_rect(x, body_y + body_h - 8 + i, w - corner[i], 1,
                        edit_bg)

        content_y = body_y
        content_bottom = body_y + body_h

        if not state["supported"] and view not in ["audio", "image", "video"]:
            p.fill_rect(x, content_y, w, geo["notice_h"] - 1, "#FFF7E8")
            p.fill_rect(x, content_y + geo["notice_h"] - 1, w, 1,
                        "#F0E0C0")

        if not state["supported"] and view not in ["audio", "image", "video"]:
            ext = _file_ext(node["name"]).upper()
            if ext == "":
                ext = "未知"
            picture = "photo" in _file_views(node)
            label = ("图片（" if picture else "不支持的格式（") + ext + "）· "
            if view == "text":
                label = label + "当前以文本形式打开"
            elif view == "hex":
                label = label + "当前以十六进制形式打开"
            else:
                label += "右上角查看图片" if picture else "请选择打开方式"
            if view != "prompt" and node.get("size", 0) > MAX_HEX_PREVIEW:
                label = label + " · 仅预览前 64 KB"
            label_w = w - 310
            if label_w < 80:
                label_w = 80
            p.text(label, x + 14, content_y + 10, label_w, 20, 12,
                   "#8A5A00", "left")
            buttons = _file_notice_buttons(geo, content_y)
            for b in buttons:
                active = b["key"] == view
                hovered = self.hover == "file_btn_" + b["key"]
                fill = "#FFFFFF"
                ink = "#34363A"
                if active:
                    fill = PRIMARY_HOVER if hovered else PRIMARY
                    ink = "#FFFFFF"
                elif hovered:
                    fill = "#F0F3F8"
                p.fill_round_rect(b["x"], b["y"], b["w"], b["h"], 5, fill)
                if not active:
                    p.stroke_round_rect(b["x"], b["y"], b["w"], b["h"], 5, 1,
                                        "#D8DCE3")
                p.text(b["text"], b["x"], b["y"], b["w"], b["h"], 12, ink,
                       "center")
            if view == "prompt":
                top = state["view_top"]
                mid = top + (content_bottom - top) // 2
                notice = "点击右上角的图片图标查看大图" if picture else "该文件格式不支持直接预览"
                p.text(notice, x + 24, mid - 32, w - 48,
                       24, 14, TEXT_BODY, "center")
                p.text("请选择“以文本形式打开”或“以十六进制形式打开”查看原始内容",
                       x + 24, mid - 2, w - 48, 22, 13, "#6B7280", "center")
        if view not in ["prompt", "audio", "image", "video"] and node.get(view) is None:
            label = "读取文件失败"
            if "change" in node:
                label = "此版本无法对比，可能为二进制文件或超过 8 MB"
            elif node.get("deleted", False):
                label = "文件已删除，无法预览此版本"
            if node.get(view + "_loading", False):
                label = "正在读取文件…"
            p.text(label, x, state["view_top"] + state["view_h"] // 2 - 12,
                   w, 24, 13, TEXT_MUTED, "center")
        # 其余情况由上层透明的 CodeEditor 绘制正文、行号与滚动条。
        return

    def _paint_model_button(self, p, button, hover_key, primary, danger):
        hovered = self.hover == hover_key
        ink = "#34363A"
        fill = "#FFFFFF"
        border = "#D5D9E2"
        if primary:
            fill = PRIMARY_HOVER if hovered else PRIMARY
            ink = "#FFFFFF"
            border = ""
        elif danger:
            fill = "#F4D6D3" if hovered else "#FAE8E6"
            ink = "#B42318"
            border = "#E9C1BD"
        elif hovered:
            fill = "#EAF2FF"
            border = "#B8CFF5"
        p.fill_round_rect(button["x"], button["y"], button["w"],
                          button["h"], 5, fill)
        if border != "":
            p.stroke_round_rect(button["x"], button["y"], button["w"],
                                button["h"], 5, 1, border)
        p.text(button["text"], button["x"], button["y"], button["w"],
               button["h"], 11, ink, "center")

    def paint_model_page(self, p, width, height):
        g = _model_page_geometry(width, height, self._model_area_x())
        providers = self.model_store.get("providers", [])
        p.push_clip(g["x"], 82, g["w"], height - 86)

        p.text("模型服务 (" + str(len(providers)) + ")", g["p_x"],
               g["label_y"], g["col_w"], 18, 13, TEXT_DARK, "left")
        selected_provider = None
        if (self.model_selected_provider >= 0 and
                self.model_selected_provider < len(providers)):
            selected_provider = providers[self.model_selected_provider]
        model_heading = "模型"
        if selected_provider is not None:
            model_heading = "模型 · " + str(
                selected_provider.get("name", selected_provider.get("id", "")))
        p.text(_truncate_text(model_heading, 34), g["m_x"], g["label_y"],
               g["col_w"], 18, 13, TEXT_DARK, "left")

        provider_keys = {}
        for button in g["provider_buttons"]:
            key = button["key"]
            provider_keys[key] = True
            primary = key == "provider_refresh" or key == "provider_add"
            danger = key == "provider_delete"
            self._paint_model_button(p, button, "mbtn_" + key,
                                     primary, danger)
        for button in g["model_buttons"]:
            key = button["key"]
            primary = key == "model_add"
            danger = key == "model_delete"
            self._paint_model_button(p, button, "mbtn_" + key,
                                     primary, danger)

        p.push_clip(g["p_x"], g["list_y"], g["col_w"], g["list_h"])
        if len(providers) == 0:
            p.text("暂无 Provider，可导入 opencode 配置或新增", g["p_x"],
                   g["list_y"] + 26, g["col_w"], 24, 12, TEXT_MUTED,
                   "center")
        current_pid = self.model_store.get("current_provider", "")
        i = 0
        while i < len(providers):
            provider = providers[i]
            row_y = g["list_y"] + i * MODEL_PROVIDER_ROW_H - self.model_provider_scroll
            i = i + 1
            if row_y + MODEL_PROVIDER_ROW_H < g["list_y"]:
                continue
            if row_y > g["list_y"] + g["list_h"]:
                break
            selected = (i - 1) == self.model_selected_provider
            if selected:
                p.fill_round_rect(g["p_x"], row_y + 2, g["col_w"], 44, 6,
                                  "#E2EDFF")
                p.fill_round_rect(g["p_x"] + 1, row_y + 8, 3, 32, 2,
                                  PRIMARY)
            elif provider.get("id", "") == current_pid:
                p.fill_round_rect(g["p_x"], row_y + 2, g["col_w"], 44, 6,
                                  "#F0F3F7")
            name = str(provider.get("name", provider.get("id", "")))
            p.text(_truncate_text(name, 30), g["p_x"] + 10, row_y + 5,
                   g["col_w"] - 52, 18, 13, TEXT_DARK, "left")
            if provider.get("id", "") == current_pid:
                p.text("当前", g["p_x"] + g["col_w"] - 46, row_y + 7,
                       38, 16, 10, PRIMARY, "right")
            base_url = str(provider.get("base_url", ""))
            if base_url == "":
                base_url = "Codex 默认配置"
            p.text(_truncate_text(base_url, 54), g["p_x"] + 10, row_y + 25,
                   g["col_w"] - 20, 16, 11, TEXT_MUTED, "left")
        p.pop_clip()

        models = []
        if selected_provider is not None:
            models = selected_provider.get("models", [])
        p.push_clip(g["m_x"], g["list_y"], g["col_w"], g["list_h"])
        if len(models) == 0:
            p.text("暂无模型，请先新增模型", g["m_x"], g["list_y"] + 26,
                   g["col_w"], 24, 12, TEXT_MUTED, "center")
        current_mid = self.model_store.get("current_model", "")
        i = 0
        while i < len(models):
            model = models[i]
            row_y = g["list_y"] + i * MODEL_MODEL_ROW_H - self.model_model_scroll
            i = i + 1
            if row_y + MODEL_MODEL_ROW_H < g["list_y"]:
                continue
            if row_y > g["list_y"] + g["list_h"]:
                break
            selected = (i - 1) == self.model_selected_model
            is_current = (selected_provider is not None and
                          selected_provider.get("id", "") == current_pid and
                          model.get("id", "") == current_mid)
            if selected:
                p.fill_round_rect(g["m_x"], row_y + 2, g["col_w"], 38, 6,
                                  "#E2EDFF")
                p.fill_round_rect(g["m_x"] + 1, row_y + 8, 3, 26, 2,
                                  PRIMARY)
            elif is_current:
                p.fill_round_rect(g["m_x"], row_y + 2, g["col_w"], 38, 6,
                                  "#F0F3F7")
            name = str(model.get("name", model.get("id", "")))
            p.text(_truncate_text(name, 30), g["m_x"] + 10, row_y + 4,
                   g["col_w"] - 54, 18, 13, TEXT_DARK, "left")
            if is_current:
                p.text("当前", g["m_x"] + g["col_w"] - 46, row_y + 6,
                       38, 16, 10, PRIMARY, "right")
            p.text(_truncate_text(str(model.get("id", "")), 50),
                   g["m_x"] + 10, row_y + 21, g["col_w"] - 20, 16, 11,
                   TEXT_MUTED, "left")
        p.pop_clip()

        current_label = "当前模型：" + self._model_label()
        p.text(_truncate_text(current_label, 56), g["p_x"], g["status_y"],
               g["col_w"], 18, 11, TEXT_MUTED, "left")
        if self.model_refresh_state == "running":
            p.text("正在刷新模型列表…", g["m_x"], g["status_y"],
                   g["col_w"], 18, 11, "#8A5A00", "left")
        elif self.model_test_state == "running":
            p.text("正在测试所选模型连接…", g["m_x"], g["status_y"],
                   g["col_w"], 18, 11, "#8A5A00", "left")
        elif self.model_refresh_state == "error" and self.model_refresh_message != "":
            p.text(_truncate_text(self.model_refresh_message, 64), g["m_x"],
                   g["status_y"], g["col_w"], 18, 11, "#B42318", "left")
        elif self.model_refresh_state == "ok" and self.model_refresh_message != "":
            p.text(_truncate_text(self.model_refresh_message, 64), g["m_x"],
                   g["status_y"], g["col_w"], 18, 11, "#1B7F4B", "left")
        elif self.model_test_message != "":
            color = "#1B7F4B"
            if self.model_test_state == "error":
                color = "#B42318"
            p.text(_truncate_text(self.model_test_message, 64), g["m_x"],
                   g["status_y"], g["col_w"], 18, 11, color, "left")

        if self.model_modal != "":
            self._paint_model_modal(p, width, height)
        p.pop_clip()

    def _paint_model_modal(self, p, width, height):
        kind = self.model_modal
        mg = _model_modal_geometry(width, height, kind, self._model_area_x())
        p.fill_rect(mg["area_x"], mg["area_top"], mg["area_w"],
                    mg["area_h"], "#55000000")
        p.fill_round_rect(mg["card_x"], mg["card_y"], mg["card_w"],
                          mg["card_h"], 10, "#FFFFFF")
        p.stroke_round_rect(mg["card_x"], mg["card_y"], mg["card_w"],
                            mg["card_h"], 10, 1, "#D5D9E2")
        if kind == "provider":
            title = "新增模型服务"
            if self.model_modal_action == "edit":
                title = "编辑模型服务"
        elif kind == "model":
            title = "新增模型"
            if self.model_modal_action == "edit":
                title = "编辑模型"
        elif kind == "confirm_provider":
            title = "删除 Provider"
        else:
            title = "删除模型"
        p.text(title, mg["card_x"] + 24, mg["card_y"] + 16,
               mg["card_w"] - 48, 24, 15, TEXT_DARK, "left")

        if kind == "provider":
            p.text("API 路径", mg["input_x"], mg["input1_y"] - 20,
                   mg["input_w"], 16, 11, TEXT_MUTED, "left")
            key_label = "API Key"
            if self.model_modal_action == "edit":
                key_label = "API Key（留空保留原值）"
            p.text(key_label, mg["input_x"], mg["input2_y"] - 20,
                   mg["input_w"], 16, 11, TEXT_MUTED, "left")
            for y in (mg["input1_y"], mg["input2_y"]):
                p.fill_round_rect(mg["input_x"], y, mg["input_w"], mg["input_h"],
                                  5, "#F4F6F9")
                p.stroke_round_rect(mg["input_x"], y, mg["input_w"],
                                    mg["input_h"], 5, 1, "#D5D9E2")
        elif kind == "model":
            p.text("Model ID", mg["input_x"], mg["input1_y"] - 20,
                   mg["input_w"], 16, 11, TEXT_MUTED, "left")
            p.text("显示名称（可选）", mg["input_x"], mg["input2_y"] - 20,
                   mg["input_w"], 16, 11, TEXT_MUTED, "left")
            for y in (mg["input1_y"], mg["input2_y"]):
                p.fill_round_rect(mg["input_x"], y, mg["input_w"], mg["input_h"],
                                  5, "#F4F6F9")
                p.stroke_round_rect(mg["input_x"], y, mg["input_w"],
                                    mg["input_h"], 5, 1, "#D5D9E2")
        else:
            target = ""
            if kind == "confirm_provider":
                providers = self.model_store.get("providers", [])
                if (self.model_selected_provider >= 0 and
                        self.model_selected_provider < len(providers)):
                    target = str(providers[self.model_selected_provider].get(
                        "name", ""))
                message = ("确认删除模型服务 “" + _truncate_text(target, 24)
                           + "” 及其下所有模型？")
            else:
                providers = self.model_store.get("providers", [])
                if (self.model_selected_provider >= 0 and
                        self.model_selected_provider < len(providers)):
                    models = providers[self.model_selected_provider].get(
                        "models", [])
                    if (self.model_selected_model >= 0 and
                            self.model_selected_model < len(models)):
                        target = str(models[self.model_selected_model].get(
                            "id", ""))
                message = "确认删除模型 “" + _truncate_text(target, 26) + "”？"
            p.text(message, mg["card_x"] + 24, mg["card_y"] + 54,
                   mg["card_w"] - 48, 44, 13, TEXT_BODY, "left")

        if self.model_modal_error != "":
            p.text(_truncate_text(self.model_modal_error, 52),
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
        self._paint_model_button(p, cancel_button, "mbtn_modal_cancel",
                                 False, False)
        self._paint_model_button(
            p, confirm_button, "mbtn_modal_confirm", not mg["confirm"],
            mg["confirm"])

    def _provider_at_selection(self):
        providers = self.model_store.get("providers", [])
        index = self.model_selected_provider
        if index >= 0 and index < len(providers):
            return providers[index]
        return None

    def _model_at_selection(self):
        provider = self._provider_at_selection()
        if provider is None:
            return None
        models = provider.get("models", [])
        index = self.model_selected_model
        if index >= 0 and index < len(models):
            return models[index]
        return None

    def _ensure_model_selection(self):
        providers = self.model_store.get("providers", [])
        if len(providers) == 0:
            self.model_selected_provider = -1
            self.model_selected_model = -1
            return
        pi = self.model_selected_provider
        if pi < 0 or pi >= len(providers):
            pi = 0
        models = providers[pi].get("models", [])
        mi = self.model_selected_model
        if len(models) == 0:
            mi = -1
        elif mi < 0 or mi >= len(models):
            mi = 0
        self.model_selected_provider = pi
        self.model_selected_model = mi

    def _select_provider_index(self, index):
        providers = self.model_store.get("providers", [])
        if index < 0 or index >= len(providers):
            self.model_selected_provider = -1
            self.model_selected_model = -1
            return
        self.model_selected_provider = index
        models = providers[index].get("models", [])
        self.model_selected_model = 0 if len(models) > 0 else -1
        self.model_provider_scroll = 0
        self.model_model_scroll = 0

    def _select_model_by_ids(self, provider_id, model_id):
        pi = model_store.find_provider(self.model_store, provider_id)
        if pi < 0:
            self._ensure_model_selection()
            return
        providers = self.model_store.get("providers", [])
        provider = providers[pi]
        mi = model_store.find_model(provider, model_id)
        self.model_selected_provider = pi
        if mi < 0 and len(provider.get("models", [])) > 0:
            mi = 0
        self.model_selected_model = mi
        self.model_model_scroll = 0

    def _model_page_button_at(self, x, y, width, height):
        g = _model_page_geometry(width, height, self._model_area_x())
        for button in g["provider_buttons"]:
            if _in_rect(x, y, button["x"], button["y"], button["w"],
                        button["h"]):
                return button["key"]
        for button in g["model_buttons"]:
            if _in_rect(x, y, button["x"], button["y"], button["w"],
                        button["h"]):
                return button["key"]
        return ""

    def _model_modal_button_at(self, x, y, width, height):
        mg = _model_modal_geometry(width, height, self.model_modal, self._model_area_x())
        if _in_rect(x, y, mg["cancel_x"], mg["button_y"], mg["button_w"],
                    mg["button_h"]):
            return "modal_cancel"
        if _in_rect(x, y, mg["confirm_x"], mg["button_y"], mg["button_w"],
                    mg["button_h"]):
            return "modal_confirm"
        return ""

    def _sync_model_inputs(self, width, height):
        for control in self.model_inputs:
            control.visible = False
        if self.nav_mode != "model":
            return
        if self.model_modal != "provider" and self.model_modal != "model":
            return
        mg = _model_modal_geometry(width, height, self.model_modal, self._model_area_x())
        positions = []
        if self.model_modal == "provider":
            positions = [
                (self.model_base_input, mg["input1_y"]),
                (self.model_key_input, mg["input2_y"]),
            ]
        else:
            positions = [
                (self.model_model_id_input, mg["input1_y"]),
                (self.model_model_name_input, mg["input2_y"]),
            ]
        for control, y in positions:
            control.x = _px(mg["input_x"] + 8)
            control.y = _px(y)
            control.width = _px(mg["input_w"] - 16)
            control.height = _px(mg["input_h"])
            control.visible = True
            control.font_size = _px(13)
            control.pad_x = 0

    def _open_model_modal(self, kind, action):
        self.model_modal = kind
        self.model_modal_action = action
        self.model_modal_error = ""
        self.model_edit_provider_id = ""
        self.model_edit_model_id = ""
        for control in self.model_inputs:
            control.text = ""
        if kind == "provider":
            self.model_base_input.cue = "https://api.deepseek.com/v1"
            self.model_key_input.cue = "sk-..."
            if action == "edit":
                provider = self._provider_at_selection()
                if provider is None:
                    self._close_model_modal()
                    self.show_toast("请先选择模型服务")
                    return
                self.model_edit_provider_id = provider.get("id", "")
                self.model_base_input.text = str(
                    provider.get("base_url", ""))
                self.model_key_input.cue = "留空保留已保存的 Key"
        elif kind == "model":
            self.model_model_id_input.cue = "例如：gpt-5-codex"
            self.model_model_name_input.cue = "可选，默认同 Model ID"
            if action == "edit":
                model = self._model_at_selection()
                if model is None:
                    self._close_model_modal()
                    self.show_toast("请先选择模型")
                    return
                self.model_edit_model_id = str(model.get("id", ""))
                self.model_model_id_input.text = str(model.get("id", ""))
                self.model_model_name_input.text = str(model.get("name", ""))
        size = self.design_client_size()
        self._sync_model_inputs(size[0], size[1])
        self.win.layout()
        self.win.invalidate()

    def _close_model_modal(self):
        self.model_modal = ""
        self.model_modal_action = ""
        self.model_modal_error = ""
        self.model_edit_provider_id = ""
        self.model_edit_model_id = ""
        self.model_key_input.text = ""
        for control in self.model_inputs:
            control.visible = False
        self.win.invalidate()

    def _save_model_modal(self):
        kind = self.model_modal
        if kind == "provider":
            base = str(self.model_base_input.text).strip()
            key = str(self.model_key_input.text).strip()
            if base == "":
                self.model_modal_error = "请输入 API 路径"
                self.win.invalidate()
                return
            if (not base.startswith("http://") and
                    not base.startswith("https://")):
                self.model_modal_error = "API 路径需以 http:// 或 https:// 开头"
                self.win.invalidate()
                return
            pid = self.model_edit_provider_id
            name = ""
            if pid != "":
                old = self._provider_at_selection()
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
                    self.model_store, name)
            model_store.upsert_provider(self.model_store, pid, name, base,
                                        key)
            self._close_model_modal()
            self._select_provider_index(
                model_store.find_provider(self.model_store, pid))
            self.model_refresh_state = ""
            self.model_refresh_message = ""
            self.show_toast("模型服务已保存，可点击刷新模型")
            return
        if kind == "model":
            provider = self._provider_at_selection()
            if provider is None:
                self.model_modal_error = "请先选择 Provider"
                self.win.invalidate()
                return
            model_id = str(self.model_model_id_input.text).strip()
            model_name = str(self.model_model_name_input.text).strip()
            if model_id == "":
                self.model_modal_error = "请输入 Model ID"
                self.win.invalidate()
                return
            provider_id = provider.get("id", "")
            if (self.model_modal_action == "edit" and
                    self.model_edit_model_id != ""):
                if (model_id != self.model_edit_model_id and
                        model_store.find_model(provider, model_id) >= 0):
                    self.model_modal_error = "Model ID 已存在"
                    self.win.invalidate()
                    return
                if not model_store.update_model(
                        self.model_store, provider_id,
                        self.model_edit_model_id, model_id, model_name):
                    self.model_modal_error = "模型不存在或更新失败"
                    self.win.invalidate()
                    return
            else:
                model_store.upsert_model(self.model_store, provider_id,
                                         model_id, model_name, 200000, 32000)
            self._close_model_modal()
            self._select_model_by_ids(provider_id, model_id)
            self.show_toast("模型已保存")

    def _delete_model_entity(self):
        kind = self.model_modal
        if kind == "confirm_provider":
            provider = self._provider_at_selection()
            if provider is not None:
                pid = provider.get("id", "")
                model_store.delete_provider(self.model_store, pid)
                self._ensure_model_selection()
                self.show_toast("Provider 已删除")
        elif kind == "confirm_model":
            provider = self._provider_at_selection()
            model = self._model_at_selection()
            if provider is not None and model is not None:
                model_store.delete_model(self.model_store, provider.get("id", ""),
                                         model.get("id", ""))
                self._ensure_model_selection()
                self.show_toast("模型已删除")
        self._close_model_modal()

    def _start_model_test(self):
        if (self.model_test_run is not None and
                not self.model_test_run.get("finished", False)):
            self.show_toast("连接测试正在进行")
            return
        provider = self._provider_at_selection()
        model = self._model_at_selection()
        if provider is None or model is None:
            self.show_toast("请先选择 Provider 和模型")
            return
        if str(provider.get("base_url", "")).strip() == "":
            self.show_toast("请先填写 Provider 的 Base URL")
            return
        choice = {
            "provider": provider,
            "model": model,
            "provider_id": provider.get("id", ""),
            "model_id": model.get("id", ""),
        }
        cwd = self._current_project_cwd()
        try:
            run = self.codex.start_run(cwd, "Reply with exactly OK.", "",
                                       choice, "test", "", {})
        except Exception as exc:
            message = model_store.sanitize_text(str(exc), self.model_store)
            self.model_test_state = "error"
            self.model_test_message = "连接失败：" + _truncate_text(message, 100)
            self.win.invalidate()
            return
        if run.get("finished", False):
            message = model_store.sanitize_text(
                run.get("error_text", "") or "无法启动测试", self.model_store)
            self.model_test_state = "error"
            self.model_test_message = "连接失败：" + _truncate_text(message, 100)
            self.win.invalidate()
            return
        self.model_test_run = run
        self.model_test_state = "running"
        self.model_test_message = "正在测试连接…"
        self.model_test_started = time.time()
        self.win.invalidate()

    def _finish_model_test(self, run):
        if run is None or run is not self.model_test_run:
            return
        self.model_test_run = None
        if run.get("cancelled", False):
            self.model_test_state = ""
            self.model_test_message = "测试已停止"
            self.win.invalidate()
            return
        error_text = model_store.sanitize_text(
            run.get("error_text", "") or "", self.model_store)
        warnings = run.get("warnings", [])
        if error_text == "" and run.get("exit_code", 0) != 0 and len(warnings) > 0:
            error_text = model_store.sanitize_text(
                str(warnings[len(warnings) - 1]), self.model_store)
        if error_text == "" and run.get("exit_code", 0) != 0:
            error_text = "Codex CLI 返回退出码 " + str(run.get("exit_code", -1))
        if error_text != "":
            self.model_test_state = "error"
            self.model_test_message = "连接失败：" + _truncate_text(
                codex_data.collapse_text(error_text, 120), 110)
        else:
            answer = ""
            messages = run.get("messages", [])
            if len(messages) > 0:
                answer = model_store.sanitize_text(
                    str(messages[len(messages) - 1]), self.model_store)
            self.model_test_state = "ok"
            self.model_test_message = "连接成功"
            if answer.strip() != "":
                self.model_test_message = (
                    "连接成功：" + _truncate_text(
                        codex_data.collapse_text(answer, 64), 72))
        self.win.invalidate()

    def _launch_model_refresh_url(self):
        if self.model_refresh_index >= len(self.model_refresh_urls):
            self.model_refresh_proc = None
            self.model_refresh_state = "error"
            self.model_refresh_message = self.model_refresh_error
            if self.model_refresh_message == "":
                self.model_refresh_message = "获取模型列表失败"
            self.show_toast(self.model_refresh_message)
            self.win.invalidate()
            return
        url = self.model_refresh_urls[self.model_refresh_index]
        self.model_refresh_output = ""
        self.model_refresh_error = ""
        curl = _curl_executable()
        if curl == "":
            self.model_refresh_proc = None
            if self.model_refresh_index + 1 < len(self.model_refresh_urls):
                self.model_refresh_index = self.model_refresh_index + 1
                self._launch_model_refresh_url()
                return
            self.model_refresh_state = "error"
            self.model_refresh_message = "未找到 curl.exe，无法获取模型列表"
            self.show_toast(self.model_refresh_message)
            self.win.invalidate()
            return
        args = [
            "-sS", "--max-time", "20", "-f",
            "-H", "Authorization: Bearer " + self.model_refresh_key,
            "-H", "Accept: application/json", url,
        ]
        proc = None
        try:
            proc = process.open(curl, args, "", {},
                                self._on_model_refresh_event)
        except Exception as exc:
            proc = None
            self.model_refresh_error = str(exc)
        if proc is None or int(proc.pid()) <= 0:
            reason = self.model_refresh_error
            if proc is not None:
                try:
                    reason = str(proc.error())
                except Exception:
                    reason = self.model_refresh_error
            self.model_refresh_proc = None
            if self.model_refresh_index + 1 < len(self.model_refresh_urls):
                self.model_refresh_index = self.model_refresh_index + 1
                self._launch_model_refresh_url()
                return
            self.model_refresh_state = "error"
            self.model_refresh_message = "无法启动 curl：" + _truncate_text(reason, 48)
            self.show_toast(self.model_refresh_message)
            self.win.invalidate()
            return
        self.model_refresh_proc = proc

    def _start_model_refresh(self):
        if self.model_refresh_state == "running":
            self.show_toast("正在刷新模型列表")
            return
        provider = self._provider_at_selection()
        if provider is None:
            self.show_toast("请先选择或新增模型服务")
            return
        base = str(provider.get("base_url", "")).strip()
        if base == "":
            self.show_toast("请先填写 API 路径")
            return
        urls = model_store.models_url_candidates(base)
        if len(urls) == 0:
            self.show_toast("API 路径无效")
            return
        self.model_refresh_provider_id = str(provider.get("id", ""))
        self.model_refresh_key = str(provider.get("api_key", ""))
        self.model_refresh_urls = urls
        self.model_refresh_index = 0
        self.model_refresh_state = "running"
        self.model_refresh_message = ""
        self.model_refresh_error = ""
        self.win.invalidate()
        self._launch_model_refresh_url()

    def _on_model_refresh_event(self, ev):
        if not isinstance(ev, dict):
            return
        kind = str(ev.get("event", ""))
        if kind == "stdout":
            self.model_refresh_output = self.model_refresh_output + str(
                ev.get("text", ""))
            return
        if kind == "stderr":
            text = str(ev.get("text", "")).strip()
            if text != "":
                self.model_refresh_error = text
            return
        if kind != "exit":
            return
        self.model_refresh_proc = None
        code = 0
        try:
            code = int(ev.get("code", 0))
        except Exception:
            code = 0
        if code == 0:
            models = model_store.parse_models_payload(
                self.model_refresh_output)
            if len(models) > 0:
                pid = self.model_refresh_provider_id
                count = model_store.replace_models(
                    self.model_store, pid, models)
                self._ensure_model_selection()
                self._select_provider_index(
                    model_store.find_provider(self.model_store, pid))
                self.model_refresh_state = "ok"
                self.model_refresh_message = "已刷新 " + str(count) + " 个模型"
                self.show_toast(self.model_refresh_message)
                self.win.invalidate()
                return
            if self.model_refresh_error == "":
                self.model_refresh_error = "模型列表为空或响应无效"
        else:
            if self.model_refresh_error == "":
                self.model_refresh_error = "请求失败（退出码 " + str(code) + "）"
        if self.model_refresh_index + 1 < len(self.model_refresh_urls):
            self.model_refresh_index = self.model_refresh_index + 1
            self._launch_model_refresh_url()
            return
        self.model_refresh_state = "error"
        self.model_refresh_message = "刷新失败：" + _truncate_text(
            self.model_refresh_error, 60)
        self.show_toast(self.model_refresh_message)
        self.win.invalidate()

    def _on_model_page_button(self, key):
        if key == "provider_refresh":
            self._start_model_refresh()
            return
        if key == "import":
            result = model_store.import_opencode(self.model_store)
            message = model_store.sanitize_text(
                result.get("message", "导入完成"), self.model_store)
            self._ensure_model_selection()
            self.win.invalidate()
            self.show_toast(message)
            return
        if key == "provider_add":
            self._open_model_modal("provider", "add")
            return
        if key == "provider_edit":
            if self._provider_at_selection() is None:
                self.show_toast("请先选择 Provider")
                return
            self._open_model_modal("provider", "edit")
            return
        if key == "provider_delete":
            if self._provider_at_selection() is None:
                self.show_toast("请先选择 Provider")
                return
            self.model_modal = "confirm_provider"
            self.model_modal_action = "delete"
            self.model_modal_error = ""
            size = self.design_client_size()
            self._sync_model_inputs(size[0], size[1])
            self.win.invalidate()
            return
        if key == "model_add":
            if self._provider_at_selection() is None:
                self.show_toast("请先选择或新增 Provider")
                return
            self._open_model_modal("model", "add")
            return
        if key == "model_edit":
            if self._model_at_selection() is None:
                self.show_toast("请先选择模型")
                return
            self._open_model_modal("model", "edit")
            return
        if key == "model_delete":
            if self._model_at_selection() is None:
                self.show_toast("请先选择模型")
                return
            self.model_modal = "confirm_model"
            self.model_modal_action = "delete"
            self.model_modal_error = ""
            size = self.design_client_size()
            self._sync_model_inputs(size[0], size[1])
            self.win.invalidate()
            return
        if key == "model_current":
            provider = self._provider_at_selection()
            model = self._model_at_selection()
            if provider is None or model is None:
                self.show_toast("请先选择 Provider 和模型")
                return
            model_store.set_current(self.model_store, provider.get("id", ""),
                                    model.get("id", ""))
            self.show_toast("已设为当前模型")
            self.win.invalidate()
            return
        if key == "model_test":
            self._start_model_test()

    def on_model_input_submit(self, text):
        if self.model_modal == "provider" or self.model_modal == "model":
            self._save_model_modal()

    def paint_input(self, p, width, height):
        ix = self.composer_box_x
        iy = _input_top(height)
        iw = self.composer_box_width
        if iw <= 0:
            iw = min(CHAT_CONTENT_MAX_WIDTH, max(200, width - self._content_x() - 14))
        ih = 152

        for i in range(6, 0, -1):
            top_off = 2
            if i <= 2:
                top_off = 0
            rect_h = ih + i + 2 - top_off
            p.fill_round_rect(ix - i, iy + top_off, iw + i * 2, rect_h,
                              10 + i, "#01000000")

        p.fill_round_rect(ix, iy, iw, ih, 10, CHAT_BG)
        p.stroke_round_rect(ix, iy, iw, ih, 10, 1, "#E0E0E0")

        sx = ix + iw - 60
        tools = _tool_items(iy, sx, ix - 7)
        for item in tools:
            if self.hover == "tool_" + item[0]:
                p.fill_round_rect(item[1] + 4, item[2] + 4, item[3] - 8,
                                  item[4] - 8, 6, HOVER_BG)
        rr = _reasoning_rect(iy, ix, iw)
        ar = _access_rect(iy, ix, iw)
        reason_text = "推理 · " + self.reasoning_labels[self.reasoning_index]
        access_text = "权限 · " + self.access_labels[self.access_index]
        p.fill_round_rect(rr[0], rr[1], rr[2], rr[3], 6,
                          "#E8F0FF" if self.hover == "reasoning" else "#F1F3F7")
        p.text(reason_text, rr[0], rr[1], rr[2], rr[3], 11, "#4B5563", "center")
        p.fill_round_rect(ar[0], ar[1], ar[2], ar[3], 6,
                          "#E8F0FF" if self.hover == "access" else "#F1F3F7")
        p.text(access_text, ar[0], ar[1], ar[2], ar[3], 11, "#4B5563", "center")

        # 输入框下方的当前模型选择条。
        sel = self._model_selector_rect(height)
        if self.hover == "model_selector" or self.model_selector_open:
            p.fill_round_rect(sel[0] - 4, sel[1] - 2, sel[2] + 8,
                              sel[3] + 4, 6, "#F1F5FB")
        model_text = "模型  " + self._model_label()
        p.text(_truncate_text(model_text, 52), sel[0], sel[1],
               sel[2] - 18, sel[3], 12, "#666B73", "left")
        p.text("▾", sel[0] + sel[2] - 18, sel[1], 16, sel[3], 11,
               "#8A8F98", "center")

        by = iy + 116
        running = (self.active_run is not None and
                   not self.active_run.get("finished", False))
        if running:
            bg = "#D9534F"
            if self.hover == "send":
                bg = "#C64541"
            fg = "#FFFFFF"
            label = "停止"
        elif self.composer_active:
            bg = PRIMARY
            if self.hover == "send":
                bg = PRIMARY_HOVER
            fg = "#FFFFFF"
            label = "发送"
        else:
            bg = "#EDEDED"
            if self.hover == "send":
                bg = "#E6E6E6"
            fg = "#A5A5A5"
            label = "发送"
        p.fill_round_rect(sx, by, 48, 27, 4, bg)
        p.text(label, sx + 1, by + 2, 48, 27, 12, fg, "center")

    def paint_toast(self, p, width, height):
        if self.toast == "":
            return
        content_x = self._model_area_x() if self.nav_mode == "model" else self._content_x()
        tw = min(max(76, int(_text_width(self.toast, 12) + 28.5)),
                 width - content_x - 40)
        tx = content_x + (width - 4 - content_x - tw) // 2
        # 预览区是独立控件，会遮住底层画布。把提示放在预览区域上方。
        ty = 42 if self.nav_mode in ["chat", "files", "git"] else height - 52
        if ty < 12:
            ty = 12
        p.fill_round_rect(tx, ty, tw, 28, 6, "#E6161616")
        p.text(self.toast, tx, ty, tw, 28, 12, "#FFFFFF", "center")

    def _hover_target(self, x, y, width, height):
        right = width - 4
        input_top = _input_top(height)

        if self._splitter_hit(x, y, width, height):
            return
        chat_active = self.nav_mode == "chat"

        if self.splitter_drag or self._splitter_hit(x, y, width, height):
            return "splitter"

        if chat_active and _in_rect(x, y, 274, 40, 32, 34):
            return "plus"
        if chat_active and _in_rect(x, y, right - 72, 40, 52, 32):
            return "chat_menu"

        nav = _nav_hit(x, y)
        if nav != "":
            return nav
        if self.nav_mode == "model":
            if self.model_modal != "":
                modal_key = self._model_modal_button_at(x, y, width, height)
                if modal_key != "":
                    return "mbtn_" + modal_key
                return ""
            page_key = self._model_page_button_at(x, y, width, height)
            if page_key != "":
                return "mbtn_" + page_key
            return ""
        if self.nav_mode in ["files", "git"]:
            node = self.current_file
            mode = _file_view_at(node, x, y, width)
            if mode:
                return "file_view_" + mode
            if (node is not None and not node["dir"]
                    and not node["supported"]):
                geo = _file_preview_geometry(width, height, self._sidebar_value())
                content_y = geo["body_y"]
                for b in _file_notice_buttons(geo, content_y):
                    if _in_rect(x, y, b["x"], b["y"], b["w"], b["h"]):
                        return "file_btn_" + b["key"]
            return ""
        if not chat_active:
            return ""

        sx = self.composer_box_x + self.composer_box_width - 60
        if _in_rect(x, y, sx, input_top + 116, 48, 27):
            return "send"

        rr = _reasoning_rect(input_top, self.composer_box_x,
                             self.composer_box_width)
        if _in_rect(x, y, rr[0], rr[1], rr[2], rr[3]):
            return "reasoning"
        ar = _access_rect(input_top, self.composer_box_x,
                          self.composer_box_width)
        if _in_rect(x, y, ar[0], ar[1], ar[2], ar[3]):
            return "access"
        sel = self._model_selector_rect(height)
        if _in_rect(x, y, sel[0], sel[1], sel[2], sel[3]):
            return "model_selector"

        tool = _tool_hit(x, y, input_top, sx, self.composer_box_x - 7)
        if tool != "":
            return "tool_" + tool
        return ""

    def on_surface_move(self, ev):
        pos = self.design_pos(ev)
        size = self.design_client_size()
        if self.splitter_drag:
            self._set_sidebar_width(pos[0] - 60, size[0])
            self.hover = "splitter"
            return
        target = self._hover_target(pos[0], pos[1], size[0], size[1])
        self.update_file_tip(target, pos[0], pos[1], size[0])
        if target != self.hover:
            self.hover = target
            self.win.invalidate()

    def on_surface_leave(self, ev):
        self.hide_file_tip()
        if self.splitter_drag:
            return
        if self.hover != "":
            self.hover = ""
            self.win.invalidate()

    def on_any_wheel(self, ev):
        if self.nav_mode != "model" or self.model_modal != "" or len(ev) < 3:
            return
        delta = ev[0]
        pos = self.design_pos([ev[1], ev[2]])
        x = pos[0]
        y = pos[1]
        size = self.design_client_size()
        width = size[0]
        height = size[1]
        right = width - 4
        area_x = self._model_area_x()
        if x < area_x or x >= right or y < 80 or y >= height - 4:
            return
        if delta == 0:
            return
        step = int(delta * 0.5)
        if delta > 0 and step <= 0:
            step = 1
        if delta < 0 and step >= 0:
            step = -1
        g = _model_page_geometry(width, height, self._model_area_x())
        changed = False
        if x >= g["p_x"] and x < g["p_x"] + g["col_w"]:
            before = self.model_provider_scroll
            providers = self.model_store.get("providers", [])
            max_scroll = len(providers) * MODEL_PROVIDER_ROW_H - g["list_h"]
            if max_scroll < 0:
                max_scroll = 0
            self.model_provider_scroll = _clamp(
                before + step, 0, max_scroll)
            changed = self.model_provider_scroll != before
        elif x >= g["m_x"] and x < g["m_x"] + g["col_w"]:
            provider = self._provider_at_selection()
            count = 0
            if provider is not None:
                count = len(provider.get("models", []))
            max_scroll = count * MODEL_MODEL_ROW_H - g["list_h"]
            if max_scroll < 0:
                max_scroll = 0
            before = self.model_model_scroll
            self.model_model_scroll = _clamp(
                before + step, 0, max_scroll)
            changed = self.model_model_scroll != before
        if changed:
            self.win.invalidate()

    def on_search_input(self, text):
        if text is None:
            text = ""
        self.search_text = text
        self.query = text.strip().lower()
        self._refresh_filtered()
        self.win.invalidate()

    def on_composer_input(self, text):
        if text is None:
            text = ""
        self.composer_text = text
        active = text.strip() != ""
        if active != self.composer_active:
            self.composer_active = active
            self.win.invalidate()

    def _clear_composer(self):
        self.composer_input.text = ""
        self.composer_text = ""
        self.composer_active = False

    def on_composer_submit(self, text):
        if text is None:
            text = ""
        msg = text.strip()
        if msg == "":
            return
        if (self.active_run is not None and
                not self.active_run.get("finished", False)):
            self.show_toast("Codex 正在运行，请点击停止")
            return
        cwd = self._current_project_cwd()
        session_id = ""
        session_provider = ""
        if not self.new_session and self.current_session is not None:
            session_id = str(self.current_session.get("id", ""))
            session_provider = str(
                self.current_session.get("model_provider", ""))
        choice = model_store.current_choice(self.model_store)
        options = {
            "reasoning": self.reasoning_values[self.reasoning_index],
            "approval": self.access_policies[self.access_index],
            "sandbox": self.access_sandboxes[self.access_index],
        }
        try:
            run = self.codex.start_run(cwd, msg, session_id, choice, "run",
                                       session_provider, options)
        except Exception as exc:
            message = model_store.sanitize_text(str(exc), self.model_store)
            self.show_toast("启动失败：" + _truncate_text(message, 60))
            return
        if run.get("finished", False):
            message = model_store.sanitize_text(
                str(run.get("error_text", "") or "无法启动 Codex CLI"),
                self.model_store)
            self.codex.cleanup_run(run)
            self.show_toast("启动失败：" + _truncate_text(message, 60))
            return
        self.active_run = run
        self.pending_text = msg
        self.live_items = []
        self.live_has_activity = False
        self.run_status_text = "正在启动 Codex…"
        self.run_status_detail = ""
        self.status_frame = 0
        self.running_session_id = session_id
        if self.running_session_id == "":
            self.running_session_id = str(run.get("thread_id", ""))
        self._start_status_timer()
        self.chat_list.notify()
        self._clear_composer()
        self.hover = ""
        size = self.design_client_size()
        self._sync_chat_preview(size[0], size[1], True)
        self.win.invalidate()

    def _stop_active_run(self):
        run = self.active_run
        if run is None or run.get("finished", False):
            return
        try:
            self.codex.stop_run(run, False)
        except Exception:
            pass
        self.run_status_text = "正在停止…"
        self.run_status_detail = ""
        size = self.design_client_size()
        self._sync_chat_preview(size[0], size[1], False)
        self.win.invalidate()
        self.show_toast("正在停止 Codex…")

    def _on_codex_run_event(self, run):
        if self.closing or run is None:
            return
        if self.model_test_run is not None and run is self.model_test_run:
            if run.get("finished", False):
                self._finish_model_test(run)
            return
        if run is not self.active_run:
            return
        if run.get("finished", False):
            self._finish_active_run(run)
            return
        self.running_session_id = str(run.get("thread_id", "")) or str(
            run.get("session_id", ""))
        timer_on = False
        try:
            timer_on = self.status_timer_on
        except Exception:
            timer_on = False
        if not timer_on:
            self._start_status_timer()
        if run.get("cancelled", False):
            status_text = "正在停止…"
            status_detail = ""
        else:
            status_text = str(run.get("status_text", "") or "")
            status_detail = str(run.get("status_detail", "") or "")
        live_items = []
        for item in run.get("live_items", []):
            if item.get("kind") == "progress":
                continue
            text = str(item.get("text", ""))
            if text.strip() == "":
                continue
            live_items.append({
                "id": item.get("id", ""),
                "text": text,
                "done": bool(item.get("done", False)),
            })
        # 折叠期间首个可见步骤需要把灰色标题变成链接，之后的增量无需重排。
        has_activity = _has_activity(run["activity"]["steps"])
        changed = (run["activity"].get("expanded", False) or
                   has_activity != self.live_has_activity or
                   status_text != self.run_status_text or
                   status_detail != self.run_status_detail or
                   live_items != self.live_items)
        self.run_status_text = status_text
        self.run_status_detail = status_detail
        self.live_items = live_items
        self.live_has_activity = has_activity
        if changed:
            size = self.design_client_size()
            self._sync_chat_preview(size[0], size[1], False)
            self.win.invalidate()

    def _finish_active_run(self, run):
        if run is None or run is not self.active_run:
            return
        self.active_run = None
        self.live_items = []
        self.run_status_text = ""
        self.run_status_detail = ""
        submitted = self.pending_text
        self.pending_text = ""
        cancelled = run.get("cancelled", False)
        was_new = self.new_session or self.current_session is None
        old_session_id = ""
        if self.current_session is not None and not was_new:
            old_session_id = str(self.current_session.get("id", ""))
        target_id = str(run.get("thread_id", ""))
        if target_id == "":
            target_id = old_session_id
        if target_id != "" and not was_new and target_id != old_session_id:
            self.unread_sessions[target_id] = True
        self.running_session_id = ""
        self.status_timer_on = False
        cwd = str(run.get("cwd", ""))
        self._refresh_sessions(target_id, cwd, was_new)

        error_text = model_store.sanitize_text(
            str(run.get("error_text", "") or ""), self.model_store)
        warnings = run.get("warnings", [])
        if not cancelled and error_text == "" and run.get("exit_code", 0) != 0:
            if len(warnings) > 0:
                error_text = model_store.sanitize_text(
                    str(warnings[len(warnings) - 1]), self.model_store)
            else:
                error_text = "Codex CLI 返回退出码 " + str(
                    run.get("exit_code", -1))
        run_messages = []
        for item in run.get("messages", []):
            cleaned = model_store.sanitize_text(str(item), self.model_store)
            if cleaned.strip() != "":
                run_messages.append(cleaned)

        if was_new and self.current_session is None:
            self.messages = []
        if submitted != "":
            user = None
            for i in range(len(self.messages) - 1, -1, -1):
                if self.messages[i]["role"] == "user":
                    if self.messages[i]["text"].strip() == submitted.strip():
                        user = self.messages[i]
                    break
            if user is None:
                user = {"role": "user", "text": submitted}
                self.messages.append(user)

            # 会话可能还没写完，缺少步骤或耗时时沿用本次实时通知。
            saved = user.get("activity", {})
            current = run["activity"]
            if len(saved.get("steps", [])) == 0:
                saved["steps"] = current["steps"]
            if saved.get("duration_ms") is None:
                saved["duration_ms"] = current.get("duration_ms")
            saved["expanded"] = current.get("expanded", False)
            if saved["expanded"]:
                # 完成时切换到落盘数据，保留实时回复中已经展开的分组。
                for i in range(min(len(saved["steps"]), len(current["steps"]))):
                    source = current["steps"][i]
                    dest = saved["steps"][i]
                    if source["kind"] == dest["kind"]:
                        for key in ["expanded", "command_expanded", "tool_expanded", "output_expanded"]:
                            if source.get(key):
                                dest[key] = True
            user["activity"] = saved

        if cancelled:
            self.show_toast("已停止")
        elif error_text != "":
            self.messages.append({"role": "assistant",
                                  "text": "执行失败：" + error_text})
            self.show_toast("执行失败：" + _truncate_text(
                codex_data.collapse_text(error_text, 80), 60))
        else:
            need_append = len(run_messages) > 0
            if need_append and len(self.messages) > 0:
                last = self.messages[len(self.messages) - 1]
                if last.get("role", "") == "assistant":
                    need_append = False
            if need_append:
                for message in run_messages:
                    self.messages.append({"role": "assistant",
                                          "text": message})
            if len(warnings) > 0:
                warning = model_store.sanitize_text(
                    str(warnings[len(warnings) - 1]), self.model_store)
                self.show_toast(_truncate_text(
                    codex_data.collapse_text(warning, 80), 60))
            else:
                self.show_toast("Codex 已完成")
        if self.current_session is not None:
            self._update_session_from_text(submitted)
        self._refresh_filtered()
        size = self.design_client_size()
        self._sync_chat_preview(size[0], size[1], False)
        self.chat_list.notify()
        self.win.invalidate()

    def on_nav_chat(self, ev):
        self._activate_nav("chat")

    def on_nav_file(self, ev):
        self._activate_nav("files")

    def on_nav_git(self, ev):
        self._activate_nav("git")

    def make_project_row(self, index):
        return ui.load("layouts/project_row")

    def bind_project_row(self, view, index, path):
        current = codex_data.project_key(path) == codex_data.project_key(self.project["path"])
        title = view.find("projectTitle")
        title.text = self.menu_projects[index]["name"]
        title.foreground = PRIMARY_DARK if current else TEXT_DARK
        view.find("projectPath").text = path
        view.find("projectCurrent").visible = current

    def on_project_switch(self, ev):
        if self.nav_mode not in ["files", "git"] or not self.projects:
            return
        if self.project_menu.visible:
            self.close_project_menu(ev)
            return
        # 打开后即使会话刷新、项目重新排序，也按菜单里看到的路径切换。
        self.menu_projects = list(self.projects)
        paths = []
        for project in self.menu_projects:
            paths.append(project["path"])
        self.project_list.height = self.project_list.row_height * min(7, len(paths))
        self.project_popup.height = self.project_list.height + _px(10)
        self.project_list.items = paths
        self.project_list.selected = self.project_index
        self.project_menu.visible = True
        self.win.layout()
        self.win.invalidate()

    def close_project_menu(self, ev):
        self.project_menu.visible = False
        self.win.invalidate()

    def _append_composer_paths(self, paths, prefix=""):
        text = self.composer_input.text
        for path in paths:
            token = str(path)
            if token == "":
                continue
            if " " in token:
                token = '"' + token + '"'
            if text != "" and not text.endswith("\n"):
                text = text + "\n"
            text = text + token
        self.composer_input.text = text
        self.on_composer_input(text)
        if prefix == "":
            prefix = "已添加 " + str(len(paths)) + " 项"
        self.show_toast(prefix)
        self.win.invalidate()

    def on_project_add(self, ev):
        path = os.filedialog.folder("选择项目文件夹", self.project["path"])
        if path:
            self._add_projects([path])

    def on_project_drop(self, paths):
        if self.project_dialog is not None or self.closing:
            return
        if self.nav_mode == "chat" and len(paths) > 0:
            self._append_composer_paths(paths)
            return
        folders = _project_paths(paths, True)
        if not folders:
            return
        self.close_project_menu(None)
        content = ui.load("layouts/project_confirm")
        question = "将这个文件夹添加为新项目并切换过去吗？"
        if len(folders) > 1:
            question = "添加这 " + str(len(folders)) + " 个项目并切换到第一个项目吗？"
        elif self._find_project_index(folders[0]) >= 0:
            question = "该文件夹已在项目列表中，切换到这个项目吗？"
            content.find("confirm").text = "切换项目"
        content.find("question").text = question
        lines = []
        for folder in folders:
            line = ""
            width = 0
            for ch in folder:
                if width + _char_width(ch, 12) > 418:
                    lines.append(line)
                    line = "    "
                    width = 16
                line += ch
                width += _char_width(ch, 12)
            lines.append(line)
        folders_view = content.find("folders")
        folders_view.items = lines
        folders_view.row_height = 40 if len(lines) == 1 else 24
        folders_view.height = folders_view.row_height * min(5, len(lines))
        button_y = 74 + folders_view.height
        content.find("cancel").y = button_y
        content.find("confirm").y = button_y
        content.find("cancel").on_click = self.cancel_project_drop
        content.find("confirm").on_click = self.confirm_project_drop
        dialog = ui.window("添加项目")
        if self.app_icon is not None:
            dialog.icon = self.app_icon
        dialog.owner = self.win
        dialog.width = 520
        dialog.height = button_y + 52
        dialog.center_on_screen = True
        dialog.resizable = False
        dialog.maximizable = False
        dialog.set_content(content)
        dialog.key = self.on_project_dialog_key
        dialog.close = self.cancel_project_drop
        if not dialog.present():
            self.show_toast("无法打开项目确认窗口")
            return
        self.dropped_projects = folders
        self.project_dialog = dialog
        self.win.enabled = False

    def on_project_dialog_key(self, ev):
        if ev[0] == "Escape":
            self.cancel_project_drop(ev)
        elif ev[0] == "Return":
            self.confirm_project_drop(ev)

    def cancel_project_drop(self, ev):
        dialog = self.project_dialog
        if dialog is not None:
            self.project_dialog = None
            self.dropped_projects = []
            self.win.enabled = True
            dialog.close()

    def confirm_project_drop(self, ev):
        folders = self.dropped_projects
        self.cancel_project_drop(ev)
        if folders:
            self._add_projects(folders)

    def _add_projects(self, folders):
        # 对话框打开期间目录可能被移走，不能悄悄改为切换到下一项。
        paths = _project_paths(folders, True)
        if not paths or len(paths) != len(folders):
            self.show_toast("项目目录已不可用")
            return
        if not self._can_switch_project():
            return
        self.added_paths = _project_paths(self.added_paths + paths, False)
        self.projects = self._collect_projects()
        index = self._find_project_index(paths[0])
        if index < 0:
            self.show_toast("项目目录已不可用")
            return
        if self.picture_panel.visible:
            self.picture_panel.image = None
        self._switch_project(index)
        self._activate_nav("files")

    def on_project_select(self, row):
        if not self.project_menu.visible or row < 0 or row >= len(self.menu_projects):
            return
        self.close_project_menu(None)
        path = self.menu_projects[row]["path"]
        index = self._find_project_index(path)
        if index < 0 or not os.path.isdir(path):
            self.show_toast("项目目录已不可用")
            return
        if index != self.project_index and self._can_switch_project():
            self._switch_project(index)

    def _can_switch_project(self):
        if self.scm.busy():
            self.show_toast("请等待当前 Git 操作完成")
            return False
        if self.active_run is not None and not self.active_run.get("finished", False):
            self.show_toast("Codex 正在运行，请先停止或等待完成")
            return False
        return True

    def _switch_project(self, index):
        path = self.projects[index]["path"]
        try:
            saved = model_store.write_json_file(_project_settings_path(), {
                "paths": self.added_paths, "current": path})
        except Exception:
            saved = False
        if not saved:
            self.show_toast("无法保存项目设置，本次切换仅在当前窗口生效")
        if codex_data.project_key(self.project["path"]) == codex_data.project_key(path):
            self._apply_project(index)
            return
        # 草稿与原会话一起恢复，避免切换项目后误发送。
        key = codex_data.project_key(self.project["path"])
        session_id = self.current_session["id"] if self.current_session else ""
        self.project_drafts[key] = [session_id, self.composer_input.text]
        self._apply_project(index)
        draft = self.project_drafts.get(codex_data.project_key(path))
        self._load_project_sessions(draft[0] if draft else "", draft is not None and not draft[0])
        self._clear_composer()
        if draft and draft[1] and (not draft[0] or self._find_session_index(draft[0]) >= 0):
            self.composer_input.text = draft[1]
            self.on_composer_input(draft[1])
        self.pending_text = ""
        self.live_items = []
        self.run_status_text = ""
        self.run_status_detail = ""
        self.chat_preview.text = ""
        self.chat_document = []
        self.win.invalidate()

    def _apply_project(self, index):
        project = self.projects[index]
        same_path = codex_data.project_key(self.project["path"]) == codex_data.project_key(project["path"])
        self.project_index = index
        self.project = project
        self.project_name.text = project["name"]
        if same_path:
            return
        self.tree_generation = self.tree_generation + 1
        self.tree_busy = False
        self.file_model = codex_data.FileTreeModel(project.get("path", ""))
        self.scm.set_project(project["path"])
        self._refresh_tree_status()
        self.current_file = None
        self.file_mode = "auto"
        self.file_scroll = 0
        self.editor_key = ""
        self._sync_file_tree()
        self.file_tree.expanded = False
        self.file_tree.selected = -1
        self.win.layout()
        size = self.design_client_size()
        self._sync_code_editor(size[0], size[1])
        self.win.layout()
        self.win.invalidate()

    def _activate_nav(self, mode):
        if mode not in ["chat", "files", "model", "git"]:
            return
        if self.model_modal != "":
            self._close_model_modal()
        self.hide_file_tip()
        if self.nav_mode != mode:
            if self.nav_mode == "git" or mode == "git":
                self.current_file = None
                self.editor_key = ""
                self.file_tree.selected = -1
            self.nav_mode = mode
            self._close_model_selector()
            if self.search_text != "":
                self.search_input.text = ""
                self.search_text = ""
                self.query = ""
            self._refresh_filtered()
            self.hover = ""
        chat_active = self.nav_mode == "chat"
        file_active = self.nav_mode == "files"
        model_active = self.nav_mode == "model"
        self.chat_list.visible = chat_active
        self.file_tree.visible = file_active
        git_active = self.nav_mode == "git"
        self.nav_git.foreground = NAV_ACTIVE if git_active else NAV_INACTIVE
        self.nav_git.hover_foreground = NAV_ACTIVE_HOVER if git_active else NAV_INACTIVE_HOVER
        self.scm.show(git_active, self.project["path"])
        if file_active:
            self._refresh_tree_status()
        self.project_menu.visible = False
        self.project_info.visible = file_active or git_active
        self.project_switch.visible = file_active or git_active
        self.project_add.visible = file_active or git_active
        self.search_input.visible = chat_active
        self.composer_input.visible = chat_active
        self.icon_search.visible = chat_active
        self.icon_plus.visible = chat_active
        self.icon_chat_menu.visible = chat_active
        self.tool_folder.visible = chat_active
        self.tool_mic.visible = chat_active
        self.tool_voice.visible = chat_active
        self.chat_preview.selection = None
        chat_icon = "nav_chat_fill.svg" if chat_active else "nav_chat.svg"
        file_icon = "nav_file_fill.svg" if file_active else "icon_folder.svg"
        git_icon = "nav_git_fill.svg" if git_active else "nav_git.svg"
        self.nav_chat.icon = self.icons[chat_icon]
        self.nav_file.icon = self.icons[file_icon]
        self.nav_git.icon = self.icons[git_icon]
        self.nav_settings.foreground = NAV_ACTIVE if model_active else NAV_INACTIVE
        self.nav_settings.hover_foreground = (NAV_ACTIVE_HOVER if model_active
                                              else NAV_INACTIVE_HOVER)
        self.nav_chat.foreground = NAV_ACTIVE if chat_active else NAV_INACTIVE
        self.nav_chat.hover_foreground = (NAV_ACTIVE_HOVER if chat_active
                                          else NAV_INACTIVE_HOVER)
        self.nav_file.foreground = NAV_ACTIVE if file_active else NAV_INACTIVE
        self.nav_file.hover_foreground = (NAV_ACTIVE_HOVER if file_active
                                          else NAV_INACTIVE_HOVER)
        size = self.design_client_size()
        self._sync_chat_preview(size[0], size[1], False)
        self._sync_code_editor(size[0], size[1])
        self._sync_model_inputs(size[0], size[1])
        self.win.layout()
        self.win.invalidate()

    def on_nav_settings(self, ev):
        self._activate_nav("model")

    def on_surface_click(self, ev):
        self.hide_file_tip()
        pos = self.design_pos(ev)
        x = pos[0]
        y = pos[1]
        size = self.design_client_size()
        width = size[0]
        height = size[1]
        right = width - 4
        input_top = _input_top(height)

        nav = _nav_hit(x, y)
        if nav != "":
            if nav == "nav_file":
                self._activate_nav("files")
            elif nav == "nav_chat":
                self._activate_nav("chat")
            elif nav == "nav_git":
                self._activate_nav("git")
            return

        if self.nav_mode == "chat":
            if _in_rect(x, y, 274, 40, 32, 34):
                self._new_codex_session()
                return
            if _in_rect(x, y, right - 72, 40, 52, 32):
                self._refresh_sessions("", "", self.new_session)
                size = self.design_client_size()
                self._sync_chat_preview(size[0], size[1], False)
                self.chat_list.notify()
                self.win.invalidate()
                self.show_toast("已刷新会话列表")
                return

        if self.nav_mode == "model":
            if self.model_modal != "":
                key = self._model_modal_button_at(x, y, width, height)
                if key == "modal_cancel":
                    self._close_model_modal()
                    self._sync_model_inputs(width, height)
                    self.win.layout()
                elif key == "modal_confirm":
                    if (self.model_modal == "confirm_provider" or
                            self.model_modal == "confirm_model"):
                        self._delete_model_entity()
                    else:
                        self._save_model_modal()
                    self._sync_model_inputs(width, height)
                    self.win.layout()
                self.win.invalidate()
                return
            key = self._model_page_button_at(x, y, width, height)
            if key != "":
                self._on_model_page_button(key)
                self._sync_model_inputs(width, height)
                self.win.layout()
                self.win.invalidate()
                return
            g = _model_page_geometry(width, height, self._model_area_x())
            if y >= g["list_y"] and y < g["list_y"] + g["list_h"]:
                if x >= g["p_x"] and x < g["p_x"] + g["col_w"]:
                    providers = self.model_store.get("providers", [])
                    index = int((y - g["list_y"] +
                                 self.model_provider_scroll) //
                                MODEL_PROVIDER_ROW_H)
                    if index >= 0 and index < len(providers):
                        self._select_provider_index(index)
                        self.win.invalidate()
                    return
                if x >= g["m_x"] and x < g["m_x"] + g["col_w"]:
                    provider = self._provider_at_selection()
                    if provider is None:
                        return
                    models = provider.get("models", [])
                    index = int((y - g["list_y"] +
                                 self.model_model_scroll) //
                                MODEL_MODEL_ROW_H)
                    if index >= 0 and index < len(models):
                        self.model_selected_model = index
                        self.win.invalidate()
                    return
            return

        if self.nav_mode in ["files", "git"]:
            node = self.current_file
            mode = _file_view_at(node, x, y, width)
            if mode:
                self._select_file_view(mode, width, height)
                return
            if (node is not None and not node["dir"]
                    and not node["supported"]):
                geo = _file_preview_geometry(width, height, self._sidebar_value())
                content_y = geo["body_y"]
                btns = _file_notice_buttons(geo, content_y)
                for b in btns:
                    if _in_rect(x, y, b["x"], b["y"], b["w"], b["h"]):
                        if self.file_mode != b["key"]:
                            key = _file_view_key(node.get("name", ""))
                            if key != "":
                                self.file_view_modes[key] = b["key"]
                                _save_view_modes(self.file_view_modes)
                            self.file_mode = b["key"]
                            self._start_async_file_read(node)
                            self.file_scroll = 0
                            self._sync_code_editor(width, height)
                            self.win.layout()
                            self.win.invalidate()
                        return
            return

        if self.nav_mode != "chat":
            return
        sx = self.composer_box_x + self.composer_box_width - 60
        if _in_rect(x, y, sx, input_top + 116, 48, 27):
            if (self.active_run is not None and
                    not self.active_run.get("finished", False)):
                self._stop_active_run()
            else:
                self.on_composer_submit(self.composer_input.text)
            return

        sel = self._model_selector_rect(height)
        if _in_rect(x, y, sel[0], sel[1], sel[2], sel[3]):
            pi = model_store.find_provider(
                self.model_store, self.model_store.get("current_provider", ""))
            if pi < 0:
                pi = 0
            self.model_popup_provider = pi
            self.model_selector_open = True
            self.model_popup_view.visible = True
            self.model_popup_view.x = 0
            self.model_popup_view.y = 0
            self.model_popup_view.width = _px(width)
            self.model_popup_view.height = _px(height)
            self.win.layout()
            self.win.invalidate()
            return

        rr = _reasoning_rect(input_top, self.composer_box_x,
                             self.composer_box_width)
        if _in_rect(x, y, rr[0], rr[1], rr[2], rr[3]):
            nxt = self.reasoning_index + 1
            if nxt >= len(self.reasoning_labels):
                nxt = 0
            self.reasoning_index = nxt
            self.show_toast("推理难度：" + self.reasoning_labels[self.reasoning_index])
            self.win.invalidate()
            return
        ar = _access_rect(input_top, self.composer_box_x,
                          self.composer_box_width)
        if _in_rect(x, y, ar[0], ar[1], ar[2], ar[3]):
            nxt = self.access_index + 1
            if nxt >= len(self.access_labels):
                nxt = 0
            self.access_index = nxt
            self.show_toast("访问权限：" + self.access_labels[self.access_index])
            self.win.invalidate()
            return

        tool = _tool_hit(x, y, input_top, sx, self.composer_box_x - 7)
        if tool == "folder":
            self.show_toast("拖拽文件或文件夹到输入框即可添加")
        elif tool == "mic":
            self.show_toast("按住说话")
        elif tool == "voice":
            self.show_toast("语音输入")

    def on_close(self, ev):
        if self.closing:
            return
        if self.scm.busy():
            self.show_toast("请等待当前 Git 操作完成")
            return
        self.closing = True
        self.cancel_project_drop(None)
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
        try:
            self.codex.shutdown()
        except Exception:
            pass
        try:
            self.codex.cleanup_stale()
        except Exception:
            pass
        self.win.close()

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

    def on_resize(self, ev):
        self.sync_chrome()
        self.win.invalidate()
