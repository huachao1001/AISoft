"""文件编辑视图、高亮配置与视图模式切换。"""

import os
import os.path
import threading

import src.file_helpers as file_helpers
from src.common import MAX_MARKDOWN_PREVIEW, _px
from src.theme import _load_theme_config, _save_view_modes, _theme_language_config



class FileEditor:
    """文件编辑视图、高亮配置与视图模式切换。"""

    def __init__(self, app):
        self.app = app

    def _load_highlight_config(self):
        theme = _load_theme_config()
        self.app.editor_theme = theme
        self.app.editor_background = "#FFFFFF"
        colors = {}
        theme_colors = theme.get("colors", None)
        if isinstance(theme_colors, dict):
            for key in theme_colors:
                value = theme_colors[key]
                if key == "editor_background":
                    self.app.editor_background = value
                else:
                    colors[key] = value
        if not isinstance(colors.get("gutter", None), str):
            colors["gutter"] = self.app.editor_background
        self.app.code_editor.highlight_colors = colors
        self.app.chat_preview.highlight_colors = colors
        languages = theme.get("languages", None)
        if isinstance(languages, dict):
            for name in languages:
                rules = languages[name]
                if isinstance(rules, dict):
                    rules = _theme_language_config(rules)
                    self.app.code_editor.set_highlight(name, rules)

    def _sync_code_editor(self, width, height):
        node = self.app.current_file
        geo = file_helpers._file_preview_geometry(width, height, self.app._sidebar_value())
        try:
            audio_player = self.app.audio_player
        except Exception:
            audio_player = None
        state = None
        view = ""
        if self.app.nav_mode in ["files", "git"] and node is not None and not node["dir"]:
            state = file_helpers._file_preview_state(node, self.app.file_mode, geo)
            view = state["view"]
            svg_photo = (file_helpers._file_display(node) == "photo" and
                         file_helpers._file_ext(node.get("name", "")).lower() == "svg" and
                         not node.get("deleted", False))
            media_view = view in ["audio", "image", "video"]
            ready = svg_photo or media_view or (
                view != "prompt" and node.get(view) is not None)
        else:
            ready = False
        if not ready:
            self.app.file_media._hide_svg_preview()
            self.app.file_media._hide_image_preview()
            self.app.code_editor.visible = False
            self.app.diff_view.visible = False
            self.app.md_view.visible = False
            if audio_player is not None:
                audio_player.visible = False
            return

        # 图片 / 视频 / 音频统一在右侧编辑区预览，不再使用全屏弹窗。
        if view in ["audio", "image", "video"]:
            self.app.file_media._hide_svg_preview()
            self.app.code_editor.visible = False
            self.app.diff_view.visible = False
            self.app.md_view.visible = False
            if view == "audio":
                self.app.file_media._hide_image_preview()
                if audio_player is not None:
                    audio_player.visible = self.app.nav_mode in ["files", "git"]
                    audio_player.x = _px(geo["x"] + 36)
                    audio_player.y = _px(state["view_top"] + 30)
                    audio_player.width = _px(max(320, geo["w"] - 72))
                    audio_player.height = _px(220)
                    audio_player.title = str(node.get("name", "音频文件"))
                    is_pcm = file_helpers._file_ext(node.get("name", "")).lower() == "pcm"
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
                            self.app.file_io._watch_file_task()
            else:
                if audio_player is not None:
                    try:
                        audio_player.stop()
                    except Exception:
                        pass
                    audio_player.visible = False
                self.app.file_media._show_image_preview(node["path"], geo, state,
                                         view == "video")
            return

        self.app.file_media._hide_image_preview()
        # 正文区域直接铺满右侧内容区，编辑器自身保持透明，不绘制卡片边框。
        self.app.code_editor.x = _px(geo["x"])
        self.app.code_editor.y = _px(state["view_top"])
        self.app.code_editor.width = _px(geo["w"])
        self.app.code_editor.height = _px(state["view_h"])
        self.app.code_editor.font_size = _px(14)
        self.app.code_editor.line_height = 0
        self.app.code_editor.tab_size = 4
        self.app.code_editor.pad_x = _px(12)
        self.app.code_editor.read_only = True

        display = file_helpers._file_display(node)
        if (display == "photo" and
                file_helpers._file_ext(node.get("name", "")).lower() == "svg" and
                not node.get("deleted", False)):
            self.app.diff_view.visible = False
            self.app.md_view.visible = False
            self.app.code_editor.visible = False
            if audio_player is not None:
                audio_player.visible = False
            self.app.file_media._hide_image_preview()
            self.app.file_media._show_svg_preview(node["path"], geo, state)
            return
        self.app.file_media._hide_svg_preview()
        self.app.diff_view.visible = display == "diff"
        self.app.md_view.visible = display in ["preview", "split"]
        self.app.code_editor.visible = not self.app.diff_view.visible and not self.app.md_view.visible
        if audio_player is not None:
            audio_player.visible = False
        if self.app.diff_view.visible or self.app.md_view.visible:
            pane = self.app.diff_view if self.app.diff_view.visible else self.app.md_view
            pane.x = self.app.code_editor.x
            pane.y = self.app.code_editor.y
            pane.width = self.app.code_editor.width
            pane.height = self.app.code_editor.height
            if self.app.md_view.visible and pane.mode != display:
                pane.mode = display
            # 单个文件内复用已完成的 Markdown 排版与 Git 差异计算。
            bound = "diff_bound" if self.app.diff_view.visible else "md_bound"
            if node.get(bound, False):
                return
            pane.font_size = _px(14)
            pane.highlight_colors = self.app.code_editor.highlight_colors
            if self.app.diff_view.visible:
                pane.before_title = node.get("left_label", "修改前 (HEAD)")
                pane.after_title = node.get("right_label", "已删除" if node["deleted"] else "修改后 (当前)")
                pane.language = file_helpers._editor_language(node["name"])
                pane.set_texts(node["git_before"], node["text"], node["ranges"])
            else:
                pane.text = node["git_before"] if node["deleted"] else node["text"]
            node[bound] = True
            return

        if display == "head":
            view = "git_before"
        key = str(node["generation"]) + "|" + view
        if key == self.app.editor_key:
            return
        self.app.editor_key = key
        if view == "hex":
            self.app.code_editor.language = "plaintext"
            self.app.code_editor.line_numbers = False
            self.app.code_editor.highlight = False
        else:
            self.app.code_editor.language = file_helpers._editor_language(node["name"])
            self.app.code_editor.line_numbers = True
            self.app.code_editor.highlight = state["supported"]
        self.app.code_editor.text = node[view]
        self.app.code_editor.scroll = 0
        self.app.code_editor.scroll_x = 0

    def on_file_link(self, url):
        if self.app.current_file is not None:
            self.app.chat_history._open_chat_target(url, os.path.dirname(self.app.current_file["path"]))

    def _select_file_view(self, mode, width, height):
        node = self.app.current_file
        if mode not in file_helpers._file_views(node):
            return
        key = file_helpers._file_view_key(node.get("name", ""))
        try:
            changed = key != "" and self.app.file_view_modes.get(key, "") != mode
            if changed:
                self.app.file_view_modes[key] = mode
                _save_view_modes(self.app.file_view_modes)
        except Exception:
            pass
        if mode == "photo":
            node["display"] = "photo"
            self._sync_code_editor(width, height)
            self.app.win.layout()
            self.app.win.invalidate()
            return
        if mode == "audio":
            node["display"] = "audio"
            self.app.file_mode = "audio"
            self._sync_code_editor(width, height)
            self.app.win.layout()
            self.app.win.invalidate()
            return
        if mode in ["preview", "split"] and not node.get("md_bound", False):
            body = node["git_before"] if node["deleted"] else node["text"]
            if len(body.encode("utf-8")) > MAX_MARKDOWN_PREVIEW or file_helpers._has_long_line(body):
                self.app.show_toast("文档过大或单行过长，请使用源码视图")
                return
        node["display"] = mode
        self._sync_code_editor(width, height)
        self.app.win.layout()
        self.app.win.invalidate()
