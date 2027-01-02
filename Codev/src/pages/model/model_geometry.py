"""模型配置页的布局计算。"""



MODEL_PROVIDER_ROW_H = 64

MODEL_MODEL_ROW_H = 48

MODEL_PICK_ROW_H = 38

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
        {"key": "model_fetch", "text": "获取模型列表", "x": m_x, "y": add_y,
         "w": col_w, "h": 32},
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


def _model_pick_geometry(width, height, area_x=60):
    right = width - 4
    area_w = right - area_x
    if area_w < 280:
        area_w = 280
    card_w = 560
    if card_w > area_w - 36:
        card_w = area_w - 36
    if card_w < 260:
        card_w = 260
    area_top = 80
    area_bottom = height - 4
    avail_h = area_bottom - area_top
    card_h = 520
    if card_h > avail_h - 32:
        card_h = avail_h - 32
    if card_h < 300:
        card_h = 300
    card_x = area_x + (area_w - card_w) // 2
    card_y = area_top + (avail_h - card_h) // 2
    if card_y < 88:
        card_y = 88
    if card_y + card_h > height - 6:
        card_h = height - 6 - card_y
    if card_h < 240:
        card_h = 240
    controls_x = card_x + 24
    controls_y = card_y + 78
    controls_h = 26
    list_x = card_x + 16
    list_y = card_y + 112
    list_w = card_w - 32
    footer_y = card_y + card_h - 64
    list_h = footer_y - 10 - list_y
    if list_h < 80:
        list_h = 80
    button_y = footer_y + 14
    button_w = 88
    button_h = 34
    confirm_x = card_x + card_w - 24 - button_w
    cancel_x = confirm_x - 10 - button_w
    return {
        "area_x": area_x,
        "area_top": area_top,
        "area_w": area_w,
        "area_h": area_bottom - area_top,
        "card_x": card_x,
        "card_y": card_y,
        "card_w": card_w,
        "card_h": card_h,
        "controls_x": controls_x,
        "controls_y": controls_y,
        "controls_w": 72,
        "controls_h": controls_h,
        "list_x": list_x,
        "list_y": list_y,
        "list_w": list_w,
        "list_h": list_h,
        "footer_y": footer_y,
        "button_y": button_y,
        "button_w": button_w,
        "button_h": button_h,
        "cancel_x": cancel_x,
        "confirm_x": confirm_x,
    }
