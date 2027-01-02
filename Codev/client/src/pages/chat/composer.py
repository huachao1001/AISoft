"""聊天输入区绘制、输入状态与消息提交。"""

import src.codex_data as codex_data
import src.common as common
import src.model_store as model_store
import src.agent.attachments as attachments
from src.pages.chat.attachment_strip import AttachmentStrip
from src.agent.turn_inputs import can_share_turn



class ChatComposer:
    """聊天输入区绘制、输入状态与消息提交。"""

    def __init__(self, app):
        self.app = app
        self.attachments = AttachmentStrip(app)

    def _run_status_text(self):
        run = self.app.active_run
        if run is None or run.get("finished", False):
            return ""
        text = str(self.app.run_status_text or "")
        # AI 正文正在流式输出时不再显示“正在生成回复”，只有聊天区看不到
        # 进度的阶段（思考、执行命令、压缩等）才在输入框上方显示动画。
        if str(run.get("status", "")) == "replying" and text != "正在停止…":
            return ""
        if text == "":
            text = "正在思考…"
        frames = ["◐", "◓", "◑", "◒"]
        frame = 0
        try:
            frame = int(self.app.status_frame)
        except Exception:
            frame = 0
        if frame < 0 or frame > 3:
            frame = 0
        return frames[frame] + "  " + text

    def paint_run_status(self, p, width, height):
        status = self._run_status_text()
        if status == "":
            return
        detail = str(self.app.run_status_detail or "")
        ix = self.app.composer_box_x
        iw = self.app.composer_box_width
        if iw <= 0:
            iw = min(common.CHAT_CONTENT_MAX_WIDTH,
                     max(200, width - self.app._content_x() - 14))
        sy = common._input_top(height) - common.CHAT_STATUS_HEIGHT - self.attachments.height()
        x = ix + 8
        w = max(20, iw - 16)
        p.text(common._fit_text_px(status, 12, w), x, sy + 2, w, 17, 12,
               common.PRIMARY, "left")
        if detail != "":
            p.text(common._fit_text_px(detail, 11, w), x, sy + 18, w, 14, 11,
                   common.CHAT_HINT, "left")

    def paint_error_bubble(self, p, width, height):
        run = self.app.active_run
        if run is not None and not run.get("finished", False):
            return
        text = str(self.app.chat_error_text or "").strip()
        if text == "":
            return
        ix = self.app.composer_box_x
        iw = self.app.composer_box_width
        if iw <= 0:
            iw = min(common.CHAT_CONTENT_MAX_WIDTH,
                     max(200, width - self.app._content_x() - 14))
        sy = common._input_top(height) - common.CHAT_STATUS_HEIGHT - self.attachments.height()
        x = ix + 8
        w = max(20, iw - 16)
        h = common.CHAT_STATUS_HEIGHT - 2
        p.fill_round_rect(x, sy, w, h, 8, "#FDECEC")
        p.stroke_round_rect(x, sy, w, h, 8, 1, "#F0B8B8")
        label = "⚠ " + text
        p.text(common._fit_text_px(label, 12, w - 20), x + 10, sy, w - 20, h, 12,
               "#C0392B", "left")

    def paint_input(self, p, width, height):
        ix = self.app.composer_box_x
        iy = common._input_top(height)
        iw = self.app.composer_box_width
        if iw <= 0:
            iw = min(common.CHAT_CONTENT_MAX_WIDTH, max(200, width - self.app._content_x() - 14))
        frame_y = iy - self.attachments.height()
        ih = 152 + self.attachments.height()
        self.paint_run_status(p, width, height)
        self.paint_error_bubble(p, width, height)

        for i in range(6, 0, -1):
            top_off = 2
            if i <= 2:
                top_off = 0
            rect_h = ih + i + 2 - top_off
            p.fill_round_rect(ix - i, frame_y + top_off, iw + i * 2, rect_h,
                              10 + i, "#01000000")

        p.fill_round_rect(ix, frame_y, iw, ih, 10, common.CHAT_BG)
        p.stroke_round_rect(ix, frame_y, iw, ih, 10, 1, "#E0E0E0")

        sx = ix + iw - 60
        tools = common._tool_items(iy, sx, ix - 7)
        for item in tools:
            if self.app.hover == "tool_" + item[0]:
                p.fill_round_rect(item[1] + 4, item[2] + 4, item[3] - 8,
                                  item[4] - 8, 6, common.HOVER_BG)
        p.text("＋", sx - 65, iy + 113, 32, 31, 20, "#53647B", "center")
        rects = self.app.chat_model_picker._selector_rects(height)
        texts = self.app.chat_model_picker._selector_texts()
        model_label, reason_label = self.app.chat_model_picker._model_chip_segments()
        active = (self.app.hover == "model_selector" or self.app.model_selector_open,
                  self.app.hover == "access" or self.app.access_open)
        icon_names = ("selector_model.png", "selector_access.png")
        for i in range(2):
            r = rects[i]
            p.fill_round_rect(r[0], r[1], r[2], r[3], 6,
                              "#E8F0FF" if active[i] else "#F1F3F7")
            icon = self.app.icons.get(icon_names[i], None)
            if icon is not None:
                p.draw_image(icon, r[0] + 10, r[1] + 7, 14, 14, 0)
            if i == 0 and reason_label != "":
                mx = r[0] + 29
                mw = self.app.chat_model_picker._selector_text_width(model_label)
                rw = self.app.chat_model_picker._selector_text_width(reason_label)
                p.text(model_label, mx, r[1], mw + 2, r[3], 11, common.PRIMARY,
                       "left")
                p.text("·", mx + mw, r[1], 14, r[3], 17, common.PRIMARY, "center")
                p.text(reason_label, mx + mw + 14, r[1], rw + 2, r[3], 11,
                       common.PRIMARY, "left")
            else:
                p.text(texts[i], r[0] + 29, r[1], r[2] - 36, r[3], 11,
                       common.PRIMARY, "left")

        by = iy + 116
        running = (self.app.active_run is not None and
                   not self.app.active_run.get("finished", False))
        if running and self.app.composer_active and can_share_turn(self.app.active_run):
            bg = common.PRIMARY
            fg = "#FFFFFF"
            label = "发送"
        elif running:
            bg = "#D9534F"
            if self.app.hover == "send":
                bg = "#C64541"
            fg = "#FFFFFF"
            label = "停止"
        elif self.app.composer_active:
            bg = common.PRIMARY
            if self.app.hover == "send":
                bg = common.PRIMARY_HOVER
            fg = "#FFFFFF"
            label = "发送"
        else:
            bg = "#EDEDED"
            if self.app.hover == "send":
                bg = "#E6E6E6"
            fg = "#A5A5A5"
            label = "发送"
        p.fill_round_rect(sx, by, 48, 27, 4, bg)
        p.text(label, sx + 1, by + 2, 48, 27, 12, fg, "center")

    def on_composer_input(self, text):
        if text is None:
            text = ""
        self.app.composer_text = text
        active = text.strip() != "" or bool(self.attachments.items)
        if active != self.app.composer_active:
            self.app.composer_active = active
            self.app.win.invalidate()

    def _clear_composer(self):
        self.app.composer_input.text = ""
        self.app.composer_text = ""
        self.app.composer_active = False
        if self.attachments.items:
            self.attachments.replace([])

    def on_composer_submit(self, text):
        if text is None:
            text = ""
        msg = text.strip()
        items = self.attachments.items
        if not msg and not items:
            return
        if not attachments.valid_items(items):
            self.app.show_toast("附件已移动或删除，请移除后重试")
            return
        body, parts = attachments.user_input(msg, items)
        msg = attachments.local_label(text, items, body)
        images = attachments.image_paths(items)
        if (self.app.active_run is not None and
                not self.app.active_run.get("finished", False)):
            run = self.app.active_run
            agent = self.app.agent
            if agent.requests.inputs.enqueue(run, msg, agent.device, parts, images):
                self._clear_composer()
                self.app.chat_run._schedule_preview_refresh()
                if agent.online:
                    agent.requests.publish(run)
            else:
                self.app.show_toast("当前任务无法接收补充指令")
            return
        cwd = self.app.project_state._current_project_cwd()
        session_id = ""
        session_provider = ""
        if not self.app.new_session and self.app.current_session is not None:
            session_id = str(self.app.current_session.get("id", ""))
            session_provider = str(
                self.app.current_session.get("model_provider", ""))
        picker = self.app.chat_model_picker
        choice = picker.choice()
        if picker.remote_id and choice is None:
            self.app.show_toast("远程模型不可用，请检查设备连接和授权，或选择其他模型")
            return
        context_limit = 0
        try:
            if (len(self.app.context_values) > 0 and
                    self.app.context_index >= 0 and
                    self.app.context_index < len(self.app.context_values)):
                context_limit = self.app.context_values[self.app.context_index]
        except Exception:
            context_limit = 0
        options = {
            "reasoning": self.app.reasoning_values[self.app.reasoning_index],
            "context": context_limit,
            "approval": self.app.access_policies[self.app.access_index],
            "reviewer": self.app.access_reviewers[self.app.access_index],
            "permissions": self.app.access_permissions[self.app.access_index],
        }
        if items:
            options["user_input"] = parts
            options["images"] = images
        self.app.chat_error_text = ""
        try:
            run = self.app.codex.start_run(cwd, msg, session_id, choice, "run",
                                       session_provider, options)
        except Exception as exc:
            message = model_store.sanitize_text(str(exc), self.app.model_store)
            self.app.chat_error_text = "启动失败：" + common._truncate_text(
                codex_data.collapse_text(message, 300), 200)
            self.app.show_toast("启动失败：" + common._truncate_text(message, 60))
            self.app.win.invalidate()
            return
        if run.get("finished", False):
            message = model_store.sanitize_text(
                str(run.get("error_text", "") or "无法启动 Codex CLI"),
                self.app.model_store)
            self.app.codex.cleanup_run(run)
            self.app.chat_error_text = "启动失败：" + common._truncate_text(
                codex_data.collapse_text(message, 300), 200)
            self.app.show_toast("启动失败：" + common._truncate_text(message, 60))
            self.app.win.invalidate()
            return
        self.app.active_run = run
        if msg != body:
            run["attachment_label"] = msg
        self.app.pending_text = body
        self.app.live_items = []
        self.app.live_has_activity = False
        self.app.run_status_text = str(
            run.get("status_text", "") or "正在启动 Codex…")
        self.app.run_status_detail = str(run.get("status_detail", "") or "")
        self.app.status_frame = 0
        self.app.running_session_id = session_id
        if self.app.running_session_id == "":
            self.app.running_session_id = str(run.get("thread_id", ""))
        self.app.chat_run._start_status_timer()
        self.app.chat_list.notify()
        self._clear_composer()
        self.app.hover = ""
        size = self.app.design_client_size()
        self.app.chat_history._sync_chat_preview(size[0], size[1], True)
        self.app.win.invalidate()
