"""源代码管理。通过 Git 短状态区分 HEAD、暂存区和工作区，写操作仅由按钮触发。"""

import os
import os.path
import process
import ui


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
        self.message = self.panel.find("message")
        self.note = self.panel.find("note")
        self.panel.find("refresh").on_click = self.refresh
        self.panel.find("commit").on_click = self.commit
        self.panel.find("merge").on_click = self.merge
        self.panel.find("work").on_click = self.show_work
        self.panel.find("staged").on_click = self.show_staged
        self.panel.find("stage").on_click = self.stage
        self.panel.find("all").on_click = self.stage_all
        self.cwd = ""
        self.repo = ""
        self.drafts = {}
        self.proc = None
        self.job = ""
        self.dialog = None
        self.rows = []
        self.work = []
        self.staged = []
        self.index = -1
        self.cached = False
        self.branch = ""
        self.head = ""
        self.snapshot = ""
        self.pending = []
        self.feedback = ""
        self.timer = False
        self.host.root.add(self.panel)

    def layout(self, height):
        self.panel.height = height - 106
        self.files.height = max(50, height - 350)
        self.note.y = height - 132

    def make_row(self, index):
        return ui.load("layouts/git_row")

    def bind_row(self, view, index, text):
        if index < 0 or index >= len(self.rows):
            return
        row = self.rows[index]
        path = row["path"]
        kind = row["kind"]
        color = self.colors.get(kind, "#34363A")
        view.find("name").text = os.path.basename(path)
        view.find("name").foreground = color
        view.find("path").text = os.path.dirname(path) or "根目录"
        view.find("kind").text = kind
        view.find("kind").foreground = color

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

    def render(self, name):
        self.rows = self.staged if self.cached else self.work
        self.index = -1
        paths = []
        for row in self.rows:
            if name == row["path"]:
                self.index = len(paths)
            paths.append(row["path"])
        self.files.items = paths
        self.files.selected = self.index
        self.panel.find("branch").text = self.branch or "未检测到 Git 仓库"
        for key, title, count in [("work", "更改", len(self.work)), ("staged", "已暂存", len(self.staged))]:
            tab = self.panel.find(key)
            active = self.cached == (key == "staged")
            tab.text = title + "  " + str(count)
            tab.background = "#FFFFFF" if active else "#DADDE2"
            tab.foreground = "#195FC8" if active else "#525967"
            tab.hover_background = "#F6F8FB"
        self.panel.find("stage").text = "取消暂存" if self.cached else "暂存选中"
        self.panel.find("all").text = "全部取消暂存" if self.cached else "暂存全部"
        self.panel.find("commit").text = "提交已暂存 (" + str(len(self.staged)) + ")"
        self.note.text = self.feedback or ("仓库 · " + os.path.basename(self.repo) if self.repo else "")
        self.host.win.layout()
        self.host.win.invalidate()

    def select(self, index):
        if index >= 0 and index < len(self.rows):
            self.index = index
            self.host.open_change(self.repo, self.rows[index], self.cached)

    def switch(self, cached):
        if cached != self.cached:
            self.cached = cached
            self.render("")
            self.host.open_change("", None, False)

    def show_work(self, ev):
        self.switch(False)

    def show_staged(self, ev):
        self.switch(True)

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
                self.feedback = self.success
                if self.pending[0] == "commit" and self.message.text.strip() == self.pending[-1]:
                    self.message.text = ""
            else:
                self.feedback = "Git 操作失败"
                self.report("Git 操作失败", self.errors + self.lines)
            self.pending = []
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
            self.feedback = "仓库已变化，请重新核对"
        name = self.rows[self.index]["path"] if self.index >= 0 else ""
        self.snapshot = raw
        self.branch, self.head, self.work, self.staged = parse_status(raw)
        if self.branch == "(detached)":
            self.branch = "分离 HEAD · " + self.head[:8]
        if not self.work and self.staged:
            self.cached = True
        elif not self.staged:
            self.cached = False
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
        self.success = success
        self.run("check", _status_args())

    def stage(self, ev):
        if not self.ready():
            return
        if self.index < 0:
            self.warn("请先选择一个文件")
            return
        row = self.rows[self.index]
        args = stage_args(self.cached, self.head == "(initial)", row)
        if row["kind"] == "!":
            self.prompt("resolve", "确认已解决冲突并暂存？", [row["path"]], "标为已解决")
            return
        self.write(args, "已取消暂存" if self.cached else "已暂存")

    def stage_all(self, ev):
        if not self.ready() or not self.rows:
            return
        paths = []
        for row in self.rows:
            if row["kind"] == "!":
                self.warn("请先逐个检查并解决冲突")
                return
            paths.append(row["path"])
        title = "取消全部暂存" if self.cached else "暂存全部更改"
        self.prompt("all", title + " · 整个仓库", paths, title)

    def commit(self, ev):
        if not self.ready():
            return
        for row in self.work:
            if row["kind"] == "!":
                self.warn("请先解决冲突并暂存")
                return
        if not self.staged:
            self.warn("请先暂存需要提交的更改")
            return
        self.summary = self.message.text.strip()
        if not self.summary:
            self.warn("请先输入提交说明")
            return
        paths = []
        for row in self.staged:
            paths.append(row["kind"] + "   " + row["path"])
        self.prompt("commit", "提交到 " + self.branch + " · " + self.summary, paths, "确认提交")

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
            self.note.text = self.feedback or "仓库 · " + os.path.basename(self.repo)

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
            self.write(stage_args(False, False, self.rows[self.index]), "已标记解决")
        elif self.action == "all":
            self.write(stage_args(self.cached, self.head == "(initial)", None),
                       "已取消全部暂存" if self.cached else "已全部暂存")
