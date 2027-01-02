"""独立的接入和共享清单。只保存用户勾选的来源和模型 ID。"""

import json
import os.path

import process
import ui

from src.common import _px


class ModelColumn:
    def __init__(self, panel, key, title):
        self.panel = panel
        self.title = title
        self.label = panel.page.root.find(key + "Title")
        self.view = panel.page.root.find(key + "Models")
        self.view.row_factory = self.make
        self.view.on_bind = self.bind
        self.view.on_select = self.toggle
        self.rows = []
        self.changed = False

    def make(self, index):
        return ui.load("layouts/model_pick_row")

    def fill(self, sources, selected):
        self.rows = []
        self.changed = False
        names = []
        for source in sources:
            key = source["id"]
            for model in source.get("models", []):
                mid = model if isinstance(model, str) else model["id"]
                self.rows.append([key, mid, source.get("name") or key, mid in selected.get(key, [])])
                names.append(mid)
        self.view.selected = -1
        self.view.items = names
        self.view.scroll = 0
        self.update()

    def bind(self, view, index, item):
        if index < 0 or index >= len(self.rows):
            return
        row = self.rows[index]
        check = view.find("pickCheck")
        check.text = "✓" if row[3] else ""
        check.background = "#226CE7" if row[3] else "#FFFFFF"
        check.border_color = "#226CE7" if row[3] else "#C5CCD8"
        view.find("pickName").text = row[1]
        view.find("pickId").text = row[2]
        width = max(60, self.view.width - _px(56))
        view.find("pickName").width = width
        view.find("pickId").width = width

    def update(self):
        count = 0
        for row in self.rows:
            if row[3]:
                count = count + 1
        self.label.text = self.title + "  " + str(count) + " / " + str(len(self.rows))
        self.view.notify()

    def toggle(self, index):
        if index < 0 or index >= len(self.rows) or self.panel.proc is not None:
            return
        self.rows[index][3] = not self.rows[index][3]
        self.changed = True
        self.view.selected = -1
        self.update()
        self.panel.dirty = True
        self.panel.page.layout()
        self.panel.page.app.win.invalidate()

    def choices(self):
        data = {}
        for row in self.rows:
            if row[3]:
                if row[0] not in data:
                    data[row[0]] = []
                data[row[0]].append(row[1])
        return data


class ModelPanel:
    def __init__(self, page):
        self.page = page
        self.links = page.manager.links
        self.incoming = ModelColumn(self, "in", "接入本机聊天")
        self.outgoing = ModelColumn(self, "out", "允许对方调用")
        self.save = page.root.find("applyModels")
        self.save.on_click = self.apply
        self.proc = None
        self.identity = ""
        self.dirty = False
        self.visible = False
        self.restore_peer = ""

    def select(self, device):
        peer = device["id"]
        self.visible = (self.page.host.online and device.get("paired") and
                        device["kind"] == "agent" and peer != "local")
        if not self.visible:
            self.identity = ""
            return
        access = self.links.access.get(peer, {})
        info = self.links.catalog.get(peer, {})
        identity = peer + device["epoch"]
        if self.identity != identity or not self.dirty:
            self.identity = identity
            self.dirty = False
            self.outgoing.fill(self.page.app.model_store.get("providers", []), access.get("shares", {}))
        if not self.dirty or not self.incoming.changed:
            self.incoming.fill(info.get("sources", []), access.get("imports", {}))
        empty = "对方还没有向你共享模型"
        if info.get("loading"):
            empty = "正在读取共享模型…"
        elif info.get("error"):
            empty = "请确认双方已配对并更新客户端"
        self.page.root.find("inEmpty").text = empty
        self.page.root.find("outEmpty").text = "请先在设置中添加模型服务"

    def layout(self, x, y, width, height):
        page = self.page
        show = self.visible
        w = (width - 24) // 2
        right = x + w + 24
        hint = "左侧模型可在本机聊天中选择。右侧模型仅向这台设备开放，调用会使用本机额度。"
        access = self.links.access.get(page.selected, {})
        if self.proc is not None:
            hint = "正在保存…"
        elif not self.links.transport:
            hint = "服务器未启用模型隧道，请检查 FRP 配置。"
        elif self.dirty:
            hint = "保存后会重新连接网关。仅对当前设备生效，其他设备的权限不变。"
        elif access.get("invalid"):
            hint = "本机模型或地址已变化，原共享已停用。请重新确认并保存。"
        page.root.find("modelHint").text = hint
        enabled = self.links.transport and self.proc is None and (self.dirty or access.get("invalid"))
        self.save.enabled = bool(enabled)
        self.save.background = "#226CE7" if enabled else "#E6EBF1"
        self.save.foreground = "#FFFFFF" if enabled else "#647389"
        page.place("modelRule", x, y, width, 1, show)
        page.place("modelTitle", x, y + 18, width - 116, 25, show)
        page.place("modelHint", x, y + 48, width, 24, show)
        page.place("applyModels", x + width - 100, y + 13, 100, 32, show)
        page.place("inTitle", x, y + 88, w, 24, show)
        page.place("outTitle", right, y + 88, w, 24, show)
        page.place("inModels", x, y + 121, w, height - y - 147, show)
        page.place("outModels", right, y + 121, w, height - y - 147, show)
        page.place("inEmpty", x + 12, y + 136, w - 24, 26, show and not self.incoming.rows)
        page.place("outEmpty", right + 12, y + 136, w - 24, 26, show and not self.outgoing.rows)
        if show:
            self.incoming.view.notify()
            self.outgoing.view.notify()

    def apply(self, ev):
        page = self.page
        if not self.visible or not self.save.enabled or self.proc is not None:
            return
        if not page.manager.connected(page.selected, page.epoch):
            page.app.show_toast("设备状态已改变，请刷新")
            return
        if page.app.codex.current_run() is not None:
            page.app.show_toast("请在当前任务完成后保存模型共享设置")
            return
        access = self.links.access.get(page.selected, {})
        data = {}
        if self.incoming.changed:
            data["imports"] = self.incoming.choices()
        if self.outgoing.changed or access.get("invalid"):
            data["shares"] = self.outgoing.choices()
        exe = page.host.executable()
        try:
            self.target = page.selected
            args = ["model-access", page.host.path, self.target]
            self.proc = process.open(exe, args, os.path.dirname(exe), {}, self.event)
            if self.proc is not None and self.proc.pid() > 0:
                self.proc.write(json.dumps(data) + "\n")
                self.proc.close_stdin()
                page.layout()
                page.app.win.invalidate()
                return
        except Exception:
            pass
        self.proc = None
        page.app.show_toast("无法保存模型共享设置")

    def event(self, ev):
        if self.proc is None or ev.get("pid") != self.proc.pid() or ev.get("event") != "exit":
            return
        self.proc = None
        if ev.get("code") == 0:
            self.dirty = False
            if self.target == self.page.selected:
                self.restore_peer = self.target
            self.page.app.show_toast("已保存，正在重新连接设备")
        else:
            self.page.app.show_toast("保存失败，请检查配对、模型和服务地址")
        self.page.layout()
        self.page.app.win.invalidate()
