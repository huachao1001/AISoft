"""设置页分类导航、通用偏好与关于信息页面。"""

import os

import src.common as common
import src.model_store as model_store
import src.theme as theme
from src.ui_utils import paint_action_button, paint_card

APP_NAME = "Codev"
APP_VERSION = "1.0.0"
APP_DESCRIPTION = "基于 AiPy 的微信风格桌面客户端"

THEME_ROW_H = 60
THEME_ROW_GAP = 10

SETTINGS_CATEGORIES = [
    {"key": "model", "title": "模型服务", "desc": "配置供应商与模型",
     "icon": "model"},
    {"key": "general", "title": "通用", "desc": "外观与使用偏好",
     "icon": "general"},
    {"key": "about", "title": "关于", "desc": "版本与应用信息",
     "icon": "about"},
]


class SettingsPage:
    """设置页分类导航与模型服务/通用/关于内容嵌入。"""

    def __init__(self, app):
        self.app = app

    def _category_key(self):
        try:
            key = self.app.settings_category
        except Exception:
            return "model"
        if key == "general" or key == "about" or key == "model":
            return key
        return "model"

    def header_title(self):
        key = self._category_key()
        if key == "general":
            return "通用"
        if key == "about":
            return "关于"
        return "模型服务"

    def _category_items(self):
        items = []
        y = 100
        i = 0
        while i < len(SETTINGS_CATEGORIES):
            raw = SETTINGS_CATEGORIES[i]
            items.append({
                "key": raw["key"],
                "title": raw["title"],
                "desc": raw["desc"],
                "icon": raw["icon"],
                "x": 72,
                "y": y,
                "w": 228,
                "h": 56,
            })
            y = y + 66
            i = i + 1
        return items

    def category_at(self, x, y):
        items = self._category_items()
        i = 0
        while i < len(items):
            item = items[i]
            if (x >= item["x"] and x < item["x"] + item["w"] and
                    y >= item["y"] and y < item["y"] + item["h"]):
                return item["key"]
            i = i + 1
        return ""

    def set_category(self, key):
        if key != "model" and key != "general" and key != "about":
            return False
        self.app.settings_category = key
        try:
            self.app.settings_theme_scroll = 0
        except Exception:
            pass
        try:
            self.app.hover = ""
        except Exception:
            pass
        return True

    def _theme_scroll(self):
        try:
            value = int(self.app.settings_theme_scroll)
        except Exception:
            return 0
        if value < 0:
            return 0
        return value

    def _panel_geometry(self, width, height):
        area_x = self.app._model_area_x()
        right = width - 4
        card_x = area_x + 8
        card_w = right - card_x - 12
        if card_w < 320:
            card_w = 320
        card_y = 84
        card_h = height - 30 - 8 - card_y
        if card_h < 260:
            card_h = 260
        return {
            "x": card_x,
            "y": card_y,
            "w": card_w,
            "h": card_h,
        }

    def _general_geometry(self, width, height):
        panel = self._panel_geometry(width, height)
        list_x = panel["x"] + 24
        list_w = panel["w"] - 48
        list_y = panel["y"] + 132
        list_h = panel["y"] + panel["h"] - 24 - list_y
        if list_h < 120:
            list_h = 120
        return {
            "x": panel["x"],
            "y": panel["y"],
            "w": panel["w"],
            "h": panel["h"],
            "list_x": list_x,
            "list_y": list_y,
            "list_w": list_w,
            "list_h": list_h,
        }

    def _theme_rows(self, width, height):
        g = self._general_geometry(width, height)
        choices = theme.theme_choices()
        step = THEME_ROW_H + THEME_ROW_GAP
        scroll = self._theme_scroll()
        rows = []
        i = 0
        while i < len(choices):
            rows.append({
                "choice": choices[i],
                "x": g["list_x"],
                "y": g["list_y"] + i * step - scroll,
                "w": g["list_w"],
                "h": THEME_ROW_H,
            })
            i = i + 1
        return g, rows

    def _about_open_button(self, width, height):
        panel = self._panel_geometry(width, height)
        return {
            "key": "settings_open_dir",
            "text": "打开配置目录",
            "x": panel["x"] + 28,
            "y": panel["y"] + panel["h"] - 58,
            "w": 124,
            "h": 32,
        }

    def settings_hover_target(self, x, y, width, height):
        key = self._category_key()
        if key == "general":
            g, rows = self._theme_rows(width, height)
            if (x < g["list_x"] or x >= g["list_x"] + g["list_w"] or
                    y < g["list_y"] or y >= g["list_y"] + g["list_h"]):
                return ""
            i = 0
            while i < len(rows):
                row = rows[i]
                if y >= row["y"] and y < row["y"] + row["h"]:
                    return "settings_theme_" + str(row["choice"]["key"])
                i = i + 1
            return ""
        if key == "about":
            button = self._about_open_button(width, height)
            if (x >= button["x"] and x < button["x"] + button["w"] and
                    y >= button["y"] and y < button["y"] + button["h"]):
                return "settings_open_dir"
        return ""

    def handle_settings_click(self, x, y, width, height):
        key = self._category_key()
        if key == "general":
            g, rows = self._theme_rows(width, height)
            if (x < g["list_x"] or x >= g["list_x"] + g["list_w"] or
                    y < g["list_y"] or y >= g["list_y"] + g["list_h"]):
                return False
            i = 0
            while i < len(rows):
                row = rows[i]
                if y >= row["y"] and y < row["y"] + row["h"]:
                    self._select_theme(row["choice"]["key"])
                    return True
                i = i + 1
            return False
        if key == "about":
            button = self._about_open_button(width, height)
            if (x >= button["x"] and x < button["x"] + button["w"] and
                    y >= button["y"] and y < button["y"] + button["h"]):
                self._open_data_dir()
                return True
        return False

    def handle_settings_wheel(self, delta, x, y, width, height):
        if delta == 0 or self._category_key() != "general":
            return False
        g, rows = self._theme_rows(width, height)
        if (x < g["list_x"] or x >= g["list_x"] + g["list_w"] or
                y < g["list_y"] or y >= g["list_y"] + g["list_h"]):
            return False
        step = THEME_ROW_H + THEME_ROW_GAP
        move = abs(delta) * step // 120
        if move < 1:
            move = 1
        if delta > 0:
            move = -move
        total = len(rows) * step - THEME_ROW_GAP
        max_scroll = total - g["list_h"]
        if max_scroll < 0:
            max_scroll = 0
        before = self._theme_scroll()
        after = common._clamp(before + move, 0, max_scroll)
        if after == before:
            return False
        self.app.settings_theme_scroll = after
        return True

    def _select_theme(self, key):
        if not theme.save_theme_selection(key):
            self.app.show_toast("主题切换失败")
            return
        # 重新读取主题配置，让文件编辑器与聊天代码块立即使用新配色。
        try:
            self.app.file_editor._load_highlight_config()
        except Exception:
            pass
        name = key
        choices = theme.theme_choices()
        i = 0
        while i < len(choices):
            if choices[i].get("key", "") == key:
                name = choices[i].get("name", key)
                break
            i = i + 1
        self.app.win.invalidate()
        self.app.show_toast("已切换主题：" + name)

    def _open_data_dir(self):
        path = model_store.data_dir()
        if not os.path.isdir(path):
            try:
                os.makedirs(path)
            except Exception:
                pass
        if not os.launch("explorer.exe", '"' + path + '"'):
            self.app.show_toast("无法打开配置目录")

    def _paint_settings_icon(self, p, name, cx, cy, color):
        if name == "model":
            p.stroke_round_rect(cx - 8, cy - 8, 16, 16, 4, 1.5, color)
            p.fill_round_rect(cx - 3, cy - 3, 6, 6, 1.5, color)
            for offset in (-3, 3):
                p.fill_round_rect(cx + offset - 1, cy - 12, 2, 4, 1, color)
                p.fill_round_rect(cx + offset - 1, cy + 8, 2, 4, 1, color)
                p.fill_round_rect(cx - 12, cy + offset - 1, 4, 2, 1, color)
                p.fill_round_rect(cx + 8, cy + offset - 1, 4, 2, 1, color)
        elif name == "general":
            for dx, dy in ((-7.5, -7.5), (0.5, -7.5), (-7.5, 0.5), (0.5, 0.5)):
                p.fill_round_rect(cx + dx, cy + dy, 7, 7, 2.2, color)
        else:
            p.ellipse(cx - 9, cy - 9, 18, 18, color)
            p.fill_round_rect(cx - 1.2, cy - 5, 2.4, 2.4, 1.2, "#FFFFFF")
            p.fill_round_rect(cx - 1.2, cy - 1.2, 2.4, 6.4, 1.2, "#FFFFFF")

    def _paint_settings_category(self, p, item, active, hovered):
        x = item["x"]
        y = item["y"]
        w = item["w"]
        h = item["h"]
        if active:
            p.fill_round_rect(x, y + 2, w, h, 14, "#0D000000")
            paint_card(p, x, y, w, h, 13, "#FFFFFF", "#DEE7F4")
            tile_fill = "#E8F1FF"
            icon_color = common.PRIMARY
            title_color = "#173B66"
            desc_color = "#70829B"
        elif hovered:
            paint_card(p, x, y, w, h, 13, "#F8FAFE", "#C7D6EE")
            tile_fill = "#E5E6EA"
            icon_color = "#69707C"
            title_color = "#3E434C"
            desc_color = "#8C9099"
        else:
            paint_card(p, x, y, w, h, 13, "#F2F2F4", "#DDDEE2")
            tile_fill = "#E5E6EA"
            icon_color = "#69707C"
            title_color = "#3E434C"
            desc_color = "#8C9099"
        p.fill_round_rect(x + 24, y + 11, 32, 32, 9, tile_fill)
        self._paint_settings_icon(p, item["icon"], x + 40, y + 27, icon_color)
        p.text(item["title"], x + 68, y + 8, w - 80, 20, 13,
               title_color, "left")
        p.text(item["desc"], x + 68, y + 28, w - 80, 16, 10,
               desc_color, "left")

    def _paint_theme_row(self, p, row, current_key, hover):
        choice = row["choice"]
        x = row["x"]
        y = row["y"]
        w = row["w"]
        h = row["h"]
        selected = choice.get("key", "") == current_key
        hovered = hover == "settings_theme_" + str(choice.get("key", ""))
        if selected:
            paint_card(p, x, y, w, h, 12, "#F1F6FF", common.PRIMARY)
        elif hovered:
            paint_card(p, x, y, w, h, 12, "#FFFFFF", "#B9CFF3")
        else:
            paint_card(p, x, y, w, h, 12, "#FFFFFF", "#E6E9EF")
        px = x + 16
        py = y + 10
        p.fill_round_rect(px, py, 40, 40, 10,
                          str(choice.get("background", "#FFFFFF")))
        p.stroke_round_rect(px, py, 40, 40, 10, 1, "#DDE2EA")
        p.fill_round_rect(px + 8, py + 10, 18, 4, 2,
                          str(choice.get("keyword", "#0000FF")))
        p.fill_round_rect(px + 8, py + 18, 24, 4, 2,
                          str(choice.get("string", "#A31515")))
        p.fill_round_rect(px + 8, py + 26, 14, 4, 2,
                          str(choice.get("comment", "#008000")))
        p.text(str(choice.get("name", "")), x + 70, y + 11, w - 190, 20, 13,
               common.TEXT_DARK, "left")
        kind = "自定义主题"
        if not choice.get("custom", False):
            kind = "内置主题"
        mode = "浅色"
        if choice.get("type", "light") == "dark":
            mode = "深色"
        p.text(kind + " · " + mode, x + 70, y + 33, w - 190, 16, 11,
               "#8C93A0", "left")
        if selected:
            pill_x = x + w - 80
            p.fill_round_rect(pill_x, y + 18, 64, 24, 12, common.PRIMARY)
            p.text("当前主题", pill_x, y + 18, 64, 24, 10, "#FFFFFF", "center")

    def _paint_general_page(self, p, width, height):
        g, rows = self._theme_rows(width, height)
        paint_card(p, g["x"], g["y"], g["w"], g["h"], 15,
                   "#F7F8FB", "#E9EDF4")
        p.text("通用", g["x"] + 24, g["y"] + 20, 160, 24, 16,
               common.TEXT_DARK, "left")
        p.text("外观与使用偏好", g["x"] + 24, g["y"] + 46, 240, 18, 11,
               "#8C93A0", "left")
        p.fill_rect(g["x"] + 24, g["y"] + 74, g["w"] - 48, 1, "#E7EBF2")
        p.text("编辑器主题", g["x"] + 24, g["y"] + 86, 200, 20, 13,
               common.TEXT_DARK, "left")
        p.text("用于文件编辑器和聊天代码块，点击后立即生效",
               g["x"] + 24, g["y"] + 106, g["w"] - 48, 16, 11,
               "#8C93A0", "left")
        p.push_clip(g["list_x"], g["list_y"], g["list_w"], g["list_h"])
        current = theme.current_theme_key()
        hover = ""
        try:
            hover = self.app.hover
        except Exception:
            hover = ""
        i = 0
        while i < len(rows):
            row = rows[i]
            if row["y"] + row["h"] >= g["list_y"] and \
                    row["y"] <= g["list_y"] + g["list_h"]:
                self._paint_theme_row(p, row, current, hover)
            i = i + 1
        p.pop_clip()

    def _paint_about_page(self, p, width, height):
        g = self._panel_geometry(width, height)
        paint_card(p, g["x"], g["y"], g["w"], g["h"], 15,
                   "#F7F8FB", "#E9EDF4")
        logo = None
        try:
            logo = self.app.icons.get("app_icon.png", None)
        except Exception:
            logo = None
        if logo is not None:
            p.draw_image(logo, g["x"] + 28, g["y"] + 28, 64, 64, 0)
        else:
            p.fill_round_rect(g["x"] + 28, g["y"] + 28, 64, 64, 16,
                              common.PRIMARY)
            p.text("C", g["x"] + 28, g["y"] + 28, 64, 64, 32,
                   "#FFFFFF", "center")
        p.text(APP_NAME, g["x"] + 112, g["y"] + 30, 260, 30, 22,
               common.TEXT_DARK, "left")
        p.text("版本 " + APP_VERSION, g["x"] + 112, g["y"] + 64, 260, 18, 12,
               "#8C93A0", "left")
        p.text(APP_DESCRIPTION, g["x"] + 112, g["y"] + 84, g["w"] - 140, 18, 12,
               "#5B6472", "left")
        p.fill_rect(g["x"] + 24, g["y"] + 124, g["w"] - 48, 1, "#E7EBF2")
        model_label = "Codex 默认模型"
        try:
            model_label = self.app.model_state._model_label()
        except Exception:
            model_label = "Codex 默认模型"
        rows = [
            ("应用名称", APP_NAME),
            ("版本", APP_VERSION),
            ("描述", APP_DESCRIPTION),
            ("配置目录", model_store.data_dir()),
            ("当前模型", str(model_label)),
        ]
        y = g["y"] + 146
        i = 0
        while i < len(rows):
            label = rows[i][0]
            value = rows[i][1]
            p.text(label, g["x"] + 28, y, 110, 20, 12, "#8C93A0", "left")
            p.text(common._fit_text_px(value, 12, g["w"] - 196),
                   g["x"] + 140, y, g["w"] - 168, 20, 12,
                   common.TEXT_DARK, "left")
            y = y + 38
            i = i + 1
        button = self._about_open_button(width, height)
        hover = ""
        try:
            hover = self.app.hover
        except Exception:
            hover = ""
        paint_action_button(p, button, hover == "settings_open_dir",
                            False, False)

    def paint_settings_page(self, p, width, height):
        p.text("设置", 76, 46, 190, 24, 15, common.TEXT_DARK, "left")
        p.fill_rect(76, 84, 204, 1, "#D8D9DD")
        category = self._category_key()
        hover = ""
        try:
            hover = self.app.hover
        except Exception:
            hover = ""
        items = self._category_items()
        i = 0
        while i < len(items):
            item = items[i]
            self._paint_settings_category(
                p, item, item["key"] == category,
                hover == "settings_cat_" + item["key"])
            i = i + 1
        if category == "general":
            self._paint_general_page(p, width, height)
        elif category == "about":
            self._paint_about_page(p, width, height)
        else:
            self.app.model_paint.paint_model_page(p, width, height)
