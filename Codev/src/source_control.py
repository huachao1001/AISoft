"""源代码管理。通过 Git 短状态区分 HEAD、暂存区和工作区，写操作仅由按钮触发。"""

import os
import os.path
import process
import ui

from src.common import _text_width, _file_type_icon


def git_executable():
    # 只使用 PATH 中的 Git 程序，避免从项目工作目录加载同名命令脚本。
    for directory in os.getenv("PATH", "").split(";"):
        directory = directory.replace('"', "")
        if len(directory) > 2 and directory[1] == ":":
            path = os.path.join(directory, "git.exe")
            if os.path.isfile(path):
                return path
    return ""


def _blob(value):
    if value == "0" * len(value):
        return ""
    return value


def _change(path, kind, base, target, original=""):
    return {"path": path, "kind": kind, "base": base, "target": target, "original": original}


def parse_status(raw):
    # porcelain v2 -z 不转义中文和空格，重命名记录的旧路径单独占一个字段。
    work = []
    staged = []
    branch = ""
    head = ""
    fields = raw.split("\x00")
    i = 0
    while i < len(fields):
        line = fields[i]
        i += 1
        if line.startswith("# branch.head "):
            branch = line[14:]
        elif line.startswith("# branch.oid "):
            head = line[13:]
        elif line.startswith("? "):
            work.append(_change(line[2:], "U", "", None))
        elif line.startswith("u "):
            cols = line.split(" ")
            work.append(_change(" ".join(cols[10:]), "!", _blob(cols[8]), None))
        elif line.startswith("1 ") or line.startswith("2 "):
            cols = line.split(" ")
            xy = cols[1]
            old = ""
            path = " ".join(cols[8:])
            if line.startswith("2 "):
                path = " ".join(cols[9:])
                old = fields[i]
                i += 1
            base = _blob(cols[6])
            index = _blob(cols[7])
            if xy[0] != ".":
                staged.append(_change(path, xy[0], base, index, old))
            if xy[1] != ".":
                work.append(_change(path, xy[1], index, None))
    return [branch, head, work, staged]


def paths_for(row):
    paths = [row["path"]]
    if row["kind"] == "R" and row["original"]:
        paths.append(row["original"])
    return paths


def stage_args(staged, initial, row):
    # 取消暂存只更新索引，绝不覆盖工作区；首个提交之前没有 HEAD。
    if not staged:
        args = ["add", "-A", "--"]
    elif initial:
        args = ["rm", "--cached", "-r", "--"]
    else:
        args = ["restore", "--staged", "--"]
    return args + (paths_for(row) if row is not None else ["."])


def _status_args():
    return ["--no-optional-locks", "status", "--porcelain=v2", "--branch", "-z",
            "--untracked-files=all", "--renames", "--no-ahead-behind"]


class SourceControl:
    def __init__(self, host, colors):
        self.host = host
        self.executable = git_executable()
        self.colors = colors
        self.panel = ui.load("layouts/git_panel")
        self.files = self.panel.find("files")
        self.files.row_factory = self.make_row
        self.files.on_bind = self.bind_row
        self.files.on_select = self.select
        self.files.on_hover = self.hover_row_changed
        self.message = self.panel.find("message")
        self.note = self.panel.find("note")
        self.panel.find("refresh").on_click = self.refresh
        self.panel.find("commit").on_click = self.commit
        self.panel.find("stage").on_click = self.stage
        self.cwd = ""
        self.repo = ""
        self.drafts = {}
        self.proc = None
        self.job = ""
        self.dialog = None
        self.rows = []
        self.display_rows = []
        self.work = []
        self.staged = []
        self.index = -1
        self.selected_row = None
        self.selected_cached = False
        self.staged_open = True
        self.work_open = True
        self.cached = False
        self.branch = ""
        self.head = ""
        self.snapshot = ""
        self.pending = []
        self.pending_chain = []
        self.feedback = ""
        self.timer = False
        self.hover_row = -1
        self.host.root.add(self.panel)

    def layout(self, height):
        # 源代码管理页不再保留顶部项目栏，面板直接上移到标题栏下方，
        # 底部与左侧栏底边对齐，状态文字和暂存按钮贴近底部。
        self.panel.y = 38
        self.panel.height = height - 42
        self.files.height = max(60, height - 42 - 88 - 32)
        self.note.y = self.panel.height - 28
        self.panel.find("stage").y = self.panel.height - 28

    def make_row(self, index):
        return ui.load("layouts/git_row")

    def _row_icon(self, name):
        return _file_type_icon(name)

    def bind_row(self, view, index, text):
        if index < 0 or index >= len(self.display_rows):
            return
        entry = self.display_rows[index]
        title = view.find("title")
        count = view.find("count")
        action = view.find("section_action")
        row_action = view.find("row_action")
        icon_view = view.find("icon")
        name_view = view.find("name")
        path_view = view.find("path")
        kind_view = view.find("kind")
        if entry["type"] == "section":
            row_action.visible = False
            icon_view.visible = True
            icon_view.icon = self.host.icons.get(
                "activity_down.svg" if entry["open"] else "activity_right.svg")
            icon_view.foreground = "#6B7280"
            name_view.visible = False
            path_view.visible = False
            kind_view.visible = False
            title.visible = True
            count.visible = True
            title.text = entry["title"]
            count.text = str(entry["count"])
            count_w = 22
            if entry["count"] >= 100:
                count_w = 30
            count.x = 250 - count_w
            count.width = count_w
            show_action = entry["section"] == "staged" and entry["count"] > 0
            action.visible = show_action
            if show_action:
                action.x = count.x - 28
                action.width = 24
                action.on_click = self.unstage_all
                title.width = action.x - 28
            else:
                title.width = count.x - 28
            return
        title.visible = False
        action.visible = False
        count.visible = False
        icon_view.visible = True
        name_view.visible = True
        kind_view.visible = True
        show_row_action = self.hover_row == index
        row_action.visible = show_row_action
        row_action.text = "−" if entry["cached"] else "+"
        row_action.value = index
        row_action.on_click = self.row_action
        kind_view.visible = not show_row_action
        row = entry["row"]
        path = row["path"]
        kind = row["kind"]
        color = self.colors.get(kind, "#34363A")
        name = os.path.basename(path)
        dirname = os.path.dirname(path) or "根目录"
        icon_key, icon_color = self._row_icon(name)
        icon_view.icon = self.host.icons.get(icon_key, self.host.icons.get("icon_file.svg"))
        icon_view.foreground = icon_color
        name_view.x = 32
        name_view.text = name
        name_view.foreground = "#1F2937"
        name_w = int(_text_width(name, 12) * 1.25) + 8
        if name_w > 152:
            name_w = 152
        if name_w < 16:
            name_w = 16
        path_x = 32 + name_w + 6
        path_w = 228 - path_x
        if path_w < 26:
            name_view.width = 196
            path_view.visible = False
        else:
            name_view.width = name_w
            path_view.visible = True
            path_view.x = path_x
            path_view.width = path_w
            path_view.text = dirname
        kind_view.x = 234
        kind_view.text = kind
        kind_view.foreground = color

    def _sync_row_hover(self, index):
        if index < 0 or index >= len(self.display_rows):
            return
        entry = self.display_rows[index]
        if entry["type"] != "row":
            return
        view = self.files.row_view(index)
        if view is None:
            return
        action = view.find("row_action")
        kind_view = view.find("kind")
        show = self.hover_row == index
        if action is not None:
            action.visible = show
            if show:
                action.text = "−" if entry["cached"] else "+"
        if kind_view is not None:
            kind_view.visible = not show
        self.host.win.invalidate()

    def hover_row_changed(self, index):
        if index == self.hover_row:
            return
        old = self.hover_row
        self.hover_row = index
        self._sync_row_hover(old)
        self._sync_row_hover(index)

    def row_action(self, ev):
        if not self.ready():
            return
        index = self.hover_row
        if ev is not None and len(ev) >= 2:
            value = self.files.view_at(ev[0], ev[1])
            if value is not None:
                index = value
        if index < 0 or index >= len(self.display_rows):
            return
        entry = self.display_rows[index]
        if entry["type"] != "row":
            return
        self._apply_stage(entry["row"], entry["cached"])

    def _sync_controls(self):
        if self.branch:
            self.message.cue = "消息(Ctrl+Enter 在“" + self.branch + "”提交)"
        else:
            self.message.cue = "输入提交说明"
        self.panel.find("commit").text = "✓ 提交"
        stage_btn = self.panel.find("stage")
        if self.selected_row is not None:
            stage_btn.visible = True
            stage_btn.text = "取消暂存" if self.selected_cached else "暂存选中"
        else:
            stage_btn.visible = False
        if self.feedback:
            self.note.text = self.feedback
        elif self.repo:
            label = os.path.basename(self.repo)
            if self.branch:
                label = self.branch + " · " + label
            self.note.text = label
        else:
            self.note.text = ""

    def busy(self):
        return self.job in ["check", "write"] or self.dialog is not None

    def set_project(self, path):
        if path == self.cwd:
            return
        if self.cwd:
            self.drafts[self.cwd] = self.message.text
        self.cwd = path
        self.message.text = self.drafts.get(path, "")
        self.proc = None
        self.job = ""
        self.repo = ""
        self.branch = ""
        self.snapshot = ""
        self.work = []
        self.staged = []
        self.display_rows = []
        self.selected_row = None
        self.selected_cached = False
        self.hover_row = -1
        self.staged_open = True
        self.work_open = True
        self.cached = False
        self.feedback = ""
        self.index = -1
        self.render("")
        if self.panel.visible:
            self.refresh(None)

    def show(self, active, path):
        self.panel.visible = active
        if active:
            if self.cwd != path:
                self.set_project(path)
            else:
                self.refresh(None)

    def notify_external_change(self):
        # 文件树重命名/删除后清空快照，确保下次状态查询一定重新渲染。
        self.snapshot = ""
        if self.panel.visible:
            self.refresh(None)

    def render(self, name):
        want_cached = self.selected_cached
        self.rows = self.staged + self.work
        self.display_rows = []
        sections = [
            ("staged", "暂存的更改", self.staged, True, self.staged_open),
            ("work", "更改", self.work, False, self.work_open),
        ]
        for key, title, rows, cached, opened in sections:
            if not rows:
                continue
            self.display_rows.append({
                "type": "section", "section": key, "title": title,
                "count": len(rows), "open": opened, "cached": cached,
            })
            if opened:
                for row in rows:
                    self.display_rows.append({
                        "type": "row", "row": row, "cached": cached,
                        "path": row["path"],
                    })
        self.index = -1
        self.selected_row = None
        self.selected_cached = False
        items = []
        for i in range(len(self.display_rows)):
            entry = self.display_rows[i]
            if entry["type"] == "section":
                items.append(entry["title"])
            else:
                items.append(entry["row"]["path"])
                if name != "" and entry["row"]["path"] == name:
                    if (not self.selected_row or
                            entry["cached"] == want_cached):
                        self.index = i
                        self.selected_row = entry["row"]
                        self.selected_cached = entry["cached"]
        self.hover_row = -1
        self.files.items = items
        self.files.selected = self.index
        self._sync_controls()
        self.host.win.layout()
        self.host.win.invalidate()

    def select(self, index):
        if index < 0 or index >= len(self.display_rows):
            return
        entry = self.display_rows[index]
        if entry["type"] == "section":
            if entry["section"] == "staged":
                self.staged_open = not self.staged_open
            else:
                self.work_open = not self.work_open
            self.render("")
            return
        self.index = index
        self.selected_row = entry["row"]
        self.selected_cached = entry["cached"]
        self.cached = entry["cached"]
        self._sync_controls()
        self.host.win.invalidate()
        self.host.open_change(self.repo, entry["row"], entry["cached"])

    def switch(self, cached):
        if cached != self.cached:
            self.cached = cached
            self.render("")
            self.host.open_change("", None, False)

    def show_work(self, ev):
        self.work_open = True
        self.render("")

    def show_staged(self, ev):
        self.staged_open = True
        self.render("")

    def refresh(self, ev):
        if self.job or self.dialog is not None or not self.panel.visible or self.host.closing:
            return
        if not self.executable:
            self.note.text = "找不到 Git，请检查安装和 PATH"
            self.host.win.invalidate()
            return
        if not self.cwd or not os.path.isdir(self.cwd):
            self.note.text = "请先选择项目目录"
            return
        self.feedback = ""
        if self.repo:
            self.run("status", _status_args())
        else:
            self.run("root", ["rev-parse", "--show-toplevel"])

    def tick(self, ev):
        self.timer = False
        if self.panel.visible and not self.host.closing:
            if not self.job and self.dialog is None and self.repo:
                self.run("poll", _status_args())
            self.schedule()

    def schedule(self):
        if not self.timer and self.panel.visible and self.repo:
            self.timer = True
            self.host.win.after(5000, self.tick)

    def run(self, job, args):
        self.job = job
        self.lines = []
        self.errors = []
        if job != "poll":
            self.note.text = "正在执行 Git 操作…" if job == "write" else "正在读取仓库…"
        # 每个参数独立传递，文件名按字面值匹配。禁止 Git 弹出终端输入请求。
        self.proc = process.open(self.executable, ["--no-pager", "--literal-pathspecs", "-c",
                                 "core.fsmonitor=false", "-c", "color.ui=false"] + args,
                                 self.repo or self.cwd, {"GIT_TERMINAL_PROMPT": "0", "GIT_MERGE_AUTOEDIT": "no"},
                                 self.event)
        if self.proc is None or self.proc.pid() <= 0:
            self.job = ""
            self.note.text = "无法启动 Git，请检查安装和 PATH"
            self.host.win.invalidate()
            return
        self.proc.close_stdin()

    def event(self, ev):
        if self.host.closing or self.proc is None or ev.get("pid") != self.proc.pid():
            return
        event = ev.get("event")
        if event == "stdout":
            self.lines.append(ev["text"])
            return
        if event == "stderr":
            self.errors.append(ev["text"])
            return
        if event != "exit":
            return
        job = self.job
        self.proc = None
        self.job = ""
        ok = ev["code"] == 0
        raw = "\n".join(self.lines)
        if job == "write":
            if ok:
                if self.pending_chain:
                    self.pending = self.pending_chain.pop(0)
                    self.run("write", self.pending)
                    return
                self.feedback = self.success
                if self.pending[0] == "commit" and self.message.text.strip() == self.pending[-1]:
                    self.message.text = ""
            else:
                self.feedback = "Git 操作失败"
                self.report("Git 操作失败", self.errors + self.lines)
            self.pending = []
            self.pending_chain = []
            self.host.on_git_write()
            self.run("status", _status_args())
            return
        if not ok:
            if job == "root" or job == "status" or job == "poll":
                self.repo = ""
                self.snapshot = ""
                self.branch = ""
                self.work = []
                self.staged = []
                self.feedback = "当前目录不是 Git 仓库或不可读"
                self.render("")
                self.host.open_change("", None, False)
            else:
                self.report("Git 查询失败", self.errors)
            return
        if job == "root":
            self.repo = raw.strip()
            self.run("status", _status_args())
            return
        if job == "refs":
            if not self.panel.visible:
                return
            branches = []
            self.refs = []
            for line in self.lines:
                ref = line.split(" ")[0]
                if ref == "refs/heads/" + self.branch or ref.endswith("/HEAD"):
                    continue
                branches.append(ref[11:] if ref.startswith("refs/heads/") else "远程 · " + ref[13:])
                self.refs.append(ref)
            if not branches:
                self.warn("没有其他可合并的分支")
                return
            self.prompt("merge", "选择要合入 " + self.branch + " 的分支", branches, "确认合并")
            return
        if job == "check" and raw == self.snapshot:
            self.run("write", self.pending)
            return
        if job == "poll" and raw == self.snapshot:
            return
        if job == "check":
            self.pending = []
            self.pending_chain = []
            self.feedback = "仓库已变化，请重新核对"
        name = self.selected_row["path"] if self.selected_row is not None else ""
        self.snapshot = raw
        self.branch, self.head, self.work, self.staged = parse_status(raw)
        if self.branch == "(detached)":
            self.branch = "分离 HEAD · " + self.head[:8]
        self.render(name)
        self.schedule()
        if self.panel.visible:
            if self.index >= 0:
                self.select(self.index)
            else:
                self.host.open_change("", None, False)

    def warn(self, text):
        self.note.text = text
        self.host.show_toast(text)

    def ready(self):
        if self.job or self.dialog is not None:
            self.warn("请等待当前 Git 操作完成")
            return False
        if not self.repo or not self.snapshot:
            self.warn("未找到可用的 Git 仓库")
            return False
        return True

    def write(self, args, success):
        self.pending = args
        self.pending_chain = []
        self.success = success
        self.run("check", _status_args())

    def write_chain(self, commands, success):
        self.pending = commands[0]
        self.pending_chain = []
        for i in range(1, len(commands)):
            self.pending_chain.append(commands[i])
        self.success = success
        self.run("check", _status_args())

    def stage(self, ev):
        if not self.ready():
            return
        if self.selected_row is None:
            self.warn("请先选择一个文件")
            return
        self._apply_stage(self.selected_row, self.selected_cached)

    def _apply_stage(self, row, cached):
        args = stage_args(cached, self.head == "(initial)", row)
        if not cached and row["kind"] == "!":
            self.prompt("resolve", "确认已解决冲突并暂存？", [row["path"]], "标为已解决")
            return
        self.write(args, "已取消暂存" if cached else "已暂存")

    def stage_all(self, ev):
        if not self.ready():
            return
        if not self.work:
            self.warn("没有待暂存的更改")
            return
        paths = []
        for row in self.work:
            if row["kind"] == "!":
                self.warn("请先逐个检查并解决冲突")
                return
            paths.append(row["path"])
        title = "暂存全部更改"
        self.prompt("stage_all", title + " · 整个仓库", paths, title)

    def unstage_all(self, ev):
        if not self.ready():
            return
        if not self.staged:
            return
        paths = []
        for row in self.staged:
            paths.append(row["path"])
        title = "取消全部暂存"
        self.prompt("unstage_all", title + " · 整个仓库", paths, title)

    def commit(self, ev):
        if not self.ready():
            return
        for row in self.work:
            if row["kind"] == "!":
                self.warn("请先解决冲突并暂存")
                return
        self.summary = self.message.text.strip()
        if not self.summary:
            self.warn("请先输入提交说明")
            return
        if not self.work and not self.staged:
            self.warn("没有可提交的更改")
            return
        # 点击提交直接自动暂存全部更改并提交，不再弹确认窗口。
        self.write_chain([["add", "-A", "--", "."], ["commit", "-m", self.summary]],
                         "已提交到 " + self.branch)

    def merge(self, ev):
        if not self.ready():
            return
        if self.head == "(initial)" or self.branch.startswith("分离 HEAD"):
            self.warn("请先切换到有提交记录的分支")
            return
        for row in self.work:
            if row["kind"] != "U":
                self.warn("请先提交当前更改再合并")
                return
        if self.staged:
            self.warn("请先提交已暂存的更改")
            return
        self.run("refs", ["for-each-ref", "--format=%(refname)", "refs/heads/", "refs/remotes/"])

    def report(self, title, lines):
        details = []
        for line in lines:
            for i in range(0, len(line), 55):
                details.append(line[i:i + 55])
        self.prompt("error", title, details, "关闭")

    def prompt(self, action, title, lines, caption):
        self.action = action
        self.content = ui.load("layouts/git_confirm")
        self.content.find("question").text = title
        self.content.find("repo").text = self.repo
        self.entries = self.content.find("entries")
        self.entries.items = lines
        self.entries.selected = -1
        self.content.find("cancel").visible = action != "error"
        self.content.find("cancel").on_click = self.cancel
        self.content.find("confirm").text = caption
        self.content.find("confirm").on_click = self.confirm
        window = ui.window("源代码管理")
        if self.host.app_icon is not None:
            window.icon = self.host.app_icon
        window.owner = self.host.win
        window.width = 548
        window.height = 320
        window.center_on_screen = True
        window.resizable = False
        window.maximizable = False
        window.set_content(self.content)
        window.key = self.key
        window.close = self.cancel
        if window.present():
            self.dialog = window
            self.host.win.enabled = False
        else:
            self.warn("无法打开 Git 确认窗口")

    def key(self, ev):
        if ev[0] == "Escape":
            self.cancel(ev)

    def cancel(self, ev):
        window = self.dialog
        if window is not None:
            self.dialog = None
            self.host.win.enabled = True
            window.close()
            self.note.text = self.feedback or (
                (self.branch + " · " + os.path.basename(self.repo))
                if self.repo and self.branch else os.path.basename(self.repo))

    def confirm(self, ev):
        if self.dialog is None:
            return
        if self.action == "merge":
            index = self.entries.selected
            if index < 0 or index >= len(self.refs):
                self.content.find("question").text = "请先选择要合入 " + self.branch + " 的分支"
                return
            ref = self.refs[index]
        self.cancel(ev)
        if self.action == "commit":
            self.write(["commit", "-m", self.summary], "已提交到 " + self.branch)
        elif self.action == "merge":
            self.write(["merge", "--no-edit", "--", ref], "已合并到 " + self.branch)
        elif self.action == "resolve":
            if self.selected_row is not None:
                self.write(stage_args(False, False, self.selected_row), "已标记解决")
        elif self.action == "stage_all":
            self.write(stage_args(False, self.head == "(initial)", None),
                       "已全部暂存")
        elif self.action == "unstage_all":
            self.write(stage_args(True, self.head == "(initial)", None),
                       "已取消全部暂存")
        elif self.action == "all":
            self.write(stage_args(self.cached, self.head == "(initial)", None),
                       "已取消全部暂存" if self.cached else "已全部暂存")
