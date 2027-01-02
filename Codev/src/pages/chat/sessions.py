"""聊天会话列表、搜索过滤与当前会话消息加载。"""

import os
import os.path

import ui

import src.codex_data as codex_data
import src.common as common



class ChatSessions:
    """聊天会话列表、搜索过滤与当前会话消息加载。"""

    def __init__(self, app):
        self.app = app
        # 会话切换频繁，按文件大小缓存已解析的首页；同一会话来回切不重复解析。
        self.page_cache = {}

    def _cache_session_page(self, path, size, messages, before):
        if path == "" or size < 0:
            return
        if path not in self.page_cache and len(self.page_cache) >= 6:
            self.page_cache = {}
        self.page_cache[path] = [size, messages, before]

    def _remember_current_page(self):
        session = self.app.current_session
        if session is None:
            return
        path = session.get("path", "")
        if path == "":
            return
        try:
            size = os.path.getsize(path)
        except Exception:
            return
        self._cache_session_page(path, size, self.app.messages,
                                 self.app.history_before)

    def _cached_session_page(self, path):
        size = -1
        try:
            size = os.path.getsize(path)
        except Exception:
            size = -1
        entry = self.page_cache.get(path, None)
        if entry is not None and size >= 0 and entry[0] == size:
            return entry[1], entry[2]
        messages, before = codex_data.load_session_page(path)
        self._cache_session_page(path, size, messages, before)
        return messages, before

    def on_search_input(self, text):
        if text is None:
            text = ""
        self.app.search_text = text
        self.app.query = text.strip().lower()
        self._refresh_filtered()
        self.app.win.invalidate()

    def _load_current_messages(self):
        self.app.chat_history._reset_history()
        self.app.messages = []
        if self.app.current_session is None:
            return
        path = self.app.current_session.get("path", "")
        if path != "":
            try:
                self.app.messages, self.app.history_before = self._cached_session_page(path)
            except Exception:
                self.app.messages = []
        latest = ""
        for i in range(len(self.app.messages) - 1, -1, -1):
            item = self.app.messages[i]
            if item.get("role", "") == "user":
                latest = codex_data.collapse_text(item.get("text", ""), 0)
                break
        if latest != "":
            self.app.current_session["preview"] = latest
            title = self.app.current_session.get("title", "")
            if title == "" or title == "Codex 会话":
                self.app.current_session["title"] = latest

    def _find_session_index(self, session_id):
        if not isinstance(session_id, str) or session_id == "":
            return -1
        for i in range(len(self.app.sessions)):
            if self.app.sessions[i].get("id", "") == session_id:
                return i
        return -1

    def _refresh_sessions(self, select_id, preferred_cwd, fallback_new):
        target_path = self.app.project["path"]
        if not os.path.isdir(target_path):
            target_path = preferred_cwd
        if not select_id and self.app.current_session is not None:
            select_id = self.app.current_session["id"]
        try:
            sessions = self.app.codex.scan_sessions()
            if isinstance(sessions, list):
                self.app.all_sessions = sessions
            self.app.projects = self.app.project_state._collect_projects()
        except Exception:
            pass
        if not self.app.projects:
            self.app.projects = self.app.project_state._fallback_projects(target_path)
        index = self.app.project_state._find_project_index(target_path)
        if index < 0 and target_path and os.path.isdir(target_path):
            index = len(self.app.projects)
            self.app.projects.extend(self.app.project_state._fallback_projects(target_path))
        self.app.project_state._apply_project(max(0, index))
        return self._load_project_sessions(select_id, fallback_new)

    def _load_project_sessions(self, select_id, keep_new):
        self.app.chat_history._save_scroll()
        self.app.sessions = codex_data.project_sessions(self.app.all_sessions, self.app.project["path"])
        index = self._find_session_index(select_id)
        if index < 0 and not keep_new and self.app.sessions:
            index = 0
        self.app.current = index
        self.app.current_session = self.app.sessions[index] if index >= 0 else None
        self.app.new_session = index < 0
        self._load_current_messages()
        self._refresh_filtered()
        return index

    def _new_codex_session(self):
        if (self.app.active_run is not None and
                not self.app.active_run.get("finished", False)):
            self.app.show_toast("Codex 正在运行，请先停止或等待完成")
            return
        self.app.chat_history._save_scroll()
        self.app.new_session = True
        self.app.current = -1
        self.app.current_session = None
        self.app.chat_history._reset_history()
        self.app.messages = []
        self.app.pending_text = ""
        self.app.live_items = []
        self.app.run_status_text = ""
        self.app.run_status_detail = ""
        self.app.chat_error_text = ""
        self.app.hover = ""
        self.app.chat_composer._clear_composer()
        self.app.chat_list.selected = -1
        self.app.chat_list.notify()
        size = self.app.design_client_size()
        self.app.chat_history._sync_chat_preview(size[0], size[1], True)
        self.app.win.invalidate()
        self.app.show_toast("已新建会话")

    def _update_session_from_text(self, text):
        if self.app.current_session is None:
            return
        preview = codex_data.collapse_text(text, 0)
        self.app.current_session["preview"] = preview
        title = self.app.current_session.get("title", "")
        if title == "" or title == "Codex 会话":
            self.app.current_session["title"] = preview

    def list_count(self):
        return len(self.app.filtered)

    def list_item(self, index):
        if index < 0 or index >= len(self.app.filtered):
            return -1
        return self.app.filtered[index]

    def make_list_row(self, index):
        return ui.load("layouts/chat_row")

    def bind_list_row(self, view, index, item):
        data_idx = item
        if data_idx is None or data_idx < 0 or data_idx >= len(self.app.sessions):
            return
        row = self.app.sessions[data_idx]
        selected = (data_idx == self.app.current and not self.app.new_session)
        if selected:
            view.background = common.SELECTED_BG
            title_color = common.SELECTED_TITLE
            sub_color = common.SELECTED_SUB
        else:
            view.background = "transparent"
            title_color = common.TEXT_DARK
            sub_color = common.TEXT_MUTED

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
        running_here = (self.app.active_run is not None and
                        not self.app.active_run.get("finished", False) and
                        sid != "" and sid == self.app.running_session_id)
        unread = (not running_here and
                  self.app.unread_sessions.get(sid, False))
        if spin is not None:
            spin.visible = running_here
            if running_here:
                frames = ["◐", "◓", "◑", "◒"]
                frame = 0
                try:
                    frame = self.app.status_frame
                except Exception:
                    frame = 0
                if frame < 0 or frame > 3:
                    frame = 0
                spin.text = frames[frame]
        if dot is not None:
            dot.visible = unread

    def on_list_select(self, index):
        if index < 0 or index >= len(self.app.filtered):
            return
        if (self.app.active_run is not None and
                not self.app.active_run.get("finished", False)):
            self.app.chat_list.selected = -1
            self.app.chat_list.notify()
            self.app.show_toast("Codex 正在运行，请先停止或等待完成")
            return
        data_idx = self.app.filtered[index]
        self.app.chat_list.selected = -1
        self.app.chat_history._save_scroll()
        self.app.current = data_idx
        self.app.current_session = self.app.sessions[data_idx]
        sid = str(self.app.current_session.get("id", ""))
        if sid != "" and self.app.unread_sessions.get(sid, False):
            self.app.unread_sessions[sid] = False
        self.app.new_session = False
        self.app.pending_text = ""
        self.app.live_items = []
        self.app.run_status_text = ""
        self.app.run_status_detail = ""
        self.app.chat_error_text = ""
        self.app.hover = ""
        self.app.chat_composer._clear_composer()
        self._load_current_messages()
        size = self.app.design_client_size()
        self.app.chat_history._sync_chat_preview(size[0], size[1], True)
        self.app.chat_list.notify()
        self.app.win.invalidate()

    def _refresh_filtered(self):
        items = []
        q = self.app.query
        for i in range(len(self.app.sessions)):
            row = self.app.sessions[i]
            name = str(row.get("title", "")).lower()
            preview = str(row.get("preview", "")).lower()
            if q == "" or q in name or q in preview:
                items.append(i)
        self.app.filtered = items
        self.app.chat_list.selected = -1
        self.app.chat_list.scroll = 0
        self.app.chat_list.notify()

    def paint_list(self, p, width, height):
        if self.app.nav_mode == "chat" and len(self.app.filtered) == 0:
            tip = "没有找到相关聊天" if self.app.query else "当前项目暂无会话"
            p.text(tip, 60, 150, 256, 24, 13,
                   common.TEXT_MUTED, "center")
