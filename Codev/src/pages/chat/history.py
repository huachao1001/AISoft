"""聊天消息预览、历史分页与链接打开。"""

import os
import os.path
import threading

import agentui

import src.chat_render as chat_render
from src.common import CHAT_CONTENT_MAX_WIDTH, _input_top, _px



class ChatHistory:
    """聊天消息预览、历史分页与链接打开。"""

    def __init__(self, app):
        self.app = app

    def _open_picture(self, source):
        # 点击才解码大图，关闭时释放。滚动中的聊天文档继续只持有小图。
        try:
            picture = chat_render._chat_picture(source, 8192)
        except Exception:
            picture = None
        if picture is None:
            self.app.show_toast("图片已失效或无法预览")
            return
        self.app.picture_panel.image = picture

    def _open_chat_target(self, url, folder=""):
        if not url or "\x00" in url or "\r" in url or "\n" in url:
            self.app.show_toast("链接格式无效")
            return
        lower = url.lower()
        if (lower.startswith("https://") or lower.startswith("http://") or
                lower.startswith("mailto:")):
            target = url
        else:
            if not folder and self.app.current_session is not None:
                folder = self.app.current_session.get("cwd", "")
            target = chat_render._chat_file_path(url, folder or self.app.project_state._current_project_cwd())
        if not target or not os.filedialog.open_with(target):
            self.app.show_toast("无法打开链接或文件")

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
        scroll = self.app.chat_preview.scroll
        size = self.app.design_client_size()
        self._sync_chat_preview(size[0], size[1], False)
        if self.app.active_run is None or target is not self.app.active_run["activity"]:
            self.app.chat_preview.scroll = min(scroll, self.app.chat_preview.max_scroll)
        self.app.win.invalidate()

    def _reset_history(self):
        self.app.history_generation = self.app.history_generation + 1
        self.app.history_before = 0
        self.app.history_busy = False

    def on_chat_scroll(self, offset):
        if (offset > _px(240) or self.app.history_before <= 0 or self.app.history_busy or
                self.app.nav_mode != "chat" or self.app.closing or self.app.current_session is None):
            return
        self.app.history_busy = True
        path = self.app.current_session.get("path", "")
        task = threading.start("_history_worker", path,
                               self.app.history_before, self.app.history_generation)
        if not task:
            self.app.history_busy = False
            self.app.show_toast("无法读取更早的消息")
            return
        # 文件预览和会话加载共用一个线程池，结果统一从同一个队列取走。
        self.app.file_read_inflight = self.app.file_read_inflight + 1
        if not self.app.file_read_polling:
            self.app.file_read_polling = True
            self.app.win.after(45, self.app.file_io._poll_file_read)

    def _apply_history_page(self, result):
        if result[1] != self.app.history_generation or result[2] != self.app.history_before:
            return
        if self.app.closing or self.app.nav_mode != "chat" or result[3] < 0:
            self.app.history_busy = False
            if result[3] < 0 and not self.app.closing:
                self.app.show_toast("读取历史消息失败")
            return
        self.app.history_before = result[3]
        if result[4]:
            view = self.app.chat_preview
            # 以当前可见内容距文档末尾的距离为锚点，加载期间继续滚动也不会跳。
            distance = view.max_scroll - view.scroll
            selected = view.selected
            if selected:
                selection = view.selection
                old_size = len(view.plain_text.encode("utf-8"))
            self.app.messages = result[4] + self.app.messages
            size = self.app.design_client_size()
            self._sync_chat_preview(size[0], size[1], False)
            view.scroll = max(0, view.max_scroll - distance)
            if selected:
                shift = len(view.plain_text.encode("utf-8")) - old_size
                view.selection = [selection[0] + shift, selection[1] + shift]
                if view.selected != selected:
                    view.selection = None
            self.app.win.invalidate()
        self.app.history_busy = False
        self.on_chat_scroll(self.app.chat_preview.scroll)

    def _sync_chat_preview(self, width, height, reset):
        view = self.app.chat_preview
        view.visible = self.app.nav_mode == "chat"
        if not view.visible:
            return

        content_x = self.app._content_x()
        w = _px(max(1, width - 4 - content_x))
        h = _px(max(1, _input_top(height) - 80))
        padding = max(_px(18), (w - _px(CHAT_CONTENT_MAX_WIDTH) + 1) // 2)
        self.app.activity_links = {}
        images = {}
        dpi = 96
        try:
            value = self.app.win.dpi()
            if value > 0:
                dpi = value
        except Exception:
            dpi = 96
        # 按原生布局的实际物理宽度换算回设计值，避免 DPI 取整造成偏差。
        content_width = ((int(w * dpi / 96) - 2 * int(padding * dpi / 96)) *
                         96.0 / dpi)
        status_text = self.app.run_status_text
        if (self.app.active_run is not None and
                not self.app.active_run.get("finished", False)):
            frames = ["◐", "◓", "◑", "◒"]
            if status_text == "":
                status_text = "正在思考…"
            frame = 0
            try:
                frame = self.app.status_frame
            except Exception:
                frame = 0
            if frame < 0 or frame > 3:
                frame = 0
            status_text = frames[frame] + "  " + status_text
        document = chat_render._chat_parts(self.app.messages, self.app.pending_text,
                               self.app.live_items, status_text,
                               self.app.run_status_detail, self.app.active_run,
                               self.app.activity_links, images, content_width, dpi)
        # 原生预览在替换文档时会重置选区和滚动位置。向上翻阅时保留阅读位置。
        scroll = view.scroll
        follow = reset or not self.app.chat_document or scroll >= view.max_scroll - 1
        changed = document != self.app.chat_document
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
        if images != self.app.chat_image_paths:
            sources, self.app.chat_thumbnails = chat_render._chat_images(images, self.app.entry_icons, self.app.chat_thumbnails)
            self.app.chat_image_paths = images
        agentui.present(view, document if changed else None, self.app.activity_links, images, sources)
        if changed:
            self.app.chat_document = document
        if resized:
            self.app.win.layout()
        if changed or resized or reset:
            view.scroll = view.max_scroll if follow else min(scroll, view.max_scroll)
        if selected != "":
            view.selection = selection
            if view.selected != selected:
                view.selection = None
        # 最近一轮有时只有几行，尚未产生滚动范围时也要补齐首屏。
        if self.app.history_before and view.scroll <= _px(240):
            self.on_chat_scroll(view.scroll)
