"""模型服务页供应商/模型卡片与状态绘制。"""

import src.common as common
import src.model_store as model_store
import src.ui_utils as ui_utils
from src.pages.model.model_geometry import MODEL_MODEL_ROW_H
from src.pages.model.model_geometry import MODEL_PROVIDER_ROW_H, _model_page_geometry



class ModelPaint:
    """模型服务页供应商/模型卡片与状态绘制。"""

    def __init__(self, app):
        self.app = app

    def _paint_model_button(self, p, button, hover_key, primary, danger):
        ui_utils.paint_action_button(p, button, self.app.hover == hover_key, primary, danger)

    def _paint_model_status(self, p, x, y, w, message, color, dot_color):
        if message == "":
            return
        p.ellipse(x, y + 6, 6, 6, dot_color)
        p.text(common._fit_text_px(message, 11, w - 14), x + 12, y, w - 12, 18,
               11, color, "left")

    def paint_model_page(self, p, width, height):
        g = _model_page_geometry(width, height, self.app._model_area_x())
        providers = self.app.model_store.get("providers", [])
        p.push_clip(g["x"], 82, g["w"], height - 86)

        ui_utils.paint_card(p, g["p_x"] - 8, g["col_y"], g["col_w"] + 16,
                   g["col_h"], 15, "#F7F8FB", "#E9EDF4")
        ui_utils.paint_card(p, g["m_x"] - 8, g["col_y"], g["col_w"] + 16,
                   g["col_h"], 15, "#F7F8FB", "#E9EDF4")

        selected_provider = None
        if (self.app.model_selected_provider >= 0 and
                self.app.model_selected_provider < len(providers)):
            selected_provider = providers[self.app.model_selected_provider]

        p.text("供应商", g["p_x"], g["label_y"], g["col_w"], 18, 13,
               common.TEXT_DARK, "left")
        p.text("模型", g["m_x"], g["label_y"], 46, 18, 13,
               common.TEXT_DARK, "left")
        if selected_provider is not None:
            provider_name = str(selected_provider.get(
                "name", selected_provider.get("id", "")))
            p.text(common._fit_text_px(provider_name, 11, g["col_w"] - 50),
                   g["m_x"] + 46, g["label_y"] + 1, g["col_w"] - 46, 18,
                   11, "#8C93A0", "right")

        for button in g["provider_buttons"]:
            key = button["key"]
            primary = key == "provider_add"
            danger = key == "provider_delete"
            self._paint_model_button(p, button, "mbtn_" + key,
                                     primary, danger)
        for button in g["model_buttons"]:
            key = button["key"]
            primary = key == "model_fetch"
            danger = key == "model_delete"
            self._paint_model_button(p, button, "mbtn_" + key,
                                     primary, danger)

        p.push_clip(g["p_x"], g["list_y"], g["col_w"], g["list_h"])
        if len(providers) == 0:
            card_y = g["list_y"] + 4
            ui_utils.paint_empty_card(p, g["p_x"], card_y, g["col_w"], 92,
                             "暂无供应商", "点击上方“添加模型服务”开始配置")
        current_pid = self.app.model_store.get("current_provider", "")
        palette = [
            ("#E3EEFF", "#2563EB"),
            ("#E8E3FF", "#6D4AE0"),
            ("#DCF5EE", "#0F8A6A"),
            ("#FFEEDC", "#C46A12"),
            ("#FFE3EE", "#C13366"),
            ("#E6F3FF", "#1479B8"),
            ("#EEF0F4", "#556070"),
        ]
        i = 0
        while i < len(providers):
            provider = providers[i]
            row_y = g["list_y"] + i * MODEL_PROVIDER_ROW_H - self.app.model_provider_scroll
            i = i + 1
            if row_y + MODEL_PROVIDER_ROW_H < g["list_y"]:
                continue
            if row_y > g["list_y"] + g["list_h"]:
                break
            selected = (i - 1) == self.app.model_selected_provider
            hovered = self.app.hover == "mprov_" + str(i - 1)
            is_current = provider.get("id", "") == current_pid
            card_y = row_y + 3
            card_h = 58
            if selected:
                p.fill_round_rect(g["p_x"], card_y + 2, g["col_w"],
                                  card_h, 12, "#142E7CF6")
                fill = "#F4F8FF"
                stroke = "#78ADFF"
            elif hovered:
                fill = "#FFFFFF"
                stroke = "#C3D6F4"
            elif is_current:
                fill = "#FFFFFF"
                stroke = "#D5E3FB"
            else:
                fill = "#FFFFFF"
                stroke = "#E6E9EF"
            ui_utils.paint_card(p, g["p_x"], card_y, g["col_w"], card_h, 12,
                       fill, stroke)
            pid = str(provider.get("id", ""))
            name = str(provider.get("name", pid))
            tone_seed = 0
            for ch in (pid + name):
                tone_seed = tone_seed + ord(ch)
            tone = palette[tone_seed % len(palette)]
            avatar = name.strip()
            if avatar == "":
                avatar = "?"
            avatar = avatar[0].upper()
            p.fill_round_rect(g["p_x"] + 14, card_y + 12, 34, 34, 10,
                              tone[0])
            p.text(avatar, g["p_x"] + 14, card_y + 12, 34, 34, 15,
                   tone[1], "center")
            text_x = g["p_x"] + 58
            if is_current:
                badge_x = g["p_x"] + g["col_w"] - 12 - 42
                ui_utils.paint_pill(p, badge_x, card_y + 9, 42, 18, "当前",
                           common.PRIMARY, "#FFFFFF")
                name_w = g["col_w"] - 58 - 60
            else:
                name_w = g["col_w"] - 58 - 14
            p.text(common._fit_text_px(name, 14, name_w), text_x, card_y + 9,
                   name_w, 18, 14, common.TEXT_DARK, "left")
            count = len(provider.get("models", []))
            pill_w = 62
            pill_x = g["p_x"] + g["col_w"] - 12 - pill_w
            if selected:
                pill_fill = "#D9E8FF"
                pill_color = common.PRIMARY_DARK
            else:
                pill_fill = "#F0F3F7"
                pill_color = "#5B6472"
            ui_utils.paint_pill(p, pill_x, card_y + 29, pill_w, 18,
                       str(count) + " 个模型", pill_fill, pill_color)
            base_url = str(provider.get("base_url", ""))
            if base_url == "":
                base_url = "Codex 默认配置"
            base_w = g["col_w"] - 58 - pill_w - 20
            p.text(common._fit_text_px(base_url, 11, base_w), text_x,
                   card_y + 29, base_w, 18, 11, "#8C93A0", "left")
        p.pop_clip()

        models = []
        if selected_provider is not None:
            models = selected_provider.get("models", [])
        p.push_clip(g["m_x"], g["list_y"], g["col_w"], g["list_h"])
        if len(models) == 0:
            card_y = g["list_y"] + 4
            ui_utils.paint_empty_card(p, g["m_x"], card_y, g["col_w"], 92,
                             "暂无模型", "点击上方“获取模型列表”选择要使用的模型")
        current_mid = self.app.model_store.get("current_model", "")
        i = 0
        while i < len(models):
            model = models[i]
            row_y = g["list_y"] + i * MODEL_MODEL_ROW_H - self.app.model_model_scroll
            i = i + 1
            if row_y + MODEL_MODEL_ROW_H < g["list_y"]:
                continue
            if row_y > g["list_y"] + g["list_h"]:
                break
            selected = (i - 1) == self.app.model_selected_model
            hovered = self.app.hover == "mmodel_" + str(i - 1)
            is_current = (selected_provider is not None and
                          selected_provider.get("id", "") == current_pid and
                          model.get("id", "") == current_mid)
            card_y = row_y + 3
            card_h = 42
            if selected:
                p.fill_round_rect(g["m_x"], card_y + 2, g["col_w"],
                                  card_h, 10, "#0F2E7CF6")
                fill = "#F4F8FF"
                stroke = "#78ADFF"
            elif hovered:
                fill = "#FFFFFF"
                stroke = "#C9DAF3"
            elif is_current:
                fill = "#FFFFFF"
                stroke = "#D5E3FB"
            else:
                fill = "#FFFFFF"
                stroke = "#E8EBF0"
            ui_utils.paint_card(p, g["m_x"], card_y, g["col_w"], card_h, 10,
                       fill, stroke)
            tile_x = g["m_x"] + 13
            tile_y = card_y + 9
            if selected:
                tile_fill = "#DCEAFF"
                glyph = common.PRIMARY
            elif is_current:
                tile_fill = "#E4EFFF"
                glyph = "#4A7ED6"
            else:
                tile_fill = "#EEF2F8"
                glyph = "#7B8799"
            p.fill_round_rect(tile_x, tile_y, 24, 24, 7, tile_fill)
            p.fill_round_rect(tile_x + 5, tile_y + 5, 5, 5, 1.5, glyph)
            p.fill_round_rect(tile_x + 14, tile_y + 5, 5, 5, 1.5, glyph)
            p.fill_round_rect(tile_x + 5, tile_y + 14, 5, 5, 1.5, glyph)
            p.fill_round_rect(tile_x + 14, tile_y + 14, 5, 5, 1.5, glyph)
            text_x = g["m_x"] + 47
            name = str(model.get("name", model.get("id", "")))
            if is_current:
                badge_x = g["m_x"] + g["col_w"] - 12 - 42
                ui_utils.paint_pill(p, badge_x, card_y + 12, 42, 18, "当前",
                           common.PRIMARY, "#FFFFFF")
                name_w = g["col_w"] - 47 - 58
            else:
                name_w = g["col_w"] - 47 - 14
            p.text(common._fit_text_px(name, 13, name_w), text_x, card_y + 4,
                   name_w, 18, 13, common.TEXT_DARK, "left")
            # 模型卡片副标题展示推理/上下文/输出能力，避免与名称重复显示 ID。
            subtitle = model_store.model_pick_subtitle(model)
            p.text(common._fit_text_px(subtitle, 11, name_w),
                   text_x, card_y + 21, name_w, 16, 11, "#8C93A0", "left")
        p.pop_clip()

        p.fill_rect(g["p_x"] - 8, g["status_y"] - 6, g["w"] - 16, 1,
                    "#EEF0F4")
        p.ellipse(g["p_x"], g["status_y"] + 4, 10, 10, "#D9E8FF")
        p.ellipse(g["p_x"] + 2, g["status_y"] + 6, 6, 6, common.PRIMARY)
        p.text("当前模型", g["p_x"] + 15, g["status_y"], 48, 18, 10,
               "#8A909A", "left")
        label_w = g["col_w"] - 62
        p.text(common._fit_text_px(self.app.model_state._model_label(), 11, label_w),
               g["p_x"] + 62, g["status_y"], label_w, 18, 11,
               "#4B5563", "left")
        status_msg = ""
        status_color = "#6B7280"
        status_dot = "#9AA3B2"
        if self.app.model_refresh_state == "running":
            status_msg = "正在获取模型列表…"
            status_color = "#8A5A00"
            status_dot = "#D97706"
        elif self.app.model_test_state == "running":
            status_msg = "正在测试所选模型连接…"
            status_color = "#8A5A00"
            status_dot = "#D97706"
        elif (self.app.model_refresh_state == "error" and
              self.app.model_refresh_message != ""):
            status_msg = self.app.model_refresh_message
            status_color = "#B42318"
            status_dot = "#D64545"
        elif (self.app.model_refresh_state == "ok" and
              self.app.model_refresh_message != ""):
            status_msg = self.app.model_refresh_message
            status_color = "#18794E"
            status_dot = "#1B9A59"
        elif self.app.model_test_message != "":
            status_msg = self.app.model_test_message
            if self.app.model_test_state == "error":
                status_color = "#B42318"
                status_dot = "#D64545"
            else:
                status_color = "#18794E"
                status_dot = "#1B9A59"
        self._paint_model_status(p, g["m_x"], g["status_y"], g["col_w"],
                                 status_msg, status_color, status_dot)

        if self.app.model_modal != "":
            self.app.model_dialog._paint_model_modal(p, width, height)
        p.pop_clip()
