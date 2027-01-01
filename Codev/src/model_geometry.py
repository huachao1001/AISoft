"""模型配置页的布局计算。"""



MODEL_PROVIDER_ROW_H = 64

MODEL_MODEL_ROW_H = 48

def _model_page_geometry(width, height, area_x=60):
    right = width - 4
    x = area_x
    w = right - x
    if w < 280:
        w = 280
    pad = 16
    gap = 28
    inner_w = w - pad * 2
    col_w = (inner_w - gap) // 2
    if col_w < 150:
        col_w = 150
    p_x = x + pad
    m_x = p_x + col_w + gap
    label_y = 94
    add_y = 116
    tools_y = 150
    list_y = 180
    col_y = 84
    status_y = height - 30
    col_h = status_y - 8 - col_y
    list_h = col_h - (list_y - col_y) - 10
    if list_h < 60:
        list_h = 60
    provider_buttons = [
        {"key": "provider_add", "text": "添加模型服务", "x": p_x, "y": add_y,
         "w": col_w, "h": 32},
    ]
    model_buttons = [
        {"key": "model_add", "text": "+ 模型", "x": m_x, "y": add_y,
         "w": 60, "h": 26},
        {"key": "model_edit", "text": "编辑", "x": m_x + 66, "y": add_y,
         "w": 50, "h": 26},
        {"key": "model_delete", "text": "删除", "x": m_x + 122, "y": add_y,
         "w": 50, "h": 26},
        {"key": "model_current", "text": "设为当前", "x": m_x, "y": tools_y,
         "w": 70, "h": 26},
        {"key": "model_test", "text": "测试连接", "x": m_x + 76, "y": tools_y,
         "w": 80, "h": 26},
    ]
    return {
        "x": x,
        "w": w,
        "p_x": p_x,
        "m_x": m_x,
        "col_w": col_w,
        "label_y": label_y,
        "col_y": col_y,
        "col_h": col_h,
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
    card_w = 480
    if card_w > area_w - 36:
        card_w = area_w - 36
    if card_w < 240:
        card_w = 240
    confirm = kind == "confirm_provider" or kind == "confirm_model"
    card_h = 176
    if not confirm:
        card_h = 248
    area_top = 80
    area_bottom = height - 4
    card_x = area_x + (area_w - card_w) // 2
    card_y = area_top + (area_bottom - area_top - card_h) // 2
    if card_y < 88:
        card_y = 88
    input_x = card_x + 24
    input_w = card_w - 48
    input_h = 34
    input1_y = card_y + 74
    input2_y = card_y + 132
    input3_y = card_y + 190
    button_y = card_y + card_h - 52
    button_w = 92
    button_h = 34
    confirm_x = card_x + card_w - 24 - button_w
    cancel_x = confirm_x - 10 - button_w
    key_eye_x = input_x + input_w - 32
    key_eye_y = input2_y + 4
    key_eye_w = 28
    key_eye_h = input_h - 8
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
        "input_h": input_h,
        "input1_y": input1_y,
        "input2_y": input2_y,
        "input3_y": input3_y,
        "button_y": button_y,
        "button_w": button_w,
        "button_h": button_h,
        "cancel_x": cancel_x,
        "confirm_x": confirm_x,
        "confirm": confirm,
        "key_eye_x": key_eye_x,
        "key_eye_y": key_eye_y,
        "key_eye_w": key_eye_w,
        "key_eye_h": key_eye_h,
    }
