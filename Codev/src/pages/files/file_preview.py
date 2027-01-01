"""文件内容预览区背景、提示条与占位绘制。"""

import src.common as common
import src.file_helpers as file_helpers



class FilePreview:
    """文件内容预览区背景、提示条与占位绘制。"""

    def __init__(self, app):
        self.app = app

    def paint_file_preview(self, p, width, height):
        right = width - 4
        geo = file_helpers._file_preview_geometry(width, height, self.app._sidebar_value())
        x = geo["x"]
        w = geo["w"]
        body_y = geo["body_y"]
        body_h = geo["body_h"]
        node = self.app.current_file
        if node is None or node["dir"]:
            tip = "从左侧选择一个文件查看内容"
            if self.app.nav_mode == "git":
                tip = "选择左侧的更改以查看差异"
                if not self.app.scm.repo:
                    tip = "正在读取仓库…" if self.app.scm.job else "请选择 Git 仓库中的项目"
                elif not self.app.scm.rows:
                    tip = "没有待暂存的更改"
            p.text(tip, 317,
                   body_y + body_h // 2 - 12,
                   right - 317, 24, 13, common.TEXT_MUTED, "center")
            return

        state = file_helpers._file_preview_state(node, self.app.file_mode, geo)
        view = state["view"]
        # 编辑区直接铺满右侧内容区，无卡片/描边，底色来自当前主题；
        # 不支持格式的提示页固定浅色底，保证深色主题下提示文字可读。
        edit_bg = self.app.editor_background
        if view == "prompt":
            edit_bg = "#FFFFFF"
        p.fill_rect(x, body_y, w, body_h - 8, edit_bg)
        corner = [5, 3, 2, 2, 1, 1, 1, 0]
        for i in range(8):
            p.fill_rect(x, body_y + body_h - 8 + i, w - corner[i], 1,
                        edit_bg)

        content_y = body_y
        content_bottom = body_y + body_h

        if not state["supported"] and view not in ["audio", "image", "video"]:
            p.fill_rect(x, content_y, w, geo["notice_h"] - 1, "#FFF7E8")
            p.fill_rect(x, content_y + geo["notice_h"] - 1, w, 1,
                        "#F0E0C0")

        if not state["supported"] and view not in ["audio", "image", "video"]:
            ext = file_helpers._file_ext(node["name"]).upper()
            if ext == "":
                ext = "未知"
            picture = "photo" in file_helpers._file_views(node)
            label = ("图片（" if picture else "不支持的格式（") + ext + "）· "
            if view == "text":
                label = label + "当前以文本形式打开"
            elif view == "hex":
                label = label + "当前以十六进制形式打开"
            else:
                label += "右上角查看图片" if picture else "请选择打开方式"
            if view != "prompt" and node.get("size", 0) > common.MAX_HEX_PREVIEW:
                label = label + " · 仅预览前 64 KB"
            label_w = w - 310
            if label_w < 80:
                label_w = 80
            p.text(label, x + 14, content_y + 10, label_w, 20, 12,
                   "#8A5A00", "left")
            buttons = file_helpers._file_notice_buttons(geo, content_y)
            for b in buttons:
                active = b["key"] == view
                hovered = self.app.hover == "file_btn_" + b["key"]
                fill = "#FFFFFF"
                ink = "#34363A"
                if active:
                    fill = common.PRIMARY_HOVER if hovered else common.PRIMARY
                    ink = "#FFFFFF"
                elif hovered:
                    fill = "#F0F3F8"
                p.fill_round_rect(b["x"], b["y"], b["w"], b["h"], 5, fill)
                if not active:
                    p.stroke_round_rect(b["x"], b["y"], b["w"], b["h"], 5, 1,
                                        "#D8DCE3")
                p.text(b["text"], b["x"], b["y"], b["w"], b["h"], 12, ink,
                       "center")
            if view == "prompt":
                top = state["view_top"]
                mid = top + (content_bottom - top) // 2
                notice = "点击右上角的图片图标查看大图" if picture else "该文件格式不支持直接预览"
                p.text(notice, x + 24, mid - 32, w - 48,
                       24, 14, common.TEXT_BODY, "center")
                p.text("请选择“以文本形式打开”或“以十六进制形式打开”查看原始内容",
                       x + 24, mid - 2, w - 48, 22, 13, "#6B7280", "center")
        if view not in ["prompt", "audio", "image", "video"] and node.get(view) is None:
            label = "读取文件失败"
            if "change" in node:
                label = "此版本无法对比，可能为二进制文件或超过 8 MB"
            elif node.get("deleted", False):
                label = "文件已删除，无法预览此版本"
            if node.get(view + "_loading", False):
                label = "正在读取文件…"
            p.text(label, x, state["view_top"] + state["view_h"] // 2 - 12,
                   w, 24, 13, common.TEXT_MUTED, "center")
        # 其余情况由上层透明的 CodeEditor 绘制正文、行号与滚动条。
        return
