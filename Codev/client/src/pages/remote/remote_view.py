"""远程工作区复用主窗口侧栏宽度、导航按钮与聊天渲染器。"""

from src.common import CHAT_CONTENT_MAX_WIDTH, _input_top, _px
from src.pages.remote.content_pane import ContentPane
from src.ui_controls import chat_view


class RemoteView(ContentPane):
    def __init__(self, workspace):
        self.ws = workspace
        self.app = workspace.app
        self.root = self.app.remote_pane
        self.chat = chat_view()
        self.chat.font_size = _px(14)
        self.chat.line_height = _px(23)
        self.chat.pad_y = _px(16)
        self.chat.selectable = True
        self.chat.background = "#FFFFFF"
        self.chat.border_width = 0
        self.root.add(self.chat)
        workspace.attachments.mount(self.root)
        self.root.find("preview").read_only = True
        self.root.find("rows").on_select = workspace.select
        self.root.find("prompt").on_submit = workspace.submit
        self.root.find("switch").on_click = self.app.project_menu_page.on_project_switch
        self.root.find("new").on_click = workspace.new_or_back
        self.root.find("local").on_click = workspace.back_local
        self.root.find("refresh").on_click = workspace.refresh
        self.root.find("older").on_click = workspace.older
        self.root.find("send").on_click = workspace.submit
        self.root.find("attach").on_click = workspace.attachments.browse
        self.root.find("stop").on_click = workspace.cancel
        self.root.find("model").on_click = workspace.models_menu
        self.root.find("approve").on_click = workspace.allow
        self.root.find("deny").on_click = workspace.deny

    def layout(self):
        if self.app.nav_mode != "remote" or not self.ws.peer:
            return
        width, height = self.app.design_client_size()
        self.fit(width, height)
        left = self.app._content_x()
        chat = self.ws.tab == "chat"
        files = self.ws.tab == "files"
        hosted = bool(self.ws.hosted)
        self.place("switch", 72, 42, left - 130, 32)
        self.place("new", left - 48, 42, 36, 32, not hosted and (chat or files))
        self.place("section", 76, 82, left - 90, 24)
        self.place("rows", 68, 110, left - 76, height - 166)
        self.place("local", 72, height - 46, left - 84, 32)
        self.place("header", left + 18, 42, width - left - 190, 30)
        self.place("refresh", width - 81, 42, 62, 30)
        self.root.find("refresh").text = "管理" if hosted else "刷新"
        self.place("older", width - 175, 42, 86, 30, chat and self.ws.cursor > 0)
        self.place("preview", left + 3, 81, width - left - 12, height - 132, not chat)
        self.chat.visible = chat
        iw = min(CHAT_CONTENT_MAX_WIDTH, width - left - 36)
        x = left + (width - left - iw) // 2
        top = _input_top(height)
        running = self.ws.running()
        interactive = running and self.ws.can_run() and bool(self.ws.active.get("interactive"))
        approval = interactive and bool(self.ws.active.get("approval"))
        extra = 39 if approval and iw < 340 else 0
        top = top - extra
        shift = self.ws.attachments.layout(x, top, iw, chat, 60, 32)
        if chat:
            self.position(self.chat, left + 2, 80, width - left - 10, max(50, top - 118 - shift))
            self.chat.pad_x = _px(max(14, x - left))
        self.place("status", x, top - 32 - shift if chat else height - 46, iw, 26)
        self.place("prompt", x, top, iw, 103, chat)
        y = top + 113
        self.place("model", x, y, min(220, iw - 138), 32, chat and not running and not hosted)
        self.place("deny", x, y, 54, 32, chat and approval)
        self.place("approve", x + 60, y, 105, 32, chat and approval)
        y = y + extra
        space = 151 if interactive else 82
        self.place("attach", x + iw - space - 42, y, 32, 32,
                   chat and self.ws.can_run() and (not approval or extra or iw >= 368))
        self.root.find("attach").enabled = not self.ws.sending
        self.place("stop", x + iw - 151, y, 61, 32, chat and interactive)
        self.place("send", x + iw - 82, y, 82, 32, chat)
        send = self.root.find("send")
        send.enabled = self.ws.can_run() and not self.ws.sending and (not running or bool(self.ws.active.get("interactive")))
        label = "发送副本" if self.ws.attachments.items and not hosted else "发送"
        send.text = "发送中…" if self.ws.sending else label
        self.root.find("prompt").read_only = not self.ws.can_run()
        self.root.find("new").text = "＋" if chat else "↑"
        self.root.find("switch").text = self.ws.project
        self.root.find("model").text = self.ws.choice.get("model", "执行端默认模型")
        self.root.find("section").text = "会话" if chat else ("项目文件 · 只读" if files else "Git · 只读")
        if hosted:
            self.root.find("section").text = "当前会话"
        self.app.win.layout()
        self.app.win.invalidate()
