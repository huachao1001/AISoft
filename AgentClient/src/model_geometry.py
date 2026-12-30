"""模型配置页的布局计算。"""

from src.common import *


MODEL_PROVIDER_ROW_H = 48

MODEL_MODEL_ROW_H = 42

def _model_page_geometry(width, height, area_x=60):
    right = width - 4
    x = area_x
    w = right - x
    if w < 280:
        w = 280
    pad = 14
    gap = 10
    inner_w = w - pad * 2
    col_w = (inner_w - gap) // 2
    if col_w < 150:
        col_w = 150
    p_x = x + pad
    m_x = p_x + col_w + gap
    label_y = 88
    btn1_y = 108
    btn2_y = 136
    list_y = 168
    status_y = height - 30
    list_h = status_y - list_y - 6
    if list_h < 60:
        list_h = 60
    provider_buttons = [
        {"key": "import", "text": "导入配置", "x": p_x, "y": btn1_y,
         "w": 64, "h": 24},
        {"key": "provider_add", "text": "+ Provider", "x": p_x + 70,
         "y": btn1_y, "w": col_w - 70, "h": 24},
        {"key": "provider_edit", "text": "编辑", "x": p_x, "y": btn2_y,
         "w": 56, "h": 24},
        {"key": "provider_delete", "text": "删除", "x": p_x + 62,
         "y": btn2_y, "w": 56, "h": 24},
    ]
    model_buttons = [
        {"key": "model_add", "text": "+ 模型", "x": m_x, "y": btn1_y,
         "w": 58, "h": 24},
        {"key": "model_edit", "text": "编辑", "x": m_x + 64, "y": btn1_y,
         "w": 48, "h": 24},
        {"key": "model_delete", "text": "删除", "x": m_x + 118, "y": btn1_y,
         "w": 48, "h": 24},
        {"key": "model_current", "text": "设为当前", "x": m_x, "y": btn2_y,
         "w": 66, "h": 24},
        {"key": "model_test", "text": "测试连接", "x": m_x + 72, "y": btn2_y,
         "w": 76, "h": 24},
    ]
    return {
        "x": x,
        "w": w,
        "p_x": p_x,
        "m_x": m_x,
        "col_w": col_w,
        "label_y": label_y,
        "list_y": list_y,
        "list_h": list_h,
        "status_y": status_y,
        "provider_buttons": provider_buttons,
        "model_buttons": model_buttons,
    }

def _model_modal_geometry(width, height, kind, area_x=60):
    right = width - 4
    area_w = right - area_x
    if area_w < 280:
        area_w = 280
    card_w = 460
    if card_w > area_w - 36:
        card_w = area_w - 36
    if card_w < 240:
        card_w = 240
    confirm = kind == "confirm_provider" or kind == "confirm_model"
    card_h = 166
    if not confirm:
        card_h = 274 if kind == "provider" else 216
    area_top = 80
    area_bottom = height - 4
    card_x = area_x + (area_w - card_w) // 2
    card_y = area_top + (area_bottom - area_top - card_h) // 2
    if card_y < 88:
        card_y = 88
    input_x = card_x + 24
    input_w = card_w - 48
    input1_y = card_y + 60
    input2_y = card_y + 116
    input3_y = card_y + 172
    button_y = card_y + card_h - 48
    button_w = 86
    button_h = 30
    confirm_x = card_x + card_w - 24 - button_w
    cancel_x = confirm_x - 8 - button_w
    return {
        "area_x": area_x,
        "area_top": area_top,
        "area_w": area_w,
        "area_h": area_bottom - area_top,
        "card_x": card_x,
        "card_y": card_y,
        "card_w": card_w,
        "card_h": card_h,
        "input_x": input_x,
        "input_w": input_w,
        "input_h": 30,
        "input1_y": input1_y,
        "input2_y": input2_y,
        "input3_y": input3_y,
        "button_y": button_y,
        "button_w": button_w,
        "button_h": button_h,
        "cancel_x": cancel_x,
        "confirm_x": confirm_x,
        "confirm": confirm,
    }
