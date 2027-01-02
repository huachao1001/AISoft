"""Shared desktop composer attachment strip. Drafts retain only local paths and small previews."""

import os
import os.filedialog
import os.path

import agentui
import fs
import ui

import src.common as common
from src.agent.attachments import is_image


def size_label(n):
    if n >= 1048576:
        return str(int(n * 10 / 1048576) / 10) + " MB"
    if n >= 1024:
        return str(int(n / 1024)) + " KB"
    return str(n) + " B"


class AttachmentStrip:
    def __init__(self, app, remote=None):
        self.app = app
        self.remote = remote
        self.items = []
        self.offset = 0
        self.view = None
        self.temporary = []
        self.x = 0
        self.width = 1

    def mount(self, parent):
        view = ui.view()
        view.visible = False
        view.background = "transparent"
        view.border_width = 0
        view.blocks_mouse = True
        view.on_paint = self.paint
        view.on_click = self.click
        view.on_wheel = self.wheel
        parent.add(view)
        self.view = view

    def height(self):
        if not self.items:
            return 0
        for item in self.items:
            if item["kind"] == "image":
                return 94
        return 58

    def layout(self, x, y, width, visible, parent_x=0, parent_y=0):
        self.x = x + 10
        self.width = width - 20
        self.view.visible = bool(visible and self.items)
        if not self.view.visible:
            return 0
        self.view.x = common._px(self.x - parent_x)
        self.y = y + 5 - self.height()
        self.view.y = common._px(self.y - parent_y)
        self.view.width = common._px(self.width)
        self.view.height = common._px(self.height() - 5)
        return self.height()

    def local_layout(self, height):
        if self.view is None:
            return
        top = common._input_top(height)
        self.layout(self.app.composer_box_x, top, self.app.composer_box_width, self.app.nav_mode == "chat")
        self.app.composer_input.y = common._px(top)
        self.app.composer_input.height = common._px(113)

    def refresh(self):
        if self.remote is not None:
            self.remote.layout()
        else:
            self.app.chat_composer.on_composer_input(self.app.composer_input.text)
            width, height = self.app.design_client_size()
            self.local_layout(height)
            self.app.chat_history._sync_chat_preview(width, height, False)
        self.app.win.layout()
        self.app.win.invalidate()

    def replace(self, items):
        self.items = items
        self.offset = 0
        if self.view is not None:
            self.refresh()

    def editable(self):
        if self.remote is None:
            return True
        return self.remote.tab == "chat" and self.remote.can_run() and not self.remote.sending

    def browse(self, ev=None):
        if not self.editable():
            return
        paths = os.filedialog.open("添加图片或文件", [], "", True)
        if paths:
            self.add(paths)

    def paste(self):
        if not self.editable():
            return
        if len(self.items) >= 32:
            self.app.show_toast("每条消息最多添加 32 个附件")
            return
        result = agentui.paste_attachments(os.path.join(self.app.temp_root, "pasted"))
        if isinstance(result, list):
            self.add(result)
        elif result:
            self.temporary.append(result)
            previous = len(self.items)
            self.add([result])
            if previous == len(self.items):
                self.release(result)
        else:
            self.app.show_toast("无法读取剪贴板中的图片或文件")

    def release(self, path):
        if path in self.temporary:
            try:
                os.remove(path)
                self.temporary.remove(path)
            except Exception:
                pass

    def cleanup(self):
        for path in self.temporary[:]:
            self.release(path)

    def add(self, paths):
        if not self.editable():
            self.app.show_toast("当前会话无法添加附件")
            return
        warning = ""
        added = False
        known = []
        for item in self.items:
            known.append(item["path"].lower())
        for path in paths:
            if len(self.items) >= 32:
                warning = "每条消息最多添加 32 个附件"
                break
            try:
                path = os.path.abspath(path)
                if path.lower() in known:
                    continue
                name = os.path.basename(path) or path
                kind = "folder"
                note = "文件夹"
                thumb = None
                if os.path.isfile(path):
                    size = os.path.getsize(path)
                    ext = name.split(".")[-1].lower()
                    kind = "file"
                    note = "文件 · " + size_label(size)
                    if is_image(path):
                        if size <= 0 or size > 12 * 1024 * 1024:
                            warning = "图片为空或超过 12 MB"
                            continue
                        thumb = ui.picture(fs.read_range(path, 0, size), 320)
                        if thumb is None:
                            warning = "图片无法解码，请检查文件"
                            continue
                        kind = "image"
                        note = ext.upper() + " · " + size_label(size)
                elif not os.path.isdir(path):
                    warning = "找不到拖入的文件或文件夹"
                    continue
                if path in self.temporary:
                    name = "粘贴的图片"
                self.items.append({"kind": kind, "path": path, "name": name,
                                   "note": note, "thumb": thumb})
                known.append(path.lower())
                added = True
            except Exception:
                warning = "附件不可用，请检查路径或权限"
        if added:
            self.offset = max(0, len(self.items) - self.geometry()[0])
            self.refresh()
        if warning:
            self.app.show_toast(warning)

    def geometry(self):
        interval = 134 if self.height() > 58 else 178
        count = max(1, self.width // interval)
        margin = 0
        if len(self.items) > count:
            margin = 25
            count = max(1, (self.width - 50) // interval)
        cell = min(interval + 34, (self.width - margin * 2) // count)
        self.offset = max(0, min(self.offset, len(self.items) - count))
        return [count, margin, cell]

    def wheel(self, ev):
        self.offset = self.offset + (1 if ev[0] < 0 else -1)
        self.geometry()
        self.view.invalidate()

    def click(self, ev):
        pos = self.app.design_pos(ev)
        x = pos[0] - self.x
        y = pos[1] - self.y
        count, margin, cell = self.geometry()
        if margin and (x < margin or x >= self.width - margin):
            self.offset = self.offset + (count if x >= self.width - margin else -count)
            self.geometry()
            self.view.invalidate()
            return
        i = (x - margin) // cell
        index = i + self.offset
        if i < 0 or i >= count or index >= len(self.items):
            return
        item = self.items[index]
        if x - margin - i * cell >= cell - 32 and y <= 29:
            if self.editable():
                self.items.pop(index)
                self.release(item["path"])
                self.refresh()
        elif item["kind"] == "image":
            self.app.chat_history._open_picture(item["path"].replace("\\", "/"))
        else:
            self.app.show_toast(item["path"])

    def paint(self, painter):
        p = common._ScaledPainter(painter)
        count, margin, cell = self.geometry()
        h = self.height() - 10
        if margin:
            p.text("‹", 0, 0, 22, h, 20, common.PRIMARY if self.offset else "#BAC3CC", "center")
            color = common.PRIMARY if self.offset + count < len(self.items) else "#BAC3CC"
            p.text("›", self.width - 22, 0, 22, h, 20, color, "center")
        for i in range(min(count, len(self.items) - self.offset)):
            item = self.items[i + self.offset]
            x = margin + cell * i
            w = cell - 6
            p.fill_round_rect(x, 2, w, h, 9, "#FFFFFF")
            p.stroke_round_rect(x, 2, w, h, 9, 1, "#DEE4ED")
            photo = item["thumb"]
            if photo is not None:
                ratio = min((w - 12.0) / max(1, photo.width), (h - 10.0) / max(1, photo.height))
                pw = max(1, int(photo.width * ratio))
                ph = max(1, int(photo.height * ratio))
                p.draw_image(photo, x + (w - pw) // 2, 2 + (h - ph) // 2, pw, ph, 0)
                p.ellipse(x + w - 24, 6, 20, 20, "#CE273342")
                p.text("×", x + w - 24, 4, 20, 22, 16, "#FFFFFF", "center")
            else:
                folder = item["kind"] == "folder"
                y = 2 + (h - 38) // 2
                p.fill_round_rect(x + 6, y, 36, 38, 7, "#FFF3D9" if folder else "#E9F1FF")
                icon = self.app.icons["icon_folder.svg" if folder else "icon_file.svg"]
                p.draw_image(icon, x + 13, y + 8, 22, 22, 0)
                label = common._fit_text_px(item["name"], 12, w - (73 if h < 60 else 54))
                p.text(label, x + 49, y, w - 51, 18, 12, "#1B283B", "left")
                p.text(item["note"], x + 49, y + 18, w - 51, 17, 10, "#65758A", "left")
                p.text("×", x + w - 25, 4, 23, 23, 16, "#5B6878", "center")
