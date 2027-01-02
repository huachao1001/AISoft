"""聊天运行状态、流式事件与结束处理。"""

import src.codex_data as codex_data
import src.model_store as model_store
from src.chat_render import _has_activity
from src.common import _truncate_text


STREAM_PREVIEW_MS = 33


class ChatRunStatus:
    """聊天运行状态、流式事件与结束处理。"""

    def __init__(self, app):
        self.app = app
        self.preview_timer_on = False
        self.preview_pending = False
        self.input_states = []

    def _stop_active_run(self):
        run = self.app.active_run
        if run is None or run.get("finished", False):
            return
        try:
            self.app.codex.stop_run(run, False)
        except Exception:
            pass
        self.app.run_status_text = "正在停止…"
        self.app.run_status_detail = ""
        self.app.win.invalidate()
        self.app.show_toast("正在停止 Codex…")

    def _on_codex_run_event(self, run):
        if self.app.closing or run is None:
            return
        if self.app.model_test_run is not None and run is self.app.model_test_run:
            if run.get("finished", False):
                self.app.model_test._finish_model_test(run)
            return
        if run is not self.app.active_run:
            return
        if run.get("finished", False):
            self._finish_active_run(run)
            return
        self.app.running_session_id = str(run.get("thread_id", "")) or str(
            run.get("session_id", ""))
        timer_on = False
        try:
            timer_on = self.app.status_timer_on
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
        states = []
        for item in run.get("supplements", []):
            states.append(item["state"])
        preview_changed = (run["activity"].get("expanded", False) or
                           states != self.input_states or
                           has_activity != self.app.live_has_activity or
                           live_items != self.app.live_items)
        self.input_states = states
        status_changed = (status_text != self.app.run_status_text or
                          status_detail != self.app.run_status_detail)
        self.app.run_status_text = status_text
        self.app.run_status_detail = status_detail
        self.app.live_items = live_items
        self.app.live_has_activity = has_activity
        if preview_changed:
            self._schedule_preview_refresh()
        elif status_changed:
            self.app.win.invalidate()

    def _schedule_preview_refresh(self):
        """把高频流式增量合并到一帧内，避免每个 delta 都重排整份聊天记录。"""
        self.preview_pending = True
        if self.preview_timer_on:
            return
        self.preview_timer_on = True
        try:
            self.app.win.after(STREAM_PREVIEW_MS, self._flush_preview_refresh)
        except Exception:
            self._flush_preview_refresh(None)

    def _flush_preview_refresh(self, ev):
        self.preview_timer_on = False
        if not self.preview_pending:
            return
        self.preview_pending = False
        if self.app.closing:
            return
        size = self.app.design_client_size()
        self.app.chat_history._sync_chat_preview(size[0], size[1], False)
        self.app.win.invalidate()

    def _finish_active_run(self, run):
        if run is None or run is not self.app.active_run:
            return
        self.app.active_run = None
        self.preview_pending = False
        self.app.live_items = []
        self.app.run_status_text = ""
        self.app.run_status_detail = ""
        submitted = self.app.pending_text
        self.app.pending_text = ""
        cancelled = run.get("cancelled", False)
        was_new = self.app.new_session or self.app.current_session is None
        old_session_id = ""
        if self.app.current_session is not None and not was_new:
            old_session_id = str(self.app.current_session.get("id", ""))
        target_id = str(run.get("thread_id", ""))
        if target_id == "":
            target_id = old_session_id
        if target_id != "" and not was_new and target_id != old_session_id:
            self.app.unread_sessions[target_id] = True
        self.app.running_session_id = ""
        self.app.status_timer_on = False
        cwd = str(run.get("cwd", ""))
        self.app.chat_sessions._refresh_sessions(target_id, cwd, was_new)

        error_text = model_store.sanitize_text(
            str(run.get("error_text", "") or ""), self.app.model_store)
        warnings = run.get("warnings", [])
        if not cancelled and error_text == "" and run.get("exit_code", 0) != 0:
            if len(warnings) > 0:
                error_text = model_store.sanitize_text(
                    str(warnings[len(warnings) - 1]), self.app.model_store)
            else:
                error_text = "Codex CLI 返回退出码 " + str(
                    run.get("exit_code", -1))
        run_messages = []
        for item in run.get("messages", []):
            cleaned = model_store.sanitize_text(str(item), self.app.model_store)
            if cleaned.strip() != "":
                run_messages.append(cleaned)

        if was_new and self.app.current_session is None:
            self.app.messages = []
        if submitted != "":
            user = None
            for i in range(len(self.app.messages) - 1, -1, -1):
                if self.app.messages[i]["role"] == "user":
                    if self.app.messages[i]["text"].strip() == submitted.strip():
                        user = self.app.messages[i]
                    break
            if user is None:
                user = {"role": "user", "text": submitted, "images": run.get("images", [])}
                self.app.messages.append(user)
            if run.get("attachment_label"):
                user["text"] = run["attachment_label"]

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
            self.app.chat_error_text = ""
            self.app.show_toast("已停止")
        elif error_text != "":
            self.app.chat_error_text = "执行失败：" + codex_data.collapse_text(
                error_text, 400)
            self.app.messages.append({"role": "assistant",
                                  "text": "执行失败：" + error_text})
            self.app.show_toast("执行失败：" + _truncate_text(
                codex_data.collapse_text(error_text, 80), 60))
        else:
            self.app.chat_error_text = ""
            need_append = len(run_messages) > 0
            if need_append and len(self.app.messages) > 0:
                last = self.app.messages[len(self.app.messages) - 1]
                if last.get("role", "") == "assistant":
                    need_append = False
            if need_append:
                for message in run_messages:
                    self.app.messages.append({"role": "assistant",
                                          "text": message})
            if len(warnings) > 0:
                warning = model_store.sanitize_text(
                    str(warnings[len(warnings) - 1]), self.app.model_store)
                self.app.show_toast(_truncate_text(
                    codex_data.collapse_text(warning, 80), 60))
        if self.app.current_session is not None:
            self.app.chat_sessions._update_session_from_text(submitted)
        self.app.chat_sessions._refresh_filtered()
        size = self.app.design_client_size()
        self.app.chat_history._sync_chat_preview(size[0], size[1], False)
        self.app.chat_list.notify()
        self.app.win.invalidate()
        self.app.chat_model_picker._flush_pending_codex_reconnect()

    def _start_status_timer(self):
        try:
            if self.app.status_timer_on:
                return
        except Exception:
            pass
        self.app.status_timer_on = True
        try:
            self.app.win.after(120, self._status_tick)
        except Exception:
            pass

    def _status_tick(self, ev):
        run = self.app.active_run
        if run is None or run.get("finished", False):
            self.app.status_timer_on = False
            return
        self.app.status_frame = self.app.status_frame + 1
        if self.app.status_frame > 3:
            self.app.status_frame = 0
        self.app.running_session_id = str(run.get("thread_id", "")) or str(
            run.get("session_id", ""))
        self.app.chat_list.notify()
        # 状态文案不在可滚动文档里，动画帧只重绘窗口，不重排聊天正文。
        self.app.win.invalidate()
        self.app.status_timer_on = True
        self.app.win.after(120, self._status_tick)
