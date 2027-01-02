"""项目列表维护、切换与状态应用。"""

import os
import os.filedialog
import os.path

import src.codex_data as codex_data
import src.model_store as model_store
from src.theme import _project_paths, _project_settings_path



class ProjectState:
    """项目列表维护、切换与状态应用。"""

    def __init__(self, app):
        self.app = app

    def on_project_add(self, ev):
        path = os.filedialog.folder("选择项目文件夹", self.app.project["path"])
        if path:
            self._add_projects([path])

    def _add_projects(self, folders):
        # 对话框打开期间目录可能被移走，不能悄悄改为切换到下一项。
        paths = _project_paths(folders, True)
        if not paths or len(paths) != len(folders):
            self.app.show_toast("项目目录已不可用")
            return
        if not self._can_switch_project():
            return
        if self.app.nav_mode == "remote":
            self.app.agent.workspace.return_local()
        self.app.added_paths = _project_paths(self.app.added_paths + paths, False)
        self.app.projects = self._collect_projects()
        index = self._find_project_index(paths[0])
        if index < 0:
            self.app.show_toast("项目目录已不可用")
            return
        if self.app.picture_panel.visible:
            self.app.picture_panel.image = None
        self._switch_project(index)
        self.app._activate_nav("files")

    def _can_switch_project(self):
        if self.app.scm.busy():
            self.app.show_toast("请等待当前 Git 操作完成")
            return False
        if self.app.active_run is not None and not self.app.active_run.get("finished", False):
            self.app.show_toast("Codex 正在运行，请先停止或等待完成")
            return False
        return True

    def _switch_project(self, index):
        path = self.app.projects[index]["path"]
        try:
            saved = model_store.write_json_file(_project_settings_path(), {
                "paths": self.app.added_paths, "current": path})
        except Exception:
            saved = False
        if not saved:
            self.app.show_toast("无法保存项目设置，本次切换仅在当前窗口生效")
        if codex_data.project_key(self.app.project["path"]) == codex_data.project_key(path):
            self._apply_project(index)
            return
        # 草稿与原会话一起恢复，避免切换项目后误发送。
        key = codex_data.project_key(self.app.project["path"])
        session_id = self.app.current_session["id"] if self.app.current_session else ""
        self.app.project_drafts[key] = [session_id, self.app.composer_input.text,
                                        self.app.chat_composer.attachments.items]
        self._apply_project(index)
        draft = self.app.project_drafts.get(codex_data.project_key(path))
        self.app.chat_sessions._load_project_sessions(draft[0] if draft else "", draft is not None and not draft[0])
        self.app.chat_composer._clear_composer()
        if draft and (not draft[0] or self.app.chat_sessions._find_session_index(draft[0]) >= 0):
            self.app.chat_composer.attachments.replace(draft[2])
            self.app.composer_input.text = draft[1]
            self.app.chat_composer.on_composer_input(draft[1])
        self.app.pending_text = ""
        self.app.live_items = []
        self.app.run_status_text = ""
        self.app.run_status_detail = ""
        self.app.chat_error_text = ""
        self.app.chat_preview.text = ""
        self.app.chat_document = []
        self.app.win.invalidate()

    def _apply_project(self, index):
        project = self.app.projects[index]
        same_path = codex_data.project_key(self.app.project["path"]) == codex_data.project_key(project["path"])
        self.app.project_index = index
        self.app.project = project
        self.app.project_name.text = project["name"]
        if same_path:
            return
        self.app.tree_generation = self.app.tree_generation + 1
        self.app.tree_busy = False
        self.app.file_model = codex_data.FileTreeModel(project.get("path", ""))
        self.app.scm.set_project(project["path"])
        self.app.file_tree_panel._refresh_tree_status()
        self.app.current_file = None
        self.app.file_mode = "auto"
        self.app.file_scroll = 0
        self.app.editor_key = ""
        self.app.file_tree_panel._sync_file_tree()
        self.app.file_tree.expanded = False
        self.app.file_tree.selected = -1
        self.app.win.layout()
        size = self.app.design_client_size()
        self.app.file_editor._sync_code_editor(size[0], size[1])
        self.app.win.layout()
        self.app.win.invalidate()

    def _find_project_index(self, path):
        key = codex_data.project_key(path)
        for i in range(len(self.app.projects)):
            if codex_data.project_key(self.app.projects[i]["path"]) == key:
                return i
        return -1

    def _collect_projects(self):
        sources = list(self.app.all_sessions)
        for path in self.app.added_paths:
            sources.append({"cwd": path})
        return self.app.codex.build_projects(sources)

    def _fallback_projects(self, preferred_path):
        fallback = preferred_path
        if (not isinstance(fallback, str) or fallback == "" or
                not os.path.isdir(fallback)):
            fallback = os.path.abspath("")
        name = os.path.basename(fallback)
        if name == "":
            name = fallback
        return [{"name": name, "path": fallback, "updated_at": ""}]

    def _current_project_cwd(self):
        path = self.app.project.get("path", "")
        if isinstance(path, str) and path != "" and os.path.isdir(path):
            return path
        if self.app.current_session is not None:
            cwd = self.app.current_session.get("cwd", "")
            if isinstance(cwd, str) and cwd != "" and os.path.isdir(cwd):
                return cwd
        if isinstance(self.app.home, str) and os.path.isdir(self.app.home):
            return self.app.home
        return os.path.abspath("")
